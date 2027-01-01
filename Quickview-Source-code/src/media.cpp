// Quickview
// One worker thread reads and decodes; the main thread only shows finished pictures.
#include "media.h"
#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/display.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

namespace media {
namespace {

struct Picture { std::vector<uint8_t> px; int w = 0, h = 0; double time = 0; };

Info meta;
AVFormatContext* file;
AVCodecContext *vdec, *adec;
int vstream = -1, astream = -1;
SwsContext* scaler;
SwrContext* resampler;
int resampleFormat = -1, resampleRate, resampleChannels;
SDL_AudioStream* out;
constexpr int kRate = 48000, kChannels = 2;
int rotation; // degrees clockwise: 0, 90, 180, 270

SDL_Thread* worker;
SDL_Mutex* lock;
// guarded by lock
std::deque<Picture> pictures;
bool quit, isPlaying, finished, isMuted;
double seekTo = -1;
int targetW, targetH;
double audioEnd;       // time at the end of the audio handed to SDL
double clockBase;      // position when the wall clock was last set
Uint64 clockStart;
bool audioDone, decodingDone, needPicture;

// worker only
std::deque<AVPacket*> vpackets, apackets;
size_t packetBytes;
bool fileEnd, vflushed, aflushed;
double skipBefore;

SDL_Texture* texture;
int textureW, textureH;
bool hasPicture;
float gain = 1;

double wallPosition() { return clockBase + (isPlaying ? (SDL_GetTicks() - clockStart) / 1000.0 : 0); }

// caller holds the lock
double clockNow() {
    if (out && astream >= 0 && !audioDone) {
        double queued = SDL_GetAudioStreamQueued(out) / double(kRate * kChannels * sizeof(float));
        double t = audioEnd - queued;
        // keep the wall clock aligned, so that it can take over when the audio ends
        clockBase = std::max(0.0, t);
        clockStart = SDL_GetTicks();
        return clockBase;
    }
    return wallPosition();
}

void clearPackets() {
    for (auto* p : vpackets) av_packet_free(&p);
    for (auto* p : apackets) av_packet_free(&p);
    vpackets.clear(); apackets.clear();
    packetBytes = 0;
}

double timeOf(const AVFrame* f, int stream) {
    const AVStream* s = file->streams[stream];
    int64_t ts = f->best_effort_timestamp;
    if (ts == AV_NOPTS_VALUE) return -1;
    double t = ts * av_q2d(s->time_base);
    if (file->start_time != AV_NOPTS_VALUE) t -= file->start_time / double(AV_TIME_BASE);
    return t;
}

// converts a decoded frame to a BGRA picture of the size it will be drawn at
bool convert(const AVFrame* f, Picture& p) {
    SDL_LockMutex(lock);
    int w = targetW, h = targetH;
    SDL_UnlockMutex(lock);
    if (rotation % 180) std::swap(w, h);
    if (w < 2 || h < 2) { w = f->width; h = f->height; }
    w = std::clamp(w, 2, 3840);
    h = std::clamp(h, 2, 3840);
    scaler = sws_getCachedContext(scaler, f->width, f->height, AVPixelFormat(f->format), w, h, AV_PIX_FMT_BGRA,
                                  SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
    if (!scaler) return false;
    // respect the color matrix of the video (HD material is usually BT.709)
    int matrix = f->colorspace == AVCOL_SPC_BT709 || (f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height >= 720)
                     ? SWS_CS_ITU709 : f->colorspace == AVCOL_SPC_BT2020_NCL ? SWS_CS_BT2020 : SWS_CS_ITU601;
    sws_setColorspaceDetails(scaler, sws_getCoefficients(matrix), f->color_range == AVCOL_RANGE_JPEG,
                             sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    p.px.resize(size_t(w) * h * 4 + 64);
    p.w = w; p.h = h;
    uint8_t* dst[4] = {p.px.data()};
    int stride[4] = {w * 4};
    sws_scale(scaler, f->data, f->linesize, 0, f->height, dst, stride);
    return true;
}

void pushAudio(const AVFrame* f) {
    double t = timeOf(f, astream);
    if (t >= 0 && t + double(f->nb_samples) / std::max(1, f->sample_rate) < skipBefore) return;
    int channels = f->ch_layout.nb_channels;
    if (!resampler || resampleFormat != f->format || resampleRate != f->sample_rate || resampleChannels != channels) {
        swr_free(&resampler);
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO, in{};
        if (f->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) av_channel_layout_default(&in, channels);
        else av_channel_layout_copy(&in, &f->ch_layout);
        int r = swr_alloc_set_opts2(&resampler, &stereo, AV_SAMPLE_FMT_FLT, kRate, &in,
                                    AVSampleFormat(f->format), f->sample_rate, 0, nullptr);
        av_channel_layout_uninit(&in);
        if (r < 0 || swr_init(resampler) < 0) { swr_free(&resampler); return; }
        resampleFormat = f->format; resampleRate = f->sample_rate; resampleChannels = channels;
    }
    int room = swr_get_out_samples(resampler, f->nb_samples);
    if (room <= 0) return;
    std::vector<float> buffer(size_t(room) * kChannels);
    uint8_t* dst[1] = {reinterpret_cast<uint8_t*>(buffer.data())};
    int n = swr_convert(resampler, dst, room, const_cast<const uint8_t**>(f->extended_data), f->nb_samples);
    if (n <= 0) return;
    SDL_LockMutex(lock);
    if (seekTo < 0) {
        SDL_PutAudioStreamData(out, buffer.data(), n * kChannels * int(sizeof(float)));
        audioEnd = (t >= 0 ? t + double(f->nb_samples) / f->sample_rate : audioEnd + double(n) / kRate);
    }
    SDL_UnlockMutex(lock);
}

void pushPicture(const AVFrame* f) {
    double t = timeOf(f, vstream);
    SDL_LockMutex(lock);
    double now = clockNow();
    bool wanted = needPicture, running = isPlaying;
    SDL_UnlockMutex(lock);
    if (t < 0) t = now;
    if (t + 0.001 < skipBefore) return;
    // too late to be seen: skip the conversion to catch up
    if (running && !wanted && t < now - 0.15) return;
    Picture p;
    if (!convert(f, p)) return;
    p.time = t;
    SDL_LockMutex(lock);
    if (seekTo < 0) pictures.push_back(std::move(p));
    SDL_UnlockMutex(lock);
}

void receive(AVCodecContext* dec, AVFrame* frame, bool video) {
    while (avcodec_receive_frame(dec, frame) == 0) {
        if (video) pushPicture(frame); else pushAudio(frame);
        av_frame_unref(frame);
    }
}

void doSeek(double to) {
    int64_t ts = int64_t(to * AV_TIME_BASE);
    if (file->start_time != AV_NOPTS_VALUE) ts += file->start_time;
    av_seek_frame(file, -1, ts, AVSEEK_FLAG_BACKWARD);
    clearPackets();
    if (vdec) avcodec_flush_buffers(vdec);
    if (adec) avcodec_flush_buffers(adec);
    swr_free(&resampler);
    fileEnd = vflushed = aflushed = false;
    skipBefore = to;
}

int SDLCALL run(void*) {
    AVFrame* frame = av_frame_alloc();
    AVPacket* packet = av_packet_alloc();
    for (;;) {
        SDL_LockMutex(lock);
        if (quit) { SDL_UnlockMutex(lock); break; }
        double to = seekTo;
        if (to >= 0) {
            seekTo = -1;
            pictures.clear();
            if (out) SDL_ClearAudioStream(out);
            audioEnd = clockBase = to;
            clockStart = SDL_GetTicks();
            audioDone = decodingDone = false;
            needPicture = true;
        }
        bool wantVideo = vdec && pictures.size() < 3 && !vflushed;
        bool wantAudio = adec && out && !aflushed &&
                         SDL_GetAudioStreamQueued(out) < int(kRate * kChannels * sizeof(float) / 2);
        SDL_UnlockMutex(lock);
        if (to >= 0) { doSeek(to); continue; }

        // read until each hungry stream has a packet (with a limit for badly interleaved files)
        bool hungry = (wantVideo && vpackets.empty()) || (wantAudio && apackets.empty());
        if (hungry && !fileEnd && packetBytes < 48u * 1024 * 1024) {
            if (av_read_frame(file, packet) < 0) fileEnd = true;
            else if (packet->stream_index == vstream && vdec) {
                packetBytes += packet->size;
                vpackets.push_back(av_packet_clone(packet));
            } else if (packet->stream_index == astream && adec && out) {
                packetBytes += packet->size;
                apackets.push_back(av_packet_clone(packet));
            }
            av_packet_unref(packet);
            continue;
        }
        // badly interleaved file: drop from the other stream instead of stalling
        if (hungry && !fileEnd) {
            std::deque<AVPacket*>& full = vpackets.empty() ? apackets : vpackets;
            if (!full.empty()) { packetBytes -= full.front()->size; av_packet_free(&full.front()); full.pop_front(); }
            continue;
        }
        bool worked = false;
        auto decode = [&](AVCodecContext* dec, std::deque<AVPacket*>& queue, bool& flushed, bool video) {
            if (!queue.empty()) {
                AVPacket* p = queue.front();
                queue.pop_front();
                packetBytes -= p->size;
                // damaged packets are simply skipped
                avcodec_send_packet(dec, p);
                av_packet_free(&p);
                receive(dec, frame, video);
                worked = true;
            } else if (fileEnd) {
                avcodec_send_packet(dec, nullptr);
                receive(dec, frame, video);
                flushed = true;
                worked = true;
            }
        };
        if (wantAudio) decode(adec, apackets, aflushed, false);
        if (wantVideo) decode(vdec, vpackets, vflushed, true);

        SDL_LockMutex(lock);
        if (!audioDone && (!adec || !out || (aflushed && SDL_GetAudioStreamQueued(out) == 0))) {
            clockNow();
            audioDone = true;
            clockStart = SDL_GetTicks();
        }
        decodingDone = audioDone && (!vdec || vflushed);
        SDL_UnlockMutex(lock);
        if (!worked) SDL_Delay(5);
    }
    av_frame_free(&frame);
    av_packet_free(&packet);
    return 0;
}

AVCodecContext* openDecoder(const AVStream* s, std::string& name) {
    const AVCodec* codec = avcodec_find_decoder(s->codecpar->codec_id);
    // the built-in AV1 decoder only works with hardware: prefer dav1d
    if (s->codecpar->codec_id == AV_CODEC_ID_AV1)
        if (const AVCodec* dav1d = avcodec_find_decoder_by_name("libdav1d")) codec = dav1d;
    if (!codec) return nullptr;
    AVCodecContext* c = avcodec_alloc_context3(codec);
    if (!c) return nullptr;
    c->thread_count = std::min(SDL_GetNumLogicalCPUCores(), 6);
    if (avcodec_parameters_to_context(c, s->codecpar) < 0 || avcodec_open2(c, codec, nullptr) < 0) {
        avcodec_free_context(&c);
        return nullptr;
    }
    name = avcodec_get_name(s->codecpar->codec_id);
    return c;
}

std::string tag(const char* key) {
    const AVDictionaryEntry* e = av_dict_get(file->metadata, key, nullptr, 0);
    if (!e && astream >= 0) e = av_dict_get(file->streams[astream]->metadata, key, nullptr, 0);
    return e ? e->value : "";
}

// the picture attached to an audio file (album cover)
void loadCover(int index) {
    const AVStream* s = file->streams[index];
    std::string name;
    AVCodecContext* c = openDecoder(s, name);
    if (!c) return;
    AVFrame* f = av_frame_alloc();
    avcodec_send_packet(c, &s->attached_pic);
    avcodec_send_packet(c, nullptr);
    if (avcodec_receive_frame(c, f) == 0 && f->width > 0) {
        Picture p;
        double k = std::min(1.0, 800.0 / std::max(f->width, f->height));
        targetW = int(f->width * k); targetH = int(f->height * k);
        if (convert(f, p)) {
            meta.cover = true;
            meta.width = p.w; meta.height = p.h;
            pictures.push_back(std::move(p));
        }
        targetW = targetH = 0;
    }
    av_frame_free(&f);
    avcodec_free_context(&c);
}

} // namespace

bool open(const std::string& path, std::string& error) {
    close();
    av_log_set_level(AV_LOG_QUIET);
    if (!lock) lock = SDL_CreateMutex();
    AVDictionary* options = nullptr;
    // local files only: a playlist must not be able to reach the network
    av_dict_set(&options, "protocol_whitelist", "file", 0);
    int r = avformat_open_input(&file, ("file:" + path).c_str(), nullptr, &options);
    av_dict_free(&options);
    if (r < 0 || avformat_find_stream_info(file, nullptr) < 0) { error = "This file cannot be played"; close(); return false; }

    int cover = -1;
    for (unsigned i = 0; i < file->nb_streams; i++) {
        const AVStream* s = file->streams[i];
        if (s->disposition & AV_DISPOSITION_ATTACHED_PIC) { cover = int(i); continue; }
        if (s->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && vstream < 0) {
            if ((vdec = openDecoder(s, meta.videoCodec))) vstream = int(i);
        } else if (s->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && astream < 0) {
            if ((adec = openDecoder(s, meta.audioCodec))) astream = int(i);
        }
    }
    if (!vdec && !adec) { error = "No supported audio or video in this file"; close(); return false; }

    if (adec) {
        meta.sampleRate = adec->sample_rate;
        meta.channels = adec->ch_layout.nb_channels;
        meta.audio = true;
        const SDL_AudioSpec spec = {SDL_AUDIO_F32, kChannels, kRate};
        if (SDL_InitSubSystem(SDL_INIT_AUDIO))
            out = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (out) SDL_SetAudioStreamGain(out, isMuted ? 0 : gain);
        else if (!vdec) { error = "No audio output device"; close(); return false; }
    }
    if (vdec) {
        const AVStream* s = file->streams[vstream];
        meta.video = true;
        const AVRational pixel = av_guess_sample_aspect_ratio(file, const_cast<AVStream*>(s), nullptr);
        double w = vdec->width, h = vdec->height;
        if (pixel.num > 0 && pixel.den > 0) w *= av_q2d(pixel);
        rotation = 0;
        const AVPacketSideData* side = av_packet_side_data_get(s->codecpar->coded_side_data, s->codecpar->nb_coded_side_data,
                                                               AV_PKT_DATA_DISPLAYMATRIX);
        if (side) {
            double a = av_display_rotation_get(reinterpret_cast<const int32_t*>(side->data));
            if (std::isfinite(a)) rotation = (int(std::lround(-a / 90)) % 4 + 4) % 4 * 90;
        }
        if (rotation % 180) std::swap(w, h);
        meta.width = std::max(1, int(std::lround(w)));
        meta.height = std::max(1, int(std::lround(h)));
        if (s->avg_frame_rate.den) meta.fps = av_q2d(s->avg_frame_rate);
    } else if (cover >= 0) loadCover(cover);

    if (file->duration != AV_NOPTS_VALUE) meta.duration = file->duration / double(AV_TIME_BASE);
    meta.title = tag("title");
    meta.artist = tag("artist");

    quit = finished = fileEnd = vflushed = aflushed = audioDone = decodingDone = false;
    needPicture = meta.video;
    seekTo = -1;
    skipBefore = audioEnd = clockBase = 0;
    clockStart = SDL_GetTicks();
    isPlaying = false;
    worker = SDL_CreateThread(run, "media", nullptr);
    if (!worker) { error = "Cannot start playback"; close(); return false; }
    return true;
}

void close() {
    if (worker) {
        SDL_LockMutex(lock);
        quit = true;
        SDL_UnlockMutex(lock);
        SDL_WaitThread(worker, nullptr);
        worker = nullptr;
    }
    if (out) { SDL_DestroyAudioStream(out); out = nullptr; }
    clearPackets();
    pictures.clear();
    avcodec_free_context(&vdec);
    avcodec_free_context(&adec);
    if (file) avformat_close_input(&file);
    sws_freeContext(scaler); scaler = nullptr;
    swr_free(&resampler);
    SDL_DestroyTexture(texture); texture = nullptr;
    textureW = textureH = 0;
    vstream = astream = -1;
    hasPicture = finished = isPlaying = false;
    targetW = targetH = rotation = 0;
    meta = Info();
}

bool active() { return worker != nullptr; }
const Info& info() { return meta; }

void play(bool on) {
    if (!worker) return;
    if (on && finished) seek(0);
    SDL_LockMutex(lock);
    clockBase = clockNow();
    clockStart = SDL_GetTicks();
    isPlaying = on;
    if (out) { if (on) SDL_ResumeAudioStreamDevice(out); else SDL_PauseAudioStreamDevice(out); }
    SDL_UnlockMutex(lock);
}
bool playing() { return isPlaying; }
bool ended() { return finished; }

double position() {
    if (!worker) return 0;
    SDL_LockMutex(lock);
    double t = seekTo >= 0 ? seekTo : clockNow();
    SDL_UnlockMutex(lock);
    return meta.duration > 0 ? std::clamp(t, 0.0, meta.duration) : std::max(0.0, t);
}

void seek(double seconds) {
    if (!worker) return;
    if (meta.duration > 0) seconds = std::clamp(seconds, 0.0, std::max(0.0, meta.duration - 0.1));
    SDL_LockMutex(lock);
    seekTo = std::max(0.0, seconds);
    finished = decodingDone = false;
    SDL_UnlockMutex(lock);
}

void setVolume(float v) {
    gain = std::clamp(v, 0.f, 1.f);
    isMuted = false;
    if (out) SDL_SetAudioStreamGain(out, gain);
}
float volume() { return gain; }
void mute(bool on) {
    isMuted = on;
    if (out) SDL_SetAudioStreamGain(out, on ? 0 : gain);
}
bool muted() { return isMuted; }

void setTarget(int w, int h) {
    if (!worker || !meta.video) return;
    SDL_LockMutex(lock);
    targetW = w; targetH = h;
    SDL_UnlockMutex(lock);
}

bool update(SDL_Renderer* renderer) {
    if (!worker) return false;
    Picture p;
    bool fresh = false;
    SDL_LockMutex(lock);
    double now = clockNow();
    // show the latest picture whose time has come
    while (seekTo < 0 && !pictures.empty() && (needPicture || meta.cover || pictures.front().time <= now + 0.005)) {
        p = std::move(pictures.front());
        pictures.pop_front();
        fresh = true;
        if (needPicture) { needPicture = false; break; }
    }
    bool over = seekTo < 0 && decodingDone && pictures.empty();
    SDL_UnlockMutex(lock);
    if (fresh) {
        if (!texture || textureW != p.w || textureH != p.h) {
            SDL_DestroyTexture(texture);
            texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_BGRA32, SDL_TEXTUREACCESS_STREAMING, p.w, p.h);
            if (texture) SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
            textureW = p.w; textureH = p.h;
        }
        if (texture) { SDL_UpdateTexture(texture, nullptr, p.px.data(), p.w * 4); hasPicture = true; }
    }
    if (over && isPlaying) {
        play(false);
        finished = true;
        if (meta.duration > 0) { // show the end of the progress bar
            SDL_LockMutex(lock);
            clockBase = meta.duration;
            audioEnd = meta.duration;
            SDL_UnlockMutex(lock);
        }
        return true;
    }
    return fresh;
}

bool draw(SDL_Renderer* renderer, const SDL_FRect& r) {
    if (!hasPicture || !texture) return false;
    if (rotation % 180) {
        // rotate around the center: width and height swap
        SDL_FRect d = {r.x + (r.w - r.h) / 2, r.y + (r.h - r.w) / 2, r.h, r.w};
        SDL_RenderTextureRotated(renderer, texture, nullptr, &d, rotation, nullptr, SDL_FLIP_NONE);
    } else if (rotation) SDL_RenderTextureRotated(renderer, texture, nullptr, &r, rotation, nullptr, SDL_FLIP_NONE);
    else SDL_RenderTexture(renderer, texture, nullptr, &r);
    return true;
}

} // namespace media
