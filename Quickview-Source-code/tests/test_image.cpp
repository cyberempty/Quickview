#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "image.h"
using namespace qv;

static int failures;
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); failures++; } } while (0)

int main() {
    Image a = Image::blank(37, 23);
    for (size_t i = 0; i < a.px.size(); i++) a.px[i] = uint8_t(i % 4 == 3 ? 255 : i * 7);
    std::string err;
    for (const char* ext : {"png", "bmp", "tif", "webp", "jpg", "ico"}) {
        std::vector<uint8_t> b;
        CHECK(encode(a, ext, b, err));
        Decoded d;
        CHECK(decode(b.data(), b.size(), d, err));
        CHECK(!d.frames.empty() && d.frames[0].w == 37 && d.frames[0].h == 23);
        std::string e = ext;
        if (e == "png" || e == "tif" || e == "bmp" || e == "ico") CHECK(!d.frames.empty() && d.frames[0].px == a.px);
        // truncated and corrupted files: no crash
        for (size_t n = 0; n < b.size(); n += 1 + b.size() / 200) {
            std::vector<uint8_t> t(b.begin(), b.begin() + n);
            decode(t.data(), t.size(), d, err);
        }
        std::srand(1);
        for (int k = 0; k < 2000; k++) {
            std::vector<uint8_t> t = b;
            for (int j = 0; j < 4; j++) t[std::rand() % t.size()] ^= uint8_t(1 + std::rand() % 255);
            decode(t.data(), t.size(), d, err);
        }
    }
    CHECK(rotate(rotate(a, 1), 3).px == a.px);
    CHECK(rotate(a, 2).px == flip(flip(a, true), false).px);
    CHECK(rotate(a, 1).w == 23);
    CHECK(crop(a, 3, 4, 10, 5).w == 10);
    CHECK(resize(a, 100, 50).w == 100 && resize(a, 5, 5).h == 5);
    Image c = Image::blank(100, 100);
    Stroke s;
    s.pts = {-50, 50, 500, 50}; s.r = 255; s.width = 6; s.arrowStart = s.arrowEnd = true;
    paint(c, s);
    CHECK(c.px[(50 * 100 + 50) * 4] == 255 && c.px[(50 * 100 + 50) * 4 + 3] == 255);
    CHECK(c.px[3] == 0);
    CHECK(touches(s, 50, 52, 0) && !touches(s, 50, 90, 2));
    s.pts = {10, 10}; paint(c, s);
    s.pts.clear(); paint(c, s);
    Image st = straighten(a, 10);
    CHECK(st.w < 37 && st.h < 23 && st.w > 20);
    CHECK(straighten(a, 0).px == a.px);
    CHECK(straighten(a, 360).px == a.px && straighten(a, -360).px == a.px);
    CHECK(straighten(a, 90).px == rotate(a, 1).px && straighten(a, -90).px == rotate(a, 3).px);
    CHECK(straighten(a, 270).px == rotate(a, 3).px && straighten(a, 180).px == rotate(a, 2).px);
    CHECK(straighten(a, 100).px == straighten(rotate(a, 1), 10).px);
    for (size_t i = 3; i < st.px.size(); i += 4) CHECK(st.px[i] == 255);
    CHECK(straighten(Image::blank(1, 1), 45).w == 1);
    // in-place transforms and images parked on disk
    Stored parked(a);
    CHECK(parked.onDisk() && parked.load().px == a.px && parked.load().px == a.px);
    for (int q = 0; q < 4; q++) {
        CHECK(parked.loadRotated(q).px == rotate(a, q).px);
        Image t = a; turn(t, q);
        CHECK(t.w == rotate(a, q).w && t.px == rotate(a, q).px);
    }
    for (bool horizontal : {true, false}) { Image t = a; mirror(t, horizontal); CHECK(t.px == flip(a, horizontal).px); }
    std::vector<uint8_t> screen(37 * 23 * 4);
    for (bool nearest : {true, false}) {
        draw(a, screen.data(), 37, 23, 37 * 4, 0, 0, 37, 23, nearest, 0);
        CHECK(!std::memcmp(screen.data(), a.px.data(), screen.size()));
    }
    draw(a, screen.data(), 37, 23, 37 * 4, -500, -500, 4000, 3000, false, 0);
    draw(c, screen.data(), 37, 23, 37 * 4, 3.3f, 2.7f, 20, 11, false, 10);
    Image clear = Image::blank(300, 200); // streamed PNG with transparency
    for (size_t i = 0; i < clear.px.size(); i++) clear.px[i] = uint8_t((i * 2654435761u) >> 11);
    std::vector<uint8_t> file;
    Decoded back;
    CHECK(encode(clear, "png", file, err) && decode(file.data(), file.size(), back, err) && back.frames[0].px == clear.px);
    // without trimming the photo stays whole: larger canvas, transparent corners
    Image whole = straighten(a, 30, false);
    CHECK(whole.w > a.w && whole.h > a.h && whole.px[3] == 0);
    CHECK(whole.px[(size_t(whole.h / 2) * whole.w + whole.w / 2) * 4 + 3] == 255);
    CHECK(straighten(a, 90, false).px == rotate(a, 1).px && straighten(a, -360, false).px == a.px);
    for (int d = -360; d <= 360; d += 15) CHECK(!straighten(a, float(d), false).empty());
    for (int d = -360; d <= 360; d += 15) CHECK(!straighten(a, float(d)).empty());
    if (!failures) std::printf("All tests passed\n");
    return failures != 0;
}
