#include "Values.h"
#include "Half.h"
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
    {"Uint32Array",Element::U32,4},{"Float16Array",Element::Half,2},
    {"Float32Array",Element::Float,4},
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
    if (n<0 || n>double(limit)) fail("typed array size out of bounds","RangeError");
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
    const auto s=v.type==Tag::Integer?v.text:bigint(v.text).text;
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
        fail("invalid typed array view","RangeError");
    auto v=c.make(Kind::Typed);
    v.ptr->prototype=c.get({c.globalValue(f.name),V("prototype")});
    v.ptr->element=kind;
    v.ptr->name=f.name;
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
        if (key!="ArrayBuffer"&&key!="DataView") proto.ptr->store("toString",builtin("toString"),false);
        ctor.ptr->store("prototype",proto,false);
        auto *property=ctor.ptr->own("prototype");
        property->writable=property->configurable=false;
        global.ptr->store(key,ctor);
        return ctor;
    };
    auto buffer=add("ArrayBuffer");
    buffer.ptr->store("isView",builtin("ArrayBuffer.isView"),false);
    get({buffer,V("prototype")}).ptr->store("slice",builtin("ArrayBuffer.slice"),false);
    auto data=get({add("DataView"),V("prototype")});
    for (auto &f:formats) {
        auto ctor=add(f.name);
        auto proto=get({ctor,V("prototype")});
        for (auto key:{"subarray","slice","fill","set","map","filter","reduce","some","every",
                "find","findIndex","findLast","findLastIndex","reduceRight","forEach","indexOf","lastIndexOf",
                "includes","at","join","reverse","with","toReversed","copyWithin","sort","toSorted"})
            proto.ptr->store(key,builtin(std::string("typed.")+key),false);
        proto.ptr->store(iteratorKey,builtin("iterate.values"),false);
        for (auto key:{"entries","keys","values"})
            proto.ptr->store(key,builtin(std::string("iterate.")+key),false);
        if (f.kind!=Element::Clamped) {
            auto suffix=std::string(f.name);
            suffix.resize(suffix.size()-5);
            for (auto *prefix:{"get","set"}) {
                auto method=prefix+suffix;
                data.ptr->store(method,builtin("DataView."+method),false);
            }
        }
        for (const auto &target:{ctor,proto}) {
            target.ptr->store("BYTES_PER_ELEMENT",V(double(f.bytes)),false);
            auto *size=target.ptr->own("BYTES_PER_ELEMENT");
            size->writable=size->configurable=false;
        }
        ctor.ptr->store("from",builtin(std::string(f.name)+".from"),false);
        ctor.ptr->store("of",builtin(std::string(f.name)+".of"),false);
    }
}
size_t Object::width() const { return format(element).bytes; }
static V loadElement(const uint8_t *p,Element element) {
    switch (element) {
    case Element::I8: return V(double(load<int8_t>(p)));
    case Element::Clamped:
    case Element::U8: return V(double(load<uint8_t>(p)));
    case Element::I16: return V(double(load<int16_t>(p)));
    case Element::U16: return V(double(load<uint16_t>(p)));
    case Element::I32: return V(double(load<int32_t>(p)));
    case Element::U32: return V(double(load<uint32_t>(p)));
    case Element::Half: return V(halfValue(load<uint16_t>(p)));
    case Element::Float: return V(double(load<float>(p)));
    case Element::Double: return V(load<double>(p));
    case Element::U64: return bigint(std::to_string(load<uint64_t>(p)));
    case Element::I64: return bigint(std::to_string(load<int64_t>(p)));
    }
    throw Limit("invalid typed array read");
}
static void saveElement(uint8_t *p,Element element,const V &value) {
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
    case Element::Half: save(p,halfBits(x)); return;
    case Element::Float: save(p,float(x)); return;
    case Element::Double: save(p,x); return;
    default: throw Limit("invalid typed array write");
    }
}
V Object::read(size_t index) const {
    if (index>=count) return {};
    return loadElement(backing.ptr->bytes.data()+offset+index*width(),element);
}
void Object::write(size_t index,const V &value) {
    if (index>=count) return;
    saveElement(backing.ptr->bytes.data()+offset+index*width(),element,value);
}

static V accessView(const std::string &name,const V &self,const List &args) {
    if (!self.kind(Kind::DataView)) fail("invalid DataView receiver");
    const auto &v=*self.ptr;
    const bool write=name.rfind("DataView.set",0)==0;
    const auto type=name.substr(12)+"Array";
    const auto pos=count(arg(args,0),v.count);
    for (auto &f:formats) if (type==f.name) {
        if (f.bytes>v.count-pos) fail("DataView access outside view","RangeError");
        auto *address=v.backing.ptr->bytes.data()+v.offset+pos;
        const uint16_t one=1;
        const bool little=load<uint8_t>(reinterpret_cast<const uint8_t*>(&one))==1;
        const bool swap=little!=arg(args,write?2:1).truth();
        // DataView allows unaligned reads in either byte order. Convert
        // into a temporary before mutating the backing buffer.
        uint8_t bytes[8]{};
        if (write) saveElement(bytes,f.kind,arg(args,1));
        else std::copy_n(address,f.bytes,bytes);
        if (swap) std::reverse(bytes,bytes+f.bytes);
        if (!write) return loadElement(bytes,f.kind);
        std::copy_n(bytes,f.bytes,address);
        return {};
    }
    fail("invalid DataView operation");
}

V Context::typed(const std::string &name,const V &self,const List &a) {
    auto first=arg(a,0),second=arg(a,1),third=arg(a,2);
    if (name=="ArrayBuffer.isView") return V(first.kind(Kind::Typed)||first.kind(Kind::DataView));
    if (name=="DataView") {
        if (!first.kind(Kind::Buffer)) fail("DataView requires an ArrayBuffer");
        auto out=make(Kind::DataView);
        const auto size=first.ptr->bytes.size();
        out.ptr->offset=count(second,size);
        const auto available=size-out.ptr->offset;
        out.ptr->count=third.none()?available:count(third,available);
        out.ptr->backing=first;
        out.ptr->prototype=get({globalValue("DataView"),V("prototype")});
        return out;
    }
    if (name.rfind("DataView.",0)==0) return accessView(name,self,a);
    if (name=="ArrayBuffer.slice") {
        if (!self.kind(Kind::Buffer)) fail("invalid buffer receiver");
        const auto &bytes=self.ptr->bytes;
        const auto start=offset(first,bytes.size(),0),end=std::max(start,offset(second,bytes.size(),bytes.size()));
        auto out=typed("ArrayBuffer",{}, {V(double(end-start))});
        std::copy(bytes.begin()+start,bytes.begin()+end,out.ptr->bytes.begin());
        return out;
    }
    if (name=="typed.order") {
        if (first.type==Tag::Integer)
            return V(binary(Op::Less,{first,second}).truth()?-1.:same(first,second)?0.:1.);
        const double x=first.num(),y=second.num();
        if (std::isnan(x)) return V(std::isnan(y)?0.:1.);
        if (std::isnan(y)) return V(-1.);
        if (x==0&&y==0) return V(double(int(std::signbit(y))-int(std::signbit(x))));
        return V(x<y?-1.:x==y?0.:1.);
    }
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
            auto inputs=first.type==Tag::String?values(first):arrayLike(first);
            if (inputs.size()>v.count-pos) fail("source exceeds destination","RangeError");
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
        auto out=(method=="sort"||method=="toSorted")&&first.none()?
            arrayMethod(method,self,{builtin("typed.order")}):arrayMethod(method,self,a);
        if (method=="map" || method=="filter" || method=="with" || method=="toReversed" || method=="toSorted")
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
            if (third.none() && available%f.bytes) fail("unaligned buffer","RangeError");
            n=third.none()?available/f.bytes:count(third,maxArray);
            return view(*this,f.kind,first,start,n);
        } else if (first.ptr) {
            data=dispatch("Array.from",{}, {first}).ptr->items;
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
