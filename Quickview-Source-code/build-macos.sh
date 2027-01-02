#!/bin/sh
# Builds Quickview.app for the Mac it runs on. Needs the Xcode command line tools and Homebrew:
#   xcode-select --install
#   brew install cmake meson ninja pkg-config nasm
set -e
cd "$(dirname "$0")"
sh build-ffmpeg.sh
PKG_CONFIG_LIBDIR="$PWD/ff/native/lib/pkgconfig" cmake -S . -B build-macos -DQUICKVIEW_STATIC_FFMPEG=ON
cmake --build build-macos -j"$(sysctl -n hw.ncpu)"
ctest --test-dir build-macos

APP=build-macos/Quickview.app
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp build-macos/Quickview "$APP/Contents/MacOS/"
cp THIRD_PARTY_LICENSES.txt "$APP/Contents/Resources/"
ICONS=build-macos/quickview.iconset
mkdir -p "$ICONS"
for s in 16 32 128 256 512; do
    sips -z $s $s res/quickview.png --out "$ICONS/icon_${s}x${s}.png" >/dev/null
    sips -z $((s * 2)) $((s * 2)) res/quickview.png --out "$ICONS/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$ICONS" -o "$APP/Contents/Resources/quickview.icns"
cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleName</key><string>Quickview</string>
  <key>CFBundleIdentifier</key><string>io.github.quickview</string>
  <key>CFBundleExecutable</key><string>Quickview</string>
  <key>CFBundleIconFile</key><string>quickview</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>1.0.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSAppleEventsUsageDescription</key><string>Quickview uses Finder to move files to the Trash and to set the wallpaper.</string>
  <key>CFBundleDocumentTypes</key><array><dict>
    <key>CFBundleTypeRole</key><string>Viewer</string>
    <key>LSItemContentTypes</key><array>
      <string>public.image</string><string>public.movie</string><string>public.audio</string>
    </array>
  </dict></array>
</dict></plist>
EOF
codesign --force --deep --sign - "$APP"
echo "Done: $APP"
