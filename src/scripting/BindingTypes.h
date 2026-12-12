#pragma once
// One service implementation serves both the editor's QuickJS values and
// compiled C++ values. The player target does not include QuickJS headers.
#ifdef JUDAS_COMPILED_OBJECTS
#include "compiled/BindingAdapter.h"
#else
#include "quickjs.h"
inline JSValue ParseBindingJson(JSContext *ctx, const char *text, size_t length, const char *name) {
    return JS_ParseJSON(ctx,text,length,name);
}
#endif
