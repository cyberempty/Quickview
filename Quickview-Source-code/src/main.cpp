// Quickview - minimal image viewer.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
#include <algorithm>
#include <memory>
#include <cmath>
#include <map>
#include <string>
#include <vector>
#include "image.h"
#include "shell.h"
#include "media.h"
#ifndef _WIN32
#include "icon_png.h"
#endif
#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

using qv::Image;

namespace {

enum Cmd { OPEN, PREV, NEXT, ZOUT, ZIN, FIT, REAL, FULL, INFO, ROTL, ROTR, ROT180, FLIPH, FLIPV,
           EDIT, TAB, RATIO, APPLY, UNDO, REDO, SAVE, ZMENU, ZSET, SLIDER, FIELD, ASPECT, DRAW, TOOL, COLOR, STYLE, PENSIZE, PLAY, SEEK, VOLUME, MUTE, TIMELEFT, WMIN, WMAX, WCLOSE, TRIM, ANGLESET, SAVEMENU, SAVEOVER, SAVECOPY, SAVEAS, DISCARD, CUSTOM, RULER, MENU, MPRINT, MCOPY, MPATH, MWALL, MDELETE, NONE };
enum Icon { I_EDIT, I_ROTL, I_ROTR, I_FOLDER, I_SAVE, I_INFO, I_FIT, I_FULL, I_MINUS, I_PLUS, I_LEFT, I_RIGHT,
            I_DOWN, I_FLIPH, I_FLIPV, I_CROP, I_SIZE, I_UNDO, I_REDO, I_CLOSE, I_DIM, I_DISK,
            I_PEN, I_MARKER, I_ERASER, I_WMIN, I_WMAX, I_WRESTORE, I_ROT180, I_CUSTOM, I_MENU, I_PRINT, I_COPY, I_PATH, I_WALL, I_TRASH, I_LESS, I_MORE, I_PLAY, I_PAUSE, I_SOUND, I_MUTE, I_NOTE, I_STYLE0 /* six styles */ };

struct Hit { SDL_FRect r; Cmd cmd; int arg; bool enabled; };

SDL_Window* win;
SDL_Renderer* ren;
float ui = 1;

// current document
qv::Decoded doc;
std::string path, format, message;
Uint64 fileBytes, messageUntil, nextFrame;
std::vector<std::string> folder;
int folderPos = -1;
size_t frame;
bool dirty;
// A state is the base image plus the strokes drawn over it.
// States that differ only by their strokes share the same image.
// History images live on disk, not in RAM.
struct State { std::shared_ptr<const qv::Stored> base; std::vector<qv::Stroke> strokes; };
std::vector<State> undoStack, redoStack;
std::shared_ptr<const qv::Stored> drawBase;
std::vector<qv::Stroke> strokes;

// drawing
bool drawMode, flyout, stroking, erasing, erasedSomething;
int tool; // 0 pen, 1 highlighter, 2 eraser
int colorIndex[2] = {7, 11}, styleIndex[2];
float penSize[2] = {6, 18};
qv::Stroke live;
SDL_FRect sizeRect;
bool sizing;
const Uint32 palette[30] = {
    0x000000, 0xFFFFFF, 0xD1D3D4, 0xA7A9AC, 0x808285, 0x58595B,
    0xB31564, 0xE61B1B, 0xFF8311, 0xFFAA01, 0xFFCE00, 0xFFE600,
    0xA2E61B, 0x26E600, 0x008055, 0x00AACC, 0x004DE6, 0x6600CC,
    0x8000CC, 0x600080, 0xF8D6C3, 0xBB9167, 0x8E562E, 0x613D30,
    0xFF9AFF, 0xFFC681, 0xFFFF81, 0x17CFA0, 0x81D7FF, 0xBCB3FF};

// view
Image mip;
// already scaled image: redraws (mouse, popups) reuse it without recomputing
SDL_Texture* scene;
SDL_FRect sceneRect;
int generation, sceneGeneration = -1;
bool transparent, saveMenu, mainMenu, danger;
// custom rotation
bool trimCorners; // free rotation: by default the photo stays whole
bool custom, ruling, justTurned, dirtyBeforeTurn, rendering, inDialog;
float angle, previewAngle;
Image previewSource;
SDL_Texture* preview;
SDL_FRect rulerRect, infoRect;
SDL_Texture* wallPreview;
float screenRatio = 16.f / 9;
// tooltip under the pointer
Uint64 tipKey, tipSince;
bool tipWaiting, tipDone;
// animations
SDL_Texture* layer;
bool animating;
Uint64 frameTime;
float frameStep = 16;
std::map<int, Uint64> starts;
std::map<int, float> hovers;
int tileLevel = -1;
float zoom = 1, panX, panY;
bool fitMode = true, fullscreen, showInfo, running = true, redraw = true;

// interaction
bool panning, hasSelection, editing, sliding, zoomMenu;
// audio and video controls
bool seeking, turning;
Uint64 barUntil; // in full screen the control bar hides after a while
SDL_FRect seekRect, volumeRect;
bool barShown;
bool showLeft; // the right-hand time shows what is left instead of the total
int drag; // 0 nothing, 1 draw/resize the crop, 2 move it
int tab;  // 0 crop, 1 size
float lastX, lastY, mouseX, mouseY, startX, startY;
// crop: the right button moves the photo under the frame, which stays still
bool cropPanning, cropMoved;
float grabX, grabY, grabPanX, grabPanY;
SDL_FRect grabSelection;
SDL_FRect selection; // in image pixels
int ratio;
const int ratioW[] = {0, 0, 1, 9, 16, 4, 5, 3, 4, 2, 3, 5, 7, 1, 2};
const int ratioH[] = {0, 0, 1, 16, 9, 5, 4, 4, 3, 3, 2, 7, 5, 2, 1};
const char* ratioNames[] = {"Free", "Original", "Square", "9 : 16", "16 : 9", "4 : 5", "5 : 4", "3 : 4",
                            "4 : 3", "2 : 3", "3 : 2", "5 : 7", "7 : 5", "1 : 2", "2 : 1"};
bool keepAspect = true;
std::string fieldW, fieldH;
int field;
bool freshField = true;
std::vector<Hit> hits;
SDL_FRect sliderRect;

// file dialog results (they may arrive from another thread)
SDL_Mutex* dialogLock;
std::string dialogOpen, dialogSave;
Uint32 dialogEvent;

// text
std::vector<unsigned char> fontData;
stbtt_fontinfo font;
bool hasFont;
bool boldText;
std::vector<unsigned char> boldData;
stbtt_fontinfo boldFont;
bool hasBold;
struct Glyph { SDL_Texture* tex; int w, h, x, y; float advance; };
std::map<Uint64, Glyph> glyphs;
std::map<int, SDL_Texture*> icons, corners;

Image* current() { return doc.frames.empty() ? nullptr : &doc.frames[frame]; }

void say(const std::string& m) { message = m; messageUntil = SDL_GetTicks() + 4000; redraw = true; }

std::string baseName(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}
std::string dirName(const std::string& p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? std::string("./") : p.substr(0, s + 1);
}
std::string extension(const std::string& p) {
    std::string n = baseName(p);
    size_t d = n.find_last_of('.');
    if (d == std::string::npos) return "";
    std::string e = n.substr(d + 1);
    for (char& c : e) c = char(SDL_tolower((unsigned char)c));
    return e;
}
const char* const kVideoTypes = "mp4;m4v;mkv;webm;avi;mov;wmv;flv;mpg;mpeg;ts;m2ts;mts;3gp;ogv;vob";
const char* const kAudioTypes = "mp3;wav;flac;ogg;oga;opus;m4a;aac;wma;aiff;aif;ac3;mka;amr";
bool isMedia(const std::string& p) {
    std::string e = ";" + extension(p) + ";";
    return (";" + std::string(kVideoTypes) + ";" + kAudioTypes + ";").find(e) != std::string::npos;
}
bool supported(const std::string& p) {
    std::string e = extension(p);
    return qv::canEncode(e) || e == "gif" || e == "cur" || isMedia(p);
}

// "Natural" order: photo2 before photo10
bool naturalLess(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (SDL_isdigit((unsigned char)a[i]) && SDL_isdigit((unsigned char)b[j])) {
            size_t i2 = i, j2 = j;
            while (i2 < a.size() && SDL_isdigit((unsigned char)a[i2])) i2++;
            while (j2 < b.size() && SDL_isdigit((unsigned char)b[j2])) j2++;
            while (i + 1 < i2 && a[i] == '0') i++;
            while (j + 1 < j2 && b[j] == '0') j++;
            if (i2 - i != j2 - j) return i2 - i < j2 - j;
            int c = a.compare(i, i2 - i, b, j, j2 - j);
            if (c) return c < 0;
            i = i2; j = j2;
        } else {
            int x = SDL_tolower((unsigned char)a[i]), y = SDL_tolower((unsigned char)b[j]);
            if (x != y) return x < y;
            i++; j++;
        }
    }
    return a.size() - i < b.size() - j;
}

SDL_EnumerationResult SDLCALL addEntry(void*, const char* dir, const char* name) {
    if (supported(name)) folder.push_back(std::string(dir) + name);
    return SDL_ENUM_CONTINUE;
}
void scanFolder() {
    folder.clear();
    SDL_EnumerateDirectory(dirName(path).c_str(), addEntry, nullptr);
    std::sort(folder.begin(), folder.end(), naturalLess);
    folderPos = -1;
    for (size_t i = 0; i < folder.size(); i++)
        if (baseName(folder[i]) == baseName(path)) folderPos = int(i);
}

void dropTiles() {
    mip = Image();
    tileLevel = -1;
    generation++;
}

// reduced copy for the zoom level; at level 0 we draw straight from the photo, with no copies
void buildTiles(int level) {
    dropTiles();
    Image* img = current();
    if (!img) return;
    try {
        for (int i = 0; i < level; i++) {
            const Image& src = i ? mip : *img;
            if (src.w <= 1 && src.h <= 1) break;
            mip = qv::half(src);
        }
    } catch (const std::bad_alloc&) { mip = Image(); say("Not enough memory to display the image"); }
    tileLevel = level;
}

float topH() { return fullscreen ? 0 : 42 * ui; }
float bottomH() { return fullscreen ? 0 : 56 * ui; }
float panelW() { return editing && !fullscreen ? 320 * ui : 0; }
SDL_FRect viewArea() {
    int ow, oh;
    SDL_GetRenderOutputSize(ren, &ow, &oh);
    return {0, topH(), std::max(1.f, ow - panelW()), std::max(1.f, oh - topH() - bottomH() - (custom ? 80 * ui : 0))};
}
float fitZoom() {
    Image* img = current();
    SDL_FRect v = viewArea();
    float margin = editing ? 24 * ui : 0;
    return img ? std::min({1.f, (v.w - 2 * margin) / img->w, (v.h - 2 * margin) / img->h}) : 1;
}
SDL_FRect imageRect() {
    Image* img = current();
    if (!img) return {0, 0, 0, 0};
    SDL_FRect v = viewArea();
    if (fitMode) { zoom = fitZoom(); panX = panY = 0; cropMoved = false; }
    float iw = img->w * zoom, ih = img->h * zoom;
    float mx = std::max(0.f, (iw - v.w) / 2), my = std::max(0.f, (ih - v.h) / 2);
    // after moving the photo under the frame it may stay off center
    if (cropMoved && editing && tab == 0) { mx = (iw + v.w) / 2; my = (ih + v.h) / 2; }
    panX = std::clamp(panX, -mx, mx);
    panY = std::clamp(panY, -my, my);
    return {std::floor(v.x + (v.w - iw) / 2 + panX), std::floor(v.y + (v.h - ih) / 2 + panY), iw, ih};
}
void setZoom(float z, float cx, float cy) {
    if (!current()) return;
    SDL_FRect r = imageRect(), v = viewArea();
    float ix = (cx - r.x) / zoom, iy = (cy - r.y) / zoom;
    zoom = std::clamp(z, std::min(0.02f, fitZoom()), 5.f);
    fitMode = false;
    panX = cx - ix * zoom - v.x - (v.w - current()->w * zoom) / 2;
    panY = cy - iy * zoom - v.y - (v.h - current()->h * zoom) / 2;
}
void zoomTo(float z) {
    SDL_FRect v = viewArea();
    setZoom(z, v.x + v.w / 2, v.y + v.h / 2);
}
// zoom slider: logarithmic scale
float sliderMin() { return std::min(0.1f, fitZoom()); }
float sliderPos() { return std::clamp(std::log(zoom / sliderMin()) / std::log(5 / sliderMin()), 0.f, 1.f); }
void slide(float mx) {
    float t = std::clamp((mx - sliderRect.x) / sliderRect.w, 0.f, 1.f);
    zoomTo(sliderMin() * std::pow(5 / sliderMin(), t));
}

void resetModes() { editing = hasSelection = panning = sliding = zoomMenu = false;
    drawMode = flyout = stroking = erasing = cropPanning = cropMoved = false;
    custom = ruling = justTurned = mainMenu = false;
    angle = 0;
    previewSource = Image();
    SDL_DestroyTexture(preview);
    preview = nullptr; drag = 0; tab = 0; ratio = 0; SDL_StopTextInput(win); }

void updateTitle() {
    std::string t = path.empty() ? "Quickview" : (dirty ? "* " : "") + baseName(path) + " - Quickview";
    SDL_SetWindowTitle(win, t.c_str());
}

bool confirm(const char* title, const std::string& text, const char* yes, const char* cancel = "Cancel");
void render(bool present);
bool mayDiscard() {
    return (!dirty && angle == 0) || confirm("Unsaved changes", "Do you want to discard the unsaved changes?", "Discard");
}

bool load(const std::string& p) {
    size_t n = 0;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(p.c_str(), &info) || info.type != SDL_PATHTYPE_FILE) { say("File not found"); return false; }
    bool playable = isMedia(p);
    if (!playable && info.size > 512u * 1024 * 1024) { say("File too large"); return false; }
    // free the previous file before decoding the new one
    media::close();
    dropTiles();
    doc = qv::Decoded();
    undoStack.clear(); redoStack.clear();
    drawBase.reset(); strokes.clear();
    resetModes();
    starts.erase(1);
    path = p; frame = 0; dirty = false; fitMode = true; fileBytes = info.size; message.clear();
    if (playable) {
        std::string problem;
        bool opened = media::open(p, problem);
        format = extension(p);
        for (char& c : format) c = char(SDL_toupper((unsigned char)c));
        if (!opened) say(problem);
        barUntil = SDL_GetTicks() + 2500;
        updateTitle();
        redraw = true;
        return opened;
    }
    void* data = SDL_LoadFile(p.c_str(), &n);
    std::string error = "Cannot read the file";
    bool ok = false;
    try {
        ok = data && qv::decode(static_cast<uint8_t*>(data), n, doc, error);
    } catch (const std::bad_alloc&) { error = "Not enough memory"; doc = qv::Decoded(); }
    SDL_free(data);
    format = doc.format;
    if (!ok) say(error);
    if (doc.frames.size() > 1) nextFrame = SDL_GetTicks() + doc.delays[0];
    updateTitle();
    redraw = true;
    return ok;
}
void openFile(const std::string& p) {
    if (!mayDiscard()) return;
    load(p);
    scanFolder();
}
void step(int delta) {
    if (folder.empty() || !mayDiscard()) return;
    int n = int(folder.size());
    folderPos = folderPos < 0 ? 0 : (folderPos + delta + n) % n;
    load(folder[folderPos]);
}

// editing an animated GIF keeps only the visible frame
void collapseFrames() {
    if (doc.frames.size() <= 1) return;
    Image keep = std::move(doc.frames[frame]);
    doc.frames.clear(); doc.delays.clear();
    doc.frames.push_back(std::move(keep));
    frame = 0;
    dropTiles();
    say("Animated GIF: editing keeps only the visible frame");
}
// limits the memory used by the history (at least one step stays)
void trimHistory() {
    for (;;) {
        size_t total = 0;
        const qv::Stored* last = nullptr;
        for (const State& st : undoStack)
            if (st.base.get() != last) { last = st.base.get(); total += last->bytes(); }
        // if the disk is not writable the copies stay in RAM: keep only a few
        size_t limit = last && !last->onDisk() ? 64u : 1024u;
        if (undoStack.size() <= 1 || (total <= limit * 1024 * 1024 && undoStack.size() <= 60)) return;
        undoStack.erase(undoStack.begin());
    }
}
void changed() {
    redoStack.clear();
    dirty = true; hasSelection = false;
    dropTiles(); updateTitle();
    redraw = true;
}
State snapshot() {
    return {drawBase ? drawBase : std::make_shared<const qv::Stored>(*current()), strokes};
}
void compose() {
    doc.frames[0] = Image(); // only one image in RAM at a time
    doc.frames[0] = drawBase->load();
    for (const qv::Stroke& st : strokes) qv::paint(doc.frames[0], st);
}

template <class F> void edit(F op) {
    if (!current()) return;
    try {
        collapseFrames();
        State before = snapshot();
        op(*current()); // edits in place; if it fails the image stays as it was
        undoStack.push_back(std::move(before));
        drawBase.reset(); strokes.clear();
        trimHistory();
    } catch (const std::bad_alloc&) { say("Not enough memory"); return; }
    fitMode = true;
    changed();
}
void addStroke(const qv::Stroke& st) {
    if (!current()) return;
    try {
        State before = snapshot();
        drawBase = before.base;
        undoStack.push_back(std::move(before));
        strokes.push_back(st);
        qv::paint(doc.frames[0], st);
        trimHistory();
    } catch (const std::bad_alloc&) { say("Not enough memory"); return; }
    changed();
}
// the eraser removes drawn strokes without touching the photo
void eraseAt(float x, float y, float tolerance) {
    bool hit = false;
    for (const qv::Stroke& st : strokes) if (qv::touches(st, x, y, tolerance)) hit = true;
    if (!hit) return;
    if (!erasedSomething) { undoStack.push_back(snapshot()); trimHistory(); erasedSomething = true; }
    strokes.erase(std::remove_if(strokes.begin(), strokes.end(),
                  [&](const qv::Stroke& st) { return qv::touches(st, x, y, tolerance); }), strokes.end());
    compose();
    changed();
}
void history(std::vector<State>& from, std::vector<State>& to) {
    if (from.empty() || !current()) return;
    try {
        to.push_back(snapshot());
        State st = std::move(from.back());
        from.pop_back();
        drawBase = st.base;
        strokes = std::move(st.strokes);
        compose();
        if (strokes.empty()) drawBase.reset();
    } catch (const std::bad_alloc&) { say("Not enough memory"); return; }
    dirty = true; hasSelection = false;
    dropTiles(); updateTitle();
}

void save(std::string target, bool confirmed = false) {
    Image* img = current();
    if (!img) return;
    if (extension(target).empty()) target += ".png";
    if (!qv::canEncode(extension(target))) { say("Unsupported save format: use PNG"); return; }
    if (!confirmed && SDL_GetPathInfo(target.c_str(), nullptr)) {
        std::string q = baseName(target) == baseName(path) && dirName(target) == dirName(path)
                            ? "You are about to overwrite the ORIGINAL image:\n" : "The file already exists:\n";
        if (!confirm("Overwrite?", q + baseName(target), "Overwrite")) return;
    }
    std::vector<uint8_t> bytes;
    std::string error;
    try {
        if (!qv::encode(*img, extension(target), bytes, error)) { say(error); return; }
    } catch (const std::bad_alloc&) { say("Not enough memory"); return; }
    // write to a temporary file, then replace: the original is never left half written
    std::string tmp = target + ".quickview-tmp";
    if (!SDL_SaveFile(tmp.c_str(), bytes.data(), bytes.size()) || !SDL_RenamePath(tmp.c_str(), target.c_str())) {
        SDL_RemovePath(tmp.c_str());
        say("Saving failed");
        return;
    }
    path = target; dirty = false; fileBytes = bytes.size(); format = extension(target);
    for (char& c : format) c = char(SDL_toupper((unsigned char)c));
    scanFolder(); updateTitle();
    say("Saved: " + baseName(target));
}

// "Save a copy": a new name next to the original, without overwriting anything
void saveCopy() {
    std::string e = extension(path);
    if (!qv::canEncode(e)) e = "png";
    std::string n = baseName(path);
    std::string stem = dirName(path) + n.substr(0, n.find_last_of('.')) + "-edited";
    std::string target = stem + "." + e;
    for (int i = 2; SDL_GetPathInfo(target.c_str(), nullptr); i++) target = stem + "-" + std::to_string(i) + "." + e;
    save(target, true);
}

void SDLCALL dialogDone(void* userdata, const char* const* files, int) {
    if (!files || !files[0]) return;
    SDL_LockMutex(dialogLock);
    (userdata ? dialogSave : dialogOpen) = files[0];
    SDL_UnlockMutex(dialogLock);
    SDL_Event e{};
    e.type = dialogEvent;
    SDL_PushEvent(&e);
}
void showOpen() {
    static const SDL_DialogFileFilter f[] = {
        {"Images, audio and video", "jpg;jpeg;png;bmp;gif;webp;tif;tiff;ico;cur;mp4;m4v;mkv;webm;avi;mov;wmv;flv;mpg;mpeg;ts;m2ts;mts;3gp;ogv;vob;mp3;wav;flac;ogg;oga;opus;m4a;aac;wma;aiff;aif;ac3;mka;amr"},
        {"Images", "jpg;jpeg;png;bmp;gif;webp;tif;tiff;ico;cur"}, {"Video", kVideoTypes}, {"Audio", kAudioTypes},
        {"All files", "*"}};
    SDL_ShowOpenFileDialog(dialogDone, nullptr, win, f, 5, nullptr, false);
}
void showSave() {
    static const SDL_DialogFileFilter f[] = {
        {"PNG", "png"}, {"JPEG", "jpg;jpeg"}, {"WebP", "webp"}, {"TIFF", "tif;tiff"}, {"BMP", "bmp"}, {"ICO", "ico"}};
    // suggest a new name, to leave the original alone
    static std::string suggestion;
    std::string e = extension(path);
    if (!qv::canEncode(e)) e = "png";
    std::string n = baseName(path);
    suggestion = dirName(path) + n.substr(0, n.find_last_of('.')) + "-edited." + e;
    // the format of the open image is offered first
    static SDL_DialogFileFilter sorted[6];
    std::copy(f, f + 6, sorted);
    std::stable_partition(sorted, sorted + 6, [&e](const SDL_DialogFileFilter& x) {
        return (";" + std::string(x.pattern) + ";").find(";" + e + ";") != std::string::npos;
    });
    SDL_ShowSaveFileDialog(dialogDone, &suggestion, win, sorted, 6, suggestion.c_str());
}

float currentRatio() {
    Image* img = current();
    if (ratio == 1 && img) return float(img->w) / img->h;
    return ratioH[ratio] ? float(ratioW[ratio]) / ratioH[ratio] : 0;
}
// selects the largest centered rectangle with the chosen ratio
void presetSelection() {
    Image* img = current();
    float r = currentRatio();
    hasSelection = false;
    if (!img || r <= 0) return;
    float w = std::min(float(img->w), img->h * r), h = w / r;
    selection = {std::floor((img->w - w) / 2), std::floor((img->h - h) / 2), std::round(w), std::round(h)};
    hasSelection = true;
}
void syncFields() {
    Image* img = current();
    fieldW = img ? std::to_string(img->w) : "";
    fieldH = img ? std::to_string(img->h) : "";
    freshField = true;
}
void setTab(int t) {
    tab = t; ratio = 0; hasSelection = false; field = 0;
    syncFields();
    if (t == 1) SDL_StartTextInput(win); else SDL_StopTextInput(win);
}
void applyEdit() {
    if (!editing) return;
    if (tab == 0) {
        if (!hasSelection || selection.w < 1 || selection.h < 1) return;
        SDL_FRect s = selection;
        edit([s](Image& i) { i = qv::crop(i, int(s.x), int(s.y), int(std::lround(s.w)), int(std::lround(s.h))); });
    } else {
        int w = SDL_atoi(fieldW.c_str()), h = SDL_atoi(fieldH.c_str());
        if (w < 1 || h < 1 || w > qv::kMaxSide || h > qv::kMaxSide || uint64_t(w) * h > qv::kMaxPixels) {
            say("Invalid size"); return;
        }
        edit([w, h](Image& i) { i = qv::resize(i, w, h); });
    }
    syncFields();
}

void syncFields();
SDL_FRect viewArea();
void setSize(float mx) {
    float t = std::clamp((mx - sizeRect.x) / sizeRect.w, 0.f, 1.f);
    penSize[tool == 1] = 2 + t * 46;
}

void setAngle(float mx) {
    float t = std::clamp((mx - rulerRect.x) / rulerRect.w, 0.f, 1.f);
    angle = std::round(t * 720 - 360);
    redraw = true;
}
// fine tuning: mouse wheel or arrow keys
void nudgeAngle(float d) { angle = std::clamp(angle + d, -360.f, 360.f); redraw = true; }
void applyAngle() {
    float a = std::fmod(angle, 360.f); // a full turn changes nothing
    angle = 0; custom = false;
    previewSource = Image();
    SDL_DestroyTexture(preview);
    preview = nullptr;
    if (a != 0) { bool trim = trimCorners;
        edit([a, trim](Image& i) { i = qv::straighten(i, a, trim); }); syncFields(); }
}
void startCustom() {
    if (!editing || !current()) return;
    if (justTurned) { // the double-click undoes the 180 turn made by its first click
        history(undoStack, redoStack);
        if (!redoStack.empty()) redoStack.pop_back();
        dirty = dirtyBeforeTurn;
        updateTitle();
        justTurned = false;
    }
    custom = true; angle = 0; fitMode = true; hasSelection = false; ratio = 0; tab = 0;
    SDL_StopTextInput(win);
    // reduced copy for an instant preview while dragging
    SDL_FRect v = viewArea();
    const Image* from = current();
    while (from->w > v.w * 1.5f || from->h > v.h * 1.5f) { previewSource = qv::half(*from); from = &previewSource; }
    if (from == current()) previewSource = *from;
    previewAngle = 1000;
}

void* nativeWindow() {
#ifdef _WIN32
    return SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#else
    return nullptr;
#endif
}
#ifdef _WIN32
const char* const kBin = "Recycle Bin";
#else
const char* const kBin = "Trash";
#endif

void deleteFile() {
    bool playable = media::active();
    if ((!current() && !playable) || !shell::available()) return;
    std::string target = path;
    danger = true;
    bool yes = confirm(playable ? "Delete file?" : "Delete photo?", baseName(target) + std::string("\nIt will be moved to the ") + kBin + "." +
                       (dirty ? "\nUnsaved changes will be lost." : ""), "Delete");
    danger = false;
    if (!yes) return;
    media::close(); // the file must not stay open
    if (!shell::recycle(nativeWindow(), target)) { if (playable) load(target); say("Cannot delete the file"); return; }
    // go to the next photo in the folder
    int position = folderPos;
    dirty = false;
    dropTiles();
    doc = qv::Decoded();
    undoStack.clear(); redoStack.clear(); drawBase.reset(); strokes.clear();
    resetModes();
    scanFolder();
    if (!folder.empty()) {
        folderPos = std::clamp(position, 0, int(folder.size()) - 1);
        std::string next = folder[folderPos];
        load(next);
        scanFolder();
    } else { path.clear(); updateTitle(); }
    say(std::string(playable ? "File" : "Photo") + " moved to the " + kBin);
}

// shows how the desktop will look and asks for confirmation
void chooseWallpaper() {
    if (!current() || !shell::available()) return;
    SDL_Rect screen;
    if (SDL_GetDisplayBounds(SDL_GetDisplayForWindow(win), &screen) && screen.h > 0) screenRatio = float(screen.w) / screen.h;
    Image reduced;
    const Image* from = current();
    while (from->w > 1000 && from->h > 600) { reduced = qv::half(*from); from = &reduced; }
    const Image& small = *from;
    wallPreview = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, small.w, small.h);
    if (!wallPreview) return;
    SDL_UpdateTexture(wallPreview, nullptr, small.px.data(), small.w * 4);
    SDL_SetTextureBlendMode(wallPreview, SDL_BLENDMODE_BLEND);
    bool yes = confirm("Set as wallpaper?", "This is how your desktop will look.", "Confirm");
    SDL_DestroyTexture(wallPreview);
    wallPreview = nullptr;
    if (yes) say(shell::setWallpaper(*current()) ? "Wallpaper updated" : "Cannot set the wallpaper");
}
void seekBar(float mx) {
    media::seek(std::clamp((mx - seekRect.x) / seekRect.w, 0.f, 1.f) * media::info().duration);
}
void volumeBar(float mx) { media::setVolume((mx - volumeRect.x) / volumeRect.w); redraw = true; }

void run(Cmd c, int arg = 0) {
    Image* img = current();
    if (c != ZMENU) zoomMenu = false;
    if (c != SAVEMENU) saveMenu = false;
    if (c != MENU) mainMenu = false;
    if (c != ROT180 && c != CUSTOM) justTurned = false;
    // the chosen angle is applied before doing anything else
    switch (c) {
        case PREV: case NEXT: case OPEN: case ROTL: case ROTR: case FLIPH: case FLIPV: case EDIT: case DRAW:
        case MENU: case MPRINT: case MCOPY: case MWALL: case TAB: case RATIO: case UNDO: case REDO: case SAVE: case SAVEMENU: case SAVEAS: case APPLY:
            if (custom && angle != 0) { applyAngle(); if (c == APPLY) { redraw = true; return; } }
            if (c == TAB || c == RATIO || c == DRAW) custom = false;
            break;
        default: break;
    }
    switch (c) {
        case OPEN: showOpen(); break;
        case PREV: step(-1); break;
        case NEXT: step(1); break;
        case ZOUT: zoomTo(zoom / 1.25f); break;
        case ZIN: zoomTo(zoom * 1.25f); break;
        case FIT: fitMode = true; break;
        case REAL: zoomTo(1); break;
        case ZSET: zoomTo(arg / 100.f); break;
        case ZMENU: zoomMenu = !zoomMenu; break;
        case FULL: fullscreen = !fullscreen; SDL_SetWindowFullscreen(win, fullscreen); break;
        case INFO: showInfo = !showInfo; break;
        case ROTL: edit([](Image& i) { qv::turn(i, 3); }); syncFields(); break;
        case ROTR: edit([](Image& i) { qv::turn(i, 1); }); syncFields(); break;
        case ROT180:
            if (custom) { applyAngle(); custom = false; }
            else {
                dirtyBeforeTurn = dirty;
                edit([](Image& i) { qv::turn(i, 2); });
                justTurned = true;
            }
            break;
        case CUSTOM: startCustom(); break;
        case MENU: if (img || media::active()) mainMenu = !mainMenu; break;
        case PLAY: media::play(!media::playing()); break;
        case SEEK: seeking = true; seekBar(mouseX); break;
        case VOLUME: turning = true; volumeBar(mouseX); break;
        case MUTE: media::mute(!media::muted()); break;
        case TIMELEFT: showLeft = !showLeft; break;
        case MPATH:
            if (img || media::active()) say(SDL_SetClipboardText(path.c_str()) ? "Path copied" : "Copy failed");
            break;
        case MCOPY:
            if (current()) say(shell::copyImage(nativeWindow(), *current()) ? "Photo copied to the clipboard" : "Copy failed");
            break;
        case MWALL: chooseWallpaper(); break;
        case MPRINT:
            if (current()) {
#ifndef _WIN32
                // there is no system print dialog here: ask before using the default printer
                if (!confirm("Print this photo?", "It will be sent to the default printer.", "Print")) break;
#endif
                render(true); // closes the menu before the print dialog
                inDialog = true;
                shell::Print result = shell::print(nativeWindow(), *current(), baseName(path));
                inDialog = false;
                if (result == shell::Print::Done) say("Photo sent to the printer");
                else if (result == shell::Print::Failed) say("Printing failed");
            }
            break;
        case MDELETE: deleteFile(); break;
        case RULER: ruling = true; setAngle(mouseX); break;
        case ANGLESET: angle = float(arg); break;
        case TRIM: trimCorners = !trimCorners; previewAngle = 1000; break;
        case DISCARD:
            if (dirty || angle != 0) {
                if (!confirm("Discard changes?", "All unsaved changes will be lost.",
                             "Discard changes", "Keep editing")) break;
                if (dirty) { std::string again = path; load(again); scanFolder(); } else resetModes();
            } else resetModes();
            fitMode = true;
            break;
        case FLIPH: edit([](Image& i) { qv::mirror(i, true); }); break;
        case FLIPV: edit([](Image& i) { qv::mirror(i, false); }); break;
        case WMIN: SDL_MinimizeWindow(win); break;
        case WMAX:
            if (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) SDL_RestoreWindow(win); else SDL_MaximizeWindow(win);
            break;
        case WCLOSE: { SDL_Event q{}; q.type = SDL_EVENT_QUIT; SDL_PushEvent(&q); } break;
        case EDIT:
            if (img) {
                bool on = !editing && !drawMode;
                resetModes();
                editing = on; fitMode = true; showInfo = false;
                syncFields();
            }
            break;
        case TAB: setTab(arg); break;
        case RATIO: ratio = arg; presetSelection(); break;
        case APPLY: applyEdit(); break;
        case UNDO: history(undoStack, redoStack); syncFields(); break;
        case REDO: history(redoStack, undoStack); syncFields(); break;
        case SAVE: case SAVEMENU: if (img && dirty) saveMenu = !saveMenu; break;
        case SAVEAS: if (img) showSave(); break;
        case SAVECOPY: if (img) saveCopy(); break;
        case SAVEOVER: {
            std::string e = extension(path);
            // choosing it in the menu is the confirmation; ICO and TIFF may hold several images
            if (img && qv::canEncode(e) &&
                ((e != "ico" && e != "tif" && e != "tiff") ||
                 confirm("Replace the original?", "Any other pages or sizes in the file will be lost.", "Replace")))
                save(path, true);
            break;
        }
        case FIELD: field = arg; freshField = true; break;
        case ASPECT: keepAspect = !keepAspect; break;
        case SLIDER: sliding = true; slide(mouseX); break;
        case DRAW: // only available while editing
            if (img && (editing || drawMode)) {
                bool on = !drawMode;
                resetModes();
                if (on) { drawMode = true; collapseFrames(); }
                else { editing = true; syncFields(); }
                fitMode = true; showInfo = false;
            }
            break;
        case TOOL: flyout = arg != 2 && tool == arg && !flyout; tool = arg; break;
        case COLOR: colorIndex[tool == 1] = arg; break;
        case STYLE: styleIndex[tool == 1] = arg; break;
        case PENSIZE: sizing = true; setSize(mouseX); break;
        case NONE: break;
    }
    redraw = true;
}

// ---------- drawing ----------

// the bold face sits next to the regular one
void loadBold(const std::string& regular) {
    const std::pair<const char*, const char*> names[] = {
        {"segoeui.ttf", "seguisb.ttf"}, {"arial.ttf", "arialbd.ttf"}, {"Arial.ttf", "Arial Bold.ttf"},
        {"tahoma.ttf", "tahomabd.ttf"}, {"DejaVuSans.ttf", "DejaVuSans-Bold.ttf"}};
    for (const auto& n : names) {
        size_t at = regular.rfind(n.first);
        if (at == std::string::npos || at + SDL_strlen(n.first) != regular.size()) continue;
        size_t size = 0;
        void* d = SDL_LoadFile((regular.substr(0, at) + n.second).c_str(), &size);
        if (!d) return;
        boldData.assign((unsigned char*)d, (unsigned char*)d + size);
        SDL_free(d);
        hasBold = stbtt_InitFont(&boldFont, boldData.data(), stbtt_GetFontOffsetForIndex(boldData.data(), 0)) != 0;
        return;
    }
}

void loadFont() {
    std::vector<std::string> candidates;
    if (const char* w = SDL_getenv("WINDIR")) {
        candidates.push_back(std::string(w) + "\\Fonts\\segoeui.ttf");
        candidates.push_back(std::string(w) + "\\Fonts\\arial.ttf");
        candidates.push_back(std::string(w) + "\\Fonts\\tahoma.ttf");
    }
    candidates.push_back("/System/Library/Fonts/Supplemental/Arial.ttf");
    candidates.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/TTF/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf");
    candidates.push_back("/usr/share/fonts/liberation-sans/LiberationSans-Regular.ttf");
    candidates.push_back("/usr/share/fonts/noto/NotoSans-Regular.ttf");
#if !defined(_WIN32) && !defined(__APPLE__)
    // any other distribution: ask fontconfig for the default font
    const char* args[] = {"fc-match", "-f", "%{file}", "sans", nullptr};
    if (SDL_Process* p = SDL_CreateProcess(args, true)) {
        size_t length = 0;
        char* found = static_cast<char*>(SDL_ReadProcess(p, &length, nullptr));
        if (found && length) candidates.push_back(std::string(found, length));
        SDL_free(found);
        SDL_DestroyProcess(p);
    }
#endif
    for (const std::string& c : candidates) {
        size_t n = 0;
        void* d = SDL_LoadFile(c.c_str(), &n);
        if (!d) continue;
        fontData.assign((unsigned char*)d, (unsigned char*)d + n);
        SDL_free(d);
        if (stbtt_InitFont(&font, fontData.data(), stbtt_GetFontOffsetForIndex(fontData.data(), 0))) {
            hasFont = true;
            loadBold(c);
            return;
        }
    }
}


const Glyph& glyph(Uint32 cp, int size) {
    bool heavy = boldText && hasBold;
    const stbtt_fontinfo& face = heavy ? boldFont : font;
    Uint64 key = Uint64(heavy) << 63 | Uint64(std::lround(size * ui * 4)) << 32 | cp;
    auto it = glyphs.find(key);
    if (it != glyphs.end()) return it->second;
    Glyph g{};
    int adv, lsb, asc, desc, gap;
    float sc = stbtt_ScaleForPixelHeight(&face, size * ui);
    stbtt_GetCodepointHMetrics(&face, int(cp), &adv, &lsb);
    stbtt_GetFontVMetrics(&face, &asc, &desc, &gap);
    g.advance = adv * sc;
    unsigned char* a = stbtt_GetCodepointBitmap(&face, 0, sc, int(cp), &g.w, &g.h, &g.x, &g.y);
    g.y += int(asc * sc);
    if (a && g.w > 0 && g.h > 0) {
        std::vector<uint8_t> rgba(size_t(g.w) * g.h * 4, 255);
        for (int i = 0; i < g.w * g.h; i++) rgba[i * 4 + 3] = a[i];
        g.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, g.w, g.h);
        SDL_UpdateTexture(g.tex, nullptr, rgba.data(), g.w * 4);
        SDL_SetTextureBlendMode(g.tex, SDL_BLENDMODE_BLEND);
    }
    stbtt_FreeBitmap(a, nullptr);
    return glyphs.emplace(key, g).first->second;
}
#ifdef _WIN32
// Segoe UI rendered by Windows (GDI), matching other apps
struct Label { SDL_Texture* tex; int w, h; };
std::map<std::pair<std::string, int>, Label> labels;
void clearLabels() {
    for (auto& l : labels) SDL_DestroyTexture(l.second.tex);
    labels.clear();
}
// Windows 11 has "Segoe UI Variable Text", sharper for small text
int CALLBACK found(const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM p) { *reinterpret_cast<bool*>(p) = true; return 0; }
const wchar_t* fontFace() {
    static const wchar_t* face = [] {
        bool has = false;
        HDC dc = CreateCompatibleDC(nullptr);
        EnumFontFamiliesW(dc, L"Segoe UI Variable Text", found, reinterpret_cast<LPARAM>(&has));
        DeleteDC(dc);
        return has ? L"Segoe UI Variable Text" : L"Segoe UI";
    }();
    return face;
}
const Label& label(const std::string& s, int size) {
    auto key = std::make_pair(s, int(std::lround(size * ui * 4)) + (boldText ? 1 << 20 : 0));
    auto it = labels.find(key);
    if (it != labels.end()) return it->second;
    if (labels.size() > 600) clearLabels();
    Label out{nullptr, 0, 0};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring wide(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &wide[0], n);
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT f = CreateFontW(-int(std::lround(size * 0.98f * ui)), 0, 0, 0, boldText ? FW_SEMIBOLD : FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, fontFace());
    HGDIOBJ oldFont = SelectObject(dc, f);
    SIZE ext{};
    GetTextExtentPoint32W(dc, wide.c_str(), n, &ext);
    if (ext.cx > 0 && ext.cy > 0 && ext.cx < 4096) {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = ext.cx;
        bi.bmiHeader.biHeight = -ext.cy;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bmp) {
            HGDIOBJ oldBmp = SelectObject(dc, bmp);
            SetBkColor(dc, 0);
            SetTextColor(dc, 0xFFFFFF);
            ExtTextOutW(dc, 0, 0, ETO_OPAQUE, nullptr, wide.c_str(), n, nullptr);
            GdiFlush();
            std::vector<uint8_t> rgba(size_t(ext.cx) * ext.cy * 4, 255);
            // a little gamma: light strokes on dark backgrounds look fuller and more readable
            for (size_t i = 0; i < size_t(ext.cx) * ext.cy; i++)
                rgba[i * 4 + 3] = uint8_t(std::lround(255 * std::pow(static_cast<uint8_t*>(bits)[i * 4 + 1] / 255.0, 0.72)));
            out.tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, ext.cx, ext.cy);
            SDL_UpdateTexture(out.tex, nullptr, rgba.data(), ext.cx * 4);
            SDL_SetTextureBlendMode(out.tex, SDL_BLENDMODE_BLEND);
            out.w = ext.cx; out.h = ext.cy;
            SelectObject(dc, oldBmp);
            DeleteObject(bmp);
        }
    }
    SelectObject(dc, oldFont);
    DeleteObject(f);
    DeleteDC(dc);
    return labels.emplace(key, out).first->second;
}
float text(const std::string& s, float x, float y, Uint8 shade, int size = 17, bool draw = true) {
    if (s.empty()) return 0;
    const Label& l = label(s, size);
    if (draw && l.tex) {
        SDL_SetTextureColorMod(l.tex, shade, shade, shade);
        SDL_FRect r = {std::floor(x), std::floor(y - (l.h - size * ui) / 2), float(l.w), float(l.h)};
        SDL_RenderTexture(ren, l.tex, nullptr, &r);
    }
    return float(l.w);
}
#else
float text(const std::string& s, float x, float y, Uint8 shade, int size = 17, bool draw = true) {
    if (!hasFont) {
        if (draw) { SDL_SetRenderDrawColor(ren, shade, shade, shade, 255); SDL_RenderDebugText(ren, x, y + 5 * ui, s.c_str()); }
        return 8.f * SDL_utf8strlen(s.c_str());
    }
    const char* p = s.c_str();
    size_t left = s.size();
    float start = x;
    while (left) {
        Uint32 cp = SDL_StepUTF8(&p, &left);
        if (!cp) break;
        const Glyph& g = glyph(cp, size);
        if (draw && g.tex) {
            SDL_SetTextureColorMod(g.tex, shade, shade, shade);
            SDL_FRect r = {std::floor(x) + g.x, std::floor(y) + g.y, float(g.w), float(g.h)};
            SDL_RenderTexture(ren, g.tex, nullptr, &r);
        }
        x += g.advance;
    }
    return x - start;
}
#endif
void textColor(const std::string& s, float x, float y, Uint8 r, Uint8 g, Uint8 b, int size) {
#ifdef _WIN32
    const Label& l = label(s, size);
    if (!l.tex) return;
    SDL_SetTextureColorMod(l.tex, r, g, b);
    SDL_FRect d = {std::floor(x), std::floor(y - (l.h - size * ui) / 2), float(l.w), float(l.h)};
    SDL_RenderTexture(ren, l.tex, nullptr, &d);
#else
    for (const char* p = s.c_str(); hasFont && *p;) {
        size_t left = SDL_strlen(p);
        const Glyph& gl = glyph(SDL_StepUTF8(&p, &left), size);
        if (gl.tex) {
            SDL_SetTextureColorMod(gl.tex, r, g, b);
            SDL_FRect d = {std::floor(x) + gl.x, std::floor(y) + gl.y, float(gl.w), float(gl.h)};
            SDL_RenderTexture(ren, gl.tex, nullptr, &d);
        }
        x += gl.advance;
    }
#endif
}
float textWidth(const std::string& s, int size = 17) { return text(s, 0, 0, 0, size, false); }
void textCentered(const std::string& s, const SDL_FRect& r, Uint8 shade, int size = 17) {
    text(s, r.x + (r.w - textWidth(s, size)) / 2, r.y + (r.h - size * ui) / 2, shade, size);
}
// shortens long texts with "..."
std::string fitText(std::string s, float maxW, int size = 17) {
    if (textWidth(s, size) <= maxW) return s;
    while (!s.empty() && textWidth(s + "...", size) > maxW) {
        do s.pop_back(); while (!s.empty() && (s.back() & 0xC0) == 0x80);
        if (!s.empty() && (unsigned char)s.back() >= 0xC0) s.pop_back();
    }
    return s + "...";
}

void fill(SDL_FRect r, Uint8 red, Uint8 g, Uint8 b, Uint8 a = 255) {
    SDL_SetRenderDrawColor(ren, red, g, b, a);
    SDL_RenderFillRect(ren, &r);
}

SDL_Texture* alphaTexture(int n, const std::vector<uint8_t>& alpha) {
    std::vector<uint8_t> rgba(size_t(n) * n * 4, 255);
    for (int i = 0; i < n * n; i++) rgba[i * 4 + 3] = alpha[i];
    SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, n, n);
    SDL_UpdateTexture(t, nullptr, rgba.data(), n * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return t;
}
// rectangle with rounded, antialiased corners
void roundRect(SDL_FRect r, float radius, Uint8 v, Uint8 g, Uint8 b, Uint8 alpha = 255) {
    int n = std::max(1, int(std::min({radius * ui, r.w / 2, r.h / 2})));
    r = {std::floor(r.x), std::floor(r.y), std::floor(r.w), std::floor(r.h)};
    SDL_Texture*& t = corners[n];
    if (!t) {
        std::vector<uint8_t> a(size_t(n) * n);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
                a[y * n + x] = uint8_t(255 * std::clamp(n - std::hypot(n - x - 0.5f, n - y - 0.5f) + 0.5f, 0.f, 1.f));
        t = alphaTexture(n, a);
    }
    float c = float(n);
    fill({r.x + c, r.y, r.w - 2 * c, r.h}, v, g, b, alpha);
    fill({r.x, r.y + c, c, r.h - 2 * c}, v, g, b, alpha);
    fill({r.x + r.w - c, r.y + c, c, r.h - 2 * c}, v, g, b, alpha);
    SDL_SetTextureColorMod(t, v, g, b);
    SDL_SetTextureAlphaMod(t, alpha);
    for (int i = 0; i < 4; i++) {
        SDL_FRect d = {r.x + (i & 1 ? r.w - c : 0), r.y + (i & 2 ? r.h - c : 0), c, c};
        int f = (i & 1 ? SDL_FLIP_HORIZONTAL : 0) | (i & 2 ? SDL_FLIP_VERTICAL : 0);
        SDL_RenderTextureRotated(ren, t, nullptr, &d, 0, nullptr, SDL_FlipMode(f));
    }
}

// popover frame: soft shadow, thin border, rounded corners
void popup(const SDL_FRect& r) {
    for (int i = 6; i >= 1; i--) {
        float d = i * 2.5f * ui;
        roundRect({r.x - d, r.y - d + 4 * ui, r.w + 2 * d, r.h + 2 * d}, 14 + i * 2.5f, 0, 0, 0, 11);
    }
    roundRect({r.x - 1, r.y - 1, r.w + 2, r.h + 2}, 15, 88, 88, 88);
    roundRect(r, 14, 45, 45, 45);
}

// 0..1 progress (ease out) of an element that just appeared
float appear(int key, bool visible = true) {
    if (!visible) { starts.erase(key); return 0; }
    auto it = starts.emplace(key, frameTime).first;
    float t = std::min(1.f, (frameTime - it->second) / 150.f);
    if (t < 1) animating = true;
    return 1 - (1 - t) * (1 - t) * (1 - t);
}
// while appearing, the element is drawn apart so it can fade and slide
bool beginLayer(float t) {
    if (t >= 1) return false;
    int ow, oh;
    SDL_GetRenderOutputSize(ren, &ow, &oh);
    float w = 0, h = 0;
    if (layer) SDL_GetTextureSize(layer, &w, &h);
    if (!layer || int(w) != ow || int(h) != oh) {
        SDL_DestroyTexture(layer);
        layer = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, ow, oh);
    }
    if (!layer || !SDL_SetRenderTarget(ren, layer)) return false;
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 0);
    SDL_RenderClear(ren);
    return true;
}
void endLayer(bool used, float t, float dx, float dy) {
    if (!used) return;
    SDL_SetRenderTarget(ren, nullptr);
    Uint8 a = Uint8(255 * t);
    SDL_SetTextureBlendMode(layer, SDL_BLENDMODE_BLEND_PREMULTIPLIED);
    SDL_SetTextureColorMod(layer, a, a, a);
    SDL_SetTextureAlphaMod(layer, a);
    float w, h;
    SDL_GetTextureSize(layer, &w, &h);
    SDL_FRect d = {std::round((1 - t) * dx), std::round((1 - t) * dy), w, h};
    SDL_RenderTexture(ren, layer, nullptr, &d);
}

// Original icons: line segments on a 24x24 grid
std::vector<float> iconSegments(int id) {
    std::vector<float> s;
    auto line = [&](float a, float b, float c, float d) { s.insert(s.end(), {a, b, c, d}); };
    auto poly = [&](std::initializer_list<float> p) {
        const float* v = p.begin();
        for (size_t i = 0; i + 3 < p.size(); i += 2) line(v[i], v[i + 1], v[i + 2], v[i + 3]);
    };
    auto box = [&](float a, float b, float c, float d) { poly({a, b, c, b, c, d, a, d, a, b}); };
    auto arc = [&](float cx, float cy, float r, float from, float to) {
        const int n = 20;
        for (int i = 0; i < n; i++) {
            float a = (from + (to - from) * i / n) * 0.0174533f, b = (from + (to - from) * (i + 1) / n) * 0.0174533f;
            line(cx + r * std::cos(a), cy + r * std::sin(a), cx + r * std::cos(b), cy + r * std::sin(b));
        }
    };
    switch (id) {
        case I_EDIT: poly({4, 20, 5, 15, 16, 4, 20, 8, 9, 19, 4, 20}); line(14, 6, 18, 10); break;
        case I_ROTR: case I_ROTL: {
            arc(12, 12, 8, 180, 400); line(18.13f, 17.14f, 14.8f, 20); poly({14.6f, 15.4f, 14.6f, 20.2f, 19.4f, 20.2f});
            box(10.6f, 10.6f, 13.4f, 13.4f);
            if (id == I_ROTL) for (size_t i = 0; i < s.size(); i += 2) s[i] = 24 - s[i]; // mirrored
            break;
        }
        case I_ROT180:
            arc(12, 12, 8, 200, 330); poly({19.5f, 3.5f, 19.2f, 8.2f, 14.6f, 7.8f});
            arc(12, 12, 8, 20, 150); poly({4.5f, 20.5f, 4.8f, 15.8f, 9.4f, 16.2f});
            break;
        case I_CUSTOM: line(3, 8, 21, 8); line(3, 16, 21, 16); arc(9, 8, 2.5f, 0, 360); arc(15, 16, 2.5f, 0, 360); break;
        case I_FOLDER: poly({3, 18, 3, 6, 9, 6, 11, 8.5f, 21, 8.5f, 21, 18, 3, 18}); break;
        case I_SAVE: poly({4, 4, 16, 4, 20, 8, 20, 20, 4, 20, 4, 4}); box(8, 13, 16, 20); poly({8, 4, 8, 9, 14, 9, 14, 4}); break;
        case I_INFO: arc(12, 12, 9, 0, 360); line(12, 11, 12, 17); line(12, 7.2f, 12, 7.4f); break;
        case I_FIT: box(3, 5, 21, 19); box(8, 9, 16, 15); break;
        case I_FULL: poly({4, 9, 4, 4, 9, 4}); poly({15, 4, 20, 4, 20, 9}); poly({20, 15, 20, 20, 15, 20}); poly({9, 20, 4, 20, 4, 15}); break;
        case I_MINUS: arc(10.5f, 10.5f, 6.5f, 0, 360); line(15.5f, 15.5f, 21, 21); line(7.5f, 10.5f, 13.5f, 10.5f); break;
        case I_PLUS: arc(10.5f, 10.5f, 6.5f, 0, 360); line(15.5f, 15.5f, 21, 21); line(7.5f, 10.5f, 13.5f, 10.5f); line(10.5f, 7.5f, 10.5f, 13.5f); break;
        case I_PLAY: poly({7, 4, 20, 12, 7, 20, 7, 4}); break;
        case I_PAUSE: box(7, 5, 10, 19); box(14, 5, 17, 19); break;
        case I_SOUND: poly({4, 9, 8, 9, 13, 5, 13, 19, 8, 15, 4, 15, 4, 9}); arc(13, 12, 4, -55, 55); arc(13, 12, 8, -55, 55); break;
        case I_MUTE: poly({4, 9, 8, 9, 13, 5, 13, 19, 8, 15, 4, 15, 4, 9}); line(16, 9, 22, 15); line(22, 9, 16, 15); break;
        case I_NOTE: poly({9, 18, 9, 5, 19, 3, 19, 16}); arc(6.5f, 18, 2.5f, 0, 360); arc(16.5f, 16, 2.5f, 0, 360); break;
        case I_LESS: line(5, 12, 19, 12); break;
        case I_MORE: line(5, 12, 19, 12); line(12, 5, 12, 19); break;
        case I_LEFT: poly({15, 5, 8, 12, 15, 19}); break;
        case I_RIGHT: poly({9, 5, 16, 12, 9, 19}); break;
        case I_DOWN: poly({7, 10, 12, 15, 17, 10}); break;
        case I_FLIPH: line(12, 3, 12, 21); poly({9, 6, 9, 18, 3, 18, 9, 6}); poly({15, 6, 15, 18, 21, 18, 15, 6}); break;
        case I_FLIPV: line(3, 12, 21, 12); poly({6, 9, 18, 9, 18, 3, 6, 9}); poly({6, 15, 18, 15, 18, 21, 6, 15}); break;
        case I_CROP: poly({7, 2, 7, 17, 22, 17}); poly({2, 7, 17, 7, 17, 22}); break;
        case I_SIZE: box(3, 11, 13, 21); poly({14, 4, 20, 4, 20, 10}); line(20, 4, 13, 11); break;
        case I_UNDO: poly({9, 5, 4, 10, 9, 15}); line(4, 10, 14, 10); arc(14, 15, 5, -90, 90); line(14, 20, 10, 20); break;
        case I_REDO: poly({15, 5, 20, 10, 15, 15}); line(20, 10, 10, 10); arc(10, 15, 5, 90, 270); line(10, 20, 14, 20); break;
        case I_CLOSE: line(6, 6, 18, 18); line(18, 6, 6, 18); break;
        case I_DIM: box(4, 4, 20, 20); poly({9, 9, 9, 15, 15, 15}); break;
        case I_DISK: box(4, 6, 20, 18); line(4, 14, 20, 14); line(16.5f, 16, 17, 16); break;
        case I_WMIN: line(5, 12, 19, 12); break;
        case I_WMAX: box(5.5f, 5.5f, 18.5f, 18.5f); break;
        case I_WRESTORE: box(5, 8, 16, 19); poly({8, 8, 8, 5, 19, 5, 19, 16, 16, 16}); break;
        case I_MENU: for (float yy : {6.f, 12.f, 18.f}) { line(4, yy, 4.4f, yy); line(9, yy, 20, yy); } break;
        case I_PRINT: poly({7, 9, 7, 3, 17, 3, 17, 9}); poly({7, 17, 3, 17, 3, 9, 21, 9, 21, 17, 17, 17}); box(7, 14, 17, 21); break;
        case I_COPY: box(8, 8, 20, 21); poly({16, 8, 16, 3, 4, 3, 4, 16, 8, 16}); break;
        case I_PATH: poly({10, 7, 7, 7, 3, 12, 7, 17, 10, 17}); poly({14, 7, 17, 7, 21, 12, 17, 17, 14, 17}); line(9, 12, 15, 12); break;
        case I_WALL: box(3, 4, 21, 17); poly({3, 15, 9, 9, 14, 14, 17, 11, 21, 15}); line(9, 21, 15, 21); line(12, 17, 12, 21); break;
        case I_TRASH: line(4, 6, 20, 6); poly({9, 6, 9, 3, 15, 3, 15, 6}); poly({6, 6, 7, 21, 17, 21, 18, 6}); line(10, 10, 10, 17); line(14, 10, 14, 17); break;
        case I_PEN: poly({8, 3, 8, 11, 12, 21, 16, 11, 16, 3}); line(8, 11, 16, 11); line(12, 16, 12, 21); break;
        case I_MARKER: poly({7, 3, 7, 12, 9, 15, 15, 15, 17, 12, 17, 3}); line(7, 12, 17, 12); poly({9, 15, 9, 21, 15, 18, 15, 15}); break;
        case I_ERASER: poly({3, 15, 13, 5, 20, 12, 12, 20, 8, 20, 3, 15}); line(8, 10, 15, 17); line(12, 20, 21, 20); break;
        case I_STYLE0: case I_STYLE0 + 1: case I_STYLE0 + 2:
            poly({6, 5, 17, 5, 7, 11, 17, 11, 7, 17, 15, 17});
            if (id > I_STYLE0) poly({12, 14, 15, 17, 12, 20});
            if (id > I_STYLE0 + 1) poly({9, 2, 6, 5, 9, 8});
            break;
        case I_STYLE0 + 3: case I_STYLE0 + 4: case I_STYLE0 + 5:
            line(5, 5, 19, 19);
            if (id > I_STYLE0 + 3) poly({5, 13, 5, 5, 13, 5});
            if (id > I_STYLE0 + 4) poly({19, 11, 19, 19, 11, 19});
            break;
    }
    return s;
}
void icon(int id, float cx, float cy, Uint32 rgb, float size = 20) {
    int n = std::max(8, int(size * ui));
    SDL_Texture*& t = icons[id * 1000 + n];
    if (!t) {
        std::vector<float> s = iconSegments(id);
        std::vector<uint8_t> a(size_t(n) * n);
        float k = 24.f / n, half = std::max(0.75f, 0.65f * n / 20.f) * k;
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                float px = (x + 0.5f) * k, py = (y + 0.5f) * k, best = 1e9f;
                for (size_t i = 0; i < s.size(); i += 4) {
                    float dx = s[i + 2] - s[i], dy = s[i + 3] - s[i + 1], len = dx * dx + dy * dy;
                    float u = len > 0 ? std::clamp(((px - s[i]) * dx + (py - s[i + 1]) * dy) / len, 0.f, 1.f) : 0;
                    best = std::min(best, std::hypot(px - s[i] - u * dx, py - s[i + 1] - u * dy));
                }
                a[y * n + x] = uint8_t(255 * std::clamp((half - best) / k + 0.5f, 0.f, 1.f));
            }
        t = alphaTexture(n, a);
    }
    SDL_SetTextureColorMod(t, rgb >> 16, (rgb >> 8) & 255, rgb & 255);
    SDL_FRect r = {std::floor(cx - n / 2.f), std::floor(cy - n / 2.f), float(n), float(n)};
    SDL_RenderTexture(ren, t, nullptr, &r);
}

bool over(const SDL_FRect& r) {
    SDL_FPoint m = {mouseX, mouseY};
    return SDL_PointInRectFloat(&m, &r);
}
// ---------- "Fusion" theme ----------
// black, white and grey; color is reserved for saving, applying and destructive actions
constexpr Uint32 kBackground = 0x1B1B1B, kBar = 0x262626, kEdge = 0x141414, kLine = 0x3C3C3C,
                 kSurface = 0x2D2D2D, kButton = 0x3A3A3A, kText = 0xF5F5F5, kMuted = 0xD4D4D4,
                 kDisabled = 0x8C8C8C, kAccent = 0xEEEEEC, kOnAccent = 0x161618, kWhite = 0xFFFFFF,
                 kSave = 0x5B9DF5, kApply = 0x4CC38A, kDanger = 0xE0494F, kDangerText = 0xFF8589,
                 kOnColor = 0x0B0D10;

void box(const SDL_FRect& r, float radius, Uint32 c, Uint8 alpha = 255) {
    roundRect(r, radius, c >> 16, (c >> 8) & 255, c & 255, alpha);
}
void solid(const SDL_FRect& r, Uint32 c, Uint8 alpha = 255) { fill(r, c >> 16, (c >> 8) & 255, c & 255, alpha); }
void write(const std::string& s, float x, float y, Uint32 c, int size = 16) {
    textColor(s, x, y, c >> 16, (c >> 8) & 255, c & 255, size);
}
void writeCentered(const std::string& s, const SDL_FRect& r, Uint32 c, int size = 16) {
    write(s, r.x + (r.w - textWidth(s, size)) / 2, r.y + (r.h - size * ui) / 2, c, size);
}
// semi-bold text for titles and headings
struct Bold { Bold() { boldText = true; } ~Bold() { boldText = false; } };

Uint32 lighten(Uint32 c, float amount) {
    Uint32 out = 0;
    for (int shift = 0; shift <= 16; shift += 8) {
        float v = float((c >> shift) & 255);
        out |= Uint32(v + (255 - v) * amount) << shift;
    }
    return out;
}

enum Look { GHOST, TONAL, ACCENT, RAISED, SAVE_BLUE, APPLY_GREEN };

// button: icon and/or label; a GHOST button shows its background only on hover
void button(SDL_FRect r, Cmd c, int arg, int ic, const std::string& label = "", bool enabled = true,
            Look look = GHOST, float radius = 10) {
    float& level = hovers[int(r.x) * 8192 + int(r.y)];
    float target = enabled && over(r) ? 1.f : 0.f;
    if (level != target) {
        level = target > level ? std::min(target, level + frameStep / 120) : std::max(target, level - frameStep / 120);
        animating = true;
    }
    Uint32 ink = enabled ? kText : kDisabled;
    if (look == ACCENT) { box(r, radius, lighten(kAccent, 0.7f * level)); ink = kOnAccent; }
    else if (look == SAVE_BLUE || look == APPLY_GREEN) {
        box(r, radius, lighten(look == SAVE_BLUE ? kSave : kApply, 0.2f * level));
        ink = kOnColor;
    }
    else if (look == TONAL) box(r, radius, lighten(kButton, 0.09f * level));
    else if (look == RAISED) { box(r, radius, lighten(kBar, 0.07f * level)); box(r, radius, kWhite, 8); }
    else if (level > 0) box(r, radius, kButton, Uint8(255 * level));
    if (ic >= 0 && label.empty()) icon(ic, r.x + r.w / 2, r.y + r.h / 2, ink, 18);
    else if (ic >= 0) {
        float w = 23 * ui + textWidth(label, 15), x = r.x + (r.w - w) / 2;
        icon(ic, x + 8 * ui, r.y + r.h / 2, ink, 17);
        write(label, x + 23 * ui, r.y + (r.h - 15 * ui) / 2, ink, 15);
    } else writeCentered(label, r, ink, 15);
    hits.push_back({r, c, arg, enabled});
}

// floating pill over the photo area
void swatch(float cx, float cy, float d, Uint32 c) { box({cx - d / 2, cy - d / 2, d, d}, 100, c); }
void pill(const SDL_FRect& r) {
    box({r.x - 1, r.y - 1, r.w + 2, r.h + 2}, 100, kLine);
    box(r, 100, kBar);
}
void switchControl(float x, float y, bool on) {
    box({x, y, 36 * ui, 20 * ui}, 100, on ? kAccent : kButton);
    box({x + (on ? 18 : 2) * ui, y + 2 * ui, 16 * ui, 16 * ui}, 100, on ? kOnAccent : kWhite);
}
// small triangle that links a popover to the button that opened it
void pointer(float cx, float edge, bool upwards) {
    int size = int(8 * ui);
    for (int i = 0; i <= size; i++) {
        float half = float(size - i), y = std::floor(edge) + (upwards ? -i - 1 : i);
        solid({cx - half - 1, y, 2 * half + 2, 1}, kLine);
        if (half > 0) solid({cx - half, y + (upwards ? 1 : -1), 2 * half, 1}, kSurface);
    }
}
std::string humanSize(Uint64 b) {
    char s[32];
    if (b < 1024) SDL_snprintf(s, sizeof s, "%d bytes", int(b));
    else if (b < 1024 * 1024) SDL_snprintf(s, sizeof s, "%.1f KB", b / 1024.0);
    else SDL_snprintf(s, sizeof s, "%.1f MB", b / 1048576.0);
    return s;
}

qv::Stroke newStroke() {
    qv::Stroke st;
    Uint32 c = palette[colorIndex[tool == 1]];
    st.r = c >> 16; st.g = (c >> 8) & 255; st.b = c & 255;
    st.width = std::max(1.f, penSize[tool == 1] * ui / zoom);
    st.alpha = tool == 1 ? 0.45f : 1.f;
    st.line = styleIndex[tool == 1] >= 3;
    st.arrowEnd = styleIndex[tool == 1] % 3 >= 1;
    st.arrowStart = styleIndex[tool == 1] % 3 == 2;
    return st;
}
// preview of the stroke in progress, drawn in screen coordinates
void previewStroke(const qv::Stroke& src, const SDL_FRect& area, float ox, float oy, float scale) {
    qv::Stroke st = src;
    st.width *= scale;
    Image layer = Image::blank(int(area.w), int(area.h));
    for (size_t i = 0; i + 1 < st.pts.size(); i += 2) {
        st.pts[i] = ox + st.pts[i] * scale - std::floor(area.x);
        st.pts[i + 1] = oy + st.pts[i + 1] * scale - std::floor(area.y);
    }
    qv::paint(layer, st);
    SDL_Texture* t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, layer.w, layer.h);
    if (!t) return;
    SDL_UpdateTexture(t, nullptr, layer.px.data(), layer.w * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_FRect d = {std::floor(area.x), std::floor(area.y), float(layer.w), float(layer.h)};
    SDL_RenderTexture(ren, t, nullptr, &d);
    SDL_DestroyTexture(t);
}

// draws the texture into "full", processing only what falls inside "area"
void drawVisible(SDL_Texture* tex, const SDL_FRect& full, const SDL_FRect& area) {
    float tw = 0, th = 0;
    SDL_FRect vis;
    if (!tex || full.w <= 0 || full.h <= 0 || !SDL_GetRectIntersectionFloat(&full, &area, &vis)) return;
    SDL_GetTextureSize(tex, &tw, &th);
    float kx = full.w / tw, ky = full.h / th;
    // visible part of the texture, in whole pixels
    float x0 = std::max(0.f, std::floor((vis.x - full.x) / kx)), y0 = std::max(0.f, std::floor((vis.y - full.y) / ky));
    float x1 = std::min(tw, std::ceil((vis.x + vis.w - full.x) / kx)), y1 = std::min(th, std::ceil((vis.y + vis.h - full.y) / ky));
    if (x1 <= x0 || y1 <= y0) return;
    SDL_FRect src = {x0, y0, x1 - x0, y1 - y0};
    SDL_FRect dst = {full.x + x0 * kx, full.y + y0 * ky, src.w * kx, src.h * ky};
    SDL_RenderTexture(ren, tex, &src, &dst);
}

std::string clockText(double s) {
    int t = int(std::max(0.0, s));
    char b[24];
    if (t >= 3600) SDL_snprintf(b, sizeof b, "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60);
    else SDL_snprintf(b, sizeof b, "%d:%02d", t / 60, t % 60);
    return b;
}

// video fills the view; audio shows its cover (or a note) with title and artist
void drawMedia() {
    const media::Info& m = media::info();
    SDL_FRect v = viewArea();
    if (fullscreen) solid(v, 0x000000);
    float captionH = m.video ? 0 : 76 * ui;
    bool picture = m.video || m.cover;
    if (picture) {
        float aw = v.w, ah = std::max(1.f, v.h - captionH - (m.video ? 0 : 32 * ui));
        float k = std::min(aw / std::max(1, m.width), ah / std::max(1, m.height));
        if (!m.video) k = std::min(k, 1.f);
        SDL_FRect r = {0, 0, std::floor(m.width * k), std::floor(m.height * k)};
        r.x = std::floor(v.x + (v.w - r.w) / 2);
        r.y = std::floor(v.y + (v.h - captionH - r.h) / 2);
        media::setTarget(int(r.w), int(r.h));
        media::draw(ren, r);
        if (m.video) return;
    } else {
        SDL_FRect disc = {std::floor(v.x + v.w / 2 - 70 * ui), std::floor(v.y + v.h / 2 - 108 * ui), 140 * ui, 140 * ui};
        box(disc, 100, kSurface);
        icon(I_NOTE, disc.x + disc.w / 2, disc.y + disc.h / 2, kText, 64);
    }
    float y = v.y + v.h - captionH + (picture ? 4 * ui : -v.h / 2 + 130 * ui);
    std::string title = m.title.empty() ? baseName(path) : m.title;
    { Bold b; writeCentered(fitText(title, v.w - 60 * ui, 20), {v.x, y, v.w, 26 * ui}, kText, 20); }
    if (!m.artist.empty()) writeCentered(fitText(m.artist, v.w - 60 * ui, 16), {v.x, y + 32 * ui, v.w, 22 * ui}, kMuted, 16);
}

void drawMediaBar(float ow, float oh) {
    const media::Info& m = media::info();
    float top = oh - 50 * ui, h = 40 * ui, y = top + 6 * ui, bh = 28 * ui, mid = top + h / 2, ty = mid - 7 * ui;
    SDL_FRect bar = {14 * ui, top, ow - 28 * ui, h};
    pill(bar);
    hits.push_back({bar, NONE, 0, true});
    float x = bar.x + 10 * ui;
    button({x, y, 32 * ui, bh}, PREV, 0, I_LEFT, "", folder.size() > 1, GHOST, 100);
    button({x += 36 * ui, y, 40 * ui, bh}, PLAY, 0, media::playing() ? I_PAUSE : I_PLAY, "", true, TONAL, 100);
    button({x += 44 * ui, y, 32 * ui, bh}, NEXT, 0, I_RIGHT, "", folder.size() > 1, GHOST, 100);
    x += 44 * ui;
    // controls on the right, placed from the edge
    float right = bar.x + bar.w - 10 * ui;
    button({right -= 32 * ui, y, 32 * ui, bh}, FULL, 0, I_FULL, "", true, GHOST, 100);
    infoRect = {right -= 36 * ui, y, 32 * ui, bh};
    button(infoRect, INFO, 0, I_INFO, "", true, showInfo ? TONAL : GHOST, 100);
    if (m.audio) {
        float level = media::muted() ? 0 : media::volume();
        volumeRect = {right -= 98 * ui, mid - 2 * ui, 82 * ui, 4 * ui};
        box(volumeRect, 2, kButton);
        box({volumeRect.x, volumeRect.y, volumeRect.w * level, volumeRect.h}, 2, kAccent);
        swatch(volumeRect.x + volumeRect.w * level, mid, 14 * ui, kWhite);
        hits.push_back({{volumeRect.x - 9 * ui, y, volumeRect.w + 18 * ui, bh}, VOLUME, 0, true});
        button({right -= 46 * ui, y, 32 * ui, bh}, MUTE, 0, level > 0 ? I_SOUND : I_MUTE, "", true, GHOST, 100);
    }
    double now = media::position();
    std::string a = clockText(now), b = m.duration > 0 ? clockText(m.duration) : "--:--";
    // the slot is as wide as the longer form, so the progress bar does not move
    float wide = textWidth("-" + b, 14);
    if (showLeft && m.duration > 0) b = "-" + clockText(std::max(0.0, std::floor(m.duration) - std::floor(now)));
    write(a, x, ty, kText, 14);
    float from = x + wide + 14 * ui, to = right - wide - 24 * ui;
    SDL_FRect total = {right - wide - 16 * ui, y, wide + 12 * ui, bh};
    write(b, right - 10 * ui - textWidth(b, 14), ty, over(total) ? kText : kMuted, 14);
    if (m.duration > 0) hits.push_back({total, TIMELEFT, 0, true});
    seekRect = {from, mid - 2 * ui, std::max(1.f, to - from), 4 * ui};
    float t = m.duration > 0 ? float(std::clamp(now / m.duration, 0.0, 1.0)) : 0;
    box(seekRect, 2, kButton);
    box({seekRect.x, seekRect.y, seekRect.w * t, seekRect.h}, 2, kAccent);
    swatch(seekRect.x + seekRect.w * t, mid, 14 * ui, kWhite);
    if (m.duration > 0) hits.push_back({{seekRect.x - 8 * ui, y, seekRect.w + 16 * ui, bh}, SEEK, 0, true});
    if (!message.empty()) {
        std::string s = fitText(message, ow - 80 * ui, 14);
        pill({14 * ui, top - 48 * ui, textWidth(s, 14) + 32 * ui, h});
        write(s, 30 * ui, ty - 48 * ui, kText, 14);
    }
}

void drawImage() {
    if (media::active()) { drawMedia(); return; }
    Image* img = current();
    SDL_FRect view = viewArea();
    if (!img) {
        writeCentered("Drop a file here", {view.x, view.y + view.h / 2 - 30 * ui, view.w, 24 * ui}, kMuted, 18);
        button({view.x + view.w / 2 - 75 * ui, view.y + view.h / 2 + 14 * ui, 150 * ui, 38 * ui}, OPEN, 0, I_FOLDER,
               "Open file", true, ACCENT);
        return;
    }
    SDL_FRect r = imageRect();
    SDL_Rect clip = {int(view.x), int(view.y), int(view.w), int(view.h)};
    int level = 0;
    for (float z = zoom; z <= 0.5f && level < 6; z *= 2) level++;
    if (level != tileLevel) buildTiles(level);
    float sw = 0, sh = 0;
    if (scene) SDL_GetTextureSize(scene, &sw, &sh);
    if (!scene || int(sw) != int(view.w) || int(sh) != int(view.h)) {
        SDL_DestroyTexture(scene);
        scene = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, int(view.w), int(view.h));
        sceneGeneration = -1;
    }
    if (!scene) return;
    SDL_FRect local = {r.x - view.x, r.y - view.y, r.w, r.h};
    if (sceneGeneration != generation || !SDL_RectsEqualFloat(&local, &sceneRect)) {
        const Image& src = mip.empty() ? *img : mip;
        if (sceneGeneration != generation) {
            transparent = false;
            for (size_t i = 3; i < src.px.size() && !transparent; i += 4) transparent = src.px[i] != 255;
        }
        void* pixels = nullptr;
        int pitch = 0;
        if (!SDL_LockTexture(scene, nullptr, &pixels, &pitch)) return;
        qv::draw(src, static_cast<uint8_t*>(pixels), int(view.w), int(view.h), pitch, local.x, local.y, local.w, local.h,
                 zoom >= 2, transparent ? int(10 * ui) : 0);
        SDL_UnlockTexture(scene);
        sceneRect = local;
        sceneGeneration = generation;
    }
    SDL_SetTextureAlphaMod(scene, Uint8(255 * appear(1)));
    SDL_SetTextureBlendMode(scene, SDL_BLENDMODE_BLEND);
    // during free rotation only the preview is visible
    if (!custom) SDL_RenderTexture(ren, scene, nullptr, &view);
    SDL_SetRenderClipRect(ren, &clip);
    if (custom && !previewSource.empty()) {
        if (previewAngle != angle || !preview) {
            Image turned = qv::straighten(previewSource, angle, trimCorners);
            SDL_DestroyTexture(preview);
            preview = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, turned.w, turned.h);
            if (preview) SDL_UpdateTexture(preview, nullptr, turned.px.data(), turned.w * 4);
            previewAngle = angle;
        }
        float pw = 0, ph = 0;
        if (preview) SDL_GetTextureSize(preview, &pw, &ph);
        float full = float(img->w) / previewSource.w, k = zoom;
        if (fitMode && pw > 0)
            k = std::min({1.f, (view.w - 48 * ui) / (pw * full), (view.h - 48 * ui) / (ph * full)});
        float cx = r.x + r.w / 2, cy = r.y + r.h / 2;
        r = {std::floor(cx - pw * full * k / 2), std::floor(cy - ph * full * k / 2), pw * full * k, ph * full * k};
        drawVisible(preview, r, view);
        for (int i = 0; i <= 3; i++) {
            fill({std::floor(r.x + (r.w - 1) * i / 3), r.y, 1, r.h}, 255, 255, 255, 110);
            fill({r.x, std::floor(r.y + (r.h - 1) * i / 3), r.w, 1}, 255, 255, 255, 110);
        }
    }
    if (stroking) previewStroke(live, view, r.x, r.y, zoom);
    if (editing && tab == 0 && hasSelection) {
        SDL_FRect s = {r.x + selection.x * zoom, r.y + selection.y * zoom, selection.w * zoom, selection.h * zoom};
        float ix0 = std::floor(r.x), iy0 = std::floor(r.y), ix1 = std::ceil(r.x + r.w), iy1 = std::ceil(r.y + r.h);
        float x0 = std::round(s.x), y0 = std::round(s.y), x1 = std::round(s.x + s.w), y1 = std::round(s.y + s.h);
        s = {x0, y0, x1 - x0, y1 - y0};
        fill({ix0, iy0, ix1 - ix0, y0 - iy0}, 0, 0, 0, 150);
        fill({ix0, y1, ix1 - ix0, iy1 - y1}, 0, 0, 0, 150);
        fill({ix0, y0, x0 - ix0, y1 - y0}, 0, 0, 0, 150);
        fill({x1, y0, ix1 - x1, y1 - y0}, 0, 0, 0, 150);
        for (int i = 1; i < 3; i++) { // rule of thirds
            fill({s.x + s.w * i / 3, s.y, 1, s.h}, 255, 255, 255, 90);
            fill({s.x, s.y + s.h * i / 3, s.w, 1}, 255, 255, 255, 90);
        }
        SDL_SetRenderDrawColor(ren, 255, 255, 255, 255);
        SDL_RenderRect(ren, &s);
        float k = 12 * ui;
        for (int i = 0; i < 4; i++)
            roundRect({s.x + (i & 1) * s.w - k / 2, s.y + (i >> 1) * s.h - k / 2, k, k}, 6, 255, 255, 255);
    }
    SDL_SetRenderClipRect(ren, nullptr);
    if (!editing && !drawMode && folder.size() > 1 && mouseY > view.y && mouseY < view.y + view.h) {
        float d = 40 * ui, y = view.y + (view.h - d) / 2;
        const SDL_FRect arrows[] = {{14 * ui, y, d, d}, {view.w - d - 14 * ui, y, d, d}};
        for (int i = 0; i < 2; i++) {
            pill(arrows[i]);
            button(arrows[i], i ? NEXT : PREV, 0, i ? I_RIGHT : I_LEFT, "", true, GHOST, 100);
        }
    }
}

float toolsX(float ow) { return std::max(322 * ui, std::floor(ow / 2 - 82 * ui)); }

void drawTools(float x) {
    const int ic[] = {I_PEN, I_MARKER, I_ERASER};
    box({x, 5 * ui, 164 * ui, 32 * ui}, 100, kBackground);
    float left = x + 5 * ui;
    for (int i = 0; i < 3; i++) {
        SDL_FRect r = {left, 7 * ui, (i < 2 ? 54 : 46) * ui, 28 * ui};
        button(r, TOOL, i, -1, "", true, tool == i ? TONAL : GHOST, 100);
        if (i < 2) {
            float cx = r.x + 21 * ui;
            icon(ic[i], cx, r.y + 11 * ui, kText, 18);
            box({cx - 9 * ui, r.y + 22 * ui, 18 * ui, 3 * ui}, 2, palette[colorIndex[i]]);
            icon(I_DOWN, r.x + 42 * ui, r.y + r.h / 2, tool == i ? kText : kDisabled, 14);
        } else icon(ic[i], r.x + r.w / 2, r.y + r.h / 2, kText, 19);
        left += r.w;
    }
}

void drawFlyout(float toolsLeft, float ow) {
    int which = tool == 1;
    float center = toolsLeft + 82 * ui, y = topH() + 8 * ui;
    float anchor = center - (which ? 0 : 50 * ui);
    float w = 304 * ui, x = std::clamp(center - w / 2, 8 * ui, std::max(8 * ui, ow - w - 8 * ui));
    float left = x + 14 * ui;
    SDL_FRect back = {x, y, w, 462 * ui};
    popup(back);
    pointer(anchor, y, true);
    hits.push_back({back, NONE, 0, true});
    { Bold b; write("Colors", left, y + 12 * ui, kText); }
    y += 40 * ui;
    for (int i = 0; i < 30; i++) {
        float cx = left + 23 * ui + (i % 6) * 46 * ui, cy = y + 18 * ui + (i / 6) * 40 * ui;
        SDL_FRect r = {cx - 19 * ui, cy - 19 * ui, 38 * ui, 38 * ui};
        if (colorIndex[which] == i) { swatch(cx, cy, 38 * ui, kAccent); swatch(cx, cy, 33 * ui, kSurface); }
        else if (over(r)) swatch(cx, cy, 36 * ui, kDisabled);
        swatch(cx, cy, 29 * ui, palette[i]);
        hits.push_back({r, COLOR, i, true});
    }
    y += 5 * 40 * ui + 6 * ui;
    { Bold b; write("Size", left, y, kText); }
    y += 24 * ui;
    // wavy preview of the stroke
    qv::Stroke wave = newStroke();
    wave.line = wave.arrowStart = wave.arrowEnd = false;
    wave.width = penSize[which] * ui; // real thickness, not scaled down
    for (int i = 0; i <= 40; i++) {
        wave.pts.push_back(left + 12 * ui + i / 40.f * (w - 52 * ui));
        wave.pts.push_back(y + 28 * ui - std::sin(i / 40.f * 6.2832f) * 13 * ui);
    }
    previewStroke(wave, {x, y - 16 * ui, w, 88 * ui}, 0, 0, 1);
    y += 64 * ui;
    sizeRect = {left + 4 * ui, y, w - 36 * ui, 4 * ui};
    box(sizeRect, 2, kButton);
    float knob = sizeRect.x + sizeRect.w * (penSize[which] - 2) / 46;
    box({sizeRect.x, sizeRect.y, knob - sizeRect.x, sizeRect.h}, 2, kAccent);
    swatch(knob, y + 2 * ui, 18 * ui, kWhite);
    hits.push_back({{sizeRect.x - 10 * ui, y - 12 * ui, sizeRect.w + 20 * ui, 28 * ui}, PENSIZE, 0, true});
    y += 26 * ui;
    { Bold b; write("Line style", left, y, kText); }
    y += 26 * ui;
    for (int i = 0; i < 6; i++) {
        SDL_FRect r = {left + i * 46 * ui, y, 40 * ui, 40 * ui};
        bool on = styleIndex[which] == i;
        button(r, STYLE, i, -1, "", true, on ? ACCENT : GHOST);
        icon(I_STYLE0 + i, r.x + r.w / 2, r.y + r.h / 2, on ? kOnAccent : kText);
    }
}

void drawRuler() {
    SDL_FRect v = viewArea();
    float w = std::min(460 * ui, v.w - 80 * ui), x = std::floor(v.x + (v.w - w) / 2), y = v.y + v.h + 2 * ui;
    box({x - 24 * ui, y, w + 48 * ui, 76 * ui}, 14, kSurface);
    rulerRect = {x, y + 33 * ui, w, 4 * ui};
    float zero = x + w / 2, knob = x + (angle + 360) / 720 * w;
    char label[24];
    SDL_snprintf(label, sizeof label, "%.1f\xC2\xB0", angle);
    { Bold b; writeCentered(label, {x, y + 6 * ui, w, 20 * ui}, kText, 16); }
    box(rulerRect, 2, kButton);
    box({std::min(zero, knob), rulerRect.y, std::abs(knob - zero), rulerRect.h}, 0, kAccent);
    for (int d = -360; d <= 360; d += 30) {
        float tx = std::floor(x + (d + 360) / 720.f * (w - 1));
        solid({tx, y + 43 * ui, 1, (d % 90 == 0 ? 8 : 4) * ui}, kDisabled);
        if (d % 90 == 0) { // clicking a number sets that exact angle
            SDL_FRect number = {tx - 20 * ui, y + 54 * ui, 40 * ui, 18 * ui};
            writeCentered(std::to_string(d), number, over(number) ? kText : kMuted, 14);
            hits.push_back({number, ANGLESET, d, true});
        }
    }
    swatch(knob, rulerRect.y + 2 * ui, 16 * ui, kAccent);
    hits.push_back({{x - 12 * ui, y + 22 * ui, w + 24 * ui, 32 * ui}, RULER, 0, true});
}

// information popover anchored above the Info button
void drawInfo(float ow) {
    float cx = std::floor(infoRect.x + infoRect.w / 2), bottom = infoRect.y - 16 * ui;
    Image* img = current();
    std::vector<std::string> l = {"Name: " + baseName(path), "Folder: " + dirName(path), "Format: " + format};
    if (img) {
        l.push_back("Dimensions: " + std::to_string(img->w) + " x " + std::to_string(img->h) + " pixels");
        l.push_back("Size on disk: " + humanSize(fileBytes));
        l.push_back("In memory: " + humanSize(img->px.size()));
    } else {
        const media::Info& m = media::info();
        if (m.duration > 0) l.push_back("Duration: " + clockText(m.duration));
        if (m.video) {
            char fps[24];
            SDL_snprintf(fps, sizeof fps, "%.3g fps", m.fps);
            l.push_back("Video: " + m.videoCodec + ", " + std::to_string(m.width) + " x " + std::to_string(m.height) + ", " + fps);
        }
        if (m.audio) l.push_back("Audio: " + m.audioCodec + ", " + std::to_string(m.sampleRate) + " Hz, " +
                                 std::to_string(m.channels) + (m.channels == 1 ? " channel" : " channels"));
        l.push_back("Size on disk: " + humanSize(fileBytes));
    }
    if (folderPos >= 0) l.push_back("Position: " + std::to_string(folderPos + 1) + " of " + std::to_string(folder.size()));
    SDL_PathInfo info;
    SDL_DateTime t;
    if (SDL_GetPathInfo(path.c_str(), &info) && SDL_TimeToDateTime(info.modify_time, &t, true)) {
        char s[48];
        SDL_snprintf(s, sizeof s, "Modified: %d-%02d-%02d %02d:%02d", t.year, t.month, t.day, t.hour, t.minute);
        l.push_back(s);
    }
    float w = 0;
    for (auto& s : l) w = std::max(w, textWidth(s, 16));
    w = std::min(w, ow - 80 * ui) + 32 * ui;
    float h = l.size() * 24 * ui + 24 * ui;
    SDL_FRect r = {std::clamp(cx - w / 2, 10 * ui, std::max(10 * ui, ow - w - 10 * ui)), bottom - h, w, h};
    popup(r);
    pointer(cx, bottom, false);
    hits.push_back({r, NONE, 0, true});
    for (size_t i = 0; i < l.size(); i++)
        write(fitText(l[i], w - 32 * ui, 16), r.x + 16 * ui, r.y + 14 * ui + i * 24 * ui, kText, 16);
}

std::string tipText(const Hit& h) {
    const char* tools[] = {"Pen", "Highlighter", "Eraser"};
    const char* styles[] = {"Freehand", "Freehand with arrow", "Freehand with two arrows", "Line", "Arrow", "Double arrow"};
    switch (h.cmd) {
        case MENU: return "Menu";
        case EDIT: return editing || drawMode ? "Close panel" : "Edit";
        case DISCARD: return "Discard all changes";
        case DRAW: return "Draw";
        case ROTR: return "Rotate right";
        case ROTL: return "Rotate left";
        case ROT180: return "Rotate 180\xC2\xB0 (double-click: custom angle)";
        case FLIPH: return "Flip horizontally";
        case FLIPV: return "Flip vertically";
        case UNDO: return "Undo (Ctrl+Z)";
        case REDO: return "Redo (Ctrl+Y)";
        case SAVEMENU: return "Save";
        case OPEN: return "Open (Ctrl+O)";
        case PREV: return media::active() ? "Previous file (Page Up)" : "Previous photo";
        case NEXT: return media::active() ? "Next file (Page Down)" : "Next photo";
        case INFO: return "Information";
        case FIT: return "Fit to window";
        case PLAY: return media::playing() ? "Pause (Space)" : "Play (Space)";
        case TIMELEFT: return showLeft ? "Show total time" : "Show time left";
        case MUTE: return media::muted() ? "Unmute (M)" : "Mute (M)";
        case FULL: return "Full screen (F11)";
        case ZMENU: return "Zoom level";
        case ZOUT: return "Zoom out";
        case ZIN: return "Zoom in";
        case SLIDER: return "Zoom";
        case TOOL: return tools[h.arg];
        case STYLE: return styles[h.arg];
        case TAB: return h.arg ? "Resize" : "Crop";
        case WMIN: return "Minimize";
        case WMAX: return SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED ? "Restore" : "Maximize";
        case WCLOSE: return "Close";
        default: return "";
    }
}
// shows the button name after the pointer rests for half a second
void drawTip(float ow, float oh) {
    const Hit* found = nullptr;
    for (auto it = hits.rbegin(); it != hits.rend() && !found; ++it)
        if (over(it->r)) found = &*it;
    std::string s = found ? tipText(*found) : "";
    Uint64 key = s.empty() ? 0 : (Uint64(found->cmd) << 40 | Uint64(int(found->r.x)) << 20 | Uint64(int(found->r.y))) + 1;
    if (key != tipKey) { tipKey = key; tipSince = frameTime; tipDone = false; }
    bool busy = tipDone || drag || panning || sliding || stroking || inDialog || saveMenu || mainMenu || zoomMenu;
    // no tooltip over the popover that the button has just opened
    if (found && ((showInfo && found->cmd == INFO) || (flyout && found->cmd == TOOL))) busy = true;
    tipWaiting = key && !busy && frameTime - tipSince < 450;
    if (!key || busy || tipWaiting) return;
    float w = textWidth(s, 16) + 26 * ui, h = 30 * ui;
    float x = std::clamp(found->r.x + found->r.w / 2 - w / 2, 6 * ui, std::max(6 * ui, ow - w - 6 * ui));
    float y = found->r.y + found->r.h + 8 * ui;
    if (y + h > oh - 4 * ui) y = found->r.y - h - 8 * ui;
    SDL_FRect r = {std::floor(x), std::floor(y), w, h};
    pill(r);
    write(s, r.x + 13 * ui, r.y + 7 * ui, kText, 16);
}

// a single row: program commands and window buttons
void drawTopBar(float ow) {
    solid({0, 0, ow, topH()}, kBar);
    solid({0, topH() - 1, ow, 1}, kEdge);
    bool has = current() != nullptr, mod = editing || drawMode;
    float y = 6 * ui, h = 30 * ui, x = 8 * ui;
    button({x, y, 32 * ui, h}, MENU, 0, I_MENU, "", has || media::active(), mainMenu ? TONAL : GHOST);
    x += 38 * ui;
    // "Edit" becomes "Cancel" while editing; rotation then lives only in the side panel
    if (has && !mod) { button({x, y, 88 * ui, h}, EDIT, 0, I_EDIT, "Edit", true, TONAL); x += 94 * ui; }
    if (mod) { button({x, y, 94 * ui, h}, DISCARD, 0, I_CLOSE, "Cancel", true, TONAL); x += 100 * ui; }
    if (mod) { button({x, y, 88 * ui, h}, DRAW, 0, I_PEN, "Draw", has, drawMode ? ACCENT : TONAL); x += 94 * ui; }
    if (has) { // undo and redo joined into one control
        for (int i = 0; i < 2; i++) {
            SDL_FRect r = {x + i * 31 * ui, y, 30 * ui, h};
            bool on = i ? !redoStack.empty() : !undoStack.empty();
            box(r, 10, over(r) && on ? lighten(kButton, 0.09f) : kButton);
            solid({i ? r.x : r.x + r.w / 2, r.y, r.w / 2, r.h}, over(r) && on ? lighten(kButton, 0.09f) : kButton);
            icon(i ? I_REDO : I_UNDO, r.x + r.w / 2, r.y + r.h / 2, on ? kText : kDisabled, 17);
            hits.push_back({r, i ? REDO : UNDO, 0, on});
        }
        x += 61 * ui;
    }
    if (!mod && !media::active()) { x += 6 * ui; button({x, y, 30 * ui, h}, ROTR, 0, I_ROTR, "", has); x += 36 * ui; }
    float leftEnd = x;

    bool maximized = (SDL_GetWindowFlags(win) & SDL_WINDOW_MAXIMIZED) != 0;
    const Cmd cmds[] = {WMIN, WMAX, WCLOSE};
    const int ic[] = {I_WMIN, maximized ? I_WRESTORE : I_WMAX, I_CLOSE};
    for (int i = 0; i < 3; i++) {
        float bx = ow - (3 - i) * 32 * ui - 5 * ui;
        SDL_FRect r = {bx, 0, 32 * ui, topH()};
        box({bx + 3 * ui, 8 * ui, 26 * ui, 26 * ui}, 100, over(r) ? (i == 2 ? kDanger : lighten(kButton, 0.14f)) : kButton);
        icon(ic[i], bx + 16 * ui, 21 * ui, kText, i == 1 ? 13 : 14);
        hits.push_back({r, cmds[i], 0, true});
    }
    float right = ow - 112 * ui;
    if (!has) button({right - 84 * ui, y, 84 * ui, h}, OPEN, 0, I_FOLDER, "Open", true, TONAL, 100);
    bool canSave = dirty || angle != 0;
    if (has) button({right - 86 * ui, y, 86 * ui, h}, SAVEMENU, 0, I_SAVE, "Save", canSave,
                    canSave ? SAVE_BLUE : TONAL, 100);
    if (!drawMode) {
        // centered on the window if there is room, otherwise in the free space
        float from = leftEnd + 8 * ui, to = right - 96 * ui;
        float w = 2 * std::min(ow / 2 - from, to - ow / 2), fx = ow / 2 - w / 2;
        if (w < 180 * ui) { w = to - from; fx = from; }
        std::string title = has || media::active() ? (dirty ? "* " : "") + baseName(path) : "Quickview";
        if (w > 50 * ui) writeCentered(fitText(title, w, 15), {fx, 0, w, topH()}, kText, 15);
    }
    if (drawMode) drawTools(toolsX(ow));
}

void drawMainMenu() {
    struct Row { Cmd cmd; int icon; const char* title; bool enabled; };
    bool sys = shell::available();
    const Row rows[] = {{MPRINT, I_PRINT, "Print", sys && current()}, {MCOPY, I_COPY, "Copy to clipboard", sys && current()},
                        {MPATH, I_PATH, "Copy file path", true}, {MWALL, I_WALL, "Set as wallpaper", sys && current()},
                        {MDELETE, I_TRASH, "Delete", sys}};
    float left = 8 * ui, top = topH() + 8 * ui;
    SDL_FRect m = {left, top, 260 * ui, 221 * ui};
    popup(m);
    pointer(left + 20 * ui, top, true);
    hits.push_back({m, NONE, 0, true});
    float y = m.y + 6 * ui;
    for (int i = 0; i < 5; i++) {
        bool red = rows[i].cmd == MDELETE;
        if (red) { solid({m.x + 12 * ui, y + 3 * ui, m.w - 24 * ui, 1}, kLine); y += 9 * ui; }
        SDL_FRect r = {m.x + 6 * ui, y, m.w - 12 * ui, 40 * ui};
        button(r, rows[i].cmd, 0, -1, "", rows[i].enabled);
        Uint32 ink = !rows[i].enabled ? kDisabled : red ? kDangerText : kText;
        icon(rows[i].icon, r.x + 20 * ui, r.y + r.h / 2, ink, 19);
        write(rows[i].title, r.x + 42 * ui, r.y + 11 * ui, ink);
        y += 40 * ui;
    }
}

void drawSaveMenu(float ow) {
    float right = ow - 112 * ui, top = topH() + 8 * ui, anchor = right - 43 * ui;
    float w = 370 * ui;
    SDL_FRect m = {std::max(8 * ui, right - w), top, w, 172 * ui};
    popup(m);
    pointer(anchor, top, true);
    hits.push_back({m, NONE, 0, true});
    bool original = qv::canEncode(extension(path));
    struct Row { Cmd cmd; const char* title; const char* note; bool enabled; };
    const Row rows[] = {
        {SAVEOVER, "Save", original ? "Replaces the original photo" : "Not available for this format", original},
        {SAVECOPY, "Save a copy", "Keeps both the original and the edited version", true},
        {SAVEAS, "Save as...", "Choose folder, name and format", true}};
    for (int i = 0; i < 3; i++) {
        SDL_FRect r = {m.x + 6 * ui, m.y + (6 + 54 * i) * ui, m.w - 12 * ui, 52 * ui};
        button(r, rows[i].cmd, 0, -1, "", rows[i].enabled);
        write(rows[i].title, r.x + 12 * ui, r.y + 7 * ui, rows[i].enabled ? kText : kDisabled);
        write(rows[i].note, r.x + 12 * ui, r.y + 30 * ui, rows[i].enabled ? kMuted : kDisabled, 15);
    }
}

// two floating pills: file details on the left, view controls on the right
void drawBottomBar(float ow, float oh) {
    float top = oh - 50 * ui, h = 40 * ui, y = top + 6 * ui, bh = 28 * ui, mid = top + h / 2, ty = mid - 7 * ui;
    Image* img = current();
    const float rightW = 354 * ui;
    float room = ow - (img ? rightW + 40 * ui : 28 * ui);
    if (!message.empty()) {
        std::string s = fitText(message, room - 32 * ui, 14);
        pill({14 * ui, top, textWidth(s, 14) + 32 * ui, h});
        write(s, 30 * ui, ty, kText, 14);
    } else if (img) {
        const std::string parts[] = {format, std::to_string(img->w) + " x " + std::to_string(img->h), humanSize(fileBytes)};
        float w = 20 * ui;
        for (const std::string& p : parts) w += textWidth(p, 14) + 16 * ui;
        if (w <= room) {
            pill({14 * ui, top, w, h});
            float x = 32 * ui;
            for (const std::string& p : parts) { write(p, x, ty, kMuted, 14); x += textWidth(p, 14) + 16 * ui; }
        }
    }
    if (!img) return;
    float left = ow - rightW - 14 * ui;
    pill({left, top, rightW, h});
    float x = left + 10 * ui;
    infoRect = {x, y, 34 * ui, bh};
    button(infoRect, INFO, 0, I_INFO, "", true, showInfo ? TONAL : GHOST, 100);
    button({x += 38 * ui, y, 34 * ui, bh}, FIT, 0, I_FIT, "", true, GHOST, 100);
    SDL_FRect combo = {x += 42 * ui, y, 74 * ui, bh};
    button(combo, ZMENU, 0, -1, "", true, TONAL, 100);
    write(std::to_string(int(std::lround(zoom * 100))) + "%", combo.x + 12 * ui, ty, kText, 14);
    icon(I_DOWN, combo.x + 59 * ui, mid, kMuted, 14);
    button({x += 80 * ui, y, 30 * ui, bh}, ZOUT, 0, I_LESS, "", true, GHOST, 100);
    sliderRect = {x += 42 * ui, mid - 2 * ui, 92 * ui, 4 * ui};
    box(sliderRect, 2, kButton);
    float knob = sliderRect.x + sliderRect.w * sliderPos();
    box({sliderRect.x, sliderRect.y, knob - sliderRect.x, sliderRect.h}, 2, kAccent);
    swatch(knob, mid, 14 * ui, kWhite);
    hits.push_back({{sliderRect.x - 9 * ui, y, sliderRect.w + 18 * ui, bh}, SLIDER, 0, true});
    button({x + 104 * ui, y, 30 * ui, bh}, ZIN, 0, I_MORE, "", true, GHOST, 100);
    float zt = appear(5, zoomMenu);
    if (zoomMenu) {
        bool used = beginLayer(zt);
        const int values[] = {25, 50, 100, 200, 500};
        float anchor = combo.x + combo.w / 2, edge = top - 10 * ui;
        SDL_FRect m = {anchor - 46 * ui, edge - 5 * 32 * ui - 8 * ui, 92 * ui, 5 * 32 * ui + 8 * ui};
        popup(m);
        pointer(anchor, edge, false);
        hits.push_back({m, NONE, 0, true});
        for (int i = 0; i < 5; i++)
            button({m.x + 4 * ui, m.y + 4 * ui + i * 32 * ui, m.w - 8 * ui, 30 * ui}, ZSET, values[i], -1,
                   std::to_string(values[i]) + "%", true,
                   int(std::lround(zoom * 100)) == values[i] ? TONAL : GHOST);
        endLayer(used, zt, 0, 12 * ui);
    }
}

void drawPanel(float ow, float oh) {
    Image* img = current();
    float x = ow - panelW(), y = topH() + 8 * ui, w = panelW() - 8 * ui;
    box({x, y, w, oh - y - bottomH()}, 16, kBar);
    float left = x + 12 * ui, inner = w - 24 * ui;
    y += 10 * ui;
    // segmented control for the two tabs
    float seg = inner - 36 * ui;
    box({left, y, seg, 34 * ui}, 100, kBackground);
    for (int i = 0; i < 2; i++)
        button({left + 3 * ui + i * (seg - 6 * ui) / 2, y + 3 * ui, (seg - 6 * ui) / 2, 28 * ui}, TAB, i,
               i ? I_SIZE : I_CROP, i ? "Resize" : "Crop", true, tab == i ? TONAL : GHOST, 100);
    button({left + inner - 27 * ui, y + 3 * ui, 27 * ui, 27 * ui}, EDIT, 0, I_CLOSE, "", true, TONAL, 100);
    y += 44 * ui;

    { Bold b; write("Rotate", left + 4 * ui, y, kText, 15); }
    y += 22 * ui;
    box({left, y, inner, 74 * ui}, 12, kSurface);
    const Cmd rc[] = {ROTL, ROTR, ROT180, FLIPH, FLIPV};
    const int ri[] = {I_ROTL, I_ROTR, -1, I_FLIPH, I_FLIPV};
    float cell = (inner - 12 * ui) / 5;
    for (int i = 0; i < 5; i++) {
        SDL_FRect r = {left + 6 * ui + i * cell + 1 * ui, y + 6 * ui, cell - 2 * ui, 32 * ui};
        button(r, rc[i], 0, ri[i], i == 2 ? "180\xC2\xB0" : "", true, i == 2 && custom ? ACCENT : GHOST);
    }
    solid({left + 8 * ui, y + 44 * ui, inner - 16 * ui, 1}, kLine);
    if (custom) {
        write("Trim empty corners", left + 12 * ui, y + 52 * ui, kText, 14);
        switchControl(left + inner - 46 * ui, y + 50 * ui, trimCorners);
        hits.push_back({{left, y + 46 * ui, inner, 28 * ui}, TRIM, 0, true});
    } else write("Double-click 180\xC2\xB0 for a custom angle", left + 12 * ui, y + 53 * ui, kMuted, 14);
    y += 84 * ui;

    if (tab == 0) {
        { Bold b; write("Aspect ratio", left + 4 * ui, y, kText, 15); }
        y += 22 * ui;
        float cw = (inner - 12 * ui) / 4, ch = 52 * ui;
        box({left, y, inner, 4 * ch + 10 * ui}, 12, kSurface);
        for (int i = 0; i < 15; i++) {
            SDL_FRect r = {left + 6 * ui + (i % 4) * cw + 1 * ui, y + 5 * ui + (i / 4) * ch + 1 * ui, cw - 2 * ui, ch - 2 * ui};
            bool on = ratio == i;
            button(r, RATIO, i, -1, "", true, on ? TONAL : GHOST);
            float a = i == 0 ? 1.25f : i == 1 && img ? float(img->w) / img->h : float(ratioW[i]) / ratioH[i];
            a = std::clamp(a, 0.5f, 2.f);
            float bw = a >= 1 ? 22 * ui : 22 * ui * a, bh = a >= 1 ? 22 * ui / a : 22 * ui;
            SDL_FRect shape = {r.x + (r.w - bw) / 2, r.y + 17 * ui - bh / 2, bw, bh};
            Uint32 ink = on ? kAccent : kText;
            SDL_SetRenderDrawColor(ren, ink >> 16, (ink >> 8) & 255, ink & 255, 255);
            SDL_RenderRect(ren, &shape);
            writeCentered(ratioNames[i], {r.x, r.y + 31 * ui, r.w, 16 * ui}, ink, 13);
        }
        y += 4 * ch + 20 * ui;
    } else {
        { Bold b; write("Size in pixels", left + 4 * ui, y, kText, 15); }
        y += 22 * ui;
        box({left, y, inner, 132 * ui}, 12, kSurface);
        for (int i = 0; i < 2; i++) {
            write(i ? "Height" : "Width", left + 12 * ui, y + 15 * ui, kText, 15);
            SDL_FRect r = {left + inner - 112 * ui, y + 6 * ui, 104 * ui, 32 * ui};
            if (field == i) { box({r.x - 1, r.y - 1, r.w + 2, r.h + 2}, 9, kAccent); box(r, 8, kBackground); }
            const std::string& value = i ? fieldH : fieldW;
            write(value, r.x + r.w - 10 * ui - textWidth(value, 15), r.y + 9 * ui, field == i ? kText : kMuted, 15);
            hits.push_back({{left, y, inner, 44 * ui}, FIELD, i, true});
            y += 44 * ui;
            solid({left + 12 * ui, y - 1, inner - 24 * ui, 1}, kLine);
        }
        write("Keep proportions", left + 12 * ui, y + 15 * ui, kText, 15);
        switchControl(left + inner - 46 * ui, y + 12 * ui, keepAspect);
        hits.push_back({{left, y, inner, 44 * ui}, ASPECT, 0, true});
        y += 56 * ui;
    }
    bool can = tab == 1 || hasSelection || (custom && std::fmod(angle, 360.f) != 0);
    const char* title = custom ? (can ? "Apply rotation" : "Choose an angle")
                        : tab ? "Resize" : can ? "Apply crop" : "Drag on the image";
    button({left, y, inner, 36 * ui}, APPLY, 0, -1, title, can, can ? APPLY_GREEN : TONAL, 100);
}

void render(bool present) {
    int ow, oh;
    SDL_GetRenderOutputSize(ren, &ow, &oh);
    rendering = true;
    hits.clear();
    Uint64 now = SDL_GetTicks();
    frameStep = animating ? float(std::min<Uint64>(now - frameTime, 50)) : 16.f;
    frameTime = now;
    animating = false;
    SDL_SetRenderDrawColor(ren, 27, 27, 27, 255);
    SDL_RenderClear(ren);
    drawImage();
    if (!fullscreen) {
        drawTopBar(float(ow));
        float t = appear(2, editing);
        if (editing) {
            bool used = beginLayer(t);
            drawPanel(float(ow), float(oh));
            endLayer(used, t, 40 * ui, 0);
        }
        if (custom) drawRuler();
        if (media::active()) drawMediaBar(float(ow), float(oh));
        else drawBottomBar(float(ow), float(oh));
        t = appear(3, drawMode && flyout);
        if (drawMode && flyout) {
            bool used = beginLayer(t);
            drawFlyout(toolsX(float(ow)), float(ow));
            endLayer(used, t, 0, -12 * ui);
        }
        t = appear(8, mainMenu);
        if (mainMenu) {
            bool used = beginLayer(t);
            drawMainMenu();
            endLayer(used, t, 0, -12 * ui);
        }
        t = appear(4, saveMenu);
        if (saveMenu) {
            bool used = beginLayer(t);
            drawSaveMenu(float(ow));
            endLayer(used, t, 0, -12 * ui);
        }
    }
    bool overlay = fullscreen && media::active() && now < barUntil;
    if (overlay) drawMediaBar(float(ow), float(oh));
    float it = appear(6, showInfo);
    if (showInfo && (current() || media::active()) && !fullscreen) {
        bool used = beginLayer(it);
        drawInfo(float(ow));
        endLayer(used, it, 0, 12 * ui);
    }
    if (!fullscreen || overlay) drawTip(float(ow), float(oh));
    if (present) SDL_RenderPresent(ren);
    rendering = false;
}

// miniature screen: photo filling it, plus a taskbar
void drawDesktop(const SDL_FRect& r) {
    float tw, th;
    SDL_GetTextureSize(wallPreview, &tw, &th);
    SDL_FRect src = {0, 0, tw, th};
    if (tw / th > screenRatio) { src.w = th * screenRatio; src.x = (tw - src.w) / 2; }
    else { src.h = tw / screenRatio; src.y = (th - src.h) / 2; }
    fill(r, 255, 255, 255);
    SDL_RenderTexture(ren, wallPreview, &src, &r);
    float bar = std::max(8.f, r.h * 0.07f), dot = bar * 0.55f;
    fill({r.x, r.y + r.h - bar, r.w, bar}, 24, 24, 24, 210);
    for (int i = 0; i < 6; i++)
        roundRect({r.x + r.w / 2 + (i - 3) * dot * 1.6f, r.y + r.h - bar + (bar - dot) / 2, dot, dot}, 2, i ? 140 : 255, i ? 140 : 255, i ? 140 : 255);
}

bool askBox(const char* title, const std::string& message_, const char* yes, const char* cancel) {
    zoomMenu = flyout = false;
    panning = cropPanning = sliding = sizing = stroking = erasing = false;
    drag = 0;
    std::vector<std::string> lines;
    for (size_t a = 0;;) {
        size_t b = message_.find('\n', a);
        lines.push_back(message_.substr(a, b == std::string::npos ? b : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    starts.erase(7);
    for (;;) {
        render(false);
        int ow, oh;
        SDL_GetRenderOutputSize(ren, &ow, &oh);
        fill({0, 0, float(ow), float(oh)}, 0, 0, 0, 140);
        float w = std::min((wallPreview ? 520 : 440) * ui, ow - 40 * ui), pw = w - 48 * ui, ph = 0;
        if (wallPreview) {
            ph = std::min(pw / screenRatio, oh - 230 * ui);
            pw = ph * screenRatio;
        }
        float h = (150 + 24 * lines.size()) * ui + (wallPreview ? ph + 8 * ui : 0);
        SDL_FRect frame = {std::floor((ow - w) / 2), std::floor((oh - h) / 2), w, h};
        float t = appear(7);
        bool used = beginLayer(t);
        popup(frame);
        { Bold b; writeCentered(title, {frame.x, frame.y + 20 * ui, w, 24 * ui}, kText, 22); }
        for (size_t i = 0; i < lines.size(); i++)
            writeCentered(fitText(lines[i], w - 48 * ui, 17), {frame.x, frame.y + (60 + 24 * i) * ui, w, 20 * ui}, kText, 17);
        if (wallPreview) {
            SDL_FRect screen = {std::floor(frame.x + (w - pw) / 2), frame.y + (64 + 24 * lines.size()) * ui, std::floor(pw), std::floor(ph)};
            box({screen.x - 5 * ui, screen.y - 5 * ui, screen.w + 10 * ui, screen.h + 10 * ui}, 8, kEdge);
            drawDesktop(screen);
        }
        float bw = (w - 44 * ui) / 2, by = frame.y + h - 56 * ui;
        SDL_FRect no = {frame.x + 18 * ui, by, bw, 38 * ui}, ok = {no.x + bw + 8 * ui, by, bw, 38 * ui};
        // Cancel on the left, the action on the right (red when something is lost)
        box(no, 100, lighten(kButton, over(no) ? 0.09f : 0.f));
        bool red = danger || std::string(yes).rfind("Discard", 0) == 0;
        box(ok, 100, lighten(red ? kDanger : kAccent, over(ok) ? 0.2f : 0.f));
        writeCentered(cancel, no, kText, 17);
        { Bold b; writeCentered(yes, ok, red ? kOnColor : kOnAccent, 17); }
        endLayer(used, t, 0, 16 * ui);
        SDL_RenderPresent(ren);
        SDL_Event e;
        if (animating) { if (!SDL_WaitEventTimeout(&e, 15)) continue; }
        else if (!SDL_WaitEvent(&e)) return false;
        do {
            SDL_ConvertEventToRenderCoordinates(ren, &e);
            if (e.type == SDL_EVENT_QUIT) return false;
            if (e.type == SDL_EVENT_KEY_DOWN &&
                (e.key.key == SDLK_ESCAPE || e.key.key == SDLK_RETURN || e.key.key == SDLK_KP_ENTER)) { redraw = true; return false; }
            if (e.type == SDL_EVENT_MOUSE_MOTION) { mouseX = e.motion.x; mouseY = e.motion.y; }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.button == SDL_BUTTON_LEFT) {
                mouseX = e.button.x; mouseY = e.button.y;
                if (over(ok)) { redraw = true; return true; }
                if (over(no)) { redraw = true; return false; }
            }
        } while (SDL_PollEvent(&e));
    }
}

bool confirm(const char* title, const std::string& text_, const char* yes, const char* cancel) {
    inDialog = true;
    bool result = askBox(title, text_, yes, cancel);
    inDialog = false;
    return result;
}

// redraw while Windows is resizing the window too (the main loop is blocked)
bool SDLCALL liveResize(void*, SDL_Event* e) {
    if ((e->type == SDL_EVENT_WINDOW_EXPOSED || e->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED ||
         e->type == SDL_EVENT_WINDOW_RESIZED) &&
        SDL_IsMainThread() && !rendering && !inDialog) {
        // while Windows moves or resizes the window the main loop is stopped: keep the video going
        media::update(ren);
        render(true);
    }
    return true;
}

// drag and resize areas of the window, which has no system border
SDL_HitTestResult SDLCALL windowHit(SDL_Window* w, const SDL_Point* p, void*) {
    int ww, wh;
    SDL_GetWindowSize(w, &ww, &wh);
    float density = SDL_GetWindowPixelDensity(w);
    if (density <= 0) density = 1;
    float x = p->x * density, y = p->y * density;
    if (!(SDL_GetWindowFlags(w) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN))) {
        int m = std::max(4, int(5 * ui / density));
        bool l = p->x < m, r = p->x >= ww - m, t = p->y < m, b = p->y >= wh - m;
        if (t && l) return SDL_HITTEST_RESIZE_TOPLEFT;
        if (t && r) return SDL_HITTEST_RESIZE_TOPRIGHT;
        if (b && l) return SDL_HITTEST_RESIZE_BOTTOMLEFT;
        if (b && r) return SDL_HITTEST_RESIZE_BOTTOMRIGHT;
        if (l) return SDL_HITTEST_RESIZE_LEFT;
        if (r) return SDL_HITTEST_RESIZE_RIGHT;
        if (t) return SDL_HITTEST_RESIZE_TOP;
        if (b) return SDL_HITTEST_RESIZE_BOTTOM;
    }
    if (y >= topH()) return SDL_HITTEST_NORMAL;
    SDL_FPoint pt = {x, y};
    for (const Hit& h : hits)
        if (SDL_PointInRectFloat(&pt, &h.r)) return SDL_HITTEST_NORMAL;
    return SDL_HITTEST_DRAGGABLE;
}

// ---------- events ----------

void syncAspect() {
    Image* img = current();
    if (!keepAspect || !img) return;
    int v = SDL_atoi((field == 0 ? fieldW : fieldH).c_str());
    std::string& other = field == 0 ? fieldH : fieldW;
    other = v < 1 ? "" : std::to_string(std::max(1L, std::lround(field == 0 ? double(v) * img->h / img->w
                                                                           : double(v) * img->w / img->h)));
}
void typeDigit(const char* s) {
    std::string& f = field == 0 ? fieldW : fieldH;
    for (; *s; s++)
        if (SDL_isdigit((unsigned char)*s)) {
            if (freshField) { f.clear(); freshField = false; } // the first key replaces the value
            if (f.size() < 5) f += *s;
        }
    syncAspect();
}

SDL_FPoint toImage(float mx, float my) {
    SDL_FRect r = imageRect();
    Image* img = current();
    return {std::round(std::clamp((mx - r.x) / zoom, 0.f, float(img->w))),
            std::round(std::clamp((my - r.y) / zoom, 0.f, float(img->h)))};
}
void startCrop(float mx, float my) {
    SDL_FRect r = imageRect();
    SDL_FPoint p = toImage(mx, my);
    if (hasSelection) {
        for (int i = 0; i < 4; i++) { // dragging a corner
            float cx = selection.x + (i & 1) * selection.w, cy = selection.y + (i >> 1) * selection.h;
            if (std::hypot(r.x + cx * zoom - mx, r.y + cy * zoom - my) < 16 * ui) {
                startX = selection.x + (i & 1 ? 0 : selection.w);
                startY = selection.y + (i >> 1 ? 0 : selection.h);
                drag = 1;
                return;
            }
        }
        if (SDL_PointInRectFloat(&p, &selection)) { startX = p.x - selection.x; startY = p.y - selection.y; drag = 2; return; }
    }
    startX = p.x; startY = p.y; drag = 1; hasSelection = false;
}
void startCropPan(float mx, float my) {
    SDL_FRect r = imageRect();
    SDL_FPoint m = {mx, my};
    if (!SDL_PointInRectFloat(&m, &r)) return;
    cropPanning = true; fitMode = false; cropMoved = cropMoved || hasSelection;
    grabX = mx; grabY = my; grabPanX = panX; grabPanY = panY; grabSelection = selection;
}
void updateCropPan(float mx, float my) {
    Image* img = current();
    if (!img) return;
    float dx = mx - grabX, dy = my - grabY;
    if (!hasSelection) { panX = grabPanX + dx; panY = grabPanY + dy; return; }
    // the frame cannot leave the photo
    selection.x = std::clamp(std::round(grabSelection.x - dx / zoom), 0.f, std::max(0.f, img->w - selection.w));
    selection.y = std::clamp(std::round(grabSelection.y - dy / zoom), 0.f, std::max(0.f, img->h - selection.h));
    panX = grabPanX + (grabSelection.x - selection.x) * zoom;
    panY = grabPanY + (grabSelection.y - selection.y) * zoom;
}
void updateSelection(float mx, float my) {
    Image* img = current();
    SDL_FPoint p = toImage(mx, my);
    if (drag == 2) {
        selection.x = std::clamp(p.x - startX, 0.f, img->w - selection.w);
        selection.y = std::clamp(p.y - startY, 0.f, img->h - selection.h);
        return;
    }
    float w = std::abs(p.x - startX), h = std::abs(p.y - startY), a = currentRatio();
    float dx = p.x < startX ? -1.f : 1.f, dy = p.y < startY ? -1.f : 1.f;
    if (a > 0) {
        float maxW = dx < 0 ? startX : img->w - startX, maxH = dy < 0 ? startY : img->h - startY;
        w = std::min({std::max(w, h * a), maxW, maxH * a});
        h = w / a;
    }
    selection = {dx < 0 ? startX - w : startX, dy < 0 ? startY - h : startY, w, h};
    hasSelection = w >= 1 && h >= 1;
}

void key(const SDL_KeyboardEvent& k) {
    bool ctrl = (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) != 0, shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (ctrl) {
        if (k.key == SDLK_O) run(OPEN);
        else if (k.key == SDLK_S) run(shift ? SAVEAS : SAVE);
        else if (k.key == SDLK_Z) run(shift ? REDO : UNDO);
        else if (k.key == SDLK_Y) run(REDO);
        else if (k.key == SDLK_P) run(MPRINT);
        else if (k.key == SDLK_C) run(MCOPY);
        return;
    }
    if (editing && tab == 1) {
        if (k.key == SDLK_ESCAPE) run(EDIT);
        else if (k.key == SDLK_RETURN || k.key == SDLK_KP_ENTER) run(APPLY);
        else if (k.key == SDLK_TAB) { field = 1 - field; freshField = true; }
        else if (k.key == SDLK_BACKSPACE) {
            std::string& f = field == 0 ? fieldW : fieldH;
            if (!f.empty()) f.pop_back();
            freshField = false;
            syncAspect();
        }
        return;
    }
    if (media::active()) {
        barUntil = SDL_GetTicks() + 2500;
        double jump = shift ? 30 : 5;
        switch (k.key) {
            case SDLK_SPACE: case SDLK_K: run(PLAY); return;
            case SDLK_LEFT: media::seek(media::position() - jump); return;
            case SDLK_RIGHT: media::seek(media::position() + jump); return;
            case SDLK_UP: media::setVolume(media::volume() + 0.05f); return;
            case SDLK_DOWN: media::setVolume(media::volume() - 0.05f); return;
            case SDLK_M: run(MUTE); return;
            case SDLK_F: run(FULL); return;
            default: break;
        }
    }
    switch (k.key) {
        case SDLK_PAGEUP: run(PREV); break;
        case SDLK_PAGEDOWN: run(NEXT); break;
        case SDLK_DELETE: run(MDELETE); break;
        case SDLK_LEFT: if (custom) nudgeAngle(shift ? -10.f : -0.5f); else run(PREV); break;
        case SDLK_RIGHT: if (custom) nudgeAngle(shift ? 10.f : 0.5f); else run(NEXT); break;
        case SDLK_PLUS: case SDLK_KP_PLUS: case SDLK_EQUALS: run(ZIN); break;
        case SDLK_MINUS: case SDLK_KP_MINUS: run(ZOUT); break;
        case SDLK_0: case SDLK_F: run(FIT); break;
        case SDLK_1: run(REAL); break;
        case SDLK_F11: run(FULL); break;
        case SDLK_I: run(INFO); break;
        case SDLK_R: run(shift ? ROTL : ROTR); break;
        case SDLK_H: run(FLIPH); break;
        case SDLK_V: run(FLIPV); break;
        case SDLK_C: case SDLK_E: run(EDIT); break;
        case SDLK_D: run(DRAW); break;
        case SDLK_RETURN: case SDLK_KP_ENTER: run(APPLY); break;
        case SDLK_ESCAPE:
            if (mainMenu) mainMenu = false;
            else if (saveMenu) saveMenu = false;
            else if (zoomMenu) zoomMenu = false;
            else if (drawMode) { if (flyout) flyout = false; else run(DRAW); }
            else if (editing) run(EDIT);
            else if (showInfo) showInfo = false;
            else if (fullscreen) run(FULL);
            break;
        default: break;
    }
}

void handle(SDL_Event& e) {
    SDL_ConvertEventToRenderCoordinates(ren, &e);
    if (e.type == dialogEvent) {
        SDL_LockMutex(dialogLock);
        std::string o, s;
        o.swap(dialogOpen); s.swap(dialogSave);
        SDL_UnlockMutex(dialogLock);
        if (!o.empty()) openFile(o);
        if (!s.empty()) save(s);
        redraw = true;
        return;
    }
    switch (e.type) {
        case SDL_EVENT_QUIT: if (mayDiscard()) running = false; break;
        case SDL_EVENT_WINDOW_MOUSE_LEAVE: mouseX = mouseY = -1; redraw = true; break;
        case SDL_EVENT_DROP_FILE: if (e.drop.data) openFile(e.drop.data); break;
        case SDL_EVENT_KEY_DOWN: key(e.key); redraw = true; break;
        case SDL_EVENT_TEXT_INPUT: if (editing && tab == 1) { typeDigit(e.text.text); redraw = true; } break;
        case SDL_EVENT_MOUSE_WHEEL:
            if (media::active()) { barUntil = SDL_GetTicks() + 2500; media::setVolume(media::volume() + 0.05f * e.wheel.y); }
            else if (custom && e.wheel.mouse_y >= viewArea().y + viewArea().h) nudgeAngle(e.wheel.y > 0 ? 0.5f : -0.5f);
            else setZoom(zoom * std::pow(1.2f, e.wheel.y), e.wheel.mouse_x, e.wheel.mouse_y);
            redraw = true;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            if (e.button.button == SDL_BUTTON_RIGHT && editing && tab == 0 && !custom && !drag && current()) {
                SDL_FRect v = viewArea();
                mouseX = e.button.x; mouseY = e.button.y;
                if (!mainMenu && !saveMenu && !zoomMenu && over(v)) startCropPan(mouseX, mouseY);
                redraw = true;
                break;
            }
            if (e.button.button != SDL_BUTTON_LEFT || cropPanning) break;
            mouseX = e.button.x; mouseY = e.button.y;
            redraw = true;
            tipDone = true;
            // the elements drawn last are on top
            for (auto it = hits.rbegin(); it != hits.rend(); ++it)
                if (over(it->r)) {
                    Hit h = *it;
                    if (h.enabled) {
                        if (h.cmd == ROT180 && e.button.clicks >= 2) run(CUSTOM);
                        else if (h.cmd == RULER && e.button.clicks >= 2) { angle = 0; redraw = true; }
                        else run(h.cmd, h.arg);
                    }
                    return;
                }
            if (zoomMenu || saveMenu || mainMenu) { zoomMenu = saveMenu = mainMenu = false; break; }
            SDL_FRect v = viewArea();
            if (!over(v)) break;
            if (drawMode && current()) {
                if (flyout) { flyout = false; break; }
                SDL_FRect r = imageRect();
                float ix = (mouseX - r.x) / zoom, iy = (mouseY - r.y) / zoom;
                if (tool == 2) { erasing = true; erasedSomething = false; eraseAt(ix, iy, 8 * ui / zoom); }
                else { live = newStroke(); live.pts = {ix, iy}; stroking = true; }
            }
            else if (media::active()) {
                // a single click does not pause: only the play button and the space bar do
                if (e.button.clicks == 2) run(FULL);
            }
            else if (custom) break;
            else if (editing && tab == 0 && current()) startCrop(mouseX, mouseY);
            else if (e.button.clicks == 2) run(FULL);
            else { panning = true; lastX = mouseX; lastY = mouseY; }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_UP:
            if (e.button.button == SDL_BUTTON_RIGHT) { cropPanning = false; redraw = true; break; }
            if (stroking) { stroking = false; addStroke(live); }
            erasing = sizing = ruling = seeking = turning = false;
            panning = sliding = false; drag = 0; redraw = true; break;
        case SDL_EVENT_MOUSE_MOTION:
            mouseX = e.motion.x; mouseY = e.motion.y;
            if (drag) updateSelection(mouseX, mouseY);
            if (cropPanning) updateCropPan(mouseX, mouseY);
            if (sliding) slide(mouseX);
            if (sizing) setSize(mouseX);
            if (seeking) seekBar(mouseX);
            if (turning) volumeBar(mouseX);
            barUntil = SDL_GetTicks() + 2500;
            if (ruling) setAngle(mouseX);
            if ((stroking || erasing) && current()) {
                SDL_FRect r = imageRect();
                float ix = (mouseX - r.x) / zoom, iy = (mouseY - r.y) / zoom;
                if (erasing) eraseAt(ix, iy, 8 * ui / zoom);
                else live.pts.insert(live.pts.end(), {ix, iy});
            }
            if (panning && !fitMode) { panX += mouseX - lastX; panY += mouseY - lastY; }
            lastX = mouseX; lastY = mouseY;
            redraw = true;
            break;
        default:
            if (e.type >= SDL_EVENT_WINDOW_FIRST && e.type <= SDL_EVENT_WINDOW_LAST) redraw = true;
            break;
    }
}

} // namespace

int main(int argc, char** argv) {
    // software rendering: less memory and no dependency on graphics drivers
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
#if defined(__linux__)
    // X11 (also through XWayland) can show a software picture without any graphics driver
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11,wayland");
#endif
    SDL_SetAppMetadata("Quickview", "1.0.0", "io.github.quickview");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Quickview", SDL_GetError(), nullptr);
        return 1;
    }
    // Windows and X11 copy our pixels to the window directly. Wayland and macOS cannot:
    // there SDL has to go through OpenGL or Metal
    const char* driver = SDL_GetCurrentVideoDriver();
    bool direct = driver && (!SDL_strcmp(driver, "windows") || !SDL_strcmp(driver, "x11"));
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, direct ? "0" : "1");
    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if (scale <= 0) scale = 1;
    SDL_Rect usable = {0, 0, 1280, 720};
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable);
    if (!SDL_CreateWindowAndRenderer("Quickview", std::min(int(1100 * scale), usable.w), std::min(int(720 * scale), usable.h),
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_BORDERLESS, &win, &ren)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Quickview", SDL_GetError(), nullptr);
        return 1;
    }
    ui = SDL_GetWindowDisplayScale(win);
    if (ui <= 0) ui = 1;
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    dialogLock = SDL_CreateMutex();
    dialogEvent = SDL_RegisterEvents(1);
    loadFont();
#ifndef _WIN32
    // on Windows the window icon comes from the executable
    qv::Decoded logo;
    std::string logoError;
    if (qv::decode(kIconPng, sizeof kIconPng, logo, logoError)) {
        Image& i = logo.frames[0];
        if (SDL_Surface* surface = SDL_CreateSurfaceFrom(i.w, i.h, SDL_PIXELFORMAT_RGBA32, i.px.data(), i.w * 4)) {
            SDL_SetWindowIcon(win, surface);
            SDL_DestroySurface(surface);
        }
    }
#endif
    SDL_SetWindowMinimumSize(win, std::min(int(960 * scale), usable.w), std::min(int(640 * scale), usable.h));
SDL_SetWindowHitTest(win, windowHit, nullptr);
#ifndef __linux__
    // not on Linux: drawing while a resize is still being processed makes X11 end the program
    SDL_AddEventWatch(liveResize, nullptr);
#endif
#ifdef _WIN32
    { // Windows 11 rounded corners
        HWND hwnd = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
        DWORD round = 2;
        if (hwnd) DwmSetWindowAttribute(hwnd, 33, &round, sizeof round);
    }
#endif
    if (argc > 1) { load(argv[1]); scanFolder(); }

    while (running) {
        if (redraw) { render(true); redraw = false; }
        // wait for events: no CPU use when idle
        Uint64 now = SDL_GetTicks(), wake = 0;
        if (doc.frames.size() > 1) wake = nextFrame;
        if (animating && (!wake || now + 15 < wake)) wake = now + 15;
        if (tipWaiting && (!wake || tipSince + 450 < wake)) wake = tipSince + 450;
        if (!message.empty() && (current() || media::active()) && (!wake || messageUntil < wake)) wake = messageUntil;
        if (media::active()) {
            Uint64 next = now + (!media::playing() ? 60 : media::info().video ? 5 : 200);
            if (!wake || next < wake) wake = next;
        }
        SDL_Event e;
        bool got = wake ? SDL_WaitEventTimeout(&e, wake > now ? Sint32(wake - now) : 0) : SDL_WaitEvent(&e);
        if (got) do handle(e); while (running && SDL_PollEvent(&e));
        now = SDL_GetTicks();
        if (animating) redraw = true;
        if (media::active()) {
            bool fresh = media::update(ren);
            // without moving pictures only the progress bar needs a periodic redraw
            if (fresh || (media::playing() && !media::info().video)) redraw = true;
            bool shown = fullscreen && now < barUntil;
            if (shown != barShown) { barShown = shown; redraw = true; }
        }
        if (tipWaiting && now >= tipSince + 450) { tipWaiting = false; redraw = true; }
        if (doc.frames.size() > 1 && now >= nextFrame) {
            frame = (frame + 1) % doc.frames.size();
            nextFrame = now + doc.delays[frame];
            dropTiles(); redraw = true;
        }
        if (!message.empty() && (current() || media::active()) && now >= messageUntil) { message.clear(); redraw = true; }
    }
    media::close();
    dropTiles();
    SDL_DestroyTexture(scene);
    SDL_DestroyTexture(layer);
#ifdef _WIN32
    clearLabels();
#endif
    for (auto& g : glyphs) SDL_DestroyTexture(g.second.tex);
    for (auto& t : icons) SDL_DestroyTexture(t.second);
    for (auto& t : corners) SDL_DestroyTexture(t.second);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_DestroyMutex(dialogLock);
    SDL_Quit();
    return 0;
}
