#include "Values.h"
#include "Proxy.h"
#include <unicode/uchar.h>
#include "StandardLibrary.h"
#include "Text.h"
#include "RegexSets.h"
#include <algorithm>
#include <optional>
#include "RegexPattern.h"

namespace JudasCompiled {
using V=Value;
using Text=icu::UnicodeString;

namespace {
[[noreturn]] void invalid(const std::string &reason) {
    fail("invalid regular expression: "+reason,"SyntaxError");
}
void checkLength(const Text &text) {
    if (text.isBogus()||text.length()>(1<<24)) throw Limit("string size limit");
}
bool flag(const std::string &flags,char ch) { return flags.find(ch)!=std::string::npos; }
constexpr std::pair<const char *,char> flagNames[]={
    {"hasIndices",'d'},{"global",'g'},{"ignoreCase",'i'},{"multiline",'m'},
    {"dotAll",'s'},{"unicode",'u'},{"unicodeSets",'v'},{"sticky",'y'}};

// RegExp.prototype.flags is generic. Read the cached canonical ordering
// only when all eight property reads would invoke the original getters.
// Recheck on each use so an override between matches is observable.
bool standardFlagReaders(const Context &c,const V &receiver) {
    if (!receiver.kind(Kind::RegExp)||c.depth>=Context::maxDepth) return false;
    const auto &proto=receiver.ptr->prototype;
    if (!proto.kind(Kind::Plain)) return false;
    for (const auto &[name,ch]:flagNames) {
        if (receiver.ptr->own(name)) return false;
        auto *p=proto.ptr->own(name);
        if (!p||!p->accessor||!p->getter.kind(Kind::Function)) return false;
        std::string_view id=p->getter.ptr->builtin;
        if (id.substr(0,10)!="regex.get."||id.substr(10)!=name) return false;
    }
    return true;
}
std::string canonicalFlags(const std::string &flags) {
    std::string result;
    for (const auto &[prop,ch]:flagNames) if (flag(flags,ch)) result+=ch;
    if (flag(flags,'v')&&flag(flags,'u')) invalid("u and v flags are mutually exclusive");
    if (result.size()!=flags.size()) invalid("unknown or duplicate flags");
    return result;
}
std::string sourceOf(const std::string &pattern) {
    if (pattern.empty()) return "(?:)";
    Text input=utf16(pattern),out;
    bool inside=false,escaped=false;
    for (int32_t i=0;i<input.length();++i) {
        char16_t ch=input[i];
        if (!escaped&&ch=='[') inside=true;
        if (!escaped&&ch==']') inside=false;
        if (!escaped&&ch=='/'&&!inside) out.append(u'\\');
        if (ch=='\n'||ch=='\r'||ch==0x2028||ch==0x2029) {
            if (!escaped) out.append(u'\\');
            if (ch=='\n') out.append(u'n');
            else if (ch=='\r') out.append(u'r');
            else out.append(ch==0x2028?u"u2028":u"u2029");
        } else out.append(ch);
        escaped=!escaped&&ch=='\\';
    }
    return utf8(out);
}

// A replacement string follows its own grammar, independent of the pattern.
Text substitute(Context &c,const Text &replacement,const Text &s,int32_t from,int32_t to,
                const List &groups,const V &named) {
    Text result;
    for (int32_t i=0;i<replacement.length();++i) {
        auto ch=replacement.charAt(i);
        if (ch!='$'||i+1==replacement.length()) { result.append(ch); continue; }
        auto next=replacement.charAt(i+1);
        if (next=='$') result.append(u'$');
        else if (next=='&') result.append(utf16(groups[0].str()));
        else if (next==96) result.append(s,0,from);
        else if (next==39) result.append(s,to,s.length()-to);
        else if (next=='<'&&named.ptr&&replacement.indexOf(u'>',i+2)>=0) {
            const auto end=replacement.indexOf(u'>',i+2);
            auto key=utf8(replacement.tempSubStringBetween(i+2,end));
            auto property=c.get({named,V(key)});
            if (!property.none()) result.append(utf16(c.textOf(property)));
            i=end-1;
        } else if (next>='0'&&next<='9') {
            size_t index=next-'0';
            int second=replacement.charAt(i+2)-'0';
            // Only consume a second digit for a real capture. $01 can
            // select group one, while $00 must survive as literal text.
            if (second>=0&&second<=9&&(index||second)&&index*10+second<groups.size()) {
                index=index*10+second;
                ++i;
            }
            if (!index||index>=groups.size()) { result.append(ch); continue; }
            if (!groups[index].none()) result.append(utf16(groups[index].str()));
        } else { result.append(ch); continue; }
        ++i;
        checkLength(result);
    }
    return result;
}
int32_t advanceIndex(const Text &s,int32_t index,bool unicode) {
    const bool pair=unicode&&index+1<s.length()&&U16_IS_LEAD(s[index])&&U16_IS_TRAIL(s[index+1]);
    return index+(pair?2:1);
}
double cursor(Context &c,const V &re) {
    const double n=c.primitive(c.get({re,V("lastIndex")})).num();
    return std::min(9007199254740991.,std::max(0.,std::trunc(n)));
}
void setCursor(Context &c,const V &re,double n) { c.put({{re,V("lastIndex")},V(n)}); }
V namedGroups(Context &c,const RegexProgram *program,const List &list) {
    if (!program||program->names.empty()) return {};
    auto object=c.make();
    object.ptr->prototype={};
    for (const auto &entry:program->names) {
        if (size_t(entry.second)>=list.size()) throw Limit("inconsistent capture count");
        // Disjoint alternatives may give the same name to different
        // captures. Only the one that participated supplies its value.
        const auto &v=list[size_t(entry.second)];
        if (!v.none()||!object.ptr->own(entry.first)) object.ptr->store(entry.first,v);
    }
    return object;
}

bool unicodeMode(const std::string &flags) {
    return flag(flags,'u')||flag(flags,'v');
}

// Match the escaping conventions in the bundled reference, including
// Latin-1 and isolated surrogate code units. Work entirely in UTF-16.
V escapePattern(const V &value) {
    if (value.type!=Tag::String) fail("RegExp.escape expects a string");
    const auto s=utf16(value.text());
    Text result;
    auto hex=[&](char16_t ch,int digits) {
        result.append(digits==2?u"\\x":u"\\u");
        while (digits--) result.append(u"0123456789abcdef"[(ch>>(digits*4))&15]);
    };
    for (int32_t i=0;i<s.length();++i) {
        const auto ch=s[i];
        if (ch>=9&&ch<=13) result.append(u'\\').append(u"tnvfr"[ch-9]);
        else if (ch<33||(ch>=128&&ch<256)) hex(ch,2);
        else if (ch<128) {
            const bool alnum=(ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||(ch>='0'&&ch<='9');
            if ((!i&&alnum)||std::u16string_view(u",-=<>#&!%:;@~'`\"").find(ch)!=std::u16string_view::npos)
                hex(ch,2);
            else {
                if (!alnum&&ch!='_') result.append(u'\\');
                result.append(ch);
            }
        } else if (U16_IS_SURROGATE(ch)||u_isUWhiteSpace(ch)||ch==0xfeff) hex(ch,4);
        else result.append(ch);
        checkLength(result);
    }
    return V(utf8(result));
}

// A literal separator never produces capture groups. Search the input
// directly and preserve one budget step for each matched separator.
template<class Ch,class Slice>
V splitUnits(Context &c,std::basic_string_view<Ch> text,std::basic_string_view<Ch> separator,
             const V &source,uint32_t count,Slice slice) {
    List result;
    if (separator.empty()) {
        const auto length=std::min(text.size(),size_t(count));
        if (length>Context::maxArray) throw Limit("string result limit");
        result.reserve(length);
        for (size_t i=0;i<length;++i) result.push_back(slice(i,1));
    } else {
        size_t start=0;
        for (;;) {
            const auto next=text.find(separator,start);
            if (next==text.npos) {
                result.push_back(start?slice(start,text.size()-start):source);
                break;
            }
            c.step();
            result.push_back(slice(start,next-start));
            if (result.size()>=count) break;
            if (result.size()>=Context::maxArray) throw Limit("string result limit");
            start=next+separator.size();
        }
    }
    return c.array(std::move(result));
}
V splitString(Context &c,const V &self,const V &separator,const V &limit) {
    // Symbol.split dispatch has already happened. Coerce the receiver,
    // limit and separator in this order, including when the limit is zero.
    const auto source=self.type==Tag::String?self:V(c.textOf(self));
    const auto count=limit.none()?UINT32_MAX:uint32(c.primitive(limit).num());
    if (separator.none()) return count?c.array({source}):c.array({});
    const auto part=separator.type==Tag::String?separator:V(c.textOf(separator));
    if (!count) return c.array({});
    const auto &input=source.text(),&needle=part.text();
    // An ASCII separator cannot bisect a multibyte character. The
    // empty separator needs UTF-16 units unless the input is ASCII too.
    if (asciiOnly(needle)&&(!needle.empty()||asciiOnly(input))) {
        return splitUnits(c,std::string_view(input),std::string_view(needle),source,count,
            [&](size_t i,size_t n) {return V(input.substr(i,n));});
    }
    const auto s=utf16(input),p=utf16(needle);
    return splitUnits(c,codeUnits(s),codeUnits(p),source,count,
        [&](size_t i,size_t n) {return V(utf8(s.tempSubString(int32_t(i),int32_t(n))));});
}
V wellKnown(Context &c,const std::string &key) {
    // The well-known symbols are installed as immutable data properties.
    auto *field=c.builtin("Symbol").ptr->own(key);
    if (!field||field->value.type!=Tag::Symbol) throw Limit("missing well-known symbol");
    return field->value;
}
V execute(Context &c,const V &receiver,const V &input) {
    auto method=c.get({receiver,V("exec")});
    if (!callable(method)) return c.regexMethod("regex.exec",receiver,{input});
    auto result=c.invoke(method,receiver,{input});
    if (!result.ptr&&result.type!=Tag::Null) fail("exec must return an object or null");
    return result;
}
V patternSpecies(Context &c,const V &receiver) {
    auto ctor=c.get({receiver,V("constructor")});
    if (ctor.none()) return c.builtin("RegExp");
    if (!ctor.ptr) fail("invalid RegExp constructor");
    auto species=c.get({ctor,wellKnown(c,"species")});
    return species.empty()?c.builtin("RegExp"):species;
}
bool ordinaryMatcher(Context &c,const V &re,const std::string &flags) {
    if (!re.kind(Kind::RegExp)||re.ptr->builtin!=flags||re.ptr->own("exec")) return false;
    auto proto=c.builtin("RegExp").ptr->own("prototype")->value;
    if (!same(proto,re.ptr->prototype)) return false;
    auto method=proto.ptr->own("exec");
    return method&&!method->accessor&&same(method->value,c.builtin("regex.exec"));
}
void advanceEmpty(Context &c,const V &re,const Text &input,bool unicode) {
    double at=cursor(c,re);
    setCursor(c,re,at>=input.length()?at+1:advanceIndex(input,int32_t(at),unicode));
}

// Subclasses, custom exec methods and species constructors are observable.
// Split must execute the sticky matcher at each candidate position.
V splitByExec(Context &c,const V &re,const V &input,bool unicode,uint32_t count) {
    const auto s=utf16(input.text());
    const auto n=s.length();
    if (!n) return c.array(execute(c,re,input).ptr?List{}:List{input});
    List out;
    auto add=[&](V v) {
        if (out.size()==Context::maxArray) throw Limit("string result limit");
        out.push_back(std::move(v));
        return out.size()>=count;
    };
    int32_t start=0;
    for (int32_t i=0;i<n;) {
        c.step();
        setCursor(c,re,i);
        auto entry=execute(c,re,input);
        const auto end=entry.ptr?int32_t(std::min<double>(cursor(c,re),n)):start;
        if (end==start) { i=advanceIndex(s,i,unicode); continue; }
        if (add(V(utf8(s.tempSubStringBetween(start,i))))) return c.array(std::move(out));
        start=i=end;
        const auto size=arrayLength(c,entry);
        for (size_t j=1;j<size;++j)
            if (add(c.get({entry,V(double(j))}))) return c.array(std::move(out));
    }
    add(V(utf8(s.tempSubString(start))));
    return c.array(std::move(out));
}

// Collect results before calling a replacer. It can modify the pattern,
// recompile it or read lastIndex. None of those edits can change matches
// which the same replace operation has already collected.
V viaExec(Context &c,const V &re,const V &input,bool global,bool unicode,
          bool replace,const V &replacer,const Text &replacement) {
    const auto s=utf16(input.text());
    if (global) setCursor(c,re,0);
    List matches;
    for (;;) {
        c.step();
        auto entry=execute(c,re,input);
        if (!entry.ptr) break;
        if (matches.size()==Context::maxArray) throw Limit("regular expression result limit");
        if (!global) {
            if (!replace) return entry;
            matches.push_back(entry);
            break;
        }
        auto hit=c.textOf(c.get({entry,V("0")}));
        if (hit.empty()) advanceEmpty(c,re,s,unicode);
        matches.push_back(replace?entry:V(std::move(hit)));
    }
    if (!replace) return matches.empty()?nullValue:c.array(std::move(matches));
    Text result;
    int32_t previous=0;
    for (const auto &entry:matches) {
        c.step();
        const auto size=arrayLength(c,entry);
        auto hit=c.textOf(c.get({entry,V("0")}));
        const auto at=c.primitive(c.get({entry,V("index")})).num();
        const auto start=int32_t(std::min<double>(s.length(),std::max(0.,at)));
        const auto end=start+std::min(s.length()-start,utf16(hit).length());
        List groups{V(std::move(hit))};
        for (size_t i=1;i<size;++i) {
            auto value=c.get({entry,V(double(i))});
            groups.push_back(value.none()?value:V(c.textOf(value)));
        }
        auto named=c.get({entry,V("groups")});
        Text part;
        if (callable(replacer)) {
            groups.emplace_back(double(start));
            groups.push_back(input);
            if (!named.none()) groups.push_back(named);
            part=utf16(c.textOf(c.invoke(replacer,{},groups)));
        } else {
            if (!named.none()) named=c.box(named);
            part=substitute(c,replacement,s,start,end,groups,named);
        }
        if (start>=previous) {
            result.append(s,previous,start-previous);
            result.append(part);
            checkLength(result);
            previous=end;
        }
    }
    result.append(s,previous,s.length()-previous);
    checkLength(result);
    return V(utf8(result));
}
} // namespace

std::shared_ptr<const RegexProgram> Context::prepareRegex(const std::string &pattern,const std::string &flags) {
    const auto key=std::make_pair(pattern,flags);
    if (auto found=regexPrograms.find(key);found!=regexPrograms.end()) return found->second;
    auto program=compilePattern(pattern,flags);
    // Charge the expanded sets and instructions, not just source length.
    if (regexPrograms.size()<128&&cachedRegexUnits+program->units<=maxSetExpansion) {
        regexPrograms.emplace(key,program);
        cachedRegexUnits+=program->units;
    }
    return program;
}
void Context::installRegex() {
    auto ctor=builtin("RegExp"),proto=make();
    global.ptr->store("RegExp",ctor,false);
    ctor.ptr->store("prototype",proto,false);
    ctor.ptr->own("prototype")->writable=ctor.ptr->own("prototype")->configurable=false;
    proto.ptr->store("constructor",ctor,false);
    ctor.ptr->store("escape",builtin("regex.escape"),false);
    define(ctor,wellKnown(*this,"species").key(),builtin("collection.species"),'g',false);
    for (const char *name:{"match","matchAll","replace","search","split"})
        proto.ptr->store(wellKnown(*this,name).key(),builtin(std::string("regex.")+name),false);
    for (const char *name:{"exec","test","toString","compile"})
        proto.ptr->store(name,builtin(std::string("regex.")+name),false);
    for (const char *name:{"source","flags","global","hasIndices","dotAll","ignoreCase","multiline","sticky","unicode","unicodeSets"})
        define(proto,name,builtin(std::string("regex.get.")+name),'g',false);
}
V Context::regex(const std::string &pattern,const std::string &flags) {
    auto out=make(Kind::RegExp);
    out.ptr->prototype=builtin("RegExp").ptr->own("prototype")->value;
    out.ptr->name=pattern;
    out.ptr->builtin=canonicalFlags(flags);
    prepareRegex(pattern,out.ptr->builtin);
    out.ptr->store("lastIndex",V(0.),false);
    out.ptr->own("lastIndex")->configurable=false;
    return out;
}

bool isRegex(Context &c,const V &x) {
    if (!x.ptr) return false;
    const auto match=c.get({x,wellKnown(c,"match")});
    return match.none()?x.kind(Kind::RegExp):match.truth();
}

bool Context::nextMatch(const V &iterator,V &value) {
    const auto re=iterator.ptr->backing;
    const auto input=iterator.ptr->items[0];
    value=execute(*this,re,input);
    if (!value.ptr) { iterator.ptr->backing={}; value={}; return false; }
    if (!iterator.ptr->items[1].truth()) iterator.ptr->backing={};
    else if (textOf(get({value,V("0")})).empty())
        advanceEmpty(*this,re,utf16(input.text()),iterator.ptr->items[2].truth());
    return true;
}

V Context::regexMethod(const std::string &name,const V &self,const List &args) {
    const V first=arg(args,0),second=arg(args,1);
    if (name=="regex.escape") return escapePattern(first);
    if (name=="RegExp"||name=="regex.compile") {
        const bool compile=name=="regex.compile";
        if (compile&&!self.kind(Kind::RegExp)) fail("invalid regular expression receiver");
        const bool copy=first.kind(Kind::RegExp),like=!compile&&isRegex(*this,first);
        if (like&&second.none()&&newTarget().none()&&same(get({first,V("constructor")}),builtin("RegExp")))
            return first;
        if (compile&&copy&&!second.none()) fail("flags must be undefined");
        auto source=like&&!copy?get({first,V("source")}):first;
        auto flags=like&&!copy&&second.none()?get({first,V("flags")}):second;
        auto pattern=copy?first.ptr->name:source.none()?"":textOf(source);
        auto options=flags.none()?(copy?first.ptr->builtin:""):textOf(flags);
        if (compile) {
            options=canonicalFlags(options);
            prepareRegex(pattern,options);
            self.ptr->name=std::move(pattern);
            self.ptr->builtin=std::move(options);
            setCursor(*this,self,0);
            return self;
        }
        auto result=regex(pattern,options);
        if (!newTarget().none()&&self.ptr) result.ptr->prototype=self.ptr->prototype;
        return result;
    }
    if (name=="regex.toString") {
        if (!self.ptr) fail("invalid regular expression receiver");
        const auto pattern=textOf(get({self,V("source")}));
        return V("/"+pattern+"/"+textOf(get({self,V("flags")})));
    }
    if (name.rfind("regex.get.",0)==0) {
        if (!self.ptr) fail("invalid regular expression receiver");
        const auto key=name.substr(10);
        if (key=="flags") {
            if (standardFlagReaders(*this,self)) {
                for (size_t i=0;i<std::size(flagNames);++i) step();
                return V(self.ptr->builtin);
            }
            std::string result;
            for (const auto &[prop,ch]:flagNames) if (get({self,V(prop)}).truth()) result+=ch;
            return V(std::move(result));
        }
        if (!self.kind(Kind::RegExp)) {
            if (same(self,builtin("RegExp").ptr->own("prototype")->value))
                return key=="source"?V("(?:)"):V{};
            fail("invalid regular expression receiver");
        }
        if (key=="source") return V(sourceOf(self.ptr->name));
        for (const auto &[prop,ch]:flagNames) if (key==prop) return V(flag(self.ptr->builtin,ch));
        fail("invalid regular expression property");
    }
    const bool literal=name.rfind("string.",0)==0;
    if (literal) {
        if (self.empty()) fail("invalid string receiver");
        const std::string operation=name=="string.replaceAll"?"replace":name.substr(7);
        // The migration runtime consults protocol methods only on objects.
        // matchAll obtains its method before validating flags, replaceAll after.
        if (first.ptr) {
            auto method=name=="string.matchAll"?get({first,wellKnown(*this,operation)}):V{};
            if ((name=="string.replaceAll"||name=="string.matchAll")&&isRegex(*this,first)) {
                const auto flags=get({first,V("flags")});
                if (flags.empty()||!flag(textOf(flags),'g')) fail("expected a global pattern");
            }
            if (name!="string.matchAll") method=get({first,wellKnown(*this,operation)});
            if (!method.empty())
                return invoke(method,first,operation=="split"||operation=="replace"?List{self,second}:List{self});
        }
        if (operation=="split") return splitString(*this,self,first,second);
        if (operation!="replace") {
            auto text=V(textOf(self));
            auto re=create({{builtin("RegExp"),{}},{first,operation=="matchAll"?V("g"):V{}}});
            return invoke(get({re,wellKnown(*this,operation)}),re,{text});
        }
    } else if (!self.ptr) fail("invalid regular expression receiver");
    const bool exec=name=="regex.exec",split=name=="regex.split";
    const bool replace=name=="regex.replace"||name=="string.replace"||name=="string.replaceAll";
    const bool matchAll=name=="regex.matchAll";
    if (exec&&!self.kind(Kind::RegExp)) fail("invalid regular expression receiver");
    const auto input=textOf(literal?self:first);
    if (name=="regex.test") return V(bool(execute(*this,self,V(input)).ptr));
    if (name=="regex.search") {
        auto previous=get({self,V("lastIndex")});
        if (!sameValue(previous,V(0.))) setCursor(*this,self,0);
        auto result=execute(*this,self,V(input));
        if (!sameValue(get({self,V("lastIndex")}),previous)) put({{self,V("lastIndex")},previous});
        return result.ptr?get({result,V("index")}):V(-1.);
    }
    V re=literal?first:self;
    if (literal&&!first.none()) re=V(textOf(first));
    const auto replacement=replace&&!callable(second)?utf16(textOf(second)):Text{};
    const V ctor=!literal&&(split||matchAll)?patternSpecies(*this,re):V{};
    // RegExpBuiltinExec converts lastIndex even for plain patterns. A
    // conversion hook can recompile the pattern before we read its flags.
    const double execIndex=exec?cursor(*this,re):0.;
    auto flags=literal?std::string{}:exec?re.ptr->builtin:textOf(get({re,V("flags")}));
    const bool global=flag(flags,'g'),unicode=unicodeMode(flags),sticky=flag(flags,'y');
    if (matchAll) {
        auto clone=create({{ctor,{}},{re,V(flags)}});
        setCursor(*this,clone,cursor(*this,re));
        auto it=make(Kind::Iterator);
        it.ptr->prototype=cursorPrototype(*this,"RegExp String Iterator");
        it.ptr->builtin="cursor.RegExp String Iterator.next";
        it.ptr->name="match-all";
        it.ptr->backing=clone;
        it.ptr->items={V(input),V(global),V(unicode)};
        return it;
    }
    if (split) {
        if (!sticky) flags+='y';
        re=create({{ctor,{}},{re,V(flags)}});
    }
    const Text s=utf16(input);
    const auto n=s.length();
    const auto count=split&&!second.none()?uint32(primitive(second).num()):UINT32_MAX;
    if (split&&!count) return array({});
    // Preserve the outer string operation's flags when exec can run user
    // code during ToLength. Global operations first overwrite lastIndex.
    if (!literal&&!exec&&(!ordinaryMatcher(*this,re,flags)||(replace&&callable(second))||
        (!split&&!global&&re.ptr->own("lastIndex")->value.type!=Tag::Number))) {
        if (split) return splitByExec(*this,re,V(input),unicode,count);
        return viaExec(*this,re,V(input),global,unicode,replace,second,replacement);
    }
    const bool all=split||(!exec&&(global||name=="string.replaceAll"));
    std::shared_ptr<const RegexProgram> program;
    std::optional<RegexMatcher> matcher;
    Text needle;
    if (literal) needle=utf16(textOf(re));
    else {
        program=prepareRegex(re.ptr->name,flags);
        matcher.emplace(*program,s);
    }
    // A global string operation starts at zero. A sticky non-global operation
    // and exec honor lastIndex. Split uses its own matcher.
    const bool update=(global||sticky)&&!split;
    const bool anchored=sticky&&!split;
    if (global&&update&&!exec) setCursor(*this,re,0);
    const auto from=update?(exec?execIndex:cursor(*this,re)):0.;
    RegexSpan whole;
    auto find=[&](int32_t i) {
        if (literal) {
            const auto start=codeUnits(s).find(codeUnits(needle),size_t(i));
            if (start==std::u16string_view::npos) return false;
            whole={int32_t(start),int32_t(start)+needle.length()};
        } else {
            if (!matcher->find(i,anchored)) return false;
            whole=matcher->capture(0);
        }
        return true;
    };
    bool found=from<=n&&find(int32_t(from));
    if (update&&!all) setCursor(*this,re,found?whole.end:0);
    if (split&&n==0) return found?array({}):array({V(input)});
    Text result;
    List out;
    int32_t previous=0;
    const bool indices=!all&&!replace&&flag(flags,'d');
    while (found) {
        step();
        const auto start=whole.start,end=whole.end;
        List groups,spans;
        const int captures=program?program->captures:0;
        for (int i=0;i<=captures;++i) {
            auto [a,b]=i?matcher->capture(i):whole;
            groups.push_back(a<0?V{}:V(utf8(s.tempSubStringBetween(a,b))));
            if (indices) spans.push_back(a<0?V{}:array({V(double(a)),V(double(b))}));
        }
        if (split) {
            if (end!=previous&&!(start==end&&end==n)) {
                out.emplace_back(utf8(s.tempSubStringBetween(previous,start)));
                for (size_t i=1;i<groups.size()&&out.size()<count;++i) out.push_back(groups[i]);
                previous=end;
                if (out.size()>=count) return array(std::move(out));
            }
        } else if (replace) {
            auto named=namedGroups(*this,program.get(),groups);
            result.append(s,previous,start-previous);
            if (callable(second)) {
                groups.emplace_back(double(start));
                groups.emplace_back(input);
                if (named.ptr) groups.push_back(named);
                result.append(utf16(textOf(invoke(second,{},groups))));
            } else result.append(substitute(*this,replacement,s,start,end,groups,named));
            checkLength(result);
            previous=end;
        } else if (!all) {
            auto named=namedGroups(*this,program.get(),groups);
            auto values=array(std::move(groups));
            values.ptr->store("index",V(double(start)));
            values.ptr->store("input",V(input));
            values.ptr->store("groups",named);
            if (indices) {
                auto positions=namedGroups(*this,program.get(),spans);
                auto list=array(std::move(spans));
                list.ptr->store("groups",positions);
                values.ptr->store("indices",list);
            }
            return values;
        } else out.push_back(groups.front());
        if (out.size()>=maxArray) throw Limit("string result limit");
        if (!all) break;
        const auto next=end==start?advanceIndex(s,end,unicode):end;
        if (next>n) break;
        found=find(next);
    }
    if (split) out.emplace_back(utf8(s.tempSubString(previous)));
    if (replace) {
        result.append(s,previous,n-previous);
        checkLength(result);
        return V(utf8(result));
    }
    return out.empty()?nullValue:array(std::move(out));
}
} // namespace JudasCompiled
