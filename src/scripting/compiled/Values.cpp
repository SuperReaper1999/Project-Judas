#include "Values.h"
#include "Proxy.h"
#include "Errors.h"
#include "BuiltinSignatures.h"
#include "StandardLibrary.h"
#include "../../PerformanceProfiler.h"
#include "Numbers.h"
#include "Integers.h"
#include "Text.h"
#include <algorithm>
#include <charconv>
#include <iterator>
#include <limits>
#include <optional>
#include <cstdlib>
#include <cstdio>
#include <utility>
#include <unordered_set>

namespace JudasCompiled {
using V = Value;
static constexpr auto nanValue = std::numeric_limits<double>::quiet_NaN();
static bool sequence(const V &v) { return v.kind(Kind::Array) || v.kind(Kind::Typed); }
std::optional<size_t> indexOf(const std::string &k) {
    if (k.empty() || k.size() > 10 || (k.size() > 1 && k[0] == '0')) return {};
    size_t value = 0;
    auto end = k.data() + k.size();
    auto result = std::from_chars(k.data(), end, value);
    if (result.ec != std::errc() || result.ptr != end || value >= UINT32_MAX) return {};
    return value;
}
std::string numberText(double n) {
    if (n == 0) return "0";
    if (std::isnan(n)) return "NaN";
    if (!std::isfinite(n)) return n < 0 ? "-Infinity" : "Infinity";
    char buf[128];
    auto end = std::to_chars(buf,buf+sizeof(buf),n,std::chars_format::general).ptr;
    // At a normal binary exponent boundary the spacing below a positive
    // value is half the spacing above. The shortest round-trip string may
    // use the *farther* decimal. The bundled player chooses the nearest
    // decimal at each precision, stopping when fewer digits first fail to
    // round-trip. Even if a still shorter decimal would happen to work.
    int exponent;
    if ((std::abs(n)<1||std::abs(n)>=0x1p53)&&std::frexp(std::abs(n),&exponent)==.5) {
        auto marker=std::find(buf,end,'e');
        if (marker!=end) {
            auto shortest=int(marker-buf)-(n<0);
            if (shortest>1) --shortest; // decimal point
            for (int digits=std::numeric_limits<double>::max_digits10;digits>=shortest;--digits) {
                char candidate[128];
                auto next=std::to_chars(candidate,candidate+sizeof(candidate),n,std::chars_format::general,digits).ptr;
                double rounded=0;
                auto parsed=std::from_chars(candidate,next,rounded);
                if (parsed.ec!=std::errc()||rounded!=n) break;
                end=std::copy(candidate,next,buf);
            }
        }
    }
    std::string out(buf,end);
    const auto e = out.find('e');
    if (e == std::string::npos) return out;
    int exp = std::atoi(out.c_str()+e+1);
    if (exp < -6 || exp >= 21)
        return out.substr(0,e) + (exp >= 0 ? "e+" : "e") + std::to_string(exp);
    auto digits = out.substr(n < 0 ? 1 : 0,e-(n < 0 ? 1 : 0));
    if (digits.size() > 1 && digits[1] == '.') digits.erase(1,1);
    if (exp < 0) digits = "0." + std::string(-exp-1,'0') + digits;
    else if (size_t(exp+1) < digits.size()) digits.insert(exp+1,1,'.');
    else digits.append(exp+1-digits.size(),'0');
    return (n < 0 ? "-" : "") + digits;
}
std::string Value::str() const {
    switch (type) {
    case Tag::Null: return "null";
    case Tag::Symbol: fail("cannot implicitly convert a Symbol to a string");
    case Tag::Number: return numberText(number);
    case Tag::String: case Tag::Integer: return text();
    case Tag::Boolean: return number ? "true" : "false";
    case Tag::Object:
        if (sequence(*this)) {
            static thread_local unsigned nesting = 0;
            if (nesting >= 64) throw Limit("array string conversion too deep");
            struct Guard { unsigned &d; ~Guard(){ --d; } } guard{nesting};
            ++nesting;
            std::string out;
            auto length=kind(Kind::Typed)?ptr->viewLength():ptr->items.size();
            for (size_t i=0; i<length; ++i) {
                if (i) out += ',';
                if (kind(Kind::Typed)) out += ptr->read(i).str();
                else if (!ptr->items[i].empty()) out += ptr->items[i].str();
            }
            return out;
        }
        if (errorObject(*this)) {
            // The binding adapter may log a value outside script execution.
            // Keep this path free of callbacks, including custom accessors.
            auto *name=ptr->own("name");
            auto category=name&&name->value.type==Tag::String?name->value.text():ptr->name;
            auto *message=ptr->own("message");
            if (!message||message->value.type!=Tag::String||message->value.text().empty()) return category;
            return category.empty()?message->value.text():category+": "+message->value.text();
        }
        if (callable(*this) && ptr->source) return std::string(ptr->source->text);
        return callable(*this) ? "function " + ptr->name + "() {\n    [native code]\n}" : "[object Object]";
    default: return "undefined";
    }
}
double Value::num() const {
    if (type==Tag::Integer) fail("cannot convert a BigInt to a number implicitly");
    if (type == Tag::Boolean || type == Tag::Number) return number;
    if (type == Tag::Null) return 0;
    if (empty()) return nanValue;
    return parseNumber(str());
}
uint32_t uint32(double d) {
    if (!std::isfinite(d)) return 0;
    return uint32_t(int64_t(std::fmod(std::trunc(d),4294967296.)));
}
std::string typeName(const V &v) {
    if (v.none()) return "undefined";
    if (v.type == Tag::String) return "string";
    if (v.type == Tag::Symbol) return "symbol";
    if (v.type == Tag::Integer) return "bigint";
    if (v.type == Tag::Number) return "number";
    if (v.type == Tag::Boolean) return "boolean";
    return callable(v) ? "function" : "object";
}
bool owns(const V &v, const std::string &key) {
    if (callable(v) && (key=="name" || key=="length" ||
        (key=="prototype" && v.ptr->flavor==Flavor::Normal))) return true;
    if (v.ptr && v.ptr->own(key)) return true;
    if (sequence(v)) {
        if (key=="length" && v.kind(Kind::Array)) return true;
        if (auto i=indexOf(key)) return v.kind(Kind::Typed)?*i<v.ptr->viewLength():
            *i<v.ptr->items.size() && v.ptr->items[*i].type!=Tag::Hole;
    }
    if (v.stringBox()) return owns(v.unbox(),key);
    if (v.type==Tag::String) {
        if (key=="length") return true;
        if (auto i=indexOf(key)) return *i<size_t(utf16(v.text()).length());
    }
    return false;
}
bool Context::hasProperty(const V &v,const std::string &key) {
    for (auto p=&v;;p=&p->ptr->prototype) {
        if (p->kind(Kind::Proxy)) return ProxyTrap(*this,*p,"has").has(key);
        if (owns(*p,key)) return true;
        if (!p->ptr) return false;
    }
}
bool same(const V &a, const V &b) {
    if (a.none() && b.none()) return true;
    if (a.type!=b.type) return false;
    if (a.type==Tag::String||a.type==Tag::Integer) return a.text()==b.text();
    return a.ptr==b.ptr && a.number==b.number;
}
bool Context::ordinaryInstance(const V &value,const V &ctor) {
    if (!callable(ctor)) return false;
    if (ctor.ptr->flavor==Flavor::Bound)
        return binary(Op::Instance,{value,ctor.ptr->parent.ptr->items[0]}).truth();
    if (!value.ptr) return false;
    const auto proto=get({ctor,V("prototype")});
    if (!proto.ptr) fail("invalid instanceof prototype");
    for (auto q=prototypeOf(value);q.ptr;q=prototypeOf(q)) {
        if (q.ptr==proto.ptr) return true;
        step();
    }
    return false;
}
V Context::binary(Op op, Pair p) {
    const auto &a = p.left, &b = p.right;
    if (op == Op::Strict || op == Op::StrictNe) return V(same(a,b) == (op == Op::Strict));
    if ((a.ptr||b.ptr)&&op!=Op::In&&op!=Op::Instance) {
        const bool equality=op==Op::Loose||op==Op::Ne;
        if (equality && (a.empty()||b.empty()||(a.ptr&&b.ptr))) return V(same(a,b)==(op==Op::Loose));
        const auto hint=op==Op::Add||equality?Hint::Default:Hint::Number;
        if (a.ptr) p.left=primitive(a,hint);
        if (b.ptr) p.right=primitive(b,hint);
    }
    if ((a.type==Tag::Symbol||b.type==Tag::Symbol)&&(op==Op::Loose||op==Op::Ne))
        return V(same(a,b)==(op==Op::Loose));
    if ((a.type==Tag::Integer||b.type==Tag::Integer)&&op!=Op::Instance&&op!=Op::In&&
        !(op==Op::Add&&(a.type==Tag::String||b.type==Tag::String||a.ptr||b.ptr)))
        return integerOperation(op,a,b);
    if (op == Op::Loose || op == Op::Ne) {
        const bool eq = a.empty() || b.empty() ? (a.empty() && b.empty()) :
            (a.type == b.type ? same(a,b) : a.num() == b.num());
        return V(eq == (op == Op::Loose));
    }
    if (op == Op::Add && (a.type == Tag::String || b.type == Tag::String || a.ptr || b.ptr)) {
        auto out = a.str() + b.str();
        if (out.size() > (1u<<24)) throw Limit("compiled string too large");
        return V(std::move(out));
    }
    if (op == Op::Instance) {
        if (b.ptr) {
            auto method=get({b,V(instanceKey)});
            if (!method.empty()) return V(invoke(method,b,{a}).truth());
        }
        if (!callable(b)) fail("invalid instanceof target");
        return V(ordinaryInstance(a,b));
    }
    if (op == Op::In) {
        if (!b.ptr) fail("invalid in target");
        return V(hasProperty(b,keyOf(a)));
    }
    double x = a.num(), y = b.num();
    if (a.type == Tag::String && b.type == Tag::String &&
        (op == Op::Less || op == Op::Le || op == Op::Greater || op == Op::Ge)) {
        x = utf16(a.text()).compare(utf16(b.text()));
        y = 0;
    }
    switch (op) {
    case Op::Add: return V(x+y);
    case Op::Sub: return V(x-y);
    case Op::Mul: return V(x*y);
    case Op::Div: return V(x/y);
    case Op::Mod: return V(std::fmod(x,y));
    case Op::Pow: return V(power(x,y));
    case Op::Less: return V(x<y);
    case Op::Le: return V(x<=y);
    case Op::Greater: return V(x>y);
    case Op::Ge: return V(x>=y);
    case Op::BitAnd: return V(double(int32_t(uint32(x)&uint32(y))));
    case Op::BitOr: return V(double(int32_t(uint32(x)|uint32(y))));
    case Op::Xor: return V(double(int32_t(uint32(x)^uint32(y))));
    case Op::Shl: return V(double(int32_t(uint32(x) << (uint32(y)&31))));
    case Op::Shr: return V(double(int32_t(uint32(x)) >> (uint32(y)&31)));
    case Op::UShr: return V(double(uint32(x) >> (uint32(y)&31)));
    default: throw Limit("invalid generated operation");
    }
}
void Properties::index(size_t offset) {
    const auto mask=buckets.size()-1;
    auto bucket=std::hash<std::string_view>{}(fields[offset].key)&mask;
    while (buckets[bucket]) bucket=(bucket+1)&mask;
    buckets[bucket]=offset+1;
}
void Properties::rebuild(size_t capacity) {
    buckets.assign(capacity,0);
    for (size_t i=0;i<fields.size();++i) index(i);
}
void Properties::push_back(Property field) {
    // Grow before changing the list so an allocation failure cannot leave
    // a field unreachable through the index. Keep small vectors unindexed.
    if (buckets.empty()) {
        if (fields.size()>=12) rebuild(32);
    } else if (fields.size()>=buckets.size()/2) rebuild(buckets.size()*2);
    fields.push_back(std::move(field));
    if (!buckets.empty()) index(fields.size()-1);
}
void Properties::erase(std::vector<Property>::iterator i) {
    fields.erase(i);
    if (!buckets.empty()) rebuild(buckets.size());
}
Property *Properties::find(std::string_view key,bool restricted) {
    if (buckets.empty()) {
        for (auto &p:fields) if (p.restricted==restricted&&p.key==key) return &p;
    } else {
        const auto mask=buckets.size()-1;
        auto bucket=std::hash<std::string_view>{}(key)&mask;
        while (const auto offset=buckets[bucket]) {
            auto &p=fields[offset-1];
            if (p.restricted==restricted&&p.key==key) return &p;
            bucket=(bucket+1)&mask;
        }
    }
    return nullptr;
}
void Object::store(const std::string &key, V value, bool visible, bool restricted) {
    if (auto *p = own(key,restricted)) { p->value = std::move(value); return; }
    properties.push_back({key,std::move(value),{},{},visible,restricted});
}

ObjectRef ObjectRef::pin(Object *object) {
    return ObjectRef(&object->owners);
}
void ObjectRef::dispose(Count *count) noexcept {
    if (!count->object) { delete static_cast<Text *>(count); return; }
    // A script can build a long list without nesting a single call. Reuse
    // the dead handle as a link, so destruction needs neither recursion
    // nor a heap allocation. No reference can lock it after the last owner.
    static thread_local Object *pending=nullptr;
    static thread_local bool draining=false;
    auto *object=count->object;
    object->observers.reset();
    count->object=pending;
    pending=object;
    if (draining) return;
    draining=true;
    while (pending) {
        auto *dead=pending;
        pending=dead->owners.object;
        delete dead;
    }
    draining=false;
}
WeakObject::WeakObject(const ObjectRef &ref) {
    if (!ref) return;
    if (!ref->observers) ref->observers=std::make_shared<Object *>(ref.get());
    token=ref->observers;
}
ObjectRef WeakObject::lock() const {
    auto owner=token.lock();
    return owner?ObjectRef::pin(*owner):ObjectRef{};
}
void ObjectTable::remove(Object *object) {
    auto *last=live.back();
    live[object->entry]=last;
    last->entry=object->entry;
    live.pop_back();
    object->table=nullptr;
}
ObjectTable::~ObjectTable() {
    // Also detach surviving handles if context construction throws.
    for (auto *object:live) object->table=nullptr;
}
Object::~Object() {
    if (table) table->remove(this);
}

Context::Context() {
    objectProto = make();
    functionProto = builtin("function.empty");
    arrayProto = make(Kind::Array);
    arrayProto.ptr->prototype = objectProto;
    global = make();
    install();
}
Context::~Context() {
    // A context exclusively owns its graph, including cyclic project modules.
    while (!objects.live.empty()) {
        auto v=ObjectRef::pin(objects.live.back());
        objects.remove(v.get());
        v->edges([](V &edge){ edge = {}; });
    }
}
void Context::begin(unsigned budget) {
    if (depth) return;
    // A successful dereference keeps the target until the next script job.
    weakRoots.clear();
    ticks = 0;
    if (budget) limit = size_t(budget)*100;
    if (registrations < nextCollection) return;
    // Preserve the bounded cycle-check cadence even in callbacks which
    // create many transient values but leave the live count unchanged.
    registrations=objects.live.size();
    if (registrations>=cycleThreshold||++sweeps>=8) collect();
    else nextCollection=registrations+std::max<size_t>(2048,registrations/2);
}
void Context::collect() {
    JUDAS_PROFILE_SCOPE("Compiled script cycle collection");
    JUDAS_PROFILE_COUNTER("Compiled objects examined", objects.live.size(), ProfileCounterMode::Sum);
    const auto before=objects.live.size();
    JUDAS_PROFILE_COUNTER("Compiled objects still referenced", before, ProfileCounterMode::Sum);
    bool weak=false;
    for (auto *o:objects.live) {
        o->internal=0;
        o->marked=false;
        weak|=bool(o->weak);
    }
    for (auto *o:objects.live)
        o->edges([](const V &e){ if (auto *target=e.ptr.get()) ++target->internal; });
    // Counting and ordinary marking never remove a reference. Pin only
    // the unreachable objects immediately before severing any edges.
    std::vector<ObjectRef> pinned;
    if (weak) {
        // Weak tracing can erase entries while visiting the live graph.
        // Its external-root test discounts one pin on every object.
        pinned.reserve(before);
        for (auto *o:objects.live) pinned.push_back(ObjectRef::pin(o));
        traceWeak(pinned);
    } else {
        std::vector<Object*> work;
        work.reserve(before);
        const auto mark=[&](Object *o) {
            if (!o||o->marked) return;
            o->marked=true;
            work.push_back(o);
        };
        for (auto *o:objects.live) if (o->owners.strong>o->internal) mark(o);
        for (size_t i=0;i<work.size()&&work.size()<before;++i)
            work[i]->edges([&](const V &e){ mark(e.ptr.get()); });
        if (work.size()<before) {
            pinned.reserve(before-work.size());
            for (auto *o:objects.live) if (!o->marked) pinned.push_back(ObjectRef::pin(o));
        }
    }
    for (auto &o:pinned) if (!o->marked) o->edges([](V &e){ e={}; });
    pinned.clear();
    registrations=objects.live.size();
    JUDAS_PROFILE_COUNTER("Compiled objects in unreachable cycles", before-registrations, ProfileCounterMode::Sum);
    nextCollection = cycleThreshold = registrations + std::max<size_t>(2048,registrations/2);
    sweeps = 0;
}
V Context::make(Kind k) {
    if (registrations >= 131072) {
        collect();
        if (registrations >= 131072) throw Limit("compiled object allocation limit");
    }
    V v(Tag::Object);
    v.ptr = ObjectRef::pin(new Object);
    v.ptr->kind = k;
    v.ptr->prototype = k == Kind::Array ? arrayProto : objectProto;
    v.ptr->entry=objects.live.size();
    objects.live.push_back(v.ptr.get());
    v.ptr->table=&objects;
    ++registrations;
    return v;
}
V Context::literal(std::string_view text,unsigned hint) {
    auto &saved=literals[hint%literals.size()];
    if (saved.type!=Tag::String||saved.text()!=text) saved=V(std::string(text));
    return saved;
}
V Context::array(List items) {
    if (items.size() > maxArray) throw Limit("array too large");
    auto v = make(Kind::Array);
    v.ptr->items = std::move(items);
    return v;
}
V Context::scope(const V &parent, unsigned size) {
    auto f = make(Kind::Scope);
    f.ptr->items.resize(size);
    f.ptr->parent = parent;
    return f;
}
V Context::methodScope(const V &parent,const V &home) {
    auto f=scope(parent,1);
    f.ptr->items[0]=home;
    return f;
}
V Context::nextIteration(const V &frame) {
    auto next = scope(frame.ptr->parent,0);
    next.ptr->items = frame.ptr->items;
    return next;
}
V Context::arguments(const List &args) {
    auto v=make(Kind::Arguments);
    for (size_t i=0;i<args.size();++i) v.ptr->store(std::to_string(i),args[i]);
    v.ptr->store("length",V(double(args.size())),false);
    return v;
}
List Context::arrayLike(const V &v) {
    if (!v.ptr) fail("expected an array-like object");
    if (v.kind(Kind::Typed)) return values(v);
    const auto count=arrayLength(*this,v);
    List out;
    out.reserve(size_t(count));
    for (size_t i=0;i<size_t(count);++i) out.push_back(get({v,V(std::to_string(i))}));
    return out;
}
V Context::function(Code code, const V &scope, const std::string &name, size_t arity, Flavor flavor) {
    V f = make(Kind::Function);
    if (functionProto.ptr) f.ptr->prototype=functionProto;
    f.ptr->code = code;
    f.ptr->parent = scope;
    f.ptr->name = name;
    f.ptr->arity = arity;
    f.ptr->flavor = flavor;
    return f;
}
V Context::builtin(const std::string &name) {
    auto [i,inserted] = builtins.try_emplace(name);
    if (inserted) {
        auto spec=signature(name);
        i->second = function(nullptr,{},spec.name,spec.arity);
        i->second.ptr->builtin = name;
    }
    return i->second;
}
V Context::klass(Code code, const V &scope, const V &base, const std::string &name,size_t arity) {
    auto ctor = function(code,scope,name,arity,Flavor::Class), proto = make();
    if (!base.none()&&!base.ptr&&base.type!=Tag::Null) fail("invalid superclass");
    if (base.type==Tag::Null) proto.ptr->prototype={};
    if (base.ptr) {
        if (!callable(base)) fail("invalid superclass");
        ctor.ptr->prototype = base;
        proto.ptr->prototype = get({base,V("prototype")});
    }
    ctor.ptr->store("prototype",proto,false);
    ctor.ptr->own("prototype")->writable=false;
    ctor.ptr->own("prototype")->configurable=false;
    proto.ptr->store("constructor",ctor,false);
    return ctor;
}
void Context::define(const V &obj, const std::string &key, V value, char mode, bool visible, bool restricted) {
    if (!obj.ptr || (!restricted&&obj.ptr->frozen)) fail("invalid property definition");
    auto *field=obj.ptr->own(key,restricted);
    if (!field) {
        if (!restricted&&!obj.ptr->extensible) fail("object is not extensible");
        obj.ptr->properties.push_back({key,{}, {}, {},visible,restricted});
        field=&obj.ptr->properties.back();
    } else {
        if (!field->configurable) fail("cannot redefine property "+key);
        if (mode=='v'||!field->accessor) *field={key,{}, {}, {},visible,restricted};
    }
    if (mode=='v') field->value=canonical(std::move(value));
    else {
        field->accessor=true;
        (mode=='g'?field->getter:field->setter)=std::move(value);
    }
}

namespace {
Property *namedField(Context &c,Object &object,std::string_view key,unsigned site) {
    auto &fields=object.properties;
    if (fields.empty()) return nullptr;
    auto &hint=c.fieldHints[(site+fields.size()*37)%c.fieldHints.size()];
    if (hint<fields.size()&&!fields[hint].restricted&&fields[hint].key==key) return &fields[hint];
    auto *found=object.own(key);
    if (found) hint=static_cast<uint16_t>(found-&fields[0]);
    return found;
}
}
V Context::readNamed(const V &receiver,std::string_view key,unsigned site,bool safe) {
    // Only identifiers reach here. Indexed reads, private names, symbols,
    // exotic objects and accessors keep the complete reference semantics.
    auto *p=receiver.ptr.get();
    if (p) {
        for (;p;p=p->prototype.ptr.get()) {
            if (p->kind==Kind::Array) {
                if (key=="length") return V(double(p->items.size()));
            } else if (p->kind!=Kind::Plain) break;
            if (auto *field=namedField(*this,*p,key,site)) {
                if (!field->accessor) return field->value;
                break;
            }
        }
        if (!p) return {};
    }
    return get({receiver,V(std::string(key))},safe);
}
V NamedRef::read(Context &c) const {
    return c.readNamed(receiver,key,site);
}
V NamedRef::write(Context &c,V value) const {
    if (receiver.kind(Kind::Plain)&&!receiver.ptr->frozen) {
        auto *field=namedField(c,*receiver.ptr,key,site);
        if (field&&field->writable&&!field->accessor) {
            field->value=canonical(std::move(value));
            return field->value;
        }
    }
    return c.put({{receiver,V(std::string(key))},std::move(value)});
}
V NamedRef::update(Context &c,double d,bool post) const {
    auto old=toNumeric(c.primitive(read(c)));
    auto value=write(c,increment(old,d));
    return post?old:value;
}
Target Context::namedMember(V receiver,std::string_view key,unsigned site,bool safe) {
    // Take the receiver by value before a getter can replace its binding.
    return {readNamed(receiver,key,site,safe),std::move(receiver)};
}
V Context::get(const Ref &ref, bool safe, const V *receiver) {
    const V &v = ref.receiver;
    if (v.empty()) {
        if (safe || v.type == Tag::Optional) return optional;
        fail("cannot read '" + keyOf(ref.key) + "' of " + v.str());
    }
    if (!ref.restricted && ref.key.type == Tag::Number && v.ptr) {
        const double n = ref.key.number;
        if (n >= 0 && n < maxArray && n == std::trunc(n)) {
            const auto i = size_t(n);
            if (v.kind(Kind::Typed)) return v.ptr->read(i);
            if (v.kind(Kind::Array) && i < v.ptr->items.size() && v.ptr->items[i].type != Tag::Hole)
                return v.ptr->items[i];
        }
    }
    // Constant property names are already keys. Avoid stringifying them on
    // every access, including prototype lookups from generated C++.
    std::string converted;
    const auto &k = ref.key.type == Tag::String ? ref.key.text() : (converted = keyOf(ref.key));
    if (ref.restricted) {
        for (auto p=v.ptr; p; p=p->prototype.ptr) if (auto *field=p->own(k,true)) {
            if (callable(field->getter)) return invoke(field->getter,receiver?*receiver:v,{});
            return field->value;
        }
        fail("private member is unavailable on this receiver");
    }
    if (v.kind(Kind::Proxy)) return ProxyTrap(*this,v,"get").read(k,receiver?*receiver:v);
    if (v.kind(Kind::Arguments) && (k=="callee" || k=="caller"))
        fail("restricted arguments property");
    if (callable(v) && !v.ptr->own(k)) {
        if (k=="name") return V(v.ptr->name);
        if (k=="length") return V(double(v.ptr->arity));
        if (k=="prototype" && v.ptr->flavor==Flavor::Normal) {
            // Only functions used as constructors need this cyclic graph.
            auto proto=make();
            proto.ptr->store("constructor",v,false);
            v.ptr->store("prototype",proto,false);
            v.ptr->own("prototype")->configurable=false;
            return proto;
        }
    }
    if (v.stringBox() && owns(v.unbox(),k)) return get({v.unbox(),V(k)},false,receiver);
    if (v.type == Tag::String) {
        if (k == "length") return V(double(utf16(v.text()).length()));
        if (auto index=indexOf(k)) {
            auto s=utf16(v.text());
            return *index<size_t(s.length()) ? V(utf8(s.tempSubString(int32_t(*index),1))) : V{};
        }
    }
    if (v.kind(Kind::Typed)) {
        if (auto index=indexOf(k)) return v.ptr->read(*index);
    } else if (v.kind(Kind::Array)) {
        if (k == "length") return V(double(v.ptr->items.size()));
        if (auto index=indexOf(k); index && *index<v.ptr->items.size() && v.ptr->items[*index].type!=Tag::Hole)
            return v.ptr->items[*index];
    }
    for (auto p=v.ptr; p; p=p->prototype.ptr) {
        if (p->kind==Kind::Proxy) {
            V proxy(Tag::Object);
            proxy.ptr=p;
            return ProxyTrap(*this,proxy,"get").read(k,receiver?*receiver:v);
        }
        if (p!=v.ptr&&p->kind==Kind::Array) {
            if (k=="length") return V(double(p->items.size()));
            if (auto index=indexOf(k); index&&*index<p->items.size()&&p->items[*index].type!=Tag::Hole)
                return p->items[*index];
        }
        if (auto *field = p->own(k)) {
            if (callable(field->getter)) return invoke(field->getter,receiver?*receiver:v,{});
            return field->value;
        }
    }
    return method(v,k);
}
V Context::put(Write w) {
    const auto &v = w.ref.receiver;
    auto value = canonical(std::move(w.value));
    // An existing dense element has no setter or prototype dispatch.
    // Keep sparse slots, descriptors, length changes and coercions on set().
    if (!w.ref.restricted && w.ref.key.type==Tag::Number && v.ptr && !v.ptr->frozen) {
        const double n=w.ref.key.number;
        if (n>=0 && n<maxArray && n==std::trunc(n)) {
            auto i=size_t(n);
            if (v.kind(Kind::Array) && i<v.ptr->items.size() && v.ptr->items[i].type!=Tag::Hole) {
                v.ptr->items[i]=value;
                return value;
            }
            if (v.kind(Kind::Typed) && i<v.ptr->viewLength() && value.type==Tag::Number) {
                v.ptr->write(i,value);
                return value;
            }
        }
    }
    std::string converted;
    const auto &k=w.ref.key.type==Tag::String?w.ref.key.text():(converted=keyOf(w.ref.key));
    if (w.ref.restricted) {
        for (auto p=v.ptr; p; p=p->prototype.ptr) if (auto *field=p->own(k,true)) {
            if (callable(field->setter)) invoke(field->setter,v,{value});
            else if (p==v.ptr && !callable(field->getter)) field->value=value;
            else fail("private member is read-only");
            return value;
        }
        fail("private member is unavailable on this receiver");
    }
    // The bundled player ignores direct element assignments on immutable
    // views. Reflect.set still reports the unsuccessful write.
    if (v.kind(Kind::Typed)&&v.ptr->backing.ptr->immutable&&indexOf(k)) return value;
    if (!set(v,k,value,v)) fail("cannot write property " + k);
    return value;
}
V Context::update(const Ref &r, double d, bool post) {
    auto old=toNumeric(primitive(get(r)));
    auto value=put({r,increment(old,d)});
    return post?old:value;
}
V Context::invoke(const V &fn, V self, const List &args,const V *construct) {
    V target = fn;
    if (!callable(target)) fail("attempted to call " + target.str());
    if (target.ptr->flavor==Flavor::Class && !construct) fail("class constructor requires new");
    if (depth >= maxDepth) throw Limit("compiled script call depth exceeded");
    struct Depth { unsigned &n; ~Depth(){--n;} } guard{depth};
    calling[depth]=&target;
    constructing[depth]=construct;
    locations[depth++] = nullptr;
    step();
    try {
        if (target.kind(Kind::Proxy))
            return ProxyTrap(*this,target,construct?"construct":"apply").invoke(self,args,construct);
        if (target.ptr->code) return canonical(target.ptr->code(*this,target.ptr->parent,self,args));
        if (!target.ptr->builtin.empty()) return dispatch(target.ptr->builtin,self,args);
        fail("unregistered native function");
    } catch (const Fault &fault) {
        if (!fault.category) throw;
        throw Fault{caught(fault),nullptr,fault.reported};
    }
}
V Context::call(const Call &call) {
    if (call.target.fn.type == Tag::Optional) return optional;
    at(call.site);
    if (!callable(call.target.fn)) fail("attempted to call "+typeName(call.target.fn));
    return invoke(call.target.fn,call.target.self,call.args);
}
V Context::create(const Call &call,const V &target) {
    auto fn = call.target.fn;
    auto actual = call.args;
    auto ctor = target.none()?fn:target;
    at(call.site);
    if (!callable(ctor) || ctor.ptr->flavor==Flavor::Method) fail("invalid new target");
    while (fn.kind(Kind::Function) && fn.ptr->flavor==Flavor::Bound) {
        const auto &state=fn.ptr->parent.ptr->items;
        const auto &prefix=state[1].ptr->items;
        if (prefix.size()+actual.size()>maxArray) throw Limit("argument limit exceeded");
        if (!prefix.empty()) actual.insert(actual.begin(),prefix.begin()+1,prefix.end());
        auto inner=state[0];
        if (same(ctor,fn)) ctor=inner;
        fn=std::move(inner);
        step();
    }
    if (!callable(fn) || fn.ptr->flavor==Flavor::Method) fail("invalid constructor");
    if (fn.kind(Kind::Proxy))
        return ProxyTrap(*this,fn,"construct").invoke({},actual,&ctor);
    V self = make();
    V proto = get({ctor,V("prototype")});
    if (proto.ptr) self.ptr->prototype = proto;
    auto result = invoke(fn,self,actual,&ctor);
    return result.ptr ? result : self;
}
V Context::superCall(const Call &call) {
    at(call.site);
    auto ctor=newTarget();
    if (!callable(ctor)) fail("super called outside a constructor","ReferenceError");
    auto value=invoke(call.target.fn,call.target.self,call.args,&ctor);
    return value.ptr?value:call.target.self;
}
void Context::initializeSuper(V &receiver,const Call &call) {
    auto object=superCall(call);
    if (receiver.type!=Tag::Uninitialized) fail("Super constructor called twice","ReferenceError");
    receiver=std::move(object);
}
V Context::finishDerived(Pair result) {
    if (result.left.ptr) return result.left;
    if (!result.left.none()) fail("derived constructor must return an object or undefined");
    return initialized(result.right,"this");
}
Target Context::member(const Ref &ref, bool safe) {
    return {get(ref,safe),ref.receiver};
}
Target SuperRef::member(Context &c) const {
    return {c.get({base,V(key)},false,&self),self};
}
V SuperRef::write(Context &c,V value) const {
    value=canonical(std::move(value));
    if (!c.set(base,key,value,self)) fail("cannot write property "+key);
    return value;
}
V SuperRef::update(Context &c,double d,bool post) const {
    auto old=toNumeric(c.primitive(member(c).fn));
    auto value=write(c,increment(old,d));
    return post?old:value;
}
V Context::caught(const Fault &fault) {
    return fault.category?makeError(fault.category,fault.value):fault.value;
}
V Context::literalIndex(const LiteralIndex &read) {
    // A present own element cannot observe its temporary container. Other
    // keys can run an inherited getter which must see a real array as this.
    const auto &key=read.key;
    if (key.type==Tag::Number && key.number>=0 && key.number<read.items.size() &&
        std::trunc(key.number)==key.number) return read.items.begin()[size_t(key.number)];
    return get({array(List(read.items)),key});
}
V Context::globalValue(const std::string &key) {
    if (auto *field=global.ptr->own(key); field && !field->accessor) return field->value;
    return get({global,V(key)});
}
V Context::import(const std::string &name) {
    auto i=modules.find(name);
    if (i==modules.end()) fail("module unavailable: " + name);
    return i->second;
}
void Object::removed(size_t index,bool all) {
    cursors.erase(std::remove_if(cursors.begin(),cursors.end(),[&](const auto &w){
        auto cursor=w.lock();
        if (!cursor || cursor->backing.ptr.get()!=this) return true;
        if (all) cursor->offset=0;
        else if (cursor->offset>index) --cursor->offset;
        return false;
    }),cursors.end());
}
V Context::iterator(const V &v, const std::string &mode) {
    if (v.kind(Kind::Iterator) && mode.empty()) return v;
    if (v.kind(Kind::Arguments)) return iterator(array(arrayLike(v)),mode);
    if (v.stringBox()&&!mode.empty()) return iterator(v.unbox(),mode);
    if (mode.empty()) return externalIterator(v,get({v,V(iteratorKey)}));
    if (v.kind(Kind::Typed)&&v.ptr->invalidView()) fail("invalid typed array iterator");
    if (!v.ptr && v.type!=Tag::String)
        fail("value is not iterable");
    auto it=make(Kind::Iterator);
    it.ptr->backing=v;
    auto tag=v.kind(Kind::Map)?"Map Iterator":v.kind(Kind::Set)?"Set Iterator":
        v.type==Tag::String?"String Iterator":"Array Iterator";
    it.ptr->prototype=cursorPrototype(*this,tag);
    it.ptr->builtin=it.ptr->prototype.ptr->own("next")->value.ptr->builtin;
    if (v.kind(Kind::Map) || v.kind(Kind::Set)) {
        if (v.ptr->cursors.size()>=64) v.ptr->removed(maxArray);
        v.ptr->cursors.emplace_back(it.ptr);
    }
    it.ptr->name=mode.empty()?(v.kind(Kind::Map)?"entries":"values"):mode;
    return it;
}
V Context::externalIterator(const V &object,const V &method) {
    if (!callable(method)) fail("value is not iterable");
    if (method.ptr->builtin=="iterate.values") return iterator(object,"values");
    if (method.ptr->builtin=="iterate.entries") return iterator(object,"entries");
    auto cursor=invoke(method,object,{});
    if (!cursor.ptr) fail("iterator must be an object");
    if (cursor.kind(Kind::Iterator)) return cursor;
    auto it=make(Kind::Iterator);
    it.ptr->name="external";
    it.ptr->backing=cursor;
    it.ptr->items.push_back(get({cursor,V("next")}));
    return it;
}
V Context::enumerate(const V &object) {
    // Snapshot keys once. Suppress inherited duplicates even when the
    // nearer property is non-enumerable. advance() checks for deletions.
    auto it=make(Kind::Iterator);
    it.ptr->name="for-in";
    if (object.empty()) return it;
    it.ptr->backing=object;
    std::unordered_set<std::string> seen;
    for (auto current=object;;current=prototypeOf(current)) {
        if (current.empty()) break;
        const auto *p=&current;
        for (const auto &key:keys(*p,false)) {
            if (!seen.insert(key).second) continue;
            if (seen.size()>maxArray) throw Limit("enumeration size limit");
            if (p->kind(Kind::Proxy)) {
                auto d=descriptor(*p,key);
                if (!d||!d->visible) continue;
            } else if (p->ptr) {
                if (auto *prop=p->ptr->own(key); prop && !prop->visible) continue;
            }
            if (key=="length" && (p->kind(Kind::Array)||p->type==Tag::String)) continue;
            it.ptr->items.emplace_back(key);
        }
        if (!p->ptr || (!p->kind(Kind::Proxy)&&!p->ptr->prototype.ptr)) break;
        step();
    }
    return it;
}
V Context::omit(const V &object,const List &excluded) {
    auto out=make();
    for (auto &key:keys(object,true,true)) {
        if (std::none_of(excluded.begin(),excluded.end(),[&](const V &k){return k.text()==key;}))
            define(out,key,get({object,V(key)}));
    }
    return out;
}
bool Context::advance(const V &it, V &value) {
    if (!it.kind(Kind::Iterator)) fail("invalid iterator receiver");
    auto &obj=*it.ptr;
    auto &input=obj.backing;
    if (input.none()) return false;
    if (obj.name=="match-all") return nextMatch(it,value);
    if (obj.name=="external") {
        try {
            auto result=invoke(obj.items[0],input,{});
            if (!result.ptr) fail("iterator result must be an object");
            if (!get({result,V("done")}).truth()) {
                value=get({result,V("value")});
                return true;
            }
        } catch (...) {
            input={};
            throw;
        }
    } else if (obj.name=="for-in") {
        while (obj.offset<obj.items.size()) {
            const auto &key=obj.items[obj.offset++];
            if (hasProperty(input,key.text())) { value=key; return true; }
        }
    } else if (input.ptr&&!sequence(input)&&!input.kind(Kind::Map)&&!input.kind(Kind::Set)) {
        auto receiver=input;
        if (obj.offset<arrayLength(*this,receiver)) {
            V key(double(obj.offset++));
            if (obj.name=="keys") value=key;
            else {
                auto item=get({receiver,key});
                value=obj.name=="entries"?array({key,item}):item;
            }
            return true;
        }
    } else if (input.type==Tag::String) {
        if (obj.offset<input.text().size()) {
            // Code point iteration differs from UTF-16 indexed property access.
            const size_t start=obj.offset++;
            while (obj.offset<input.text().size() && (uint8_t(input.text()[obj.offset])&0xc0)==0x80) ++obj.offset;
            value=V(input.text().substr(start,obj.offset-start));
            return true;
        }
    } else {
        const auto &items=input.ptr->items;
        const bool map=input.kind(Kind::Map), set=input.kind(Kind::Set), typed=input.kind(Kind::Typed);
        if (typed&&input.ptr->invalidView()) fail("typed array changed during iteration");
        const size_t size=typed?input.ptr->viewLength():items.size()/(map?2:1);
        if (obj.offset<size) {
            const auto i=obj.offset++;
            auto key=map?items[2*i]:set?items[i]:V(double(i));
            if (obj.name=="keys") { value=key; return true; }
            auto x=map?items[2*i+1]:typed?input.ptr->read(i):
                (input.ptr->indexed||items[i].type==Tag::Hole)?get({input,V(std::to_string(i))}):items[i];
            value=obj.name=="entries"?array({key,x}):x;
            return true;
        }
    }
    input={};
    return false;
}
List Context::values(const V &v) {
    if (v.kind(Kind::Array)&&!v.ptr->own(iteratorKey)&&v.ptr->prototype.ptr==arrayProto.ptr&&
            arrayProto.ptr->own(iteratorKey)&&same(arrayProto.ptr->own(iteratorKey)->value,builtin("iterate.values"))&&
            !v.ptr->indexed&&!arrayProto.ptr->indexed&&!objectProto.ptr->indexed) {
        auto copy=v.ptr->items;
        for (auto &item:copy) if (item.type==Tag::Hole) item={};
        return copy;
    }
    List result;
    auto it=iterator(v);
    V item;
    while (advance(it,item)) {
        if (result.size()>=maxArray) throw Limit("iterator size limit");
        result.push_back(item);
    }
    return result;
}
bool Context::canForward(const List &args,size_t prefix) const {
    if (args.size()<prefix||args.size()>maxArray||arrayProto.ptr->indexed||objectProto.ptr->indexed)
        return false;
    const auto *method=arrayProto.ptr->own(iteratorKey);
    return method&&!method->accessor&&method->value.kind(Kind::Function)&&
           method->value.ptr->builtin=="iterate.values";
}
void Context::append(List &out, const V &iterable) {
    // The reference spread instruction first checks for the default array
    // iterator, then obtains the iterator. Both lookups are observable on a
    // getter or proxy. Keep the ordinary data-only array fast path.
    if (!iterable.kind(Kind::Array)||iterable.ptr->own(iteratorKey)||
        iterable.ptr->prototype.ptr!=arrayProto.ptr||
        (arrayProto.ptr->own(iteratorKey)&&arrayProto.ptr->own(iteratorKey)->accessor))
        (void)get({iterable,V(iteratorKey)});
    auto v=values(iterable);
    if (out.size()+v.size()>maxArray) throw Limit("argument limit exceeded");
    if (out.empty()) out=std::move(v);
    else out.insert(out.end(),std::make_move_iterator(v.begin()),std::make_move_iterator(v.end()));
}
std::vector<std::string> Context::keys(const V &v, bool enumerable, bool allKeys) {
    if (v.empty()) fail("missing object");
    if (v.kind(Kind::Proxy)) return ProxyTrap(*this,v,"ownKeys").keys(v,enumerable,allKeys);
    std::vector<std::string> result;
    if (v.stringBox()) result=keys(v.unbox(),enumerable);
    if (sequence(v) || v.type == Tag::String) {
        auto count = v.kind(Kind::Typed) ? v.ptr->viewLength() : (v.ptr ? v.ptr->items.size() : size_t(utf16(v.text()).length()));
        for (size_t i=0;i<count;++i)
            if (!v.kind(Kind::Array) || v.ptr->items[i].type!=Tag::Hole) result.push_back(std::to_string(i));
        if (!enumerable && !v.kind(Kind::Typed)) result.emplace_back("length");
    }
    if (v.ptr) for (auto &p : v.ptr->properties) if (!p.restricted&&!symbolKey(p.key)&&(p.visible||!enumerable)) result.push_back(p.key);
    if (!sequence(v)||v.ptr->indexed) std::stable_sort(result.begin(),result.end(),[](const auto &a,const auto &b){
        return indexOf(a).value_or(UINT32_MAX)<indexOf(b).value_or(UINT32_MAX);
    });
    if (allKeys&&v.ptr) for (auto &p:v.ptr->properties)
        if (!p.restricted&&symbolKey(p.key)&&(p.visible||!enumerable)) result.push_back(p.key);
    return result;
}
void Context::spread(const V &out, const V &from) {
    if (!from.empty()) for (auto &k : keys(from,true,true)) define(out,k,get({from,V(k)}));
}
uint32_t Context::atom(const std::string &key) {
    if (atoms.size()>=262144) throw Limit("property name limit exceeded");
    auto [it,inserted] = atomIds.emplace(key,uint32_t(atoms.size()));
    if (inserted) atoms.push_back(key);
    return it->second;
}
} // namespace JudasCompiled
