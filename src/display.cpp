#include "display.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <drm_fourcc.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

namespace
{
constexpr int LandW = Display::Width;
constexpr int LandH = Display::Height;

/** Which way the landscape picture is turned onto the panel: true is 90 degrees clockwise, false 270. */
constexpr bool RotateClockwise = false;


int OpenTouch()
{
    DIR* Dir = opendir("/dev/input");
    if (!Dir)
    {
        return -1;
    }
    int Found = -1;
    while (dirent* E = readdir(Dir))
    {
        if (strncmp(E->d_name, "event", 5) != 0)
        {
            continue;
        }
        const std::string Path = std::string("/dev/input/") + E->d_name;
        const int Fd = open(Path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (Fd < 0)
        {
            continue;
        }
        char Name[128] = {};
        ioctl(Fd, EVIOCGNAME(sizeof(Name) - 1), Name);
        if (strstr(Name, "Goodix"))
        {
            Found = Fd;
            break;
        }
        close(Fd);
    }
    closedir(Dir);
    return Found;
}
}

Display::~Display()
{
    if (Fd >= 0)
    {
        WaitFlip();
        SetBacklight(true);
        // Hands the screen back to the console framebuffer.
        if (SavedFb)
        {
            drmModeSetCrtc(Fd, CrtcId, SavedFb, 0, 0, &ConnectorId, 1, nullptr);
        }
        for (Buffer& B : Buffers)
        {
            if (B.Pixels)
            {
                munmap(B.Pixels, B.Size);
            }
            if (B.FbId)
            {
                drmModeRmFB(Fd, B.FbId);
            }
            if (B.Handle)
            {
                drm_mode_destroy_dumb Destroy{};
                Destroy.handle = B.Handle;
                drmIoctl(Fd, DRM_IOCTL_MODE_DESTROY_DUMB, &Destroy);
            }
        }
        close(Fd);
    }
    if (TouchFd >= 0)
    {
        close(TouchFd);
    }
}

bool Display::CreateBuffer(Buffer& Out)
{
    drm_mode_create_dumb Create{};
    Create.width = uint32_t(PanelW);
    Create.height = uint32_t(PanelH);
    Create.bpp = 16;
    if (drmIoctl(Fd, DRM_IOCTL_MODE_CREATE_DUMB, &Create) != 0)
    {
        perror("create dumb buffer");
        return false;
    }
    Out.Handle = Create.handle;
    Out.Pitch = Create.pitch;
    Out.Size = Create.size;

    const uint32_t Handles[4] = {Out.Handle};
    const uint32_t Pitches[4] = {Out.Pitch};
    const uint32_t Offsets[4] = {0};
    if (drmModeAddFB2(Fd, uint32_t(PanelW), uint32_t(PanelH), DRM_FORMAT_RGB565, Handles, Pitches, Offsets, &Out.FbId, 0) != 0)
    {
        perror("add framebuffer");
        return false;
    }

    drm_mode_map_dumb Map{};
    Map.handle = Out.Handle;
    if (drmIoctl(Fd, DRM_IOCTL_MODE_MAP_DUMB, &Map) != 0)
    {
        perror("map dumb buffer");
        return false;
    }
    void* P = mmap(nullptr, Out.Size, PROT_READ | PROT_WRITE, MAP_SHARED, Fd, off_t(Map.offset));
    if (P == MAP_FAILED)
    {
        perror("mmap dumb buffer");
        return false;
    }
    Out.Pixels = static_cast<uint16_t*>(P);
    std::memset(Out.Pixels, 0, Out.Size);
    return true;
}

bool Display::Open()
{
    Fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (Fd < 0)
    {
        perror("open /dev/dri/card0");
        return false;
    }

    drmModeRes* Res = drmModeGetResources(Fd);
    if (!Res)
    {
        perror("drmModeGetResources");
        return false;
    }
    drmModeModeInfo Mode{};
    for (int I = 0; I < Res->count_connectors && !ConnectorId; ++I)
    {
        drmModeConnector* C = drmModeGetConnector(Fd, Res->connectors[I]);
        if (C && C->connection == DRM_MODE_CONNECTED && C->count_modes > 0 && C->connector_type == DRM_MODE_CONNECTOR_DPI)
        {
            ConnectorId = C->connector_id;
            Mode = C->modes[0];
            drmModeEncoder* E = drmModeGetEncoder(Fd, C->encoder_id ? C->encoder_id : C->encoders[0]);
            if (E)
            {
                for (int K = 0; K < Res->count_crtcs && !CrtcId; ++K)
                {
                    if (E->possible_crtcs & (1u << K))
                    {
                        CrtcId = Res->crtcs[K];
                    }
                }
                if (E->crtc_id)
                {
                    CrtcId = E->crtc_id;
                }
                drmModeFreeEncoder(E);
            }
        }
        drmModeFreeConnector(C);
    }
    drmModeFreeResources(Res);
    if (!ConnectorId || !CrtcId)
    {
        fprintf(stderr, "no connected DPI display; is dtoverlay=vc4-kms-dpi-hyperpixel4 set?\n");
        return false;
    }

    if (drmModeCrtc* Saved = drmModeGetCrtc(Fd, CrtcId))
    {
        SavedFb = Saved->buffer_id;
        drmModeFreeCrtc(Saved);
    }

    PanelW = Mode.hdisplay;
    PanelH = Mode.vdisplay;
    if (PanelW != LandH || PanelH != LandW)
    {
        fprintf(stderr, "unexpected panel mode %dx%d\n", PanelW, PanelH);
        return false;
    }
    if (!CreateBuffer(Buffers[0]) || !CreateBuffer(Buffers[1]))
    {
        return false;
    }
    if (drmModeSetCrtc(Fd, CrtcId, Buffers[0].FbId, 0, 0, &ConnectorId, 1, &Mode) != 0)
    {
        perror("drmModeSetCrtc");
        return false;
    }

    FrameCol.resize(size_t(PanelH));
    for (int Py = 0; Py < PanelH; ++Py)
    {
        const int X = RotateClockwise ? Py : LandW - 1 - Py;
        FrameCol[size_t(Py)] = X;
    }
    FrameRowOffset.resize(size_t(PanelW));
    for (int Px = 0; Px < PanelW; ++Px)
    {
        const int Y = RotateClockwise ? LandH - 1 - Px : Px;
        FrameRowOffset[size_t(Px)] = Y * Width;
    }

    TouchFd = OpenTouch();
    if (TouchFd < 0)
    {
        fprintf(stderr, "no Goodix touchscreen found; touch disabled\n");
    }
    return true;
}

void Display::WaitFlip()
{
    while (FlipPending)
    {
        pollfd P{Fd, POLLIN, 0};
        if (poll(&P, 1, 100) <= 0)
        {
            // A lost event must not hang the render loop forever.
            FlipPending = false;
            break;
        }
        drmEventContext Ctx{};
        Ctx.version = 2;
        Ctx.page_flip_handler = [](int, unsigned, unsigned, unsigned, void* Data) { *static_cast<bool*>(Data) = false; };
        drmHandleEvent(Fd, &Ctx);
    }
}

void Display::Show(const uint16_t* Frame)
{
    WaitFlip();
    Buffer& B = Buffers[Back];
    const int Stride = int(B.Pitch / 2);
    for (int Py = 0; Py < PanelH; ++Py)
    {
        uint16_t* Row = B.Pixels + size_t(Py) * Stride;
        const uint16_t* Src = Frame + FrameCol[size_t(Py)];
        for (int Px = 0; Px < PanelW; ++Px)
        {
            Row[Px] = Src[FrameRowOffset[size_t(Px)]];
        }
    }
    if (drmModePageFlip(Fd, CrtcId, B.FbId, DRM_MODE_PAGE_FLIP_EVENT, &FlipPending) == 0)
    {
        FlipPending = true;
        Back ^= 1;
    }
}

void Display::SetBacklight(bool On)
{
    if (Backlight == int(On))
    {
        return;
    }
    Backlight = int(On);
    if (FILE* F = fopen("/sys/class/backlight/backlight/brightness", "w"))
    {
        fputs(On ? "1" : "0", F);
        fclose(F);
    }
}

std::optional<TouchPoint> Display::ReadTouch()
{
    if (TouchFd < 0)
    {
        return std::nullopt;
    }
    input_event Ev[64];
    ssize_t N;
    while ((N = read(TouchFd, Ev, sizeof(Ev))) > 0)
    {
        for (ssize_t I = 0; I < N / ssize_t(sizeof(input_event)); ++I)
        {
            const input_event& E = Ev[I];
            if (E.type == EV_ABS && E.code == ABS_X)
            {
                TouchX = E.value;
            }
            else if (E.type == EV_ABS && E.code == ABS_Y)
            {
                TouchY = E.value;
            }
            else if (E.type == EV_KEY && E.code == BTN_TOUCH)
            {
                TouchDown = E.value != 0;
            }
        }
    }
    if (!TouchDown)
    {
        return std::nullopt;
    }
    // The touch axes run along the panel's portrait axes, while their ranges follow the landscape picture.
    const double U = double(TouchX) / TouchMaxX;
    const double V = double(TouchY) / TouchMaxY;
    const int X = int((RotateClockwise ? V : 1 - V) * (LandW - 1));
    const int Y = int((RotateClockwise ? 1 - U : U) * (LandH - 1));
    return TouchPoint{std::clamp(X, 0, Width - 1), std::clamp(Y, 0, Height - 1)};
}
