#pragma once
#include "data.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/**
 * Plays the H.264 clip that matches the current weather, decoded on its own thread (hardware decoder when
 * available) into RGB565 frames at the display size. Clips live in /opt/pieinthesky/clips as <condition>.mp4,
 * optionally <condition>-night.mp4, where condition is clear, partly-cloudy, overcast, fog, rain, snow or storm.
 * Anything missing falls back to /opt/pieinthesky/video.mp4. A change of clip takes effect when the current one
 * finishes a loop.
 */
class ClipPlayer
{
public:
    ~ClipPlayer();

    /** Starts decoding the fallback clip, or only the clip at Path when given. */
    void Start(const char* Path = nullptr);
    void Stop();

    /** Picks the clip for this weather. */
    void Choose(const Weather& Wx);

    /** Advances to the next decoded frame, or repeats the last one if the decoder is behind. Null until the first frame. */
    const uint16_t* Frame();

    /** Blocks until a first frame is decoded, for one-off renders. */
    const uint16_t* WaitFirstFrame();

    /** File for the given weather, falling back through the night and day variants to the default clip. */
    static std::string PathFor(const Weather& Wx);

private:
    void Run();
    bool PlayOnce(const std::string& Path);

    /** Ring of decoded frames. Shown is held by the presenter; the decoder fills the slots after it. */
    static constexpr int Slots = 8;
    std::vector<uint16_t> Buffers[Slots];
    int Shown = -1;
    int Ready = 0;

    std::mutex Lock;
    std::condition_variable Changed;
    std::string Wanted;
    bool Fixed = false;
    std::atomic<bool> Stopping{false};
    std::thread Worker;
};
