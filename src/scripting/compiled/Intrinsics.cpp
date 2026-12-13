#include "Values.h"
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
static size_t boundary(const V &x, size_t length, size_t fallback=0) {
    if (x.none()) return fallback;
    double n=std::trunc(x.num());
    if (std::isnan(n)) return 0;
    if (n<0) n+=double(length);
    return size_t(std::clamp(n,0.,double(length)));
}
static size_t lengthOf(const V &v) {
    double n=v.num();
    if (!(n>=0 && n<=Context::maxArray && std::trunc(n)==n)) fail("invalid array size");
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
        ctor.ptr->store("prototype",proto,false);
        global.ptr->store(name,ctor);
    }
    auto fnProto=make();
    fnProto.ptr->store("toString",builtin("toString"),false);
    globalValue("Function").ptr->store("prototype",fnProto,false);
    installArrays();
    auto putMethods=[&](const std::string &name,std::initializer_list<const char*> keys) {
        V target=globalValue(name);
        for (auto *key:keys) target.ptr->store(key,builtin(name+"."+key),false);
    };
    putMethods("Math",{"max","min","abs","round","floor","ceil","sin","cos","tan","sqrt","hypot","sign",
                       "exp","log","pow","asin","acos","atan","atan2","imul","trunc","fround","log2","log10","cbrt"});
    putMethods("Number",{"isInteger","isFinite","isNaN","isSafeInteger"});
    putMethods("Object",{"keys","entries","values","assign","fromEntries","freeze","getOwnPropertyDescriptors",
                         "getOwnPropertyNames","getPrototypeOf","hasOwn","defineProperties","is"});
    putMethods("Reflect",{"construct","apply"});
    putMethods("Array",{"from","isArray"});
    putMethods("Date",{"now"});
    putMethods("performance",{"now"});
    timeOrigin=monotonicMilliseconds();
    globalValue("performance").ptr->store("timeOrigin",V(timeOrigin));
    putMethods("JSON",{"parse","stringify"});
    globalValue("Math").ptr->store("PI",V(std::acos(-1.)),false);
    globalValue("Math").ptr->store("E",V(std::exp(1.)),false);
    globalValue("Object").ptr->store("prototype",objectProto,false);
    globalValue("Array").ptr->store("prototype",arrayProto,false);
}
V Context::method(const V &self, const std::string &key) {
    if (self.kind(Kind::Iterator) && key=="next") return builtin("iterator.next");
    if (self.kind(Kind::RegExp) && oneOf(key,{"exec","test"})) return builtin("regex."+key);
    if ((self.kind(Kind::Array) || self.kind(Kind::Typed) || self.kind(Kind::Map) || self.kind(Kind::Set)) &&
            oneOf(key,{"entries","keys","values"})) return builtin("iterate."+key);
    if (self.kind(Kind::Typed) && oneOf(key,{"subarray","slice","fill","set","map","filter","reduce","some","every",
            "find","findIndex","forEach","indexOf","includes","at","join","reverse"})) return builtin("typed."+key);
    if (self.kind(Kind::Array) &&
        oneOf(key,{"push","pop","shift","unshift","slice","splice","map","reduce","some","every","filter","find",
                   "findIndex","forEach","flatMap","join","fill","reverse","sort","indexOf","includes","at","concat"}))
        return builtin("array."+key);
    if (self.type==Tag::String && oneOf(key,{"toUpperCase","toLowerCase","toLocaleLowerCase","toLocaleUpperCase",
            "trim","trimStart","trimEnd","at","charAt","charCodeAt","codePointAt","startsWith","endsWith","includes",
            "indexOf","lastIndexOf","slice","substring","split","padStart","padEnd","replace","replaceAll","repeat",
            "search","match"}))
        return builtin("string."+key);
    if ((self.kind(Kind::Map) || self.kind(Kind::Set)) &&
            oneOf(key,{"get","set","add","has","delete","clear"})) return builtin("map."+key);
    if (self.type==Tag::Number && oneOf(key,{"toFixed","toExponential"})) return builtin("number."+key);
    if (callable(self) && oneOf(key,{"call","apply","bind"})) return builtin("function."+key);
    if (key=="toString") return builtin("toString");
    if (key=="hasOwnProperty") return builtin("hasOwnProperty");
    return {};
}
V Context::dispatch(const std::string &name,const V &self,const List &a) {
    const auto first=arg(a,0), second=arg(a,1), third=arg(a,2);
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
    if (name=="String") return a.empty()?V(""):V(first.str());
    if (name=="Number") return V(a.empty()?0.:first.num());
    if (name=="Boolean") return V(first.truth());
    if (name=="Object") return first.empty()?make():first;
    if (name=="BigInt") {
        if (first.type==Tag::Number && (!std::isfinite(first.number) || std::trunc(first.number)!=first.number))
            fail("expected integer");
        return bigint(first.type==Tag::Boolean?(first.truth()?"1":"0"):first.str());
    }
    if (name=="Array") {
        if (a.size()==1 && first.type==Tag::Number) return array(List(lengthOf(first)));
        return array(a);
    }
    if (name.rfind("typed.",0)==0 || name.rfind("ArrayBuffer",0)==0 ||
        (name.find("Array")!=std::string::npos && name.rfind("Array.",0)!=0))
        return typed(name,self,a);
    if (name=="Map" || name=="Set") {
        V out=make(name=="Map"?Kind::Map:Kind::Set);
        if (!first.empty()) for (auto &x:values(first)) {
            if (name=="Map") dispatch("map.set",out,values(x));
            else dispatch("map.add",out,{x});
        }
        return out;
    }
    if (oneOf(name,{"TypeError","Error","RangeError","ReferenceError","SyntaxError","EvalError",
                    "URIError","InternalError"})) return makeError(name,first);
    if (name=="Reflect.construct") {
        return create({{first,{}},arrayLike(second)},third);
    }
    if (name=="Reflect.apply") return invoke(first,second,arrayLike(third));
    if (name=="Object.getPrototypeOf") {
        if (!first.ptr) fail("expected an object");
        return first.ptr->prototype.ptr?first.ptr->prototype:nullValue;
    }
    if (name=="Object.hasOwn" || name=="hasOwnProperty") {
        const V &object = name=="Object.hasOwn"?first:self;
        auto key=(name=="Object.hasOwn"?second:first).str();
        if (object.ptr && object.ptr->own(key)) return V(true);
        if (object.type==Tag::String || object.kind(Kind::Array) || object.kind(Kind::Typed)) {
            auto list=keys(object,false);
            return V(std::find(list.begin(),list.end(),key)!=list.end());
        }
        return V(false);
    }
    if (name=="toString") return V(self.str());
    if (name=="performance.now")
        return V(monotonicMilliseconds()-timeOrigin);
    if (name=="Date.now") return V(double(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count()));
    if (name=="JSON.parse") return parse(first.str());
    if (name=="JSON.stringify") return first.none() || callable(first)?V{}:V(json(first));
    if (name=="Array.isArray") return V(first.kind(Kind::Array));
    if (name=="Array.from") {
        List out;
        if (first.kind(Kind::Plain)||first.kind(Kind::Arguments)) out=arrayLike(first);
        else out=values(first);
        if (!second.none()) for (size_t i=0;i<out.size();++i) out[i]=invoke(second,third,{out[i],V(double(i))});
        return array(std::move(out));
    }
    if (name=="Object.is") {
        if (first.type==Tag::Number && second.type==Tag::Number) {
            if (std::isnan(first.number) && std::isnan(second.number)) return V(true);
            if (first.number==0 && second.number==0) return V(std::signbit(first.number)==std::signbit(second.number));
        }
        return V(same(first,second));
    }
    if (name=="Object.freeze") {
        if (first.ptr) first.ptr->frozen=true;
        return first;
    }
    if (name=="Object.assign") {
        if (!first.ptr) fail("missing Object.assign target");
        for (size_t i=1;i<a.size();++i) if (!a[i].empty())
            for (auto &k:keys(a[i])) put({{first,V(k)},get({a[i],V(k)})});
        return first;
    }
    if (name=="Object.fromEntries") {
        V out=make();
        for (auto &item:values(first)) {
            auto pair=values(item);
            define(out,arg(pair,0).str(),arg(pair,1));
        }
        return out;
    }
    if (name=="Object.getOwnPropertyDescriptors") {
        if (!first.ptr) fail("expected object descriptors");
        V result=make();
        for (auto &p:first.ptr->properties) {
            auto desc=make();
            if (callable(p.getter) || callable(p.setter)) {
                desc.ptr->store("get",p.getter);
                desc.ptr->store("set",p.setter);
            } else desc.ptr->store("value",p.value);
            desc.ptr->store("enumerable",V(p.visible));
            result.ptr->store(p.key,desc);
        }
        return result;
    }
    if (name=="Object.defineProperties") {
        for (auto &key:keys(second)) {
            auto desc=get({second,V(key)});
            bool visible=get({desc,V("enumerable")}).truth();
            auto g=get({desc,V("get")}),s=get({desc,V("set")});
            if (callable(g)) define(first,key,g,'g',visible);
            if (callable(s)) define(first,key,s,'s',visible);
            if (!callable(g)&&!callable(s)) define(first,key,get({desc,V("value")}), 'v',visible);
        }
        return first;
    }
    if (oneOf(name,{"Object.values","Object.keys","Object.entries","Object.getOwnPropertyNames"})) {
        List out;
        const bool all=name=="Object.getOwnPropertyNames";
        for (auto &key:keys(first,!all)) {
            if (name=="Object.keys" || all) out.emplace_back(key);
            else {
                V val=get({first,V(key)});
                out.push_back(name=="Object.values"?val:array({V(key),val}));
            }
        }
        return array(std::move(out));
    }
    if (name.rfind("Number.",0)==0) {
        if (first.type!=Tag::Number) return V(false);
        if (name=="Number.isNaN") return V(std::isnan(first.number));
        if (name=="Number.isFinite") return V(std::isfinite(first.number));
        return V(std::isfinite(first.number) && first.number==std::trunc(first.number) &&
                (name!="Number.isSafeInteger" || std::abs(first.number)<=9007199254740991.));
    }
    if (name.rfind("Math.",0)==0) {
        double x=first.num(),y=second.num();
        if (name=="Math.hypot") {
            double length=0;
            for (auto &v:a) length=std::hypot(length,v.num());
            return V(length);
        }
        if (name=="Math.max" || name=="Math.min") {
            bool maximum=name=="Math.max";
            double r=maximum?-INFINITY:INFINITY;
            for (auto &v:a) {
                double n=v.num();
                if (std::isnan(n)) return V(n);
                r=maximum?std::fmax(n,r):std::fmin(n,r);
            }
            return V(r);
        }
        if (name=="Math.sign") return V(x==0 || std::isnan(x)?x:std::copysign(1.,x));
        if (name=="Math.round") {
            const auto f=std::floor(x);
            return V(x<0 && x>=-.5 ? -0. : (x-f>=.5?f+1:f));
        }
        if (name=="Math.abs") return V(std::abs(x));
        if (name=="Math.ceil") return V(std::ceil(x));
        if (name=="Math.floor") return V(std::floor(x));
        if (name=="Math.sqrt") return V(std::sqrt(x));
        if (name=="Math.cbrt") return V(std::cbrt(x));
        if (name=="Math.exp") return V(std::exp(x));
        if (name=="Math.log") return V(std::log(x));
        if (name=="Math.log2") return V(std::log2(x));
        if (name=="Math.log10") return V(std::log10(x));
        if (name=="Math.sin") return V(std::sin(x));
        if (name=="Math.cos") return V(std::cos(x));
        if (name=="Math.tan") return V(std::tan(x));
        if (name=="Math.atan") return V(std::atan(x));
        if (name=="Math.asin") return V(std::asin(x));
        if (name=="Math.acos") return V(std::acos(x));
        if (name=="Math.atan2") return V(std::atan2(x,y));
        if (name=="Math.pow") return V(std::pow(x,y));
        if (name=="Math.trunc") return V(std::trunc(x));
        if (name=="Math.fround") return V(double(float(x)));
        if (name=="Math.imul") return V(double(int32_t(uint32(x)*uint32(y))));
    }
    if (name=="function.call" || name=="function.apply") {
        List args;
        if (name=="function.call") {
            if (!a.empty()) args.assign(a.begin()+1,a.end());
        } else if (!second.empty()) args=arrayLike(second);
        return invoke(self,first,args);
    }
    if (name=="function.bind") {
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
    if (name.rfind("number.",0)==0) {
        auto x=self.number;
        if (!std::isfinite(x) || (name=="number.toFixed" && std::abs(x)>=1e21)) return V(numberText(x));
        const auto digits=first.none()?0.:std::trunc(first.num());
        if (!(digits>=0 && digits<=100)) fail("invalid precision");
        const bool exp=name=="number.toExponential";
        char data[448];
        auto format=exp?std::chars_format::scientific:std::chars_format::fixed;
        auto end=exp && first.none()?std::to_chars(data,data+sizeof(data),x,format):
            std::to_chars(data,data+sizeof(data),x==0?0.:x,format,int(digits));
        if (end.ec!=std::errc()) fail("number format failed");
        std::string s(data,end.ptr);
        auto e=s.find('e');
        if (e!=std::string::npos && e+3<s.size() && s[e+2]=='0') s.erase(e+2,1);
        return V(s);
    }
    if (name.rfind("string.",0)==0 || name.rfind("regex.",0)==0) return textMethod(name,self,a);
    if (name.rfind("iterate.",0)==0) return iterator(self,name.substr(8));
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
        if (name=="map.clear") { items.clear(); return {}; }
        size_t i=0;
        for (;i<items.size();i+=stride)
            if (same(items[i],first) || (std::isnan(items[i].number) && std::isnan(first.number))) break;
        const bool found=i<items.size();
        if (name=="map.has") return V(found);
        if (name=="map.get" && map) return found?items[i+1]:V{};
        if (name=="map.delete") {
            if (found) items.erase(items.begin()+i,items.begin()+i+stride);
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
    if (name.rfind("array.",0)==0) {
        if (!self.kind(Kind::Array)) fail("invalid array receiver");
        auto &items=self.ptr->items;
        const auto n=items.size();
        auto mutableArray=[&]{
            if (self.ptr->frozen) fail("array length is fixed");
        };
        if (name=="array.push" || name=="array.unshift") {
            mutableArray();
            if (n+a.size()>maxArray) throw Limit("array size limit");
            items.insert(name=="array.push"?items.end():items.begin(),a.begin(),a.end());
            return V(double(items.size()));
        }
        if (name=="array.pop" || name=="array.shift") {
            mutableArray();
            if (!n) return {};
            auto i=name=="array.pop"?items.end()-1:items.begin();
            V result=*i;
            items.erase(i);
            return result;
        }
        if (name=="array.join") {
            std::string out,sep=first.none()?",":first.str();
            for (size_t i=0;i<n;++i) {
                if (i) out+=sep;
                if (!items[i].empty()) out+=items[i].str();
            }
            return V(std::move(out));
        }
        if (name=="array.at") {
            double i=std::trunc(first.num());
            if (i<0) i+=double(n);
            return i>=0 && i<n ? items[size_t(i)] : V{};
        }
        if (name=="array.concat") {
            List copy=items;
            for (auto &value:a) {
                if (value.kind(Kind::Array)) append(copy,value);
                else copy.push_back(value);
            }
            return array(std::move(copy));
        }
        if (name=="array.slice" || name=="array.splice") {
            auto from=boundary(first,n);
            auto end=std::max(from,boundary(second,n,n));
            if (name=="array.splice") {
                mutableArray();
                double count=std::trunc(second.num());
                end=a.empty()?from:a.size()==1?n:from+size_t(std::min(double(n-from),std::max(0.,count)));
                if (a.size()+n>maxArray) throw Limit("array size limit");
            }
            List result(items.begin()+from,items.begin()+end);
            if (name=="array.splice") {
                items.erase(items.begin()+from,items.begin()+end);
                if (a.size()>2) items.insert(items.begin()+from,a.begin()+2,a.end());
            }
            return array(std::move(result));
        }
        if (name=="array.fill") {
            if (self.ptr->frozen) fail("frozen array");
            for (size_t i=boundary(second,n);i<boundary(third,n,n);++i) items[i]=first;
            return self;
        }
        if (name=="array.sort" || name=="array.reverse") {
            if (self.ptr->frozen) fail("frozen array");
            if (name=="array.reverse") std::reverse(items.begin(),items.end());
            else {
                // A user comparator need not form a strict weak ordering.
                // Stable insertion over detached storage also permits reentry.
                List data=items;
                for (size_t i=1;i<n;++i) {
                    auto v=data[i];
                    auto j=i;
                    while (j) {
                        step();
                        bool earlier=first.none()?v.str()<data[j-1].str():invoke(first,{},{v,data[j-1]}).num()<0;
                        if (!earlier) break;
                        data[j]=data[j-1];
                        --j;
                    }
                    data[j]=v;
                }
                items=std::move(data);
            }
            return self;
        }
        if (name=="array.indexOf" || name=="array.includes") {
            size_t i=boundary(second,n);
            while (i<n && !same(first,items[i]) &&
                   !(name=="array.includes" && std::isnan(first.number) && std::isnan(items[i].number))) ++i;
            return name=="array.indexOf"?V(i<n?double(i):-1.):V(i<n);
        }
        List result;
        size_t start=0;
        V acc=second;
        if (name=="array.reduce" && a.size()<2) {
            if (!n) fail("empty reduction");
            acc=items[start++];
        }
        for (size_t i=start;i<n;++i) {
            step();
            if (i>=items.size() && name!="array.find" && name!="array.findIndex") continue;
            auto v=arg(items,i);
            if (name=="array.reduce") { acc=invoke(first,{},{acc,v,V(double(i)),self}); continue; }
            auto r=invoke(first,second,{v,V(double(i)),self});
            if (name=="array.map") result.push_back(r);
            if (name=="array.flatMap") {
                if (r.kind(Kind::Array)) append(result,r);
                else result.push_back(r);
            }
            if (name=="array.filter" && r.truth()) result.push_back(v);
            if (name=="array.every" && !r.truth()) return V(false);
            if (name=="array.some" && r.truth()) return V(true);
            if (name=="array.find" && r.truth()) return v;
            if (name=="array.findIndex" && r.truth()) return V(double(i));
        }
        if (name=="array.every") return V(true);
        if (name=="array.some") return V(false);
        if (name=="array.reduce") return acc;
        if (name=="array.findIndex") return V(-1.);
        if (name=="array.find" || name=="array.forEach") return {};
        return array(std::move(result));
    }
    fail("unsupported intrinsic " + name);
}
} // namespace JudasCompiled
