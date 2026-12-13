#include "BinaryText.h"
#include "Text.h"
#include <algorithm>
#include <string_view>

namespace JudasCompiled {
namespace {
using V=Value;
using Bytes=std::vector<uint8_t>;
constexpr std::string_view digits="0123456789abcdef";
constexpr std::string_view normal="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr std::string_view url="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

struct Options {
    std::string_view alphabet=normal;
    bool omitPadding=false;
    enum {Loose,Strict,Partial} last=Loose;
};
Options options(Context &c,const V &params,bool encode) {
    Options result;
    if (params.none()) return result;
    if (!params.ptr) fail("options must be an object");
    auto alphabet=c.get({params,V("alphabet")});
    if (!alphabet.none()) {
        if (alphabet.type!=Tag::String) fail("alphabet must be a string");
        if (alphabet.text()=="base64url") result.alphabet=url;
        else if (alphabet.text()!="base64") fail("invalid base64 alphabet");
    }
    if (encode) result.omitPadding=c.get({params,V("omitPadding")}).truth();
    else {
        auto handling=c.get({params,V("lastChunkHandling")});
        if (!handling.none()) {
            if (handling.type!=Tag::String) fail("lastChunkHandling must be a string");
            if (handling.text()=="stop-before-partial") result.last=Options::Partial;
            else if (handling.text()=="strict") result.last=Options::Strict;
            else if (handling.text()!="loose") fail("invalid lastChunkHandling");
        }
    }
    return result;
}
std::string encode(const Bytes &data,size_t offset,size_t length,const Options &opt,bool hex) {
    std::string out;
    out.reserve(hex?length*2:((length+2)/3)*4);
    if (hex) {
        for (size_t i=0;i<length;++i) {
            const auto b=data[offset+i];
            out+=digits[b>>4];
            out+=digits[b&15];
        }
        return out;
    }
    unsigned bits=0,available=0;
    for (size_t i=0;i<length;++i) {
        bits=(bits<<8)|data[offset+i];
        available+=8;
        while (available>=6) {
            available-=6;
            out+=opt.alphabet[(bits>>available)&63];
        }
    }
    if (available) out+=opt.alphabet[(bits<<(6-available))&63];
    if (!opt.omitPadding) while (out.size()%4) out+='=';
    return out;
}
int hexValue(char ch) {
    if (ch>='0'&&ch<='9') return ch-'0';
    if (ch>='A'&&ch<='F') return ch-'A'+10;
    if (ch>='a'&&ch<='f') return ch-'a'+10;
    return -1;
}

// Count source characters only through the last complete group. The
// destination may be a subarray. Never write a partial Base64 group just
// because its leading bytes would fit.
struct Output {
    Bytes &bytes;
    size_t start,limit;
    size_t read=0,written=0;
    void put(uint8_t byte) {
        if (written>=limit) throw Limit("decoded byte limit");
        bytes[start+written++]=byte;
    }
    bool fromHex(std::string_view text) {
        if (text.size()&1) return false;
        while (read<text.size()&&written<limit) {
            int hi=hexValue(text[read]),lo=hexValue(text[read+1]);
            if (hi<0||lo<0) return false;
            put(uint8_t((hi<<4)|lo));
            read+=2;
        }
        return true;
    }
    bool fromBase64(std::string_view text,const Options &opt) {
        size_t pos=0;
        auto skip=[&](){
            while (pos<text.size()&&std::string_view(" \n\r\t\f").find(text[pos])!=std::string_view::npos)
                ++pos;
        };
        while (written<limit) {
            unsigned group=0,chars=0;
            while (chars<4) {
                skip();
                if (pos==text.size()) {
                    if (!chars) {read=pos;return true;}
                    if (opt.last==Options::Partial) return true;
                    if (opt.last==Options::Strict||chars==1) return false;
                    break;
                }
                const auto ch=text[pos++];
                if (ch=='=') {
                    if (chars<2) return false;
                    skip();
                    if (chars==2) {
                        if (pos==text.size()) return opt.last==Options::Partial;
                        if (text[pos++]!='=') return false;
                        skip();
                    }
                    if (pos!=text.size()) return false;
                    if (opt.last==Options::Strict&&(group&(chars==2?15:3))) return false;
                    break;
                }
                const auto value=opt.alphabet.find(ch);
                if (value==std::string_view::npos) return false;
                if (chars>=2&&chars>limit-written) return true;
                group=(group<<6)|unsigned(value);
                ++chars;
            }
            group<<=(4-chars)*6;
            put(uint8_t(group>>16));
            if (chars>=3) put(uint8_t(group>>8));
            if (chars==4) put(uint8_t(group));
            read=pos;
        }
        return true;
    }
};
[[noreturn]] void invalidCharacter(Context &c,const char *message) {
    auto error=c.get({c.standard,V("DOMException")});
    throw Fault{c.create({{error,{}},{V(message),V("InvalidCharacterError")}})};
}
V latin(Context &c,const std::string &name,const V &value) {
    auto text=c.textOf(value);
    constexpr size_t maxBytes=1<<24;
    if (text.size()>maxBytes) throw Limit("binary string limit");
    if (name=="btoa") {
        auto units=utf16(text);
        Bytes data;
        data.reserve(units.length());
        for (int32_t i=0;i<units.length();++i) {
            auto unit=units.charAt(i);
            if (unit>255) invalidCharacter(c,"String contains an invalid character");
            data.push_back(uint8_t(unit));
        }
        if ((data.size()+2)/3>maxBytes/4) throw Limit("encoded string limit");
        return V(encode(data,0,data.size(),{},false));
    }
    Bytes bytes((text.size()+3)/4*3);
    Output result{bytes,0,bytes.size()};
    if (!result.fromBase64(text,{}))
        invalidCharacter(c,"The string to be decoded is not correctly encoded");
    icu::UnicodeString out;
    for (size_t i=0;i<result.written;++i) out.append(char16_t(bytes[i]));
    return V(utf8(out));
}
} // namespace

void installBinaryText(Context &c) {
    for (auto name:{"btoa","atob"}) c.global.ptr->store(name,c.builtin(name),false);
    auto ctor=c.builtin("Uint8Array"),proto=c.get({ctor,V("prototype")});
    for (auto name:{"fromHex","fromBase64"}) ctor.ptr->store(name,c.builtin(std::string("bytes.")+name),false);
    for (auto name:{"toHex","toBase64","setFromHex","setFromBase64"})
        proto.ptr->store(name,c.builtin(std::string("bytes.")+name),false);
}
V binaryText(Context &c,const std::string &name,const V &self,const List &args) {
    const auto first=arg(args,0);
    if (name=="atob"||name=="btoa") return latin(c,name,first);
    const bool hex=name.find("Hex")!=std::string::npos;
    const bool fresh=name.rfind("bytes.from",0)==0;
    const bool to=name.rfind("bytes.to",0)==0;
    if (!fresh) {
        if (!self.kind(Kind::Typed)||self.ptr->element!=Element::U8) fail("expected Uint8Array");
        if (!to&&self.ptr->backing.ptr->immutable) fail("ArrayBuffer is immutable");
    }
    if (!to&&first.type!=Tag::String) fail("expected string");
    const auto opt=hex?Options{}:options(c,to?first:arg(args,1),to);
    // Options can be getters with arbitrary side effects, including a
    // transfer of this buffer. Acquire the byte span only afterwards.
    if (!fresh&&self.ptr->invalidView()) fail("invalid Uint8Array");
    if (to) return V(encode(self.ptr->backing.ptr->bytes,self.ptr->offset,self.ptr->viewLength(),opt,hex));
    const auto limit=fresh?std::min(Context::maxArray+1,first.text().size()):self.ptr->viewLength();
    Bytes scratch(fresh?limit:0);
    Output out{fresh?scratch:self.ptr->backing.ptr->bytes,fresh?0:self.ptr->offset,limit};
    if (hex?!out.fromHex(first.text()):!out.fromBase64(first.text(),opt))
        fail(hex?"invalid hex string":"invalid base64 string","SyntaxError");
    if (fresh) {
        if (out.written>Context::maxArray) throw Limit("decoded array too large");
        auto result=c.typed("Uint8Array",{}, {V(double(out.written))});
        std::copy_n(scratch.begin(),out.written,result.ptr->backing.ptr->bytes.begin());
        return result;
    }
    auto result=c.make();
    result.ptr->store("read",V(double(out.read)));
    result.ptr->store("written",V(double(out.written)));
    return result;
}
} // namespace JudasCompiled
