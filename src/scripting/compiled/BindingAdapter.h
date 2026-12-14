#pragma once
#include "Values.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <utility>

// The existing binding interface uses these names for borrowed and owned
// values. Here every value is an ordinary RAII-managed C++ object.
using JSContext = JudasCompiled::Context;
using JSValue = JudasCompiled::Value;
using JSValueConst = const JSValue;
using JSAtom = uint32_t;
inline constexpr uint32_t JS_ATOM_NULL=0, JS_GPN_STRING_MASK=1, JS_GPN_SYMBOL_MASK=2, JS_GPN_ENUM_ONLY=4;
inline constexpr int JS_PROMISE_NOT_A_PROMISE=-1;
inline const JSValue JS_UNDEFINED{}, JS_TRUE(true), JS_FALSE(false),
    JS_NULL(JudasCompiled::Tag::Null), JS_EXCEPTION(JudasCompiled::Tag::Exception);
struct JSPropertyEnum { bool is_enumerable; JSAtom atom; };
struct JSPropertyDescriptor { int flags=0; JSValue value,getter,setter; };
inline void *JS_GetContextOpaque(JSContext *c) { return c->host; }
inline void *JS_VALUE_GET_PTR(const JSValue &v) { return v.ptr.get(); }
inline bool JS_IsUndefined(const JSValue &v) { return v.none(); }
inline bool JS_IsNull(const JSValue &v) { return v.type==JudasCompiled::Tag::Null; }
inline bool JS_IsObject(const JSValue &v) { return bool(v.ptr); }
inline bool JS_IsArray(const JSValue &v) { return v.kind(JudasCompiled::Kind::Array); }
inline bool JS_IsString(const JSValue &v) { return v.type==JudasCompiled::Tag::String; }
inline bool JS_IsNumber(const JSValue &v) { return v.type==JudasCompiled::Tag::Number; }
inline bool JS_IsBool(const JSValue &v) { return v.type==JudasCompiled::Tag::Boolean; }
inline bool JS_IsFunction(JSContext *,const JSValue &v) { return callable(v); }
inline bool JS_IsException(const JSValue &v) { return v.type==JudasCompiled::Tag::Exception; }
inline int JS_GetClassID(const JSValue &v) {return v.ptr?int(v.ptr->kind)+1:0;}
inline bool JS_IsProxy(const JSValue &v) { return v.kind(JudasCompiled::Kind::Proxy); }
inline bool JS_IsSymbol(const JSValue &v) { return v.type==JudasCompiled::Tag::Symbol; }
inline bool JS_HasException(JSContext *c) { return !c->error.none(); }
inline JSValue JS_GetException(JSContext *c) { return std::exchange(c->error,JSValue{}); }
inline JSValue JS_NewObject(JSContext *c) {return c->make();}
inline JSValue JS_NewArray(JSContext *c) {return c->array();}
inline JSValue JS_NewBool(JSContext *,bool b) {return JSValue(b);}
inline JSValue JS_NewFloat64(JSContext *,double x) {return JSValue(x);}
inline JSValue JS_NewInt32(JSContext *,int32_t x) {return JSValue(double(x));}
inline JSValue JS_NewUint32(JSContext *,uint32_t x) {return JSValue(double(x));}
inline JSValue JS_NewString(JSContext *,const char *s) {return JSValue(s);}
inline JSValue JS_NewStringLen(JSContext *,const char *s,size_t n) {return JSValue(std::string(s,n));}
inline int JS_ToBool(JSContext *,const JSValue &v) {return v.truth();}
int ConvertBindingNumber(JSContext *,double *,const JSValue &);
bool ConvertBindingText(JSContext *,std::string &,const JSValue &);
inline int JS_ToFloat64(JSContext *c,double *out,const JSValue &v) {
    if (JS_IsNumber(v)) { *out=v.number; return 0; }
    return ConvertBindingNumber(c,out,v);
}
inline int JS_ToUint32(JSContext *c,uint32_t *out,const JSValue &v) {
    double number;
    const int status=JS_ToFloat64(c,&number,v);
    *out=JudasCompiled::uint32(number);
    return status;
}
inline const char *JS_ToCStringLen(JSContext *c,size_t *n,const JSValue &v) {
    std::string s;
    if (!ConvertBindingText(c,s,v)) {
        if (n) *n=0;
        return nullptr;
    }
    auto *copy=new char[s.size()+1];
    if (n) *n=s.size();
    std::memcpy(copy,s.c_str(),s.size()+1);
    return copy;
}
inline const char *JS_ToCString(JSContext *c,const JSValue &v) {return JS_ToCStringLen(c,nullptr,v);}
inline void JS_FreeCString(JSContext *,const char *s) {delete[] s;}
inline JSValue JS_DupValue(JSContext *,const JSValue &v) {return v;}
inline void JS_FreeValue(JSContext *,const JSValue &) {}
inline JSValue JS_GetGlobalObject(JSContext *c) {return c->global;}
inline JSValue JS_GetPrototype(JSContext *,const JSValue &v) {return v.ptr && v.ptr->prototype.ptr?v.ptr->prototype:JS_NULL;}
inline int JS_PromiseState(JSContext *,const JSValue &) {return JS_PROMISE_NOT_A_PROMISE;}
inline JSAtom JS_ValueToAtom(JSContext *c,const JSValue &v) {return c->atom(v.key());}
inline JSValue JS_AtomToString(JSContext *c,JSAtom k) {return JSValue(c->atoms.at(k));}
inline JSValue JS_AtomToValue(JSContext *c,JSAtom k) {return c->propertyKey(c->atoms.at(k));}
inline const char *JS_AtomToCString(JSContext *c,JSAtom k) {return JS_ToCString(c,JS_AtomToString(c,k));}
inline void JS_FreeAtom(JSContext *,JSAtom) {}
inline void js_free(JSContext *,void *ptr) {std::free(ptr);}
inline void JS_FreePropertyEnum(JSContext *c,JSPropertyEnum *ptr,uint32_t) {js_free(c,ptr);}
JSValue JS_ThrowTypeError(JSContext *,const char *,...);
JSValue JS_ThrowInternalError(JSContext *,const char *,...);
JSValue JS_ThrowReferenceError(JSContext *,const char *,...);
JSValue JS_ThrowRangeError(JSContext *,const char *,...);
inline JSValue JS_ThrowOutOfMemory(JSContext *c) {return JS_ThrowInternalError(c,"out of memory");}
JSValue JS_GetPropertyStr(JSContext *,const JSValue &,const char *);
int JS_SetPropertyStr(JSContext *,const JSValue &,const char *,JSValue);
JSValue JS_GetPropertyUint32(JSContext *,const JSValue &,uint32_t);
int JS_SetPropertyUint32(JSContext *,const JSValue &,uint32_t,JSValue);
JSValue JS_GetProperty(JSContext *,const JSValue &,JSAtom);
int JS_GetOwnPropertyNames(JSContext *,JSPropertyEnum **,uint32_t *,const JSValue &,int);
int JS_GetOwnProperty(JSContext *,JSPropertyDescriptor *,const JSValue &,JSAtom);
JSValue ParseBindingJson(JSContext *,const char *,size_t,const char *);
JSValue JS_JSONStringify(JSContext *,const JSValue &,const JSValue &,const JSValue &);
JSValue JS_Call(JSContext *,const JSValue &,const JSValue &,int,JSValue *);
JSValue JS_CallConstructor(JSContext *,const JSValue &,int,JSValue *);

// Borrowed byte access for synchronous batch calls. The view passed by
// the caller owns its backing buffer throughout the binding invocation.
enum JSTypedArrayEnum { JS_TYPED_ARRAY_BIG_UINT64, JS_TYPED_ARRAY_FLOAT64, JS_TYPED_ARRAY_NONE };
inline JSTypedArrayEnum JS_GetTypedArrayType(const JSValue &v) {
    if (!v.kind(JudasCompiled::Kind::Typed)) return JS_TYPED_ARRAY_NONE;
    if (v.ptr->element==JudasCompiled::Element::U64) return JS_TYPED_ARRAY_BIG_UINT64;
    if (v.ptr->element==JudasCompiled::Element::Double) return JS_TYPED_ARRAY_FLOAT64;
    return JS_TYPED_ARRAY_NONE;
}
// The ordinary-buffer predicate is stricter than JS_GetArrayBuffer.
// Batch bindings rely on it to reject shared backing stores.
inline bool JS_IsArrayBuffer(const JSValue &v) {return v.kind(JudasCompiled::Kind::Buffer)&&!v.ptr->shared;}
inline int JS_IsImmutableArrayBuffer(const JSValue &v) {return JS_IsArrayBuffer(v)?int(v.ptr->immutable):-1;}
inline JSValue JS_GetTypedArrayBuffer(JSContext *c,const JSValue &v,size_t *offset,size_t *bytes,size_t *width) {
    if (!v.kind(JudasCompiled::Kind::Typed)) return JS_ThrowTypeError(c,"expected typed array");
    if (v.ptr->invalidView()) return JS_ThrowTypeError(c,"typed array is detached or out of bounds");
    *offset=v.ptr->offset;
    *width=v.ptr->width();
    *bytes=v.ptr->viewLength() * *width;
    return v.ptr->backing;
}
inline uint8_t *JS_GetArrayBuffer(JSContext *,size_t *capacity,const JSValue &v) {
    if (!v.kind(JudasCompiled::Kind::Buffer)||v.ptr->detached) return nullptr;
    *capacity=v.ptr->bytes.size();
    return v.ptr->bytes.data();
}
