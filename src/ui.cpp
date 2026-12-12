#include "ui.h"

#include "display.h"

#include <algorithm>
#include <cairo.h>
#include <cmath>
#include <ctime>
#include <optional>
#include <pango/pangocairo.h>
#include <string>

namespace
{
/** The overlay is laid out at 480x320 and drawn scaled up, centred on the screen. */
constexpr int W = 480;
constexpr int H = 320;
constexpr double LayoutScale = double(Display::Height) / H;
constexpr double LayoutLeft = (Display::Width - W * LayoutScale) / 2;

void ToLayout(cairo_t* Cr)
{
    cairo_translate(Cr, LayoutLeft, 0);
    cairo_scale(Cr, LayoutScale, LayoutScale);
}

int LayoutX(int ScreenX)
{
    return int((ScreenX - LayoutLeft) / LayoutScale);
}

int LayoutY(int ScreenY)
{
    return int(ScreenY / LayoutScale);
}
constexpr double Pi = 3.14159265358979;

constexpr auto FadeTime = std::chrono::milliseconds(220);
constexpr auto AutoClose = std::chrono::seconds(30);

struct Rgba
{
    double R, G, B, A;
};

constexpr Rgba White{1, 1, 1, 0.95};
constexpr Rgba Dim{1, 1, 1, 0.62};
constexpr Rgba Faint{1, 1, 1, 0.42};
constexpr Rgba RainBlue{0.49, 0.77, 1.0, 1};
constexpr Rgba SunYellow{1.0, 0.78, 0.25, 1};
constexpr Rgba WarnYellow{1.0, 0.79, 0.24, 1};
constexpr Rgba WarnInk{0.1, 0.08, 0.02, 1};
constexpr Rgba CloudWhite{0.96, 0.97, 1.0, 1};
constexpr Rgba CloudGrey{0.72, 0.76, 0.82, 1};
constexpr Rgba SwimGreen{0.2, 0.84, 0.48, 1};
constexpr Rgba SwimRed{1.0, 0.3, 0.3, 1};
constexpr Rgba SwimBlack{0.04, 0.04, 0.05, 1};
constexpr Rgba SwimGrey{0.6, 0.63, 0.66, 1};

/** How far down the weather column starts, leaving room for the clock. */
constexpr int WeatherTop = 40;

/** Tap targets for the HUD widgets. */
constexpr int WeatherHitRight = 180;
constexpr int WeatherHitBottom = 245;
constexpr int SwimHitLeft = W - 120;
constexpr int SwimHitBottom = 80;
constexpr int SettingsHitSize = 90;

constexpr const char* SettingsPath = "/etc/pieinthesky/display.conf";

void SetColor(cairo_t* Cr, Rgba C, double Alpha = 1)
{
    cairo_set_source_rgba(Cr, C.R, C.G, C.B, C.A * Alpha);
}

void RoundedRect(cairo_t* Cr, double X, double Y, double Wd, double Ht, double R)
{
    cairo_new_sub_path(Cr);
    cairo_arc(Cr, X + Wd - R, Y + R, R, -Pi / 2, 0);
    cairo_arc(Cr, X + Wd - R, Y + Ht - R, R, 0, Pi / 2);
    cairo_arc(Cr, X + R, Y + Ht - R, R, Pi / 2, Pi);
    cairo_arc(Cr, X + R, Y + R, R, Pi, 3 * Pi / 2);
    cairo_close_path(Cr);
}

enum class Weight
{
    Regular = PANGO_WEIGHT_NORMAL,
    Medium = PANGO_WEIGHT_MEDIUM,
    SemiBold = PANGO_WEIGHT_SEMIBOLD,
    Bold = PANGO_WEIGHT_BOLD,
};

/** A laid-out run of text that can be measured before it is drawn. */
class Text
{
public:
    Text(cairo_t* Cr, const std::string& Str, double Px, Weight Wt = Weight::Regular, int WrapWidth = -1, int MaxLines = 0)
    {
        Layout = pango_cairo_create_layout(Cr);
        PangoFontDescription* Font = pango_font_description_new();
        pango_font_description_set_family(Font, Px >= 24 ? "Inter Display" : "Inter");
        pango_font_description_set_weight(Font, PangoWeight(Wt));
        pango_font_description_set_absolute_size(Font, Px * PANGO_SCALE);
        pango_layout_set_font_description(Layout, Font);
        pango_font_description_free(Font);
        if (WrapWidth > 0)
        {
            pango_layout_set_width(Layout, WrapWidth * PANGO_SCALE);
            pango_layout_set_wrap(Layout, PANGO_WRAP_WORD_CHAR);
            if (MaxLines > 0)
            {
                pango_layout_set_height(Layout, -MaxLines);
                pango_layout_set_ellipsize(Layout, PANGO_ELLIPSIZE_END);
            }
        }
        pango_layout_set_text(Layout, Str.c_str(), -1);
        PangoRectangle Logical;
        pango_layout_get_pixel_extents(Layout, nullptr, &Logical);
        Width = Logical.width;
        Height = Logical.height;
    }
    ~Text() { g_object_unref(Layout); }
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;

    void Draw(cairo_t* Cr, double X, double Y, Rgba C, double Alpha = 1) const
    {
        cairo_move_to(Cr, X, Y);
        SetColor(Cr, C, Alpha);
        pango_cairo_show_layout(Cr, Layout);
    }

    void DrawCentered(cairo_t* Cr, double Cx, double Y, Rgba C, double Alpha = 1) const { Draw(Cr, Cx - Width / 2.0, Y, C, Alpha); }

    /** Draws with a soft dark halo so it stays legible straight over the video. */
    void DrawHalo(cairo_t* Cr, double X, double Y, Rgba C) const
    {
        cairo_save(Cr);
        cairo_move_to(Cr, X, Y);
        pango_cairo_layout_path(Cr, Layout);
        cairo_set_line_join(Cr, CAIRO_LINE_JOIN_ROUND);
        cairo_set_source_rgba(Cr, 0, 0, 0, 0.18);
        cairo_set_line_width(Cr, 6);
        cairo_stroke_preserve(Cr);
        cairo_set_source_rgba(Cr, 0, 0, 0, 0.28);
        cairo_set_line_width(Cr, 3);
        cairo_stroke(Cr);
        cairo_restore(Cr);
        Draw(Cr, X, Y, C);
    }

    int Width = 0;
    int Height = 0;

private:
    PangoLayout* Layout = nullptr;
};

// ---------------------------------------------------------------------------------------------------------
// Icons. Every icon is drawn in a box of side S centred on (Cx, Cy).

void Sun(cairo_t* Cr, double Cx, double Cy, double S)
{
    const double R = S * 0.2;
    cairo_set_line_cap(Cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(Cr, std::max(1.2, S * 0.06));
    SetColor(Cr, SunYellow);
    for (int I = 0; I < 8; ++I)
    {
        const double A = I * Pi / 4;
        cairo_move_to(Cr, Cx + std::cos(A) * R * 1.45, Cy + std::sin(A) * R * 1.45);
        cairo_line_to(Cr, Cx + std::cos(A) * R * 2.0, Cy + std::sin(A) * R * 2.0);
    }
    cairo_stroke(Cr);
    cairo_arc(Cr, Cx, Cy, R, 0, 2 * Pi);
    cairo_fill(Cr);
}

void Moon(cairo_t* Cr, double Cx, double Cy, double S)
{
    const double R = S * 0.28;
    cairo_push_group(Cr);
    cairo_set_source_rgba(Cr, 0.93, 0.92, 0.85, 1);
    cairo_arc(Cr, Cx, Cy, R, 0, 2 * Pi);
    cairo_fill(Cr);
    cairo_set_operator(Cr, CAIRO_OPERATOR_CLEAR);
    cairo_arc(Cr, Cx + R * 0.55, Cy - R * 0.4, R * 0.85, 0, 2 * Pi);
    cairo_fill(Cr);
    cairo_pop_group_to_source(Cr);
    cairo_paint(Cr);
}

void Cloud(cairo_t* Cr, double Cx, double Cy, double S, Rgba C)
{
    const double U = S / 10.0;
    cairo_push_group(Cr);
    cairo_set_source_rgba(Cr, 1, 1, 1, 1);
    cairo_arc(Cr, Cx - U * 2.0, Cy + U * 0.6, U * 1.9, 0, 2 * Pi);
    cairo_fill(Cr);
    cairo_arc(Cr, Cx + U * 0.4, Cy - U * 0.4, U * 2.6, 0, 2 * Pi);
    cairo_fill(Cr);
    cairo_arc(Cr, Cx + U * 2.6, Cy + U * 0.9, U * 1.6, 0, 2 * Pi);
    cairo_fill(Cr);
    RoundedRect(Cr, Cx - U * 3.9, Cy + U * 0.6, U * 8.1, U * 1.9, U * 0.95);
    cairo_fill(Cr);
    cairo_pop_group_to_source(Cr);
    cairo_pattern_t* Shape = cairo_get_source(Cr);
    cairo_pattern_reference(Shape);
    SetColor(Cr, C);
    cairo_mask(Cr, Shape);
    cairo_pattern_destroy(Shape);
}

void Drops(cairo_t* Cr, double Cx, double Cy, double S, int Count, Rgba C)
{
    const double U = S / 10.0;
    cairo_set_line_cap(Cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(Cr, std::max(1.3, U * 0.7));
    SetColor(Cr, C);
    for (int I = 0; I < Count; ++I)
    {
        const double X = Cx + (I - (Count - 1) / 2.0) * U * 2.2;
        cairo_move_to(Cr, X + U * 0.5, Cy + U * 3.1);
        cairo_line_to(Cr, X - U * 0.3, Cy + U * 4.6);
    }
    cairo_stroke(Cr);
}

void Flakes(cairo_t* Cr, double Cx, double Cy, double S)
{
    const double U = S / 10.0;
    SetColor(Cr, CloudWhite);
    for (int I = 0; I < 3; ++I)
    {
        const double X = Cx + (I - 1) * U * 2.4;
        const double Y = Cy + U * (I % 2 ? 4.4 : 3.6);
        cairo_arc(Cr, X, Y, U * 0.6, 0, 2 * Pi);
        cairo_fill(Cr);
    }
}

void Bolt(cairo_t* Cr, double Cx, double Cy, double S)
{
    const double U = S / 10.0;
    SetColor(Cr, SunYellow);
    cairo_move_to(Cr, Cx + U * 0.6, Cy + U * 1.6);
    cairo_line_to(Cr, Cx - U * 1.2, Cy + U * 3.6);
    cairo_line_to(Cr, Cx + U * 0.1, Cy + U * 3.6);
    cairo_line_to(Cr, Cx - U * 0.7, Cy + U * 5.2);
    cairo_line_to(Cr, Cx + U * 1.5, Cy + U * 2.9);
    cairo_line_to(Cr, Cx + U * 0.2, Cy + U * 2.9);
    cairo_close_path(Cr);
    cairo_fill(Cr);
}

void Fog(cairo_t* Cr, double Cx, double Cy, double S)
{
    const double U = S / 10.0;
    cairo_set_line_cap(Cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(Cr, U * 0.8);
    SetColor(Cr, CloudGrey);
    for (int I = 0; I < 3; ++I)
    {
        const double Y = Cy - U * 1.6 + I * U * 1.8;
        const double Off = I == 1 ? U * 0.8 : 0;
        cairo_move_to(Cr, Cx - U * 3.6 + Off, Y);
        cairo_line_to(Cr, Cx + U * 3.6 - (I == 1 ? 0 : U * 0.8), Y);
    }
    cairo_stroke(Cr);
}

/** WMO weather code icon. */
void WeatherIcon(cairo_t* Cr, int Code, bool IsDay, double Cx, double Cy, double S)
{
    cairo_save(Cr);
    auto Celestial = [&](double X, double Y, double Size) { IsDay ? Sun(Cr, X, Y, Size) : Moon(Cr, X, Y, Size); };
    const bool Rainy = (Code >= 51 && Code <= 67) || (Code >= 80 && Code <= 82);
    const bool Snowy = (Code >= 71 && Code <= 77) || Code == 85 || Code == 86;
    const bool Stormy = Code >= 95;
    if (Code == 0)
    {
        Celestial(Cx, Cy, S);
    }
    else if (Code == 1 || Code == 2)
    {
        Celestial(Cx - S * 0.14, Cy - S * 0.14, S * 0.85);
        Cloud(Cr, Cx + S * 0.08, Cy + S * 0.1, S * (Code == 1 ? 0.62 : 0.8), CloudWhite);
    }
    else if (Code == 3)
    {
        Cloud(Cr, Cx + S * 0.14, Cy - S * 0.12, S * 0.66, CloudGrey);
        Cloud(Cr, Cx - S * 0.04, Cy + S * 0.06, S * 0.86, CloudWhite);
    }
    else if (Code == 45 || Code == 48)
    {
        Fog(Cr, Cx, Cy, S);
    }
    else
    {
        Cloud(Cr, Cx, Cy - S * 0.12, S * 0.9, Stormy ? CloudGrey : CloudWhite);
        if (Stormy)
        {
            Bolt(Cr, Cx, Cy - S * 0.12, S);
        }
        else if (Snowy)
        {
            Flakes(Cr, Cx, Cy - S * 0.12, S);
        }
        else if (Rainy)
        {
            const int Count = Code <= 57 ? 2 : (Code == 65 || Code == 82) ? 4 : 3;
            Drops(Cr, Cx, Cy - S * 0.12, S, Count, RainBlue);
        }
    }
    cairo_restore(Cr);
}

/** Arrow showing where the wind blows to, given the meteorological direction it comes from. */
void WindArrow(cairo_t* Cr, double Cx, double Cy, double S, double FromDegrees, Rgba C)
{
    cairo_save(Cr);
    cairo_translate(Cr, Cx, Cy);
    cairo_rotate(Cr, (FromDegrees + 180) * Pi / 180);
    SetColor(Cr, C);
    cairo_move_to(Cr, 0, -S * 0.5);
    cairo_line_to(Cr, S * 0.36, S * 0.42);
    cairo_line_to(Cr, 0, S * 0.22);
    cairo_line_to(Cr, -S * 0.36, S * 0.42);
    cairo_close_path(Cr);
    cairo_fill(Cr);
    cairo_restore(Cr);
}

void Droplet(cairo_t* Cr, double Cx, double Cy, double S, Rgba C)
{
    SetColor(Cr, C);
    cairo_move_to(Cr, Cx, Cy - S * 0.5);
    cairo_curve_to(Cr, Cx + S * 0.1, Cy - S * 0.25, Cx + S * 0.36, Cy - S * 0.02, Cx + S * 0.36, Cy + S * 0.18);
    cairo_arc(Cr, Cx, Cy + S * 0.18, S * 0.36, 0, Pi);
    cairo_curve_to(Cr, Cx - S * 0.36, Cy - S * 0.02, Cx - S * 0.1, Cy - S * 0.25, Cx, Cy - S * 0.5);
    cairo_fill(Cr);
}

void Warning(cairo_t* Cr, double Cx, double Cy, double S)
{
    const double R = S * 0.12;
    cairo_save(Cr);
    cairo_set_line_join(Cr, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_width(Cr, R * 2);
    cairo_move_to(Cr, Cx, Cy - S * 0.42 + R);
    cairo_line_to(Cr, Cx + S * 0.5 - R, Cy + S * 0.42 - R);
    cairo_line_to(Cr, Cx - S * 0.5 + R, Cy + S * 0.42 - R);
    cairo_close_path(Cr);
    SetColor(Cr, WarnYellow);
    cairo_fill_preserve(Cr);
    cairo_stroke(Cr);
    SetColor(Cr, WarnInk);
    cairo_set_line_cap(Cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(Cr, S * 0.11);
    cairo_move_to(Cr, Cx, Cy - S * 0.12);
    cairo_line_to(Cr, Cx, Cy + S * 0.1);
    cairo_stroke(Cr);
    cairo_arc(Cr, Cx, Cy + S * 0.25, S * 0.065, 0, 2 * Pi);
    cairo_fill(Cr);
    cairo_restore(Cr);
}

/** Wi-Fi fan with a slash through it. */
void Offline(cairo_t* Cr, double Cx, double Cy, double S)
{
    cairo_save(Cr);
    const double Base = Cy + S * 0.32;
    cairo_set_line_cap(Cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(Cr, S * 0.12);
    SetColor(Cr, White);
    for (int I = 1; I <= 3; ++I)
    {
        cairo_new_sub_path(Cr);
        cairo_arc(Cr, Cx, Base, S * 0.2 * I, -Pi * 0.75, -Pi * 0.25);
    }
    cairo_stroke(Cr);
    cairo_arc(Cr, Cx, Base, S * 0.08, 0, 2 * Pi);
    cairo_fill(Cr);
    // A dark band under the slash separates it from the arcs it crosses.
    cairo_move_to(Cr, Cx - S * 0.42, Cy - S * 0.42);
    cairo_line_to(Cr, Cx + S * 0.42, Cy + S * 0.42);
    cairo_set_source_rgba(Cr, 0, 0, 0, 0.55);
    cairo_set_line_width(Cr, S * 0.26);
    cairo_stroke_preserve(Cr);
    SetColor(Cr, White);
    cairo_set_line_width(Cr, S * 0.12);
    cairo_stroke(Cr);
    cairo_restore(Cr);
}

Rgba QualityColor(Quality Q)
{
    switch (Q)
    {
    case Quality::Green: return SwimGreen;
    case Quality::Red: return SwimRed;
    case Quality::Black: return SwimBlack;
    default: return SwimGrey;
    }
}

const char* QualityText(Quality Q)
{
    switch (Q)
    {
    case Quality::Green: return "Good for swimming";
    case Quality::Red: return "Swimming not advised";
    case Quality::Black: return "Very high risk - don't swim";
    default: return "No water quality data";
    }
}

void QualityDot(cairo_t* Cr, Quality Q, double Cx, double Cy, double R)
{
    cairo_arc(Cr, Cx, Cy, R + 2.5, 0, 2 * Pi);
    cairo_set_source_rgba(Cr, 0, 0, 0, 0.25);
    cairo_fill(Cr);
    cairo_arc(Cr, Cx, Cy, R, 0, 2 * Pi);
    SetColor(Cr, QualityColor(Q));
    cairo_fill_preserve(Cr);
    cairo_set_line_width(Cr, 2);
    cairo_set_source_rgba(Cr, 1, 1, 1, Q == Quality::Black ? 0.9 : 0.55);
    cairo_stroke(Cr);
}

std::string Compass(double Degrees)
{
    static const char* Points[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return Points[int(std::lround(Degrees / 45.0)) % 8];
}

std::string Deg(double T)
{
    return std::to_string(int(std::lround(T))) + "°";
}

std::string HourLabel(int H)
{
    const int H12 = H % 12 == 0 ? 12 : H % 12;
    return std::to_string(H12) + (H < 12 ? "am" : "pm");
}

std::string SentenceCase(std::string S)
{
    for (size_t I = 0; I < S.size(); ++I)
    {
        S[I] = I == 0 ? char(std::toupper(S[I])) : S[I] == '_' ? ' ' : char(std::tolower(S[I]));
    }
    return S;
}

void PanelBackground(cairo_t* Cr, double X, double Y, double Wd, double Ht)
{
    RoundedRect(Cr, X, Y, Wd, Ht, 18);
    cairo_set_source_rgba(Cr, 0.05, 0.07, 0.11, 0.6);
    cairo_fill_preserve(Cr);
    cairo_set_line_width(Cr, 1);
    cairo_set_source_rgba(Cr, 1, 1, 1, 0.12);
    cairo_stroke(Cr);
}

// ---------------------------------------------------------------------------------------------------------

/** Soft dark glow behind an icon so it stays legible over bright video. */
void IconHalo(cairo_t* Cr, double Cx, double Cy, double R)
{
    cairo_save(Cr);
    cairo_pattern_t* Glow = cairo_pattern_create_radial(Cx, Cy, R * 0.15, Cx, Cy, R);
    cairo_pattern_add_color_stop_rgba(Glow, 0, 0, 0, 0, 0.24);
    cairo_pattern_add_color_stop_rgba(Glow, 1, 0, 0, 0, 0);
    cairo_set_source(Cr, Glow);
    cairo_arc(Cr, Cx, Cy, R, 0, 2 * Pi);
    cairo_fill(Cr);
    cairo_pattern_destroy(Glow);
    cairo_restore(Cr);
}

/** Today's 3-hourly timeline, or tomorrow's once today's last slot has passed. */
std::vector<std::pair<const HourWeather*, bool>> TimelineSlots(const Weather& Wx)
{
    std::time_t Now = std::time(nullptr);
    std::tm Tm{};
    localtime_r(&Now, &Tm);
    const bool UseTomorrow = Tm.tm_hour >= 21 && !Wx.Tomorrow.empty();
    const auto& Hours = UseTomorrow ? Wx.Tomorrow : Wx.Today;
    std::vector<std::pair<const HourWeather*, bool>> Slots;
    for (int Hour = 6; Hour <= 21; Hour += 3)
    {
        auto It = std::find_if(Hours.begin(), Hours.end(), [&](const HourWeather& Hw) { return Hw.Hour == Hour; });
        if (It != Hours.end())
        {
            Slots.push_back({&*It, !UseTomorrow && Tm.tm_hour >= Hour + 3});
        }
    }
    return Slots;
}

int LocalHour()
{
    const std::time_t Now = std::time(nullptr);
    std::tm Tm{};
    localtime_r(&Now, &Tm);
    return Tm.tm_hour;
}

/** UV now and today's peak, right-aligned to Right. */
void DrawUv(cairo_t* Cr, const Weather& Wx, double Right, double Cy)
{
    Text Now(Cr, "UV " + std::to_string(int(std::lround(Wx.Uv))), 14, Weight::Medium);
    std::optional<Text> Peak;
    if (!Wx.Days.empty())
    {
        Peak.emplace(Cr, "  ·  peak " + std::to_string(int(std::lround(Wx.Days[0].UvMax))), 14, Weight::Medium);
    }
    const double X = Right - Now.Width - (Peak ? Peak->Width : 0);

    cairo_save(Cr);
    IconHalo(Cr, X - 14, Cy, 12);
    Sun(Cr, X - 14, Cy, 18);
    cairo_restore(Cr);

    Now.DrawHalo(Cr, X, Cy - 9, White);
    if (Peak)
    {
        Peak->DrawHalo(Cr, X + Now.Width, Cy - 9, Dim);
    }
}

/** The highest UV from now to the end of today. */
double UvAhead(const Weather& Wx, int Hour)
{
    double Max = Wx.Uv;
    for (const HourWeather& Hr : Wx.Today)
    {
        if (Hr.Hour >= Hour)
        {
            Max = std::max(Max, Hr.Uv);
        }
    }
    return Max;
}

/** Sunscreen pill the height of the water-quality dot, ending at Right, coloured by Uv. Returns its left edge. */
double SpfBadge(cairo_t* Cr, double Right, double Cy, double Ht, double Uv)
{
    struct
    {
        Rgba Fill, Ink;
    } const Bands[] = {
        {WarnYellow, WarnInk},                       // 6 to 7
        {{1.0, 0.55, 0.15, 1}, WarnInk},             // 8 to 9
        {{0.9, 0.2, 0.18, 1}, {1, 1, 1, 1}},         // 10
        {{0.6, 0.3, 0.85, 1}, {1, 1, 1, 1}},         // 11+
    };
    const int Rounded = int(std::lround(Uv));
    const auto& Band = Bands[Rounded >= 11 ? 3 : Rounded >= 10 ? 2 : Rounded >= 8 ? 1 : 0];

    Text Spf(Cr, "SPF", 17, Weight::Bold);
    const double Wd = Spf.Width + Ht * 0.6;
    RoundedRect(Cr, Right - Wd - 2.5, Cy - Ht / 2 - 2.5, Wd + 5, Ht + 5, Ht / 2 + 2.5);
    cairo_set_source_rgba(Cr, 0, 0, 0, 0.25);
    cairo_fill(Cr);
    RoundedRect(Cr, Right - Wd, Cy - Ht / 2, Wd, Ht, Ht / 2);
    SetColor(Cr, Band.Fill);
    cairo_fill(Cr);
    Spf.Draw(Cr, Right - Wd + (Wd - Spf.Width) / 2, Cy - Spf.Height / 2.0, Band.Ink);
    return Right - Wd;
}

/** 24-hour New Zealand time, following daylight saving through the service's TZ. */
void DrawClock(cairo_t* Cr)
{
    const std::time_t Now = std::time(nullptr);
    std::tm Tm{};
    localtime_r(&Now, &Tm);
    char Buf[8];
    strftime(Buf, sizeof(Buf), "%H:%M", &Tm);
    Text Time(Cr, Buf, 34, Weight::SemiBold);
    Time.DrawHalo(Cr, 14, 6, White);
}

void DrawHud(cairo_t* Cr, const Snapshot& S)
{
    DrawClock(Cr);

    const Weather& Wx = S.Wx;
    if (Wx.Valid)
    {
        cairo_save(Cr);
        cairo_translate(Cr, 0, WeatherTop);

        // Now.
        IconHalo(Cr, 34, 32, 30);
        WeatherIcon(Cr, Wx.Code, Wx.IsDay, 34, 32, 44);
        Text Temp(Cr, Deg(Wx.Temp), 34, Weight::SemiBold);
        Temp.DrawHalo(Cr, 62, 9, White);

        Text Wind(Cr, std::to_string(int(std::lround(Wx.Wind))) + " km/h " + Compass(Wx.WindDir), 14, Weight::Medium);
        IconHalo(Cr, 22, 68, 12);
        WindArrow(Cr, 22, 68, 13, Wx.WindDir, White);
        Wind.DrawHalo(Cr, 36, 59, White);

        // The next two days, each smaller than the last so their order reads without labels.
        struct
        {
            double Cy, Icon, Text;
            Rgba Color;
        } const Next[] = {{116, 32, 22, White}, {158, 24, 16, Dim}};
        for (int I = 0; I < 2 && I + 1 < int(Wx.Days.size()); ++I)
        {
            const DayWeather& D = Wx.Days[I + 1];
            const double Cx = 14 + Next[I].Icon / 2;
            IconHalo(Cr, Cx, Next[I].Cy, Next[I].Icon * 0.7);
            WeatherIcon(Cr, D.Code, true, Cx, Next[I].Cy, Next[I].Icon);
            Text Hi(Cr, Deg(D.Max), Next[I].Text, Weight::SemiBold);
            Hi.DrawHalo(Cr, Cx + Next[I].Icon / 2 + 6, Next[I].Cy - Hi.Height / 2.0, Next[I].Color);
        }

        cairo_restore(Cr);

        // Today through the day, down the right edge.
        const auto Slots = TimelineSlots(Wx);
        for (size_t I = 0; I < Slots.size(); ++I)
        {
            const HourWeather& Hw = *Slots[I].first;
            const double A = Slots[I].second ? 0.45 : 1.0;
            const double Cy = 100 + I * 37;
            cairo_push_group(Cr);
            Text Time(Cr, HourLabel(Hw.Hour), 12, Weight::SemiBold);
            Time.DrawHalo(Cr, W - 82 - Time.Width, Cy - Time.Height / 2.0, Dim);
            IconHalo(Cr, W - 60, Cy, 18);
            WeatherIcon(Cr, Hw.Code, Hw.IsDay, W - 60, Cy, 26);
            Text T(Cr, Deg(Hw.Temp), 15, Weight::SemiBold);
            T.DrawHalo(Cr, W - 42, Cy - T.Height / 2.0, White);
            cairo_pop_group_to_source(Cr);
            cairo_paint_with_alpha(Cr, A);
        }
    }

    const Swim& Sw = S.Beach;
    QualityDot(Cr, Sw.Valid ? Sw.Water : Quality::Unknown, W - 29, 29, 19);
    double Left = W - 68;
    const int Hour = LocalHour();
    if (Wx.Valid && Wx.SunscreenUntil() > Hour)
    {
        Left = SpfBadge(Cr, W - 58, 29, 38, UvAhead(Wx, Hour)) - 30;
    }
    if (Wx.Valid)
    {
        DrawUv(Cr, Wx, W - 16, 70);
    }
    if (Sw.HasNotes())
    {
        Warning(Cr, Left, 29, 20);
        Left -= 34;
    }
    if (!S.Online)
    {
        IconHalo(Cr, Left, 29, 20);
        Offline(Cr, Left, 29, 24);
    }
}

void DrawWeatherPanel(cairo_t* Cr, const Snapshot& S)
{
    const Weather& Wx = S.Wx;
    PanelBackground(Cr, 8, 8, W - 16, H - 16);
    if (!Wx.Valid)
    {
        Text Msg(Cr, "Waiting for weather...", 16, Weight::Medium);
        Msg.DrawCentered(Cr, W / 2.0, H / 2.0 - 10, Dim);
        return;
    }

    // The week.
    const int Count = std::min<int>(int(Wx.Days.size()), 7);
    const double ColW = (W - 16) / double(std::max(Count, 1));
    for (int I = 0; I < Count; ++I)
    {
        const DayWeather& D = Wx.Days[I];
        const double Cx = 8 + ColW * (I + 0.5);
        Text Name(Cr, D.Name, 12, Weight::SemiBold);
        Name.DrawCentered(Cr, Cx, 18, I == 0 ? White : Dim);
        WeatherIcon(Cr, D.Code, true, Cx, 54, 34);

        Text Hi(Cr, Deg(D.Max), 16, Weight::SemiBold);
        Hi.DrawCentered(Cr, Cx, 74, White);
        Text Lo(Cr, Deg(D.Min), 12, Weight::Regular);
        Lo.DrawCentered(Cr, Cx, 94, Faint);

        if (D.RainChance >= 10)
        {
            Text Rain(Cr, std::to_string(D.RainChance) + "%", 11, Weight::Medium);
            Rain.DrawCentered(Cr, Cx, 110, RainBlue);
        }
        Text Wind(Cr, std::to_string(int(std::lround(D.WindMax))), 11, Weight::Medium);
        WindArrow(Cr, Cx - Wind.Width / 2.0 - 4, 133, 10, D.WindDir, Dim);
        Wind.Draw(Cr, Cx - Wind.Width / 2.0 + 4, 126, Dim);
    }

    cairo_set_source_rgba(Cr, 1, 1, 1, 0.1);
    cairo_rectangle(Cr, 28, 146, W - 56, 1);
    cairo_fill(Cr);

    // Today, every two hours from 6am to 10pm.
    std::time_t Now = std::time(nullptr);
    std::tm Tm{};
    localtime_r(&Now, &Tm);
    constexpr int FirstHour = 6;
    constexpr int Step = 2;
    constexpr int Columns = 9;
    const double HourW = (W - 32) / double(Columns);
    for (int C = 0; C < Columns; ++C)
    {
        const int Hour = FirstHour + C * Step;
        auto It = std::find_if(Wx.Today.begin(), Wx.Today.end(), [&](const HourWeather& Hw) { return Hw.Hour == Hour; });
        if (It == Wx.Today.end())
        {
            continue;
        }
        const double Cx = 16 + HourW * (C + 0.5);
        const bool Current = Tm.tm_hour >= Hour && Tm.tm_hour < Hour + Step;
        const bool Past = Tm.tm_hour >= Hour + Step;
        const double A = Past ? 0.4 : 1.0;
        if (Current)
        {
            RoundedRect(Cr, Cx - HourW / 2 + 2, 150, HourW - 4, 152, 12);
            cairo_set_source_rgba(Cr, 1, 1, 1, 0.09);
            cairo_fill(Cr);
        }
        Text Time(Cr, Current ? "Now" : HourLabel(Hour), 11, Weight::SemiBold);
        Time.DrawCentered(Cr, Cx, 158, Current ? White : Dim, A);

        cairo_push_group(Cr);
        WeatherIcon(Cr, It->Code, It->IsDay, Cx, 192, 30);
        cairo_pop_group_to_source(Cr);
        cairo_paint_with_alpha(Cr, A);

        Text Temp(Cr, Deg(It->Temp), 16, Weight::SemiBold);
        Temp.DrawCentered(Cr, Cx, 214, White, A);

        if (It->RainChance >= 10)
        {
            Text Rain(Cr, std::to_string(It->RainChance) + "%", 11, Weight::Medium);
            Rain.DrawCentered(Cr, Cx, 238, RainBlue, A);
        }

        cairo_push_group(Cr);
        WindArrow(Cr, Cx, 266, 12, It->WindDir, Dim);
        cairo_pop_group_to_source(Cr);
        cairo_paint_with_alpha(Cr, A);
        Text Wind(Cr, std::to_string(int(std::lround(It->Wind))), 11, Weight::Medium);
        Wind.DrawCentered(Cr, Cx, 276, Dim, A);
    }
    Text Unit(Cr, "km/h", 9, Weight::Medium);
    Unit.Draw(Cr, W - 22 - Unit.Width, 292, Faint);
}

void DrawSwimPanel(cairo_t* Cr, const Snapshot& S)
{
    const Swim& Sw = S.Beach;
    constexpr int CardW = 300;
    constexpr int Pad = 16;
    constexpr int TextW = CardW - Pad * 2;
    const double X0 = W - 8 - CardW;
    const double Y0 = 8;

    Text Title(Cr, Sw.Name.empty() ? "Beach" : Sw.Name, 20, Weight::SemiBold);
    Text Status(Cr, Sw.Valid ? QualityText(Sw.Water) : "Waiting for Safe Swim...", 14, Weight::Medium);

    std::string Info;
    if (Sw.WaterTemp > -50)
    {
        Info = "Water " + Deg(Sw.WaterTemp);
    }
    const std::string Patrol = Sw.PatrolHours.empty() ? "No lifeguards today" : "Lifeguards " + Sw.PatrolHours;
    Info += (Info.empty() ? "" : "   ·   ") + Patrol;
    Text InfoText(Cr, Info, 12, Weight::Regular, TextW);

    struct Note
    {
        std::unique_ptr<Text> Heading;
        std::unique_ptr<Text> Body;
    };
    std::vector<Note> Notes;
    // A safety alert says the same as the bare level and gives the reason too.
    const bool HasSafetyAlert = std::any_of(Sw.Alerts.begin(), Sw.Alerts.end(), [](const SwimAlert& A) { return !A.WaterQuality; });
    if (!HasSafetyAlert && !Sw.Safety.empty() && Sw.Safety != "NONE")
    {
        Notes.push_back({std::make_unique<Text>(Cr, SentenceCase(Sw.Safety), 13, Weight::SemiBold, TextW - 24), nullptr});
    }
    for (const SwimAlert& A : Sw.Alerts)
    {
        if (Notes.size() >= 3)
        {
            break;
        }
        Notes.push_back({std::make_unique<Text>(Cr, A.Title, 13, Weight::SemiBold, TextW - 24, 2),
                         A.Description.empty() ? nullptr : std::make_unique<Text>(Cr, A.Description, 11.5, Weight::Regular, TextW - 24, 4)});
    }

    char Stamp[32] = "";
    if (Sw.Updated)
    {
        std::tm Tm{};
        localtime_r(&Sw.Updated, &Tm);
        strftime(Stamp, sizeof(Stamp), "Updated %-I:%M%p", &Tm);
    }
    Text Footer(Cr, Stamp, 10, Weight::Regular);

    double Ht = Pad + Title.Height + 2 + Status.Height + 10 + InfoText.Height;
    for (const Note& N : Notes)
    {
        Ht += 14 + N.Heading->Height + (N.Body ? 2 + N.Body->Height : 0);
    }
    Ht += 12 + Footer.Height + Pad;
    Ht = std::min<double>(Ht, H - 16);

    PanelBackground(Cr, X0, Y0, CardW, Ht);
    cairo_save(Cr);
    RoundedRect(Cr, X0, Y0, CardW, Ht, 18);
    cairo_clip(Cr);

    const Quality Q = Sw.Valid ? Sw.Water : Quality::Unknown;
    double Y = Y0 + Pad;
    QualityDot(Cr, Q, X0 + Pad + 9, Y + Title.Height / 2.0 + 1, 9);
    Title.Draw(Cr, X0 + Pad + 26, Y, White);
    Y += Title.Height + 2;
    Status.Draw(Cr, X0 + Pad, Y, Q == Quality::Black || Q == Quality::Unknown ? White : QualityColor(Q));
    Y += Status.Height + 10;
    InfoText.Draw(Cr, X0 + Pad, Y, Dim);
    Y += InfoText.Height;

    for (const Note& N : Notes)
    {
        Y += 14;
        Warning(Cr, X0 + Pad + 8, Y + 9, 16);
        N.Heading->Draw(Cr, X0 + Pad + 24, Y, White);
        Y += N.Heading->Height;
        if (N.Body)
        {
            Y += 2;
            N.Body->Draw(Cr, X0 + Pad + 24, Y, Dim);
            Y += N.Body->Height;
        }
    }
    Y += 12;
    Footer.Draw(Cr, X0 + Pad, Y, Faint);
    cairo_restore(Cr);
}

/** Geometry of the display settings card and its two sliders. */
struct SettingsLayout
{
    static constexpr double CardW = 360;
    static constexpr double CardH = 260;
    static constexpr double X0 = (W - CardW) / 2;
    static constexpr double Y0 = (H - CardH) / 2;
    static constexpr double TrackX0 = X0 + 24;
    static constexpr double TrackX1 = X0 + CardW - 24;
    static constexpr int MinBrightness = 10;
    static constexpr int MaxDimmed = 30;

    static double TrackY(int Slider) { return Y0 + 88 + Slider * 64; }

    /** Day and night stay bright enough to read; the dimmed level goes down to off. */
    static int Min(int Slider) { return Slider == 2 ? 0 : MinBrightness; }
    static int Max(int Slider) { return Slider == 2 ? MaxDimmed : 100; }

    static int ValueAt(int Slider, double X)
    {
        const double T = std::clamp((X - TrackX0) / (TrackX1 - TrackX0), 0.0, 1.0);
        return int(std::lround(Min(Slider) + T * (Max(Slider) - Min(Slider))));
    }
};

void DrawSlider(cairo_t* Cr, int Index, const char* Label, int Value, bool Active)
{
    using L = SettingsLayout;
    const double Y = L::TrackY(Index);
    Text Name(Cr, Label, 13, Weight::SemiBold);
    Name.Draw(Cr, L::TrackX0, Y - 30, Active ? White : Dim);
    Text Pct(Cr, Value == 0 ? "Off" : std::to_string(Value) + "%", 13, Weight::Medium);
    Pct.Draw(Cr, L::TrackX1 - Pct.Width, Y - 30, Active ? White : Dim);

    const double T = (Value - L::Min(Index)) / double(L::Max(Index) - L::Min(Index));
    const double Knob = L::TrackX0 + T * (L::TrackX1 - L::TrackX0);
    cairo_set_line_cap(Cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(Cr, 6);
    cairo_set_source_rgba(Cr, 1, 1, 1, 0.15);
    cairo_move_to(Cr, L::TrackX0, Y);
    cairo_line_to(Cr, L::TrackX1, Y);
    cairo_stroke(Cr);
    SetColor(Cr, SunYellow, Active ? 1 : 0.7);
    cairo_move_to(Cr, L::TrackX0, Y);
    cairo_line_to(Cr, Knob, Y);
    cairo_stroke(Cr);
    cairo_arc(Cr, Knob, Y, 11, 0, 2 * Pi);
    cairo_set_source_rgba(Cr, 1, 1, 1, 1);
    cairo_fill(Cr);
}

void DrawSettingsPanel(cairo_t* Cr, const DisplaySettings& Prefs, int ActiveSlider)
{
    using L = SettingsLayout;
    PanelBackground(Cr, L::X0, L::Y0, L::CardW, L::CardH);
    Text Title(Cr, "Display", 18, Weight::SemiBold);
    Title.Draw(Cr, L::X0 + 24, L::Y0 + 18, White);
    DrawSlider(Cr, 0, "Brightness", Prefs.Day, ActiveSlider == 0);
    DrawSlider(Cr, 1, "Night  ·  10pm - 7am", Prefs.Night, ActiveSlider == 1);
    DrawSlider(Cr, 2, "Dimmed  ·  tap centre to toggle", Prefs.Dimmed, ActiveSlider == 2);
}

template <typename F>
std::shared_ptr<const Layer> Render(F&& Draw)
{
    cairo_surface_t* Surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, Display::Width, Display::Height);
    cairo_t* Cr = cairo_create(Surface);
    ToLayout(Cr);
    cairo_font_options_t* Options = cairo_font_options_create();
    cairo_font_options_set_antialias(Options, CAIRO_ANTIALIAS_GRAY);
    cairo_font_options_set_hint_style(Options, CAIRO_HINT_STYLE_SLIGHT);
    cairo_set_font_options(Cr, Options);
    cairo_font_options_destroy(Options);

    Draw(Cr);

    cairo_destroy(Cr);
    cairo_surface_flush(Surface);
    auto L = Layer::FromArgb(cairo_image_surface_get_data(Surface), cairo_image_surface_get_stride(Surface));
    cairo_surface_destroy(Surface);
    return L;
}

bool IsNight()
{
    const std::time_t Now = std::time(nullptr);
    std::tm Tm{};
    localtime_r(&Now, &Tm);
    return Tm.tm_hour >= 22 || Tm.tm_hour < 7;
}
}

void Ui::SavePreview(const char* Path, const uint16_t* Frame, const Snapshot& Data, View Which)
{
    cairo_surface_t* Surface = cairo_image_surface_create(CAIRO_FORMAT_RGB24, Display::Width, Display::Height);
    uint8_t* Pixels = cairo_image_surface_get_data(Surface);
    const int Stride = cairo_image_surface_get_stride(Surface);
    for (int Y = 0; Y < Display::Height; ++Y)
    {
        uint32_t* Row = reinterpret_cast<uint32_t*>(Pixels + size_t(Y) * Stride);
        for (int X = 0; X < Display::Width; ++X)
        {
            const uint16_t P = Frame[size_t(Y) * Display::Width + X];
            Row[X] = uint32_t((P >> 11) << 3) << 16 | uint32_t(((P >> 5) & 63) << 2) << 8 | uint32_t((P & 31) << 3);
        }
    }
    cairo_surface_mark_dirty(Surface);
    cairo_t* Cr = cairo_create(Surface);
    ToLayout(Cr);
    if (Which == View::Hud)
    {
        DrawHud(Cr, Data);
    }
    else if (Which == View::Weather)
    {
        DrawWeatherPanel(Cr, Data);
    }
    else if (Which == View::Swim)
    {
        DrawSwimPanel(Cr, Data);
    }
    else
    {
        DrawSettingsPanel(Cr, DisplaySettings{}, 0);
    }
    cairo_destroy(Cr);
    cairo_surface_write_to_png(Surface, Path);
    cairo_surface_destroy(Surface);
}

void Ui::Start(DataSource& From)
{
    Source = &From;
    if (FILE* F = fopen(SettingsPath, "r"))
    {
        int Day = 0;
        int Night = 0;
        int Dimmed = 0;
        const int Read = fscanf(F, "%d %d %d", &Day, &Night, &Dimmed);
        if (Read >= 2)
        {
            Prefs.Day = std::clamp(Day, SettingsLayout::MinBrightness, 100);
            Prefs.Night = std::clamp(Night, SettingsLayout::MinBrightness, 100);
        }
        if (Read == 3)
        {
            Prefs.Dimmed = std::clamp(Dimmed, 0, SettingsLayout::MaxDimmed);
        }
        fclose(F);
    }
    Worker = std::thread([this] { Run(); });
}

void Ui::Stop()
{
    {
        std::lock_guard Guard(Lock);
        Stopping = true;
    }
    Wake.notify_all();
    if (Worker.joinable())
    {
        Worker.join();
    }
}

void Ui::SavePrefs()
{
    if (FILE* F = fopen(SettingsPath, "w"))
    {
        fprintf(F, "%d %d %d\n", Prefs.Day, Prefs.Night, Prefs.Dimmed);
        fclose(F);
    }
}

void Ui::SetSlider(int Slider, int X)
{
    int* Values[] = {&Prefs.Day, &Prefs.Night, &Prefs.Dimmed};
    *Values[Slider] = SettingsLayout::ValueAt(Slider, X);
    ActiveSlider = Slider;
    ++PrefsVersion;
}

void Ui::Press(int ScreenX, int ScreenY)
{
    const int X = LayoutX(ScreenX);
    const int Y = LayoutY(ScreenY);
    {
        std::lock_guard Guard(Lock);
        LastInput = Clock::now();
        using L = SettingsLayout;
        if (DimmedOn)
        {
            // The waking tap only wakes, so nothing opens by accident in the dark.
            DimmedOn = false;
        }
        else if (Requested == View::Settings)
        {
            const bool InCard = X >= L::X0 && X < L::X0 + L::CardW && Y >= L::Y0 && Y < L::Y0 + L::CardH;
            if (!InCard)
            {
                Requested = View::Hud;
                SavePrefs();
            }
            for (int I = 0; InCard && I < 3; ++I)
            {
                if (std::abs(Y - L::TrackY(I)) < 26 && X > L::TrackX0 - 20 && X < L::TrackX1 + 20)
                {
                    Dragging = I;
                    SetSlider(I, X);
                }
            }
        }
        else if (Requested != View::Hud)
        {
            Requested = View::Hud;
        }
        else if (X < WeatherHitRight && Y < WeatherHitBottom)
        {
            Requested = View::Weather;
        }
        else if (X >= SwimHitLeft && Y < SwimHitBottom)
        {
            Requested = View::Swim;
        }
        else if (X >= SwimHitLeft)
        {
            Requested = View::Weather;
        }
        else if (X < SettingsHitSize && Y >= H - SettingsHitSize)
        {
            Requested = View::Settings;
            ActiveSlider = IsNight() ? 1 : 0;
        }
        else if (X >= WeatherHitRight)
        {
            DimmedOn = true;
        }
    }
    Wake.notify_all();
}

void Ui::Move(int ScreenX, int)
{
    const int X = LayoutX(ScreenX);
    {
        std::lock_guard Guard(Lock);
        if (Dragging < 0)
        {
            return;
        }
        LastInput = Clock::now();
        SetSlider(Dragging, X);
    }
    Wake.notify_all();
}

void Ui::Release()
{
    std::lock_guard Guard(Lock);
    if (Dragging >= 0)
    {
        Dragging = -1;
        SavePrefs();
    }
}

int Ui::Brightness()
{
    std::lock_guard Guard(Lock);
    if (DimmedOn)
    {
        return Prefs.Dimmed * 256 / 100;
    }
    // While the panel is open, preview the day or night slider being adjusted; previewing the dimmed level could hide the panel.
    const int Slider = Requested == View::Settings && ActiveSlider < 2 ? ActiveSlider : (IsNight() ? 1 : 0);
    return (Slider == 0 ? Prefs.Day : Prefs.Night) * 256 / 100;
}

std::vector<std::pair<const Layer*, int>> Ui::Layers(Clock::time_point Now, std::vector<std::shared_ptr<const Layer>>& Holders)
{
    std::lock_guard Guard(Lock);
    Holders = {Hud, Panel};
    const double T = std::clamp(std::chrono::duration<double>(Now - ShownAt) / FadeTime, 0.0, 1.0);
    const double Eased = T * T * (3 - 2 * T);
    const double PanelOpacity = Shown == View::Hud ? 1 - Eased : Eased;
    return {{Hud.get(), int(std::lround((1 - PanelOpacity) * 256))}, {Panel.get(), int(std::lround(PanelOpacity * 256))}};
}

void Ui::Run()
{
    unsigned DrawnVersion = ~0u;
    unsigned DrawnPrefs = ~0u;
    View DrawnView = View::Hud;
    std::time_t DrawnMinute = 0;

    std::unique_lock Guard(Lock);
    while (!Stopping)
    {
        const auto Now = Clock::now();
        if (Requested != View::Hud && Dragging < 0 && Now - LastInput > AutoClose)
        {
            if (Requested == View::Settings)
            {
                SavePrefs();
            }
            Requested = View::Hud;
        }

        const unsigned Version = Source->Version();
        const std::time_t Minute = std::time(nullptr) / 60;
        const View Want = Requested;
        const bool PrefsChanged = Want == View::Settings && PrefsVersion != DrawnPrefs;
        if (Version != DrawnVersion || Want != DrawnView || PrefsChanged || Minute != DrawnMinute)
        {
            const DisplaySettings PrefsCopy = Prefs;
            const int Active = ActiveSlider;
            DrawnPrefs = PrefsVersion;
            Guard.unlock();
            const auto Snap = Source->Latest();
            auto NewHud = Render([&](cairo_t* Cr) { DrawHud(Cr, *Snap); });
            std::shared_ptr<const Layer> NewPanel;
            if (Want == View::Weather)
            {
                NewPanel = Render([&](cairo_t* Cr) { DrawWeatherPanel(Cr, *Snap); });
            }
            else if (Want == View::Swim)
            {
                NewPanel = Render([&](cairo_t* Cr) { DrawSwimPanel(Cr, *Snap); });
            }
            else if (Want == View::Settings)
            {
                NewPanel = Render([&](cairo_t* Cr) { DrawSettingsPanel(Cr, PrefsCopy, Active); });
            }
            Guard.lock();

            Hud = NewHud;
            // Closing keeps the old panel so it can fade out.
            if (NewPanel)
            {
                Panel = NewPanel;
            }
            if (Want != Shown)
            {
                Shown = Want;
                ShownAt = Clock::now();
            }
            DrawnVersion = Version;
            DrawnView = Want;
            DrawnMinute = Minute;
            continue;
        }
        Wake.wait_for(Guard, std::chrono::milliseconds(500));
    }
}
