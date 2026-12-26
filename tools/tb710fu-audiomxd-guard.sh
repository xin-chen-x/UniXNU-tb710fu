#!/bin/bash
# Guard against macOS 27.3 audiomxd BTAudioRoutingRequest tight XPC retry loop
# (70% audiomxd + 49% configd = ~120% CPU) when no console user / audioaccessoryd
# is active (e.g. login screen or broken AudioAccessoryServices session).

set -u

spin_strikes=0

while true; do
    pid=$(pgrep -x audiomxd 2>/dev/null | head -n 1 || true)
    if [ -n "$pid" ]; then
        state=$(ps -o state= -p "$pid" 2>/dev/null | tr -d ' ' || true)
        cpu=$(ps -o %cpu= -p "$pid" 2>/dev/null | awk '{printf "%d", $1 + 0.5}' || echo 0)
        logged_in=0
        if scutil <<< "show State:/Users/ConsoleUser" 2>/dev/null | grep -q "kCGSessionLoginDoneKey : TRUE"; then
            logged_in=1
        fi

        if [ "$logged_in" -eq 0 ]; then
            spin_strikes=0
            case "$state" in
                T*) ;;
                *)
                    if [ "${cpu:-0}" -ge 25 ]; then
                        kill -STOP "$pid" 2>/dev/null || true
                    fi
                    ;;
            esac
        else
            case "$state" in
                T*)
                    kill -CONT "$pid" 2>/dev/null || true
                    spin_strikes=0
                    ;;
                *)
                    if [ "${cpu:-0}" -ge 45 ]; then
                        spin_strikes=$((spin_strikes + 1))
                        if [ "$spin_strikes" -ge 3 ]; then
                            # Break sustained XPC death-loop by restarting audiomxd cleanly
                            kill -TERM "$pid" 2>/dev/null || true
                            spin_strikes=0
                        fi
                    else
                        spin_strikes=0
                    fi
                    ;;
            esac
        fi
    else
        spin_strikes=0
    fi
    sleep 5
done
