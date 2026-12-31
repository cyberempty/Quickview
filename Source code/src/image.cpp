// Quickview - MIT license
#include "image.h"
#include <algorithm>
#include <cmath>
#include <cstring>

#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 32768
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#include <webp/decode.h>
#include <webp/encode.h>
#include <tiffio.h>
#include <zlib.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace qv {
namespace {

bool sizeOk(uint64_t w, uint64_t h) {
    return w > 0 && h > 0 && w <= kMaxSide && h <= kMaxSide && w * h <= kMaxPixels;
}
uint32_t le16(const uint8_t* p) { return p[0] | p[1] << 8; }
uint32_t le32(const uint8_t* p) { return le16(p) | le16(p + 2) << 16; }

// JPEG EXIF orientation (1..8)
int exifOrientation(const uint8_t* d, size_t n) {
    size_t i = 2;
    while (i + 4 <= n && d[i] == 0xFF) {
        uint8_t marker = d[i + 1];
        size_t len = size_t(d[i + 2]) << 8 | d[i + 3];
        if (marker == 0xDA || len < 2 || i + 2 + len > n) break;
        if (marker == 0xE1 && len >= 16 && !std::memcmp(d + i + 4, "Exif\0\0", 6)) {
            const uint8_t* t = d + i + 10;
            size_t tn = len - 8;
            bool big = t[0] == 'M';
            auto r16 = [&](size_t o) -> uint32_t { return big ? (t[o] << 8 | t[o + 1]) : le16(t + o); };
            auto r32 = [&](size_t o) -> uint32_t { return big ? (r16(o) << 16 | r16(o + 2)) : le32(t + o); };
            size_t ifd = r32(4);
            if (ifd > tn || tn - ifd < 2) return 1;
            uint32_t count = r16(ifd);
            for (uint32_t e = 0; e < count; e++) {
                size_t o = ifd + 2 + size_t(e) * 12;
                if (o + 12 > tn) break;
                if (r16(o) == 0x0112) { int v = int(r16(o + 8)); return v >= 1 && v <= 8 ? v : 1; }
            }
            return 1;
        }
        i += 2 + len;
    }
    return 1;
}

bool decodeStb(const uint8_t* d, size_t n, Image& img) {
    int w, h, c;
    if (!stbi_info_from_memory(d, int(n), &w, &h, &c) || !sizeOk(w, h)) return false;
    uint8_t* p = stbi_load_from_memory(d, int(n), &w, &h, &c, 4);
    if (!p) return false;
    img.w = w; img.h = h;
    img.px.adopt(p, size_t(w) * h * 4); // no second copy
    return true;
}

// Reads the largest image of an ICO/CUR file
bool decodeIco(const uint8_t* d, size_t n, Image& img) {
    if (n < 6) return false;
    uint32_t count = le16(d + 4);
    size_t bestOff = 0, bestLen = 0;
    uint64_t bestScore = 0;
    for (uint32_t i = 0; i < count; i++) {
        size_t o = 6 + size_t(i) * 16;
        if (o + 16 > n) break;
        uint64_t w = d[o] ? d[o] : 256, h = d[o + 1] ? d[o + 1] : 256;
        size_t len = le32(d + o + 8), off = le32(d + o + 12);
        if (off >= n || len > n - off || len < 40) continue;
        uint64_t score = w * h * 1000 + le16(d + o + 6);
        if (score > bestScore) { bestScore = score; bestOff = off; bestLen = len; }
    }
    if (!bestScore) return false;
    const uint8_t* b = d + bestOff;
    if (!std::memcmp(b, "\x89PNG", 4)) return decodeStb(b, bestLen, img);

    uint32_t hdr = le32(b), bpp = le16(b + 14);
    int w = int(le32(b + 4)), h = int(le32(b + 8)) / 2;
    if (hdr < 40 || hdr > bestLen || le32(b + 16) != 0 || w <= 0 || h <= 0 || w > 1024 || h > 1024) return false;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) return false;
    size_t colors = bpp <= 8 ? (le32(b + 32) ? le32(b + 32) : 1u << bpp) : 0;
    if (colors > 256) return false;
    size_t xorStride = (size_t(w) * bpp + 31) / 32 * 4, andStride = (size_t(w) + 31) / 32 * 4;
    size_t palette = hdr, xorOff = palette + colors * 4, andOff = xorOff + xorStride * h;
    if (andOff > bestLen) return false;
    bool hasMask = andOff + andStride * h <= bestLen;
    img = Image::blank(w, h);
    bool anyAlpha = false;
    for (int y = 0; y < h; y++) {
        const uint8_t* row = b + xorOff + xorStride * (h - 1 - y);
        for (int x = 0; x < w; x++) {
            uint8_t* out = &img.px[(size_t(y) * w + x) * 4];
            const uint8_t* c;
            if (bpp >= 24) {
                c = row + x * (bpp / 8);
            } else {
                unsigned idx = (row[x * bpp / 8] >> (8 - bpp - x * bpp % 8)) & ((1u << bpp) - 1);
                if (idx >= colors) idx = 0;
                c = b + palette + idx * 4;
            }
            out[0] = c[2]; out[1] = c[1]; out[2] = c[0];
            out[3] = bpp == 32 ? c[3] : 255;
            if (bpp == 32 && c[3]) anyAlpha = true;
        }
    }
    if (hasMask && !(bpp == 32 && anyAlpha)) {
        for (int y = 0; y < h; y++) {
            const uint8_t* row = b + andOff + andStride * (h - 1 - y);
            for (int x = 0; x < w; x++)
                img.px[(size_t(y) * w + x) * 4 + 3] = (row[x / 8] >> (7 - x % 8)) & 1 ? 0 : 255;
        }
    }
    return true;
}

// libtiff I/O on memory
struct Mem { const uint8_t* in; std::vector<uint8_t>* out; size_t size, pos; };
tmsize_t mRead(thandle_t h, void* buf, tmsize_t n) {
    Mem* m = static_cast<Mem*>(h);
    size_t total = m->out ? m->out->size() : m->size;
    if (m->pos >= total) return 0;
    size_t k = std::min(size_t(n), total - m->pos);
    std::memcpy(buf, (m->out ? m->out->data() : m->in) + m->pos, k);
    m->pos += k;
    return tmsize_t(k);
}
tmsize_t mWrite(thandle_t h, void* buf, tmsize_t n) {
    Mem* m = static_cast<Mem*>(h);
    if (!m->out) return 0;
    if (m->pos + n > m->out->size()) m->out->resize(m->pos + n);
    std::memcpy(m->out->data() + m->pos, buf, n);
    m->pos += n;
    return n;
}
toff_t mSeek(thandle_t h, toff_t off, int whence) {
    Mem* m = static_cast<Mem*>(h);
    size_t total = m->out ? m->out->size() : m->size;
    if (whence == SEEK_SET) m->pos = size_t(off);
    else if (whence == SEEK_CUR) m->pos += size_t(off);
    else m->pos = total + size_t(off);
    return m->pos;
}
int mClose(thandle_t) { return 0; }
toff_t mSize(thandle_t h) { Mem* m = static_cast<Mem*>(h); return m->out ? m->out->size() : m->size; }
TIFF* openTiff(Mem& m, const char* mode) {
    TIFFSetErrorHandler(nullptr);
    TIFFSetWarningHandler(nullptr);
    return TIFFClientOpen("mem", mode, &m, mRead, mWrite, mSeek, mClose, mSize, nullptr, nullptr);
}

bool decodeTiff(const uint8_t* d, size_t n, Image& img) {
    Mem m{d, nullptr, n, 0};
    TIFF* t = openTiff(m, "rm");
    if (!t) return false;
    uint32_t w = 0, h = 0;
    TIFFGetField(t, TIFFTAG_IMAGEWIDTH, &w);
    TIFFGetField(t, TIFFTAG_IMAGELENGTH, &h);
    bool ok = sizeOk(w, h);
    if (ok) {
        img = Image::blank(int(w), int(h));
        ok = TIFFReadRGBAImageOriented(t, w, h, reinterpret_cast<uint32_t*>(img.px.data()),
                                       ORIENTATION_TOPLEFT, 1) != 0;
    }
    TIFFClose(t);
    return ok;
}

void appendBytes(void* ctx, void* data, int n) {
    auto* v = static_cast<std::vector<uint8_t>*>(ctx);
    v->insert(v->end(), static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + n);
}

void pngChunk(std::vector<uint8_t>& out, const char* type, const uint8_t* data, size_t n) {
    auto be = [&](uint32_t v) { for (int s = 24; s >= 0; s -= 8) out.push_back(uint8_t(v >> s)); };
    be(uint32_t(n));
    size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data, data + n);
    be(uint32_t(crc32(0, out.data() + start, uInt(n + 4))));
}
// PNG compressed row by row: only a few KB are needed besides the output
bool writePng(const Image& img, std::vector<uint8_t>& out) {
    const int w = img.w, h = img.h;
    out = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    uint8_t head[13] = {uint8_t(w >> 24), uint8_t(w >> 16), uint8_t(w >> 8), uint8_t(w),
                        uint8_t(h >> 24), uint8_t(h >> 16), uint8_t(h >> 8), uint8_t(h), 8, 6, 0, 0, 0};
    pngChunk(out, "IHDR", head, sizeof head);
    z_stream z{};
    if (deflateInit(&z, 6) != Z_OK) return false;
    size_t row = size_t(w) * 4;
    std::vector<uint8_t> sub(row + 1), up(row + 1), chunk(1 << 16);
    bool ok = true;
    for (int y = 0; y < h && ok; y++) {
        const uint8_t* in = &img.px[size_t(y) * row];
        const uint8_t* prev = y ? in - row : nullptr;
        unsigned long costSub = 0, costUp = 0;
        sub[0] = 1; up[0] = 2;
        for (size_t i = 0; i < row; i++) { // keep the filter that makes the row smaller
            sub[i + 1] = uint8_t(in[i] - (i >= 4 ? in[i - 4] : 0));
            up[i + 1] = uint8_t(in[i] - (prev ? prev[i] : 0));
            costSub += std::min<int>(sub[i + 1], 256 - sub[i + 1]);
            costUp += std::min<int>(up[i + 1], 256 - up[i + 1]);
        }
        z.next_in = costSub <= costUp ? sub.data() : up.data();
        z.avail_in = uInt(row + 1);
        int flush = y == h - 1 ? Z_FINISH : Z_NO_FLUSH;
        do {
            z.next_out = chunk.data(); z.avail_out = uInt(chunk.size());
            ok = deflate(&z, flush) != Z_STREAM_ERROR;
            if (chunk.size() > z.avail_out) pngChunk(out, "IDAT", chunk.data(), chunk.size() - z.avail_out);
        } while (ok && z.avail_out == 0);
    }
    deflateEnd(&z);
    pngChunk(out, "IEND", nullptr, 0);
    return ok;
}

} // namespace

// ---------- images parked on disk ----------
namespace {
#ifdef _WIN32
void* tempFile() {
    wchar_t dir[MAX_PATH + 1], name[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    if (!n || n > MAX_PATH || !GetTempFileNameW(dir, L"lvw", 0, name)) return nullptr;
    // Windows deletes it on close, even if the program is interrupted
    HANDLE f = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE) { DeleteFileW(name); return nullptr; }
    return f;
}
void closeFile(void* f) { CloseHandle(f); }
bool rewindFile(void* f) { LARGE_INTEGER zero{}; return SetFilePointerEx(f, zero, nullptr, FILE_BEGIN) != 0; }
bool writeFile(void* f, const uint8_t* p, size_t n) {
    while (n) {
        DWORD part = DWORD(std::min<size_t>(n, 1 << 24)), done = 0;
        if (!WriteFile(f, p, part, &done, nullptr) || !done) return false;
        p += done; n -= done;
    }
    return true;
}
bool readFile(void* f, uint8_t* p, size_t n) {
    while (n) {
        DWORD part = DWORD(std::min<size_t>(n, 1 << 24)), done = 0;
        if (!ReadFile(f, p, part, &done, nullptr) || !done) return false;
        p += done; n -= done;
    }
    return true;
}
#else
void* tempFile() { return std::tmpfile(); }
void closeFile(void* f) { std::fclose(static_cast<FILE*>(f)); }
bool rewindFile(void* f) { return std::fseek(static_cast<FILE*>(f), 0, SEEK_SET) == 0; }
bool writeFile(void* f, const uint8_t* p, size_t n) {
    return std::fwrite(p, 1, n, static_cast<FILE*>(f)) == n && std::fflush(static_cast<FILE*>(f)) == 0;
}
bool readFile(void* f, uint8_t* p, size_t n) { return std::fread(p, 1, n, static_cast<FILE*>(f)) == n; }
#endif
} // namespace

Stored::Stored(const Image& img) : w(img.w), h(img.h) {
    file = tempFile();
    if (file && !writeFile(file, img.px.data(), img.px.size())) { closeFile(file); file = nullptr; }
    if (!file) memory = img;
}
Stored::~Stored() { if (file) closeFile(file); }
Image Stored::load() const {
    if (!file) return memory;
    Image img = Image::blank(w, h);
    if (!rewindFile(file) || !readFile(file, img.px.data(), img.px.size())) throw std::bad_alloc();
    return img;
}
Image Stored::loadRotated(int q) const {
    q = ((q % 4) + 4) % 4;
    if (!file) return rotate(memory, q);
    if (!q) return load();
    Image d = Image::blank(q == 2 ? w : h, q == 2 ? h : w);
    const int strip = 64;
    std::vector<uint8_t> rows(size_t(w) * strip * 4);
    if (!rewindFile(file)) throw std::bad_alloc();
    for (int top = 0; top < h; top += strip) {
        int count = std::min(strip, h - top);
        if (!readFile(file, rows.data(), size_t(w) * count * 4)) throw std::bad_alloc();
        for (int r = 0; r < count; r++)
            for (int x = 0; x < w; x++) {
                int y = top + r;
                int dx = q == 1 ? h - 1 - y : q == 2 ? w - 1 - x : y;
                int dy = q == 1 ? x : q == 2 ? h - 1 - y : w - 1 - x;
                std::memcpy(&d.px[(size_t(dy) * d.w + dx) * 4], &rows[(size_t(r) * w + x) * 4], 4);
            }
    }
    return d;
}

void mirror(Image& img, bool horizontal) {
    size_t row = size_t(img.w) * 4;
    uint8_t* p = img.px.data();
    if (horizontal) {
        for (int y = 0; y < img.h; y++, p += row)
            for (int a = 0, b = img.w - 1; a < b; a++, b--) std::swap_ranges(p + a * 4, p + a * 4 + 4, p + b * 4);
    } else {
        for (int a = 0, b = img.h - 1; a < b; a++, b--) std::swap_ranges(p + a * row, p + (a + 1) * row, p + b * row);
    }
}

void turn(Image& img, int q) {
    q = ((q % 4) + 4) % 4;
    if (!q || img.empty()) return;
    if (q == 2) { mirror(img, true); mirror(img, false); return; }
    Stored parked(img);
    img = Image(); // free before creating the result
    try { img = parked.loadRotated(q); }
    catch (const std::bad_alloc&) { img = parked.load(); throw; }
}

void draw(const Image& src, uint8_t* dst, int dw, int dh, int pitch, float x, float y, float w, float h,
          bool nearest, int checker) {
    const uint8_t background[4] = {27, 27, 27, 255};
    for (int j = 0; j < dh; j++)
        for (int i = 0; i < dw; i++) std::memcpy(dst + size_t(j) * pitch + i * 4, background, 4);
    if (src.empty() || w <= 0 || h <= 0) return;
    // pixels whose center falls inside the rectangle
    int x0 = std::max(0, int(std::ceil(x - 0.5f))), x1 = std::min(dw, int(std::ceil(x + w - 0.5f)));
    int y0 = std::max(0, int(std::ceil(y - 0.5f))), y1 = std::min(dh, int(std::ceil(y + h - 0.5f)));
    if (x1 <= x0 || y1 <= y0) return;
    struct Tap { int a, b, f; }; // two source pixels and the weight of the second (0..256)
    auto tap = [nearest](double pos, int limit) {
        if (nearest) { int a = std::clamp(int(std::floor(pos)), 0, limit - 1); return Tap{a, a, 0}; }
        double s = std::clamp(pos - 0.5, 0.0, limit - 1.0);
        int a = int(s);
        return Tap{a, std::min(a + 1, limit - 1), int((s - a) * 256)};
    };
    std::vector<Tap> columns(x1 - x0);
    for (int i = x0; i < x1; i++) columns[i - x0] = tap((i + 0.5 - x) * src.w / w, src.w);
    for (int j = y0; j < y1; j++) {
        Tap row = tap((j + 0.5 - y) * src.h / h, src.h);
        const uint8_t* top = &src.px[size_t(row.a) * src.w * 4];
        const uint8_t* bottom = &src.px[size_t(row.b) * src.w * 4];
        uint8_t* o = dst + size_t(j) * pitch + x0 * 4;
        for (int i = x0; i < x1; i++, o += 4) {
            const Tap& c = columns[i - x0];
            const uint8_t* p[4] = {top + c.a * 4, top + c.b * 4, bottom + c.a * 4, bottom + c.b * 4};
            unsigned wt[4] = {unsigned((256 - c.f) * (256 - row.f)), unsigned(c.f * (256 - row.f)),
                              unsigned((256 - c.f) * row.f), unsigned(c.f * row.f)};
            if ((p[0][3] & p[1][3] & p[2][3] & p[3][3]) == 255) {
                for (int k = 0; k < 3; k++)
                    o[k] = uint8_t((p[0][k] * wt[0] + p[1][k] * wt[1] + p[2][k] * wt[2] + p[3][k] * wt[3] + 32768) >> 16);
                continue;
            }
            // transparency: alpha-weighted average, then blended over the checkerboard
            double alpha = 0, col[3] = {0, 0, 0};
            for (int n = 0; n < 4; n++) {
                double a = double(wt[n]) * p[n][3];
                alpha += a;
                for (int k = 0; k < 3; k++) col[k] += a * p[n][k];
            }
            double a = alpha / (65536.0 * 255);
            int cell = checker > 0 && ((int((j - std::max(0.f, y)) / checker) + int((i - std::max(0.f, x)) / checker)) & 1) == 0 ? 200 : 170;
            for (int k = 0; k < 3; k++) o[k] = uint8_t((alpha > 0 ? col[k] / alpha : 0) * a + cell * (1 - a) + 0.5);
        }
    }
}

bool decode(const uint8_t* d, size_t n, Decoded& out, std::string& error) {
    out = Decoded();
    error = "Damaged file or unsupported format";
    if (!d || n < 8 || n > 0x7FFFFFFF) return false;
    Image img;
    bool ok = false;
    if (!std::memcmp(d, "GIF8", 4)) {
        out.format = "GIF";
        int w, h, c;
        if (n < 10 || !stbi_info_from_memory(d, int(n), &w, &h, &c) || !sizeOk(w, h)) return false;
        // Cautious frame estimate: avoids running out of memory
        size_t blocks = 0;
        for (size_t i = 0; i + 1 < n; i++) if (d[i] == 0x21 && d[i + 1] == 0xF9) blocks++;
        if (blocks > 1 && uint64_t(w) * h * blocks <= 24ull * 1000 * 1000) { // about 96 MB
            int* delays = nullptr; int frames = 0;
            uint8_t* p = stbi_load_gif_from_memory(d, int(n), &delays, &w, &h, &frames, &c, 4);
            if (p) {
                size_t fs = size_t(w) * h * 4;
                // from last to first, shrinking the block: memory does not double
                out.frames.resize(frames);
                for (int i = frames - 1; i >= 0; i--) {
                    Image& f = out.frames[i]; f.w = w; f.h = h;
                    f.px.assign(p + fs * i, p + fs * (i + 1));
                    if (i) if (void* q = std::realloc(p, fs * i)) p = static_cast<uint8_t*>(q);
                }
                for (int i = 0; i < frames; i++) out.delays.push_back(delays && delays[i] > 10 ? delays[i] : 100);
                stbi_image_free(p);
                stbi_image_free(delays);
                return !out.frames.empty();
            }
        }
        ok = decodeStb(d, n, img);
    } else if (!std::memcmp(d, "\x89PNG", 4)) {
        out.format = "PNG"; ok = decodeStb(d, n, img);
    } else if (d[0] == 0xFF && d[1] == 0xD8) {
        out.format = "JPEG"; ok = decodeStb(d, n, img);
        if (ok) {
            int o = exifOrientation(d, n);
            if (o == 2) mirror(img, true);
            else if (o == 3) turn(img, 2);
            else if (o == 4) mirror(img, false);
            else if (o == 5) { turn(img, 1); mirror(img, true); }
            else if (o == 6) turn(img, 1);
            else if (o == 7) { turn(img, 3); mirror(img, true); }
            else if (o == 8) turn(img, 3);
        }
    } else if (d[0] == 'B' && d[1] == 'M') {
        out.format = "BMP"; ok = decodeStb(d, n, img);
    } else if (n > 12 && !std::memcmp(d, "RIFF", 4) && !std::memcmp(d + 8, "WEBP", 4)) {
        out.format = "WebP";
        int w, h;
        if (WebPGetInfo(d, n, &w, &h) && sizeOk(w, h)) {
            img = Image::blank(w, h);
            ok = WebPDecodeRGBAInto(d, n, img.px.data(), img.px.size(), w * 4) != nullptr;
            if (!ok) error = "Damaged or animated WebP (not supported)";
        }
    } else if (!std::memcmp(d, "II*\0", 4) || !std::memcmp(d, "MM\0*", 4)) {
        out.format = "TIFF"; ok = decodeTiff(d, n, img);
    } else if (!std::memcmp(d, "\0\0\1\0", 4) || !std::memcmp(d, "\0\0\2\0", 4)) {
        out.format = "ICO"; ok = decodeIco(d, n, img);
    }
    if (!ok) return false;
    error.clear();
    out.frames.push_back(std::move(img));
    return true;
}

bool canEncode(const std::string& e) {
    return e == "png" || e == "jpg" || e == "jpeg" || e == "bmp" || e == "webp" ||
           e == "tif" || e == "tiff" || e == "ico";
}

bool encode(const Image& img, const std::string& ext, std::vector<uint8_t>& out, std::string& error) {
    out.clear();
    error = "Cannot save the image";
    if (img.empty()) return false;
    const int w = img.w, h = img.h;
    bool ok = false;
    if (ext == "png") {
        ok = writePng(img, out);
    } else if (ext == "bmp") {
        ok = stbi_write_bmp_to_func(appendBytes, &out, w, h, 4, img.px.data()) != 0;
    } else if (ext == "jpg" || ext == "jpeg") {
        bool opaque = true;
        for (size_t i = 3; i < img.px.size() && opaque; i += 4) opaque = img.px[i] == 255;
        if (opaque) { // JPEG ignores the fourth channel: no copy
            ok = stbi_write_jpg_to_func(appendBytes, &out, w, h, 4, img.px.data(), 92) != 0;
        } else {
            std::vector<uint8_t> rgb(size_t(w) * h * 3); // transparency blended over white
            for (size_t i = 0, n = size_t(w) * h; i < n; i++) {
                unsigned a = img.px[i * 4 + 3];
                for (int c = 0; c < 3; c++) rgb[i * 3 + c] = uint8_t((img.px[i * 4 + c] * a + 255 * (255 - a)) / 255);
            }
            ok = stbi_write_jpg_to_func(appendBytes, &out, w, h, 3, rgb.data(), 92) != 0;
        }
    } else if (ext == "webp") {
        if (w > 16383 || h > 16383) { error = "WebP: maximum side is 16383 pixels"; return false; }
        uint8_t* p = nullptr;
        size_t n = WebPEncodeRGBA(img.px.data(), w, h, w * 4, 90.0f, &p);
        if (n) { out.assign(p, p + n); ok = true; }
        WebPFree(p);
    } else if (ext == "tif" || ext == "tiff") {
        Mem m{nullptr, &out, 0, 0};
        TIFF* t = openTiff(m, "wm");
        if (!t) return false;
        uint16_t extra = EXTRASAMPLE_UNASSALPHA;
        TIFFSetField(t, TIFFTAG_IMAGEWIDTH, w);
        TIFFSetField(t, TIFFTAG_IMAGELENGTH, h);
        TIFFSetField(t, TIFFTAG_SAMPLESPERPIXEL, 4);
        TIFFSetField(t, TIFFTAG_BITSPERSAMPLE, 8);
        TIFFSetField(t, TIFFTAG_EXTRASAMPLES, 1, &extra);
        TIFFSetField(t, TIFFTAG_PHOTOMETRIC, PHOTOMETRIC_RGB);
        TIFFSetField(t, TIFFTAG_PLANARCONFIG, PLANARCONFIG_CONTIG);
        TIFFSetField(t, TIFFTAG_ORIENTATION, ORIENTATION_TOPLEFT);
        TIFFSetField(t, TIFFTAG_COMPRESSION, COMPRESSION_LZW);
        TIFFSetField(t, TIFFTAG_ROWSPERSTRIP, 16);
        ok = true;
        std::vector<uint8_t> row(size_t(w) * 4);
        for (int y = 0; y < h && ok; y++) {
            std::memcpy(row.data(), &img.px[size_t(y) * w * 4], row.size());
            ok = TIFFWriteScanline(t, row.data(), y, 0) == 1;
        }
        TIFFClose(t);
    } else if (ext == "ico") {
        if (w > 256 || h > 256) { error = "ICO: resize to 256x256 pixels or less"; return false; }
        std::vector<uint8_t> png;
        if (!stbi_write_png_to_func(appendBytes, &png, w, h, 4, img.px.data(), w * 4)) return false;
        uint32_t n = uint32_t(png.size());
        out = {0, 0, 1, 0, 1, 0, uint8_t(w & 255), uint8_t(h & 255), 0, 0, 1, 0, 32, 0,
               uint8_t(n), uint8_t(n >> 8), uint8_t(n >> 16), uint8_t(n >> 24), 22, 0, 0, 0};
        out.insert(out.end(), png.begin(), png.end());
        ok = true;
    } else {
        error = "Unsupported save format: use PNG";
        return false;
    }
    if (ok) error.clear();
    return ok;
}

Image rotate(const Image& s, int q) {
    q = ((q % 4) + 4) % 4;
    if (!q) return s;
    Image d = Image::blank(q == 2 ? s.w : s.h, q == 2 ? s.h : s.w);
    for (int y = 0; y < s.h; y++)
        for (int x = 0; x < s.w; x++) {
            int dx = q == 1 ? s.h - 1 - y : q == 2 ? s.w - 1 - x : y;
            int dy = q == 1 ? x : q == 2 ? s.h - 1 - y : s.w - 1 - x;
            std::memcpy(&d.px[(size_t(dy) * d.w + dx) * 4], &s.px[(size_t(y) * s.w + x) * 4], 4);
        }
    return d;
}

Image flip(const Image& s, bool horizontal) {
    Image d = Image::blank(s.w, s.h);
    for (int y = 0; y < s.h; y++)
        for (int x = 0; x < s.w; x++) {
            int dx = horizontal ? s.w - 1 - x : x, dy = horizontal ? y : s.h - 1 - y;
            std::memcpy(&d.px[(size_t(dy) * d.w + dx) * 4], &s.px[(size_t(y) * s.w + x) * 4], 4);
        }
    return d;
}

Image crop(const Image& s, int x, int y, int w, int h) {
    x = std::clamp(x, 0, s.w - 1); y = std::clamp(y, 0, s.h - 1);
    w = std::clamp(w, 1, s.w - x); h = std::clamp(h, 1, s.h - y);
    Image d = Image::blank(w, h);
    for (int r = 0; r < h; r++)
        std::memcpy(&d.px[size_t(r) * w * 4], &s.px[(size_t(y + r) * s.w + x) * 4], size_t(w) * 4);
    return d;
}

namespace {
// the whole photo rotated, nothing cut off
Image rotateWhole(const Image& s, float degrees) {
    double a = degrees * 3.14159265358979 / 180, cs = std::cos(a), sn = std::sin(a);
    double wide = std::ceil(s.w * std::abs(cs) + s.h * std::abs(sn) - 1e-6);
    double tall = std::ceil(s.w * std::abs(sn) + s.h * std::abs(cs) - 1e-6);
    if (!sizeOk(uint64_t(wide), uint64_t(tall))) throw std::bad_alloc();
    Image d = Image::blank(int(wide), int(tall));
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) {
            double dx = x + 0.5 - d.w / 2.0, dy = y + 0.5 - d.h / 2.0;
            double u = cs * dx + sn * dy + s.w / 2.0, v = -sn * dx + cs * dy + s.h / 2.0;
            // how much the pixel falls inside the photo: soft edges
            float cover = float(std::clamp(std::min(u, s.w - u) + 0.5, 0.0, 1.0) *
                                std::clamp(std::min(v, s.h - v) + 0.5, 0.0, 1.0));
            if (cover <= 0) continue;
            double sx = std::clamp(u - 0.5, 0.0, s.w - 1.0), sy = std::clamp(v - 0.5, 0.0, s.h - 1.0);
            int x0 = int(sx), y0 = int(sy), x1 = std::min(x0 + 1, s.w - 1), y1 = std::min(y0 + 1, s.h - 1);
            float fx = float(sx - x0), fy = float(sy - y0);
            const uint8_t* p[4] = {&s.px[(size_t(y0) * s.w + x0) * 4], &s.px[(size_t(y0) * s.w + x1) * 4],
                                   &s.px[(size_t(y1) * s.w + x0) * 4], &s.px[(size_t(y1) * s.w + x1) * 4]};
            float wt[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy}, alpha = 0, col[3] = {0, 0, 0};
            for (int i = 0; i < 4; i++) {
                float w = wt[i] * p[i][3];
                alpha += w;
                for (int c = 0; c < 3; c++) col[c] += w * p[i][c];
            }
            uint8_t* o = &d.px[(size_t(y) * d.w + x) * 4];
            for (int c = 0; c < 3; c++) o[c] = alpha > 0 ? uint8_t(std::min(255.f, col[c] / alpha + 0.5f)) : 0;
            o[3] = uint8_t(std::min(255.f, alpha * cover + 0.5f));
        }
    return d;
}
} // namespace

Image straighten(const Image& s, float degrees, bool trim) {
    if (degrees == 0 || s.empty()) return s;
    if (!trim) { // multiples of 90 stay lossless
        if (std::fmod(degrees, 90.f) == 0) return rotate(s, int(std::lround(degrees / 90)) % 4);
        return rotateWhole(s, degrees);
    }
    // quarter turns first (lossless), then the rest within 45 degrees
    long quarters = std::abs(degrees) <= 45 ? 0 : std::lround(degrees / 90); // remainder in [-45, 45]
    degrees -= quarters * 90.f;
    if (quarters % 4) {
        Image turned = rotate(s, int(quarters % 4));
        return degrees == 0 ? turned : straighten(turned, degrees);
    }
    if (degrees == 0) return s;
    double a = degrees * 3.14159265358979 / 180, cs = std::cos(a), sn = std::sin(a);
    double ac = std::abs(cs), as = std::abs(sn);
    // part of the photo left without empty corners
    double k = std::min(s.w / (s.w * ac + s.h * as), s.h / (s.w * as + s.h * ac));
    Image d = Image::blank(std::max(1, int(s.w * k)), std::max(1, int(s.h * k)));
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) {
            double dx = x + 0.5 - d.w / 2.0, dy = y + 0.5 - d.h / 2.0;
            double sx = std::clamp(cs * dx + sn * dy + s.w / 2.0 - 0.5, 0.0, s.w - 1.0);
            double sy = std::clamp(-sn * dx + cs * dy + s.h / 2.0 - 0.5, 0.0, s.h - 1.0);
            int x0 = int(sx), y0 = int(sy), x1 = std::min(x0 + 1, s.w - 1), y1 = std::min(y0 + 1, s.h - 1);
            float fx = float(sx - x0), fy = float(sy - y0);
            const uint8_t* p[4] = {&s.px[(size_t(y0) * s.w + x0) * 4], &s.px[(size_t(y0) * s.w + x1) * 4],
                                   &s.px[(size_t(y1) * s.w + x0) * 4], &s.px[(size_t(y1) * s.w + x1) * 4]};
            float wt[4] = {(1 - fx) * (1 - fy), fx * (1 - fy), (1 - fx) * fy, fx * fy}, alpha = 0, col[3] = {0, 0, 0};
            for (int i = 0; i < 4; i++) {
                float w = wt[i] * p[i][3];
                alpha += w;
                for (int c = 0; c < 3; c++) col[c] += w * p[i][c];
            }
            uint8_t* o = &d.px[(size_t(y) * d.w + x) * 4];
            for (int c = 0; c < 3; c++) o[c] = alpha > 0 ? uint8_t(std::min(255.f, col[c] / alpha + 0.5f)) : 0;
            o[3] = uint8_t(std::min(255.f, alpha + 0.5f));
        }
    return d;
}

Image half(const Image& s) {
    Image d = Image::blank(std::max(1, s.w / 2), std::max(1, s.h / 2));
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++) {
            int x1 = std::min(2 * x + 1, s.w - 1), y1 = std::min(2 * y + 1, s.h - 1);
            const uint8_t* p[4] = {&s.px[(size_t(2 * y) * s.w + 2 * x) * 4], &s.px[(size_t(2 * y) * s.w + x1) * 4],
                                   &s.px[(size_t(y1) * s.w + 2 * x) * 4], &s.px[(size_t(y1) * s.w + x1) * 4]};
            unsigned a = p[0][3] + p[1][3] + p[2][3] + p[3][3];
            uint8_t* o = &d.px[(size_t(y) * d.w + x) * 4];
            for (int c = 0; c < 3; c++)
                o[c] = a ? uint8_t((p[0][c] * p[0][3] + p[1][c] * p[1][3] + p[2][c] * p[2][3] + p[3][c] * p[3][3]) / a) : 0;
            o[3] = uint8_t(a / 4);
        }
    return d;
}

namespace {
// segments of the stroke, including arrow heads
std::vector<float> segments(const Stroke& s) {
    std::vector<float> out;
    size_t n = s.pts.size() / 2;
    if (!n) return out;
    const float* p = s.pts.data();
    if (n == 1) return {p[0], p[1], p[0], p[1]};
    if (s.line) out = {p[0], p[1], p[2 * n - 2], p[2 * n - 1]};
    else for (size_t i = 0; i + 1 < n; i++) out.insert(out.end(), p + 2 * i, p + 2 * i + 4);
    auto head = [&](bool start) {
        float tx = p[start ? 0 : 2 * n - 2], ty = p[start ? 1 : 2 * n - 1];
        float len = std::max(12.f, s.width * 3.5f);
        // direction taken far enough from the tip to ignore jitter
        float fx = tx, fy = ty;
        for (size_t k = 1; k < n; k++) {
            size_t i = s.line ? n - 1 : k;
            size_t j = start ? i : n - 1 - i;
            fx = p[2 * j]; fy = p[2 * j + 1];
            if (std::hypot(fx - tx, fy - ty) >= len) break;
        }
        if (std::hypot(fx - tx, fy - ty) < 1) return;
        float a = std::atan2(fy - ty, fx - tx);
        for (float d : {-0.55f, 0.55f})
            out.insert(out.end(), {tx, ty, tx + len * std::cos(a + d), ty + len * std::sin(a + d)});
    };
    if (s.arrowStart) head(true);
    if (s.arrowEnd) head(false);
    return out;
}
float distance(float px, float py, const float* s) {
    float dx = s[2] - s[0], dy = s[3] - s[1], len = dx * dx + dy * dy;
    float u = len > 0 ? std::clamp(((px - s[0]) * dx + (py - s[1]) * dy) / len, 0.f, 1.f) : 0;
    return std::hypot(px - s[0] - u * dx, py - s[1] - u * dy);
}
} // namespace

bool touches(const Stroke& s, float x, float y, float tolerance) {
    std::vector<float> g = segments(s);
    for (size_t i = 0; i < g.size(); i += 4)
        if (distance(x, y, &g[i]) <= s.width / 2 + tolerance) return true;
    return false;
}

void paint(Image& img, const Stroke& s) {
    std::vector<float> g = segments(s);
    if (g.empty() || img.empty()) return;
    float half = std::max(0.5f, s.width / 2);
    auto range = [&](float a, float b, int limit, int& lo, int& hi) {
        lo = int(std::clamp(std::floor(std::min(a, b) - half - 1), 0.f, float(limit)));
        hi = int(std::clamp(std::ceil(std::max(a, b) + half + 1), 0.f, float(limit)));
    };
    int x0 = img.w, y0 = img.h, x1 = 0, y1 = 0;
    for (size_t i = 0; i < g.size(); i += 4) {
        int a, b, c, d;
        range(g[i], g[i + 2], img.w, a, b); range(g[i + 1], g[i + 3], img.h, c, d);
        x0 = std::min(x0, a); x1 = std::max(x1, b); y0 = std::min(y0, c); y1 = std::max(y1, d);
    }
    if (x1 <= x0 || y1 <= y0) return;
    // one coverage mask for the whole stroke: the highlighter does not darken at the joints
    int mw = x1 - x0;
    std::vector<uint8_t> mask(size_t(mw) * (y1 - y0), 0);
    for (size_t i = 0; i < g.size(); i += 4) {
        int a, b, c, d;
        range(g[i], g[i + 2], img.w, a, b); range(g[i + 1], g[i + 3], img.h, c, d);
        for (int y = c; y < d; y++)
            for (int x = a; x < b; x++) {
                float cov = std::clamp(half - distance(x + 0.5f, y + 0.5f, &g[i]) + 0.5f, 0.f, 1.f);
                uint8_t& m = mask[size_t(y - y0) * mw + (x - x0)];
                m = std::max(m, uint8_t(cov * 255));
            }
    }
    const float col[3] = {float(s.r), float(s.g), float(s.b)};
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float a = mask[size_t(y - y0) * mw + (x - x0)] / 255.f * s.alpha;
            if (a <= 0) continue;
            uint8_t* o = &img.px[(size_t(y) * img.w + x) * 4];
            float below = o[3] / 255.f * (1 - a), total = a + below;
            for (int c = 0; c < 3; c++) o[c] = uint8_t((col[c] * a + o[c] * below) / total + 0.5f);
            o[3] = uint8_t(total * 255 + 0.5f);
        }
}

// Separable weighted (triangle) resampling
Image resize(const Image& s, int w, int h) {
    auto pass = [](const Image& in, int out, bool horizontal) {
        int len = horizontal ? in.w : in.h;
        if (len == out) return in;
        Image d = Image::blank(horizontal ? out : in.w, horizontal ? in.h : out);
        double scale = double(len) / out, radius = std::max(1.0, scale);
        std::vector<double> wt;
        for (int i = 0; i < out; i++) {
            double center = (i + 0.5) * scale - 0.5;
            int lo = int(std::floor(center - radius)), hi = int(std::ceil(center + radius));
            wt.assign(hi - lo + 1, 0);
            double sum = 0;
            for (int k = lo; k <= hi; k++) { wt[k - lo] = std::max(0.0, 1 - std::abs(k - center) / radius); sum += wt[k - lo]; }
            for (int j = 0, lines = horizontal ? in.h : in.w; j < lines; j++) {
                double acc[3] = {0, 0, 0}, alpha = 0;
                for (int k = lo; k <= hi; k++) {
                    int q = std::clamp(k, 0, len - 1);
                    const uint8_t* p = &in.px[(horizontal ? size_t(j) * in.w + q : size_t(q) * in.w + j) * 4];
                    double a = wt[k - lo] * p[3];
                    alpha += a;
                    for (int c = 0; c < 3; c++) acc[c] += a * p[c];
                }
                uint8_t* o = &d.px[(horizontal ? size_t(j) * d.w + i : size_t(i) * d.w + j) * 4];
                for (int c = 0; c < 3; c++) o[c] = alpha > 0 ? uint8_t(std::min(255.0, acc[c] / alpha + 0.5)) : 0;
                o[3] = uint8_t(std::min(255.0, alpha / sum + 0.5));
            }
        }
        return d;
    };
    return pass(pass(s, std::max(1, w), true), std::max(1, h), false);
}

} // namespace qv
