// Quickview - MIT license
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
namespace shell {
bool available() { return false; }
bool copyImage(void*, const qv::Image&) { return false; }
bool recycle(void*, const std::string&) { return false; }
bool setWallpaper(const qv::Image&) { return false; }
Print print(void*, const qv::Image&, const std::string&) { return Print::Failed; }
} // namespace shell
#endif
