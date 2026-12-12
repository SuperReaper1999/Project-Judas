#pragma once
#include <string>
#include <unicode/unistr.h>

namespace JudasCompiled {
inline icu::UnicodeString utf16(const std::string &s) {
    return icu::UnicodeString::fromUTF8(s);
}
inline std::string utf8(const icu::UnicodeString &s) {
    std::string result;
    s.toUTF8String(result);
    return result;
}
} // namespace JudasCompiled
