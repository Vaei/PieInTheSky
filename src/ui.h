#pragma once
#include "compositor.h"
#include "data.h"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

enum class View
{
    Hud,
    Weather,
    Swim,
    Settings,
};

/** Software brightness, in percent, for day and night hours and for the dimmed mode toggled from the screen. */
struct DisplaySettings
{
    int Day = 100;
    int Night = 40;
    int Dimmed = 2;
};

/**
 * Renders the overlay on its own thread so drawing never stalls video. The always-on HUD and the expanded
 * panel are separate layers; switching views cross-fades between them.
 */
class Ui
{
public:
    using Clock = std::chrono::steady_clock;

    void Start(DataSource& Source);
    void Stop();

    /** Pen went down at a screen position. Safe to call from any thread. */
    void Press(int X, int Y);

    /** Pen moved while down. */
    void Move(int X, int Y);

    /** Pen lifted. */
    void Release();

    /** Writes a PNG of Frame with the given view drawn over it, for checking layouts off-device. */
    static void SavePreview(const char* Path, const uint16_t* Frame, const Snapshot& Data, View Which);

    /** Current brightness scale for the whole screen, 0..256. Zero means the backlight should be off. */
    int Brightness();

    /** Layers to composite at time Now, with opacities in 0..256. The holders keep the layers alive. */
    std::vector<std::pair<const Layer*, int>> Layers(Clock::time_point Now, std::vector<std::shared_ptr<const Layer>>& Holders);

private:
    void Run();
    void SavePrefs();
    void SetSlider(int Slider, int X);

    DataSource* Source = nullptr;
    std::thread Worker;
    std::mutex Lock;
    std::condition_variable Wake;
    bool Stopping = false;

    DisplaySettings Prefs;
    unsigned PrefsVersion = 0;
    int Dragging = -1;
    int ActiveSlider = 0;

    bool DimmedOn = false;
    View Requested = View::Hud;
    Clock::time_point LastInput{};

    View Shown = View::Hud;
    Clock::time_point ShownAt{};
    std::shared_ptr<const Layer> Hud;
    std::shared_ptr<const Layer> Panel;
};
