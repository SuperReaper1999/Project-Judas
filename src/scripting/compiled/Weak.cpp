#include "Values.h"
#include <algorithm>
#include <unordered_map>

namespace JudasCompiled {
using V=Value;

void Context::installWeak() {
    for (const std::string name:{"WeakMap","WeakSet","WeakRef","FinalizationRegistry"}) {
        auto ctor=builtin(name),prototype=make();
        global.ptr->store(name,ctor,false);
        ctor.ptr->store("prototype",prototype,false);
        auto *entry=ctor.ptr->own("prototype");
        entry->writable=entry->configurable=false;
        prototype.ptr->store("constructor",ctor,false);
        prototype.ptr->store(tagKey,V(name),false);
        prototype.ptr->own(tagKey)->writable=false;
        auto method=[&](const char *key){ prototype.ptr->store(key,builtin(name+"."+key),false); };
        if (name=="WeakRef") method("deref");
        else if (name=="FinalizationRegistry") { method("register"); method("unregister"); }
        else {
            method("has");
            method("delete");
            if (name=="WeakMap") { method("get"); method("set"); method("getOrInsert"); method("getOrInsertComputed"); }
            else method("add");
        }
    }
}
V Context::weakMethod(const std::string &name,const V &self,const List &args) {
    const auto key=arg(args,0);
    const auto dot=name.find('.');
    const auto owner=name.substr(0,dot);
    const auto kind=owner=="WeakMap"?Kind::WeakMap:owner=="WeakSet"?Kind::WeakSet:
                    owner=="FinalizationRegistry"?Kind::FinalizationRegistry:Kind::WeakRef;
    auto entry=[&](const V &value) {
        WeakEntry e;
        if (value.ptr) e.object=value.ptr;
        else if (value.type==Tag::Symbol) {
            auto known=registry.find(value.text());
            if (known!=registry.end()&&same(known->second,value)) fail("registered symbol cannot be held weakly");
            e.symbol=size_t(value.number);
        } else fail("expected an object or non-registered symbol");
        return e;
    };
    auto keep=[&](const V &value) {
        if (weakRoots.size()>=maxArray) throw Limit("weak reference lifetime limit");
        weakRoots.push_back(value);
    };
    if (dot==std::string::npos) {
        if (newTarget().none()) fail(name+" requires new");
        self.ptr->kind=kind;
        self.ptr->weak=std::make_unique<std::vector<WeakEntry>>();
        if (kind==Kind::FinalizationRegistry) {
            if (!callable(key)) fail("cleanup callback must be callable");
            self.ptr->backing=key;
        } else if (kind==Kind::WeakRef) {
            self.ptr->weak->push_back(entry(key));
            keep(key);
        } else if (!key.empty()) {
            auto add=get({self,V(kind==Kind::WeakMap?"set":"add")});
            if (!callable(add)) fail("invalid weak collection initializer");
            auto it=iterator(key);
            IteratorScope close{*this,it};
            V item;
            while (advance(it,item)) {
                step();
                if (kind==Kind::WeakMap) {
                    if (!item.ptr) fail("expected a map entry");
                    invoke(add,self,{get({item,V("0")}),get({item,V("1")})});
                } else invoke(add,self,{item});
            }
        }
        return self;
    }
    if (!self.kind(kind)) fail("invalid "+owner+" receiver");
    auto &entries=*self.ptr->weak;
    const auto op=name.substr(dot+1);
    if (kind==Kind::WeakRef) {
        if (entries.empty()) return {};
        auto &e=entries.front();
        V value;
        if (e.symbol!=WeakEntry::none) value=symbols.at(e.symbol);
        else {
            value.ptr=e.object.lock();
            if (!value.ptr) return {};
            value.type=Tag::Object;
        }
        keep(value);
        return value;
    }
    const auto matches=[&](const WeakTarget &e){
        if (e.symbol!=WeakEntry::none) return key.type==Tag::Symbol&&size_t(key.number)==e.symbol;
        return key.ptr&&e.object.lock()==key.ptr;
    };
    if (kind==Kind::FinalizationRegistry) {
        auto cell=entry(key); // The unregister token must also be a valid weak key.
        if (op=="unregister") {
            const auto before=entries.size();
            entries.erase(std::remove_if(entries.begin(),entries.end(),[&](const WeakEntry &e){
                return e.token&&matches(*e.token);
            }),entries.end());
            return V(before!=entries.size());
        }
        if (same(key,self)) return {}; // The reference ignores self-registration.
        cell.value=arg(args,1);
        if (same(key,cell.value)) fail("held value cannot be the target");
        const auto token=arg(args,2);
        if (!token.none()) cell.token=std::make_unique<WeakTarget>(entry(token));
        if (entries.size()>=maxArray) throw Limit("finalization registry limit");
        entries.push_back(std::move(cell));
        return {};
    }
    auto found=std::find_if(entries.begin(),entries.end(),matches);
    if (op=="getOrInsert"||op=="getOrInsertComputed") {
        auto value=arg(args,1);
        const bool compute=op=="getOrInsertComputed";
        if (compute&&!callable(value)) fail("expected a callable");
        if (found!=entries.end()) return found->value;
        entry(key); // Invalid keys fail before any callback runs.
        if (compute) value=invoke(value,{}, {key});
        // Reacquire the entry after the callback, which can mutate the map.
        weakMethod("WeakMap.set",self,{key,value});
        return value;
    }
    if (op=="has") return V(found!=entries.end());
    if (op=="get") return found==entries.end()?V{}:found->value;
    if (op=="delete") {
        if (found==entries.end()) return V(false);
        entries.erase(found);
        return V(true);
    }
    if (found==entries.end()) {
        if (entries.size()>=maxArray) throw Limit("weak collection limit");
        entries.push_back(entry(key));
        found=entries.end()-1;
    }
    if (kind==Kind::WeakMap) found->value=arg(args,1);
    return self;
}

// Mark a weak-map value only when both the collection and the key have
// separate paths from roots. A value can itself be another live key. Process
// deferred edges as that key is discovered, even across several collections.
void Context::traceWeak(const std::vector<ObjectRef> &live) {
    const size_t none=WeakEntry::none;
    std::vector<size_t> internal(symbols.size(),1); // one entry in the symbol table
    std::vector<bool> marked(symbols.size());
    for (auto &object:live) object->edges([&](const V &v){
        if (v.type==Tag::Symbol) ++internal.at(size_t(v.number));
    });
    struct Node { Object *object; size_t symbol; };
    std::vector<Node> work;
    auto mark=[&](Object *object,size_t symbol) {
        if (object&&!object->marked) {
            object->marked=true;
            work.push_back({object,none});
        } else if (symbol!=none&&!marked.at(symbol)) {
            marked[symbol]=true;
            work.push_back({nullptr,symbol});
        }
    };
    auto follow=[&](const V &v) {
        if (v.ptr) mark(v.ptr.get(),none);
        else if (v.type==Tag::Symbol) mark(nullptr,size_t(v.number));
    };
    for (const auto &v:live) if (size_t(v.use_count())>1+v->internal) mark(v.get(),none);
    for (size_t i=0;i<symbols.size();++i)
        if (size_t(symbols[i].ptr.use_count())>internal[i]) mark(nullptr,i);
    std::unordered_multimap<const void*,const V*> waiting;
    auto id=[&](const Node &key)->const void* {
        if (key.object) return key.object;
        return key.symbol!=none?&symbols.at(key.symbol):nullptr;
    };
    auto liveKey=[&](const Node &key) {
        return key.object?key.object->marked:key.symbol!=none&&marked.at(key.symbol);
    };
    auto node=[](const WeakEntry &e){ return Node{e.object.lock().get(),e.symbol}; };
    while (!work.empty()) {
        auto key=work.back();
        work.pop_back();
        auto range=waiting.equal_range(id(key));
        for (auto it=range.first;it!=range.second;++it) follow(*it->second);
        waiting.erase(range.first,range.second);
        auto *object=key.object;
        if (!object) continue;
        object->edges(follow,false);
        for (const auto &property:object->properties) if (!property.restricted&&symbolKey(property.key)) {
            if (auto symbol=indexOf(property.key.substr(1))) mark(nullptr,*symbol);
        }
        if (object->kind==Kind::FinalizationRegistry) continue;
        if (object->weak) for (auto &entry:*object->weak) {
            auto k=node(entry);
            if (liveKey(k)) follow(entry.value);
            else if (id(k)) waiting.emplace(id(k),&entry.value);
        }
    }
    for (const auto &object:live) if (object->marked&&object->weak) {
        auto &entries=*object->weak;
        entries.erase(std::remove_if(entries.begin(),entries.end(),
            [&](const WeakEntry &entry){
                if (liveKey(node(entry))) return false;
                if (object->kind==Kind::FinalizationRegistry) {
                    // Never run user code from a mark/sweep or allocate a JS
                    // function here. Retain excess cells for a later sweep.
                    if (jobs.size()>=maxJobs) return false;
                    jobs.push_back({object->backing,entry.value});
                }
                return true;
            }),entries.end());
    }
}
} // namespace JudasCompiled
