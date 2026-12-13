#include "Errors.h"
#include <algorithm>
#include <charconv>

namespace JudasCompiled {
namespace {
using V=Value;
enum FrameField { File, Function, Name, Line, Column, Construct, Native };

V site(Context &c,std::string_view text,const V &fn,bool construct) {
    auto &proto=c.builtin("site.getFileName").ptr->backing;
    if (!proto.ptr) {
        proto=c.make();
        proto.ptr->store(c.tagKey,V("CallSite"),false);
        proto.ptr->own(c.tagKey)->writable=false;
        for (auto name:{"getFileName","getFunction","getFunctionName","getLineNumber","getColumnNumber",
                        "isConstructor","isNative"})
            proto.ptr->store(name,c.builtin(std::string("site.")+name),false);
    }
    auto frame=c.make();
    frame.ptr->prototype=proto;
    frame.ptr->builtin="site";
    auto &fields=frame.ptr->items;
    fields.resize(7);
    fields[Function]=fn;
    fields[Construct]=V(construct);
    fields[Native]=V(!fn.ptr->builtin.empty());
    // Generated locations use "    at name (path:line:column)\n". Parse
    // numeric suffixes from the end so a colon in the path stays intact.
    auto start=text.find(" (");
    auto colon=text.rfind(':');
    if (start!=text.npos&&colon!=text.npos&&colon>start+2) {
        auto last=text.rfind(':',colon-1);
        if (last!=text.npos&&last>start+2) {
            fields[File]=V(std::string(text.substr(start+2,last-start-2)));
            auto number=[&](size_t offset) {
                unsigned n=0;
                std::from_chars(text.data()+offset,text.data()+text.size(),n);
                return V(double(n));
            };
            fields[Line]=number(last+1);
            fields[Column]=number(colon+1);
        }
    }
    if (!fn.ptr->name.empty()&&fn.ptr->name!="<anonymous>") fields[Name]=V(fn.ptr->name);
    return frame;
}

V backtrace(Context &c,const V &error,const V &skip={}) {
    auto settings=c.builtin("Error");
    auto &busy=settings.ptr->offset;
    if (busy) return {};
    struct Guard { size_t &busy; ~Guard(){busy=0;} } guard{busy};
    busy=1;
    double maximum=0;
    try { maximum=c.primitive(settings.ptr->items[0]).num(); }
    catch (const Fault &) { return {}; }
    const auto count=maximum>0?size_t(std::min(maximum,double(Context::maxDepth))):0u;
    const auto format=settings.ptr->items[1];
    std::string text;
    List frames;
    bool filtering=callable(skip);
    size_t used=0;
    for (unsigned i=c.depth;i&&used<count&&text.size()<32768;--i) {
        const auto &fn=*c.calling[i-1];
        if (filtering) {
            if (same(skip,fn)) filtering=false;
            continue;
        }
        if (const char *location=c.locations[i-1]) {
            if (callable(format)) frames.push_back(site(c,location,fn,c.constructing[i-1]!=nullptr));
            else text+=location;
            ++used;
        }
    }
    if (callable(format)) {
        try { return c.invoke(format,settings,{error,c.array(std::move(frames))}); }
        catch (const Fault &) { return {}; }
    }
    return V(std::move(text));
}

V constructError(Context &c,const std::string &kind,V proto,const List &args) {
    auto e=c.make();
    e.ptr->builtin="error";
    e.ptr->name=kind;
    if (!proto.ptr) proto=c.get({c.builtin(kind),V("prototype")});
    e.ptr->prototype=proto;
    size_t index=kind=="AggregateError"?1:kind=="SuppressedError"?2:0;
    auto message=arg(args,index),options=arg(args,index+1);
    if (!message.none()) e.ptr->store("message",V(c.textOf(message)),false);
    if (options.ptr&&c.hasProperty(options,"cause"))
        e.ptr->store("cause",c.get({options,V("cause")}),false);
    if (kind=="AggregateError") e.ptr->store("errors",c.array(c.values(arg(args,0))),false);
    if (kind=="SuppressedError") {
        e.ptr->store("error",arg(args,0),false);
        e.ptr->store("suppressed",arg(args,1),false);
    }
    e.ptr->backing=backtrace(c,e);
    return e;
}
} // namespace

V Context::makeError(const std::string &kind,const V &message) {
    return constructError(*this,kind,{}, {message});
}

void installErrors(Context &c) {
    auto base=c.builtin("Error");
    base.ptr->items={V(10.),V{}};
    for (const std::string name:{"Error","TypeError","RangeError","ReferenceError","SyntaxError","EvalError",
                                "URIError","InternalError","AggregateError","SuppressedError"}) {
        auto ctor=c.builtin(name),proto=c.make();
        if (name!="Error") {
            ctor.ptr->prototype=base;
            proto.ptr->prototype=c.get({base,V("prototype")});
        } else {
            proto.ptr->store("toString",c.builtin("error.toString"),false);
            c.define(proto,"stack",c.builtin("error.getStack"),'g',false);
            c.define(proto,"stack",c.builtin("error.setStack"),'s',false);
        }
        proto.ptr->store("constructor",ctor,false);
        proto.ptr->store("name",V(name),false);
        proto.ptr->store("message",V(""),false);
        ctor.ptr->store("prototype",proto,false);
        auto *property=ctor.ptr->own("prototype");
        property->writable=property->configurable=false;
        c.global.ptr->store(name,ctor,false);
    }
    for (auto key:{"isError","captureStackTrace"}) base.ptr->store(key,c.builtin(std::string("Error.")+key),false);
    for (auto key:{"stackTraceLimit","prepareStackTrace"}) {
        c.define(base,key,c.builtin(std::string("error.get.")+key),'g',false);
        c.define(base,key,c.builtin(std::string("error.set.")+key),'s',false);
    }
}

V errorMethod(Context &c,const std::string &name,const V &self,const List &args) {
    auto first=arg(args,0);
    if (name=="Error.isError") return V(errorObject(first));
    if (name=="Error.captureStackTrace") {
        if (!first.ptr) fail("stack target must be an object");
        auto stack=backtrace(c,first,arg(args,1));
        if (errorObject(first)) first.ptr->backing=stack;
        else c.define(first,"stack",stack,'v',false);
        return {};
    }
    if (name.rfind("site.",0)==0) {
        if (!self.ptr||self.ptr->builtin!="site") fail("expected CallSite");
        auto field=name=="site.getFileName"?File:name=="site.getFunction"?Function:
            name=="site.getFunctionName"?Name:name=="site.getLineNumber"?Line:
            name=="site.getColumnNumber"?Column:name=="site.isNative"?Native:Construct;
        return self.ptr->items[field];
    }
    if (name.rfind("error.",0)!=0) {
        auto proto=c.newTarget().ptr?self.ptr->prototype:V{};
        return constructError(c,name,proto,args);
    }
    if (name.rfind("error.get.",0)==0||name.rfind("error.set.",0)==0) {
        if (self.empty()) fail("invalid Error receiver");
        auto &entry=c.builtin("Error").ptr->items[name.substr(10)=="stackTraceLimit"?0:1];
        if (name.rfind("error.get.",0)==0) return entry;
        entry=first;
        return {};
    }
    if (!self.ptr) fail("expected an object");
    if (name=="error.getStack") return errorObject(self)?self.ptr->backing:V{};
    if (name=="error.setStack") {
        if (first.type!=Tag::String||same(self,c.get({c.builtin("Error"),V("prototype")})))
            fail("invalid stack assignment");
        c.define(self,"stack",first);
        return {};
    }
    auto type=c.get({self,V("name")});
    auto label=type.none()?std::string("Error"):c.textOf(type);
    auto message=c.get({self,V("message")});
    auto text=message.none()?std::string{}:c.textOf(message);
    return V(label.empty()?text:text.empty()?label:label+": "+text);
}
} // namespace JudasCompiled
