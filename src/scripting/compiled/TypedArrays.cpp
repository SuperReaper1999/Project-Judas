#include "Values.h"
#include "Half.h"
#include "Proxy.h"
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
    const auto s=v.type==Tag::Integer?v.text():bigint(v.text()).text();
    bool negative=!s.empty() && s[0]=='-';
    uint64_t n=0;
    for (size_t i=negative;i<s.size();++i) {
        if (s[i]<'0'||s[i]>'9') fail("expected a decimal integer");
        n=n*10+unsigned(s[i]-'0');
    }
    return negative ? 0-n : n;
}
V view(Context &c, Element kind, V backing, size_t start, size_t length, bool tracking=false) {
    auto &f=format(kind);
    if (backing.ptr->detached) fail("ArrayBuffer is detached");
    if (start%f.bytes || start>backing.ptr->bytes.size() ||
            length>(backing.ptr->bytes.size()-start)/f.bytes || length>Context::maxArray)
        fail("invalid typed array view","RangeError");
    auto v=c.make(Kind::Typed);
    v.ptr->prototype=c.get({c.builtin(f.name),V("prototype")});
    v.ptr->element=kind;
    v.ptr->name=f.name;
    v.ptr->backing=std::move(backing);
    v.ptr->offset=start;
    v.ptr->count=length;
    v.ptr->tracking=tracking;
    return v;
}
}
void Context::installArrays() {
    auto add=[&](std::string key) {
        auto ctor=builtin(key);
        auto proto=make();
        proto.ptr->store("constructor",ctor,false);
        ctor.ptr->store("prototype",proto,false);
        auto *property=ctor.ptr->own("prototype");
        property->writable=property->configurable=false;
        if (key!="TypedArray") global.ptr->store(key,ctor,false);
        return ctor;
    };
    auto species=get({globalValue("Symbol"),V("species")}).key();
    auto buffer=add("ArrayBuffer");
    define(buffer,species,builtin("collection.species"),'g',false);
    buffer.ptr->store("isView",builtin("ArrayBuffer.isView"),false);
    auto bp=get({buffer,V("prototype")});
    for (auto key:{"slice","resize","transfer","transferToFixedLength","sliceToImmutable","transferToImmutable"})
        bp.ptr->store(key,builtin(std::string("ArrayBuffer.")+key),false);
    for (auto key:{"byteLength","maxByteLength","detached","immutable","resizable"})
        define(bp,key,builtin(std::string("ArrayBuffer.get ")+key),'g',false);

    auto shared=add("SharedArrayBuffer");
    define(shared,species,builtin("collection.species"),'g',false);
    auto sp=get({shared,V("prototype")});
    for (auto key:{"slice","grow"})
        sp.ptr->store(key,builtin(std::string("SharedArrayBuffer.")+key),false);
    for (auto key:{"byteLength","maxByteLength","growable"})
        define(sp,key,builtin(std::string("SharedArrayBuffer.get ")+key),'g',false);
    auto atomic=make();
    global.ptr->store("Atomics",atomic,false);
    for (auto key:{"add","and","compareExchange","exchange","isLockFree","load","notify",
                   "or","pause","store","sub","wait","xor"})
        atomic.ptr->store(key,builtin(std::string("Atomics.")+key),false);

    auto data=get({add("DataView"),V("prototype")});
    auto common=add("TypedArray");
    auto parent=get({common,V("prototype")});
    define(common,species,builtin("collection.species"),'g',false);
    for (auto key:{"from","of"}) common.ptr->store(key,builtin(std::string("TypedArray.")+key),false);
    for (auto key:{"buffer","byteLength","byteOffset"}) {
        define(data,key,builtin(std::string("DataView.get ")+key),'g',false);
        define(parent,key,builtin(std::string("typed.get ")+key),'g',false);
    }
    define(parent,"length",builtin("typed.get length"),'g',false);
    define(parent,tagKey,builtin("typed.get [Symbol.toStringTag]"),'g',false);
    parent.ptr->store("toString",builtin("toString"),false);
    for (auto key:{"subarray","slice","fill","set","map","filter","reduce","some","every",
            "find","findIndex","findLast","findLastIndex","reduceRight","forEach","indexOf","lastIndexOf",
            "includes","at","join","toLocaleString","reverse","with","toReversed","copyWithin","sort","toSorted"})
        parent.ptr->store(key,builtin(std::string("typed.")+key),false);
    parent.ptr->store(iteratorKey,builtin("typed.values"),false);
    for (auto key:{"entries","keys","values"})
        parent.ptr->store(key,builtin(std::string("typed.")+key),false);
    for (auto &f:formats) {
        auto ctor=add(f.name);
        auto proto=get({ctor,V("prototype")});
        ctor.ptr->prototype=common;
        proto.ptr->prototype=parent;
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
    }
}
size_t Object::width() const { return kind==Kind::DataView?1:format(element).bytes; }
bool Object::invalidView() const {
    const auto &buffer=*backing.ptr;
    return buffer.detached||offset>buffer.bytes.size()||
        (!tracking&&count>(buffer.bytes.size()-offset)/width());
}
size_t Object::viewLength() const {
    if (invalidView()) return 0;
    if (!tracking) return count;
    const auto length=(backing.ptr->bytes.size()-offset)/width();
    if (kind==Kind::Typed&&length>Context::maxArray) throw Limit("typed array too large");
    return length;
}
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
    if (index>=viewLength()) return {};
    return loadElement(backing.ptr->bytes.data()+offset+index*width(),element);
}
void Object::write(size_t index,const V &value) {
    if (backing.ptr->immutable) return;
    if (index<viewLength()) {
        saveElement(backing.ptr->bytes.data()+offset+index*width(),element,value);
        return;
    }
    // A mapper or coercion can shrink or detach a destination. The write
    // then has no target, but Number/BigInt conversion can still throw.
    discardElement(value);
}
void Object::discardElement(const V &value) const {
    uint8_t discarded[8];
    saveElement(discarded,element,value);
}

static V species(Context &c,const V &self,const char *fallback) {
    auto ctor=c.get({self,V("constructor")});
    if (ctor.none()) return c.builtin(fallback);
    if (!ctor.ptr) fail("invalid constructor property");
    auto key=c.get({c.builtin("Symbol"),V("species")});
    auto factory=c.get({ctor,key});
    return factory.empty()?c.builtin(fallback):factory;
}
static bool bigElement(Element kind) {
    return kind==Element::U64||kind==Element::I64;
}
static V derivedView(Context &c,const V &self,List args,bool output=true) {
    auto ctor=species(c,self,format(self.ptr->element).name);
    const auto count=output?size_t(args.front().number):0;
    auto view=c.create({{ctor,{}},std::move(args)});
    if (!view.kind(Kind::Typed)||view.ptr->invalidView()||view.ptr->viewLength()<count||
        (output&&view.ptr->backing.ptr->immutable)) fail("invalid typed array species");
    return view;
}

constexpr size_t maxBuffer=Context::maxArray*8;

static V bufferMethod(Context &c,const std::string &method,const V &self,const List &args) {
    const bool shared=method.rfind("Shared",0)==0;
    const auto name=shared?method.substr(6):method;
    const char *type=shared?"SharedArrayBuffer":"ArrayBuffer";
    auto first=arg(args,0),second=arg(args,1);
    if (name=="ArrayBuffer.isView") return V(first.kind(Kind::Typed)||first.kind(Kind::DataView));
    if (name=="ArrayBuffer") {
        auto size=count(c.primitive(first),maxBuffer);
        auto limit=second.ptr?c.get({second,V("maxByteLength")}):V{};
        auto out=c.make(Kind::Buffer);
        out.ptr->prototype=c.get({c.builtin(type),V("prototype")});
        out.ptr->shared=shared;
        auto &b=*out.ptr;
        b.resizable=!limit.none();
        b.maxByteLength=b.resizable?count(c.primitive(limit),maxBuffer):size;
        if (size>b.maxByteLength) fail("buffer exceeds maximum byte length","RangeError");
        // The engine installs no worker/SAB allocator hooks in the reference runtime.
        if (shared&&size<b.maxByteLength) fail("growable SharedArrayBuffer requires SAB allocator hooks");
        b.bytes.resize(size);
        return out;
    }
    if (!self.kind(Kind::Buffer)||self.ptr->shared!=shared) fail("invalid buffer receiver");
    auto &b=*self.ptr;
    if (name=="ArrayBuffer.get byteLength") return V(double(b.bytes.size()));
    if (name=="ArrayBuffer.get maxByteLength") return V(double(b.resizable?b.maxByteLength:b.bytes.size()));
    if (name=="ArrayBuffer.get resizable"||name=="ArrayBuffer.get growable") return V(b.resizable);
    if (name=="ArrayBuffer.get detached") return V(b.detached);
    if (name=="ArrayBuffer.get immutable") return V(b.immutable);
    auto validate=[&](){
        if (b.detached) fail("ArrayBuffer is detached");
        if (b.immutable) fail("ArrayBuffer is immutable");
    };
    if (name=="ArrayBuffer.resize"||name=="ArrayBuffer.grow") {
        const auto size=count(c.primitive(first),maxBuffer);
        validate();
        if (!b.resizable) fail("ArrayBuffer is not resizable");
        if (size>b.maxByteLength||(shared&&size<b.bytes.size())) fail("invalid array buffer length","RangeError");
        b.bytes.resize(size);
        return {};
    }
    if (name=="ArrayBuffer.slice"||name=="ArrayBuffer.sliceToImmutable") {
        validate();
        const auto size=b.bytes.size();
        const auto start=offset(c.primitive(first),size,0);
        const auto end=std::max(start,offset(c.primitive(second),size,size));
        const bool immutable=name=="ArrayBuffer.sliceToImmutable";
        auto ctor=immutable?c.builtin("ArrayBuffer"):species(c,self,type);
        auto out=c.create({{ctor,{}},{V(double(end-start))}});
        if (!out.kind(Kind::Buffer)||out.ptr->shared!=shared||out.ptr==self.ptr||out.ptr->detached||
            out.ptr->immutable||out.ptr->bytes.size()<end-start) fail("invalid ArrayBuffer species");
        validate();
        const auto bound=std::min(end,b.bytes.size());
        if (bound>start) std::copy(b.bytes.begin()+start,b.bytes.begin()+bound,out.ptr->bytes.begin());
        out.ptr->immutable=immutable;
        return out;
    }
    if (name=="ArrayBuffer.transfer"||name=="ArrayBuffer.transferToFixedLength"||
        name=="ArrayBuffer.transferToImmutable") {
        const auto size=first.none()?b.bytes.size():count(c.primitive(first),maxBuffer);
        validate();
        const bool grow=b.resizable&&name=="ArrayBuffer.transfer";
        if (grow&&size>b.maxByteLength) fail("invalid array buffer length");
        auto out=c.typed("ArrayBuffer",{}, {V(0.)});
        out.ptr->resizable=grow;
        out.ptr->maxByteLength=grow?b.maxByteLength:size;
        out.ptr->immutable=name=="ArrayBuffer.transferToImmutable";
        b.bytes.resize(size);
        out.ptr->bytes.swap(b.bytes);
        b.detached=true;
        return out;
    }
    fail("unknown buffer operation");
}

// A JudasJS world owns one synchronous script agent. Its buffer storage is
// never shared with another thread. Coercions can reenter the world, so do
// them first and validate the view again before the indivisible update.
// If a worker API is added, this storage and ordinary views will both need
// cross-agent synchronisation before any buffer may leave its owning world.
template<class T> static V atomicBits(uint8_t *address,Element element,const std::string &op,
                                      uint64_t value,uint64_t replacement,const V &stored) {
    const auto before=load<T>(address);
    const auto arg=T(value);
    T after;
    if (op=="load") return loadElement(address,element);
    if (op=="add") after=T(before+arg);
    else if (op=="sub") after=T(before-arg);
    else if (op=="and") after=T(before&arg);
    else if (op=="or") after=T(before|arg);
    else if (op=="xor") after=T(before^arg);
    else if (op=="compareExchange") after=before==arg?T(replacement):before;
    else if (op=="exchange"||op=="store") after=arg;
    else fail("unknown atomic operation");
    auto result=op=="store"?stored:loadElement(address,element);
    save(address,after);
    return result;
}
static V atomics(Context &c,const std::string &op,const List &args) {
    const V first=arg(args,0);
    if (op=="isLockFree") {
        const auto size=std::trunc(c.primitive(first).num());
        return V(size==1||size==2||size==4||size==8);
    }
    if (op=="pause") {
        if (!first.none()&&(first.type!=Tag::Number||!std::isfinite(first.number)||
                            first.number!=std::trunc(first.number))) fail("not an integral number");
        return {};
    }
    if (!first.kind(Kind::Typed)) fail("expected an integer typed array");
    const auto &view=*first.ptr;
    const auto kind=view.element;
    auto &buffer=*view.backing.ptr;
    const bool big=bigElement(kind);
    if (op=="notify"||op=="wait") {
        if (kind!=Element::I32&&kind!=Element::I64) fail("expected an Int32Array or BigInt64Array");
        if (op=="wait"&&!buffer.shared) fail("wait requires a shared buffer");
    } else if (kind==Element::Clamped||kind==Element::Half||kind==Element::Float||kind==Element::Double)
        fail("expected an integer typed array");
    if (buffer.detached) fail("ArrayBuffer is detached");
    const size_t index=count(c.primitive(arg(args,1)),Context::maxArray);
    auto check=[&] { if (index>=view.viewLength()) fail("out-of-bound access","RangeError"); };
    check();
    if (op=="notify") {
        if (!arg(args,2).none()) (void)c.primitive(args[2]).num();
        check();
        return V(0.); // No waiting agents in this execution model.
    }
    V stored;
    auto convert=[&](const V &v)->uint64_t {
        auto x=c.primitive(v);
        if (big) {
            if (x.type==Tag::String) x=bigint(x.text());
            if (x.type==Tag::Boolean) x=bigint(x.truth()?"1":"0");
            if (x.type!=Tag::Integer) fail("expected a BigInt");
            stored=x;
            return integerBits(x);
        }
        const double n=std::trunc(x.num());
        stored=V(n==0||std::isnan(n)?0.:n);
        return uint32(n);
    };
    const uint64_t value=op=="load"?0:convert(arg(args,2));
    if (op=="wait") {
        (void)c.primitive(arg(args,3)).num();
        fail("cannot block in this thread");
    }
    const uint64_t replacement=op=="compareExchange"?convert(arg(args,3)):0;
    check();
    if (op!="load"&&buffer.immutable) fail("ArrayBuffer is immutable");
    const size_t width=view.width();
    auto *address=buffer.bytes.data()+view.offset+index*width;
    switch (width) {
    case 1: return atomicBits<uint8_t>(address,kind,op,value,replacement,stored);
    case 2: return atomicBits<uint16_t>(address,kind,op,value,replacement,stored);
    case 4: return atomicBits<uint32_t>(address,kind,op,value,replacement,stored);
    case 8: return atomicBits<uint64_t>(address,kind,op,value,replacement,stored);
    }
    throw Limit("invalid atomic width");
}

static V accessView(Context &c,const std::string &name,const V &self,const List &args) {
    if (!self.kind(Kind::DataView)) fail("invalid DataView receiver");
    const auto &v=*self.ptr;
    if (name=="DataView.get buffer") return v.backing;
    if (name=="DataView.get byteLength"||name=="DataView.get byteOffset") {
        if (v.invalidView()) fail("invalid DataView");
        return V(double(name=="DataView.get byteLength"?v.viewLength():v.offset));
    }
    const bool write=name.rfind("DataView.set",0)==0;
    const auto type=name.substr(12)+"Array";
    const auto pos=count(c.primitive(arg(args,0)),maxBuffer);
    for (auto &f:formats) if (type==f.name) {
        // A valueOf callback can shrink or detach the buffer. Only borrow
        // the byte pointer after all conversions and a fresh bounds check.
        uint8_t bytes[8]{};
        if (write) saveElement(bytes,f.kind,c.primitive(arg(args,1)));
        if (v.invalidView()) fail("invalid DataView");
        if (write&&v.backing.ptr->immutable) fail("ArrayBuffer is immutable");
        const auto length=v.viewLength();
        if (pos>length||f.bytes>length-pos) fail("DataView access outside view","RangeError");
        auto *address=v.backing.ptr->bytes.data()+v.offset+pos;
        const uint16_t one=1;
        const bool little=load<uint8_t>(reinterpret_cast<const uint8_t*>(&one))==1;
        const bool swap=little!=arg(args,write?2:1).truth();
        if (!write) std::copy_n(address,f.bytes,bytes);
        if (swap) std::reverse(bytes,bytes+f.bytes);
        if (!write) return loadElement(bytes,f.kind);
        std::copy_n(bytes,f.bytes,address);
        return {};
    }
    fail("invalid DataView operation");
}

namespace {
// Both the constructor and TypedArray.from drain iterable inputs once.
// Array-like inputs retain the source instead, so reads interleave with
// mapping, conversion and writes. Only from closes a failing iterator in
// the bundled runtime (including failure to acquire next).
struct TypedSource {
    V object;
    List data;
    size_t size=0;
    void prepare(Context &c,const V &input,bool from) {
        if (input.empty()) fail("cannot convert null or undefined to a typed array");
        if (input.kind(Kind::Array)&&input.ptr->prototype.ptr==c.arrayProto.ptr&&
            !input.ptr->own(c.iteratorKey)&&c.defaultArrayIterator()&&
            !input.ptr->indexed&&!c.arrayProto.ptr->indexed&&!c.objectProto.ptr->indexed) {
            data=c.values(input);
        } else {
            const auto method=c.get({input,V(c.iteratorKey)});
            if (method.empty()) {
                object=input.ptr?input:c.box(input);
                size=arrayLength(c,object);
                return;
            }
            auto it=c.externalIterator(input,method,from);
            IteratorScope close{c,from?it:V{}};
            V item;
            while (c.advanceGeneric(it,item,from)) {
                if (data.size()>=Context::maxArray) throw Limit("iterator size limit");
                data.push_back(std::move(item));
            }
        }
        size=data.size();
    }
    V take(Context &c,size_t i) {
        return object.ptr?c.get({object,V(double(i))}):std::move(data[i]);
    }
};

// The source and destination have both been validated. No user code
// runs between checking their bounds and accessing the backing storage.
enum class CopyMode { Move, Slice };
static void copyElements(Object &dst,size_t to,const Object &src,size_t from,size_t length,
                         CopyMode mode=CopyMode::Move) {
    if (!length) return;
    if (dst.element!=src.element) {
        // The bundled player converts different formats in increasing
        // index order, even when both views share an allocation.
        for (size_t i=0;i<length;++i) dst.write(to+i,src.read(from+i));
        return;
    }
    const auto width=dst.width(),bytes=length*width;
    auto *out=dst.backing.ptr->bytes.data()+dst.offset+to*width;
    const auto *in=src.backing.ptr->bytes.data()+src.offset+from*width;
    // An overlapping species result observes each byte as slice writes
    // it. Equal-format set and copyWithin instead preserve the old range.
    if (mode==CopyMode::Slice&&dst.backing.ptr==src.backing.ptr&&out>in&&out<in+bytes) {
        for (size_t i=0;i<bytes;++i) out[i]=in[i];
    } else std::memmove(out,in,bytes);
}

static V setElements(Context &c,Object &dst,const V &input,const V &position) {
    if (dst.backing.ptr->immutable) fail("ArrayBuffer is immutable");
    const double pos=std::trunc(c.primitive(position).num());
    if (pos<0) fail("negative offset","RangeError");
    if (dst.invalidView()) fail("typed array is detached or out of bounds");
    // Offset conversion may resize the buffer. Length conversion of the
    // source may resize it again, after the destination length was observed.
    const size_t size=dst.viewLength();
    if (input.empty()) fail("expected an array-like source");
    const auto source=input.ptr?input:c.box(input);
    const bool typed=source.kind(Kind::Typed);
    if (typed&&source.ptr->invalidView()) fail("invalid typed array source");
    const double length=typed?double(source.ptr->viewLength()):
        std::max(0.,std::trunc(c.primitive(c.get({source,V("length")})).num()));
    if (length>size||pos>size-length) fail("source exceeds destination","RangeError");
    const size_t to=std::isnan(pos)?0:size_t(pos);
    if (typed) copyElements(dst,to,*source.ptr,0,size_t(length));
    else for (size_t i=0;i<size_t(length);++i) {
        auto item=c.get({source,V(double(i))});
        // A getter can invalidate or revive the view. Keep reading
        // observable properties even when the destination is detached.
        if (!dst.invalidView()) dst.write(to+i,c.primitive(item));
    }
    return {};
}

} // namespace

V Context::typed(const std::string &name,const V &self,const List &a) {
    auto first=arg(a,0),second=arg(a,1),third=arg(a,2);
    if (name.rfind("Atomics.",0)==0) return atomics(*this,name.substr(8),a);
    if (name.rfind("ArrayBuffer",0)==0||name.rfind("SharedArrayBuffer",0)==0)
        return bufferMethod(*this,name,self,a);
    if (name=="DataView") {
        if (!first.kind(Kind::Buffer)) fail("DataView requires an ArrayBuffer");
        auto out=make(Kind::DataView);
        auto &v=*out.ptr;
        v.offset=count(primitive(second),maxBuffer);
        if (first.ptr->detached) fail("ArrayBuffer is detached");
        auto size=first.ptr->bytes.size();
        if (v.offset>size) fail("invalid view offset","RangeError");
        v.tracking=third.none()&&first.ptr->resizable;
        v.count=third.none()?size-v.offset:count(primitive(third),size-v.offset);
        v.backing=first;
        if (first.ptr->detached) fail("ArrayBuffer is detached");
        if (v.invalidView()) fail("invalid view size","RangeError");
        v.prototype=get({builtin("DataView"),V("prototype")});
        return out;
    }
    if (name.rfind("DataView.",0)==0) return accessView(*this,name,self,a);
    if (name=="typed.order") {
        if (first.type==Tag::Integer)
            return V(binary(Op::Less,{first,second}).truth()?-1.:same(first,second)?0.:1.);
        const double x=first.num(),y=second.num();
        if (std::isnan(x)) return V(std::isnan(y)?0.:1.);
        if (std::isnan(y)) return V(-1.);
        if (x==0&&y==0) return V(double(int(std::signbit(y))-int(std::signbit(x))));
        return V(x<y?-1.:x==y?0.:1.);
    }
    if (name=="TypedArray.from"||name=="TypedArray.of") {
        const bool from=name=="TypedArray.from";
        const bool mapping=from&&!second.none();
        if (mapping&&!callable(second)) fail("expected a typed array callback");
        TypedSource source;
        if (from) source.prepare(*this,first,true);
        const auto size=from?source.size:a.size();
        auto out=create({{self,{}},{V(double(size))}});
        if (!out.kind(Kind::Typed)||out.ptr->invalidView()||out.ptr->viewLength()<size)
            fail("invalid constructed typed array");
        if (out.ptr->backing.ptr->immutable) fail("ArrayBuffer is immutable");
        for (size_t i=0;i<size;++i) {
            step();
            auto item=from?source.take(*this,i):a[i];
            if (mapping) item=invoke(second,third,{item,V(double(i))});
            out.ptr->write(i,primitive(item));
        }
        return out;
    }
    if (name.rfind("typed.",0)==0) {
        if (name=="typed.get [Symbol.toStringTag]") return self.kind(Kind::Typed)?V(self.ptr->name):V{};
        if (!self.kind(Kind::Typed)) fail("invalid typed array receiver");
        auto &v=*self.ptr;
        if (name=="typed.get buffer") return v.backing;
        if (name=="typed.get length") return V(double(v.viewLength()));
        if (name=="typed.get byteLength") return V(double(v.viewLength()*v.width()));
        if (name=="typed.get byteOffset") return V(double(v.invalidView()?0:v.offset));
        if (name=="typed.set") return setElements(*this,v,first,second);
        // subarray passes the original byte offset to the species
        // constructor, which may return an independent valid view.
        if (name!="typed.subarray"&&v.invalidView()) fail("typed array is detached or out of bounds");
        if (name=="typed.values"||name=="typed.entries"||name=="typed.keys")
            return arrayIterator(self,name.substr(6));
        if (v.backing.ptr->immutable&&(name=="typed.fill"||name=="typed.reverse"||
            name=="typed.copyWithin"||name=="typed.sort")) fail("ArrayBuffer is immutable");
        const auto size=v.viewLength();
        if (name=="typed.fill") {
            // Conversion can fail even when the selected interval is empty.
            uint8_t bytes[8];
            saveElement(bytes,v.element,primitive(first));
            const auto start=offset(primitive(second),size,0);
            const auto end=third.none()?size:offset(primitive(third),size,0);
            if (v.invalidView()) fail("invalid typed array");
            const auto limit=std::min(end,v.viewLength()),width=v.width();
            for (size_t i=start;i<limit;++i)
                std::memcpy(v.backing.ptr->bytes.data()+v.offset+i*width,bytes,width);
            return self;
        }
        if (name=="typed.copyWithin") {
            const auto to=offset(primitive(first),size,0);
            const auto from=offset(primitive(second),size,0);
            const auto end=third.none()?size:offset(primitive(third),size,0);
            if (v.invalidView()) fail("invalid typed array");
            const auto live=v.viewLength();
            if (end>from&&to<live&&from<live)
                copyElements(v,to,v,from,std::min({end-from,size-to,live-to,live-from}));
            return self;
        }
        if (name=="typed.with") {
            double index=std::trunc(primitive(first).num());
            if (std::isnan(index)) index=0;
            if (index<0) index+=double(size);
            uint8_t bytes[8];
            saveElement(bytes,v.element,primitive(second));
            if (v.invalidView()) fail("invalid typed array");
            const auto live=v.viewLength();
            if (index<0||index>=double(live)) fail("invalid typed array index","RangeError");
            // Conversion can both mutate and resize the source. Read its
            // current bytes but preserve the original length of the result.
            auto out=typed(format(v.element).name,{}, {V(double(size))});
            copyElements(*out.ptr,0,v,0,std::min(live,size));
            if (index<double(size))
                std::memcpy(out.ptr->backing.ptr->bytes.data()+size_t(index)*v.width(),bytes,v.width());
            return out;
        }
        if (name=="typed.subarray"||name=="typed.slice") {
            const auto start=offset(primitive(first),size,0);
            const auto end=second.none()?size:std::max(start,offset(primitive(second),size,0));
            if (name=="typed.subarray") {
                List bounds{v.backing,V(double(v.offset+start*v.width()))};
                if (!v.tracking||!second.none()) bounds.emplace_back(double(end-start));
                return derivedView(*this,self,std::move(bounds),false);
            }
            auto result=derivedView(*this,self,{V(double(end-start))});
            if (end==start) return result;
            if (v.invalidView()) fail("invalid typed array");
            const auto bound=std::min(end,v.viewLength());
            if (bound<=start) return result;
            copyElements(*result.ptr,0,v,start,bound-start,CopyMode::Slice);
            return result;
        }
        if (name=="typed.map"||name=="typed.filter") {
            if (!callable(first)) fail("expected a typed array callback");
            const bool map=name=="typed.map";
            V out=map?derivedView(*this,self,{V(double(size))}):V{};
            List kept;
            for (size_t i=0;i<size;++i) {
                step();
                auto item=v.read(i);
                auto r=invoke(first,second,{item,V(double(i)),self});
                if (map) out.ptr->write(i,primitive(r));
                else if (r.truth()) kept.push_back(item);
            }
            if (!map) {
                out=derivedView(*this,self,{V(double(kept.size()))});
                for (size_t i=0;i<kept.size();++i) out.ptr->write(i,kept[i]);
            }
            return out;
        }
        if (name=="typed.toReversed"||name=="typed.toSorted") {
            auto copy=typed(format(v.element).name,{}, {self});
            return typed(name=="typed.toReversed"?"typed.reverse":"typed.sort",copy,a);
        }
        if (name=="typed.reverse") {
            const auto width=v.width();
            for (size_t i=0;i<size/2;++i) {
                auto *bytes=v.backing.ptr->bytes.data()+v.offset;
                std::swap_ranges(bytes+i*width,bytes+(i+1)*width,bytes+(size-1-i)*width);
            }
            return self;
        }
        const auto method=name.substr(6);
        if (method=="sort"&&first.none()) return arrayMethod(method,self,{builtin("typed.order")},true);
        return arrayMethod(method,self,a,true);
    }
    const auto base=name.substr(0,name.find('.'));
    for (auto &f:formats) if (base==f.name) {
        size_t n=0;
        TypedSource source;
        if (first.kind(Kind::Buffer)) {
            size_t start=count(primitive(second),maxBuffer);
            if (first.ptr->detached) fail("ArrayBuffer is detached");
            if (start%f.bytes||start>first.ptr->bytes.size()) fail("invalid typed array offset","RangeError");
            if (!third.none()) n=count(primitive(third),maxArray);
            if (first.ptr->detached) fail("ArrayBuffer is detached");
            if (start>first.ptr->bytes.size()) fail("invalid typed array offset","RangeError");
            const size_t available=first.ptr->bytes.size()-start;
            const bool tracking=third.none()&&first.ptr->resizable;
            if (third.none()) {
                if (!tracking&&available%f.bytes) fail("unaligned buffer","RangeError");
                n=available/f.bytes;
            }
            return view(*this,f.kind,first,start,n,tracking);
        } else if (first.kind(Kind::Typed)) {
            if (first.ptr->invalidView()||bigElement(f.kind)!=bigElement(first.ptr->element))
                fail("invalid typed array source");
            n=first.ptr->viewLength();
        } else if (first.ptr) {
            source.prepare(*this,first,false);
            n=source.size;
        } else n=count(first,maxArray);
        if (n>maxArray) throw Limit("typed array too large");
        auto buf=typed("ArrayBuffer",{}, {V(double(n*f.bytes))});
        auto result=view(*this,f.kind,buf,0,n);
        if (first.kind(Kind::Typed)) copyElements(*result.ptr,0,*first.ptr,0,n);
        else for (size_t i=0;i<source.size;++i) result.ptr->write(i,primitive(source.take(*this,i)));
        return result;
    }
    fail("unknown typed array " + name);
}
} // namespace JudasCompiled
