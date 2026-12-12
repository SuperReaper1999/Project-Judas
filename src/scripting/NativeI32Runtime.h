#pragma once
#include "NativeI32.h"
#include <array>
#include <cmath>
#include <type_traits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string_view>
#include <vector>

namespace JudasNativeI32 {
// Integer kernels reject overflow. Bail before a value
// outside int32 could wrap or reach an unchecked index. The JS wrapper
// retries against the original arrays if a guard fails.
struct Retry {};
inline int32_t checked(double x) {
    if (!(x >= INT32_MIN && x <= INT32_MAX)) throw Retry{};
    return static_cast<int32_t>(x);
}
inline double finiteValue(double x) {
    if (!std::isfinite(x)) throw Retry{};
    return x;
}
template<class T> struct View {
    uint8_t* data{};
    std::vector<T> values;
    bool dirty=false;
    double size() const { return double(values.size()); }
    double get(double index) const {
        if (!(index >= 0 && index < size()) || double(size_t(index)) != index) throw Retry{};
        return finiteValue(values[size_t(index)]);
    }
    void set(double index, double value) {
        if (!(index >= 0 && index < size()) || double(size_t(index)) != index) throw Retry{};
        if constexpr (std::is_same_v<T,double>) values[size_t(index)]=finiteValue(value);
        else values[size_t(index)]=checked(value);
        dirty=true;
    }
};

template<size_t N, class T=int32_t, class Kernel>
JSValue run(JSContext* ctx, int argc, JSValueConst* argv, std::string_view source, Kernel kernel) {
    if (argc != int(N)+1 || !JS_IsString(argv[0])) return JS_UNDEFINED;
    size_t length=0;
    const char* text=JS_ToCStringLen(ctx,&length,argv[0]);
    if (!text) return JS_EXCEPTION;
    const bool match=std::string_view(text,length)==source;
    JS_FreeCString(ctx,text);
    if (!match) return JS_UNDEFINED;
    try {
        constexpr bool fp=std::is_same_v<T,double>;
        constexpr size_t width=sizeof(T);
        std::array<View<T>,N> views;
        std::array<void*,N> buffers{};
        for (size_t i=0;i<N;++i) {
            const auto value=argv[i+1];
            if (JS_GetTypedArrayType(value)!=(fp ? JS_TYPED_ARRAY_FLOAT64 : JS_TYPED_ARRAY_INT32)) return JS_UNDEFINED;
            size_t offset=0, bytes=0, stride=0, capacity=0;
            auto buffer=JS_GetTypedArrayBuffer(ctx,value,&offset,&bytes,&stride);
            if (JS_IsException(buffer)) return JS_EXCEPTION;
            const bool ordinary=JS_IsArrayBuffer(buffer) && JS_IsImmutableArrayBuffer(buffer)==0;
            buffers[i]=JS_VALUE_GET_PTR(buffer);
            auto* data=ordinary ? JS_GetArrayBuffer(ctx,&capacity,buffer) : nullptr;
            JS_FreeValue(ctx,buffer);
            if (!ordinary) return JS_UNDEFINED;
            if (!data && JS_HasException(ctx)) return JS_EXCEPTION;
            if (stride!=width || bytes%width || bytes>262144 || offset>capacity || bytes>capacity-offset)
                return JS_UNDEFINED;
            for (size_t j=0;j<i;++j)
                if (buffers[j]==buffers[i]) return JS_UNDEFINED;
            // Arguments root their backing stores. Never call into user JS
            // while borrowing the data, even when committing outputs.
            auto& view=views[i];
            view.values.resize(bytes/width);
            if (bytes) {
                if (!data) return JS_UNDEFINED;
                view.data=data+offset;
                std::memcpy(view.values.data(),view.data,bytes);
            }
        }
        const double value=kernel(views);
        const double result=fp ? finiteValue(value) : double(checked(value));
        for (auto& v:views)
            if (v.dirty) std::memcpy(v.data,v.values.data(),v.values.size()*width);
        if (std::getenv("JUDAS_TRACE_NATIVE_JS"))
            std::fprintf(stderr,"JudasJS native %s executed, result=%.17g\n",fp?"f64":"i32",result);
        return fp ? JS_NewFloat64(ctx,result) : JS_NewInt32(ctx,int32_t(result));
    } catch (const Retry&) {
        return JS_UNDEFINED;
    } catch (const std::bad_alloc&) {
        return JS_ThrowOutOfMemory(ctx);
    }
}
}
