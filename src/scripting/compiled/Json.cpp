#include "Values.h"
#include "Proxy.h"
#include "Text.h"
#include "Numbers.h"
#include <algorithm>
#include <unordered_set>
#include <unordered_map>

namespace JudasCompiled {
namespace {
using V=Value;
constexpr size_t byteLimit=1u<<24;
void checkLength(size_t bytes) { if (bytes>byteLimit) throw Limit("JSON size limit"); }
[[noreturn]] void syntax() { fail("invalid JSON","SyntaxError"); }

// String escapes are UTF-16 units, including lone surrogates. Parse directly
// into script values to keep signed zero and the order of duplicate keys.
// Track original lexemes only for the optional reviver. A previous call
// can change a later value, invalidating its source and any descendants.
struct ParseRecord {
    V original;
    size_t begin=0,end=0;
    std::vector<ParseRecord> children;
    struct Occurrences { size_t first,last; };
    using Index=std::unordered_map<std::string,Occurrences>;
    std::unique_ptr<Index> names;
    ParseRecord *append(const std::string *key=nullptr) {
        if (key) {
            if (!names) names=std::make_unique<Index>();
            auto inserted=names->try_emplace(*key,Occurrences{children.size(),children.size()});
            inserted.first->second.last=children.size();
        }
        children.emplace_back();
        return &children.back();
    }
    const ParseRecord *child(const std::string &key,size_t index) const {
        if (names) {
            auto it=names->find(key);
            if (it==names->end()) return nullptr;
            // The legacy runtime looks up the first parse record in a small object.
            // From nine members onward its index finds the most recent one.
            // This affects context.source only, never the final property.
            index=children.size()<=8?it->second.first:it->second.last;
        }
        return index<children.size()?&children[index]:nullptr;
    }
    bool matches(const V &value) const {
        return same(value,original)&&(value.type!=Tag::Number||value.number!=0||
            std::signbit(value.number)==std::signbit(original.number));
    }
};
struct Reader {
    Context &c;
    const std::string &s;
    size_t i=0;
    void space() { while (i<s.size()&&(s[i]==' '||s[i]=='\r'||s[i]=='\n'||s[i]=='\t')) ++i; }
    bool take(char ch) { if (i==s.size()||s[i]!=ch) return false; ++i; return true; }
    char next() { if (i==s.size()) syntax(); return s[i++]; }
    std::string string() {
        if (!take('"')) syntax();
        std::string result;
        while (!take('"')) {
            const auto ch=next();
            if (uint8_t(ch)<32) syntax();
            if (ch!='\\') { result+=ch; continue; }
            const char code=next();
            switch (code) {
            case '"': case '\\': case '/': result+=code; break;
            case 'b': result+='\b'; break;
            case 'f': result+='\f'; break;
            case 'n': result+='\n'; break;
            case 'r': result+='\r'; break;
            case 't': result+='\t'; break;
            case 'u': {
                int n=0;
                for (int j=0;j<4;++j) {
                    const auto x=next();
                    n*=16;
                    if (x>='0'&&x<='9') n+=x-'0';
                    else if (x>='a'&&x<='f') n+=x-'a'+10;
                    else if (x>='A'&&x<='F') n+=x-'A'+10;
                    else syntax();
                }
                result+=utf8(icu::UnicodeString(char16_t(n)));
                break;
            }
            default: syntax();
            }
        }
        return joinSurrogates(std::move(result));
    }
    void digits() {
        const auto begin=i;
        while (i<s.size()&&s[i]>='0'&&s[i]<='9') ++i;
        if (i==begin) syntax();
    }
    V read(size_t depth=0,ParseRecord *record=nullptr) {
        space();
        if (record) record->begin=i;
        auto value=readValue(depth,record);
        if (record) {
            record->original=value;
            record->end=i;
        }
        return value;
    }
    V readValue(size_t depth,ParseRecord *record) {
        if (depth>128) throw Limit("JSON nesting limit");
        if (i==s.size()) syntax();
        if (s[i]=='"') return V(string());
        if (s.compare(i,4,"null")==0) { i+=4; return nullValue; }
        if (s.compare(i,4,"true")==0) { i+=4; return V(true); }
        if (s.compare(i,5,"false")==0) { i+=5; return V(false); }
        if (take('[')) {
            auto a=c.array();
            space();
            if (!take(']')) {
                do {
                    if (a.ptr->items.size()>=Context::maxArray) throw Limit("JSON array limit");
                    a.ptr->items.push_back(read(depth+1,record?record->append():nullptr));
                    space();
                } while (take(','));
                if (!take(']')) syntax();
            }
            return a;
        }
        if (take('{')) {
            auto obj=c.make();
            space();
            if (!take('}')) {
                do {
                    space();
                    auto k=string();
                    space();
                    if (!take(':')) syntax();
                    c.define(obj,k,read(depth+1,record?record->append(&k):nullptr));
                    space();
                } while (take(','));
                if (!take('}')) syntax();
            }
            return obj;
        }
        const auto begin=i;
        take('-');
        if (!take('0')) digits();
        if (take('.')) digits();
        if (take('e')||take('E')) {
            if (!take('-')) take('+');
            digits();
        }
        return V(parseNumber(s.substr(begin,i-begin)));
    }
};

V revive(Context &c,const V &holder,const std::string &key,const V &fn,
         const std::string &input,const ParseRecord *record,size_t depth=0) {
    if (depth>128) throw Limit("JSON reviver nesting limit");
    V value=c.get({holder,V(key)});
    if (record&&!record->matches(value)) record=nullptr;
    if (value.ptr) {
        // An earlier reviver can replace a sibling with a proxied array.
        const bool array=isArray(value);
        auto keys=array?std::vector<std::string>{}:c.keys(value);
        const auto n=array?arrayLength(c,value):keys.size();
        for (size_t i=0;i<n;++i) {
            const auto name=array?std::to_string(i):keys[i];
            auto next=revive(c,value,name,fn,input,record?record->child(name,i):nullptr,depth+1);
            if (next.none()) c.erase({value,V(name)},false);
            else c.createDataProperty(value,name,std::move(next));
        }
    }
    auto context=c.make();
    if (record&&!value.ptr)
        context.ptr->store("source",V(input.substr(record->begin,record->end-record->begin)));
    return c.invoke(fn,holder,{V(key),value,context});
}

V jsonWrapperPrimitive(Context &c,const V &value) {
    if (value.kind(Kind::Box)) {
        const auto &boxed=value.unbox();
        switch (boxed.type) {
        case Tag::Number: return V(c.primitive(value,Hint::Number).num());
        case Tag::String: return V(c.textOf(value));
        case Tag::Boolean: case Tag::Integer: return boxed;
        default: break;
        }
    }
    return value;
}

struct Writer {
    Context &c;
    V replacer;
    bool customize,filtered=false;
    std::vector<std::string> filter;
    std::vector<const Object*> path;
    std::string out,gap;
    Writer(Context &context,bool callbacks,const V &fn={},const V &indent={}):
        c(context),replacer(fn),customize(callbacks) {
        if (isArray(fn)) {
            filtered=true;
            std::unordered_set<std::string> seen;
            const auto n=arrayLength(c,fn);
            for (size_t i=0;i<n;++i) {
                auto item=c.get({fn,V(std::to_string(i))});
                if (item.unbox().type!=Tag::String&&item.unbox().type!=Tag::Number) continue;
                auto key=c.textOf(item);
                if (seen.insert(key).second) filter.push_back(std::move(key));
            }
        }
        const auto spacing=jsonWrapperPrimitive(c,indent);
        if (spacing.type==Tag::Number) gap.assign(size_t(std::clamp(std::max(0.,spacing.number),0.,10.)),' ');
        else if (spacing.type==Tag::String) gap=utf8(utf16(spacing.text()).tempSubString(0,10));
    }
    void quote(const std::string &text) {
        constexpr char hex[]="0123456789abcdef";
        auto escape=[&](uint16_t ch) {
            out+="\\u";
            for (int i=12;i>=0;i-=4) out+=hex[(ch>>i)&15];
        };
        out+='"';
        for (size_t i=0;i<text.size();++i) {
            if (surrogateAt(text,i)) { escape(surrogateUnit(text,i)); i+=2; continue; }
            switch (text[i]) {
            case '\\': out+="\\\\"; break;
            case '"': out+="\\\""; break;
            case '\n': out+="\\n"; break;
            case '\r': out+="\\r"; break;
            case '\t': out+="\\t"; break;
            case '\f': out+="\\f"; break;
            case '\b': out+="\\b"; break;
            default:
                if (uint8_t(text[i])<32) escape(uint8_t(text[i]));
                else out+=text[i];
            }
        }
        out+='"';
        checkLength(out.size());
    }
    void indent() {
        if (gap.empty()) return;
        out+='\n';
        for (size_t i=0;i<path.size();++i) out+=gap;
        checkLength(out.size());
    }
    bool omitted(const V &value) const { return value.none()||callable(value)||value.type==Tag::Symbol; }
    V transform(const V &holder,const std::string &key,V x) {
        if (!customize) return x;
        if (x.ptr||x.type==Tag::Integer) {
            auto fn=c.get({x,V("toJSON")});
            if (callable(fn)) x=c.invoke(fn,x,{V(key)});
        }
        if (callable(replacer)) x=c.invoke(replacer,holder,{V(key),x});
        return jsonWrapperPrimitive(c,x);
    }
    void write(const V &x) {
        checkLength(out.size());
        if (x.type==Tag::Null||omitted(x)||(x.type==Tag::Number&&!std::isfinite(x.number))) out+="null";
        else if (x.type==Tag::String) quote(x.text());
        else if (customize&&x.kind(Kind::RawJSON)) {
            out+=x.ptr->own("rawJSON")->value.text();
            checkLength(out.size());
        }
        else if (x.type==Tag::Integer) fail("cannot stringify BigInt");
        else if (!x.ptr) out+=x.str();
        else {
            if (path.size()>=128||std::find(path.begin(),path.end(),x.ptr.get())!=path.end()) fail("invalid JSON graph");
            path.push_back(x.ptr.get());
            const bool list=isArray(x);
            out+=list?'[':'{';
            bool comma=false;
            auto own=list||filtered?std::vector<std::string>{}:c.keys(x);
            const auto &names=filtered?filter:own;
            const auto n=list?arrayLength(c,x):names.size();
            for (size_t i=0;i<n;++i) {
                const std::string key=list?std::to_string(i):names[i];
                auto item=transform(x,key,c.get({x,V(key)}));
                if (!list&&omitted(item)) continue;
                if (comma) out+=',';
                comma=true;
                indent();
                if (!list) { quote(key); out+=gap.empty()?":":": "; }
                write(item);
            }
            path.pop_back();
            if (comma) indent();
            out+=list?']':'}';
        }
    }
};
} // namespace

V Context::parse(const std::string &input) {
    checkLength(input.size());
    Reader reader{*this,input};
    auto value=reader.read();
    reader.space();
    if (reader.i!=input.size()) syntax();
    return value;
}
std::string Context::json(const V &value) {
    // Engine persistence has its own plain-data validation and never calls
    // application replacement hooks or toJSON methods.
    Writer writer(*this,false);
    writer.write(value);
    return std::move(writer.out);
}
V Context::jsonMethod(const std::string &name,const List &args) {
    auto value=arg(args,0), fn=arg(args,1);
    if (name=="JSON.isRawJSON") return V(value.kind(Kind::RawJSON));
    if (name=="JSON.rawJSON") {
        auto text=textOf(value);
        if (text.empty()||uint8_t(text.front())<=32||uint8_t(text.back())<=32||
            text.front()=='['||text.front()=='{') syntax();
        parse(text);
        auto fragment=make(Kind::RawJSON);
        auto &object=*fragment.ptr;
        object.prototype={};
        object.store("rawJSON",V(std::move(text)));
        object.properties.back().writable=object.properties.back().configurable=false;
        object.frozen=object.sealed=true;
        object.extensible=false;
        return fragment;
    }
    if (name=="JSON.parse") {
        auto text=textOf(value);
        if (!callable(fn)) return parse(text);
        checkLength(text.size());
        ParseRecord record;
        Reader reader{*this,text};
        auto parsed=reader.read(0,&record);
        reader.space();
        if (reader.i!=text.size()) syntax();
        auto holder=make();
        holder.ptr->store("",parsed);
        return revive(*this,holder,"",fn,text,&record);
    }
    Writer writer(*this,true,fn,arg(args,2));
    V holder;
    if (callable(fn)) { holder=make(); holder.ptr->store("",value); }
    auto item=writer.transform(holder,"",value);
    if (writer.omitted(item)) return {};
    writer.write(item);
    return V(std::move(writer.out));
}
} // namespace JudasCompiled
