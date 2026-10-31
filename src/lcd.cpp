#include "lcd.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <initializer_list>
#include <fcntl.h>
#include <sys/mman.h>
#include <thread>
#include <unistd.h>

namespace
{
constexpr int PinDc = 24;
constexpr int PinReset = 25;
constexpr int PinPenIrq = 17;

constexpr uint32_t GpioOffset = 0x200000;
constexpr uint32_t SpiOffset = 0x204000;

// Word offsets into the GPIO block.
constexpr int GpSet0 = 0x1C / 4;
constexpr int GpClr0 = 0x28 / 4;
constexpr int GpLev0 = 0x34 / 4;
constexpr int GpPud = 0x94 / 4;
constexpr int GpPudClk0 = 0x98 / 4;

// Word offsets and bits for SPI0.
constexpr int SpiCs = 0;
constexpr int SpiFifo = 1;
constexpr int SpiClk = 2;
constexpr uint32_t CsClear = 3u << 4;
constexpr uint32_t CsTa = 1u << 7;
constexpr uint32_t CsDone = 1u << 16;
constexpr uint32_t CsRxd = 1u << 17;
constexpr uint32_t CsTxd = 1u << 18;

// SPI clock = core clock (fixed at 400MHz in config.txt) / divider. 40MHz already corrupts pixels; 33MHz is clean.
constexpr uint32_t TouchDivider = 200;

uint32_t PeripheralBase()
{
    FILE* F = fopen("/proc/device-tree/soc/ranges", "rb");
    if (!F)
    {
        return 0x3F000000;
    }
    std::array<uint8_t, 12> B{};
    const size_t Read = fread(B.data(), 1, B.size(), F);
    fclose(F);
    auto Be32 = [&](int I) { return uint32_t(B[I]) << 24 | uint32_t(B[I + 1]) << 16 | uint32_t(B[I + 2]) << 8 | B[I + 3]; };
    // Parent address is one cell on the Pi 3 and two cells (high word zero) on the Pi 4.
    uint32_t Base = Read >= 8 ? Be32(4) : 0;
    if (Base == 0 && Read >= 12)
    {
        Base = Be32(8);
    }
    return Base ? Base : 0x3F000000;
}

void SleepMs(int Ms)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(Ms));
}
}

bool Lcd::Open()
{
    const int Fd = open("/dev/mem", O_RDWR | O_SYNC);
    if (Fd < 0)
    {
        perror("open /dev/mem");
        return false;
    }
    const uint32_t Base = PeripheralBase();
    void* G = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, Fd, Base + GpioOffset);
    void* S = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, Fd, Base + SpiOffset);
    close(Fd);
    if (G == MAP_FAILED || S == MAP_FAILED)
    {
        perror("mmap");
        return false;
    }
    Gpio = static_cast<volatile uint32_t*>(G);
    Spi = static_cast<volatile uint32_t*>(S);
    return true;
}

void Lcd::SetFunction(int Pin, int Function)
{
    volatile uint32_t& Reg = Gpio[Pin / 10];
    const int Shift = (Pin % 10) * 3;
    Reg = (Reg & ~(7u << Shift)) | (uint32_t(Function) << Shift);
}

void Lcd::SetPin(int Pin, bool High)
{
    (High ? Gpio[GpSet0] : Gpio[GpClr0]) = 1u << Pin;
}

bool Lcd::ReadPin(int Pin) const
{
    return (Gpio[GpLev0] >> Pin) & 1;
}

void Lcd::SetDc(bool High)
{
    SetPin(PinDc, High);
}

void Lcd::Init()
{
    for (int Pin = 7; Pin <= 11; ++Pin)
    {
        SetFunction(Pin, 4); // ALT0: SPI0 CE1, CE0, MISO, MOSI, SCLK
    }
    SetFunction(PinDc, 1);
    SetFunction(PinReset, 1);
    SetFunction(PinPenIrq, 0);

    // BCM2835 pull-up sequence for the touch interrupt line.
    Gpio[GpPud] = 2;
    std::this_thread::sleep_for(std::chrono::microseconds(10));
    Gpio[GpPudClk0] = 1u << PinPenIrq;
    std::this_thread::sleep_for(std::chrono::microseconds(10));
    Gpio[GpPud] = 0;
    Gpio[GpPudClk0] = 0;

    SelectDisplay();
    SetPin(PinReset, false);
    SleepMs(20);
    SetPin(PinReset, true);
    SleepMs(150);

    auto Cmd = [this](uint8_t C, std::initializer_list<uint8_t> Args = {}) {
        Command(C);
        if (Args.size())
        {
            Data(Args.begin(), int(Args.size()));
        }
    };
    Cmd(0xB0, {0x00});
    Cmd(0x11);
    SleepMs(250);
    Cmd(0x3A, {0x55});
    Cmd(0xC2, {0x44});
    Cmd(0xC5, {0x00, 0x00, 0x00, 0x00});
    Cmd(0xE0, {0x0F, 0x1F, 0x1C, 0x0C, 0x0F, 0x08, 0x48, 0x98, 0x37, 0x0A, 0x13, 0x04, 0x11, 0x0D, 0x00});
    Cmd(0xE1, {0x0F, 0x32, 0x2E, 0x0B, 0x0D, 0x05, 0x47, 0x75, 0x37, 0x06, 0x10, 0x03, 0x24, 0x20, 0x00});
    Cmd(0xE2, {0x0F, 0x32, 0x2E, 0x0B, 0x0D, 0x05, 0x47, 0x75, 0x37, 0x06, 0x10, 0x03, 0x24, 0x20, 0x00});
    // Landscape (row/column exchange) with BGR panel order.
    Cmd(0x36, {0x28});
    Cmd(0x29);
}

void Lcd::SelectDisplay()
{
    ChipSelect = 0;
    Spi[SpiClk] = DisplayClock;
}

void Lcd::SetMadctl(uint8_t Value)
{
    Command(0x36);
    Data(&Value, 1);
}

void Lcd::SetDivider(uint32_t Divider)
{
    DisplayClock = Divider;
    SelectDisplay();
}

void Lcd::SelectTouch()
{
    ChipSelect = 1;
    Spi[SpiClk] = TouchDivider;
}

void Lcd::Write(const uint8_t* Bytes, size_t Count)
{
    size_t I = 0;
    while (I < Count)
    {
        const uint32_t Cs = Spi[SpiCs];
        if (Cs & CsRxd)
        {
            (void)Spi[SpiFifo];
        }
        if (Cs & CsTxd)
        {
            Spi[SpiFifo] = Bytes[I++];
        }
    }
}

void Lcd::WritePixels(const uint16_t* Pixels, int Count)
{
    // The panel wants each pixel high byte first, opposite to how they sit in memory.
    const uint8_t* Bytes = reinterpret_cast<const uint8_t*>(Pixels);
    const size_t Total = size_t(Count) * 2;
    size_t I = 0;
    while (I < Total)
    {
        const uint32_t Cs = Spi[SpiCs];
        if (Cs & CsRxd)
        {
            (void)Spi[SpiFifo];
        }
        if (Cs & CsTxd)
        {
            Spi[SpiFifo] = Bytes[I ^ 1];
            ++I;
        }
    }
}

void Lcd::WaitDone()
{
    while (true)
    {
        const uint32_t Cs = Spi[SpiCs];
        if (Cs & CsRxd)
        {
            (void)Spi[SpiFifo];
        }
        else if (Cs & CsDone)
        {
            break;
        }
    }
    Spi[SpiCs] = ChipSelect | CsClear;
}

void Lcd::Command(uint8_t Cmd)
{
    // The shift register clocks in 16 bits per controller transfer, so every byte is padded to a word.
    const uint8_t Word[2] = {0, Cmd};
    SetDc(false);
    Spi[SpiCs] = ChipSelect | CsClear | CsTa;
    Write(Word, 2);
    WaitDone();
}

void Lcd::Data(const uint8_t* Bytes, int Count)
{
    uint8_t Words[32];
    for (int I = 0; I < Count; ++I)
    {
        Words[I * 2] = 0;
        Words[I * 2 + 1] = Bytes[I];
    }
    SetDc(true);
    Spi[SpiCs] = ChipSelect | CsClear | CsTa;
    Write(Words, size_t(Count) * 2);
    WaitDone();
}

void Lcd::WriteRect(const uint16_t* Frame, int Stride, int X, int Y, int W, int H)
{
    const int X1 = X + W - 1;
    const int Y1 = Y + H - 1;
    const uint8_t Cols[4] = {uint8_t(X >> 8), uint8_t(X), uint8_t(X1 >> 8), uint8_t(X1)};
    const uint8_t Rows[4] = {uint8_t(Y >> 8), uint8_t(Y), uint8_t(Y1 >> 8), uint8_t(Y1)};
    Command(0x2A);
    Data(Cols, 4);
    Command(0x2B);
    Data(Rows, 4);
    Command(0x2C);

    SetDc(true);
    Spi[SpiCs] = ChipSelect | CsClear | CsTa;
    for (int Row = 0; Row < H; ++Row)
    {
        WritePixels(Frame + (Y + Row) * Stride + X, W);
    }
    WaitDone();
}

int Lcd::TouchSample(uint8_t Cmd)
{
    const uint8_t Tx[3] = {Cmd, 0, 0};
    uint8_t Rx[3] = {};
    Spi[SpiCs] = ChipSelect | CsClear | CsTa;
    size_t Sent = 0;
    size_t Got = 0;
    while (Got < 3)
    {
        const uint32_t Cs = Spi[SpiCs];
        if (Sent < 3 && (Cs & CsTxd))
        {
            Spi[SpiFifo] = Tx[Sent++];
        }
        if (Cs & CsRxd)
        {
            Rx[Got++] = uint8_t(Spi[SpiFifo]);
        }
    }
    while (!(Spi[SpiCs] & CsDone))
    {
    }
    Spi[SpiCs] = ChipSelect | CsClear;
    return ((Rx[1] << 8) | Rx[2]) >> 3;
}

std::optional<RawTouch> Lcd::ReadTouch()
{
    if (ReadPin(PinPenIrq))
    {
        return std::nullopt;
    }
    SelectTouch();
    std::array<int, 7> Xs{};
    std::array<int, 7> Ys{};
    for (size_t I = 0; I < Xs.size(); ++I)
    {
        Xs[I] = TouchSample(0xD0);
        Ys[I] = TouchSample(0x90);
    }
    // A pen lifted mid-sample reads as noise, so re-check before trusting it.
    const bool StillDown = !ReadPin(PinPenIrq);
    SelectDisplay();
    if (!StillDown)
    {
        return std::nullopt;
    }
    std::sort(Xs.begin(), Xs.end());
    std::sort(Ys.begin(), Ys.end());
    return RawTouch{Xs[Xs.size() / 2], Ys[Ys.size() / 2]};
}
