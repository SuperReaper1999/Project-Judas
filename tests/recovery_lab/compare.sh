#!/bin/bash
# Render synchronized fixed-step captures at their simulation rate.
set -euo pipefail
cd "$1"
inputs=()
for variant in normal moderate weak; do
    inputs+=(-framerate 20 -i "$variant/frame%d.png")
done
font=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf
ffmpeg -v error "${inputs[@]}" -filter_complex "
[0:v]crop=640:540:160:0[a];
[1:v]crop=640:540:160:0[b];
[2:v]crop=640:540:160:0[c];
[a][b][c]hstack=inputs=3,pad=1920:610:0:70:0x111923,
drawtext=fontfile=$font:text='Full strength':x=32:y=18:fontsize=30:fontcolor=0x68e6cb,
drawtext=fontfile=$font:text='One arm at 50 percent':x=672:y=18:fontsize=30:fontcolor=0xffda84,
drawtext=fontfile=$font:text='One arm at 8 percent':x=1312:y=18:fontsize=30:fontcolor=0xff9186" \
    -threads 3 -c:v libx264 -crf 16 -pix_fmt yuv420p -movflags +faststart comparison.mp4
