#pragma once
#include "NativeI32.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string_view>
#include <vector>

namespace JudasNativeI32 {
// All arithmetic accepted by the emitter is integral. Bail before a value
// outside int32 could wrap or reach an unchecked index. The JS wrapper
// retries against the original arrays if a guard fails.
struct Retry {};
inline int32_t checked(double x) {
    if (!(x >= INT32_MIN && x <= INT32_MAX)) throw Retry{};
    return static_cast<int32_t>(x);
}
struct View {
    uint8_t* data{};
    std::vector<int32_t> values;
    bool dirty=false;
    double size() const { return double(values.size()); }
    double get(double index) const {
        if (!(index >= 0 && index < size())) throw Retry{};
        return values[size_t(index)];
    }
    void set(double index, double value) {
        if (!(index >= 0 && index < size())) throw Retry{};
        values[size_t(index)]=checked(value);
        dirty=true;
    }
};

template<size_t N, class Kernel>
JSValue run(JSContext* ctx, int argc, JSValueConst* argv, std::string_view source, Kernel kernel) {
    if (argc != int(N)+1 || !JS_IsString(argv[0])) return JS_UNDEFINED;
    size_t length=0;
    const char* text=JS_ToCStringLen(ctx,&length,argv[0]);
    if (!text) return JS_EXCEPTION;
    const bool match=std::string_view(text,length)==source;
    JS_FreeCString(ctx,text);
    if (!match) return JS_UNDEFINED;
    try {
        std::array<View,N> views;
        std::array<void*,N> buffers{};
        for (size_t i=0;i<N;++i) {
            const auto value=argv[i+1];
            if (JS_GetTypedArrayType(value)!=JS_TYPED_ARRAY_INT32) return JS_UNDEFINED;
            size_t offset=0, bytes=0, stride=0, capacity=0;
            auto buffer=JS_GetTypedArrayBuffer(ctx,value,&offset,&bytes,&stride);
            if (JS_IsException(buffer)) return JS_EXCEPTION;
            const bool ordinary=JS_IsArrayBuffer(buffer) && JS_IsImmutableArrayBuffer(buffer)==0;
            buffers[i]=JS_VALUE_GET_PTR(buffer);
            auto* data=ordinary ? JS_GetArrayBuffer(ctx,&capacity,buffer) : nullptr;
            JS_FreeValue(ctx,buffer);
            if (!ordinary) return JS_UNDEFINED;
            if (!data && JS_HasException(ctx)) return JS_EXCEPTION;
            if (stride!=4 || bytes%4 || bytes>262144 || offset>capacity || bytes>capacity-offset)
                return JS_UNDEFINED;
            for (size_t j=0;j<i;++j)
                if (buffers[j]==buffers[i]) return JS_UNDEFINED;
            // Arguments root their backing stores. Never call into user JS
            // while borrowing the data, even when committing outputs.
            auto& view=views[i];
            view.values.resize(bytes/4);
            if (bytes) {
                if (!data) return JS_UNDEFINED;
                view.data=data+offset;
                std::memcpy(view.values.data(),view.data,bytes);
            }
        }
        const auto result=checked(kernel(views));
        for (auto& v:views)
            if (v.dirty) std::memcpy(v.data,v.values.data(),v.values.size()*4);
        if (std::getenv("JUDAS_TRACE_NATIVE_JS"))
            std::fprintf(stderr,"JudasJS native i32 executed, result=%d\n",int(result));
        return JS_NewInt32(ctx,result);
    } catch (const Retry&) {
        return JS_UNDEFINED;
    } catch (const std::bad_alloc&) {
        return JS_ThrowOutOfMemory(ctx);
    }
}
}
