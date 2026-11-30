#include "clips.h"

#include "display.h"

#include <chrono>
#include <cstdio>
#include <unistd.h>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

namespace
{
constexpr const char* ClipDir = "/opt/pieinthesky/clips/";
constexpr const char* DefaultClip = "/opt/pieinthesky/video.mp4";
constexpr size_t FramePixels = size_t(Display::Width) * Display::Height;

/** Groups WMO weather codes into the conditions there are clips for. */
const char* Condition(int Code)
{
    if (Code == 0)
    {
        return "clear";
    }
    if (Code == 1 || Code == 2)
    {
        return "partly-cloudy";
    }
    if (Code == 3)
    {
        return "overcast";
    }
    if (Code == 45 || Code == 48)
    {
        return "fog";
    }
    if ((Code >= 71 && Code <= 77) || Code == 85 || Code == 86)
    {
        return "snow";
    }
    if (Code >= 95)
    {
        return "storm";
    }
    return "rain";
}

bool Exists(const std::string& Path)
{
    return access(Path.c_str(), R_OK) == 0;
}

/** Owns the libav objects for one pass through a file. */
struct Decoder
{
    AVFormatContext* Format = nullptr;
    AVCodecContext* Codec = nullptr;
    SwsContext* Scaler = nullptr;
    AVPacket* Packet = av_packet_alloc();
    AVFrame* Picture = av_frame_alloc();
    int Stream = -1;

    ~Decoder()
    {
        sws_freeContext(Scaler);
        av_frame_free(&Picture);
        av_packet_free(&Packet);
        avcodec_free_context(&Codec);
        avformat_close_input(&Format);
    }

    bool Open(const std::string& Path)
    {
        if (avformat_open_input(&Format, Path.c_str(), nullptr, nullptr) < 0 || avformat_find_stream_info(Format, nullptr) < 0)
        {
            fprintf(stderr, "cannot open %s\n", Path.c_str());
            return false;
        }
        Stream = av_find_best_stream(Format, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (Stream < 0)
        {
            fprintf(stderr, "%s has no video\n", Path.c_str());
            return false;
        }
        const AVCodecParameters* Params = Format->streams[Stream]->codecpar;
        for (const char* Name : {"h264_v4l2m2m", ""})
        {
            const AVCodec* C = *Name && Params->codec_id == AV_CODEC_ID_H264 ? avcodec_find_decoder_by_name(Name)
                                                                              : avcodec_find_decoder(Params->codec_id);
            if (!C)
            {
                continue;
            }
            Codec = avcodec_alloc_context3(C);
            avcodec_parameters_to_context(Codec, Params);
            Codec->thread_count = 2;
            if (avcodec_open2(Codec, C, nullptr) == 0)
            {
                return true;
            }
            avcodec_free_context(&Codec);
        }
        fprintf(stderr, "no decoder for %s\n", Path.c_str());
        return false;
    }

    void Convert(uint16_t* Out)
    {
        Scaler = sws_getCachedContext(Scaler, Picture->width, Picture->height, AVPixelFormat(Picture->format), Display::Width,
                                      Display::Height, AV_PIX_FMT_RGB565LE, SWS_BILINEAR, nullptr, nullptr, nullptr);
        uint8_t* Planes[1] = {reinterpret_cast<uint8_t*>(Out)};
        const int Strides[1] = {Display::Width * 2};
        sws_scale(Scaler, Picture->data, Picture->linesize, 0, Picture->height, Planes, Strides);
    }
};
}

ClipPlayer::~ClipPlayer()
{
    Stop();
}

std::string ClipPlayer::PathFor(const Weather& Wx)
{
    if (!Wx.Valid)
    {
        return DefaultClip;
    }
    const std::string Base = std::string(ClipDir) + Condition(Wx.Code);
    if (!Wx.IsDay && Exists(Base + "-night.mp4"))
    {
        return Base + "-night.mp4";
    }
    if (Exists(Base + ".mp4"))
    {
        return Base + ".mp4";
    }
    return DefaultClip;
}

void ClipPlayer::Start(const char* Path)
{
    for (auto& B : Buffers)
    {
        B.assign(FramePixels, 0);
    }
    Fixed = Path != nullptr;
    Wanted = Path ? Path : DefaultClip;
    Worker = std::thread([this] { Run(); });
}

void ClipPlayer::Stop()
{
    Stopping = true;
    Changed.notify_all();
    if (Worker.joinable())
    {
        Worker.join();
    }
}

void ClipPlayer::Choose(const Weather& Wx)
{
    if (Fixed)
    {
        return;
    }
    const std::string Path = PathFor(Wx);
    std::lock_guard Guard(Lock);
    Wanted = Path;
}

const uint16_t* ClipPlayer::Frame()
{
    std::lock_guard Guard(Lock);
    if (Ready > 0)
    {
        Shown = (Shown + 1) % Slots;
        --Ready;
        Changed.notify_all();
    }
    return Shown < 0 ? nullptr : Buffers[Shown].data();
}

const uint16_t* ClipPlayer::WaitFirstFrame()
{
    std::unique_lock Guard(Lock);
    Changed.wait(Guard, [this] { return Ready > 0 || Stopping; });
    Guard.unlock();
    return Frame();
}

void ClipPlayer::Run()
{
    std::string Playing;
    while (!Stopping)
    {
        std::string Path;
        {
            std::lock_guard Guard(Lock);
            Path = Wanted;
        }
        if (Path != Playing)
        {
            printf("playing %s\n", Path.c_str());
            fflush(stdout);
            Playing = Path;
        }
        if (!PlayOnce(Path) && !Stopping)
        {
            if (Path != DefaultClip)
            {
                std::lock_guard Guard(Lock);
                Wanted = DefaultClip;
            }
            std::this_thread::sleep_for(std::chrono::seconds(1));
        }
    }
}

bool ClipPlayer::PlayOnce(const std::string& Path)
{
    // A fresh decoder per pass drains every frame of the clip, so the loop seam loses nothing.
    Decoder D;
    if (!D.Open(Path))
    {
        return false;
    }
    bool Any = false;
    auto Drain = [&] {
        while (!Stopping && avcodec_receive_frame(D.Codec, D.Picture) == 0)
        {
            std::unique_lock Guard(Lock);
            // One slot stays with the presenter while it composes from it.
            Changed.wait(Guard, [this] { return Ready < Slots - 1 || Stopping; });
            if (Stopping)
            {
                return;
            }
            const int Slot = (Shown + 1 + Ready + Slots) % Slots;
            Guard.unlock();
            D.Convert(Buffers[Slot].data());
            av_frame_unref(D.Picture);
            Guard.lock();
            ++Ready;
            Any = true;
            Changed.notify_all();
        }
    };
    while (!Stopping && av_read_frame(D.Format, D.Packet) >= 0)
    {
        if (D.Packet->stream_index == D.Stream)
        {
            while (avcodec_send_packet(D.Codec, D.Packet) == AVERROR(EAGAIN) && !Stopping)
            {
                Drain();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            Drain();
        }
        av_packet_unref(D.Packet);
    }
    avcodec_send_packet(D.Codec, nullptr);
    Drain();
    return Any;
}
