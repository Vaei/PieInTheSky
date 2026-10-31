#include "compositor.h"

#include "lcd.h"

#include <cstdlib>
#include <cstring>

namespace
{
constexpr int W = Lcd::Width;
constexpr int H = Lcd::Height;

/** Rows per diff band: smaller bands send fewer unchanged pixels but cost more window commands. */
constexpr int BandRows = 4;

/** Unchanged columns tolerated inside one rectangle before it is split in two. */
constexpr int MaxGap = 12;

/** Every band is resent once per this many frames, so a bit flipped on the wire never sticks. */
constexpr int RefreshCycle = 40;

/** Changes of one 565 step are dither noise or invisible, so only larger ones are worth sending. */
inline bool Differs(uint16_t A, uint16_t B)
{
    if (A == B)
    {
        return false;
    }
    return std::abs(int(A >> 11) - int(B >> 11)) > 1 || std::abs(int((A >> 5) & 63) - int((B >> 5) & 63)) > 2
        || std::abs(int(A & 31) - int(B & 31)) > 1;
}

inline uint32_t Blend(uint32_t Src, uint32_t Dst, uint32_t InvAlpha)
{
    return Src + ((Dst * InvAlpha + 128) * 257 >> 16);
}
}

std::shared_ptr<const Layer> Layer::FromArgb(const uint8_t* Data, int Stride)
{
    auto L = std::make_shared<Layer>();
    L->Pixels.resize(size_t(W) * H);
    L->RowStart.assign(H, 0);
    L->RowEnd.assign(H, 0);
    for (int Y = 0; Y < H; ++Y)
    {
        const uint32_t* Src = reinterpret_cast<const uint32_t*>(Data + size_t(Y) * Stride);
        std::memcpy(&L->Pixels[size_t(Y) * W], Src, W * 4);
        int First = -1;
        int Last = -1;
        for (int X = 0; X < W; ++X)
        {
            if (Src[X] >> 24)
            {
                if (First < 0)
                {
                    First = X;
                }
                Last = X;
            }
        }
        if (First >= 0)
        {
            L->RowStart[Y] = int16_t(First);
            L->RowEnd[Y] = int16_t(Last + 1);
        }
    }
    return L;
}

Compositor::Compositor()
    : Composed(size_t(W) * H)
    , Shadow(size_t(W) * H)
{
}

void Compositor::Invalidate()
{
    Invalid = true;
}

void Compositor::Present(Lcd& Panel, const uint16_t* Video, const std::vector<std::pair<const Layer*, int>>& Layers, int Brightness)
{
    std::memcpy(Composed.data(), Video, Composed.size() * 2);

    for (const auto& [L, Opacity] : Layers)
    {
        if (!L || Opacity <= 0)
        {
            continue;
        }
        const uint32_t F = uint32_t(Opacity > 256 ? 256 : Opacity);
        for (int Y = 0; Y < H; ++Y)
        {
            const uint32_t* Src = &L->Pixels[size_t(Y) * W];
            uint16_t* Dst = &Composed[size_t(Y) * W];
            for (int X = L->RowStart[Y]; X < L->RowEnd[Y]; ++X)
            {
                const uint32_t P = Src[X];
                const uint32_t A = (P >> 24) * F >> 8;
                if (!A)
                {
                    continue;
                }
                const uint32_t Sr = ((P >> 16) & 255) * F >> 8;
                const uint32_t Sg = ((P >> 8) & 255) * F >> 8;
                const uint32_t Sb = (P & 255) * F >> 8;
                const uint16_t D = Dst[X];
                const uint32_t Dr = (D >> 11) << 3 | (D >> 13);
                const uint32_t Dg = ((D >> 5) & 63) << 2 | ((D >> 9) & 3);
                const uint32_t Db = (D & 31) << 3 | ((D >> 2) & 7);
                const uint32_t Inv = 255 - A;
                const uint32_t R = Blend(Sr, Dr, Inv);
                const uint32_t G = Blend(Sg, Dg, Inv);
                const uint32_t B = Blend(Sb, Db, Inv);
                Dst[X] = uint16_t((R >> 3) << 11 | (G >> 2) << 5 | (B >> 3));
            }
        }
    }

    if (Brightness < 256)
    {
        const uint32_t K = uint32_t(Brightness < 0 ? 0 : Brightness);
        for (uint16_t& P : Composed)
        {
            const uint32_t R = (P >> 11) * K >> 8;
            const uint32_t G = ((P >> 5) & 63) * K >> 8;
            const uint32_t B = (P & 31) * K >> 8;
            P = uint16_t(R << 11 | G << 5 | B);
        }
    }

    if (Invalid)
    {
        Panel.WriteRect(Composed.data(), W, 0, 0, W, H);
        Shadow = Composed;
        Invalid = false;
        return;
    }

    RefreshBand = (RefreshBand + 1) % RefreshCycle;
    bool Changed[W];
    for (int Y0 = 0; Y0 < H; Y0 += BandRows)
    {
        if ((Y0 / BandRows) % RefreshCycle == RefreshBand)
        {
            Panel.WriteRect(Composed.data(), W, 0, Y0, W, BandRows);
            std::memcpy(&Shadow[size_t(Y0) * W], &Composed[size_t(Y0) * W], size_t(W) * BandRows * 2);
            continue;
        }
        std::memset(Changed, 0, sizeof(Changed));
        bool Any = false;
        for (int Y = Y0; Y < Y0 + BandRows; ++Y)
        {
            const uint16_t* A = &Composed[size_t(Y) * W];
            const uint16_t* B = &Shadow[size_t(Y) * W];
            for (int X = 0; X < W; ++X)
            {
                if (!Changed[X] && Differs(A[X], B[X]))
                {
                    Changed[X] = true;
                    Any = true;
                }
            }
        }
        if (!Any)
        {
            continue;
        }

        int X = 0;
        while (X < W)
        {
            while (X < W && !Changed[X])
            {
                ++X;
            }
            if (X >= W)
            {
                break;
            }
            const int Start = X;
            int End = X + 1;
            int Gap = 0;
            for (++X; X < W && Gap <= MaxGap; ++X)
            {
                if (Changed[X])
                {
                    End = X + 1;
                    Gap = 0;
                }
                else
                {
                    ++Gap;
                }
            }
            X = End;
            Panel.WriteRect(Composed.data(), W, Start, Y0, End - Start, BandRows);
            for (int Y = Y0; Y < Y0 + BandRows; ++Y)
            {
                std::memcpy(&Shadow[size_t(Y) * W + Start], &Composed[size_t(Y) * W + Start], size_t(End - Start) * 2);
            }
        }
    }
}
