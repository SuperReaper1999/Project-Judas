#pragma once
#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>

// A dispatch key identifies the implementation. The public name and
// required parameter count are observable separately through reflection,
// Function.bind and callback adapters. Never consult QuickJS at runtime.
namespace JudasCompiled {
struct Signature {
    std::string name;
    size_t arity;
};

inline Signature signature(const std::string &dispatch) {
    std::string_view key=dispatch;
    if (key=="AggregateError"||key=="Error.captureStackTrace") return {std::string(key=="AggregateError"?"AggregateError":"captureStackTrace"),2};
    if (key=="Proxy"||key=="Proxy.revocable") return {key=="Proxy"?"Proxy":"revocable",2};
    if (key=="regex.compile") return {"compile",2};
    if (key=="regex.match"||key=="regex.matchAll"||key=="regex.search"||
        key=="regex.split"||key=="regex.replace")
        return {"[Symbol."+dispatch.substr(6)+"]",key=="regex.split"||key=="regex.replace"?2u:1u};
    if (key.substr(0,8)=="Atomics.") {
        size_t count=key=="Atomics.pause"?0:key=="Atomics.isLockFree"?1:key=="Atomics.load"?2:
                key=="Atomics.compareExchange"||key=="Atomics.wait"?4:3;
        return {dispatch.substr(8),count};
    }
    if (key=="SuppressedError") return {"SuppressedError",3};
    if (key=="function.empty"||key=="function.restricted") return {"",0};
    if (key.substr(0,7)=="cursor.") return {"next",0};
    if (key=="string.iterator") return {"[Symbol.iterator]",0};
    if (key=="symbol.primitive"||key=="date.primitive") return {"[Symbol.toPrimitive]",1};
    if (key=="function.hasInstance") return {"[Symbol.hasInstance]",1};
    const auto dot=key.rfind('.');
    auto name=key.substr(dot==key.npos?0:dot+1);
    auto any=[](std::string_view value,std::initializer_list<std::string_view> set) {
        return std::find(set.begin(),set.end(),value)!=set.end();
    };
    if (name.substr(0,4)=="get ") return {std::string(name),0};
    if (key=="TypedArray") return {"TypedArray",0};
    const auto arity=[&]() -> size_t {
        if (any(key,{"Date","Date.UTC"})) return 7;
        if (any(name,{"setHours","setUTCHours"})) return 4;
        if (dot==key.npos&&name.size()>5&&name.substr(name.size()-5)=="Array") return 3;
        if (any(key,{"JSON.stringify","Reflect.set","Reflect.apply"})||
            any(name,{"defineProperty","setFullYear","setMinutes","setUTCFullYear","setUTCMinutes"})) return 3;
        if ((key.substr(0,12)=="DataView.set")||
            any(key,{"JSON.parse","function.apply","Reflect.get","Reflect.has","WeakMap.set","Map.set","FinalizationRegistry.register"})||
            any(name,{"slice","sliceToImmutable","asIntN","asUintN","atan2","hypot","imul","max","min","pow",
                "assign","create","defineProperties","getOwnPropertyDescriptor","hasOwn","is","setPrototypeOf",
                "construct","deleteProperty","RegExp","getOrInsert","getOrInsertComputed","copyWithin",
                "splice","toSpliced","with","setMonth","setSeconds","setUTCMonth","setUTCSeconds",
                "groupBy","parseInt","replace","replaceAll","split","substring","substr","subarray"})) return 2;
        if (any(key,{"Object.values","Object.keys","Object.entries","number.toString"})) return 1;
        if (key.substr(0,5)=="site."||key.substr(0,8)=="date.get"||
            any(name,{"toHex","toBase64","transfer","transferToImmutable","transferToFixedLength","of","now","Map","Set","WeakMap","WeakSet","Symbol","deref","random",
                "flat","pop","reverse","shift","toReversed","toString","valueOf","clear","entries",
                "toDateString","toISOString","toLocaleDateString","toLocaleString","toLocaleTimeString",
                "toTimeString","toUTCString","keys","values","isWellFormed","normalize","toLocaleLowerCase",
                "toLocaleUpperCase","toLowerCase","toUpperCase","toWellFormed","trim","trimEnd","trimStart"})) return 0;
        return 1;
    }();
    return {std::string(name),arity};
}
} // namespace JudasCompiled
