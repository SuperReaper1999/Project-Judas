#pragma once
#include <cmath>
#include <cstdint>
#include <limits>

namespace JudasCompiled {
// Convert directly from Number. Rounding via float first loses which side
// of a binary16 midpoint a double-precision input was on.
inline uint16_t halfBits(double value) {
    const uint16_t sign=std::signbit(value)?0x8000:0;
    const auto x=std::abs(value);
    if (std::isnan(x)) return sign|0x7e00;
    if (x>=65520) return sign|0x7c00;
    auto rounded=[](double scaled) {
        auto whole=uint16_t(scaled);
        const auto fraction=scaled-whole;
        return whole+int(fraction>.5||(fraction==.5&&(whole&1)));
    };
    if (x<0x1p-14) return uint16_t(sign+rounded(x*0x1p24));
    int exponent=0;
    const double significand=std::frexp(x,&exponent);
    // A carry out of the significand increments the biased exponent.
    return uint16_t(sign+((exponent+14)<<10)+rounded(significand*2048)-1024);
}
inline double halfValue(uint16_t word) {
    const auto fraction=word&1023;
    const auto exponent=(word>>10)&31;
    const double result=exponent==31?
        (fraction?std::numeric_limits<double>::quiet_NaN():std::numeric_limits<double>::infinity()):
        std::ldexp(double(fraction+(exponent?1024:0)),exponent?exponent-25:-24);
    return word&0x8000?-result:result;
}
} // namespace JudasCompiled
