// Quickview - MIT license
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace qv {

// Pixel memory: it can adopt the decoder block without copying it
class Pixels {
    uint8_t* p = nullptr;
    size_t n = 0;
public:
    Pixels() = default;
    Pixels(const Pixels& o) { assign(o.p, o.p + o.n); }
    Pixels(Pixels&& o) noexcept : p(o.p), n(o.n) { o.p = nullptr; o.n = 0; }
    Pixels& operator=(Pixels o) noexcept { std::swap(p, o.p); std::swap(n, o.n); return *this; }
    ~Pixels() { std::free(p); }
    void adopt(uint8_t* block, size_t size) { std::free(p); p = block; n = size; } // malloc block
    void resize(size_t size) { // zeroed contents
        uint8_t* q = size ? static_cast<uint8_t*>(std::calloc(size, 1)) : nullptr;
        if (size && !q) throw std::bad_alloc();
        adopt(q, size);
    }
    void assign(const uint8_t* first, const uint8_t* last) {
        size_t size = size_t(last - first);
        uint8_t* q = size ? static_cast<uint8_t*>(std::malloc(size)) : nullptr;
        if (size && !q) throw std::bad_alloc();
        if (size) std::memcpy(q, first, size);
        adopt(q, size);
    }
    uint8_t* data() { return p; }
    const uint8_t* data() const { return p; }
    size_t size() const { return n; }
    bool empty() const { return !n; }
    uint8_t& operator[](size_t i) { return p[i]; }
    const uint8_t& operator[](size_t i) const { return p[i]; }
    bool operator==(const Pixels& o) const { return n == o.n && (!n || !std::memcmp(p, o.p, n)); }
};

struct Image {
    int w = 0, h = 0;
    Pixels px; // RGBA, 4 bytes per pixel
    bool empty() const { return px.empty(); }
    static Image blank(int w, int h) {
        Image i; i.w = w; i.h = h; i.px.resize(size_t(w) * h * 4); return i;
    }
};

struct Decoded {
    std::vector<Image> frames; // more than one only for animated GIFs
    std::vector<int> delays;   // milliseconds
    std::string format;
};

constexpr int kMaxSide = 32768;
constexpr uint64_t kMaxPixels = 120ull * 1000 * 1000;

bool decode(const uint8_t* data, size_t size, Decoded& out, std::string& error);
// ext: lowercase extension without the dot
bool encode(const Image& img, const std::string& ext, std::vector<uint8_t>& out, std::string& error);
bool canEncode(const std::string& ext);

// Image parked in a temporary file (deleted on close), so it uses no RAM
class Stored {
    void* file = nullptr;
    Image memory; // fallback if the file cannot be written
public:
    int w = 0, h = 0;
    explicit Stored(const Image& img);
    ~Stored();
    Stored(const Stored&) = delete;
    Stored& operator=(const Stored&) = delete;
    size_t bytes() const { return size_t(w) * h * 4; }
    bool onDisk() const { return file != nullptr; }
    Image load() const;
    Image loadRotated(int quarters) const; // reads in strips: only one image in RAM
};
// in-place transforms
void turn(Image& img, int quarters);
void mirror(Image& img, bool horizontal);
// draws "src" into the rectangle (x, y, w, h) of a dw x dh RGBA buffer; the rest is background
void draw(const Image& src, uint8_t* dst, int dw, int dh, int pitch, float x, float y, float w, float h,
          bool nearest, int checker);

Image rotate(const Image& s, int quarters); // clockwise quarter turns
Image flip(const Image& s, bool horizontal);
Image crop(const Image& s, int x, int y, int w, int h);
Image resize(const Image& s, int w, int h);
Image half(const Image& s);
// free clockwise rotation (degrees, any value). With trim the empty corners are cropped,
// without trim the photo stays whole and the corners are transparent
Image straighten(const Image& s, float degrees, bool trim = true);

// Drawing stroke, in image pixels
struct Stroke {
    std::vector<float> pts; // x0, y0, x1, y1, ...
    uint8_t r = 0, g = 0, b = 0;
    float width = 4, alpha = 1;
    bool line = false;            // straight line: uses only the first and last points
    bool arrowStart = false, arrowEnd = false;
};
void paint(Image& img, const Stroke& s);
bool touches(const Stroke& s, float x, float y, float tolerance);

} // namespace qv
