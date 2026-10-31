#pragma once
#include <atomic>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct HourWeather
{
    int Hour = 0;
    double Temp = 0;
    int Code = 0;
    int RainChance = 0;
    double Wind = 0;
    double WindDir = 0;
    bool IsDay = true;
};

struct DayWeather
{
    std::string Name;
    double Max = 0;
    double Min = 0;
    int Code = 0;
    int RainChance = 0;
    double WindMax = 0;
    double WindDir = 0;
};

struct Weather
{
    bool Valid = false;
    double Temp = 0;
    int Code = 0;
    double Wind = 0;
    double Gust = 0;
    double WindDir = 0;
    bool IsDay = true;
    std::vector<DayWeather> Days;
    std::vector<HourWeather> Today;
    std::vector<HourWeather> Tomorrow;
};

enum class Quality
{
    Unknown,
    Green,
    Red,
    Black,
};

struct SwimAlert
{
    std::string Title;
    std::string Description;
    bool WaterQuality = false;
};

struct Swim
{
    bool Valid = false;
    Quality Water = Quality::Unknown;
    std::string Safety;
    std::vector<SwimAlert> Alerts;
    double WaterTemp = -100;
    std::string PatrolHours;
    std::time_t Updated = 0;

    /** True when there is something to read beyond the water-quality colour (sea lice, hazards, ...). */
    bool HasNotes() const;
};

struct Snapshot
{
    Weather Wx;
    Swim Beach;
};

/** Polls Open-Meteo and Safe Swim on a background thread and keeps the latest good result of each. */
class DataSource
{
public:
    void Start();
    void Stop();

    std::shared_ptr<const Snapshot> Latest() const;

    /** Increments every time new data lands, so readers can tell when to redraw. */
    unsigned Version() const { return Counter.load(); }

private:
    void Run();

    mutable std::mutex Lock;
    std::shared_ptr<const Snapshot> Current = std::make_shared<Snapshot>();
    std::atomic<unsigned> Counter{0};
    std::atomic<bool> Stopping{false};
    std::thread Worker;
};
