#pragma once
#include <atomic>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/** UV index from which sun protection is recommended (WHO and SunSmart NZ). */
constexpr double SunscreenUv = 3;

struct HourWeather
{
    int Hour = 0;
    double Temp = 0;
    int Code = 0;
    int RainChance = 0;
    double Wind = 0;
    double WindDir = 0;
    double Uv = 0;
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
    double UvMax = 0;
};

struct Weather
{
    bool Valid = false;
    double Temp = 0;
    int Code = 0;
    double Wind = 0;
    double Gust = 0;
    double WindDir = 0;
    double Uv = 0;
    bool IsDay = true;
    std::vector<DayWeather> Days;
    std::vector<HourWeather> Today;
    std::vector<HourWeather> Tomorrow;

    /** Hour of the day by which today's UV has dropped below the sunscreen threshold for good, or -1 if it never reaches it. */
    int SunscreenUntil() const;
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
    std::string Name;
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

    /** False when the last round of fetches all failed, which usually means no network. */
    bool Online = true;
};

/** The beach this unit reports on, from /etc/pieinthesky/location.conf when present. */
struct Location
{
    std::string SwimSlug = "orewa";
    double Latitude = -36.5846;
    double Longitude = 174.6964;

    static Location Load();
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

    Location Where;
    mutable std::mutex Lock;
    std::shared_ptr<const Snapshot> Current = std::make_shared<Snapshot>();
    std::atomic<unsigned> Counter{0};
    std::atomic<bool> Stopping{false};
    std::thread Worker;
};
