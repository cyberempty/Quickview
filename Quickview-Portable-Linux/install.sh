#!/bin/sh
# Installs Quickview for the current user. "sh install.sh --remove" uninstalls it.
set -e
cd "$(dirname "$0")"
BIN="$HOME/.local/bin"
DATA="${XDG_DATA_HOME:-$HOME/.local/share}"
APPS="$DATA/applications"
# the file name matches the application id, so the desktop shows the icon on the open window too
DESKTOP="$APPS/io.github.quickview.desktop"
ICON="$DATA/quickview/quickview.png"
# files of the previous installer
rm -f "$APPS/quickview.desktop" "$DATA/icons/hicolor/512x512/apps/quickview.png"
if [ "$1" = --remove ]; then
    rm -f "$BIN/quickview" "$DESKTOP" "$ICON"
    echo "Quickview removed."
    exit 0
fi
mkdir -p "$BIN" "$APPS" "$(dirname "$ICON")"
cp Quickview "$BIN/quickview"
chmod +x "$BIN/quickview"
cp quickview.png "$ICON"
cat > "$DESKTOP" <<EOF
[Desktop Entry]
Type=Application
Name=Quickview
Comment=View images, audio and video
Exec="$BIN/quickview" %f
Icon=$ICON
StartupWMClass=io.github.quickview
Terminal=false
Categories=Graphics;AudioVideo;Viewer;
MimeType=image/jpeg;image/png;image/gif;image/bmp;image/webp;image/tiff;video/mp4;video/webm;video/x-matroska;video/quicktime;video/x-msvideo;audio/mpeg;audio/flac;audio/ogg;audio/x-wav;audio/mp4;
EOF
update-desktop-database "$APPS" 2>/dev/null || true
echo "Quickview installed. You can find it in the application menu."
