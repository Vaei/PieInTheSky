#pragma once
#include <cstdint>
#include <memory>
#include <vector>

class Display;

/** A premultiplied ARGB32 image the size of the screen, with the opaque-ish extent of each row precomputed. */
struct Layer
{
    std::vector<uint32_t> Pixels;
    std::vector<int16_t> RowStart;
    std::vector<int16_t> RowEnd;

    /** Builds a layer from cairo ARGB32 data with the given byte stride. */
    static std::shared_ptr<const Layer> FromArgb(const uint8_t* Data, int Stride);
};

/** Blends overlay layers onto video frames and shows the result. */
class Compositor
{
public:
    Compositor();

    /** Composes Video plus each layer at its opacity (0..256), scales by Brightness (0..256) and shows it. */
    void Present(Display& Panel, const uint16_t* Video, const std::vector<std::pair<const Layer*, int>>& Layers, int Brightness);

private:
    std::vector<uint16_t> Composed;
};
