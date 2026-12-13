#include "Proxy.h"
#include <unordered_set>

namespace JudasCompiled {
using V=Value;
namespace {
V revoke(Context &,const V &proxy,const V &,const List &) {
    proxy.ptr->backing={};
    proxy.ptr->parent={};
    return {};
}
void invariant(bool valid) {
    if (!valid) fail("proxy trap violated target invariants");
}
} // namespace

V makeProxy(Context &c,const V &target,const V &handler,bool revocable) {
    if (revocable?!c.newTarget().none():c.newTarget().none())
        fail(revocable?"revocable is not a constructor":"Proxy requires new");
    if (!target.ptr||!handler.ptr) fail("proxy target and handler must be objects");
    auto proxy=c.make(Kind::Proxy);
    proxy.ptr->backing=target;
    proxy.ptr->parent=handler;
    proxy.ptr->prototype={};
    proxy.ptr->proxyCallable=callable(target);
    if (target.ptr->flavor==Flavor::Method) proxy.ptr->flavor=Flavor::Method;
    if (!revocable) return proxy;
    auto pair=c.make();
    pair.ptr->store("proxy",proxy);
    pair.ptr->store("revoke",c.function(revoke,proxy,"",0,Flavor::Method));
    return pair;
}

size_t arrayLength(Context &c,const V &v) {
    if (v.kind(Kind::Array)) return v.ptr->items.size();
    const double n=c.primitive(c.get({v,V("length")})).num();
    if (n>Context::maxArray) throw Limit("array-like length limit");
    return n>0?size_t(n):0;
}

bool isArray(const V &v) {
    auto *p=&v;
    while (p->kind(Kind::Proxy)) {
        if (!p->ptr->backing.ptr) fail("revoked proxy");
        p=&p->ptr->backing;
    }
    return p->kind(Kind::Array);
}

ProxyTrap::ProxyTrap(Context &context,const V &proxy,const char *name)
    : guard(context), c(context), target(proxy.ptr->backing), handler(proxy.ptr->parent) {
    if (!handler.ptr) fail("revoked proxy");
    fn=c.get({handler,V(name)});
    if (!fn.empty()&&!callable(fn)) fail(std::string("non-callable proxy trap ")+name);
}

V ProxyTrap::read(const std::string &key,const V &receiver) {
    if (!*this) return c.get({target,V(key)},false,&receiver);
    auto result=call({target,c.propertyKey(key),receiver});
    auto d=c.descriptor(target,key);
    if (d&&!d->configurable) {
        if (!d->accessor&&!d->writable) invariant(sameValue(result,d->value));
        if (d->accessor&&d->getter.none()) invariant(result.none());
    }
    return result;
}
bool ProxyTrap::write(const std::string &key,const V &value,const V &receiver) {
    if (!*this) return c.set(target,key,value,receiver);
    if (!call({target,c.propertyKey(key),value,receiver}).truth()) return false;
    auto d=c.descriptor(target,key);
    if (d&&!d->configurable) {
        if (!d->accessor&&!d->writable) invariant(sameValue(value,d->value));
        if (d->accessor) invariant(!d->setter.none());
    }
    return true;
}
bool ProxyTrap::has(const std::string &key) {
    if (!*this) return c.hasProperty(target,key);
    if (call({target,c.propertyKey(key)}).truth()) return true;
    if (auto d=c.descriptor(target,key)) invariant(d->configurable&&c.extensible(target));
    return false;
}
bool ProxyTrap::remove(const std::string &key) {
    if (!*this) return c.erase({target,V(key)},false).truth();
    if (!call({target,c.propertyKey(key)}).truth()) return false;
    if (auto d=c.descriptor(target,key)) invariant(d->configurable&&c.extensible(target));
    return true;
}
std::vector<std::string> ProxyTrap::keys(const V &proxy,bool enumerable,bool symbols) {
    std::vector<std::string> keys;
    if (!*this) keys=c.keys(target,false,true);
    else {
        auto list=call({target});
        if (!list.ptr) fail("expected proxy ownKeys result object");
        std::unordered_set<std::string> seen;
        for (const auto &key:c.arrayLike(list)) {
            if (key.type!=Tag::String&&key.type!=Tag::Symbol) fail("invalid proxy key");
            auto raw=key.key();
            if (!seen.insert(raw).second) fail("duplicate proxy key");
            keys.push_back(std::move(raw));
        }
        const bool open=c.extensible(target);
        for (const auto &key:c.keys(target,false,true)) {
            auto d=c.descriptor(target,key);
            if (!seen.erase(key)) invariant(open&&(!d||d->configurable));
        }
        if (!open) invariant(seen.empty());
    }
    std::vector<std::string> result;
    for (auto &key:keys) {
        if (!symbols&&symbolKey(key)) continue;
        if (enumerable) {
            auto d=c.descriptor(proxy,key);
            if (!d||!d->visible) continue;
        }
        result.push_back(std::move(key));
    }
    return result;
}
V ProxyTrap::invoke(const V &receiver,const List &args,const V *ctor) {
    if (!ctor) return *this?call({target,receiver,c.array(args)}):c.invoke(target,receiver,args);
    if (!*this) return c.create({{target,{}},args},*ctor);
    auto result=call({target,c.array(args),*ctor});
    if (!result.ptr) fail("proxy constructor returned a primitive");
    return result;
}

V Context::prototypeOf(const V &object) {
    if (object.kind(Kind::Proxy)) {
        ProxyTrap trap(*this,object,"getPrototypeOf");
        if (!trap) return prototypeOf(trap.target);
        auto proto=trap.call({trap.target});
        invariant(proto.ptr||proto.type==Tag::Null);
        if (!extensible(trap.target)) invariant(same(proto,prototypeOf(trap.target)));
        return proto;
    }
    if (!object.ptr) return primitivePrototype(object);
    return object.ptr->prototype.ptr?object.ptr->prototype:nullValue;
}
bool Context::extensible(const V &v) {
    if (!v.kind(Kind::Proxy)) return v.ptr&&v.ptr->extensible&&!v.ptr->frozen;
    ProxyTrap trap(*this,v,"isExtensible");
    if (!trap) return extensible(trap.target);
    const bool result=trap.call({trap.target}).truth();
    invariant(result==extensible(trap.target));
    return result;
}
bool Context::preventExtensions(const V &v) {
    if (!v.kind(Kind::Proxy)) {
        if (v.ptr) v.ptr->extensible=false;
        return true;
    }
    ProxyTrap trap(*this,v,"preventExtensions");
    if (!trap) return preventExtensions(trap.target);
    if (!trap.call({trap.target}).truth()) return false;
    invariant(!extensible(trap.target));
    return true;
}
} // namespace JudasCompiled
