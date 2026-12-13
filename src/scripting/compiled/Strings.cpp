#include "Text.h"
#include "Values.h"
#include <algorithm>
#include <unicode/normalizer2.h>
#include <unicode/utf8.h>

namespace JudasCompiled {
using V=Value;
using Text=icu::UnicodeString;

std::string joinSurrogates(std::string text) {
    // Joining two slices can reconstitute a code point. Keep equality,
    // iteration and property keys independent of the construction path.
    for (size_t i=text.find(char(0xed));i!=std::string::npos;i=text.find(char(0xed),i+1)) {
        if (surrogateAt(text,i)&&surrogateAt(text,i+3)&&U16_IS_LEAD(surrogateUnit(text,i))&&
            U16_IS_TRAIL(surrogateUnit(text,i+3))) return utf8(utf16(text));
    }
    return text;
}
V Context::templateStrings(const std::string &site,List cooked,List raw) {
    if (auto found=templates.find(site);found!=templates.end()) return found->second;
    auto value=array(std::move(cooked)),literal=array(std::move(raw));
    value.ptr->store("raw",literal,false);
    for (auto v:{value,literal}) {
        v.ptr->extensible=false;
        v.ptr->frozen=v.ptr->sealed=true;
    }
    templates.emplace(site,value);
    return value;
}

namespace {
bool wellFormed(Text &s,bool repair) {
    for (int32_t i=0;i<s.length();++i) {
        auto ch=s.charAt(i);
        if (!U16_IS_SURROGATE(ch)) continue;
        if (U16_IS_LEAD(ch)&&i+1<s.length()&&U16_IS_TRAIL(s.charAt(i+1))) { ++i; continue; }
        if (!repair) return false;
        s.setCharAt(i,0xfffd);
    }
    return true;
}
void checkSize(size_t size) {
    if (size>(1u<<24)) throw Limit("string size limit");
}
bool reserved(char ch) { return std::string_view(";/?:@&=+$,#").find(ch)!=std::string_view::npos; }
bool ordinary(char ch) {
    return (ch>='0'&&ch<='9')||(ch>='A'&&ch<='Z')||(ch>='a'&&ch<='z')||
        std::string_view("-_.!~*'()").find(ch)!=std::string_view::npos;
}
[[noreturn]] void malformed() { fail("malformed URI","URIError"); }
uint8_t hex(char ch) {
    if (ch>='0'&&ch<='9') return uint8_t(ch-'0');
    if (ch>='a'&&ch<='f') return uint8_t(ch-'a'+10);
    if (ch>='A'&&ch<='F') return uint8_t(ch-'A'+10);
    malformed();
}
V uri(const std::string &name,const std::string &s) {
    const bool encode=name[0]=='e',component=name.find("Component")!=std::string::npos;
    std::string out;
    if (encode) {
        constexpr char digits[]="0123456789ABCDEF";
        for (size_t i=0;i<s.size();++i) {
            if (surrogateAt(s,i)) malformed();
            auto c=s[i];
            if (ordinary(c)||(!component&&reserved(c))) out+=c;
            else {
                out+='%';
                out+=digits[uint8_t(c)>>4];
                out+=digits[uint8_t(c)&15];
            }
            checkSize(out.size());
        }
    } else {
        for (size_t i=0;i<s.size();) {
            if (s[i]!='%') { out+=s[i++]; continue; }
            auto read=[&]() {
                if (i+2>=s.size()||s[i]!='%') malformed();
                uint8_t c=uint8_t((hex(s[i+1])<<4)|hex(s[i+2]));
                i+=3;
                return c;
            };
            const auto start=i;
            uint8_t bytes[4]{read()};
            if (!component&&reserved(char(bytes[0]))) { out.append(s,start,3); continue; }
            if (bytes[0]<128) { out+=char(bytes[0]); continue; }
            if (!U8_IS_LEAD(bytes[0])) malformed();
            auto size=1+U8_COUNT_TRAIL_BYTES(bytes[0]);
            for (int j=1;j<size;++j) bytes[j]=read();
            UChar32 scalar;
            int32_t index=0;
            U8_NEXT(bytes,index,size,scalar);
            if (scalar<0) malformed();
            out.append(reinterpret_cast<const char*>(bytes),size_t(size));
        }
    }
    return V(std::move(out));
}
} // namespace

V Context::stringUtility(const std::string &name,const V &self,const List &args) {
    const auto first=arg(args,0);
    if (name=="String.fromCodePoint"||name=="String.fromCharCode") {
        Text result;
        for (const auto &v:args) {
            const double n=v.num();
            if (name=="String.fromCharCode") result.append(char16_t(uint32(n)));
            else {
                if (!(n>=0&&n<=0x10ffff&&std::trunc(n)==n)) fail("invalid code point","RangeError");
                result.append(UChar32(n));
            }
        }
        return V(utf8(result));
    }
    if (name=="String.raw") {
        const auto raw=get({first,V("raw")});
        auto n=std::trunc(get({raw,V("length")}).num());
        if (n>maxArray) throw Limit("template length limit");
        std::string result;
        for (size_t i=0;i<n;++i) {
            if (i&&i<args.size()) result+=textOf(args[i]);
            result+=textOf(get({raw,V(std::to_string(i))}));
            checkSize(result.size());
        }
        return V(std::move(result));
    }
    if (name.find("URI")!=std::string::npos) return uri(name,textOf(first));
    if (self.empty()) fail("invalid string receiver");
    if (name=="string.concat") {
        std::string out=textOf(self);
        for (const auto &v:args) { out+=textOf(v); checkSize(out.size()); }
        return V(std::move(out));
    }
    auto input=utf16(textOf(self));
    if (name=="string.isWellFormed") return V(wellFormed(input,false));
    if (name=="string.toWellFormed") { wellFormed(input,true); return V(utf8(input)); }
    if (name=="string.normalize") {
        const auto form=first.none()?"NFC":first.str();
        UErrorCode status=U_ZERO_ERROR;
        const auto *normalizer=form=="NFC"?icu::Normalizer2::getNFCInstance(status):
            form=="NFD"?icu::Normalizer2::getNFDInstance(status):
            form=="NFKC"?icu::Normalizer2::getNFKCInstance(status):
            form=="NFKD"?icu::Normalizer2::getNFKDInstance(status):nullptr;
        if (!normalizer) fail("unknown normalization form","RangeError");
        Text result=normalizer->normalize(input,status);
        if (U_FAILURE(status)) fail("normalization failed");
        checkSize(size_t(result.length()));
        return V(utf8(result));
    }
    fail("unknown string operation");
}
} // namespace JudasCompiled
