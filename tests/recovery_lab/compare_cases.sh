#!/bin/bash
# Pass the blocked run directory, supine run directory and output filename.
set -euo pipefail
font=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf
ffmpeg -v error -framerate 20 -i "$1/blocked/frame%d.png" \
    -framerate 20 -i "$2/supine/frame%d.png" -filter_complex "
[0:v][1:v]hstack,pad=1920:610:0:70:0x111923,
drawtext=fontfile=$font:text='Low ceiling  /  1.16 m':x=32:y=18:fontsize=30:fontcolor=0xffbf79,
drawtext=fontfile=$font:text='Face up  /  clear overhead':x=992:y=18:fontsize=30:fontcolor=0x68e6cb" \
    -threads 3 -c:v libx264 -crf 16 -pix_fmt yuv420p -movflags +faststart "$3"
