# Quickview

Lightweight, portable image viewer. MIT license (see LICENSE).

## Features
- Opens JPG, PNG, BMP, GIF (animated too), WebP, TIFF, ICO
- Zoom, fit, 1:1, fullscreen, previous/next image, drag to pan
- Crop (free or with aspect ratios), resize, rotate, flip
- Drawing: pen, highlighter, eraser, 30 colors, thickness, lines and arrows (inside Edit, D key)
- Rotation by 90°, 180° or any angle (-360°..360°, double-click 180°; mouse wheel over the ruler
  or arrow keys for half a degree, Shift+arrows for 10°, click a number for that exact angle).
  The photo stays whole; "Trim empty corners" is optional. Empty corners are transparent in PNG
  and white in JPEG
- While cropping, right button + drag moves the photo under the frame
- Zoom up to 500%
- "Cancel" while editing discards all unsaved changes (after confirmation)
- Undo and redo; save over the original or as a copy
- Saves PNG, JPEG, WebP, TIFF, BMP, ICO (up to 256x256)

## Menu (Windows only, except copying the path)
Print (Ctrl+P), copy to clipboard (Ctrl+C), copy file path, set as wallpaper
(keeps a copy in %LOCALAPPDATA%\\Quickview), move to the Recycle Bin (Del).

## Shortcuts
Ctrl+O open, Ctrl+S save menu, Ctrl+Shift+S save as, Ctrl+Z undo, Ctrl+Y redo, arrows change image,
+ and - zoom, F fit, 1 actual size, F11 or double-click fullscreen, E edit, I information,
R rotate, H and V flip, Enter apply, Esc leave.

## Limits
- Does not save GIF. Animated WebP and JPEG-compressed TIFF do not open.
- Saving drops metadata (EXIF). Saving a JPEG recompresses it.
- Images up to 120 megapixels.
- Memory: stays around 150 MB with photos up to about 24 megapixels; beyond that it grows with size
  (4 bytes per pixel). The undo history lives in temporary files deleted on exit.
- Very long animated GIFs (over about 96 MB decoded) show only the first frame.

## Building
You need CMake 3.24+, Git and a C++17 compiler. CMake downloads the libraries.

    cmake -S . -B build
    cmake --build build --config MinSizeRel
    ctest --test-dir build -C MinSizeRel

From Linux for Windows, with mingw-w64:

    cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=mingw.cmake
    cmake --build build-win
