// Quickview - audio and video playback (FFmpeg + SDL audio).
#pragma once
#include <SDL3/SDL.h>
#include <string>

namespace media {

struct Info {
    bool video = false;   // moving pictures
    bool audio = false;
    bool cover = false;   // a still picture attached to an audio file
    int width = 0, height = 0; // as shown: rotation and pixel shape already applied
    double duration = 0, fps = 0;
    std::string videoCodec, audioCodec, title, artist;
    int sampleRate = 0, channels = 0;
};

// Opens a file, paused on its first picture. Returns false (with a message) if it cannot be played.
bool open(const std::string& path, std::string& error);
void close();
bool active();
const Info& info();

void play(bool on);
bool playing();
bool ended();
double position();
void seek(double seconds);
void setVolume(float volume); // 0..1
float volume();
void mute(bool on);
bool muted();

// The size the picture will be drawn at: frames are converted directly to it.
void setTarget(int w, int h);
// Call from the main thread; true when there is a new picture to draw.
bool update(SDL_Renderer* renderer);
// Draws the current picture inside r; false if there is none.
bool draw(SDL_Renderer* renderer, const SDL_FRect& r);

} // namespace media
