#pragma once
#include <cstdint>
#include <optional>

/** Raw touch reading from the XPT2046, 12-bit per axis. */
struct RawTouch
{
    int x = 0;
    int y = 0;
};

/**
 * Drives a Waveshare-style 3.5" ILI9486 panel (16-bit shift register in front of the controller) and its
 * XPT2046 touch controller by poking the BCM2835 SPI0 and GPIO registers directly. The kernel SPI driver
 * must not be bound to SPI0 (no dtparam=spi=on), since this owns the peripheral outright.
 */
class Lcd
{
public:
    static constexpr int Width = 480;
    static constexpr int Height = 320;

    bool Open();
    void Init();

    /** Streams a rectangle of a native (little-endian) RGB565 framebuffer with the given row stride (in pixels). */
    void WriteRect(const uint16_t* Frame, int Stride, int X, int Y, int W, int H);

    /** Sets the controller's memory access control (orientation and RGB/BGR order). */
    void SetMadctl(uint8_t Value);

    /** Overrides the display SPI clock divider (core clock / divider). */
    void SetDivider(uint32_t Divider);

    /** Returns a filtered touch sample while the pen is down. */
    std::optional<RawTouch> ReadTouch();

private:
    void SelectDisplay();
    void SelectTouch();
    void Command(uint8_t Cmd);
    void Data(const uint8_t* Bytes, int Count);
    void Write(const uint8_t* Bytes, size_t Count);
    void WritePixels(const uint16_t* Pixels, int Count);
    void WaitDone();
    void SetDc(bool High);
    void SetPin(int Pin, bool High);
    bool ReadPin(int Pin) const;
    void SetFunction(int Pin, int Function);
    int TouchSample(uint8_t Cmd);

    volatile uint32_t* Gpio = nullptr;
    volatile uint32_t* Spi = nullptr;
    uint32_t ChipSelect = 0;
    uint32_t DisplayClock = 12;
};
