#!/bin/sh
# Remove the userland scroll daemon.  The kernel lease expires in one second
# and the original HID wheel path returns; the root fallback curve daemon is
# left alone.
set -eu

if [ "$(id -u)" -ne 0 ]; then
    echo "run as root (sudo sh uninstall.sh)" >&2
    exit 1
fi

TARGET_UID="${SUDO_UID:-}"
if [ -z "$TARGET_UID" ] || [ "$TARGET_UID" = "0" ]; then
    TARGET_UID=$(stat -f %u /dev/console 2>/dev/null || true)
fi
if [ -n "$TARGET_UID" ] && [ "$TARGET_UID" != "0" ]; then
    launchctl bootout "gui/$TARGET_UID/com.tb710fu.pogo-scroll-agent" 2>/dev/null || true
fi
rm -f /Library/LaunchAgents/com.tb710fu.pogo-scroll-agent.plist
rm -rf "/Applications/TB710FU Pogo Scroll.app"
echo "Removed the userland scroll agent and app."
echo "Kept /Library/Application Support/TB710FU/pogo-scroll.conf; remove it"
echo "manually if it is no longer wanted."
