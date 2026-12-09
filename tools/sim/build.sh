#!/bin/sh
# Build and run the host screenshot tool. Needs managed_components/ (run idf.py build once).
set -e
cd "$(dirname "$0")"
root=../..
lvgl=$root/managed_components/lvgl__lvgl
mkdir -p build/obj
flags="-O1 -w -DLV_CONF_INCLUDE_SIMPLE -I. -I$lvgl -I$root/main"
find "$lvgl/src" -name '*.c' | while read -r src; do
    obj=build/obj/$(echo "$src" | sed "s|$lvgl/||; s|/|_|g; s|\.c$|.o|")
    [ "$obj" -nt "$src" ] || echo "$src $obj"
done | xargs -n 2 -P 8 sh -c "cc $flags -c \"\$0\" -o \"\$1\""
cc $flags sim.c $root/main/ui.c $root/main/timekeeper.c $root/main/fonts/*.c build/obj/*.o -lm -o build/sim
build/sim build/screens.ppm
if command -v sips >/dev/null; then
    sips -s format png build/screens.ppm --out build/screens.png >/dev/null && echo "wrote build/screens.png"
fi
