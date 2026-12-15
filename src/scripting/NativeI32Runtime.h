#pragma once
#include <optional>
#include <array>
#include <cmath>
#include <type_traits>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <string_view>
#include <vector>

namespace JudasNativeI32 {
// Checked standalone numeric kernels stage their outputs until all reads,
// writes and the return value are valid. The project compiler uses its own
// Value ABI. This narrow data ABI also exercises the numeric emitter in tests.
struct Buffer {
    enum class Kind { Int32, Float64, Other };
    Kind kind;
    void *base;
    size_t capacity, offset, bytes;
    template<class T>
    static Buffer slice(T *data, size_t count, size_t start, size_t size) {
        constexpr auto type = std::is_same_v<T,int32_t> ? Kind::Int32 :
                              std::is_same_v<T,double> ? Kind::Float64 : Kind::Other;
        if (count > SIZE_MAX/sizeof(T) || start > count || size > count-start)
            return {Kind::Other,nullptr,0,0,0};
        return {type,data,count*sizeof(T),start*sizeof(T),size*sizeof(T)};
    }
    template<class T, size_t N>
    static Buffer all(T (&data)[N]) { return slice(data,N,0,N); }
};
using Arguments = std::initializer_list<Buffer>;
using Result = std::optional<double>;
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
Result run(Arguments inputs, Kernel kernel) {
    if (inputs.size() != N) return std::nullopt;
    try {
        constexpr bool fp=std::is_same_v<T,double>;
        constexpr size_t width=sizeof(T);
        std::array<View<T>,N> views;
        for (size_t i=0;i<N;++i) {
            const auto &buffer=inputs.begin()[i];
            if (buffer.kind!=(fp ? Buffer::Kind::Float64 : Buffer::Kind::Int32) ||
                buffer.bytes%width || buffer.bytes>262144 || buffer.offset>buffer.capacity ||
                buffer.bytes>buffer.capacity-buffer.offset || (!buffer.base && buffer.bytes))
                return std::nullopt;
            for (size_t j=0;j<i;++j)
                if (buffer.base && inputs.begin()[j].base==buffer.base) return std::nullopt;
            auto &view=views[i];
            view.values.resize(buffer.bytes/width);
            if (buffer.bytes) {
                view.data=static_cast<uint8_t*>(buffer.base)+buffer.offset;
                std::memcpy(view.values.data(),view.data,buffer.bytes);
            }
        }
        const double value=kernel(views);
        const double result=fp ? finiteValue(value) : double(checked(value));
        for (auto& v:views)
            if (v.dirty) std::memcpy(v.data,v.values.data(),v.values.size()*width);
        return result;
    } catch (const Retry&) {
        return std::nullopt;
    }
}
}
