# stb_image

Judas vendors Sean Barrett and contributors' [stb_image v2.30](https://github.com/nothings/stb/blob/master/stb_image.h).
The original Judas import at `932d407a0a108109ccc70853a96cc19f83fec364`
has SHA-256 `594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3`.
The original licence text remains in the header and [runtime notices](RUNTIME_NOTICES.txt).

The local HDR decoder patch replaces the jump into a nested flat RGBE loop
with one linear pass and rejects truncated flat input. The Linux GCC 15.2
release build skipped every second output scanline on that path. Keep the
flat versus RLE bake regression when refreshing the header.
