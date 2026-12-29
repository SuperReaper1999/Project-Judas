#include "Values.h"
#include "Proxy.h"
#include "Generators.h"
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
#include <new>
#include <type_traits>
#include <optional>
#include <cstdlib>
#include <cstdio>
#include <utility>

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
std::optional<size_t> typedIndexOf(const std::string &key) {
    if (auto i=indexOf(key)) return i;
    // The legacy runtime recognises canonical decimal spellings, -0 and
    // infinities, but its atom classifier treats NaN as an ordinary name.
    if (key=="-0"||key=="Infinity"||key=="-Infinity") return SIZE_MAX;
    const size_t first=!key.empty()&&key[0]=='-'?1:0;
    // At most a sign, "0.", five leading fractional zeros and 17 digits.
    if (key.size()<=first||key.size()>25||key[first]<'0'||key[first]>'9') return {};
    if (numberText(parseNumber(key))==key) return SIZE_MAX;
    return {};
}
std::string numberText(double n,bool scientific) {
    if (n == 0) return scientific?"0e+0":"0";
    if (std::isnan(n)) return "NaN";
    if (!std::isfinite(n)) return n < 0 ? "-Infinity" : "Infinity";
    // Safe integers have an exact decimal spelling without an exponent.
    // Keep fractional, scientific and rounded large values on the general path.
    if (!scientific && std::abs(n)<0x1p53 && std::trunc(n)==n)
        return std::to_string(static_cast<int64_t>(n));
    char buf[128];
    const auto style=scientific?std::chars_format::scientific:std::chars_format::general;
    auto end = std::to_chars(buf,buf+sizeof(buf),n,style).ptr;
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
                auto next=std::to_chars(candidate,candidate+sizeof(candidate),n,style,digits-int(scientific)).ptr;
#if defined(__ANDROID__) || defined(JUDAS_TEST_ANDROID_DECIMAL)
                if (parseNumber(std::string(candidate,next))!=n) break;
#else
                double rounded=0;
                auto parsed=std::from_chars(candidate,next,rounded);
                if (parsed.ec!=std::errc()||rounded!=n) break;
#endif
                end=std::copy(candidate,next,buf);
            }
        }
    }
    std::string out(buf,end);
    const auto e = out.find('e');
    if (e == std::string::npos) return out;
    int exp = std::atoi(out.c_str()+e+1);
    if (scientific || exp < -6 || exp >= 21)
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
    if (v.kind(Kind::Typed)) if (auto i=typedIndexOf(key)) return *i<v.ptr->viewLength();
    if (v.kind(Kind::Function) && ((key=="name"&&v.ptr->initialName) ||
        (key=="length"&&v.ptr->initialLength) ||
        (key=="prototype" && v.ptr->flavor==Flavor::Normal))) return true;
    if (v.ptr && v.ptr->own(key)) return true;
    if (v.kind(Kind::Array)) {
        if (key=="length") return true;
        if (auto i=indexOf(key)) return *i<v.ptr->items.size() && v.ptr->items[*i].type!=Tag::Hole;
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
        if (p->kind(Kind::Typed)) {
            if (auto i=typedIndexOf(key)) return *i<p->ptr->viewLength();
            if (p->ptr->own(key)) return true;
        } else if (owns(*p,key)) return true;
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
        // Numeric operators convert the left side before touching a right
        // object's conversion hooks. Addition and comparisons need both
        // primitive values before deciding on string vs numeric semantics.
        if (b.ptr&&a.type==Tag::Symbol&&hint==Hint::Number&&
            op!=Op::Less&&op!=Op::Le&&op!=Op::Greater&&op!=Op::Ge)
            (void)toNumeric(a);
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
        if (a.type==Tag::PrivateName) {
            const auto *p=b.ptr->own(a.text(),true);
            // The bundled reference resolves accessor membership through
            // its getter. A setter-only name can be written but tests false.
            return V(p&&(!p->accessor||callable(p->getter)));
        }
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
    const auto mask=capacity-1;
    auto bucket=std::hash<std::string_view>{}(fields[offset].key)&mask;
    while (buckets[bucket]) bucket=(bucket+1)&mask;
    buckets[bucket]=offset+1;
}
void Properties::rebuild(size_t count) {
    if (count!=capacity) {
        buckets=std::make_unique<size_t[]>(count);
        capacity=count;
    } else std::fill_n(buckets.get(),capacity,0);
    for (size_t i=0;i<fields.size();++i) index(i);
}
void Properties::push_back(Property field) {
    // Grow before changing the list so an allocation failure cannot leave
    // a field unreachable through the index. Keep small vectors unindexed.
    if (!capacity) {
        if (fields.size()>=12) rebuild(32);
    } else if (fields.size()>=capacity/2) rebuild(capacity*2);
    fields.push_back(std::move(field));
    names|=bit(fields.back().key);
    if (capacity) index(fields.size()-1);
}
bool Properties::copyPlainData(const Properties &source) {
    // Only a fresh literal can skip checking for existing definitions.
    // No getters, excluded/private keys or hidden fields on this path.
    if (!empty()||this==&source) return false;
    for (const auto &p:source)
        if (p.accessor||p.restricted||!p.visible) return false;
    // Keep the space the emitter reserved for fields after the spread.
    // Recreate ordinary descriptors even when the source was frozen.
    fields.reserve(fields.capacity()+source.size());
    for (const auto &p:source) push_back({p.key,p.value,{},{}});
    return true;
}
void Properties::erase(std::vector<Property>::iterator i) {
    fields.erase(i);
    if (capacity) rebuild(capacity);
}
Property *Properties::lookup(std::string_view key,bool restricted) {
    if (!capacity) {
        for (auto &p:fields) if (p.restricted==restricted&&p.key==key) return &p;
    } else {
        const auto mask=capacity-1;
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
    if (auto *p = own(key,restricted)) {
        if (!p->playLocked) p->value = std::move(value);
        return;
    }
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
        if (dead->table) dead->table->retire(dead);
        else delete dead;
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
void ObjectTable::retire(Object *object) noexcept {
    // Short-lived records (e.g. query results) commonly have a single
    // field. Keep only that small allocation and the object storage.
    auto &fields=object->properties.fields;
    if (object->kind!=Kind::Plain || fields.size()!=1 || fields.capacity()!=1 || spare.size()==spareLimit) {
        delete object;
        return;
    }
    std::vector<Property> slot;
    slot.swap(fields);
    object->~Object(); // unregister and release all other edges
    slot.clear();      // nested releases join the existing disposal queue
    static_assert(std::is_nothrow_default_constructible_v<Object>);
    ::new (object) Object;
    object->properties.fields.swap(slot);
    spare.emplace_back(object);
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
    objects.spare.reserve(ObjectTable::spareLimit); // never allocate in retire()
    objectProto = make();
    functionProto = builtin("function.empty");
    arrayProto = make(Kind::Array);
    arrayNext = builtin("cursor.Array Iterator.next");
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
void Context::drainJobs() {
    struct Clear { std::vector<Job> &jobs; ~Clear() { jobs.clear(); } } clear{jobs};
    size_t index=0;
    while (index<jobs.size()) {
        List dispatched, setups;
        for (;index<jobs.size();++index) {
            // A job can append to the vector and invalidate references.
            auto task=std::move(jobs[index]);
            if (task.asyncTask&&task.holding) setups.push_back(std::move(*task.holding));
            else if (task.asyncTask) dispatched.push_back(invoke(task.callback,{},{}));
            else if (task.holding) invoke(task.callback,{},{*task.holding});
            else invoke(task.callback,global,{});
        }
        // Check every dispatch before starting setup. No reaction can escape
        // to a later checkpoint. Unwinding drops unstarted setups and jobs.
        if (!dispatched.empty()) {
            const auto check=get({standard,V("checkAsyncTask")});
            for (const auto &promise:dispatched) invoke(check,{},{promise});
        }
        // New jobs form the next round, still charged to this checkpoint.
        for (const auto &setup:setups)
            if (!invoke(setup,{},{}).none()) fail("queueAsyncTask.after callback must return undefined");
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
    const auto count=[](const V &e){ if (auto *target=e.ptr.get()) ++target->internal; };
    // Counting and ordinary marking never remove a reference. Pin only
    // the unreachable objects immediately before severing any edges.
    std::vector<ObjectRef> pinned;
    if (weak) {
        // Weak tracing can erase entries while visiting the live graph.
        // Its external-root test discounts one pin on every object.
        for (auto *o:objects.live) o->edges(count);
        pinned.reserve(before);
        for (auto *o:objects.live) pinned.push_back(ObjectRef::pin(o));
        traceWeak(pinned);
    } else {
        // A large live world usually consists almost entirely of modules
        // and instances. Trace those first, once. No marked object can
        // still have an edge to an unmarked object after this traversal.
        StrongRoots roots;
        auto &work=roots.work;
        work.reserve(before);
        roots.mark(global);
        for (const auto &job:jobs) {
            roots.mark(job.callback);
            if (job.holding) roots.mark(*job.holding);
        }
        roots.mark(standard);
        roots.mark(objectProto);
        roots.mark(arrayProto);
        roots.mark(functionProto);
        roots.mark(error);
        roots.mark(arrayNext);
        for (const auto &entry:modules) roots.mark(entry.second);
        for (const auto &entry:builtins) roots.mark(entry.second);
        for (const auto &entry:templates) roots.mark(entry.second);
        if (hostRoots) hostRoots(host,roots);
        size_t cursor=0;
        auto trace=[&] {
            while (cursor<work.size()&&work.size()<before)
                work[cursor++]->edges([&](const V &e){ roots.mark(e); });
        };
        trace();
        if (work.size()<before) {
            // A stack local, debugger, or other external handle can own
            // any remaining object. Count incoming edges within this
            // closed remainder before deciding that a cycle is garbage.
            for (auto *o:objects.live) if (!o->marked) o->edges(count);
            for (auto *o:objects.live) if (!o->marked&&o->owners.strong>o->internal)
                roots.mark(o);
            trace();
        }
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
    if (k==Kind::Plain && !objects.spare.empty()) {
        v.ptr=ObjectRef::pin(objects.spare.back().release());
        objects.spare.pop_back();
    } else v.ptr=ObjectRef::pin(new Object);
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
    if (frame.ptr.use_count()==1) return frame;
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
    f.ptr->arity = double(arity);
    f.ptr->initialLength=f.ptr->initialName=true;
    f.ptr->flavor = flavor;
    f.ptr->constructor = flavor==Flavor::Normal||flavor==Flavor::Class;
    if (flavor==Flavor::Generator||flavor==Flavor::AsyncGenerator) installGeneratorFunction(*this,f);
    if (flavor==Flavor::Async) {
        auto ctor=builtin("AsyncFunction");
        if (!ctor.ptr->own("prototype")) {
            auto family=make();
            family.ptr->prototype=functionProto;
            ctor.ptr->prototype=builtin("Function");
            ctor.ptr->constructor=true;
            ctor.ptr->store("prototype",family,false);
            ctor.ptr->own("prototype")->configurable=ctor.ptr->own("prototype")->writable=false;
            family.ptr->store("constructor",ctor,false);
            family.ptr->own("constructor")->writable=false;
            family.ptr->store(tagKey,V("AsyncFunction"),false);
            family.ptr->own(tagKey)->writable=false;
        }
        f.ptr->prototype=ctor.ptr->own("prototype")->value;
    }
    return f;
}
V Context::binding(Code getter,const V &scope,unsigned index) {
    // The link function owns the layout. Readers never embed the slot
    // number of a different module, so a source edit can move bindings.
    auto fn=function(getter,scope,{},0,Flavor::Binding);
    fn.ptr->offset=index;
    return fn;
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
        if (!constructible(base)) fail("invalid superclass");
        ctor.ptr->prototype = base;
        auto parent=get({base,V("prototype")});
        if (!parent.ptr&&parent.type!=Tag::Null) fail("invalid superclass prototype");
        proto.ptr->prototype=std::move(parent);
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
        if (!obj.ptr->extensible) fail("object is not extensible");
        obj.ptr->properties.push_back({key,{}, {}, {},visible,restricted});
        field=&obj.ptr->properties.back();
    } else {
        // A derived constructor can receive an already branded object
        // from super(). Only the other half of an accessor may be added.
        if (restricted&&(!field->accessor||(mode!='g'&&mode!='s')||
                !(mode=='g'?field->getter:field->setter).none()))
            fail("private member already present");
        if (!field->configurable) fail("cannot redefine property "+key);
        if (mode=='v'||!field->accessor) *field={key,{}, {}, {},visible,restricted};
    }
    if (mode=='v'||mode=='m') {
        field->value=canonical(std::move(value));
        if (mode=='m') field->writable=false;
    }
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
    // Generated identifiers and namespace keys. Indexed reads on arrays,
    // private names, symbols and exotic objects use the full lookup.
    auto *p=receiver.ptr.get();
    if (p) {
        for (;p;p=p->prototype.ptr.get()) {
            if (p->kind==Kind::Array) {
                if (key=="length") return V(double(p->items.size()));
            } else if (p->kind!=Kind::Plain&&p->kind!=Kind::Map&&p->kind!=Kind::Set) break;
            if (auto *field=namedField(*this,*p,key,site)) {
                if (!field->accessor||!callable(field->getter)) return field->value;
                auto *getter=field->getter.ptr.get();
                if (getter->flavor==Flavor::Binding&&depth<maxDepth) {
                    // The generated getter reads exactly one live module
                    // slot. Retain its instruction charge. An uninitialised
                    // cyclic import must run the getter to report its name.
                    const auto &value=slot(getter->parent,0,unsigned(getter->offset));
                    if (value.type!=Tag::Uninitialized) {
                        step();
                        return canonical(value);
                    }
                }
                // invoke snapshots the getter and receiver before user
                // code can delete the property or change the prototype.
                return invoke(field->getter,receiver,{});
            }
        }
        if (!p) return {};
    } else if (receiver.type==Tag::String) {
        if (key=="length") {
            const auto &s=receiver.text();
            return V(asciiOnly(s)?double(s.size()):double(utf16(s).length()));
        }
        // A method on a primitive string frequently resolves directly on
        // String.prototype. Revalidate the current data cell, and retain
        // the original receiver for inherited getters and other misses.
        const auto proto=primitivePrototype(receiver);
        if (proto.kind(Kind::Box)) {
            auto *field=namedField(*this,*proto.ptr,key,site);
            if (field&&!field->accessor) return field->value;
        }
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
            // Assignment expressions still evaluate to the RHS. A subsequent
            // read (including a HUD update in this callback) sees the lock.
            if (field->playLocked) return canonical(std::move(value));
            field->value=canonical(std::move(value));
            return field->value;
        }
    }
    // An ordinary object needs no computed-key conversion, array
    // indices or private-key handling. Keep the full setter, prototype
    // and extensibility checks when adding a named property.
    if (receiver.kind(Kind::Plain)) {
        value=canonical(std::move(value));
        const std::string name(key);
        if (!c.set(receiver,name,value,receiver)) fail("cannot write property "+name);
        return value;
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
    if (ref.key.type==Tag::SuperKey)
        return SuperRef{v,ref.key.ptr->name,ref.key.ptr->parent}.member(*this).fn;
    if (v.empty()) {
        if (safe || v.type == Tag::Optional) return optional;
        if (ref.key.type==Tag::PrivateName) fail("private member is unavailable on this receiver");
        fail("cannot read '" + keyOf(ref.key) + "' of " + v.str());
    }
    if (ref.key.type == Tag::Number && v.ptr) {
        const double n = ref.key.number;
        if (n >= 0 && n < maxArray && n == std::trunc(n)) {
            const auto i = size_t(n);
            if (v.kind(Kind::Typed)) return v.ptr->read(i);
            if (v.kind(Kind::Array) && i < v.ptr->items.size() && v.ptr->items[i].type != Tag::Hole)
                return v.ptr->items[i];
        }
    }
    // Private elements belong to the exact receiver. A prototype or a
    // proxy target with that class's brand cannot lend it to the receiver.
    if (ref.key.type==Tag::PrivateName) {
        auto *field=v.ptr?v.ptr->own(ref.key.text(),true):nullptr;
        if (!field) fail("private member is unavailable on this receiver");
        if (!field->accessor) return field->value;
        if (!callable(field->getter)) fail("private member has no getter");
        return invoke(field->getter,v,{});
    }
    // Constant property names are already keys. Avoid stringifying them on
    // every access, including prototype lookups from generated C++.
    std::string converted;
    const auto &k = ref.key.type == Tag::String ? ref.key.text() : (converted = keyOf(ref.key));
    if (v.kind(Kind::Proxy)) return ProxyTrap(*this,v,"get").read(k,receiver?*receiver:v);
    if (v.kind(Kind::Arguments) && (k=="callee" || k=="caller"))
        fail("restricted arguments property");
    if (v.stringBox() && owns(v.unbox(),k)) return get({v.unbox(),V(k)},false,receiver);
    if (v.type == Tag::String) {
        if (k == "length") return V(double(utf16(v.text()).length()));
        if (auto index=indexOf(k)) {
            auto s=utf16(v.text());
            return *index<size_t(s.length()) ? V(utf8(s.tempSubString(int32_t(*index),1))) : V{};
        }
    }
    if (v.kind(Kind::Array)) {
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
        if (p->kind==Kind::Typed) if (auto index=typedIndexOf(k)) return p->read(*index);
        if (p!=v.ptr&&p->kind==Kind::Array) {
            if (k=="length") return V(double(p->items.size()));
            if (auto index=indexOf(k); index&&*index<p->items.size()&&p->items[*index].type!=Tag::Hole)
                return p->items[*index];
        }
        if (auto *field = p->own(k)) {
            if (callable(field->getter)) return invoke(field->getter,receiver?*receiver:v,{});
            return field->value;
        }
        if (p->kind==Kind::Function) {
            if (k=="name"&&p->initialName) return V(p->name);
            if (k=="length"&&p->initialLength) return V(p->arity);
            if (k=="prototype"&&p->flavor==Flavor::Normal) {
                // Delay the cyclic graph until the property is first read.
                auto proto=make();
                V ctor(Tag::Object);
                ctor.ptr=p;
                proto.ptr->store("constructor",std::move(ctor),false);
                p->store("prototype",proto,false);
                p->own("prototype")->configurable=false;
                return proto;
            }
        }
    }
    return method(v,k);
}
V Context::put(Write w) {
    const auto &v = w.ref.receiver;
    auto value = canonical(std::move(w.value));
    if (w.ref.key.type==Tag::SuperKey)
        return SuperRef{v,w.ref.key.ptr->name,w.ref.key.ptr->parent}.write(*this,std::move(value));
    // An existing dense element has no setter or prototype dispatch.
    // Keep sparse slots, descriptors, length changes and coercions on set().
    if (w.ref.key.type==Tag::Number && v.ptr && !v.ptr->frozen) {
        const double n=w.ref.key.number;
        if (n>=0 && n<maxArray && n==std::trunc(n)) {
            auto i=size_t(n);
            if (v.kind(Kind::Array) && i<v.ptr->items.size() && v.ptr->items[i].type!=Tag::Hole) {
                v.ptr->items[i]=value;
                return value;
            }
            if (v.kind(Kind::Typed)) {
                if (v.ptr->backing.ptr->immutable) v.ptr->discardElement(primitive(value));
                else if (value.type==Tag::Number) v.ptr->write(i,value);
                else v.ptr->write(i,primitive(value));
                return value;
            }
        }
    }
    if (w.ref.key.type==Tag::PrivateName) {
        auto *field=v.ptr?v.ptr->own(w.ref.key.text(),true):nullptr;
        if (!field) fail("private member is unavailable on this receiver");
        if (callable(field->setter)) invoke(field->setter,v,{value});
        else if (!field->accessor&&field->writable) field->value=value;
        else fail("private member is read-only");
        return value;
    }
    std::string converted;
    const auto &k=w.ref.key.type==Tag::String?w.ref.key.text():(converted=keyOf(w.ref.key));
    // In-bounds assignment on an immutable view coerces but doesn't write.
    // Reflect.set still reports the unsuccessful write.
    if (v.kind(Kind::Typed)&&v.ptr->backing.ptr->immutable) {
        if (auto i=typedIndexOf(k); i&&*i<v.ptr->viewLength()) {
            v.ptr->discardElement(primitive(value));
            return value;
        }
    }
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
        if (target.ptr->code) {
            const auto &parent=target.ptr->flavor==Flavor::Closure?target:target.ptr->parent;
            return canonical(target.ptr->code(*this,parent,self,args));
        }
        if (!target.ptr->builtin.empty()) return dispatch(target.ptr->builtin,self,args);
        fail("unregistered native function");
    } catch (const Fault &fault) {
        // A throwing parameter default precedes the generated awaiter.
        // It rejects the call just like a throw inside the function body.
        if (target.ptr->flavor==Flavor::Async)
            return invoke(get({standard,V("rejectAsync")}),{},{caught(fault)});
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
    // As with a normal call, the argument list lives through invoke().
    // A bound prefix is the only reason to need a writable copy.
    const List *actual=&call.args;
    List prefixed;
    auto ctor = target.none()?fn:target;
    at(call.site);
    if (!constructible(ctor)) fail("invalid new target");
    while (fn.kind(Kind::Function) && fn.ptr->flavor==Flavor::Bound) {
        const auto &state=fn.ptr->parent.ptr->items;
        const auto &prefix=state[1].ptr->items;
        if (prefix.size()+actual->size()>maxArray) throw Limit("argument limit exceeded");
        if (prefix.size()>1) {
            if (actual!=&prefixed) {
                prefixed=*actual;
                actual=&prefixed;
            }
            prefixed.insert(prefixed.begin(),prefix.begin()+1,prefix.end());
        }
        auto inner=state[0];
        if (same(ctor,fn)) ctor=inner;
        fn=std::move(inner);
        step();
    }
    if (!constructible(fn)) fail("invalid constructor");
    if (fn.kind(Kind::Proxy))
        return ProxyTrap(*this,fn,"construct").invoke({},*actual,&ctor);
    V self = make();
    // Read the current data cell each time. Keep proxy traps, accessors
    // and lazy prototype creation on the full property path.
    const auto *cell=ctor.kind(Kind::Function)?ctor.ptr->own("prototype"):nullptr;
    V proto=cell&&!cell->accessor?cell->value:get({ctor,V("prototype")});
    if (proto.ptr) self.ptr->prototype = proto;
    auto result = invoke(fn,self,*actual,&ctor);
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
V Context::import(std::string_view name) {
    auto i=modules.find(name);
    if (i==modules.end()) fail("module unavailable: " + std::string(name));
    return i->second;
}
V Context::readImport(V &link,std::string_view module,std::string_view key,bool forwarded) {
    // Import declarations already have a private slot in the module frame.
    // Resolve the getter on first use, after linking the complete graph.
    // Retaining it like any other closure keeps the lexical frame live
    // without borrowing addresses or pinning a particular exported value.
    if (link.none()) {
        const auto ns=import(module);
        auto *field=ns.kind(Kind::Plain)&&ns.ptr->frozen?ns.ptr->own(key):nullptr;
        if (!field||!field->accessor||!field->getter.kind(Kind::Function)||
            field->getter.ptr->flavor!=Flavor::Binding)
            return readNamed(ns,key,0);
        link=field->getter;
    }
    // A re-export would invoke the forwarding and the local getter. Keep
    // their original depth limits and charges even on a warm lookup.
    if (forwarded) {
        if (depth>=maxDepth) throw Limit("compiled script call depth exceeded");
        step();
    }
    if (depth+unsigned(forwarded)>=maxDepth) throw Limit("compiled script call depth exceeded");
    const auto &value=slot(link.ptr->parent,0,unsigned(link.ptr->offset));
    if (value.type==Tag::Uninitialized) return invoke(link,{},{});
    step();
    return canonical(value);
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
    const bool fn=v.kind(Kind::Function);
    if (fn) {
        auto early=[&](const char *key) {
            auto *p=v.ptr->own(key);
            if (!enumerable||(p&&p->visible)) result.emplace_back(key);
        };
        if (v.ptr->initialLength) early("length");
        if (v.ptr->initialName) early("name");
        if (!enumerable&&v.ptr->flavor==Flavor::Normal) result.emplace_back("prototype");
    }
    if (v.ptr) for (auto &p:v.ptr->properties) {
        if (p.restricted||symbolKey(p.key)||(!p.visible&&enumerable)) continue;
        if (fn&&((v.ptr->initialLength&&p.key=="length")||(v.ptr->initialName&&p.key=="name")||
                (v.ptr->flavor==Flavor::Normal&&p.key=="prototype"))) continue;
        result.push_back(p.key);
    }
    if (!sequence(v)||v.ptr->indexed) std::stable_sort(result.begin(),result.end(),[](const auto &a,const auto &b){
        return indexOf(a).value_or(UINT32_MAX)<indexOf(b).value_or(UINT32_MAX);
    });
    if (allKeys&&v.ptr) for (auto &p:v.ptr->properties)
        if (!p.restricted&&symbolKey(p.key)&&(p.visible||!enumerable)) result.push_back(p.key);
    return result;
}
uint32_t Context::atom(const std::string &key) {
    if (atoms.size()>=262144) throw Limit("property name limit exceeded");
    auto [it,inserted] = atomIds.emplace(key,uint32_t(atoms.size()));
    if (inserted) atoms.push_back(key);
    return it->second;
}
} // namespace JudasCompiled
