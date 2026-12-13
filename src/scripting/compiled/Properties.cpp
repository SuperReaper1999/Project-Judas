#include "Values.h"
#include <algorithm>

namespace JudasCompiled {
namespace {
using V=Value;
bool identical(const V &a,const V &b) {
    if (a.type==Tag::Number && b.type==Tag::Number) {
        if (std::isnan(a.number)&&std::isnan(b.number)) return true;
        if (a.number==0&&b.number==0) return std::signbit(a.number)==std::signbit(b.number);
    }
    return same(a,b);
}
bool extensible(const V &v) { return v.ptr&&v.ptr->extensible&&!v.ptr->frozen; }
bool resizeArray(Context &c,const V &v,const V &value) {
    auto &o=*v.ptr;
    if (o.frozen||!o.lengthWritable) return false;
    const auto n=value.num();
    if (!(n>=0&&n<=Context::maxArray&&std::trunc(n)==n)) fail("invalid array length","RangeError");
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
        if (hasProperty(desc,name)) field=c.get({desc,V(name)});
    };
    auto flag=[&](const char *name,std::optional<bool> &field) {
        if (hasProperty(desc,name)) field=c.get({desc,V(name)}).truth();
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
bool applyChange(Context &c,const V &v,const Change &d) {
    auto &o=*v.ptr;
    const auto previous=c.descriptor(v,d.key);
    if (!previous&&!extensible(v)) return false;
    Property field{d.key,{}, {}, {},false,false,false,false,false};
    if (previous) field=*previous;
    const bool access=d.getter||d.setter, data=d.value||d.writable;
    if (previous&&!field.configurable) {
        if (d.configurable.value_or(false)||d.enumerable.value_or(field.visible)!=field.visible) return false;
        if (field.accessor) {
            if (data||(d.getter&&!identical(*d.getter,field.getter))||
                      (d.setter&&!identical(*d.setter,field.setter))) return false;
        } else if (access||(!field.writable&&(d.writable.value_or(false)||
                                      (d.value&&!identical(*d.value,field.value))))) return false;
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

    if (v.kind(Kind::Typed)) {
        if (auto i=indexOf(d.key)) {
            if (*i>=o.count||field.accessor||!field.visible||!field.configurable||!field.writable) return false;
            if (d.value) o.write(*i,*d.value);
            return true;
        }
    }
    if (v.kind(Kind::Array)) {
        if (d.key=="length") {
            bool ok=true;
            if (d.value&&!identical(previous->value,*d.value)) ok=resizeArray(c,v,*d.value);
            o.lengthWritable=field.writable;
            return ok;
        }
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
void defineMany(Context &c,const V &v,const V &descriptors) {
    if (!v.ptr || descriptors.empty()) fail("invalid property definitions");
    // Preserve the shipped player's failure semantics. JS_ObjectDefineProperties
    // applies each descriptor immediately, so an invalid later descriptor
    // leaves successful earlier changes in place.
    for (const auto &k:c.keys(descriptors,true,true)) {
        auto change=readChange(c,k,c.get({descriptors,V(k)}));
        if (!applyChange(c,v,change)) fail("cannot define property "+k);
    }
}
std::string tag(const V &v) {
    if (v.kind(Kind::Box)) return tag(v.unbox());
    if (v.none()) return "Undefined";
    if (v.type==Tag::Null) return "Null";
    if (v.type==Tag::String) return "String";
    if (v.type==Tag::Boolean) return "Boolean";
    if (v.type==Tag::Number) return "Number";
    if (v.type==Tag::Integer) return "BigInt";
    if (v.type==Tag::Symbol) return "Symbol";
    if (callable(v)) return "Function";
    if (v.kind(Kind::Array)) return "Array";
    if (v.kind(Kind::Arguments)) return "Arguments";
    if (v.kind(Kind::Map)) return "Map";
    if (v.kind(Kind::Set)) return "Set";
    if (v.kind(Kind::Buffer)) return "ArrayBuffer";
    if (v.kind(Kind::DataView)) return "DataView";
    if (v.kind(Kind::Typed)) return v.ptr->name;
    if (v.kind(Kind::RegExp)) return "RegExp";
    if (v.kind(Kind::Date)) return "Date";
    return "Object";
}
} // namespace

bool Context::setPrototype(const V &v,const V &proto) {
    if (!v.ptr||(!proto.ptr&&proto.type!=Tag::Null)) return false;
    if (v.ptr->prototype.ptr==proto.ptr) return true;
    if (!extensible(v)) return false;
    for (auto p=proto.ptr;p;p=p->prototype.ptr) if (p==v.ptr) return false;
    v.ptr->prototype=proto.ptr?proto:V{};
    return true;
}

std::optional<Property> Context::descriptor(const V &v,const std::string &key) {
    if (!owns(v,key)) return {};
    if (v.stringBox()&&owns(v.unbox(),key)) return descriptor(v.unbox(),key);
    if (callable(v)&&key=="prototype") get({v,V(key)});
    if (v.ptr) if (auto *p=v.ptr->own(key)) {
        auto copy=*p;
        if (v.ptr->frozen) copy.writable=copy.configurable=false;
        return copy;
    }
    const bool writable=v.ptr&&!v.ptr->frozen&&!callable(v)&&
            (key!="length"||v.ptr->lengthWritable);
    const bool configurable=callable(v)||(v.ptr&&key!="length"&&!v.ptr->sealed&&!v.ptr->frozen);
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
    if (v.stringBox()&&owns(v.unbox(),key)) return false;
    if (callable(v)&&key=="prototype"&&v.ptr->flavor==Flavor::Normal&&!v.ptr->own(key))
        get({v,V(key)});
    // Consult the prototype's attributes before creating an own property.
    // Accessors still run on frozen receivers and may update captured state.
    for (auto p=&v;p->ptr;p=&p->ptr->prototype) {
        if (auto *field=p->ptr->own(key)) {
            if (field->accessor) {
                if (!callable(field->setter)) return false;
                invoke(field->setter,receiver,{value});
                return true;
            }
            if (!field->writable||p->ptr->frozen) return false;
            if (p->ptr==receiver.ptr) { field->value=std::move(value); return true; }
            break;
        }
        if ((callable(*p)||p->kind(Kind::Array)||p->kind(Kind::Typed))&&owns(*p,key)) {
            if (p->ptr->frozen||callable(*p)) return false;
            break;
        }
    }
    if (!receiver.ptr||receiver.ptr->frozen) return false;
    auto &o=*receiver.ptr;
    if (auto *field=o.own(key)) {
        if (!field->writable||field->accessor) return false;
        field->value=std::move(value);
        return true;
    }
    if (receiver.kind(Kind::Array)) {
        if (key=="length") return resizeArray(*this,receiver,value);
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
        if (auto i=indexOf(key)) { o.write(*i,value); return true; }
        if (key=="length"||key=="buffer"||key=="byteOffset"||key=="byteLength"||
            key=="BYTES_PER_ELEMENT") return false;
    }
    if (key=="size"&&(receiver.kind(Kind::Map)||receiver.kind(Kind::Set))) return false;
    if (o.kind==Kind::Buffer&&key=="byteLength") return false;
    if (o.kind==Kind::DataView&&(key=="buffer"||key=="byteLength"||key=="byteOffset")) return false;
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
    if (!owns(v,key)) return V(true);
    if (v.ptr&&!v.ptr->frozen&&!v.ptr->sealed) {
        auto &fields=v.ptr->properties;
        auto i=std::find_if(fields.begin(),fields.end(),[&](const Property &p){return !p.restricted&&p.key==key;});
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
        auto custom=self.ptr?get({self,V(tagKey)}):V{};
        return V("[object "+(custom.type==Tag::String?custom.text:tag(self))+"]");
    }
    if (name.rfind("object.",0)==0) {
        if (self.empty()) fail("null or undefined receiver");
        if (op=="valueOf") return self;
        if (op=="hasOwnProperty") return V(owns(self,keyOf(first)));
        if (op=="isPrototypeOf") {
            if (self.ptr) for (auto p=first.ptr;p;p=p->prototype.ptr)
                if (p->prototype.ptr==self.ptr) return V(true);
            return V(false);
        }
        if (op=="propertyIsEnumerable") {
            auto d=descriptor(self,keyOf(first));
            return V(d&&d->visible);
        }
        if (op=="getProto") return self.ptr&&self.ptr->prototype.ptr?self.ptr->prototype:nullValue;
        if (op=="setProto") {
            if (self.ptr&&(first.ptr||first.type==Tag::Null)&&!setPrototype(self,first))
                fail("cannot set prototype");
            return {};
        }
    }
    if (op=="is") return V(identical(first,second));
    if (op=="create") {
        auto obj=make();
        if (!setPrototype(obj,first)) fail("invalid prototype");
        if (!second.none()) defineMany(*this,obj,second);
        return obj;
    }
    if (op=="isExtensible") return V(extensible(first));
    if (op=="freeze"||op=="seal"||op=="preventExtensions") {
        if (first.ptr) {
            auto &o=*first.ptr;
            o.extensible=false;
            if (op!="preventExtensions") {
                if (op=="freeze"&&first.kind(Kind::Typed)&&o.count) fail("cannot freeze typed array elements");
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
        return first.ptr?(first.ptr->prototype.ptr?first.ptr->prototype:nullValue):primitivePrototype(first);
    }
    if (op=="setPrototypeOf") {
        if (!second.ptr&&second.type!=Tag::Null) fail("invalid prototype");
        const bool ok=!first.ptr||setPrototype(first,second);
        if (reflect) return V(ok);
        if (!ok) fail("cannot set prototype");
        return first;
    }
    if (op=="hasOwn") return V(owns(first,keyOf(second)));
    if (op=="has") return V(hasProperty(first,keyOf(second)));
    if (op=="get") return get({first,second},false,a.size()>2?&third:nullptr);
    if (op=="set") return V(set(first,keyOf(second),third,a.size()>3?a[3]:first));
    if (op=="deleteProperty") return erase({first,second},false);
    if (op=="getOwnPropertyDescriptor") return describe(first,keyOf(second));
    if (op=="getOwnPropertyDescriptors") {
        auto out=make();
        for (const auto &key:keys(first,false,true)) define(out,key,describe(first,key));
        return out;
    }
    if (op=="defineProperty") {
        if (!first.ptr) fail("invalid property target");
        auto change=readChange(*this,keyOf(second),third);
        const bool ok=applyChange(*this,first,change);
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
            for (const auto &k:keys(a[i],true,true)) put({{target,V(k)},get({a[i],V(k)})});
        return target;
    }
    if (op=="fromEntries") {
        V out=make(),it=iterator(first),entry;
        IteratorScope close{*this,it};
        while (advance(it,entry)) {
            step();
            if (!entry.ptr) fail("expected an entry object");
            auto key=get({entry,V("0")});
            define(out,keyOf(key),get({entry,V("1")}));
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
        for (const auto &key:keys(first,!all,op=="ownKeys")) {
            if (op=="keys"||all) out.push_back(propertyKey(key));
            else if (owns(first,key)) {
                V val=get({first,V(key)});
                out.push_back(op=="values"?val:array({V(key),val}));
            }
        }
        return array(std::move(out));
    }
    fail("unknown object operation "+name);
}
} // namespace JudasCompiled
