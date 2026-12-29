// Build twice. This is a transport fixture, not a second session implementation.
// A native counter moves only for the expected input. The WebAssembly client
// must observe the corresponding replies in order across three connections.
#include "NetworkTransport.h"
#include <cstdio>
#include <string>

using Event = NetworkTransport::Event;
static NetworkTransport transport;
static std::string error;
static const std::string Right = R"({"t":"input","sequence":1,"values":{"move":1}})";
static const std::string Left = R"({"t":"input","sequence":1,"values":{"move":-1}})";
static const std::string Forged = R"({"t":"snapshot","x":99})";
static const std::string Full(65536, '\0');

#ifdef __EMSCRIPTEN__
#include <emscripten.h>

static int port, roundNumber, messages;
static bool badServer;

static void check(bool result, const char* label) {
    if (!result) {
        std::printf("FAIL %s (%s)\n", label, error.c_str());
        emscripten_force_exit(1);
    }
}

static void start() {
    transport.Stop();
    check(transport.Connect("127.0.0.1", port, {}, error), "start client");
    check(!transport.Connect("127.0.0.1", port, {}, error), "duplicate join");
    messages = 0;
}

static void tick() {
    transport.Poll(emscripten_get_now() / 1000);
    for (const auto& event : transport.Events()) {
        check(event.peer == 1, "client peer");
        if (badServer) {
            if (event.type == Event::Connected) continue;
            check(event.type == Event::Disconnected && transport.GetStats().rejected == 1,
                  "reject invalid inbound WebSocket data");
            emscripten_cancel_main_loop();
            std::puts("PASS inbound rejected");
            return;
        }
        if (event.type == Event::Connected) {
            check(!transport.Send(1, "", false, error), "reject empty");
            check(!transport.Send(1, Full + "x", false, error), "reject oversized");
            if (roundNumber == 1) {
                check(transport.Send(1, Forged, false, error), "test host refusal");
            } else {
                check(transport.Send(1, Left, true, error) &&
                      transport.Send(1, Right, true, error), "replace input");
                check(transport.GetStats().dropped == 1, "coalesce");
                for (int i = 0; i < 3; ++i)
                    check(transport.Send(1, Full, false, error), "full size");
                check(!transport.Send(1, Full, false, error) &&
                      transport.GetStats().backpressure == 1, "queue limit");
            }
        } else if (event.type == Event::Message) {
            check(roundNumber != 1, "no response to forged state");
            const auto expected = roundNumber == 0 ? R"({"x":1})" : R"({"x":2})";
            check(event.data == (messages == 0 ? expected : Full), "ordered host data");
            if (++messages == 4) {
                std::printf("PASS host returned %s and three full binary frames\n", expected);
                transport.Disconnect(1, "done");
            }
        } else if (event.type == Event::Disconnected) {
            check(messages == (roundNumber == 1 ? 0 : 4), "unexpected disconnect");
            check(transport.PendingBytes(1) == 0, "queue cleared");
            if (++roundNumber == 3) {
                transport.Stop();
                emscripten_cancel_main_loop();
                std::puts("PASS browser reconnect");
            } else {
                start();
            }
            return;
        } else check(false, "transport error");
    }
}

int main() {
    port = MAIN_THREAD_EM_ASM_INT({return Number(new URLSearchParams(location.search).get("port"));});
    check(!transport.Listen("127.0.0.1", port, {}, error), "no browser host");
    check(!transport.Connect("192.0.2.1", port, {}, error), "no remote endpoint");
    if (MAIN_THREAD_EM_ASM_INT({return new URLSearchParams(location.search).has("deny");})) {
        check(!transport.Connect("127.0.0.1", port, {}, error), "fail closed");
        std::puts("PASS join disabled");
        return 0;
    }
    badServer = MAIN_THREAD_EM_ASM_INT({return new URLSearchParams(location.search).has("badServer");});
    start();
    emscripten_set_main_loop(tick, 100, 0);
}
#else
#include <chrono>
#include <thread>

int main() {
    if (!transport.Listen("127.0.0.1", 0, {}, error)) return 1;
    std::printf("%u\n", unsigned(transport.BoundPort()));
    std::fflush(stdout);
    int x = 0, rejected = 0;
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
        if (elapsed.count() > 60) return 2;
        transport.Poll(elapsed.count());
        for (const auto& event : transport.Events()) {
            if (event.type == Event::Error) return 3;
            if (event.type != Event::Message) continue;
            if (event.data == Forged) {
                ++rejected;
                transport.Disconnect(event.peer, "host owns state");
                continue;
            }
            if (event.data != Right && event.data != Full) return 4;
            const auto reply = event.data == Full ? Full :
                "{\"x\":" + std::to_string(++x) + "}";
            if (!transport.Send(event.peer, reply, false, error)) return 5;
        }
        if (x == 2 && rejected == 1 && transport.GetStats().framesSent == 8 &&
            transport.GetStats().disconnections == transport.GetStats().connections) {
            std::puts("PASS native movement, forged state refused, all peers disconnected");
            return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
#endif
