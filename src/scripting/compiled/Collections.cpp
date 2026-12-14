#include "Collections.h"
#include <limits>

namespace JudasCompiled {
namespace {
using V=Value;

V normalize(V key) {
    if (key.type==Tag::Number&&key.number==0) key.number=0;
    return key;
}

// Values remain in insertion order. The optional table stores only
// offsets, never an owning copy of a key or a pointer into a vector.
struct Collection {
    static constexpr size_t threshold=16;
    V object;
    bool map;
    size_t stride;
    List &items;
    explicit Collection(const V &self):object(self),map(self.kind(Kind::Map)),
        stride(map?2:1),items(self.ptr->items) {}
    size_t physical() const { return items.size()/stride; }
    size_t size() const {
        auto *state=object.ptr->collection.get();
        return physical()-(state?state->holes:0);
    }
    static bool equalKey(const V &a,const V &b) {
        return same(a,b)||(a.type==Tag::Number&&b.type==Tag::Number&&
                std::isnan(a.number)&&std::isnan(b.number));
    }
    static size_t hash(const V &key) {
        if (key.type==Tag::String||key.type==Tag::Integer) return std::hash<std::string_view>{}(key.text());
        if (key.ptr) return std::hash<Object *>{}(key.ptr.get())/alignof(Object);
        // SameValueZero gives both zeros one key, and all NaNs one key.
        if (key.none()) return 0;
        auto n=std::isnan(key.number)?std::numeric_limits<double>::quiet_NaN():key.number;
        return std::hash<double>{}(n)^size_t(key.type);
    }
    void index(size_t at) {
        auto &table=object.ptr->collection->table;
        auto mask=table.size()-1;
        auto pos=hash(items[at])&mask;
        while (table[pos]) pos=(pos+1)&mask;
        table[pos]=uint32_t(at+1);
    }
    void rebuild() {
        auto &table=object.ptr->trackCollection().table;
        if (physical()<threshold) {
            table.clear();
            return;
        }
        size_t capacity=2*threshold;
        while (capacity<2*physical()) capacity*=2;
        table.assign(capacity,0);
        for (size_t i=0;i<items.size();i+=stride)
            if (items[i].type!=Tag::Hole) index(i);
    }
    size_t find(const V &key) const {
        const auto *state=object.ptr->collection.get();
        if (state&&!state->table.empty()) {
            const auto &table=state->table;
            const auto mask=table.size()-1;
            auto pos=hash(key)&mask;
            while (table[pos]) {
                size_t at=table[pos]-1;
                if (items[at].type!=Tag::Hole&&equalKey(items[at],key)) return at;
                pos=(pos+1)&mask;
            }
        } else {
            for (size_t i=0;i<items.size();i+=stride) if (equalKey(items[i],key)) return i;
        }
        return items.size();
    }
    bool contains(const V &key) const { return find(key)<items.size(); }
    void compact() {
        auto &state=*object.ptr->collection;
        // Reuse the old table for a prefix count. A live iterator must
        // resume at the same logical position even after many deletions.
        size_t keep=0;
        for (size_t i=0;i<physical();++i) {
            state.table[i]=uint32_t(keep);
            if (items[i*stride].type==Tag::Hole) continue;
            if (keep!=i) for (size_t j=0;j<stride;++j)
                items[keep*stride+j]=std::move(items[i*stride+j]);
            ++keep;
        }
        state.table[physical()]=uint32_t(keep);
        for (const auto &weak:state.cursors) {
            auto cursor=weak.lock();
            if (cursor&&cursor->backing.ptr==object.ptr) cursor->offset=state.table[cursor->offset];
        }
        items.resize(keep*stride);
        state.holes=0;
        rebuild();
    }
    void store(size_t at,V key,V value={}) {
        if (at==items.size()) {
            if (items.size()+stride>Context::maxArray) {
                if (size()*stride==items.size()) throw Limit("collection size limit");
                compact();
                at=items.size();
            }
            items.push_back(normalize(canonical(std::move(key))));
            if (map) items.push_back(std::move(value));
            if (physical()>=threshold) {
                const auto *state=object.ptr->collection.get();
                if (!state||state->table.size()<2*physical()) rebuild();
                else index(at);
            }
        } else if (map) items[at+1]=std::move(value);
    }
    bool erase(size_t at) {
        if (at==items.size()) return false;
        auto *state=object.ptr->collection.get();
        if (state&&!state->table.empty()) {
            // Preserve probe chains, but release both references now.
            // A subsequent insertion of this key appends a new entry.
            items[at]=hole;
            if (map) items[at+1]={};
            if (++state->holes*3>=physical()) compact();
        } else {
            object.ptr->removed(at/stride);
            items.erase(items.begin()+at,items.begin()+at+stride);
        }
        return true;
    }
    void clear() {
        object.ptr->removed(0,true);
        if (auto *state=object.ptr->collection.get()) {
            state->table.clear();
            state->holes=0;
        }
        items.clear();
    }
};

V groupBy(Context &c,bool map,const V &input,const V &fn) {
    if (!callable(fn)) fail("expected a grouping callback");
    auto out=map?c.create({{c.builtin("Map"),{}},{}}):c.make();
    if (!map) out.ptr->prototype={};
    auto it=c.iterator(input);
    // In the bundled player both grouping methods abandon an iterator
    // without calling return() when the grouping callback throws. This
    // differs from for-of and from ECMAScript GroupBy.
    size_t index=0;
    V value;
    while (c.advance(it,value)) {
        c.step();
        if (index>=Context::maxArray) throw Limit("grouping size limit");
        auto key=c.invoke(fn,{}, {value,V(double(index++))});
        V group;
        if (map) {
            Collection groups(out);
            auto at=groups.find(key);
            if (at<groups.items.size()) group=groups.items[at+1];
            else {
                group=c.array({});
                groups.store(at,key,group);
            }
        } else {
            const auto name=c.keyOf(key);
            if (auto *field=out.ptr->own(name)) group=field->value;
            else {
                group=c.array({});
                out.ptr->store(name,group);
            }
        }
        group.ptr->items.push_back(value);
    }
    return out;
}

// The right operand is a set-like record. Read size, has and keys once, in
// that order. Smaller operands govern intersection order and early exits.
V combine(Context &c,std::string_view op,const V &self,const V &other) {
    if (!other.ptr) fail("expected a set-like object");
    auto count=c.primitive(c.get({other,V("size")})).num();
    if (std::isnan(count)) fail("invalid set-like size");
    count=std::trunc(count);
    if (count<0) fail("negative set-like size","RangeError");
    auto has=c.get({other,V("has")});
    if (!callable(has)) fail("expected a set-like has method");
    auto keys=c.get({other,V("keys")});
    if (!callable(keys)) fail("expected a set-like keys method");
    Collection left(self);
    const bool subset=op=="isSubsetOf",superset=op=="isSupersetOf",disjoint=op=="isDisjointFrom";
    const double size=double(left.size());
    if ((subset&&size>count)||(superset&&size<count)) return V(false);
    const bool visitLeft=subset||((disjoint||op=="intersection"||op=="difference")&&size<=count);
    const bool predicate=subset||superset||disjoint;
    auto result=predicate?V{}:c.create({{c.builtin("Set"),{}},{}});
    if (!predicate&&!visitLeft&&op!="intersection") {
        auto &keys=result.ptr->items;
        keys.reserve(left.size());
        for (const auto &entry:left.items) if (entry.type!=Tag::Hole) keys.push_back(entry);
        if (keys.size()>=Collection::threshold) Collection(result).rebuild();
    }
    auto cursor=visitLeft?c.iterator(self,"values"):c.externalIterator(other,keys);
    IteratorScope close{c,cursor};
    V key;
    while (c.advance(cursor,key)) {
        c.step();
        const bool present=visitLeft?c.invoke(has,other,{key}).truth():left.contains(key);
        if (predicate) {
            if (present==disjoint) return V(false);
            continue;
        }
        Collection out(result);
        if ((op=="difference"&&!visitLeft)||(op=="symmetricDifference"&&present))
            out.erase(out.find(key));
        else if (op=="union"||op=="symmetricDifference"||(op=="intersection"?present:!present))
            out.store(out.find(key),key);
    }
    return predicate?V(true):result;
}
} // namespace

void installCollections(Context &c) {
    auto install=[&](const V &target,const std::string &name,const std::string &key,size_t arity) {
        auto fn=c.builtin(name+"."+key);
        fn.ptr->name=key;
        fn.ptr->arity=arity;
        target.ptr->store(key,fn,false);
    };
    install(c.globalValue("Object"),"Object","groupBy",2);
    const auto species=c.get({c.globalValue("Symbol"),V("species")}).key();
    for (const std::string name:{"Map","Set"}) {
        auto proto=c.make(),ctor=c.globalValue(name);
        ctor.ptr->store("prototype",proto,false);
        auto *slot=ctor.ptr->own("prototype");
        slot->writable=slot->configurable=false;
        c.define(ctor,species,c.builtin("collection.species"),'g',false);
        proto.ptr->store("constructor",ctor,false);
        proto.ptr->store(c.tagKey,V(name),false);
        proto.ptr->own(c.tagKey)->writable=false;
        c.define(proto,"size",c.builtin(name+".size"),'g',false);
        for (auto key:{"has","delete","forEach"}) install(proto,name,key,1);
        for (auto key:{"clear","values","entries"}) install(proto,name,key,0);
        if (name=="Map") {
            install(ctor,"Map","groupBy",2);
            install(proto,name,"get",1);
            install(proto,name,"keys",0);
            for (auto key:{"set","getOrInsert","getOrInsertComputed"}) install(proto,name,key,2);
            proto.ptr->store(c.iteratorKey,c.builtin("Map.entries"),false);
        } else {
            for (auto key:{"add","isDisjointFrom","isSubsetOf","isSupersetOf","intersection","union",
                           "symmetricDifference","difference"}) install(proto,name,key,1);
            proto.ptr->store("keys",c.builtin("Set.values"),false);
            proto.ptr->store(c.iteratorKey,c.builtin("Set.values"),false);
        }
    }
}

V collectionMethod(Context &c,const std::string &name,const V &self,const List &args) {
    if (name=="collection.species") return self;
    const auto first=arg(args,0),second=arg(args,1);
    const bool map=name.rfind("Map",0)==0;
    if (name=="Map.groupBy"||name=="Object.groupBy") return groupBy(c,map,first,second);
    const auto kind=map?Kind::Map:Kind::Set;
    if (name=="Map"||name=="Set") {
        if (c.newTarget().none()) fail(name+" requires new");
        self.ptr->kind=kind;
        if (!first.empty()) {
            auto add=c.get({self,V(map?"set":"add")});
            if (!callable(add)) fail("expected a collection initializer");
            auto it=c.iterator(first);
            IteratorScope close{c,it};
            V item;
            while (c.advance(it,item)) {
                c.step();
                if (map) {
                    if (!item.ptr) fail("expected an entry object");
                    c.invoke(add,self,{c.get({item,V(0.)}),c.get({item,V(1.)})});
                } else c.invoke(add,self,{item});
            }
        }
        return self;
    }
    if (!self.kind(kind)) fail("invalid collection receiver");
    const auto op=std::string_view(name).substr(4);
    Collection data(self);
    if (op=="size") return V(double(data.size()));
    if (op=="keys"||op=="values"||op=="entries") return c.iterator(self,std::string(op));
    if (op=="forEach") {
        if (!callable(first)) fail("expected a collection callback");
        auto cursor=c.iterator(self,"entries");
        V entry;
        while (c.advance(cursor,entry)) {
            c.step();
            c.invoke(first,second,{entry.ptr->items[1],entry.ptr->items[0],self});
        }
        return {};
    }
    if (op=="clear") {
        data.clear();
        return {};
    }
    if (!map&&op!="add"&&op!="has"&&op!="delete") return combine(c,op,self,first);
    const auto key=normalize(first);
    auto at=data.find(key);
    const bool found=at<data.items.size();
    if (op=="has") return V(found);
    if (op=="delete") return V(data.erase(at));
    if (op=="get") return found?data.items[at+1]:V{};
    if (op=="getOrInsert"||op=="getOrInsertComputed") {
        const bool compute=op=="getOrInsertComputed";
        if (compute&&!callable(second)) fail("expected a callable");
        if (found) return data.items[at+1];
        auto value=second;
        if (compute) {
            value=c.invoke(second,{}, {key});
            // Callback insertion may have placed this key before other
            // elements. The bundled player inserts the result at the end.
            data.erase(data.find(key));
        }
        data.store(data.items.size(),key,value);
        return value;
    }
    data.store(at,key,second);
    return self;
}
} // namespace JudasCompiled
