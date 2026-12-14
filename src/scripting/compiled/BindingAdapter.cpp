#include "BindingAdapter.h"
#include <algorithm>
#include <cstdarg>
#include <limits>

using namespace JudasCompiled;
template<class F> static Value bridge(Context *c,F run) {
    try { return run(); }
    catch (const Fault &e) {
        try { c->error=c->caught(e); }
        catch (...) { c->error=e.value; }
    }
    catch (const std::exception &e) { c->error=Value(e.what()); }
    return JS_EXCEPTION;
}
// A public binding can receive an arbitrary object. Use the same primitive
// conversion and exception channel as the emitted JS operators. A failed
// coercion must return control to the binding's own validation code.
int ConvertBindingNumber(Context *c,double *out,const Value &v) {
    *out=std::numeric_limits<double>::quiet_NaN();
    return JS_IsException(bridge(c,[&] {
        *out=c->primitive(v).num();
        return Value{};
    }))?-1:0;
}
bool ConvertBindingText(Context *c,std::string &out,const Value &v) {
    return !JS_IsException(bridge(c,[&] {
        out=c->textOf(v);
        return Value{};
    }));
}
#define BINDING_ERROR(name, kind) \
Value name(Context *c,const char *format,...) { \
    char buffer[2048]; va_list args; va_start(args,format); \
    std::vsnprintf(buffer,sizeof(buffer),format,args); va_end(args); \
    c->error=c->makeError(#kind,Value(buffer)); return JS_EXCEPTION; \
}
BINDING_ERROR(JS_ThrowTypeError, TypeError)
BINDING_ERROR(JS_ThrowInternalError, InternalError)
BINDING_ERROR(JS_ThrowReferenceError, ReferenceError)
BINDING_ERROR(JS_ThrowRangeError, RangeError)
#undef BINDING_ERROR
Value JS_GetPropertyStr(Context *c,const Value &v,const char *key) {
    // Binding names are borrowed for this call. Indexed properties still
    // need the array, view and string rules in the general lookup.
    if (key[0]>='0'&&key[0]<='9') return bridge(c,[&]{return c->get({v,Value(key)});});
    return bridge(c,[&]{return c->readNamed(v,key,uint8_t(key[0]));});
}
Value JS_GetProperty(Context *c,const Value &v,JSAtom atom) {
    return bridge(c,[&]{return c->get({v,JS_AtomToString(c,atom)});});
}
Value JS_GetPropertyUint32(Context *c,const Value &v,uint32_t index) {
    return bridge(c,[&]{return c->get({v,Value(double(index))});});
}
int JS_SetPropertyStr(Context *c,const Value &v,const char *key,Value value) {
    return JS_IsException(bridge(c,[&]{
        if (!v.kind(Kind::Plain)) return c->put({{v,Value(key)},std::move(value)});
        auto receiver=v;
        // Transform and vector records usually need three or four properties.
        if (receiver.ptr->properties.empty()) receiver.ptr->properties.reserve(4);
        if (!c->set(receiver,key,canonical(std::move(value)),receiver)) fail(std::string("cannot write property ")+key);
        return Value{};
    }))?-1:1;
}
int JS_SetPropertyUint32(Context *c,const Value &v,uint32_t index,Value value) {
    return JS_IsException(bridge(c,[&]{return c->put({{v,Value(double(index))},std::move(value)});}))?-1:1;
}
int JS_GetOwnPropertyNames(Context *c, JSPropertyEnum **items,uint32_t *n,const Value &v,int flags) {
    *items=nullptr;
    *n=0;
    if (!v.ptr) return -1;
    // ownKeys and descriptor traps can execute script. Report script faults
    // through the binding exception channel so callers can validate options
    // or propagate the original error. Leave resource limits fatal.
    std::vector<std::string> keys;
    try {
        keys=c->keys(v,(flags&JS_GPN_ENUM_ONLY)!=0,(flags&JS_GPN_SYMBOL_MASK)!=0);
    } catch (const Fault &fault) {
        c->error=c->caught(fault);
        return -1;
    }
    if (!(flags&JS_GPN_STRING_MASK)) keys.erase(std::remove_if(keys.begin(),keys.end(),
        [](const auto &k){return !JudasCompiled::symbolKey(k);}),keys.end());
    if (keys.empty()) return 0;
    auto *p=static_cast<JSPropertyEnum *>(std::calloc(keys.size(),sizeof(JSPropertyEnum)));
    if (!p) return -1;
    try {
        for (size_t i=0;i<keys.size();++i) {
            auto *field=v.ptr->own(keys[i]);
            p[i]={field?field->visible:keys[i]!="length",c->atom(keys[i])};
        }
    } catch (...) {std::free(p);throw;}
    *items=p;
    *n=uint32_t(keys.size());
    return 0;
}
int JS_GetOwnProperty(Context *c,JSPropertyDescriptor *d,const Value &v,JSAtom atom) {
    if (!v.ptr) return -1;
    const auto key=c->atoms.at(atom);
    bool visible=true;
    if (auto *p=v.ptr->own(key)) {
        d->value=p->value;
        d->getter=p->getter;
        d->setter=p->setter;
        visible=p->visible;
    } else if (JS_IsArray(v)) {
        d->value=JS_GetProperty(c,v,atom);
        visible=key!="length";
    } else return 0;
    d->flags=visible?4:0;
    return 1;
}
Value ParseBindingJson(Context *c,const char *data,size_t n,const char *) {
    return bridge(c,[&]{return c->parse(std::string(data,n));});
}
Value JS_JSONStringify(Context *c,const Value &v,const Value &,const Value &) {
    return bridge(c,[&]{return Value(c->json(v));});
}
Value DrainNativeJobs(Context *c) {
    return bridge(c,[&]{ c->drainJobs(); return Value{}; });
}
Value JS_Call(Context *c,const Value &fn,const Value &self,int n,Value *args) {
    return bridge(c,[&]{
        c->begin();
        return c->invoke(fn,self,n?List(args,args+n):List{});
    });
}
Value JS_CallConstructor(Context *c,const Value &ctor,int n,Value *args) {
    return bridge(c,[&]{
        c->begin();
        return c->create({{ctor,{}},n?List(args,args+n):List{}});
    });
}
