#include "Values.h"
#include "Proxy.h"
#include "BinaryText.h"
#include "Collections.h"
#include "Errors.h"
#include "StandardLibrary.h"
#include "Numbers.h"
#include "Integers.h"
#include "Generators.h"
#include <algorithm>
#include <chrono>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>
#include <sstream>

namespace JudasCompiled {
using V=Value;
static bool oneOf(const std::string &key,std::initializer_list<const char*> choices) {
    for (auto *s : choices) if (key==s) return true;
    return false;
}
static size_t lengthOf(const V &v) {
    double n=v.num();
    if (!(n>=0 && n<=Context::maxArray && std::trunc(n)==n)) fail("invalid array size","RangeError");
    return size_t(n);
}
static double monotonicMilliseconds() {
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
void Context::install() {
    global.ptr->store("globalThis",global,false);
    for (auto *name : {"Number","String","Array","Object","Boolean",
                       "Math","Map","Set","JSON","BigInt","performance","Reflect","Function"}) {
        V value=oneOf(name,{"Math","JSON","performance","Reflect"}) ? make() : builtin(name);
        global.ptr->store(name,value,false);
    }
    installErrors(*this);
    globalValue("Function").ptr->store("prototype",functionProto,false);
    installSymbols();
    for (auto key:{"caller","arguments"}) {
        auto restricted=builtin("function.restricted");
        define(functionProto,key,restricted,'g',false);
        define(functionProto,key,restricted,'s',false);
    }
    for (auto *key:{"call","apply","bind","toString"})
        functionProto.ptr->store(key,builtin(std::string("function.")+key),false);
    for (auto key:{"fileName","lineNumber","columnNumber"})
        define(functionProto,key,builtin(std::string("function.get ")+key),'g',false);
    functionProto.ptr->store("constructor",globalValue("Function"),false);
    functionProto.ptr->store(instanceKey,builtin("function.hasInstance"),false);
    functionProto.ptr->own(instanceKey)->configurable=functionProto.ptr->own(instanceKey)->writable=false;
    installArrays();
    installBinaryText(*this);
    auto putMethods=[&](const std::string &name,std::initializer_list<const char*> keys) {
        V target=globalValue(name);
        for (auto *key:keys) target.ptr->store(key,builtin(name+"."+key),false);
    };
    installNumbers(*this);
    installPrimitives();
    installRegex();
    putMethods("BigInt",{"asIntN","asUintN"});
    putMethods("Object",{"keys","entries","values","assign","fromEntries","freeze","getOwnPropertyDescriptors",
                         "getOwnPropertyNames","getOwnPropertySymbols","getOwnPropertyDescriptor","getPrototypeOf","hasOwn","defineProperties",
                         "defineProperty","create","setPrototypeOf","is","isSealed","isFrozen","seal","preventExtensions",
                         "isExtensible"});
    putMethods("Reflect",{"construct","apply","get","set","deleteProperty","defineProperty","getOwnPropertyDescriptor",
                          "ownKeys","has","isExtensible","preventExtensions","getPrototypeOf","setPrototypeOf"});
    objectProto.ptr->store("constructor",globalValue("Object"),false);
    for (auto *key:{"hasOwnProperty","isPrototypeOf","propertyIsEnumerable","toString","valueOf"})
        objectProto.ptr->store(key,builtin(std::string("object.")+key),false);
    define(objectProto,"__proto__",builtin("object.getProto"),'g',false);
    define(objectProto,"__proto__",builtin("object.setProto"),'s',false);
    arrayProto.ptr->store("toString",builtin("toString"),false);
    putMethods("Array",{"isArray","from","of"});
    installDate();
    installWeak();
    global.ptr->store("Proxy",builtin("Proxy"),false);
    putMethods("Proxy",{"revocable"});
    putMethods("performance",{"now"});
    timeOrigin=monotonicMilliseconds();
    globalValue("performance").ptr->store("timeOrigin",V(timeOrigin));
    putMethods("JSON",{"parse","stringify","rawJSON","isRawJSON"});
    putMethods("String",{"fromCodePoint","fromCharCode","raw"});
    for (auto name:{"escape","unescape","encodeURIComponent","encodeURI","decodeURIComponent","decodeURI"})
        global.ptr->store(name,builtin(name),false);
    globalValue("Object").ptr->store("prototype",objectProto,false);
    globalValue("Array").ptr->store("prototype",arrayProto,false);
    auto methods=[&](V target,const std::string &prefix,std::initializer_list<const char*> keys) {
        for (auto key:keys) target.ptr->store(key,builtin(prefix+key),false);
    };
    arrayProto.ptr->store("constructor",globalValue("Array"),false);
    methods(arrayProto,"array.",{"push","pop","shift","unshift","slice","splice","map","reduce","reduceRight",
            "some","every","filter","find","findLast","findIndex","findLastIndex","forEach","flatMap","flat",
            "join","toLocaleString","fill","reverse","sort","indexOf","lastIndexOf","includes","at","concat","copyWithin",
            "with","toSorted","toReversed","toSpliced"});
    methods(arrayProto,"iterate.",{"entries","keys","values"});
    arrayProto.ptr->store(iteratorKey,builtin("iterate.values"),false);
    installCollections(*this);
    speciesKey=get({globalValue("Symbol"),V("species")}).key();
    define(globalValue("Array"),speciesKey,builtin("collection.species"),'g',false);
    auto tag=[&](const V &v,const char *key) {
        v.ptr->store(tagKey,V(key),false);
        v.ptr->own(tagKey)->writable=false;
    };
    for (const auto key:{"Math","Reflect","JSON","Atomics"}) tag(globalValue(key),key);
    for (const auto key:{"BigInt","Symbol","ArrayBuffer","SharedArrayBuffer","DataView"})
        tag(get({globalValue(key),V("prototype")}),key);
    // Record constructor capability when installing the intrinsics. Later
    // writes to a method's public prototype cannot make it constructible.
    // Proxy is itself a constructor without a prototype property.
    for (auto &[name,fn]:builtins) {
        auto *prototype=fn.ptr->own("prototype");
        fn.ptr->constructor=name=="Proxy"||prototype;
        if (prototype) prototype->writable=prototype->configurable=false;
    }
    global.ptr->store("queueMicrotask",builtin("queueMicrotask"),false);
    auto dispatch=builtin("queueAsyncTask");
    dispatch.ptr->store("after",builtin("queueAsyncTask.after"),false);
    global.ptr->store("queueAsyncTask",dispatch,false);
    standard=buildStandardLibrary(*this,{},{},{});
    // The engine wrapper calls through the same private namespace as the
    // lowering helpers. Aliasing the public global cannot expose this function.
    standard.ptr->store("__judas",builtin("__judas"),false);
    // Keep lowering helpers private. Only public constructors enter the
    // script global environment.
    for (const auto key:{"Iterator","DOMException","DisposableStack","AsyncDisposableStack","Promise"})
        global.ptr->store(key,get({standard,V(key)}),false);
    ticks=0;
}
// The public iterator prototype is defined by engine-owned JudasJS.
// The cursor and its next method still belong to the underlying storage.
V cursorPrototype(Context &c,const std::string &tag) {
    auto next=c.builtin("cursor."+tag+".next");
    auto proto=next.ptr->backing;
    if (!proto.ptr) {
        proto=c.make();
        // The library's own top-level loops can run before Iterator is
        // published. Do not cache a prototype from this bootstrap phase.
        auto base=c.globalValue("Iterator");
        if (base.ptr) {
            proto.ptr->prototype=c.get({base,V("prototype")});
            next.ptr->backing=proto;
        }
        proto.ptr->store(c.tagKey,V(tag),false);
        proto.ptr->own(c.tagKey)->writable=false;
        proto.ptr->store("next",next,false);
    }
    return proto;
}
V Context::method(const V &self, const std::string &key) {
    if (key==iteratorKey) {
        if (self.kind(Kind::Arguments)) return builtin("iterate.values");
    }
    if (!self.ptr&&!self.empty()) return get({primitivePrototype(self),V(key)},false,&self);
    return {};
}
V Context::dispatch(const std::string &name,const V &self,const List &a) {
    // Array methods read their own arguments. Dispatch them before copying
    // the first three values for other families, especially in inner loops.
    if (name.rfind("array.",0)==0) return arrayMethod(name.substr(6),self,a);
    if (name.rfind("string.",0)==0) {
        const auto method=std::string_view(name).substr(7);
        if (method=="split"||method=="replace"||method=="replaceAll"||method=="search"||
            method=="match"||method=="matchAll") return regexMethod(name,self,a);
        if (method=="localeCompare"||method=="concat"||method=="normalize"||
            method=="isWellFormed"||method=="toWellFormed") return stringUtility(name,self,a);
        if (method=="valueOf"||method=="toString") {
            const auto &value=self.unbox();
            if (value.type!=Tag::String) fail("incompatible primitive receiver");
            return value;
        }
        if (method=="iterator") {
            if (self.empty()) fail("invalid string iterator receiver");
            return iterator(V(textOf(self)),"values");
        }
        return textMethod(name,self,a);
    }
    if (name=="String"||name=="Boolean"||name=="Number") {
        // A conversion only inspects the first argument. Reuse an immutable
        // string when possible and retain normal constructor boxing below.
        const auto first=arg(a,0);
        V value;
        if (name=="String") {
            if (first.type==Tag::Symbol&&newTarget().none())
                return symbolMethod("symbol.toString",first,{});
            value=first.type==Tag::String?first:V(a.empty()?"":textOf(first));
        } else if (name=="Number") {
            auto number=primitive(first);
            value=V(a.empty()?0.:number.type==Tag::Integer?parseNumber(number.text()):number.num());
        } else value=V(first.truth());
        return newTarget().none()?value:box(value,self);
    }
    if (!name.empty()&&(name.front()=='M'||name.front()=='S')&&
        (name=="Map"||name=="Set"||name.rfind("Map.",0)==0||name.rfind("Set.",0)==0))
        return collectionMethod(*this,name,self,a);
    if (name=="Object.groupBy"||name=="collection.species") return collectionMethod(*this,name,self,a);
    if (name=="atob"||name=="btoa"||name.rfind("bytes.",0)==0) return binaryText(*this,name,self,a);
    if (name.rfind("Math.",0)==0) {
        if (name=="Math.sumPrecise") return preciseSum(*this,arg(a,0));
        // Numeric methods convert only the parameters they use. Extra
        // arguments were evaluated at the call site but must not be coerced.
        if (std::none_of(a.begin(),a.end(),[](const V &v){return bool(v.ptr);})) return numberMethod(name,self,a);
        const auto count=oneOf(name,{"Math.max","Math.min","Math.hypot"})?a.size():
            oneOf(name,{"Math.pow","Math.imul","Math.atan2"})?size_t(2):size_t(name!="Math.random");
        // Finish ToNumber for each argument before taking the next one.
        // A Symbol or BigInt error prevents later valueOf calls.
        List values;
        values.reserve(std::min(count,a.size()));
        for (size_t i=0;i<std::min(count,a.size());++i) values.emplace_back(primitive(a[i]).num());
        return numberMethod(name,self,values);
    }
    if (name.rfind("generator.",0)==0) return generatorMethod(*this,name,self,a);
    if (name=="__judas") {
        if (!native) fail("engine unavailable");
        // The registered handlers synchronously borrow the argument
        // vector. Retained values take their own references.
        auto v=native(this,{},int(a.size()),a.data());
        if (v.type==Tag::Exception) {
            auto e=error;
            error={};
            throw Fault{e};
        }
        return v;
    }
    const auto first=arg(a,0), second=arg(a,1), third=arg(a,2);
    if (name=="Symbol"||name.rfind("Symbol.",0)==0||name.rfind("symbol.",0)==0)
        return symbolMethod(name,self.unbox(),a);
    if (name=="Object") {
        if (!newTarget().none()&&!same(newTarget(),globalValue("Object"))) return self;
        return box(first);
    }
    if (name=="boolean.valueOf"||name=="boolean.toString") {
        const auto &value=self.unbox();
        if (value.type!=Tag::Boolean) fail("incompatible primitive receiver");
        return name.find("valueOf")!=std::string::npos?value:V(value.str());
    }
    if (name=="BigInt"||name.rfind("BigInt.",0)==0||name.rfind("integer.",0)==0) {
        if (!newTarget().none()) fail("BigInt is not a constructor");
        if (name=="BigInt"&&first.ptr) return integerMethod(name,self,{primitive(first)});
        return integerMethod(name,self.unbox(),a);
    }
    if (name=="Array") {
        auto result=a.size()==1&&first.type==Tag::Number?array(List(lengthOf(first),hole)):array(a);
        if (!newTarget().none()&&self.ptr&&self.ptr->prototype.ptr) result.ptr->prototype=self.ptr->prototype;
        return result;
    }
    const auto family=std::string_view(name).substr(0,name.find('.'));
    if (family=="typed"||family=="ArrayBuffer"||family=="SharedArrayBuffer"||family=="Atomics"||family=="DataView"||
        (family.size()>5&&family.substr(family.size()-5)=="Array")) {
        if (family.size()==name.size()&&newTarget().none()) fail(name+" requires new");
        auto result=typed(name,self,a);
        if (family.size()==name.size()&&result.ptr&&self.ptr&&self.ptr->prototype.ptr)
            result.ptr->prototype=self.ptr->prototype;
        return result;
    }
    if (name.rfind("error.",0)==0||name.rfind("Error.",0)==0||name.rfind("site.",0)==0||
        oneOf(name,{"TypeError","Error","RangeError","ReferenceError","SyntaxError","EvalError",
                    "URIError","InternalError","AggregateError","SuppressedError"})) return errorMethod(*this,name,self,a);
    if (name=="Proxy"||name=="Proxy.revocable") return makeProxy(*this,first,second,name=="Proxy.revocable");
    if (name=="Reflect.construct") {
        if (!constructible(first)||(a.size()>2&&!constructible(third))) fail("invalid constructor");
        return create({{first,{}},arrayLike(second)},third);
    }
    if (name=="Reflect.apply") {
        if (!callable(first)) fail("apply requires a function");
        return invoke(first,second,arrayLike(third));
    }
    if (name=="function.empty") return {};
    if (name=="function.toString") {
        if (!callable(self)) fail("expected a function");
        return V(self.str());
    }
    if (name=="function.restricted") fail("restricted function property");
    if (name=="function.hasInstance") return V(ordinaryInstance(first,self));
    if (name.rfind("function.get ",0)==0) {
        auto source=callable(self)?self.ptr->source:nullptr;
        if (!source) return {};
        if (name=="function.get fileName") return V(source->file);
        return V(double(name=="function.get lineNumber"?source->line:source->column));
    }
    if (name.rfind("Object.",0)==0 || name.rfind("Reflect.",0)==0 || name.rfind("object.",0)==0)
        return objectMethod(name,self,a);
    if (name=="toString") {
        if (self.empty()) fail("invalid array receiver");
        auto object=box(self);
        auto join=get({object,V("join")});
        return callable(join)?invoke(join,object,{}):objectMethod("object.toString",object,{});
    }
    if (name=="performance.now")
        return V(monotonicMilliseconds()-timeOrigin);
    if (name.rfind("Weak",0)==0||name.rfind("FinalizationRegistry",0)==0)
        return weakMethod(name,self,a);
    if (name=="Date"||name.rfind("Date.",0)==0||name.rfind("date.",0)==0) return dateMethod(name,self,a);
    if (name.rfind("JSON.",0)==0) return jsonMethod(name,a);
    if (name.rfind("String.",0)==0||oneOf(name,{"escape","unescape","encodeURIComponent","decodeURIComponent","encodeURI","decodeURI"}))
        return stringUtility(name,self,a);
    if (name=="Array.isArray") return V(isArray(first));
    if (name=="Array.of"||name=="Array.from") return arrayMethod(name.substr(6),self,a);
    if (name.rfind("Number.",0)==0||name.rfind("number.",0)==0||
        oneOf(name,{"parseInt","parseFloat","isFinite","isNaN"})) {
        if (name=="parseInt"&&(first.ptr||second.ptr)) {
            // ToString on the input can throw before the radix is read.
            auto text=V(textOf(first));
            auto radix=primitive(second,Hint::Number);
            return numberMethod(name,self,{text,radix});
        }
        if (first.ptr&&self.unbox().type==Tag::Number&&
            oneOf(name,{"number.toString","number.toFixed","number.toPrecision","number.toExponential"})) {
            // Validate the receiver first. An object yielding undefined
            // is still an explicit precision argument, unlike omission.
            return numberMethod(name,self.unbox(),{V(primitive(first,Hint::Number).num())});
        }
        if (first.ptr&&oneOf(name,{"parseFloat","isFinite","isNaN"}))
            return numberMethod(name,self,{primitive(first,name.rfind("parse",0)==0?Hint::String:Hint::Number),second});
        return numberMethod(name,self.unbox(),a);
    }
    if (name=="function.call" || name=="function.apply") {
        if (!callable(self)) fail("call or apply requires a function");
        List args;
        if (name=="function.call") {
            if (!a.empty()) args.assign(a.begin()+1,a.end());
        } else if (!second.empty()) args=arrayLike(second);
        return invoke(self,first,args);
    }
    if (name=="function.bind") {
        if (!callable(self)) fail("bind requires a function");
        // BoundFunctionCreate reads the target prototype before inspecting
        // length and name. A Proxy trap can both supply it and throw.
        auto prototype=prototypeOf(self);
        double length=0;
        if (descriptor(self,"length")) {
            const auto n=get({self,V("length")});
            if (n.type==Tag::Number)
                length=std::max(0.,std::trunc(n.number)-double(a.empty()?0:a.size()-1));
        }
        const auto label=get({self,V("name")});
        auto state=scope({},2);
        state.ptr->items={self,array(a)};
        auto bound=function([](Context &c,const V &env,const V &,const List &args){
            auto list=env.ptr->items[1].ptr->items;
            auto receiver=arg(list,0);
            if (!list.empty()) list.erase(list.begin());
            list.insert(list.end(),args.begin(),args.end());
            return c.invoke(env.ptr->items[0],receiver,list);
        },state,"bound "+(label.type==Tag::String?label.text():std::string()),0,Flavor::Bound);
        bound.ptr->prototype=std::move(prototype);
        bound.ptr->arity=length;
        bound.ptr->constructor=constructible(self);
        return bound;
    }
    if (name=="RegExp"||name.rfind("regex.",0)==0) return regexMethod(name,self,a);
    if (name.rfind("iterate.",0)==0) return arrayIterator(self,name.substr(8));
    if (name.rfind("cursor.",0)==0) {
        if (!self.kind(Kind::Iterator)||self.ptr->builtin!=name) fail("invalid iterator receiver");
        auto result=make();
        V value;
        const bool more=advance(self,value);
        result.ptr->store("value",value);
        result.ptr->store("done",V(!more));
        return result;
    }
    if (name=="queueAsyncTask.after") {
        auto setup=arg(a,0);
        if (!setup.kind(Kind::Function)||(setup.ptr->flavor!=Flavor::Normal&&
            setup.ptr->flavor!=Flavor::Method&&setup.ptr->flavor!=Flavor::Closure))
            fail("queueAsyncTask.after requires a direct synchronous function");
        if (jobs.size()>=maxJobs) throw Limit("microtask budget exceeded");
        // Store the continuation in the holding slot of an async job.
        // Finalizers have a holding too, but are never async jobs.
        jobs.push_back({{},std::move(setup),true});
        return {};
    }
    if (name=="queueMicrotask"||name=="queueAsyncTask") {
        auto task=arg(a,0);
        const bool asyncTask=name=="queueAsyncTask";
        if (asyncTask) {
            if (!task.kind(Kind::Function)||task.ptr->flavor!=Flavor::Async)
                fail("queueAsyncTask requires an async function");
        } else if (!callable(task)) fail("queueMicrotask requires a function");
        if (jobs.size()>=maxJobs) throw Limit("microtask budget exceeded");
        jobs.push_back({std::move(task),std::nullopt,asyncTask});
        return {};
    }
    if (name=="internal.constructible") return V(constructible(arg(a,0)));
    if (name=="internal.promiseState") {
        // Only the trusted standard library can initialise or read this slot.
        auto target=arg(a,0);
        if (a.size()>1) {
            if (!target.kind(Kind::Plain)) fail("invalid promise receiver");
            target.ptr->kind=Kind::Promise;
            target.ptr->backing=a[1];
        }
        return target.kind(Kind::Promise)?target.ptr->backing:V{};
    }
    fail("unsupported intrinsic " + name);
}
} // namespace JudasCompiled
