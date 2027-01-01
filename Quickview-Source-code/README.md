# Quickview

A lightweight, portable viewer for **images, audio and video**, with a built-in photo editor.
Written in C++17 with SDL3 and FFmpeg.

## Contents of this package

| Folder | What is inside |
|---|---|
| `Quickview-Portable-Windows/` | `Quickview.exe`, ready to run (64-bit, no installation, no extra DLLs) |
| `Quickview-Portable-Linux/` | `Quickview` (64-bit Intel/AMD) and `install.sh` |
| `Quickview-Portable-macOS/` | How to build `Quickview.app` on a Mac (no ready-made app is included) |
| `Source code/` | The complete source, build scripts and tests |

**Test status:** the Linux version was run and tested. The Windows program was compiled from Linux
and has not been run by its builder. The macOS version has never been compiled or run.

## Running Quickview

### Windows (10 or 11)
Double-click `Quickview-Portable-Windows/Quickview.exe`. To open files with it by default, use "Open with" and choose it.
Windows may warn about an unknown publisher because the program is not signed.

### Linux
Needs glibc 2.38 or newer (for example Ubuntu 24.04, Debian 13, Fedora 39 or later), X11 or Wayland.

    cd Quickview-Portable-Linux
    sh install.sh            # installs for your user and adds Quickview to the application menu
    sh install.sh --remove   # uninstalls

Or run it without installing: `chmod +x Quickview && ./Quickview`.

### macOS
On the Mac, install the tools once:

    xcode-select --install
    brew install cmake meson ninja pkg-config nasm

Then double-click `Quickview-Portable-macOS/build-macos.command`, or run `sh "Source code/build-macos.sh"`.
The app is created in `Source code/build-macos/Quickview.app`; drag it to Applications.
The build needs an internet connection and can take several minutes. It produces an app for the
processor of that Mac (Apple Silicon or Intel), signed only for local use.

## Features

### Images
- Opens JPG, PNG, BMP, GIF (animated too), WebP, TIFF, ICO, CUR
- Zoom up to 500%, fit, actual size, full screen, previous/next file, drag to pan
- Edit: crop (free or fixed ratios), resize, rotate by 90, 180 or any angle (-360 to 360), flip
- While cropping, right button + drag moves the photo under the frame
- Drawing: pen, highlighter, eraser, 30 colors, thickness, lines and arrows
- Undo and redo; save over the original or as a copy
- Saves PNG, JPEG, WebP, TIFF, BMP, ICO (up to 256x256)

### Audio and video
- Video: MP4, M4V, MKV, WebM, AVI, MOV, WMV, FLV, MPG, MPEG, TS, M2TS, MTS, 3GP, OGV, VOB
- Audio: MP3, WAV, FLAC, OGG, OGA, Opus, M4A, AAC, WMA, AIFF, AC3, MKA, AMR (cover, title, artist)
- Files open paused
- Play/pause: the button at the bottom left, or Space. A single click on the video does nothing
- Full screen: double-click the video, or the button at the bottom right
- Progress bar, volume, mute, previous/next file
- Click the total time to switch between total time and time left

## File menu

| Action | Windows | Linux | macOS |
|---|---|---|---|
| Print | System print dialog | Default printer (CUPS `lp`), after confirmation | Same as Linux |
| Copy picture | Yes | Yes (paste while Quickview is still open) | Yes |
| Copy file path | Yes | Yes | Yes |
| Set as wallpaper | Yes | GNOME and KDE Plasma | Yes (asks for permission) |
| Delete | Recycle Bin | Trash (needs `gio`) | Trash, through Finder (asks for permission) |

## Keyboard shortcuts
On macOS use Cmd instead of Ctrl.

| Keys | Action |
|---|---|
| Ctrl+O | Open a file |
| Ctrl+S / Ctrl+Shift+S | Save menu / Save as |
| Ctrl+Z / Ctrl+Y | Undo / Redo |
| Ctrl+P / Ctrl+C | Print / Copy picture |
| Left / Right | Images: previous/next. Audio and video: back/forward 5 s (Shift: 30 s) |
| Page Up / Page Down | Previous / next file |
| Space | Play or pause |
| Up / Down, M | Volume, mute |
| + / -, F, 1 | Zoom in/out, fit (video: full screen), actual size |
| F11, Esc | Full screen, leave |
| E, D, I | Edit, draw, information |
| R, Shift+R, H, V | Rotate right/left, flip horizontally/vertically |
| Enter | Apply the edit |
| Delete | Move the file to the bin |

## Limits
- No subtitles, no audio track selection, no playlists
- Video is decoded by the processor only: heavy 4K files may stutter on slower computers
- Does not save GIF. Animated WebP and JPEG-compressed TIFF do not open
- Saving an image drops its metadata (EXIF). Saving a JPEG recompresses it
- Images up to 120 megapixels. Very long animated GIFs show only the first frame
- Memory depends on the file: large photos and high-resolution videos need more

## Building from source
Everything below is run inside `Source code/`. The scripts download SDL3, libwebp, libtiff, zlib,
stb, FFmpeg and dav1d.

**Linux** (Ubuntu packages):

    sudo apt install build-essential cmake meson ninja-build pkg-config nasm git libx11-dev libxext-dev \
      libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev libwayland-dev \
      libxkbcommon-dev wayland-protocols libegl1-mesa-dev libasound2-dev libpulse-dev libpipewire-0.3-dev
    sh build-linux.sh

**macOS:** `sh build-macos.sh`

**Windows version, built from Linux** with mingw-w64:

    sh build-ffmpeg.sh windows
    export PKG_CONFIG_LIBDIR=$PWD/ff/win/lib/pkgconfig
    cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=mingw.cmake
    cmake --build build-win

**GitHub Actions:** put the contents of `Source code/` at the root of a repository; the workflow in
`.github/workflows/build.yml` then builds the Linux program and the macOS app (Apple Silicon and Intel)
and offers them as downloads.

## Source layout

| File | Purpose |
|---|---|
| `src/main.cpp` | Window, interface, input |
| `src/media.cpp`, `media.h` | Audio and video playback |
| `src/image.cpp`, `image.h` | Image formats and editing |
| `src/shell.cpp`, `shell.h` | Print, clipboard, wallpaper, bin |
| `tests/test_image.cpp` | Image tests (`ctest`) |
| `res/` | Icon and Windows resources |

## Third-party libraries
The libraries Quickview uses are listed with their licenses in `THIRD_PARTY_LICENSES.txt`. Their
terms require that file to stay with the program when you share it. FFmpeg (LGPL 2.1) also requires
the source code and build scripts to remain available.

Note: another image viewer called "QuickView" already exists; consider a different name before
publishing.
