// Quickview
#include "shell.h"
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace shell {
namespace {
std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}
// BGRA pixels bottom-up; transparency is blended over white
std::vector<uint8_t> dibPixels(const qv::Image& img) {
    std::vector<uint8_t> out(img.px.size());
    for (int y = 0; y < img.h; y++) {
        const uint8_t* in = &img.px[size_t(img.h - 1 - y) * img.w * 4];
        uint8_t* o = &out[size_t(y) * img.w * 4];
        for (int x = 0; x < img.w; x++, in += 4, o += 4) {
            unsigned a = in[3];
            for (int c = 0; c < 3; c++) o[c] = uint8_t((in[2 - c] * a + 255 * (255 - a)) / 255);
            o[3] = 255;
        }
    }
    return out;
}
BITMAPINFOHEADER header(const qv::Image& img) {
    BITMAPINFOHEADER h{};
    h.biSize = sizeof h;
    h.biWidth = img.w;
    h.biHeight = img.h;
    h.biPlanes = 1;
    h.biBitCount = 32;
    h.biCompression = BI_RGB;
    h.biSizeImage = DWORD(img.px.size());
    return h;
}
bool put(UINT format, const void* a, size_t an, const void* b, size_t bn) {
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, an + bn);
    if (!mem) return false;
    char* p = static_cast<char*>(GlobalLock(mem));
    std::memcpy(p, a, an);
    if (bn) std::memcpy(p + an, b, bn);
    GlobalUnlock(mem);
    if (SetClipboardData(format, mem)) return true;
    GlobalFree(mem);
    return false;
}
} // namespace

bool available() { return true; }

bool copyImage(void* window, const qv::Image& img) {
    if (img.empty() || !OpenClipboard(static_cast<HWND>(window))) return false;
    EmptyClipboard();
    BITMAPINFOHEADER h = header(img);
    std::vector<uint8_t> px = dibPixels(img);
    bool ok = put(CF_DIB, &h, sizeof h, px.data(), px.size());
    // "PNG" format: keeps transparency in programs that read it
    std::vector<uint8_t> png;
    std::string error;
    if (ok && qv::encode(img, "png", png, error))
        put(RegisterClipboardFormatW(L"PNG"), png.data(), png.size(), nullptr, 0);
    CloseClipboard();
    return ok;
}

bool recycle(void* window, const std::string& path) {
    std::wstring w = wide(path);
    wchar_t full[32768];
    DWORD n = GetFullPathNameW(w.c_str(), 32767, full, nullptr);
    if (!n || n >= 32767) return false;
    std::wstring from(full, n);
    if (from.find_first_of(L"*?") != std::wstring::npos) return false;
    from.push_back(0); // the file list ends with two zeros
    SHFILEOPSTRUCTW op{};
    op.hwnd = static_cast<HWND>(window);
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_SILENT;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

bool setWallpaper(const qv::Image& img) {
    // Windows needs a file that stays: a BMP copy in AppData
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (!n || n >= MAX_PATH) return false;
    std::wstring dir = std::wstring(base) + L"\\Quickview";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring file = dir + L"\\wallpaper.bmp";
    BITMAPINFOHEADER h = header(img);
    std::vector<uint8_t> px = dibPixels(img);
    BITMAPFILEHEADER f{};
    f.bfType = 0x4D42;
    f.bfOffBits = sizeof f + sizeof h;
    f.bfSize = DWORD(f.bfOffBits + px.size());
    HANDLE out = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) return false;
    DWORD done = 0;
    bool ok = WriteFile(out, &f, sizeof f, &done, nullptr) && WriteFile(out, &h, sizeof h, &done, nullptr) &&
              WriteFile(out, px.data(), DWORD(px.size()), &done, nullptr) && done == px.size();
    CloseHandle(out);
    if (ok) { // "Fill" style, the same shown in the preview
        const wchar_t* k = L"Control Panel\\Desktop";
        RegSetKeyValueW(HKEY_CURRENT_USER, k, L"WallpaperStyle", REG_SZ, L"10", 3 * sizeof(wchar_t));
        RegSetKeyValueW(HKEY_CURRENT_USER, k, L"TileWallpaper", REG_SZ, L"0", 2 * sizeof(wchar_t));
    }
    return ok && SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, &file[0], SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
}

Print print(void* window, const qv::Image& img, const std::string& title) {
    PRINTDLGW dlg{};
    dlg.lStructSize = sizeof dlg;
    dlg.hwndOwner = static_cast<HWND>(window);
    dlg.Flags = PD_RETURNDC | PD_NOPAGENUMS | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
    if (!PrintDlgW(&dlg)) return CommDlgExtendedError() ? Print::Failed : Print::Cancelled;
    Print result = Print::Failed;
    std::wstring name = wide(title);
    DOCINFOW doc{};
    doc.cbSize = sizeof doc;
    doc.lpszDocName = name.c_str();
    if (dlg.hDC && StartDocW(dlg.hDC, &doc) > 0) {
        if (StartPage(dlg.hDC) > 0) {
            // the whole photo in the printable area, centered, not distorted
            int pw = GetDeviceCaps(dlg.hDC, HORZRES), ph = GetDeviceCaps(dlg.hDC, VERTRES);
            double k = std::min(double(pw) / img.w, double(ph) / img.h);
            int w = int(img.w * k), h = int(img.h * k);
            BITMAPINFO bi{};
            bi.bmiHeader = header(img);
            std::vector<uint8_t> px = dibPixels(img);
            SetStretchBltMode(dlg.hDC, HALFTONE);
            SetBrushOrgEx(dlg.hDC, 0, 0, nullptr);
            int lines = StretchDIBits(dlg.hDC, (pw - w) / 2, (ph - h) / 2, w, h, 0, 0, img.w, img.h,
                                      px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
            if (EndPage(dlg.hDC) > 0 && lines > 0) result = Print::Done;
        }
        if (result == Print::Done) EndDoc(dlg.hDC); else AbortDoc(dlg.hDC);
    }
    if (dlg.hDC) DeleteDC(dlg.hDC);
    if (dlg.hDevMode) GlobalFree(dlg.hDevMode);
    if (dlg.hDevNames) GlobalFree(dlg.hDevNames);
    return result;
}
} // namespace shell
#else
// Linux and macOS: the system tools are started directly (no shell, so file names are never interpreted)
#include <SDL3/SDL.h>
#include <climits>
#include <cstdlib>
#include <utility>
#include <vector>

namespace shell {
namespace {
bool start(std::vector<const char*> args) {
    args.push_back(nullptr);
    SDL_Process* p = SDL_CreateProcess(args.data(), false);
    if (!p) return false;
    int code = -1;
    bool ok = SDL_WaitProcess(p, true, &code) && code == 0;
    SDL_DestroyProcess(p);
    return ok;
}
bool writePng(const qv::Image& img, const std::string& file) {
    std::vector<uint8_t> png;
    std::string error;
    return !img.empty() && qv::encode(img, "png", png, error) && SDL_SaveFile(file.c_str(), png.data(), png.size());
}
// the application data folder of the user (created on demand)
std::string dataDir() {
    char* p = SDL_GetPrefPath("", "Quickview");
    std::string dir = p ? p : "";
    SDL_free(p);
    return dir;
}
std::vector<uint8_t> clipboardPng;
const void* SDLCALL clipboardData(void*, const char*, size_t* size) {
    *size = clipboardPng.size();
    return clipboardPng.data();
}
} // namespace

bool available() { return true; }

bool copyImage(void*, const qv::Image& img) {
    std::vector<uint8_t> png;
    std::string error;
    if (img.empty() || !qv::encode(img, "png", png, error)) return false;
    const char* types[] = {"image/png"};
    SDL_ClearClipboardData();
    clipboardPng = std::move(png);
    return SDL_SetClipboardData(clipboardData, nullptr, nullptr, types, 1);
}

bool recycle(void*, const std::string& path) {
    char full[PATH_MAX];
    if (!realpath(path.c_str(), full)) return false;
#ifdef __APPLE__
    return start({"osascript", "-e", "on run argv", "-e", "set f to POSIX file (item 1 of argv)",
                  "-e", "tell application \"Finder\" to delete f", "-e", "end run", full});
#else
    return start({"gio", "trash", "--", full});
#endif
}

bool setWallpaper(const qv::Image& img) {
    // two alternating names: desktops ignore a wallpaper whose path did not change
    std::string dir = dataDir(), file = dir + "wallpaper-a.png", other = dir + "wallpaper-b.png";
    if (dir.empty()) return false;
    if (SDL_GetPathInfo(file.c_str(), nullptr)) std::swap(file, other);
    if (!writePng(img, file)) return false;
    SDL_RemovePath(other.c_str());
#ifdef __APPLE__
    return start({"osascript", "-e", "on run argv", "-e",
                  "tell application \"System Events\" to set picture of every desktop to (item 1 of argv)",
                  "-e", "end run", file.c_str()});
#else
    std::string uri = "file://";
    for (unsigned char c : file) {
        if (SDL_isalnum(c) || c == '/' || c == '.' || c == '-' || c == '_') uri += char(c);
        else { char hex[4]; SDL_snprintf(hex, sizeof hex, "%%%02X", c); uri += hex; }
    }
    const char* desktop = SDL_getenv("XDG_CURRENT_DESKTOP");
    if (desktop && SDL_strstr(desktop, "KDE")) return start({"plasma-apply-wallpaperimage", file.c_str()});
    const char* schema = "org.gnome.desktop.background";
    bool ok = start({"gsettings", "set", schema, "picture-uri", uri.c_str()});
    start({"gsettings", "set", schema, "picture-uri-dark", uri.c_str()});
    start({"gsettings", "set", schema, "picture-options", "zoom"});
    return ok;
#endif
}

Print print(void*, const qv::Image& img, const std::string& title) {
    std::string dir = dataDir(), file = dir + "print.png";
    if (dir.empty() || !writePng(img, file)) return Print::Failed;
    // CUPS, default printer
    bool ok = start({"lp", "-t", title.c_str(), "-o", "fit-to-page", "--", file.c_str()});
    SDL_RemovePath(file.c_str());
    return ok ? Print::Done : Print::Failed;
}
} // namespace shell
#endif
