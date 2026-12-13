#pragma once
#include <string>
#include <string_view>
#include <unicode/unistr.h>

namespace JudasCompiled {
struct Value;
struct Context;
bool isRegex(Context &,const Value &);
inline bool asciiOnly(std::string_view s) {
    for (unsigned char ch:s) if (ch>=0x80) return false;
    return true;
}
// Literal JS searches match UTF-16 code units, including half of a
// surrogate pair. ICU string searches can enforce code point boundaries.
inline std::u16string_view codeUnits(const icu::UnicodeString &s) {
    return s.isEmpty()?std::u16string_view{}:std::u16string_view(s.getBuffer(),size_t(s.length()));
}
// ECMAScript permits isolated UTF-16 surrogate code units. Use UTF-8 for
// well-formed text and reserve the corresponding three-byte encodings for
// lone halves internally. ICU's default conversion would replace them.
inline bool surrogateAt(const std::string &s,size_t i) {
    return i+2<s.size()&&uint8_t(s[i])==0xed&&(uint8_t(s[i+1])&0xe0)==0xa0&&
        (uint8_t(s[i+2])&0xc0)==0x80;
}
inline char16_t surrogateUnit(const std::string &s,size_t i) {
    return char16_t(0xd000|((uint8_t(s[i+1])&0x3f)<<6)|(uint8_t(s[i+2])&0x3f));
}
inline icu::UnicodeString utf16(const std::string &s) {
    size_t start=0;
    icu::UnicodeString out;
    for (size_t i=s.find(char(0xed));i!=std::string::npos;i=s.find(char(0xed),i+1)) {
        if (!surrogateAt(s,i)) continue;
        out.append(icu::UnicodeString::fromUTF8(icu::StringPiece(s.data()+start,int32_t(i-start))));
        out.append(surrogateUnit(s,i));
        start=i+3;
    }
    if (!start) return icu::UnicodeString::fromUTF8(s);
    out.append(icu::UnicodeString::fromUTF8(icu::StringPiece(s.data()+start,int32_t(s.size()-start))));
    return out;
}
inline std::string utf8(const icu::UnicodeString &s) {
    std::string out;
    int32_t start=0;
    for (int32_t i=0;i<s.length();++i) {
        auto c=s.charAt(i);
        if (!U16_IS_SURROGATE(c)) continue;
        if (U16_IS_LEAD(c)&&i+1<s.length()&&U16_IS_TRAIL(s.charAt(i+1))) { ++i; continue; }
        s.tempSubStringBetween(start,i).toUTF8String(out);
        out+=char(0xed);
        out+=char(0x80|((c>>6)&63));
        out+=char(0x80|(c&63));
        start=i+1;
    }
    if (start) s.tempSubString(start).toUTF8String(out);
    else s.toUTF8String(out);
    return out;
}
} // namespace JudasCompiled
