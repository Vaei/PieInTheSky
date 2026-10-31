#include "compositor.h"
#include "data.h"
#include "lcd.h"
#include "ui.h"

#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <fcntl.h>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace
{
constexpr int W = Lcd::Width;
constexpr int H = Lcd::Height;
constexpr int Fps = 24;
constexpr const char* TouchConfig = "/etc/pieinthesky/touch.conf";

std::atomic<bool> Quit{false};

struct Video
{
    const uint16_t* Frames = nullptr;
    int Count = 0;
};

bool LoadVideo(const char* Path, Video& Out)
{
    const int Fd = open(Path, O_RDONLY);
    if (Fd < 0)
    {
        perror(Path);
        return false;
    }
    struct stat St{};
    fstat(Fd, &St);
    const size_t FrameBytes = size_t(W) * H * 2;
    Out.Count = int(St.st_size / FrameBytes);
    void* Map = mmap(nullptr, size_t(Out.Count) * FrameBytes, PROT_READ, MAP_PRIVATE | MAP_POPULATE, Fd, 0);
    close(Fd);
    if (Map == MAP_FAILED || Out.Count == 0)
    {
        perror("mmap video");
        return false;
    }
    Out.Frames = static_cast<const uint16_t*>(Map);
    return true;
}

/** Affine map from raw touch readings to screen pixels: S = A*raw.x + B*raw.y + C per axis. */
struct TouchMap
{
    double Ax = 0, Bx = -480.0 / 3700, Cx = 480 + 200 * 480.0 / 3700;
    double Ay = 320.0 / 3700, By = 0, Cy = -200 * 320.0 / 3700;

    void Load()
    {
        if (FILE* F = fopen(TouchConfig, "r"))
        {
            if (fscanf(F, "%lf %lf %lf %lf %lf %lf", &Ax, &Bx, &Cx, &Ay, &By, &Cy) != 6)
            {
                fprintf(stderr, "ignoring malformed %s\n", TouchConfig);
            }
            fclose(F);
        }
    }

    void Apply(const RawTouch& R, int& X, int& Y) const
    {
        X = int(std::lround(Ax * R.x + Bx * R.y + Cx));
        Y = int(std::lround(Ay * R.x + By * R.y + Cy));
    }
};

void SleepUntil(const timespec& T)
{
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &T, nullptr) == EINTR && !Quit)
    {
    }
}

timespec AddNs(timespec T, long long Ns)
{
    long long Total = T.tv_nsec + Ns;
    T.tv_sec += time_t(Total / 1000000000LL);
    T.tv_nsec = long(Total % 1000000000LL);
    return T;
}

double Seconds(const timespec& A, const timespec& B)
{
    return double(B.tv_sec - A.tv_sec) + double(B.tv_nsec - A.tv_nsec) * 1e-9;
}

/** Fills a frame with black and a white crosshair at (Px, Py). */
void Crosshair(std::vector<uint16_t>& Frame, int Px, int Py)
{
    std::fill(Frame.begin(), Frame.end(), 0);
    for (int I = -14; I <= 14; ++I)
    {
        for (int T = -1; T <= 1; ++T)
        {
            if (Px + I >= 0 && Px + I < W && Py + T >= 0 && Py + T < H)
            {
                Frame[size_t(Py + T) * W + Px + I] = 0xFFFF;
            }
            if (Py + I >= 0 && Py + I < H && Px + T >= 0 && Px + T < W)
            {
                Frame[size_t(Py + I) * W + Px + T] = 0xFFFF;
            }
        }
    }
}

RawTouch WaitForTap(Lcd& Panel)
{
    while (!Quit && Panel.ReadTouch())
    {
        usleep(20000);
    }
    std::vector<RawTouch> Samples;
    while (!Quit)
    {
        if (auto T = Panel.ReadTouch())
        {
            Samples.push_back(*T);
        }
        else if (Samples.size() >= 5)
        {
            break;
        }
        usleep(10000);
    }
    RawTouch Avg;
    for (const RawTouch& S : Samples)
    {
        Avg.x += S.x;
        Avg.y += S.y;
    }
    if (!Samples.empty())
    {
        Avg.x /= int(Samples.size());
        Avg.y /= int(Samples.size());
    }
    return Avg;
}

/** Solves the 3x3 system [x y 1] * [A B C]^T = S for one screen axis. */
bool Solve(const double M[3][3], const double S[3], double Out[3])
{
    const double Det = M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
                       + M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
    if (std::fabs(Det) < 1e-9)
    {
        return false;
    }
    for (int Col = 0; Col < 3; ++Col)
    {
        double N[3][3];
        std::memcpy(N, M, sizeof(N));
        for (int Row = 0; Row < 3; ++Row)
        {
            N[Row][Col] = S[Row];
        }
        Out[Col] = (N[0][0] * (N[1][1] * N[2][2] - N[1][2] * N[2][1]) - N[0][1] * (N[1][0] * N[2][2] - N[1][2] * N[2][0])
                    + N[0][2] * (N[1][0] * N[2][1] - N[1][1] * N[2][0]))
                   / Det;
    }
    return true;
}

/** Grey, red, green and blue ramps, alternating between two SPI speeds every few seconds. */
int TestPattern(Lcd& Panel)
{
    std::vector<uint16_t> Frame(size_t(W) * H);
    for (int Y = 0; Y < H; ++Y)
    {
        for (int X = 0; X < W; ++X)
        {
            const int V = X * 255 / (W - 1);
            const int Band = Y * 4 / H;
            const int R = Band == 0 || Band == 1 ? V : 0;
            const int G = Band == 0 || Band == 2 ? V : 0;
            const int B = Band == 0 || Band == 3 ? V : 0;
            const uint16_t P = uint16_t((R >> 3) << 11 | (G >> 2) << 5 | (B >> 3));
            Frame[size_t(Y) * W + X] = P;
        }
    }
    while (!Quit)
    {
        for (uint32_t Divider : {8u, 16u, 32u})
        {
            printf("divider %u\n", Divider);
            fflush(stdout);
            Panel.SetDivider(Divider);
            for (int I = 0; I < 20 && !Quit; ++I)
            {
                Panel.WriteRect(Frame.data(), W, 0, 0, W, H);
                usleep(200000);
            }
        }
    }
    return 0;
}

/** Shows one raw 480x320 RGB565 frame, sent byte for byte, with the given MADCTL and SPI divider. */
int Still(Lcd& Panel, const char* Path, unsigned Madctl, unsigned Divider)
{
    std::vector<uint16_t> Frame(size_t(W) * H);
    FILE* F = fopen(Path, "rb");
    if (!F || fread(Frame.data(), 2, Frame.size(), F) != Frame.size())
    {
        perror(Path);
        return 1;
    }
    fclose(F);
    Panel.SetDivider(Divider);
    Panel.SetMadctl(uint8_t(Madctl));
    Panel.WriteRect(Frame.data(), W, 0, 0, W, H);
    return 0;
}

int Calibrate(Lcd& Panel)
{
    const int Targets[3][2] = {{40, 40}, {W - 40, H / 2}, {W / 2, H - 40}};
    std::vector<uint16_t> Frame(size_t(W) * H);
    double M[3][3];
    double Sx[3];
    double Sy[3];
    for (int I = 0; I < 3; ++I)
    {
        Crosshair(Frame, Targets[I][0], Targets[I][1]);
        Panel.WriteRect(Frame.data(), W, 0, 0, W, H);
        const RawTouch R = WaitForTap(Panel);
        printf("target %d,%d -> raw %d,%d\n", Targets[I][0], Targets[I][1], R.x, R.y);
        M[I][0] = R.x;
        M[I][1] = R.y;
        M[I][2] = 1;
        Sx[I] = Targets[I][0];
        Sy[I] = Targets[I][1];
    }
    double X[3];
    double Y[3];
    if (!Solve(M, Sx, X) || !Solve(M, Sy, Y))
    {
        fprintf(stderr, "calibration points were degenerate\n");
        return 1;
    }
    mkdir("/etc/pieinthesky", 0755);
    FILE* F = fopen(TouchConfig, "w");
    if (!F)
    {
        perror(TouchConfig);
        return 1;
    }
    fprintf(F, "%.8f %.8f %.4f %.8f %.8f %.4f\n", X[0], X[1], X[2], Y[0], Y[1], Y[2]);
    fclose(F);
    printf("saved %s\n", TouchConfig);
    return 0;
}

void OnSignal(int)
{
    Quit = true;
}
}

int main(int Argc, char** Argv)
{
    const char* VideoPath = "/opt/pieinthesky/video.rgb565";
    Lcd Panel;
    bool CalibrateMode = false;
    const char* PreviewDir = nullptr;
    bool TestMode = false;
    for (int I = 1; I < Argc; ++I)
    {
        if (!strcmp(Argv[I], "--calibrate"))
        {
            CalibrateMode = true;
        }
        else if (!strcmp(Argv[I], "--still") && I + 3 < Argc)
        {
            Panel.Open();
            Panel.Init();
            return Still(Panel, Argv[I + 1], unsigned(strtoul(Argv[I + 2], nullptr, 16)), unsigned(atoi(Argv[I + 3])));
        }
        else if (!strcmp(Argv[I], "--touch-debug"))
        {
            Panel.Open();
            Panel.Init();
            for (int N = 0; N < 600 && !Quit; ++N)
            {
                if (auto T = Panel.ReadTouch())
                {
                    printf("raw %d %d\n", T->x, T->y);
                    fflush(stdout);
                }
                usleep(50000);
            }
            return 0;
        }
        else if (!strcmp(Argv[I], "--preview") && I + 1 < Argc)
        {
            PreviewDir = Argv[++I];
        }
        else if (!strcmp(Argv[I], "--test"))
        {
            TestMode = true;
        }
        else if (!strcmp(Argv[I], "--video") && I + 1 < Argc)
        {
            VideoPath = Argv[++I];
        }
    }

    signal(SIGINT, OnSignal);
    signal(SIGTERM, OnSignal);

    Video Clip;
    if (!LoadVideo(VideoPath, Clip))
    {
        return 1;
    }
    if (PreviewDir)
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        DataSource Source;
        Source.Start();
        while (Source.Version() == 0)
        {
            usleep(100000);
        }
        const auto Snap = Source.Latest();
        const uint16_t* Frame = Clip.Frames + size_t(Clip.Count / 3) * W * H;
        const std::pair<View, const char*> Views[] = {
            {View::Hud, "hud"}, {View::Weather, "weather"}, {View::Swim, "swim"}, {View::Settings, "settings"}};
        for (const auto& [V, Name] : Views)
        {
            Ui::SavePreview((std::string(PreviewDir) + "/" + Name + ".png").c_str(), Frame, *Snap, V);
        }
        Source.Stop();
        return 0;
    }
    if (!Panel.Open())
    {
        return 1;
    }
    Panel.Init();
    if (CalibrateMode)
    {
        return Calibrate(Panel);
    }
    if (TestMode)
    {
        return TestPattern(Panel);
    }

    mlockall(MCL_CURRENT | MCL_FUTURE);

    sched_param Param{};
    Param.sched_priority = 50;
    if (sched_setscheduler(0, SCHED_FIFO, &Param) != 0)
    {
        perror("SCHED_FIFO");
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);
    DataSource Source;
    Source.Start();
    Ui Overlay;
    Overlay.Start(Source);

    TouchMap Touch;
    Touch.Load();

    Compositor Comp;
    std::vector<std::shared_ptr<const Layer>> Holders;
    bool PenDown = false;

    timespec Start{};
    clock_gettime(CLOCK_MONOTONIC, &Start);
    long long Shown = 0;
    long long Dropped = 0;
    double Busy = 0;
    double Worst = 0;
    timespec StatsAt = Start;
    const long long FrameNs = 1000000000LL / Fps;

    while (!Quit)
    {
        const timespec Due = AddNs(Start, Shown * FrameNs);
        SleepUntil(Due);
        timespec Begin{};
        clock_gettime(CLOCK_MONOTONIC, &Begin);

        if (auto Raw = Panel.ReadTouch())
        {
            int X = 0;
            int Y = 0;
            Touch.Apply(*Raw, X, Y);
            PenDown ? Overlay.Move(X, Y) : Overlay.Press(X, Y);
            PenDown = true;
        }
        else if (PenDown)
        {
            Overlay.Release();
            PenDown = false;
        }

        const auto Layers = Overlay.Layers(Ui::Clock::now(), Holders);
        Comp.Present(Panel, Clip.Frames + size_t(Shown % Clip.Count) * W * H, Layers, Overlay.Brightness());

        timespec End{};
        clock_gettime(CLOCK_MONOTONIC, &End);
        const double Took = Seconds(Begin, End);
        Busy += Took;
        Worst = std::max(Worst, Took);

        // Keep the clip at true speed: if a frame overran, skip ahead rather than slow down.
        const long long Next = (long long)(Seconds(Start, End) * Fps) + 1;
        Dropped += std::max(0LL, Next - Shown - 1);
        Shown = std::max(Shown + 1, Next);

        if (Seconds(StatsAt, End) >= 30)
        {
            printf("frames %lld dropped %lld avg %.1fms worst %.1fms\n", Shown, Dropped, Busy * 1000 / (Fps * Seconds(StatsAt, End)),
                   Worst * 1000);
            fflush(stdout);
            StatsAt = End;
            Busy = 0;
            Worst = 0;
        }
    }

    Overlay.Stop();
    Source.Stop();
    return 0;
}
