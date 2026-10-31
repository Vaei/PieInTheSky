#pragma once
#include <cstdint>
#include <memory>
#include <vector>

class Lcd;

/** A premultiplied ARGB32 image the size of the screen, with the opaque-ish extent of each row precomputed. */
struct Layer
{
    std::vector<uint32_t> Pixels;
    std::vector<int16_t> RowStart;
    std::vector<int16_t> RowEnd;

    /** Builds a layer from cairo ARGB32 data with the given byte stride. */
    static std::shared_ptr<const Layer> FromArgb(const uint8_t* Data, int Stride);
};

/** Blends overlay layers onto video frames and pushes only the parts of the screen that changed. */
class Compositor
{
public:
    Compositor();

    /** Composes Video plus each layer at its opacity (0..256), scales by Brightness (0..256) and sends the difference. */
    void Present(Lcd& Panel, const uint16_t* Video, const std::vector<std::pair<const Layer*, int>>& Layers, int Brightness);

    /** Forces the next Present to resend every pixel. */
    void Invalidate();

private:
    std::vector<uint16_t> Composed;
    std::vector<uint16_t> Shadow;
    bool Invalid = true;
    int RefreshBand = 0;
};
