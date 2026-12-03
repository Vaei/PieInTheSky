#include "clips.h"
#include "compositor.h"
#include "data.h"
#include "display.h"
#include "ui.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <curl/curl.h>
#include <sched.h>
#include <string>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace
{
constexpr int Fps = 30;

/** Seconds without a new video frame before the process exits for systemd to restart. */
constexpr double StallSeconds = 5;

std::atomic<bool> Quit{false};

void SleepUntil(const timespec& T)
{
    while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &T, nullptr) == EINTR && !Quit)
    {
    }
}

timespec AddNs(timespec T, long long Ns)
{
    long long Total = T.tv_nsec + Ns;
    T.tv_sec += time_t(Total / 1000000000LL);
    T.tv_nsec = long(Total % 1000000000LL);
    return T;
}

double Seconds(const timespec& A, const timespec& B)
{
    return double(B.tv_sec - A.tv_sec) + double(B.tv_nsec - A.tv_nsec) * 1e-9;
}

/**
 * Saves where every thread is stuck, the GPU memory state and the kernel log to StallDir, then exits without
 * joining any thread. Only the first stall of a boot gets a report: later ones usually follow from it.
 */
[[noreturn]] void ExitStalled()
{
    fprintf(stderr, "video stalled, restarting\n");
    const std::string Pid = std::to_string(getpid());
    const std::string Dump =
        "[ -e /run/pieinthesky-stalled ] && exit 0; touch /run/pieinthesky-stalled;"
        " mkdir -p /var/lib/pieinthesky/stalls; f=/var/lib/pieinthesky/stalls/$(date +%Y%m%d-%H%M%S).log;"
        " { uptime; vcgencmd get_mem reloc; grep -i cma /proc/meminfo; cat /sys/kernel/debug/vcsm-cma/state;"
        " for t in /proc/" + Pid + "/task/*; do echo \"$t $(cat $t/wchan)\"; cat $t/stack; done;"
        " timeout -s KILL 20 gdb -p " + Pid + " -batch -nx -ex 'thread apply all bt'; dmesg;"
        " journalctl -u pieinthesky -b -n 300 --no-pager; } >\"$f\" 2>&1; echo \"stall report $f\";"
        " ls -1t /var/lib/pieinthesky/stalls/*.log | tail -n +21 | xargs -r rm";
    if (system(("{ " + Dump + "; } </dev/null >&2 2>&1").c_str()) != 0)
    {
        fprintf(stderr, "stall dump incomplete\n");
    }
    _exit(1);
}

void OnSignal(int)
{
    Quit = true;
}
}

int main(int Argc, char** Argv)
{
    const char* VideoPath = nullptr;
    const char* PreviewDir = nullptr;
    bool TouchDebug = false;
    for (int I = 1; I < Argc; ++I)
    {
        if (!strcmp(Argv[I], "--touch-debug"))
        {
            TouchDebug = true;
        }
        else if (!strcmp(Argv[I], "--preview") && I + 1 < Argc)
        {
            PreviewDir = Argv[++I];
        }
        else if (!strcmp(Argv[I], "--video") && I + 1 < Argc)
        {
            VideoPath = Argv[++I];
        }
    }

    signal(SIGINT, OnSignal);
    signal(SIGTERM, OnSignal);

    ClipPlayer Clips;
    Clips.Start(VideoPath);
    if (PreviewDir)
    {
        curl_global_init(CURL_GLOBAL_DEFAULT);
        DataSource Source;
        Source.Start();
        while (Source.Version() == 0)
        {
            usleep(100000);
        }
        const auto Snap = Source.Latest();
        const uint16_t* Frame = Clips.WaitFirstFrame();
        const std::pair<View, const char*> Views[] = {
            {View::Hud, "hud"}, {View::Weather, "weather"}, {View::Swim, "swim"}, {View::Settings, "settings"}};
        for (const auto& [V, Name] : Views)
        {
            Ui::SavePreview((std::string(PreviewDir) + "/" + Name + ".png").c_str(), Frame, *Snap, V);
        }
        Source.Stop();
        return 0;
    }
    Display Panel;
    if (!Panel.Open())
    {
        return 1;
    }
    if (TouchDebug)
    {
        for (int N = 0; N < 600 && !Quit; ++N)
        {
            if (const uint16_t* F = Clips.Frame())
            {
                Panel.Show(F);
            }
            if (auto T = Panel.ReadTouch())
            {
                printf("touch %d %d\n", T->x, T->y);
                fflush(stdout);
            }
            usleep(50000);
        }
        return 0;
    }

    mlockall(MCL_CURRENT | MCL_FUTURE);

    sched_param Param{};
    Param.sched_priority = 50;
    if (sched_setscheduler(0, SCHED_FIFO, &Param) != 0)
    {
        perror("SCHED_FIFO");
    }

    curl_global_init(CURL_GLOBAL_DEFAULT);
    DataSource Source;
    Source.Start();
    Ui Overlay;
    Overlay.Start(Source);

    Compositor Comp;
    std::vector<std::shared_ptr<const Layer>> Holders;
    bool PenDown = false;
    unsigned SeenVersion = 0;

    timespec Start{};
    clock_gettime(CLOCK_MONOTONIC, &Start);
    long long Shown = 0;
    long long Dropped = 0;
    double Busy = 0;
    double Worst = 0;
    timespec StatsAt = Start;
    timespec FreshAt = Start;
    const uint16_t* LastFrame = nullptr;
    const long long FrameNs = 1000000000LL / Fps;

    while (!Quit)
    {
        const timespec Due = AddNs(Start, Shown * FrameNs);
        SleepUntil(Due);
        timespec Begin{};
        clock_gettime(CLOCK_MONOTONIC, &Begin);

        if (auto T = Panel.ReadTouch())
        {
            PenDown ? Overlay.Move(T->x, T->y) : Overlay.Press(T->x, T->y);
            PenDown = true;
        }
        else if (PenDown)
        {
            Overlay.Release();
            PenDown = false;
        }

        if (Source.Version() != SeenVersion)
        {
            SeenVersion = Source.Version();
            Clips.Choose(Source.Latest()->Wx);
        }

        const auto Layers = Overlay.Layers(Ui::Clock::now(), Holders);
        const int Brightness = Overlay.Brightness();
        Panel.SetBacklight(Brightness > 0);
        if (const uint16_t* Frame = Clips.Frame())
        {
            Comp.Present(Panel, Frame, Layers, Brightness);
            if (Frame != LastFrame)
            {
                LastFrame = Frame;
                FreshAt = Begin;
            }
        }
        if (!Quit && Seconds(FreshAt, Begin) > StallSeconds)
        {
            ExitStalled();
        }

        timespec End{};
        clock_gettime(CLOCK_MONOTONIC, &End);
        const double Took = Seconds(Begin, End);
        Busy += Took;
        Worst = std::max(Worst, Took);

        // Keep the clip at true speed: if a frame overran, skip ahead rather than slow down.
        const long long Next = (long long)(Seconds(Start, End) * Fps) + 1;
        Dropped += std::max(0LL, Next - Shown - 1);
        Shown = std::max(Shown + 1, Next);

        if (Seconds(StatsAt, End) >= 30)
        {
            printf("frames %lld dropped %lld avg %.1fms worst %.1fms\n", Shown, Dropped, Busy * 1000 / (Fps * Seconds(StatsAt, End)),
                   Worst * 1000);
            fflush(stdout);
            StatsAt = End;
            Busy = 0;
            Worst = 0;
        }
    }

    Overlay.Stop();
    Clips.Stop();
    Source.Stop();
    return 0;
}
