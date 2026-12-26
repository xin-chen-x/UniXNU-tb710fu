#!/bin/sh
# Build and install the userland pixel-scroll daemon on the TB710FU tablet.
# Run as root on the tablet:  sudo sh build_and_install.sh
set -eu

if [ "$(id -u)" -ne 0 ]; then
    echo "run as root (sudo sh build_and_install.sh)" >&2
    exit 1
fi

SCRIPT_DIR=$(cd "$(dirname "$0")" && pwd)
REPO_ROOT=$(cd "$SCRIPT_DIR/../.." && pwd)
OUT_DIR=${1:-"$SCRIPT_DIR/out"}
APP="$OUT_DIR/TB710FU Pogo Scroll.app"
SDK=$(xcrun --sdk macosx --show-sdk-path)
APP_DEST="/Applications/TB710FU Pogo Scroll.app"
CONF_DIR="/Library/Application Support/TB710FU"
CONF_DEST="$CONF_DIR/pogo-scroll.conf"
AGENT_DEST="/Library/LaunchAgents/com.tb710fu.pogo-scroll-agent.plist"
LABEL="com.tb710fu.pogo-scroll-agent"
TARGET_UID="${SUDO_UID:-}"
if [ -z "$TARGET_UID" ] || [ "$TARGET_UID" = "0" ]; then
    TARGET_UID=$(stat -f %u /dev/console 2>/dev/null || true)
fi

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
clang -std=c11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -Wshadow -Wvla \
    -arch arm64 -mmacosx-version-min=26.0 -isysroot "$SDK" \
    -I "$REPO_ROOT/package/Tb710fuInput" -I "$SCRIPT_DIR" \
    "$SCRIPT_DIR/PogoScrollEngine.c" "$SCRIPT_DIR/PogoScrollCG.c" \
    "$SCRIPT_DIR/main.c" \
    -framework ApplicationServices -framework CoreFoundation \
    -o "$APP/Contents/MacOS/tb710fu-pogo-scroll"
cp "$SCRIPT_DIR/Info.plist" "$APP/Contents/Info.plist"
codesign --force --deep --sign - --identifier com.tb710fu.pogo-scroll "$APP"
codesign --verify --strict --verbose=2 "$APP"

if [ -n "$TARGET_UID" ] && [ "$TARGET_UID" != "0" ]; then
    launchctl bootout "gui/$TARGET_UID/$LABEL" 2>/dev/null || true
fi
rm -rf "$APP_DEST"
ditto "$APP" "$APP_DEST"
chown -R root:wheel "$APP_DEST"
mkdir -p "$CONF_DIR"
if [ ! -f "$CONF_DEST" ]; then
    install -m 644 -o root -g wheel "$SCRIPT_DIR/pogo-scroll.conf" "$CONF_DEST"
else
    echo "keeping existing $CONF_DEST"
fi
install -m 644 -o root -g wheel \
    "$SCRIPT_DIR/com.tb710fu.pogo-scroll-agent.plist" "$AGENT_DEST"
rm -f /tmp/tb710fu-pogo-scroll.log

if [ -n "$TARGET_UID" ] && [ "$TARGET_UID" != "0" ]; then
    if launchctl bootstrap "gui/$TARGET_UID" "$AGENT_DEST" 2>/tmp/tb710fu-pogo-bootstrap.err; then
        echo "LaunchAgent loaded for gui/$TARGET_UID"
    else
        echo "LaunchAgent installed but bootstrap failed:" >&2
        cat /tmp/tb710fu-pogo-bootstrap.err >&2 || true
        echo "It will load at next login." >&2
    fi
    rm -f /tmp/tb710fu-pogo-bootstrap.err
fi

echo
echo "Installed $APP_DEST"
echo "Config: $CONF_DEST"
echo "The root com.tb710fu.pogo-scroll daemon remains as the fallback curve."
echo
echo "Grant event posting for the app bundle once as the logged-in user:"
echo "  open -na '/Applications/TB710FU Pogo Scroll.app' --args --request-access"
echo "On macOS 27.0-27.2 / this 27.3 RC, add it under:"
echo "  Privacy & Security > Device Control and Data Access"
echo "On macOS 27.3 final, use System & App Protection Override -> Override"
echo "System Protections (not Choose Apps).  The LaunchAgent retries every"
echo "few seconds and will start scrolling once the grant is present."
