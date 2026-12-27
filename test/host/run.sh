#!/bin/sh
# The whole background process on the PC, with a stub for the display: TG=<tinkerglass checkout> OUT=<folder> sh test/host/run.sh; PART=2: GPS off and the Antenna Guide, 3: the trial of the column, 4: other mods on the layer
set -e
cd "$(dirname "$0")/../.."
NDK=${NDK:-$HOME/android-ndk/android-ndk-r27d}
I="-I $TG/device/sdk -I $TG/device/runtime/common -I $TG/device/lib/ui"
CC="$(echo "$NDK"/toolchains/llvm/prebuilt/*/bin/clang) --target=x86_64-linux-android28 -static -O2 -Wall -Wextra -Wno-unused-parameter -DTG_HOST $I"
mkdir -p "$OUT/bin" "$OUT/vendor/tinkerglass/current"
cp -r assets "$OUT/"; cp test/host/go.sh "$OUT/"
cp "${SETTINGS:?the text file settings that tinkerglass makes of mod.json}" "$OUT/vendor/tinkerglass/current/settings"
$CC -o "$OUT/bin/pilotd" src/pilotd.c src/look.c src/tongue.c src/marks.c test/host/pane_stub.c test/host/head_stub.c test/host/place_stub.c src/dev/radio.c src/core/*.c "$TG/device/runtime/common/tgc.c" -lm
$CC -o "$OUT/bin/sender" test/host/sender.c src/core/osd.c -lm -ldl
W=$(cygpath -m "$OUT" | sed 's#^\(.\):#/mnt/host/\L\1#')
MSYS_NO_PATHCONV=1 wsl.exe -d docker-desktop -e sh "$W/go.sh" "$W" "${PART:-1}"
