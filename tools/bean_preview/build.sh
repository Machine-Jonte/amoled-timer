#!/bin/sh
# Renders Bean mode with the firmware's renderer into dist/bean.mp4 and dist/bean.gif.
# Needs cc and ffmpeg. Usage: tools/bean_preview/build.sh [seconds]
set -eu
cd "$(dirname "$0")/../.."
out=tools/bean_preview/build
rm -rf "$out"
mkdir -p "$out/frames" dist
cc -std=c11 -O2 -Wall -Wextra -Werror -Imain tools/bean_preview/bean_preview.c main/bean.c -lm -o "$out/bean_preview"
"$out/bean_preview" "$out/frames" "${1:-15}"
ffmpeg -loglevel error -y -framerate 30 -i "$out/frames/f%04d.ppm" \
    -vf "scale=932:932:flags=lanczos" -c:v libx264 -pix_fmt yuv420p -crf 16 dist/bean.mp4
ffmpeg -loglevel error -y -framerate 30 -i "$out/frames/f%04d.ppm" \
    -vf "fps=25,split[a][b];[a]palettegen=max_colors=128[p];[b][p]paletteuse=dither=bayer:bayer_scale=3" dist/bean.gif
ls -lh dist/bean.mp4 dist/bean.gif
