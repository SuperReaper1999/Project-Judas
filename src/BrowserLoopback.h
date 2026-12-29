#pragma once

#include <emscripten/em_asm.h>
#include <emscripten/em_js.h>

// RunGame uses a pthread. Its location is the worker script, not the URL
// the operator opened. Read the page's opt-in synchronously for each join.
// Only the boolean crosses threads. The socket stays on its owning thread.
static bool JudasPageAllowsLoopback(int port) {
    return MAIN_THREAD_EM_ASM_INT({
        if (typeof window === "undefined" || window.location.protocol !== "http:" ||
            window.location.hostname !== "127.0.0.1") return 0;
        const allowed = new URLSearchParams(window.location.search).getAll("judasLoopback");
        return allowed.length === 1 && allowed[0] === String($0);
    }, port) != 0;
}

// Private to NetworkTransport.cpp. The browser owns message storage until Poll
// copies it. Never retain a Wasm heap view or call C++ from a late callback.
// One socket per transport, keyed by its live Impl address in this module.
EM_JS(int, JudasLoopbackOpen, (void* key, int port, int frameLimit, int queueLimit), {
    if (location.protocol !== "http:" || location.hostname !== "127.0.0.1") return 0;
    try {
        const ws = new WebSocket("ws://127.0.0.1:" + port + "/judas/v2");
        const sockets = Module["judasLoopbackSockets"] ||= new Map();
        const peer = {ws, frames: [], bytes: 0, invalid: false};
        sockets.set(key, peer);
        ws.binaryType = "arraybuffer";
        ws.onmessage = (event) => {
            const data = event.data;
            if (!(data instanceof ArrayBuffer) || data.byteLength <= 4 ||
                data.byteLength > frameLimit + 4 ||
                new DataView(data).getUint32(0) !== data.byteLength - 4 ||
                peer.frames.length >= 1024 || peer.bytes + data.byteLength > queueLimit) {
                peer.invalid = true;
                ws.onmessage = null;
                ws.close();
                return;
            }
            peer.bytes += data.byteLength;
            peer.frames.push(new Uint8Array(data));
        };
        return 1;
    } catch (error) {
        return 0;
    }
});

EM_JS(void, JudasLoopbackClose, (void* key), {
    const sockets = Module["judasLoopbackSockets"];
    const peer = sockets.get(key);
    sockets.delete(key);
    peer.ws.onmessage = null;
    peer.ws.close();
});

EM_JS(int, JudasLoopbackState, (void* key), {
    const p = Module["judasLoopbackSockets"].get(key);
    return p.invalid ? -1 : p.ws.readyState;
});

EM_JS(int, JudasLoopbackBuffered, (void* key), {
    return Module["judasLoopbackSockets"].get(key).ws.bufferedAmount;
});

EM_JS(int, JudasLoopbackSend, (void* key, const char* data, int size), {
    try {
        Module["judasLoopbackSockets"].get(key).ws.send(HEAPU8.slice(data, data + size));
        return 1;
    } catch (error) {
        return 0;
    }
});

EM_JS(int, JudasLoopbackNext, (void* key), {
    const p = Module["judasLoopbackSockets"].get(key);
    return p.frames.length ? p.frames[0].byteLength : 0;
});

EM_JS(void, JudasLoopbackRead, (void* key, char* data), {
    const p = Module["judasLoopbackSockets"].get(key);
    const frame = p.frames.shift();
    p.bytes -= frame.byteLength;
    HEAPU8.set(frame.subarray(4), data);
});
