#!/bin/sh
# Renders Bean mode's demo with the firmware's renderer into dist/bean.mp4 (with
# Bean's reply as its sound) and dist/bean.gif.
# Needs cc and ffmpeg. Usage: tools/bean_preview/build.sh [seconds]
set -eu
cd "$(dirname "$0")/../.."
out=tools/bean_preview/build
rm -rf "$out"
mkdir -p "$out/frames" dist
cc -std=c11 -O2 -Wall -Wextra -Werror -Imain tools/bean_preview/bean_preview.c main/bean.c main/bean_voice.c main/bean_voice_christmas.c -lm -o "$out/bean_preview"
"$out/bean_preview" "$out/frames" "${1:-15}"
ffmpeg -loglevel error -y -framerate 30 -i "$out/frames/f%04d.ppm" \
    -f s16le -ar 16000 -ac 1 -i "$out/frames/voice.s16" \
    -vf "scale=932:932:flags=lanczos" -c:v libx264 -pix_fmt yuv420p -crf 16 \
    -c:a aac -b:a 96k -shortest dist/bean.mp4
ffmpeg -loglevel error -y -framerate 30 -i "$out/frames/f%04d.ppm" \
    -vf "fps=25,split[a][b];[a]palettegen=max_colors=128[p];[b][p]paletteuse=dither=bayer:bayer_scale=3" dist/bean.gif
ls -lh dist/bean.mp4 dist/bean.gif
