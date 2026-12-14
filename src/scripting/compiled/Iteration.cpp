#include "Values.h"
#include "Proxy.h"
#include "StandardLibrary.h"
#include <algorithm>
#include <iterator>
#include <unordered_set>

namespace JudasCompiled {
using V = Value;
void Object::removed(size_t index,bool all) {
    if (!collection) return;
    auto &cursors=collection->cursors;
    cursors.erase(std::remove_if(cursors.begin(),cursors.end(),[&](const auto &w){
        auto cursor=w.lock();
        if (!cursor || cursor->backing.ptr.get()!=this) return true;
        if (all) cursor->offset=0;
        else if (cursor->offset>index) --cursor->offset;
        return false;
    }),cursors.end());
}
static V builtinCursor(Context &c,const V &receiver,const char *tag,const std::string &mode) {
    auto it=c.make(Kind::Iterator);
    it.ptr->backing=receiver;
    it.ptr->prototype=cursorPrototype(c,tag);
    it.ptr->builtin=std::string("cursor.")+tag+".next";
    it.ptr->name=mode;
    return it;
}
V Context::arrayIterator(const V &v,const std::string &mode) {
    if (v.empty()) fail("invalid array iterator receiver");
    // The generic Array method boxes primitives once. In particular it
    // visits UTF-16 indices, unlike the string's own code point iterator.
    return builtinCursor(*this,v.ptr?v:box(v),"Array Iterator",mode);
}
V Context::iterator(const V &v, const std::string &mode) {
    // Internal records (for-in and a partially consumed pattern) already
    // have a next method. Public cursors must consult Symbol.iterator.
    if (mode.empty()&&v.kind(Kind::Iterator)&&
        (v.ptr->name=="for-in"||v.ptr->name=="external"||!standard.ptr)) return v;
    if (mode.empty()) return externalIterator(v,get({v,V(iteratorKey)}));
    if (v.type==Tag::String) return builtinCursor(*this,v,"String Iterator",mode);
    if (!v.kind(Kind::Map)&&!v.kind(Kind::Set)) return arrayIterator(v,mode);
    auto it=builtinCursor(*this,v,v.kind(Kind::Map)?"Map Iterator":"Set Iterator",mode);
    it.ptr->collectionCursor=true;
    auto &cursors=v.ptr->trackCollection().cursors;
    if (cursors.size()>=64) v.ptr->removed(maxArray);
    cursors.emplace_back(it.ptr);
    return it;
}
V Context::externalIterator(const V &object,const V &method,bool closeOnNextError) {
    if (!callable(method)) fail("value is not iterable");
    auto cursor=method.ptr->builtin=="iterate.values"?arrayIterator(object,"values"):
                method.ptr->builtin=="iterate.entries"?arrayIterator(object,"entries"):invoke(method,object,{});
    if (!cursor.ptr) fail("iterator must be an object");
    // A single iterator can have several consumers. Capture next once per
    // acquisition and look up return only on a premature exit. An empty
    // items list denotes the unmodified built-in next on its own receiver.
    auto it=make(Kind::Iterator);
    it.ptr->name="external";
    it.ptr->backing=cursor;
    V next;
    try { next=get({cursor,V("next")}); }
    catch (...) {
        if (closeOnNextError) {
            // Preserve the acquisition error even if return() also fails.
            try { closeIterator(it); } catch (...) {}
        }
        throw;
    }
    if (!cursor.kind(Kind::Iterator)||!next.kind(Kind::Function)||cursor.ptr->builtin.empty()||
        next.ptr->builtin!=cursor.ptr->builtin)
        it.ptr->items.push_back(std::move(next));
    return it;
}
IteratorScope IteratorScope::loop(Context &c,V source) {
    if (source.kind(Kind::Array)&&source.ptr->prototype.ptr==c.arrayProto.ptr&&
        !source.ptr->own(c.iteratorKey)&&c.defaultArrayIterator())
        return {c,std::move(source)};
    return {c,c.iterator(source)};
}
bool IteratorScope::advance(V &item) {
    if (!cursor.kind(Kind::Array)) return context.advance(cursor,item);
    // Like the built-in next method, check length on every step. A
    // previous iteration may have resized the array or installed getters.
    const auto &items=cursor.ptr->items;
    if (position>=items.size()) {
        cursor={};
        return false;
    }
    const auto i=position++;
    if (!cursor.ptr->indexed&&items[i].type!=Tag::Hole) {
        item=items[i];
        return true;
    }
    try {
        item=context.get({cursor,V(double(i))});
        return true;
    } catch (...) {
        // An abrupt next does not invoke return.
        cursor={};
        throw;
    }
}
V Context::enumerate(const V &object) {
    // Snapshot keys once. Suppress inherited duplicates even when the
    // nearer property is non-enumerable. advance() checks for deletions.
    auto it=make(Kind::Iterator);
    it.ptr->name="for-in";
    if (object.empty()) return it;
    it.ptr->backing=box(object);
    std::unordered_set<std::string> seen;
    for (auto current=it.ptr->backing;;current=prototypeOf(current)) {
        if (current.empty()) break;
        const auto *p=&current;
        for (const auto &key:keys(*p,false)) {
            if (!seen.insert(key).second) continue;
            if (seen.size()>maxArray) throw Limit("enumeration size limit");
            if (p->kind(Kind::Proxy)) {
                auto d=descriptor(*p,key);
                if (!d||!d->visible) continue;
            } else if (p->kind(Kind::Function)) {
                // The default name, length and prototype may have no
                // stored field yet. They still shadow inherited keys.
                if (auto *prop=p->ptr->own(key); !prop||!prop->visible) continue;
            } else if (p->ptr) {
                if (auto *prop=p->ptr->own(key); prop && !prop->visible) continue;
            }
            if (key=="length" && (p->kind(Kind::Array)||p->stringBox())) continue;
            it.ptr->items.emplace_back(key);
        }
        if (!p->ptr || (!p->kind(Kind::Proxy)&&!p->ptr->prototype.ptr)) break;
        step();
    }
    return it;
}
bool Context::advanceGeneric(const V &it, V &value,bool retainOnError) {
    if (!it.kind(Kind::Iterator)) fail("invalid iterator receiver");
    auto &obj=*it.ptr;
    auto &input=obj.backing;
    if (input.none()) return false;
    if (obj.name=="match-all") return nextMatch(it,value);
    if (obj.name=="external") {
        try {
            if (obj.items.empty()) {
                if (advance(input,value)) return true;
            } else {
                auto result=invoke(obj.items[0],input,{});
                if (!result.ptr) fail("iterator result must be an object");
                if (!get({result,V("done")}).truth()) {
                    value=get({result,V("value")});
                    return true;
                }
            }
        } catch (...) {
            if (!retainOnError) input={};
            throw;
        }
    } else if (obj.name=="for-in") {
        while (obj.offset<obj.items.size()) {
            const auto &key=obj.items[obj.offset++];
            // The bundled QuickJS enumerator does not fire a second proxy
            // trap to check whether each previously enumerated key survived.
            if (input.kind(Kind::Proxy)||hasProperty(input,key.text())) { value=key; return true; }
        }
    } else if (input.ptr&&!input.kind(Kind::Array)&&!input.kind(Kind::Typed)&&!obj.collectionCursor) {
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
        while (obj.offset<size) {
            const auto i=obj.offset++;
            if ((map||set)&&items[map?2*i:i].type==Tag::Hole) continue;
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
            defaultArrayIterator()&&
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
    return defaultArrayIterator();
}
bool Context::defaultArrayIterator() const {
    const auto *method=arrayProto.ptr->own(iteratorKey);
    if (!method||method->accessor||!method->value.kind(Kind::Function)||
        method->value.ptr->builtin!="iterate.values") return false;
    // The prototype is published lazily. Before publication scripts have
    // no way to override its next method.
    const auto &proto=arrayNext.ptr->backing;
    if (!proto.ptr) return true;
    const auto *next=proto.ptr->own("next");
    return next&&!next->accessor&&next->value.ptr==arrayNext.ptr;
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
} // namespace JudasCompiled
