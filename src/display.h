#pragma once
#include <cstdint>
#include <optional>
#include <vector>

/** A touch position in frame coordinates. */
struct TouchPoint
{
    int x = 0;
    int y = 0;
};

/**
 * Shows frames on the HyperPixel 4.0 through DRM/KMS and reads its Goodix touchscreen through evdev. The panel
 * scans out 480x800 portrait, so each landscape frame is rotated in software. Needs
 * dtoverlay=vc4-kms-dpi-hyperpixel4 in config.txt.
 */
class Display
{
public:
    static constexpr int Width = 800;
    static constexpr int Height = 480;

    ~Display();

    bool Open();

    /** Copies a Width x Height RGB565 frame onto the panel and flips to it on the next vblank. */
    void Show(const uint16_t* Frame);

    /** Switches the backlight, which is either fully on or off. */
    void SetBacklight(bool On);

    /** Drains pending touch events and returns the current position while a finger is down. */
    std::optional<TouchPoint> ReadTouch();

private:
    struct Buffer
    {
        uint32_t Handle = 0;
        uint32_t FbId = 0;
        uint32_t Pitch = 0;
        uint64_t Size = 0;
        uint16_t* Pixels = nullptr;
    };

    bool CreateBuffer(Buffer& Out);
    void WaitFlip();

    int Fd = -1;
    int TouchFd = -1;
    uint32_t ConnectorId = 0;
    uint32_t CrtcId = 0;
    uint32_t SavedFb = 0;
    int PanelW = 0;
    int PanelH = 0;
    Buffer Buffers[2];
    int Back = 1;
    bool FlipPending = false;

    /** Frame column shown on each panel row and frame row offset for each panel column. */
    std::vector<int> FrameCol;
    std::vector<int> FrameRowOffset;

    int Backlight = -1;

    int TouchX = 0;
    int TouchY = 0;
    int TouchMaxX = 799;
    int TouchMaxY = 479;
    bool TouchDown = false;
};
