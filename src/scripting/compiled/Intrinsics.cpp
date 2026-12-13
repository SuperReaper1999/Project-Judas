#include "Values.h"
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
    for (auto *name : {"Number","String","Array","Object","Boolean","Error","TypeError","RangeError",
                       "Math","Date","Map","Set","JSON","BigInt","performance","Reflect","Function","__judas"}) {
        V value=oneOf(name,{"Math","JSON","Date","performance","Reflect"}) ? make() : builtin(name);
        global.ptr->store(name,value);
    }
    for (auto *name : {"Error","TypeError","RangeError","ReferenceError","SyntaxError","EvalError",
                       "URIError","InternalError"}) {
        auto ctor=builtin(name);
        auto proto=make();
        if (std::string_view(name)!="Error") proto.ptr->prototype=get({globalValue("Error"),V("prototype")});
        proto.ptr->store("constructor",ctor,false);
        proto.ptr->store("name",V(name),false);
        proto.ptr->store("message",V(""),false);
        if (std::string_view(name)=="Error") proto.ptr->store("toString",builtin("toString"),false);
        ctor.ptr->store("prototype",proto,false);
        global.ptr->store(name,ctor);
    }
    functionProto.ptr->store("constructor",globalValue("Function"),false);
    functionProto.ptr->store("toString",builtin("toString"),false);
    for (auto *key:{"call","apply","bind"})
        functionProto.ptr->store(key,builtin(std::string("function.")+key),false);
    globalValue("Function").ptr->store("prototype",functionProto,false);
    installSymbols();
    installArrays();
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
    putMethods("Array",{"from","isArray","of"});
    putMethods("Date",{"now"});
    putMethods("performance",{"now"});
    timeOrigin=monotonicMilliseconds();
    globalValue("performance").ptr->store("timeOrigin",V(timeOrigin));
    putMethods("JSON",{"parse","stringify"});
    putMethods("String",{"fromCodePoint","fromCharCode","raw"});
    for (auto name:{"encodeURIComponent","encodeURI","decodeURIComponent","decodeURI"})
        global.ptr->store(name,builtin(name),false);
    globalValue("Object").ptr->store("prototype",objectProto,false);
    globalValue("Array").ptr->store("prototype",arrayProto,false);
    auto methods=[&](V target,const std::string &prefix,std::initializer_list<const char*> keys) {
        for (auto key:keys) target.ptr->store(key,builtin(prefix+key),false);
    };
    arrayProto.ptr->store("constructor",globalValue("Array"),false);
    methods(arrayProto,"array.",{"push","pop","shift","unshift","slice","splice","map","reduce","reduceRight",
            "some","every","filter","find","findLast","findIndex","findLastIndex","forEach","flatMap","flat",
            "join","fill","reverse","sort","indexOf","lastIndexOf","includes","at","concat","copyWithin",
            "with","toSorted","toReversed","toSpliced"});
    methods(arrayProto,"iterate.",{"entries","keys","values"});
    arrayProto.ptr->store(iteratorKey,builtin("iterate.values"),false);
    for (const std::string name:{"Map","Set"}) {
        auto proto=make(),ctor=globalValue(name);
        ctor.ptr->store("prototype",proto,false);
        proto.ptr->store("constructor",ctor,false);
        methods(proto,"map.",{"has","delete","clear","forEach"});
        if (name=="Map") methods(proto,"map.",{"get","set"});
        else methods(proto,"map.",{"add"});
        methods(proto,"iterate.",{"keys","values","entries"});
        proto.ptr->store(iteratorKey,builtin(name=="Set"?"iterate.values":"iterate.entries"),false);
    }
}
V Context::method(const V &self, const std::string &key) {
    if (key==iteratorKey) {
        if (self.kind(Kind::Iterator)) return builtin("iterator.identity");
        if (self.kind(Kind::Arguments)) return builtin("iterate.values");
    }
    if (self.kind(Kind::Iterator) && key=="next") return builtin("iterator.next");
    if (!self.ptr&&!self.empty()) return get({primitivePrototype(self),V(key)},false,&self);
    return {};
}
V Context::dispatch(const std::string &name,const V &self,const List &a) {
    if (name.rfind("Math.",0)==0) {
        // Numeric methods convert only the parameters they use. Extra
        // arguments were evaluated at the call site but must not be coerced.
        if (std::none_of(a.begin(),a.end(),[](const V &v){return bool(v.ptr);})) return numberMethod(name,self,a);
        const auto count=oneOf(name,{"Math.max","Math.min","Math.hypot"})?a.size():
            oneOf(name,{"Math.pow","Math.imul","Math.atan2"})?size_t(2):size_t(name!="Math.random");
        List values;
        for (size_t i=0;i<std::min(count,a.size());++i) values.push_back(primitive(a[i]));
        return numberMethod(name,self,values);
    }
    const auto first=arg(a,0), second=arg(a,1), third=arg(a,2);
    if (name.rfind("generator.",0)==0) return generatorMethod(*this,name,self,a);
    if (name=="__judas") {
        if (!native) fail("engine unavailable");
        List args=a;
        auto v=native(this,{},int(args.size()),args.data());
        if (v.type==Tag::Exception) {
            auto e=error;
            error={};
            throw Fault{e};
        }
        return v;
    }
    if (name=="Symbol"||name.rfind("Symbol.",0)==0||name.rfind("symbol.",0)==0)
        return symbolMethod(name,self.unbox(),a);
    if (name=="String"||name=="Boolean"||name=="Number") {
        V value;
        if (name=="String") {
            if (first.type==Tag::Symbol&&newTarget().none())
                return symbolMethod("symbol.toString",first,{});
            value=V(a.empty()?"":textOf(first));
        } else if (name=="Number") {
            auto number=primitive(first);
            value=V(a.empty()?0.:number.type==Tag::Integer?parseNumber(number.text):number.num());
        } else value=V(first.truth());
        return newTarget().none()?value:box(value,self);
    }
    if (name=="Object") {
        if (!newTarget().none()&&!same(newTarget(),globalValue("Object"))) return self;
        return box(first);
    }
    if (name=="string.valueOf"||name=="string.toString"||name=="boolean.valueOf"||name=="boolean.toString") {
        const auto &value=self.unbox();
        if (value.type!=(name.front()=='s'?Tag::String:Tag::Boolean)) fail("incompatible primitive receiver");
        return name.find("valueOf")!=std::string::npos?value:V(value.str());
    }
    if (name=="BigInt"||name.rfind("BigInt.",0)==0||name.rfind("integer.",0)==0) {
        if (!newTarget().none()) fail("BigInt is not a constructor");
        if (name=="BigInt"&&first.ptr) return integerMethod(name,self,{primitive(first)});
        return integerMethod(name,self.unbox(),a);
    }
    if (name=="Array") {
        if (a.size()==1 && first.type==Tag::Number) return array(List(lengthOf(first),hole));
        return array(a);
    }
    if (name.rfind("typed.",0)==0 || name.rfind("ArrayBuffer",0)==0 || name.rfind("DataView",0)==0 ||
        (name.find("Array")!=std::string::npos && name.rfind("Array.",0)!=0))
        return typed(name,self,a);
    if (name=="Map" || name=="Set") {
        V out=make(name=="Map"?Kind::Map:Kind::Set);
        out.ptr->prototype=get({globalValue(name),V("prototype")});
        if (!first.empty()) {
            auto it=iterator(first);
            IteratorScope close{*this,it};
            V x;
            while (advance(it,x)) {
                step();
                if (name=="Map") {
                    if (!x.ptr) fail("expected an entry object");
                    dispatch("map.set",out,{get({x,V("0")}),get({x,V("1")})});
                } else dispatch("map.add",out,{x});
            }
        }
        return out;
    }
    if (oneOf(name,{"TypeError","Error","RangeError","ReferenceError","SyntaxError","EvalError",
                    "URIError","InternalError"})) return makeError(name,first);
    if (name=="Reflect.construct") {
        return create({{first,{}},arrayLike(second)},third);
    }
    if (name=="Reflect.apply") return invoke(first,second,arrayLike(third));
    if (name=="function.empty") return {};
    if (name.rfind("Object.",0)==0 || name.rfind("Reflect.",0)==0 || name.rfind("object.",0)==0)
        return objectMethod(name,self,a);
    if (name=="toString") {
        if (self.kind(Kind::Array)) {
            auto join=get({self,V("join")});
            return callable(join)?invoke(join,self,{}):objectMethod("object.toString",self,{});
        }
        return V(self.str());
    }
    if (name=="performance.now")
        return V(monotonicMilliseconds()-timeOrigin);
    if (name=="Date.now") return V(double(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count()));
    if (name=="JSON.parse"||name=="JSON.stringify") return jsonMethod(name,a);
    if (name.rfind("String.",0)==0||oneOf(name,{"string.concat","string.normalize","string.isWellFormed",
            "string.toWellFormed","encodeURIComponent","decodeURIComponent","encodeURI","decodeURI"}))
        return stringUtility(name,self,a);
    if (name=="Array.isArray") return V(first.kind(Kind::Array));
    if (name=="Array.of") return array(a);
    if (name=="Array.from") {
        if (!second.none()&&!callable(second)) fail("expected an array callback");
        if (first.empty()) fail("cannot convert null or undefined to an array");
        List out;
        auto add=[&](V value) {
            step();
            if (out.size()>=maxArray) throw Limit("array length limit");
            if (!second.none()) value=invoke(second,third,{value,V(double(out.size()))});
            out.push_back(std::move(value));
        };
        auto method=get({first,V(iteratorKey)});
        if (!method.empty()) {
            auto it=externalIterator(first,method);
            IteratorScope close{*this,it};
            V item;
            while (advance(it,item)) add(item);
        } else if (first.ptr) {
            double length=std::trunc(get({first,V("length")}).num());
            if (length>maxArray) throw Limit("array-like length limit");
            for (size_t i=0;i<length;++i) add(get({first,V(std::to_string(i))}));
        }
        return array(std::move(out));
    }
    if (name.rfind("Number.",0)==0||name.rfind("number.",0)==0||
        oneOf(name,{"parseInt","parseFloat","isFinite","isNaN"})) {
        if (first.ptr&&oneOf(name,{"parseInt","parseFloat","isFinite","isNaN"}))
            return numberMethod(name,self,{primitive(first,name.rfind("parse",0)==0?Hint::String:Hint::Number),second});
        return numberMethod(name,self.unbox(),a);
    }
    if (name=="function.call" || name=="function.apply") {
        List args;
        if (name=="function.call") {
            if (!a.empty()) args.assign(a.begin()+1,a.end());
        } else if (!second.empty()) args=arrayLike(second);
        return invoke(self,first,args);
    }
    if (name=="function.bind") {
        if (!callable(self)) fail("bind requires a function");
        auto state=scope({},2);
        state.ptr->items={self,array(a)};
        return function([](Context &c,const V &env,const V &,const List &args){
            auto list=env.ptr->items[1].ptr->items;
            auto receiver=arg(list,0);
            if (!list.empty()) list.erase(list.begin());
            list.insert(list.end(),args.begin(),args.end());
            return c.invoke(env.ptr->items[0],receiver,list);
        },state,"bound "+self.ptr->name,
            self.ptr->arity-std::min(self.ptr->arity,a.empty()?size_t(0):a.size()-1),Flavor::Bound);
    }
    if (name=="RegExp"||name.rfind("regex.",0)==0||oneOf(name,{"string.replace","string.replaceAll",
            "string.search","string.split","string.match","string.matchAll"}))
        return regexMethod(name,self,a);
    if (name.rfind("string.",0)==0) return textMethod(name,self,a);
    if (name.rfind("iterate.",0)==0) return iterator(self,name.substr(8));
    if (name=="iterator.identity") return self;
    if (name=="iterator.next") {
        auto result=make();
        V value;
        const bool more=advance(self,value);
        result.ptr->store("value",value);
        result.ptr->store("done",V(!more));
        return result;
    }
    if (name.rfind("map.",0)==0) {
        bool map=self.kind(Kind::Map);
        if (!map && !self.kind(Kind::Set)) fail("invalid collection receiver");
        size_t stride=map?2:1;
        auto &items=self.ptr->items;
        if (name=="map.forEach") {
            if (!callable(first)) fail("expected a collection callback");
            auto cursor=iterator(self,"entries");
            V entry;
            while (advance(cursor,entry)) {
                step();
                invoke(first,second,{entry.ptr->items[1],entry.ptr->items[0],self});
            }
            return {};
        }
        if (name=="map.clear") { self.ptr->removed(0,true); items.clear(); return {}; }
        size_t i=0;
        for (;i<items.size();i+=stride)
            if (same(items[i],first) || (std::isnan(items[i].number) && std::isnan(first.number))) break;
        const bool found=i<items.size();
        if (name=="map.has") return V(found);
        if (name=="map.get" && map) return found?items[i+1]:V{};
        if (name=="map.delete") {
            if (found) {
                self.ptr->removed(i/stride);
                items.erase(items.begin()+i,items.begin()+i+stride);
            }
            return V(found);
        }
        if ((name=="map.set" && map) || (name=="map.add" && !map)) {
            if (!found) {
                if (items.size()>=maxArray) throw Limit("collection size limit");
                items.push_back(first);
                if (map) items.push_back(second);
            } else if (map) items[i+1]=second;
            return self;
        }
    }
    if (name.rfind("array.",0)==0) return arrayMethod(name.substr(6),self,a);
    fail("unsupported intrinsic " + name);
}
} // namespace JudasCompiled
