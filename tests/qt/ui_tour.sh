#!/bin/bash
# Screenshots of every corruption window (the app's SNES9X_UI_TOUR), with no screen.
#
#   tests/qt/ui_tour.sh <out dir> [rom] [--dark] [--scale N]
#
# Uses a scratch config (muted, never the real library) and a copy of the ROM, because the
# game's .srm is written next to it. --dark forces the Fusion dark palette (offscreen has no
# colour scheme to follow). --scale sets QT_SCALE_FACTOR. Pictures land in <out dir>.
#
# Offscreen draws Fusion (what Linux and Windows get). For the real Mac look:
#   TOUR_PLATFORM=cocoa SNES9X_COLOR_SCHEME=light|dark tests/qt/ui_tour.sh <out dir>
# which shows the windows on screen for about 30 seconds (muted).
# TOUR_LIBRARY=<dir> tours with a COPY of that library (its recipes, maps and names), to see
# the windows with real data; the copy is made in the scratch folder, the original is never used.
# The tour is three parts, played side by side (each its own app, config and library):
# TOUR_PARTS=3 plays only the third (characters, functions, Surprise Me), "2 3" two of them.
set -u
here="$(cd "$(dirname "$0")/../.." && pwd)"
out=""; rom=""; dark=""; scale=1
while [ $# -gt 0 ]; do
    case "$1" in
        --dark) dark="--dark" ;;
        --scale) shift; scale="$1" ;;
        *) if [ -z "$out" ]; then out="$1"; else rom="$1"; fi ;;
    esac
    shift
done
[ -n "$out" ] || { echo "usage: $0 <out dir> [rom] [--dark] [--scale N]"; exit 2; }
[ -n "$rom" ] || rom="$HOME/Library/Application Support/OpenEmu/Game Library/roms/Super Nintendo (SNES)/Final Fantasy 6 T-Edition.sfc"
app="${TOUR_APP:-$here/build/qt/snes9x-qt}"
[ -x "$app" ] || { echo "build the app first: ./build-mac.sh qt"; exit 2; }

mkdir -p "$out"
out="$(cd "$out" && pwd)"
parts="${TOUR_PARTS:-1 2 3}"
rm -f "$out"/done? "$out"/audit*.txt "$out"/flows.txt

play() { # a part, start to end; its scratch folder goes when it finished
    local part=$1 scratch copy backend="" backend_pid="" pid
    scratch="$(mktemp -d "${TMPDIR:-/tmp}/snes9x-tour.XXXXXX")"
    mkdir -p "$scratch/config/snes9x" "$scratch/library" "$scratch/rom"
    if [ -n "${TOUR_LIBRARY:-}" ]; then
        rsync -a --exclude roms --exclude .git --exclude .stfolder "$TOUR_LIBRARY/" "$scratch/library/" ||
            { echo "couldn't copy $TOUR_LIBRARY"; return 2; }
    fi
    # QSettings writes a group named General as [%General]; a plain [General] is ignored.
    cat > "$scratch/config/snes9x/snes9x-qt.conf" <<EOF
[%General]
PauseEmulationWhenUnfocused=false

[Sound]
Mute=true

[Corruption]
LibraryRoot=$scratch/library
PanelVisible=true
EOF
    cp "$rom" "$scratch/rom/"
    copy="$scratch/rom/$(basename "$rom")"
    if [ "$part" = 2 ]; then
        # Viewers (#54): a backend on a free port, whose viewers say these as soon as the app connects.
        python3 "$here/tools/viewers_backend.py" --port 0 --say "mod Mo: !corrupt on" --say "Ann: !chaos 35" \
            --say "mod Bo: !rule 1 off" --say "Cy: !normal" < /dev/null > "$out/viewers.txt" 2>&1 &
        backend_pid=$!
        for _ in $(seq 20); do grep -q "ws://" "$out/viewers.txt" 2>/dev/null && break; sleep 0.1; done
        backend="$(sed -n 's/^Waiting for the app at //p' "$out/viewers.txt")"
    fi
    SNES9X_UI_TOUR="$out" SNES9X_UI_TOUR_PART="$part" SNES9X_UI_TOUR_BACKEND="$backend" XDG_CONFIG_HOME="$scratch/config" \
        QT_QPA_PLATFORM="${TOUR_PLATFORM:-offscreen}" QT_SCALE_FACTOR="$scale" "$app" $dark "$copy" > "$scratch/log.txt" 2>&1 &
    pid=$!
    for _ in $(seq 400); do # 200 s: a part waits half a second a step; the third also for searches in the running game
        [ -f "$out/done$part" ] && break
        kill -0 $pid 2>/dev/null || break
        sleep 0.5
    done
    kill -KILL $pid $backend_pid 2>/dev/null
    wait $pid 2>/dev/null
    if [ -f "$out/done$part" ]; then
        [ -z "${TOUR_LOG:-}" ] || cp "$scratch/log.txt" "$TOUR_LOG$part"
        rm -rf "$scratch"
    else
        echo "part $part did not finish; log: $scratch/log.txt"
        tail -20 "$scratch/log.txt"
        return 1
    fi
}

pids=""; failed=0
for part in $parts; do play "$part" & pids="$pids $!"; done
for pid in $pids; do wait "$pid" || failed=1; done
[ $failed = 0 ] || exit 1
echo "tour: $(ls "$out"/*.png | wc -l | tr -d ' ') pictures in $out"
