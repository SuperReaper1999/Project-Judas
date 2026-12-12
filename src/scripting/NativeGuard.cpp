// GNU linker interposition for the Linux export player. Guard the actual
// library entry points, including calls outside the script scheduler.
#include "NativeFixed.h"
#include "quickjs.h"
namespace {
void guard() {
    if (JudasFixed::only() || std::getenv("JUDAS_FORBID_QUICKJS")) {
        std::fputs("Native-only violation: attempted QuickJS runtime creation\n", stderr);
        std::fflush(stderr);
        std::_Exit(86);
    }
}
}
extern "C" {
JSRuntime *__real_JS_NewRuntime();
JSRuntime *__real_JS_NewRuntime2(const JSMallocFunctions *, void *);
JSRuntime *__wrap_JS_NewRuntime() {
    guard();
    return __real_JS_NewRuntime();
}
JSRuntime *__wrap_JS_NewRuntime2(const JSMallocFunctions *f, void *opaque) {
    guard();
    return __real_JS_NewRuntime2(f, opaque);
}
}
