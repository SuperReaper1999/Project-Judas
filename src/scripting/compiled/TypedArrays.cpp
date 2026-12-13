#include "Values.h"
#include <algorithm>
#include <charconv>
#include <cstring>
#include <limits>

namespace JudasCompiled {
using V = Value;
namespace {
struct Format {
    const char *name;
    Element kind;
    size_t bytes;
};
constexpr Format formats[] = {
    {"Int8Array",Element::I8,1},{"Uint8Array",Element::U8,1},
    {"Uint8ClampedArray",Element::Clamped,1},{"Int16Array",Element::I16,2},
    {"Uint16Array",Element::U16,2},{"Int32Array",Element::I32,4},
    {"Uint32Array",Element::U32,4},{"Float32Array",Element::Float,4},
    {"Float64Array",Element::Double,8},{"BigUint64Array",Element::U64,8},
    {"BigInt64Array",Element::I64,8}
};
const Format &format(Element kind) {
    for (auto &f : formats) if (f.kind == kind) return f;
    throw Limit("invalid native typed array format");
}
size_t offset(const V &value, size_t size, size_t empty) {
    if (value.none()) return empty;
    double n=std::trunc(value.num());
    if (std::isnan(n)) return 0;
    if (n<0) n+=double(size);
    return size_t(std::clamp(n,0.,double(size)));
}
size_t count(const V &value, size_t limit) {
    if (value.none()) return 0;
    auto n=std::trunc(value.num());
    if (std::isnan(n)) return 0;
    if (n<0 || n>double(limit)) fail("typed array size out of bounds");
    return size_t(n);
}
template <class T> T load(const uint8_t *p) {
    T result;
    std::memcpy(&result,p,sizeof(T));
    return result;
}
template <class T> void save(uint8_t *p, T value) { std::memcpy(p,&value,sizeof(T)); }
uint64_t integerBits(const V &v) {
    if (v.type == Tag::Boolean) return uint64_t(v.truth());
    if (v.type != Tag::Integer && v.type != Tag::String) fail("expected a BigInt");
    auto &s=v.text;
    bool negative=!s.empty() && s[0]=='-';
    uint64_t n=0;
    for (size_t i=negative;i<s.size();++i) {
        if (s[i]<'0'||s[i]>'9') fail("expected a decimal integer");
        n=n*10+unsigned(s[i]-'0');
    }
    return negative ? 0-n : n;
}
V view(Context &c, Element kind, V backing, size_t start, size_t length) {
    auto &f=format(kind);
    if (start%f.bytes || start>backing.ptr->bytes.size() ||
            length>(backing.ptr->bytes.size()-start)/f.bytes || length>Context::maxArray)
        fail("invalid typed array view");
    auto v=c.make(Kind::Typed);
    v.ptr->prototype=c.get({c.globalValue(f.name),V("prototype")});
    v.ptr->element=kind;
    v.ptr->backing=std::move(backing);
    v.ptr->offset=start;
    v.ptr->count=length;
    return v;
}
}
void Context::installArrays() {
    auto add=[&](std::string key) {
        auto ctor=builtin(key);
        auto proto=make();
        proto.ptr->store("constructor",ctor,false);
        if (key!="ArrayBuffer") proto.ptr->store("toString",builtin("toString"),false);
        ctor.ptr->store("prototype",proto,false);
        global.ptr->store(key,ctor);
        return ctor;
    };
    add("ArrayBuffer").ptr->store("isView",builtin("ArrayBuffer.isView"),false);
    for (auto &f:formats) {
        auto ctor=add(f.name);
        ctor.ptr->store("BYTES_PER_ELEMENT",V(double(f.bytes)),false);
        ctor.ptr->store("from",builtin(std::string(f.name)+".from"),false);
        ctor.ptr->store("of",builtin(std::string(f.name)+".of"),false);
    }
}
V bigint(const std::string &text) {
    bool negative=!text.empty() && text[0]=='-';
    if (text.size()==size_t(negative) || text.find_first_not_of("0123456789",size_t(negative))!=std::string::npos)
        fail("expected decimal integer");
    const auto start=text.find_first_not_of('0',size_t(negative));
    V n(Tag::Integer);
    n.text=start==std::string::npos?"0":(negative?"-":"")+text.substr(start);
    return n;
}
size_t Object::width() const { return format(element).bytes; }
V Object::read(size_t index) const {
    if (index>=count) return {};
    const auto *p=backing.ptr->bytes.data()+offset+index*width();
    switch (element) {
    case Element::I8: return V(double(load<int8_t>(p)));
    case Element::Clamped:
    case Element::U8: return V(double(load<uint8_t>(p)));
    case Element::I16: return V(double(load<int16_t>(p)));
    case Element::U16: return V(double(load<uint16_t>(p)));
    case Element::I32: return V(double(load<int32_t>(p)));
    case Element::U32: return V(double(load<uint32_t>(p)));
    case Element::Float: return V(double(load<float>(p)));
    case Element::Double: return V(load<double>(p));
    case Element::U64: return bigint(std::to_string(load<uint64_t>(p)));
    case Element::I64: return bigint(std::to_string(load<int64_t>(p)));
    }
    throw Limit("invalid typed array read");
}
void Object::write(size_t index, const V &value) {
    if (index>=count) return;
    auto *p=backing.ptr->bytes.data()+offset+index*width();
    if (element==Element::I64 || element==Element::U64) {
        save(p,integerBits(value));
        return;
    }
    if (value.type==Tag::Integer) fail("cannot convert BigInt to number");
    const double x=value.num();
    switch (element) {
    case Element::I8: case Element::U8: save(p,uint8_t(uint32(x))); return;
    case Element::Clamped: save(p,uint8_t(std::nearbyint(std::min(255.,std::max(0.,x))))); return;
    case Element::I16: case Element::U16: save(p,uint16_t(uint32(x))); return;
    case Element::I32: case Element::U32: save(p,uint32(x)); return;
    case Element::Float: save(p,float(x)); return;
    case Element::Double: save(p,x); return;
    default: throw Limit("invalid typed array write");
    }
}
V Context::typed(const std::string &name,const V &self,const List &a) {
    auto first=arg(a,0),second=arg(a,1),third=arg(a,2);
    if (name=="ArrayBuffer.isView") return V(first.kind(Kind::Typed));
    if (name=="ArrayBuffer") {
        auto out=make(Kind::Buffer);
        out.ptr->prototype=get({globalValue("ArrayBuffer"),V("prototype")});
        out.ptr->bytes.resize(count(first,maxArray*8));
        return out;
    }
    if (name.rfind("typed.",0)==0) {
        if (!self.kind(Kind::Typed)) fail("invalid typed array receiver");
        auto &v=*self.ptr;
        if (name=="typed.set") {
            auto pos=count(second,v.count);
            auto inputs=values(first);
            if (inputs.size()>v.count-pos) fail("source exceeds destination");
            for (const auto &value:inputs) v.write(pos++,value);
            return {};
        }
        if (name=="typed.fill") {
            auto end=offset(third,v.count,v.count);
            for (size_t i=offset(second,v.count,0);i<end;++i) v.write(i,first);
            return self;
        }
        if (name=="typed.subarray" || name=="typed.slice") {
            auto start=offset(first,v.count,0);
            auto end=std::max(start,offset(second,v.count,v.count));
            V out=view(*this,v.element,v.backing,v.offset+start*v.width(),end-start);
            return name=="typed.slice"?typed(format(v.element).name,{}, {out}):out;
        }
        if (name=="typed.reverse") {
            for (size_t i=0;i<v.count/2;++i) {
                auto old=v.read(i);
                v.write(i,v.read(v.count-1-i));
                v.write(v.count-1-i,old);
            }
            return self;
        }
        const auto method=name.substr(6);
        auto out=arrayMethod(method,self,a);
        if (method=="map" || method=="filter" || method=="with" || method=="toReversed")
            return typed(format(v.element).name,{}, {out});
        return out;
    }
    const auto base=name.substr(0,name.find('.'));
    for (auto &f:formats) if (base==f.name) {
        size_t n;
        List data;
        if (name==base+".from") {
            data=values(dispatch("Array.from",{},a));
            n=data.size();
        } else if (name==base+".of") {
            data=a;
            n=data.size();
        } else if (first.kind(Kind::Buffer)) {
            size_t start=count(second,first.ptr->bytes.size());
            size_t available=first.ptr->bytes.size()-start;
            if (third.none() && available%f.bytes) fail("unaligned buffer");
            n=third.none()?available/f.bytes:count(third,maxArray);
            return view(*this,f.kind,first,start,n);
        } else if (first.ptr) {
            data=values(first);
            n=data.size();
        } else n=count(first,maxArray);
        if (n>maxArray) throw Limit("typed array too large");
        auto buf=typed("ArrayBuffer",{}, {V(double(n*f.bytes))});
        auto result=view(*this,f.kind,buf,0,n);
        for (size_t i=0;i<data.size();++i) result.ptr->write(i,data[i]);
        return result;
    }
    fail("unknown typed array " + name);
}
} // namespace JudasCompiled
