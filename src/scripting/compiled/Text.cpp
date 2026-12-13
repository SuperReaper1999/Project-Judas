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
int32_t boundary(Context &c,const V &v,int32_t length,int32_t fallback,bool relative=false) {
    if (v.none()) return fallback;
    auto n = integer(c.primitive(v));
    if (relative && n < 0) n += length;
    return int32_t(std::clamp(n, 0., double(length)));
}
bool space(char16_t ch) {
    return (ch >= 9 && ch <= 13) || ch == 0xfeff || ch == 0x2028 || ch == 0x2029 ||
           u_charType(ch) == U_SPACE_SEPARATOR;
}
template<class Ch> V search(std::basic_string_view<Ch> text,std::basic_string_view<Ch> part,
                            const std::string &name,size_t pos) {
    if (name=="string.startsWith") return V(text.substr(pos,part.size())==part);
    if (name=="string.endsWith") return V(pos>=part.size()&&text.substr(pos-part.size(),part.size())==part);
    const auto at=name=="string.lastIndexOf"?text.rfind(part,pos):text.find(part,pos);
    if (name=="string.includes") return V(at!=text.npos);
    return V(at==text.npos?-1.:double(at));
}
void checkTextSize(const Text &s) {
    if (s.isBogus() || s.length() > maxText) throw Limit("string limit exceeded");
}
} // namespace

V Context::textMethod(const std::string &name, const V &self, const List &args) {
    const auto first = arg(args,0), second = arg(args,1);
    if (self.empty()) fail("invalid string receiver");
    const V source=self.type==Tag::String?self:V(textOf(self));
    const auto &input=source.text();
    const bool trim=name=="string.trim"||name=="string.trimStart"||name=="string.trimEnd";
    const bool last=name=="string.lastIndexOf";
    const bool rejectPattern=name=="string.startsWith"||name=="string.endsWith"||name=="string.includes";
    const bool searching=rejectPattern||last||name=="string.indexOf";
    const bool ascii=(trim||searching)&&input.size()<=maxText&&asciiOnly(input);
    if (trim&&ascii) {
        size_t l=0,r=input.size();
        auto blank=[](char c){return c==' '||(c>=9&&c<=13);};
        if (name!="string.trimEnd") while (l<r&&blank(input[l])) ++l;
        if (name!="string.trimStart") while (r>l&&blank(input[r-1])) --r;
        return !l&&r==input.size()?source:V(input.substr(l,r-l));
    }
    const auto s=ascii?Text{}:utf16(input);
    checkTextSize(s);
    const int32_t n=ascii?int32_t(input.size()):s.length();
    if (trim) {
        int32_t left=0,right=n;
        if (name!="string.trimEnd") while (left<right&&space(s[left])) ++left;
        if (name!="string.trimStart") while (right>left&&space(s[right-1])) --right;
        return V(utf8(s.tempSubStringBetween(left,right)));
    }
    if (searching) {
        if (rejectPattern&&isRegex(*this,first))
            fail("expected a string instead of a regular expression");
        const auto needle=first.type==Tag::String?first:V(textOf(first));
        size_t pos;
        if (last) {
            const auto index=primitive(second).num();
            pos=std::isnan(index)?size_t(n):size_t(std::clamp(index,0.,double(n)));
        } else pos=size_t(boundary(*this,second,n,name=="string.endsWith"?n:0));
        if (ascii) return search(std::string_view(input),std::string_view(needle.text()),name,pos);
        return search(codeUnits(s),codeUnits(utf16(needle.text())),name,pos);
    }
    if (name == "string.toUpperCase" || name == "string.toLocaleUpperCase" ||
        name == "string.toLowerCase" || name == "string.toLocaleLowerCase") {
        // This host has no Intl locale selection. The reference uses
        // the same case mapping for both method names.
        const auto &locale=icu::Locale::getRoot();
        auto result = s;
        if (name.find("Upper") != std::string::npos) result.toUpper(locale);
        else result.toLower(locale);
        return V(utf8(result));
    }
    if (name == "string.padStart" || name == "string.padEnd" || name == "string.repeat") {
        double count = integer(primitive(first));
        if (name == "string.repeat") {
            if (count < 0 || !std::isfinite(count) || count*n > maxText) fail("invalid repeat count","RangeError");
            if (!n) return V("");
            Text out;
            for (int32_t i = 0; i < count; ++i) out.append(s);
            return V(utf8(out));
        }
        if (count<=n) return source;
        auto pad=utf16(second.none()?" ":textOf(second));
        if (pad.isEmpty()) return source;
        if (count > maxText) throw Limit("padding limit exceeded");
        Text prefix;
        while (prefix.length() < count-n)
            prefix.append(pad,0,std::min(pad.length(),int32_t(count)-n-prefix.length()));
        return V(utf8(name == "string.padStart" ? prefix + s : s + prefix));
    }
    if (name=="string.substr") {
        const auto start=boundary(*this,first,n,0,true);
        const auto length=boundary(*this,second,n-start,n-start);
        return V(utf8(s.tempSubString(start,length)));
    }
    if (name == "string.slice" || name == "string.substring") {
        const bool slice = name == "string.slice";
        auto from=boundary(*this,first,n,0,slice), to=boundary(*this,second,n,n,slice);
        if (!slice && from > to) std::swap(from,to);
        return V(utf8(s.tempSubStringBetween(from,std::max(from,to))));
    }
    if (name == "string.charCodeAt" || name == "string.codePointAt" || name == "string.at" || name == "string.charAt") {
        auto i = integer(primitive(first));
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
    fail("unknown string operation");
}
} // namespace JudasCompiled
