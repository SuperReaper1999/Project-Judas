#!/bin/bash
set -euo pipefail
cd "$1"
inputs=()
filters=
i=0
for variant in normal uphill downhill across; do
    inputs+=(-framerate 20 -i "$variant/frame%d.png")
    title="5 degrees / $variant"
    if [[ $variant == normal ]]; then title='Flat control'; fi
    filters+="[$i:v]pad=960:590:0:50:0x111923,drawtext=fontfile=/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf:text='$title':x=20:y=10:fontsize=26:fontcolor=0x68e6cb[v$i];"
    i=$((i+1))
done
ffmpeg -v error "${inputs[@]}" -filter_complex "${filters}[v0][v1][v2][v3]xstack=inputs=4:layout=0_0|960_0|0_590|960_590" \
    -threads 3 -c:v libx264 -crf 16 -pix_fmt yuv420p -movflags +faststart slopes.mp4
