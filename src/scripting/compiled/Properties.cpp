#include "Values.h"
#include "Proxy.h"
#include "Errors.h"
#include <algorithm>

namespace JudasCompiled {
using V=Value;
bool sameValue(const V &a,const V &b) {
    if (a.type==Tag::Number && b.type==Tag::Number) {
        if (std::isnan(a.number)&&std::isnan(b.number)) return true;
        if (a.number==0&&b.number==0) return std::signbit(a.number)==std::signbit(b.number);
    }
    return same(a,b);
}
namespace {
double checkedLength(Context &c,const V &value) {
    // ArraySetLength performs both conversions. User code may change the
    // array or return a different value on the second conversion.
    const auto first=value.ptr?c.primitive(value,Hint::Number).num():value.num();
    const auto n=value.ptr?c.primitive(value,Hint::Number).num():first;
    if (!(n>=0&&n<=Context::maxArray&&n==uint32(first))) fail("invalid array length","RangeError");
    return n==0?0:n;
}
bool resizeArray(Context &c,const V &v,double n) {
    auto &o=*v.ptr;
    if (o.frozen||!o.lengthWritable) return false;
    // A failed shrink leaves length just above the first non-configurable
    // index encountered while deleting from the end.
    if (o.indexed||o.sealed) while (o.items.size()>size_t(n)) {
        if (!c.erase({v,V(std::to_string(o.items.size()-1))},false).truth()) return false;
        o.items.pop_back();
    }
    o.items.resize(size_t(n),hole);
    return true;
}

struct Change {
    std::string key;
    std::optional<bool> enumerable, configurable, writable;
    std::optional<V> getter, setter, value;
};
Change readChange(Context &c,const std::string &key,const V &desc) {
    if (!desc.ptr) fail("property descriptor must be an object");
    Change d;
    d.key=key;
    auto read=[&](const char *name,auto &field) {
        if (c.hasProperty(desc,name)) field=c.get({desc,V(name)});
    };
    auto flag=[&](const char *name,std::optional<bool> &field) {
        if (c.hasProperty(desc,name)) field=c.get({desc,V(name)}).truth();
    };
    flag("enumerable",d.enumerable);
    flag("configurable",d.configurable);
    read("value",d.value);
    flag("writable",d.writable);
    read("get",d.getter);
    if (d.getter&&!d.getter->none()&&!callable(*d.getter)) fail("invalid property getter");
    read("set",d.setter);
    if (d.setter&&!d.setter->none()&&!callable(*d.setter)) fail("invalid property setter");
    if ((d.getter||d.setter)&&(d.value||d.writable)) fail("invalid mixed property descriptor");
    return d;
}
bool mergeChange(const std::optional<Property> &previous,const Change &d,Property &field) {
    field=Property{d.key,{}, {}, {},false,false,false,false,false};
    if (previous) field=*previous;
    const bool access=d.getter||d.setter, data=d.value||d.writable;
    if (previous&&!field.configurable) {
        if (d.configurable.value_or(false)||d.enumerable.value_or(field.visible)!=field.visible) return false;
        if (field.accessor) {
            if (data||(d.getter&&!sameValue(*d.getter,field.getter))||
                      (d.setter&&!sameValue(*d.setter,field.setter))) return false;
        } else if (access||(!field.writable&&(d.writable.value_or(false)||
                                      (d.value&&!sameValue(*d.value,field.value))))) return false;
    }
    if ((access&&!field.accessor)||(data&&field.accessor)) {
        field.getter=field.setter=field.value={};
        field.accessor=access;
        field.writable=false;
    }
    if (d.value) field.value=*d.value;
    if (d.writable) field.writable=*d.writable;
    if (d.setter) field.setter=*d.setter;
    if (d.getter) field.getter=*d.getter;
    if (d.enumerable) field.visible=*d.enumerable;
    if (d.configurable) field.configurable=*d.configurable;
    return true;
}

V asDescriptor(Context &c,const Change &change) {
    auto desc=c.make();
    auto field=[&](const char *name,const auto &value) {
        if (value) desc.ptr->store(name,V(*value));
    };
    field("value",change.value);
    field("writable",change.writable);
    field("get",change.getter);
    field("set",change.setter);
    field("enumerable",change.enumerable);
    field("configurable",change.configurable);
    return desc;
}
bool compatible(const std::optional<Property> &previous,bool open,const Change &d) {
    if (!previous) return open&&d.configurable.value_or(true);
    if (previous->configurable) return d.configurable.value_or(true);
    if (!previous->accessor&&previous->writable&&!d.writable.value_or(true)) return false;
    Property ignored;
    return mergeChange(previous,d,ignored);
}
enum class Definition { Object, Reflect, Receiver };
bool applyChange(Context &c,const V &v,const Change &d,Definition mode) {
    if (v.kind(Kind::Proxy)) {
        ProxyTrap trap(c,v,"defineProperty");
        if (!trap) return applyChange(c,trap.target,d,mode);
        if (!trap.call({trap.target,c.propertyKey(d.key),asDescriptor(c,d)}).truth()) return false;
        auto previous=c.descriptor(trap.target,d.key);
        if (!compatible(previous,c.extensible(trap.target),d)) fail("incompatible proxy definition");
        return true;
    }
    auto &o=*v.ptr;
    if (v.kind(Kind::Array)&&d.key=="length") {
        auto length=d;
        if (d.value) length.value=V(checkedLength(c,*d.value));
        const auto previous=c.descriptor(v,d.key);
        Property field;
        if (!mergeChange(previous,length,field)) return false;
        const bool ok=!length.value||sameValue(previous->value,*length.value)||
                      resizeArray(c,v,length.value->number);
        o.lengthWritable=field.writable;
        return ok;
    }
    const auto previous=c.descriptor(v,d.key);
    if (!previous&&!c.extensible(v)) return false;
    Property field;
    if (!mergeChange(previous,d,field)) return false;
    // A value-only defineProperty must respect the same lock as assignment.
    // A structural change retires the data cell; never lock an accessor.
    if (field.playLocked) {
        if (field.accessor || !field.writable) field.playLocked=false;
        else field.value=previous->value;
    }
    if (v.kind(Kind::Typed)) {
        if (auto i=typedIndexOf(d.key)) {
            if (*i>=o.viewLength()||field.accessor||!field.visible||!field.configurable||!field.writable) return false;
            if (!d.value) return true;
            // Only Reflect.defineProperty converts an element conversion
            // exception to false. Descriptor getters and proxy traps have
            // already run, and execution limits must still escape.
            try {
                auto value=c.primitive(*d.value);
                if (o.backing.ptr->immutable) {
                    o.discardElement(value);
                    return mode==Definition::Object;
                }
                o.write(*i,value);
            } catch (const Fault &) {
                if (mode==Definition::Reflect) return false;
                throw;
            }
            // Conversion can invalidate a fixed view or detach the buffer.
            // A shorter length-tracking view can still be valid.
            return mode!=Definition::Object||!o.invalidView();
        }
    }
    if (v.kind(Kind::Array)) {
        if (auto i=indexOf(d.key)) {
            if (*i>=Context::maxArray) throw Limit("array index limit");
            if (*i>=o.items.size()) {
                if (!o.lengthWritable) return false;
                o.items.resize(*i+1,hole);
            }
            if (v.ptr==c.arrayProto.ptr) o.indexed=true;
            if (!field.accessor&&field.configurable&&field.visible&&field.writable&&!o.own(d.key)) {
                o.items[*i]=field.value;
                return true;
            }
            // The compact vector represents ordinary writable items. An
            // attributed element lives in exactly one place, in properties.
            o.items[*i]=hole;
            o.indexed=true;
        }
    }
    if (v.stringBox()&&owns(v.unbox(),d.key)) return true;
    if (v.ptr==c.objectProto.ptr&&indexOf(d.key)) o.indexed=true;
    if (auto p=o.own(d.key)) *p=std::move(field);
    else o.properties.push_back(std::move(field));
    return true;
}
bool visibleOwn(Context &c,const V &object,const std::string &key) {
    const auto field=c.descriptor(object,key);
    return field&&field->visible;
}
enum class WriteMode { Define, Assign };
void copyProperties(Context &c,const V &out,const V &from,WriteMode mode,const List &excluded={}) {
    // The bundled runtime snapshots enumerable keys on ordinary sources.
    // Proxies expose each descriptor trap *after* exclusions and immediately
    // before its read. An earlier read can change the next descriptor.
    const bool proxy=from.kind(Kind::Proxy);
    for (const auto &key:c.keys(from,!proxy,true)) {
        if (std::any_of(excluded.begin(),excluded.end(),[&](const V &k){return k.text()==key;})) continue;
        if (proxy&&!visibleOwn(c,from,key)) continue;
        auto value=c.get({from,V(key)});
        if (mode==WriteMode::Assign) c.put({{out,V(key)},std::move(value)});
        else c.define(out,key,std::move(value));
    }
}
void defineMany(Context &c,const V &v,const V &descriptors) {
    if (!v.ptr || descriptors.empty()) fail("invalid property definitions");
    // Preserve the shipped player's failure semantics. JS_ObjectDefineProperties
    // applies each descriptor immediately, so an invalid later descriptor
    // leaves successful earlier changes in place.
    for (const auto &k:c.keys(descriptors,true,true)) {
        auto change=readChange(c,k,c.get({descriptors,V(k)}));
        if (!applyChange(c,v,change,Definition::Object)) fail("cannot define property "+k);
    }
}
std::string tag(const V &v) {
    if (v.kind(Kind::Box)) return tag(v.unbox());
    if (v.none()) return "Undefined";
    if (v.type==Tag::Null) return "Null";
    if (v.type==Tag::String) return "String";
    if (v.type==Tag::Boolean) return "Boolean";
    if (v.type==Tag::Number) return "Number";
    // Collections, typed arrays, buffers, BigInt and Symbol get their
    // names from @@toStringTag. A non-string override hides that name.
    if (callable(v)) return "Function";
    if (v.kind(Kind::Array)) return "Array";
    if (v.kind(Kind::Arguments)) return "Arguments";
    if (errorObject(v)) return "Error";
    if (v.kind(Kind::RegExp)) return "RegExp";
    if (v.kind(Kind::Date)) return "Date";
    return "Object";
}
} // namespace

void Context::spread(const V &out,const V &from) {
    if (from.empty()) return;
    if (from.kind(Kind::Plain)&&out.kind(Kind::Plain)&&out.ptr->extensible&&!out.ptr->frozen&&
        out.ptr->properties.copyPlainData(from.ptr->properties)) return;
    copyProperties(*this,out,from,WriteMode::Define);
}
V Context::omit(const V &object,const List &excluded) {
    auto out=make();
    copyProperties(*this,out,object,WriteMode::Define,excluded);
    return out;
}

bool Context::setPrototype(const V &v,const V &proto) {
    if (!v.ptr||(!proto.ptr&&proto.type!=Tag::Null)) return false;
    if (v.kind(Kind::Proxy)) {
        ProxyTrap trap(*this,v,"setPrototypeOf");
        if (!trap) return setPrototype(trap.target,proto);
        if (!trap.call({trap.target,proto}).truth()) return false;
        if (!extensible(trap.target)&&!same(prototypeOf(trap.target),proto))
            fail("proxy cannot replace prototype of non-extensible object");
        return true;
    }
    if (v.ptr->prototype.ptr==proto.ptr) return true;
    if (v.ptr==objectProto.ptr||!extensible(v)) return false;
    for (auto p=proto.ptr;p;p=p->prototype.ptr) if (p==v.ptr) return false;
    v.ptr->prototype=proto.ptr?proto:V{};
    return true;
}

bool Context::createDataProperty(const V &v,const std::string &key,V value) {
    Change change;
    change.key=key;
    change.enumerable=change.configurable=change.writable=true;
    change.value=std::move(value);
    return applyChange(*this,v,change,Definition::Object);
}

std::optional<Property> Context::descriptor(const V &v,const std::string &key) {
    if (v.kind(Kind::Proxy)) {
        ProxyTrap trap(*this,v,"getOwnPropertyDescriptor");
        if (!trap) return descriptor(trap.target,key);
        auto result=trap.call({trap.target,propertyKey(key)});
        if (!result.ptr&&!result.none()) fail("invalid proxy property descriptor");
        auto previous=descriptor(trap.target,key);
        if (result.none()) {
            if (previous&&(!previous->configurable||!extensible(trap.target)))
                fail("proxy cannot hide target property");
            return {};
        }
        bool open=extensible(trap.target);
        auto d=readChange(*this,key,result);
        if (!d.configurable) d.configurable=false;
        if (!d.enumerable) d.enumerable=false;
        if (d.getter||d.setter) {
            if (!d.getter) d.getter=V{};
            if (!d.setter) d.setter=V{};
        } else {
            if (!d.value) d.value=V{};
            if (!d.writable) d.writable=false;
        }
        if (!compatible(previous,open,d)) fail("incompatible proxy descriptor");
        Property field;
        mergeChange({},d,field);
        return field;
    }
    if (!owns(v,key)) return {};
    if (v.stringBox()&&owns(v.unbox(),key)) return descriptor(v.unbox(),key);
    if (callable(v)&&key=="prototype"&&!v.ptr->own(key)) get({v,V(key)});
    if (v.ptr) if (auto *p=v.ptr->own(key)) {
        auto copy=*p;
        if (v.ptr->frozen) copy.writable=copy.configurable=false;
        return copy;
    }
    const bool writable=v.ptr&&!v.ptr->frozen&&!callable(v)&&
            (key!="length"||v.ptr->lengthWritable);
    const bool configurable=v.ptr&&(callable(v)||key!="length")&&!v.ptr->sealed&&!v.ptr->frozen;
    return Property{key,get({v,V(key)}),{},{},key!="length"&&!callable(v),false,writable,configurable,false};
}
V Context::describe(const V &v,const std::string &key) {
    auto d=descriptor(v,key);
    if (!d) return {};
    auto desc=make();
    if (d->accessor) {
        desc.ptr->store("get",d->getter);
        desc.ptr->store("set",d->setter);
    } else {
        desc.ptr->store("value",d->value);
        desc.ptr->store("writable",V(d->writable));
    }
    desc.ptr->store("enumerable",V(d->visible));
    desc.ptr->store("configurable",V(d->configurable));
    return desc;
}

bool Context::set(const V &v,const std::string &key,V value,const V &receiver) {
    if (!v.ptr) return false;
    if (v.kind(Kind::Array)&&key=="length"&&v.ptr==receiver.ptr)
        return resizeArray(*this,receiver,checkedLength(*this,value));
    if (v.stringBox()&&owns(v.unbox(),key)) return false;
    if (callable(v)&&key=="prototype"&&v.ptr->flavor==Flavor::Normal&&!v.ptr->own(key))
        get({v,V(key)});
    // Consult the prototype's attributes before creating an own property.
    // Accessors still run on frozen receivers and may update captured state.
    for (auto p=&v;p->ptr;p=&p->ptr->prototype) {
        if (p->kind(Kind::Proxy)) return ProxyTrap(*this,*p,"set").write(key,value,receiver);
        if (p->kind(Kind::Typed)) {
            if (auto i=typedIndexOf(key)) {
                // An invalid index ends the lookup even with another receiver.
                // Only a write to the view itself coerces a discarded value.
                auto &view=*p->ptr;
                if (*i>=view.viewLength()) {
                    if (p->ptr==receiver.ptr) view.discardElement(primitive(value));
                    return true;
                }
                if (p->ptr!=receiver.ptr) break;
                auto converted=primitive(value);
                if (view.backing.ptr->immutable) {
                    view.discardElement(converted);
                    return false;
                }
                view.write(*i,converted);
                return true;
            }
        }
        if (auto *field=p->ptr->own(key)) {
            if (field->accessor) {
                if (!callable(field->setter)) return false;
                invoke(field->setter,receiver,{value});
                return true;
            }
            if (!field->writable||p->ptr->frozen) return false;
            if (p->ptr==receiver.ptr) {
                if (!field->playLocked) field->value=std::move(value);
                return true;
            }
            break;
        }
        if ((callable(*p)||p->kind(Kind::Array))&&owns(*p,key)) {
            if (p->ptr->frozen||callable(*p)) return false;
            if (key=="length"&&!p->ptr->lengthWritable) return false;
            break;
        }
    }
    if (!receiver.ptr||receiver.ptr->frozen) return false;
    // A distinct array receiver uses its own property descriptor. Reject a
    // locked length before valueOf runs, then re-read the descriptor after
    // conversion in applyChange: the conversion can lock or resize the array.
    if (receiver.kind(Kind::Proxy)||(receiver.kind(Kind::Array)&&key=="length")) {
        auto own=descriptor(receiver,key);
        if (own&&(!own->writable||own->accessor)) return false;
        Change d;
        d.key=key;
        d.value=std::move(value);
        if (!own) d.enumerable=d.configurable=d.writable=true;
        return applyChange(*this,receiver,d,Definition::Receiver);
    }
    auto &o=*receiver.ptr;
    if (auto *field=o.own(key)) {
        if (!field->writable||field->accessor) return false;
        if (!field->playLocked) field->value=std::move(value);
        return true;
    }
    if (receiver.kind(Kind::Array)) {
        if (auto index=indexOf(key)) {
            if (receiver.ptr==arrayProto.ptr) o.indexed=true;
            if (*index>=maxArray) throw Limit("array index limit");
            if (*index>=o.items.size()) {
                if (!o.extensible||!o.lengthWritable) return false;
                o.items.resize(*index+1,hole);
            }
            if (o.items[*index].type==Tag::Hole&&!o.extensible) return false;
            o.items[*index]=std::move(value);
            return true;
        }
    }
    if (receiver.kind(Kind::Typed)) {
        if (typedIndexOf(key)) {
            Change d;
            d.key=key;
            d.value=std::move(value);
            return applyChange(*this,receiver,d,Definition::Receiver);
        }
    }
    if (!o.extensible) return false;
    if ((receiver.ptr==objectProto.ptr||receiver.ptr==arrayProto.ptr)&&indexOf(key)) o.indexed=true;
    o.store(key,std::move(value));
    return true;
}

V Context::erase(const Ref &ref,bool strict) {
    const auto &v=ref.receiver;
    if (v.type==Tag::Optional) return V(true);
    if (v.empty()) fail("invalid delete");
    const auto key=keyOf(ref.key);
    if (v.kind(Kind::Proxy)) {
        bool ok=ProxyTrap(*this,v,"deleteProperty").remove(key);
        if (!ok&&strict) fail("cannot delete property "+key);
        return V(ok);
    }
    if (!owns(v,key)) return V(true);
    if (v.ptr&&!v.ptr->frozen&&!v.ptr->sealed) {
        auto &fields=v.ptr->properties;
        auto i=std::find_if(fields.begin(),fields.end(),[&](const Property &p){return !p.restricted&&p.key==key;});
        if (v.kind(Kind::Function)&&(key=="length"||key=="name")&&(i==fields.end()||i->configurable)) {
            if (i!=fields.end()) fields.erase(i);
            (key=="length"?v.ptr->initialLength:v.ptr->initialName)=false;
            return V(true);
        }
        if (i!=fields.end()) {
            if (i->configurable) { fields.erase(i); return V(true); }
        } else if (v.kind(Kind::Array)) {
            if (auto index=indexOf(key)) { v.ptr->items[*index]=hole; return V(true); }
        }
    }
    if (strict) fail("cannot delete property "+key);
    return V(false);
}

V Context::objectMethod(const std::string &name,const V &self,const List &a) {
    const auto first=arg(a,0),second=arg(a,1),third=arg(a,2);
    const bool reflect=name.rfind("Reflect.",0)==0;
    if (reflect&&!first.ptr) fail("Reflect requires an object");
    const auto op=name.substr(name.find('.')+1);
    if (name=="object.toString") {
        if (self.empty()) return V("[object "+tag(self)+"]");
        const auto object=box(self);
        const auto fallback=isArray(object)?std::string("Array"):tag(object);
        auto custom=get({object,V(tagKey)});
        return V("[object "+(custom.type==Tag::String?custom.text():fallback)+"]");
    }
    if (name.rfind("object.",0)==0) {
        if (op=="isPrototypeOf"&&!first.ptr) return V(false);
        if (op=="hasOwnProperty") {
            const auto key=keyOf(first);
            if (self.empty()) fail("null or undefined receiver");
            return V(bool(descriptor(self,key)));
        }
        if (op=="propertyIsEnumerable") {
            // ToPropertyKey precedes ToObject even for a nullish receiver.
            const auto key=keyOf(first);
            if (self.empty()) fail("null or undefined receiver");
            auto d=descriptor(self,key);
            return V(d&&d->visible);
        }
        if (self.empty()) fail("null or undefined receiver");
        if (op=="valueOf") return box(self);
        if (op=="isPrototypeOf") {
            for (auto p=prototypeOf(first);p.ptr;p=prototypeOf(p)) {
                step();
                if (p.ptr==self.ptr) return V(true);
            }
            return V(false);
        }
        if (op=="getProto") return prototypeOf(self);
        if (op=="setProto") {
            if (self.ptr&&(first.ptr||first.type==Tag::Null)&&!setPrototype(self,first))
                fail("cannot set prototype");
            return {};
        }
    }
    if (op=="is") return V(sameValue(first,second));
    if (op=="create") {
        auto obj=make();
        if (!setPrototype(obj,first)) fail("invalid prototype");
        if (!second.none()) defineMany(*this,obj,second);
        return obj;
    }
    if (op=="isExtensible") return V(extensible(first));
    if (op=="freeze"||op=="seal"||op=="preventExtensions") {
        if (!preventExtensions(first)) {
            if (reflect) return V(false);
            fail("cannot prevent extensions");
        }
        if (first.kind(Kind::Proxy)&&op!="preventExtensions") {
            for (const auto &key:keys(first,false,true)) {
                Change d;
                d.key=key;
                d.configurable=false;
                if (op=="freeze") {
                    auto original=descriptor(first,key);
                    if (!original) continue;
                    if (!original->accessor) d.writable=false;
                }
                if (!applyChange(*this,first,d,Definition::Object)) fail("cannot seal proxy property");
            }
        } else if (first.ptr&&!first.kind(Kind::Proxy)) {
            auto &o=*first.ptr;
            if (op!="preventExtensions") {
                if (op=="freeze"&&first.kind(Kind::Typed)&&o.viewLength()) fail("cannot freeze typed array elements");
                o.sealed=true;
                if (op=="freeze") o.frozen=true;
                for (auto &p:o.properties) if (!p.restricted) {
                    p.configurable=false;
                    if (o.frozen&&!p.accessor) p.writable=false;
                }
            }
        }
        return reflect?V(true):first;
    }
    if (op=="isSealed"||op=="isFrozen") {
        if (extensible(first)) return V(false);
        if (!first.ptr||first.ptr->frozen) return V(true);
        for (const auto &k:keys(first,false,true)) {
            auto d=descriptor(first,k);
            if (d&&(d->configurable||(op=="isFrozen"&&!d->accessor&&d->writable))) return V(false);
        }
        return V(true);
    }
    if (first.empty()) fail("expected an object");
    if (op=="getPrototypeOf") {
        if (first.empty()) fail("missing object");
        return prototypeOf(first);
    }
    if (op=="setPrototypeOf") {
        if (!second.ptr&&second.type!=Tag::Null) fail("invalid prototype");
        const bool ok=!first.ptr||setPrototype(first,second);
        if (reflect) return V(ok);
        if (!ok) fail("cannot set prototype");
        return first;
    }
    if (op=="hasOwn") return V(bool(descriptor(first,keyOf(second))));
    if (op=="has") return V(hasProperty(first,keyOf(second)));
    if (op=="get") return get({first,second},false,a.size()>2?&third:nullptr);
    if (op=="set") return V(set(first,keyOf(second),third,a.size()>3?a[3]:first));
    if (op=="deleteProperty") return erase({first,second},false);
    if (op=="getOwnPropertyDescriptor") return describe(first,keyOf(second));
    if (op=="getOwnPropertyDescriptors") {
        auto out=make();
        for (const auto &key:keys(first,false,true)) {
            auto d=describe(first,key);
            if (!d.none()) define(out,key,d);
        }
        return out;
    }
    if (op=="defineProperty") {
        if (!first.ptr) fail("invalid property target");
        auto change=readChange(*this,keyOf(second),third);
        const bool ok=applyChange(*this,first,change,reflect?Definition::Reflect:Definition::Object);
        if (reflect) return V(ok);
        if (!ok) fail("cannot define property "+change.key);
        return first;
    }
    if (op=="defineProperties") {
        defineMany(*this,first,second);
        return first;
    }
    if (op=="assign") {
        if (first.empty()) fail("missing Object.assign target");
        auto target=box(first);
        for (size_t i=1;i<a.size();++i) if (!a[i].empty())
            copyProperties(*this,target,a[i],WriteMode::Assign);
        return target;
    }
    if (op=="fromEntries") {
        V out=make(),it=iterator(first),entry;
        IteratorScope close{*this,it};
        while (advance(it,entry)) {
            step();
            if (!entry.ptr) fail("expected an entry object");
            auto key=get({entry,V("0")});
            // Both property reads precede key conversion. Do not rely on
            // the C++ compiler's function argument evaluation order.
            auto value=get({entry,V("1")});
            define(out,keyOf(key),std::move(value));
        }
        return out;
    }
    if (op=="getOwnPropertySymbols") {
        List out;
        for (const auto &key:keys(first,false,true))
            if (symbolKey(key)) out.push_back(propertyKey(key));
        return array(std::move(out));
    }
    if (op=="values"||op=="keys"||op=="entries"||op=="getOwnPropertyNames"||op=="ownKeys") {
        List out;
        const bool all=op=="getOwnPropertyNames"||op=="ownKeys";
        // values/entries take a key snapshot, then check visibility at
        // each read. Only proxies or getters can change it during the walk.
        const bool live=!all&&op!="keys"&&first.ptr&&
            (first.kind(Kind::Proxy)||std::any_of(first.ptr->properties.begin(),first.ptr->properties.end(),
                [](const Property &p){return p.accessor&&p.visible&&!p.restricted&&!symbolKey(p.key);}));
        for (const auto &key:keys(first,!all&&!live,op=="ownKeys")) {
            if (op=="keys"||all) out.push_back(propertyKey(key));
            else if (!live||visibleOwn(*this,first,key)) {
                V val=get({first,V(key)});
                out.push_back(op=="values"?val:array({V(key),val}));
            }
        }
        return array(std::move(out));
    }
    fail("unknown object operation "+name);
}
} // namespace JudasCompiled
