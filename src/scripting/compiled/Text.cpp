#include "Text.h"
#include "Values.h"
#include <algorithm>
#include <limits>
#include <unicode/locid.h>
#include <unicode/uchar.h>

namespace JudasCompiled {
using V = Value;
using Text = icu::UnicodeString;
namespace {
constexpr int32_t maxText = 1 << 24;

double integer(const V &v) {
    double n = v.num();
    return std::isnan(n) ? 0 : std::trunc(n);
}
int32_t boundary(const V &v, int32_t length, int32_t fallback, bool relative = false) {
    if (v.none()) return fallback;
    auto n = integer(v);
    if (relative && n < 0) n += length;
    return int32_t(std::clamp(n, 0., double(length)));
}
bool space(char16_t ch) {
    return (ch >= 9 && ch <= 13) || ch == 0xfeff || ch == 0x2028 || ch == 0x2029 ||
           u_charType(ch) == U_SPACE_SEPARATOR;
}
void checkTextSize(const Text &s) {
    if (s.isBogus() || s.length() > maxText) throw Limit("string limit exceeded");
}
} // namespace

V Context::textMethod(const std::string &name, const V &self, const List &args) {
    const auto first = arg(args,0), second = arg(args,1);
    if (self.empty()) fail("invalid string receiver");
    const auto s = utf16(textOf(self));
    checkTextSize(s);
    const int32_t n = s.length();
    if (name == "string.trim" || name == "string.trimStart" || name == "string.trimEnd") {
        int32_t left = 0, right = n;
        if (name != "string.trimEnd") while (left < right && space(s[left])) ++left;
        if (name != "string.trimStart") while (right > left && space(s[right-1])) --right;
        return V(utf8(s.tempSubStringBetween(left,right)));
    }
    if (name == "string.toUpperCase" || name == "string.toLocaleUpperCase" ||
        name == "string.toLowerCase" || name == "string.toLocaleLowerCase") {
        auto locale = name.find("Locale") != std::string::npos && !first.none() ?
            icu::Locale(first.str().c_str()) : icu::Locale::getRoot();
        auto result = s;
        if (name.find("Upper") != std::string::npos) result.toUpper(locale);
        else result.toLower(locale);
        return V(utf8(result));
    }
    if (name == "string.padStart" || name == "string.padEnd" || name == "string.repeat") {
        double count = integer(first);
        if (name == "string.repeat") {
            if (count < 0 || !std::isfinite(count) || count*n > maxText) fail("invalid repeat count","RangeError");
            if (!n) return V("");
            Text out;
            for (int32_t i = 0; i < count; ++i) out.append(s);
            return V(utf8(out));
        }
        auto pad = utf16(second.none() ? " " : second.str());
        if (count <= n || pad.isEmpty()) return self;
        if (count > maxText) throw Limit("padding limit exceeded");
        Text prefix;
        while (prefix.length() < count-n)
            prefix.append(pad,0,std::min(pad.length(),int32_t(count)-n-prefix.length()));
        return V(utf8(name == "string.padStart" ? prefix + s : s + prefix));
    }
    if (name=="string.substr") {
        const auto start=boundary(primitive(first),n,0,true);
        const auto length=boundary(primitive(second),n-start,n-start);
        return V(utf8(s.tempSubString(start,length)));
    }
    if (name == "string.slice" || name == "string.substring") {
        const bool slice = name == "string.slice";
        auto from = boundary(first,n,0,slice), to = boundary(second,n,n,slice);
        if (!slice && from > to) std::swap(from,to);
        return V(utf8(s.tempSubStringBetween(from,std::max(from,to))));
    }
    if (name == "string.charCodeAt" || name == "string.codePointAt" || name == "string.at" || name == "string.charAt") {
        auto i = integer(first);
        if (i < 0 && name == "string.at") i += n;
        if (i < 0 || i >= n) {
            if (name == "string.charAt") return V("");
            if (name == "string.charCodeAt") return V(std::numeric_limits<double>::quiet_NaN());
            return {};
        }
        auto pos = int32_t(i);
        if (name == "string.charCodeAt") return V(double(s[pos]));
        if (name == "string.codePointAt")
            return V(double(U16_IS_TRAIL(s[pos]) ? s[pos] : s.char32At(pos)));
        return V(utf8(s.tempSubString(pos,1)));
    }
    if (name == "string.startsWith" || name == "string.endsWith" || name == "string.includes" ||
        name == "string.indexOf" || name == "string.lastIndexOf") {
        if (first.kind(Kind::RegExp)&&(name=="string.includes"||name=="string.startsWith"||name=="string.endsWith"))
            fail("expected a string instead of a regular expression");
        auto needle = utf16(textOf(first));
        bool last = name == "string.lastIndexOf";
        auto pos = last && std::isnan(second.num()) ? n :
                   boundary(second,n,last || name == "string.endsWith" ? n : 0);
        if (name == "string.startsWith") return V(s.compare(pos,needle.length(),needle) == 0);
        if (name == "string.endsWith")
            return V(pos >= needle.length() && s.compare(pos-needle.length(),needle.length(),needle) == 0);
        auto index = needle.isEmpty() ? pos : last ?
            s.lastIndexOf(needle,0,std::min(n,pos+needle.length())) : s.indexOf(needle,pos);
        if (name == "string.includes") return V(index >= 0);
        return V(double(index));
    }
    fail("unknown string operation");
}
} // namespace JudasCompiled
