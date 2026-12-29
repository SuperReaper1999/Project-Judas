#!/usr/bin/env bash
# Run under tools/workspace_storage.py from the repository root.
set -euo pipefail
mkdir -p build
out=$(mktemp -d build/network-loopback.XXXXXXXX)
echo "Transport proof output: $out"
mkdir "$out/www"

# Retire only our own unchanged, unaliased executables after the test.
declare -A hashes
retire() {
    for binary in "${!hashes[@]}"; do
        if [[ -f $binary && ! -L $binary && $(stat -c %h "$binary") == 1 &&
              $(sha256sum "$binary") == "${hashes[$binary]}" ]]; then
            unlink "$binary"
        fi
    done
}
trap retire EXIT
sources=(-std=c++17 -O2 -pthread -Isrc tests/NetworkBrowserLoopback.cpp src/NetworkTransport.cpp)
g++ "${sources[@]}" -o "$out/host"
hashes["$out/host"]=$(sha256sum "$out/host")
# Like BrowserEntry.cpp, run the client on a worker without the page query.
em++ "${sources[@]}" -fexceptions -sALLOW_MEMORY_GROWTH=1 -sASYNCIFY=1 \
    -sPROXY_TO_PTHREAD=1 -sPTHREAD_POOL_SIZE=1 -sFORCE_FILESYSTEM=1 -lidbfs.js \
    "-sEXPORTED_RUNTIME_METHODS=['FS','IDBFS','addRunDependency','removeRunDependency','callMain']" \
    --shell-file platform/browser/shell.html -o "$out/www/index.html"
for file in "$out/www/index.js" "$out/www/index.wasm"; do
    hashes["$file"]=$(sha256sum "$file")
done
echo 'const JUDAS_GAME={saveIdentity:"a".repeat(64)};' > "$out/www/game-config.js"
touch "$out/www/game.data.js"
python3 -Bu tests/browser/network_loopback.py "$out/host" "$out/www" --chromium "${1:-/usr/bin/chromium}"
