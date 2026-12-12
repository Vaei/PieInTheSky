#include "data.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <curl/curl.h>
#include <nlohmann/json.hpp>

using nlohmann::json;

namespace
{
constexpr const char* LocationPath = "/etc/pieinthesky/location.conf";
constexpr const char* WeatherQuery =
    "&current=temperature_2m,weather_code,wind_speed_10m,wind_direction_10m,wind_gusts_10m,is_day,uv_index"
    "&hourly=temperature_2m,weather_code,precipitation_probability,wind_speed_10m,wind_direction_10m,is_day,uv_index"
    "&daily=weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max,wind_speed_10m_max,"
    "wind_direction_10m_dominant,uv_index_max"
    "&timezone=Pacific%2FAuckland&forecast_days=7";
constexpr const char* SwimListUrl = "https://www.safeswim.org.nz/api/locations";
constexpr const char* SwimDetailUrl = "https://www.safeswim.org.nz/api/locations/";

constexpr auto RefreshInterval = std::chrono::minutes(10);
constexpr auto RetryInterval = std::chrono::minutes(1);

size_t Collect(char* Ptr, size_t Size, size_t Count, void* User)
{
    static_cast<std::string*>(User)->append(Ptr, Size * Count);
    return Size * Count;
}

bool Fetch(const char* Url, json& Out)
{
    CURL* Curl = curl_easy_init();
    if (!Curl)
    {
        return false;
    }
    std::string Body;
    curl_easy_setopt(Curl, CURLOPT_URL, Url);
    curl_easy_setopt(Curl, CURLOPT_WRITEFUNCTION, Collect);
    curl_easy_setopt(Curl, CURLOPT_WRITEDATA, &Body);
    curl_easy_setopt(Curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(Curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(Curl, CURLOPT_USERAGENT, "pieinthesky/1.0");
    const CURLcode Code = curl_easy_perform(Curl);
    long Status = 0;
    curl_easy_getinfo(Curl, CURLINFO_RESPONSE_CODE, &Status);
    curl_easy_cleanup(Curl);
    if (Code != CURLE_OK || Status != 200)
    {
        fprintf(stderr, "fetch %s failed: %s (%ld)\n", Url, curl_easy_strerror(Code), Status);
        return false;
    }
    Out = json::parse(Body, nullptr, false);
    return !Out.is_discarded();
}

std::string LocalDate(std::time_t T)
{
    std::tm Tm{};
    localtime_r(&T, &Tm);
    char Buf[16];
    strftime(Buf, sizeof(Buf), "%Y-%m-%d", &Tm);
    return Buf;
}

std::string DayName(const std::string& IsoDate, int Index)
{
    if (Index == 0)
    {
        return "Today";
    }
    std::tm Tm{};
    if (!strptime(IsoDate.c_str(), "%Y-%m-%d", &Tm))
    {
        return "";
    }
    Tm.tm_hour = 12;
    mktime(&Tm);
    char Buf[16];
    strftime(Buf, sizeof(Buf), "%a", &Tm);
    return Buf;
}

double Num(const json& V, double Fallback = 0)
{
    if (V.is_number())
    {
        return V.get<double>();
    }
    if (V.is_string())
    {
        try
        {
            return std::stod(V.get<std::string>());
        }
        catch (...)
        {
        }
    }
    return Fallback;
}

/** A string field, or empty when it is missing or null. */
std::string Str(const json& Obj, const char* Key)
{
    const auto It = Obj.find(Key);
    return It != Obj.end() && It->is_string() ? It->get<std::string>() : "";
}

/** The alert's own description followed by one "Hazard: advice" line per tag. */
std::string AlertDetail(const json& Alert)
{
    std::string Out = Str(Alert, "description");
    if (!Alert.contains("tags"))
    {
        return Out;
    }
    for (const json& Tag : Alert["tags"])
    {
        std::string Line = Str(Tag, "title");
        if (Line.empty())
        {
            Line = Str(Tag, "name");
        }
        // Safe Swim puts the colon in the title itself, even when no description follows.
        while (!Line.empty() && (Line.back() == ':' || Line.back() == ' '))
        {
            Line.pop_back();
        }
        const std::string Advice = Str(Tag, "description");
        Line += (Line.empty() || Advice.empty() ? "" : ": ") + Advice;
        if (!Line.empty())
        {
            Out += (Out.empty() ? "" : "\n") + Line;
        }
    }
    return Out;
}

std::string ShortTime(const std::string& HhMmSs)
{
    int H = 0;
    int M = 0;
    if (sscanf(HhMmSs.c_str(), "%d:%d", &H, &M) < 1)
    {
        return HhMmSs;
    }
    const char* Suffix = H < 12 ? "am" : "pm";
    const int H12 = H % 12 == 0 ? 12 : H % 12;
    char Buf[16];
    if (M)
    {
        snprintf(Buf, sizeof(Buf), "%d:%02d%s", H12, M, Suffix);
    }
    else
    {
        snprintf(Buf, sizeof(Buf), "%d%s", H12, Suffix);
    }
    return Buf;
}

bool ParseWeather(const json& J, Weather& Out)
{
    if (!J.contains("current") || !J.contains("hourly") || !J.contains("daily"))
    {
        return false;
    }
    const json& C = J["current"];
    Out.Temp = Num(C["temperature_2m"]);
    Out.Code = int(Num(C["weather_code"]));
    Out.Wind = Num(C["wind_speed_10m"]);
    Out.Gust = Num(C["wind_gusts_10m"]);
    Out.WindDir = Num(C["wind_direction_10m"]);
    Out.Uv = Num(C["uv_index"]);
    Out.IsDay = Num(C["is_day"], 1) != 0;

    const json& D = J["daily"];
    const size_t Days = D["time"].size();
    for (size_t I = 0; I < Days; ++I)
    {
        DayWeather Day;
        Day.Name = DayName(D["time"][I].get<std::string>(), int(I));
        Day.Max = Num(D["temperature_2m_max"][I]);
        Day.Min = Num(D["temperature_2m_min"][I]);
        Day.Code = int(Num(D["weather_code"][I]));
        Day.RainChance = int(Num(D["precipitation_probability_max"][I]));
        Day.WindMax = Num(D["wind_speed_10m_max"][I]);
        Day.WindDir = Num(D["wind_direction_10m_dominant"][I]);
        Day.UvMax = Num(D["uv_index_max"][I]);
        Out.Days.push_back(Day);
    }

    const json& H = J["hourly"];
    const std::string Today = Days ? D["time"][0].get<std::string>() : LocalDate(std::time(nullptr));
    const std::string Tomorrow = Days > 1 ? D["time"][1].get<std::string>() : "";
    for (size_t I = 0; I < H["time"].size(); ++I)
    {
        const std::string Stamp = H["time"][I].get<std::string>();
        const bool IsToday = Stamp.compare(0, Today.size(), Today) == 0;
        const bool IsTomorrow = !Tomorrow.empty() && Stamp.compare(0, Tomorrow.size(), Tomorrow) == 0;
        if (!IsToday && !IsTomorrow)
        {
            continue;
        }
        HourWeather Hr;
        Hr.Hour = std::stoi(Stamp.substr(11, 2));
        Hr.Temp = Num(H["temperature_2m"][I]);
        Hr.Code = int(Num(H["weather_code"][I]));
        Hr.RainChance = int(Num(H["precipitation_probability"][I]));
        Hr.Wind = Num(H["wind_speed_10m"][I]);
        Hr.WindDir = Num(H["wind_direction_10m"][I]);
        Hr.Uv = Num(H["uv_index"][I]);
        Hr.IsDay = Num(H["is_day"][I], 1) != 0;
        (IsToday ? Out.Today : Out.Tomorrow).push_back(Hr);
    }
    Out.Valid = true;
    return true;
}

bool ParseSwim(const json& List, const json& Detail, const std::string& Slug, Swim& Out)
{
    if (!List.contains("locations") || !Detail.contains("alerts"))
    {
        return false;
    }
    for (const json& L : List["locations"])
    {
        if (L.value("slug", "") != Slug)
        {
            continue;
        }
        Out.Name = L.value("name", Slug);
        const json State = L.value("state", json::object());
        const std::string Q = State.value("quality", "");
        Out.Water = Q == "GREEN"                ? Quality::Green
                    : Q == "RED" || Q == "RED+" ? Quality::Red
                    : Q == "BLACK"              ? Quality::Black
                                                : Quality::Unknown;
        Out.Safety = State.value("safety", "");
    }

    for (const json& A : Detail["alerts"])
    {
        SwimAlert Alert;
        Alert.Title = Str(A, "title");
        Alert.Description = AlertDetail(A);
        Alert.WaterQuality = A.contains("type") && A["type"].value("category", "") == "WATER_QUALITY";
        Out.Alerts.push_back(Alert);
    }

    if (Detail.contains("forecasts") && Detail["forecasts"].contains("WATER_TEMPERATURE"))
    {
        const json& T = Detail["forecasts"]["WATER_TEMPERATURE"];
        if (!T.empty())
        {
            Out.WaterTemp = Num(T[0], -100);
        }
    }

    const std::string Today = LocalDate(std::time(nullptr));
    if (Detail.contains("patrols"))
    {
        for (const json& P : Detail["patrols"])
        {
            if (P.value("date", "") == Today)
            {
                Out.PatrolHours = ShortTime(P.value("from", "")) + " - " + ShortTime(P.value("to", ""));
                break;
            }
        }
    }
    Out.Updated = std::time(nullptr);
    Out.Valid = true;
    return true;
}
}

int Weather::SunscreenUntil() const
{
    int Until = -1;
    for (const HourWeather& Hr : Today)
    {
        if (Hr.Uv >= SunscreenUv)
        {
            Until = Hr.Hour + 1;
        }
    }
    return Until;
}

bool Swim::HasNotes() const
{
    if (!Safety.empty() && Safety != "NONE")
    {
        return true;
    }
    for (const SwimAlert& A : Alerts)
    {
        if (!A.WaterQuality)
        {
            return true;
        }
    }
    return false;
}

Location Location::Load()
{
    Location Out;
    std::ifstream File(LocationPath);
    std::string Line;
    while (std::getline(File, Line))
    {
        const size_t Eq = Line.find('=');
        if (Line.empty() || Line[0] == '#' || Eq == std::string::npos)
        {
            continue;
        }
        const std::string Key = Line.substr(0, Eq);
        const std::string Value = Line.substr(Eq + 1);
        if (Key == "swim")
        {
            Out.SwimSlug = Value;
        }
        else if (Key == "latitude")
        {
            Out.Latitude = Num(json(Value), Out.Latitude);
        }
        else if (Key == "longitude")
        {
            Out.Longitude = Num(json(Value), Out.Longitude);
        }
    }
    return Out;
}

void DataSource::Start()
{
    Where = Location::Load();
    Worker = std::thread([this] { Run(); });
}

void DataSource::Stop()
{
    Stopping = true;
    if (Worker.joinable())
    {
        Worker.join();
    }
}

std::shared_ptr<const Snapshot> DataSource::Latest() const
{
    std::lock_guard Guard(Lock);
    return Current;
}

void DataSource::Run()
{
    char Coords[96];
    snprintf(Coords, sizeof(Coords), "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f", Where.Latitude,
             Where.Longitude);
    const std::string WeatherUrl = Coords + std::string(WeatherQuery);
    const std::string DetailUrl = SwimDetailUrl + Where.SwimSlug;

    while (!Stopping)
    {
        auto Next = std::make_shared<Snapshot>(*Latest());
        bool WeatherOk = true;
        bool SwimOk = true;

        json Wx;
        Weather W;
        if (Fetch(WeatherUrl.c_str(), Wx) && ParseWeather(Wx, W))
        {
            Next->Wx = std::move(W);
        }
        else
        {
            WeatherOk = false;
        }

        json List;
        json Detail;
        Swim S;
        if (Fetch(SwimListUrl, List) && Fetch(DetailUrl.c_str(), Detail) && ParseSwim(List, Detail, Where.SwimSlug, S))
        {
            Next->Beach = std::move(S);
        }
        else
        {
            SwimOk = false;
        }
        const bool Ok = WeatherOk && SwimOk;
        Next->Online = WeatherOk || SwimOk;

        {
            std::lock_guard Guard(Lock);
            Current = Next;
        }
        ++Counter;

        const auto Until = std::chrono::steady_clock::now() + (Ok ? RefreshInterval : RetryInterval);
        while (!Stopping && std::chrono::steady_clock::now() < Until)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }
}
