#pragma once
// Data and calls shared by the generated C++ and native engine bindings.
// The exported player has no evaluator, bytecode reader or source loader.
#include "ObjectRef.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace JudasCompiled {
struct DebugSession;
struct RegexProgram;
struct Object;
struct Context;
struct Value;
using List = std::vector<Value>;
using Code = Value (*)(Context &, const Value &, const Value &, const List &);
enum class Tag { Undefined, Null, Boolean, Number, String, Integer, Symbol, Object, PrivateName, SuperKey, Exception, Optional, Uninitialized, Hole };
enum class Hint { Default, String, Number };
enum class Kind { Plain, Box, Date, Array, Function, Scope, Map, Set, WeakMap, WeakSet, WeakRef, Typed, Buffer, DataView, Iterator, Generator, RegExp, Arguments, RawJSON, Proxy, Promise, FinalizationRegistry };
enum class Flavor { Internal, Normal, Method, Class, Bound, Generator, Async, Binding, Closure, AsyncGenerator };
enum class Element { I8, U8, Clamped, I16, U16, I32, U32, Half, Float, Double, I64, U64 };
std::string joinSurrogates(std::string text);
struct Value {
    Tag type = Tag::Undefined;
    double number = 0;
    // Numbers and objects pay no string cost. Text and BigInt copies
    // share their immutable bytes, including across property lookups.
    ObjectRef ptr;
    Value() = default;
    explicit Value(Tag tag) : type(tag) {}
    explicit Value(bool b) : type(Tag::Boolean), number(b) {}
    explicit Value(double d) : type(Tag::Number), number(d) {}
    explicit Value(std::string s, Tag tag=Tag::String) : type(tag),
        ptr(s.find(char(0xed))==std::string::npos?std::move(s):joinSurrogates(std::move(s))) {}
    const std::string &text() const { return ptr.text(); }
    explicit Value(const char *s) : Value(std::string(s)) {}
    bool none() const { return type == Tag::Undefined || type == Tag::Optional || type == Tag::Hole; }
    bool empty() const { return none() || type == Tag::Null; }
    bool kind(Kind k) const;
    bool stringBox() const;
    const Value &unbox() const;
    bool truth() const {
        if (empty()) return false;
        if (type == Tag::Number || type == Tag::Boolean) return number != 0 && !std::isnan(number);
        if (type == Tag::String) return !text().empty();
        if (type == Tag::Symbol) return true;
        if (type == Tag::Integer) return text() != "0";
        return !!ptr;
    }
    std::string key() const;
    std::string str() const;
    double num() const;
};
inline const Value hole(Tag::Hole), nullValue(Tag::Null), exceptionValue(Tag::Exception), optional(Tag::Optional);
inline bool symbolKey(const std::string &key) {
    return !key.empty()&&uint8_t(key.front())==0xff;
}
struct Property {
    std::string key;
    Value value, getter, setter;
    bool visible = true, restricted = false;
    bool writable = true, configurable = true, accessor = false;
    // A held Inspector value is still an ordinary data property. This flag
    // never appears in JS descriptors, copies, snapshots or serialized data.
    bool playLocked = false;
};
// The vector defines enumeration order and descriptor storage. Wider
// objects also get a derived, open-addressed index for own-property tests.
// An empty bucket proves a miss on this object only, never on its prototype.
class Properties {
    friend class ObjectTable;
    std::vector<Property> fields;
    // Many script instances have no per-frame methods. One bit per
    // key fingerprint can reject a miss even on a small object. A set
    // bit never proves presence. Collisions and deleted fields simply
    // take the regular lookup path. Keep the index the same size.
    std::unique_ptr<size_t[]> buckets;
    size_t capacity=0;
    uint64_t names=0;
    static constexpr uint64_t bit(std::string_view key) {
        auto first=key.empty()?0:static_cast<unsigned char>(key.front());
        return uint64_t(1)<<((first+key.size()*11)&63);
    }
    void index(size_t offset);
    void rebuild(size_t count);
    Property *lookup(std::string_view key,bool restricted);
public:
    Property *find(std::string_view key,bool restricted) {
        return names&bit(key)?lookup(key,restricted):nullptr;
    }
    void push_back(Property field);
    bool copyPlainData(const Properties &source);
    void erase(std::vector<Property>::iterator i);
    void reserve(size_t size) { fields.reserve(size); }
    bool empty() const { return fields.empty(); }
    size_t size() const { return fields.size(); }
    Property &back() { return fields.back(); }
    Property &operator[](size_t i) { return fields[i]; }
    auto begin() { return fields.begin(); }
    auto end() { return fields.end(); }
    auto begin() const { return fields.begin(); }
    auto end() const { return fields.end(); }
};
struct WeakTarget {
    static constexpr size_t none=size_t(-1);
    WeakObject object;
    size_t symbol=none;
};
struct WeakEntry : WeakTarget {
    Value value;
    std::unique_ptr<WeakTarget> token;
};
struct CollectionState {
    std::vector<WeakObject> cursors;
    std::vector<uint32_t> table;
    size_t holes=0;
};
struct FunctionSource {
    std::string_view text;
    const char *file;
    unsigned line,column;
};
struct Object {
    Object() = default;
    Object(const Object &) = delete;
    Object &operator=(const Object &) = delete;
    ~Object();
private:
    ObjectRef::Count owners{this};
    std::shared_ptr<Object *> observers;
    ObjectTable *table = nullptr;
    size_t entry = 0;
    friend class ObjectRef;
    friend class WeakObject;
    friend class ObjectTable;
    friend struct Context;
public:
    Kind kind = Kind::Plain;
    Value prototype, parent;
    Properties properties;
    List items;
    // Live collection iterators adjust their cursor on deletion. Weak
    // references avoid retaining expired loops on long-lived maps.
    std::unique_ptr<CollectionState> collection;
    CollectionState &trackCollection() {
        if (!collection) collection=std::make_unique<CollectionState>();
        return *collection;
    }
    std::unique_ptr<std::vector<WeakEntry>> weak;
    void removed(size_t index,bool all=false);
    // Views keep their buffer alive and share backing bytes with subarray().
    Value backing;
    std::vector<uint8_t> bytes;
    Element element = Element::I32;
    size_t offset = 0, count = 0;
    // A tracking view follows changes in the remaining bytes. Keep a
    // fixed view's original bounds so it can become valid again on growth.
    size_t maxByteLength = 0;
    bool resizable=false, detached=false, immutable=false, tracking=false, shared=false;
    // Array.prototype.values can be borrowed by a Map or Set. Only an
    // actual collection cursor walks insertion slots or moves on deletion.
    bool collectionCursor=false;
    bool invalidView() const;
    size_t viewLength() const;
    size_t width() const;
    Value read(size_t index) const;
    void write(size_t index,const Value &value);
    void discardElement(const Value &value) const;
    Code code = nullptr;
    Flavor flavor = Flavor::Internal;
    bool constructor = false;
    // Ordinary function metadata occupies the first two property slots.
    // Materialise a descriptor only when a script changes one. Deletion
    // releases its position so redefinition appends a regular own key.
    bool initialLength = false, initialName = false;
    bool stringPrototype = false;
    double arity = 0;
    // Generated source literals have static storage duration.
    const FunctionSource *source = nullptr;
    std::string builtin, name;
    bool frozen = false, marked = false, proxyCallable = false;
    bool extensible = true, sealed = false, lengthWritable = true, indexed = false;
    size_t internal = 0;
    Property *own(std::string_view key,bool restricted=false) {
        return properties.find(key,restricted);
    }
    void store(const std::string &key, Value value, bool visible = true, bool restricted = false);
    template <class F> void edges(F visit,bool conditional=true) {
        visit(prototype);
        visit(parent);
        visit(backing);
        for (auto &p : properties) {
            visit(p.value);
            visit(p.getter);
            visit(p.setter);
        }
        for (auto &v : items) visit(v);
        // Conditional edges count as internal references, but only trace
        // through a weak map once a separate path reaches its key.
        // A registry holds its cleanup argument strongly, even when its
        // target is dead. The target and unregister token stay weak.
        if (weak&&(conditional||kind==Kind::FinalizationRegistry))
            for (auto &e:*weak) visit(e.value);
    }
};
inline bool Value::kind(Kind k) const { return ptr && ptr->kind == k; }
inline const Value &Value::unbox() const { return kind(Kind::Box)?ptr->backing:*this; }
inline bool Value::stringBox() const { return kind(Kind::Box)&&ptr->backing.type==Tag::String&&!ptr->stringPrototype; }
struct Fault {
    Value value;
    const char *category = nullptr;
    bool reported = false;
};
[[noreturn]] inline void fail(const std::string &why, const char *category = "TypeError") {
    throw Fault{Value(why),category};
}
struct Limit : std::runtime_error { using std::runtime_error::runtime_error; };
inline Value arg(const List &a, size_t i) { return i < a.size() ? a[i] : Value{}; }
inline bool callable(const Value &v) {
    return v.kind(Kind::Function) || (v.kind(Kind::Proxy) && v.ptr->proxyCallable);
}
inline bool constructible(const Value &v) { return v.ptr && v.ptr->constructor; }
bool isArray(const Value &);
inline Value &slot(const Value &frame, unsigned depth, unsigned index) {
    auto *p = frame.ptr.get();
    while (p && depth--) p = p->parent.ptr.get();
    if (!p || index >= p->items.size()) throw Limit("invalid generated lexical slot");
    return p->items[index];
}
// For a leaf arrow the existing function object can hold a shallow copy
// of the referenced constant slots. Its parent still leads to every outer
// environment. Leave forward and recursive bindings on their original
// frame so the temporal dead zone and later initialisation remain visible.
inline Value captureConstants(Value fn,std::initializer_list<unsigned> slots) {
    auto &function=*fn.ptr;
    const auto &frame=function.parent;
    if (function.flavor!=Flavor::Method||!frame.kind(Kind::Scope)) return fn;
    size_t width=0;
    for (auto index:slots) {
        if (slot(frame,0,index).type==Tag::Uninitialized) return fn;
        if (width<=index) width=size_t(index)+1;
    }
    function.items.resize(width);
    for (auto index:slots) function.items[index]=slot(frame,0,index);
    auto parent=frame.ptr->parent;
    function.parent=std::move(parent);
    function.flavor=Flavor::Closure;
    return fn;
}
// The compiler selects this storage only when no nested function, class
// or generator can capture this activation. The borrowed parent outlives
// the call. Values on the stack are roots during a nested collection.
template<size_t Size> struct LocalFrame {
    const Value &parent;
    std::array<Value,Size> items{};
};
template<size_t Size> inline Value &slot(LocalFrame<Size> &frame, unsigned depth, unsigned index) {
    if (depth) return slot(frame.parent,depth-1,index);
    if (index >= Size) throw Limit("invalid generated local slot");
    return frame.items[index];
}
// The compiler emits this only for a non-local branch. User catch
// clauses handle Fault, so cleanup runs without exposing branch state.
struct Branch { unsigned target; bool again; };
inline Value &initialized(Value &v,const char *name) {
    if (v.type==Tag::Uninitialized)
        fail(std::string("Cannot access '")+name+"' before initialization","ReferenceError");
    return v;
}
inline void requireObject(const Value &v) {
    if (v.empty()) fail("Cannot destructure null or undefined");
}
struct Ref { Value receiver, key; };
// Dot assignment evaluates its receiver once. Revalidate the current
// property after any getter, coercion or RHS has had a chance to change it.
struct NamedRef {
    Value receiver;
    std::string_view key;
    unsigned site;
    Value read(Context &) const;
    Value write(Context &,Value) const;
    Value update(Context &,double,bool) const;
};
struct Target { Value fn, self; };
// Preserve the receiver and the prototype chosen before evaluating an
// assignment's RHS without adding another Value to every ordinary Ref.
struct SuperRef {
    Value self;
    std::string key;
    Value base;
    Target member(Context &) const;
    Value write(Context &,Value) const;
    Value update(Context &,double,bool) const;
};
struct Call { Target target; List args; const char *site = ""; };
// The lists are borrowed for a single generated full-expression. Braced
// initialization preserves evaluation order even when an argument calls JS.
struct MathCall { Target target; std::initializer_list<Value> args; const char *site; };
struct LiteralIndex { std::initializer_list<Value> items; Value key; };
struct Pair { Value left, right; };
struct Write { Ref ref; Value value; };
enum class Op { Add, Sub, Mul, Div, Mod, Pow, Less, Le, Greater, Ge, Strict, Loose, Ne, StrictNe,
                BitAnd, BitOr, Xor, Shl, Shr, UShr, Instance, In };
std::optional<size_t> indexOf(const std::string &key);
// Non-numeric names have no index; recognised but invalid indices use SIZE_MAX.
std::optional<size_t> typedIndexOf(const std::string &key);
bool owns(const Value &object,const std::string &key);
bool same(const Value &, const Value &);
std::string typeName(const Value &);
std::string numberText(double,bool scientific=false);
std::uint32_t uint32(double);
inline Value canonical(Value v) { return v.none()?Value{}:std::move(v); }
Value bigint(const std::string &text);
struct Module {
    std::string_view id, path, source;
    Code link;
    std::vector<std::string_view> imports;
};
const std::vector<Module> &projectModules();
Value buildLibrary(Context &, const Value &, const Value &, const List &);

struct Context {
    void *host = nullptr;
    DebugSession *debugger = nullptr; // Only source-host modules emit probes.
    using Native = Value (*)(Context *, Value, int, const Value *);
    Native native = nullptr;
    // Optional positive evidence of reachability. Missing roots are
    // recovered by counting external owners of the remaining subgraph.
    struct StrongRoots {
        std::vector<Object *> work;
        void mark(const Value &v) { mark(v.ptr.get()); }
        void mark(Object *o) {
            if (o&&!o->marked) {
                o->marked=true;
                work.push_back(o);
            }
        }
    };
    void (*hostRoots)(void *,StrongRoots &)=nullptr;
    Value global, standard, objectProto, arrayProto, functionProto, error;
    std::map<std::string, Value, std::less<>> modules;
    std::vector<std::string> atoms{""};
    std::map<std::string, uint32_t> atomIds;
    static constexpr unsigned maxDepth = 128;
    const char *locations[maxDepth]{};
    // Only active calls are addressable. Values passed to invoke live for
    // that call, and a captured callee or new.target is copied into its scope.
    const Value *calling[maxDepth]{}, *constructing[maxDepth]{};
    Value callee() const { return depth ? *calling[depth-1] : Value{}; }
    Value newTarget() const {
        return depth && constructing[depth-1] ? *constructing[depth-1] : Value{};
    }
    unsigned depth = 0, trapDepth = 0;
    void at(const char *site) {
        if (depth && site && *site) locations[depth-1] = site;
    }
    uint64_t privateKeys = 0;
    Value privateKey() { return Value(std::to_string(++privateKeys),Tag::PrivateName); }
    double timeOrigin = 0;
    size_t ticks = 0, limit = 1000000, nextCollection = 2048;
    static constexpr size_t maxArray = 1048576;
    Context();
    Context(const Context &) = delete;
    ~Context();
    void step() {
        if (++ticks > limit) throw Limit("compiled script instruction budget exhausted");
    }
    // A checkpoint runs transitively enqueued jobs in the caller's budget.
    // Entries already taken still count towards the limit until it ends.
    static constexpr size_t maxJobs = 4096;
    // An engaged holding denotes a finalizer, including one registered
    // with undefined. Neither kind of job needs a JS allocation during GC.
    struct Job { Value callback; std::optional<Value> holding; bool asyncTask = false; };
    std::vector<Job> jobs;
    void drainJobs();
    void begin(unsigned budget = 0);
    void collect();
    Value make(Kind k = Kind::Plain);
    Value array(List items = {});
    Value literal(std::string_view text,unsigned hint);
    Value scope(const Value &parent, unsigned size);
    Value methodScope(const Value &parent,const Value &home);
    Value nextIteration(const Value &frame);
    Value function(Code code, const Value &scope, const std::string &name = {},
                   size_t arity = 0, Flavor flavor = Flavor::Internal);
    Value arguments(const List &args);
    List arrayLike(const Value &v);
    bool defaultArrayIterator() const;
    bool canForward(const List &args,size_t prefix) const;
    Value builtin(const std::string &name);
    Value klass(Code code, const Value &scope, const Value &base, const std::string &name,size_t arity);
    void define(const Value &obj, const std::string &key, Value value, char mode = 'v',
                bool visible = true, bool restricted = false);
    bool createDataProperty(const Value &obj,const std::string &key,Value value);
    // Named read sites retain an index only, never a property pointer,
    // value or object identity across user code, GC or script reload.
    std::array<uint16_t,512> fieldHints{};
    Value readNamed(const Value &receiver,std::string_view key,unsigned site,bool safe=false);
    Target namedMember(Value receiver,std::string_view key,unsigned site,bool safe=false);
    Value get(const Ref &ref, bool safe = false, const Value *receiver = nullptr);
    bool set(const Value &object,const std::string &key,Value value,const Value &receiver);
    bool hasProperty(const Value &object,const std::string &key);
    Value prototypeOf(const Value &object);
    bool extensible(const Value &object);
    bool preventExtensions(const Value &object);
    bool setPrototype(const Value &object,const Value &proto);
    Value objectMethod(const std::string &name,const Value &self,const List &args);
    std::optional<Property> descriptor(const Value &object,const std::string &key);
    Value describe(const Value &object,const std::string &key);
    Value put(Write w);
    Value erase(const Ref &ref,bool strict = true);
    Value update(const Ref &, double step, bool post);
    Value invoke(const Value &fn, Value self, const List &args, const Value *construct = nullptr);
    Value call(const Call &call);
    Value create(const Call &call, const Value &target = {});
    Value superCall(const Call &call);
    void initializeSuper(Value &receiver,const Call &call);
    Value finishDerived(Pair result);
    Target member(const Ref &, bool safe = false);
    Value literalIndex(const LiteralIndex &read);
    Value mathCall(const MathCall &call);
    Value globalValue(const std::string &key);
    Value makeError(const std::string &kind, const Value &message);
    Value caught(const Fault &fault);
    Value import(std::string_view name);
    Value binding(Code getter,const Value &scope,unsigned index);
    Value readImport(Value &link,std::string_view module,std::string_view key,bool forwarded);
    std::string iteratorKey,tagKey,primitiveKey,instanceKey,concatKey,speciesKey;
    void installPrimitives();
    Value primitivePrototype(const Value &v);
    Value box(const Value &v,Value target={});
    Value primitive(const Value &v,Hint hint=Hint::Number);
    std::string keyOf(const Value &v);
    std::string textOf(const Value &v);
    Value binary(Op op,Pair p);
    bool ordinaryInstance(const Value &value,const Value &ctor);
    Value propertyKey(const std::string &key) const;
    Value symbolMethod(const std::string &name,const Value &self,const List &args);
    void installSymbols();
    Value iterator(const Value &iterable, const std::string &mode = {});
    Value arrayIterator(const Value &receiver,const std::string &mode);
    Value externalIterator(const Value &object,const Value &method,bool closeOnNextError=false);
    void closeIterator(const Value &cursor);
    bool advanceGeneric(const Value &iterator, Value &value,bool retainOnError=false);
    bool advance(const Value &it,Value &value) {
        // Map.values() needs neither a key copy nor a JS result object.
        // Keep the live cursor: remove/clear adjusts it between iterations.
        if (it.kind(Kind::Iterator)&&it.ptr->name=="external"&&it.ptr->items.empty()) {
            auto &current=it.ptr->backing;
            if (current.none()) return false;
            auto &cursor=*current.ptr;
            if (cursor.collectionCursor&&cursor.backing.kind(Kind::Map)&&cursor.name=="values") {
                const auto &items=cursor.backing.ptr->items;
                while (cursor.offset<items.size()/2) {
                    const auto i=cursor.offset++;
                    if (items[2*i].type==Tag::Hole) continue;
                    value=items[2*i+1];
                    return true;
                }
                cursor.backing={};
                current={};
                return false;
            }
        }
        return advanceGeneric(it,value);
    }
    Value nextValue(const Value &iterator) {
        Value v;
        advance(iterator,v);
        return v;
    }
    Value enumerate(const Value &object);
    Value omit(const Value &object,const List &excluded);
    List values(const Value &iterable);
    std::shared_ptr<const RegexProgram> prepareRegex(const std::string &pattern,const std::string &flags);
    Value templateStrings(const std::string &site,List cooked,List raw);
    Value stringUtility(const std::string &name,const Value &self,const List &args);
    Value jsonMethod(const std::string &name,const List &args);
    void installWeak();
    Value weakMethod(const std::string &,const Value &,const List &);
    void traceWeak(const std::vector<ObjectRef> &live);
    void installDate();
    Value dateMethod(const std::string &name,const Value &self,const List &args);
    Value ordinaryPrimitive(const Value &object,Hint hint);
    void installRegex();
    Value regexMethod(const std::string &name,const Value &self,const List &args);
    bool nextMatch(const Value &iterator,Value &value);
    Value regex(const std::string &pattern, const std::string &flags);
    Value textMethod(const std::string &name, const Value &self, const List &args);
    void append(List &out, const Value &iterable);
    std::vector<std::string> keys(const Value &object, bool enumerable = true, bool allKeys = false);
    void spread(const Value &out, const Value &from);
    Value parse(const std::string &text);
    std::string json(const Value &v);
    uint32_t atom(const std::string &key);
    Value dispatch(const std::string &, const Value &, const List &);
    Value arrayMethod(const std::string &,const Value &,const List &,bool typedBuiltin=false);
    Value method(const Value &, const std::string &);
    void install();
    void installArrays();
    Value typed(const std::string &name,const Value &self,const List &args);
  private:
    std::map<std::pair<std::string,std::string>,std::shared_ptr<const RegexProgram>> regexPrograms;
    Value arrayNext;
    size_t cachedRegexUnits=0;
    std::vector<Object*> joining;
    size_t cycleThreshold = 2048;
    unsigned sweeps = 0;
    ObjectTable objects;
    size_t registrations = 0;
    std::array<Value,256> literals{};
    std::map<std::string,Value> builtins,registry,templates;
    List weakRoots;
    std::vector<Value> symbols;
    std::vector<bool> described;
};
// A nested function may capture a loop binding. Reuse the empty scope
// on the next trip only if this guard is its sole owner on the way out.
// Clear user values even on break/continue or an exception. An escaped
// closure or debugger reference keeps the entire old activation intact.
struct LoopScope {
    Value &spare;
    Value frame;
    LoopScope(Context &c,Value &storage,const Value &parent,unsigned width)
        : spare(storage),frame(std::move(storage)) {
        if (frame.ptr) frame.ptr->parent=parent;
        else frame=c.scope(parent,width);
    }
    ~LoopScope() {
        if (frame.ptr.use_count()!=1) return;
        frame.ptr->parent={};
        for (auto &value:frame.ptr->items) value={};
        spare=std::move(frame);
    }
};

inline Value testString(const Value &a,std::string_view literal,bool equal) {
    return Value((a.type==Tag::String&&a.text()==literal)==equal);
}

// A C++ return or break also closes a script iterator. Exceptions raised
// while advancing the iterator itself leave it closed without calling return.
struct IteratorScope {
    Context &context;
    Value cursor;
    int exceptions=std::uncaught_exceptions();
    // In a generated loop the default array iterator cannot escape
    // before a premature exit. Keep just the receiver and its position.
    size_t position=0;
    static IteratorScope loop(Context &c,Value source);
    bool advance(Value &item);
    ~IteratorScope() noexcept(false);
};
} // namespace JudasCompiled
