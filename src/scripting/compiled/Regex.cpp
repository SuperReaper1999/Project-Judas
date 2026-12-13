#include "Values.h"
#include "StandardLibrary.h"
#include "Text.h"
#include <algorithm>
#include <cctype>
#include <unicode/regex.h>

namespace JudasCompiled {
using V=Value;
using Text=icu::UnicodeString;
struct RegexProgram {
    std::unique_ptr<icu::RegexPattern> pattern;
    std::vector<std::pair<std::string,int32_t>> names;
};

namespace {
[[noreturn]] void invalid(const std::string &reason) {
    fail("invalid regular expression: "+reason,"SyntaxError");
}
void verify(UErrorCode status) {
    if (U_SUCCESS(status)) return;
    if (status==U_REGEX_TIME_OUT||status==U_REGEX_STACK_OVERFLOW) throw Limit("regular expression limit");
    invalid(u_errorName(status));
}
void checkLength(const Text &text) {
    if (text.isBogus()||text.length()>(1<<24)) throw Limit("string size limit");
}
bool flag(const std::string &flags,char ch) { return flags.find(ch)!=std::string::npos; }
std::string canonicalFlags(const std::string &flags) {
    std::string result;
    for (char ch:std::string_view("dgimsuy")) if (flag(flags,ch)) result+=ch;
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

// ICU always advances by code point. Without /u each surrogate must instead
// be a separate matchable unit. Map every surrogate to a distinct scalar in
// plane 15. No original supplementary code point remains to collide with it.
UChar32 unit(char16_t c) {
    return U16_IS_SURROGATE(c)?UChar32(0xf0000+(c-0xd800)):UChar32(c);
}
struct Subject {
    const Text &original;
    Text expanded;
    std::vector<int32_t> offsets;
    Subject(const Text &s,bool unicode):original(s) {
        if (unicode) return;
        int32_t first=0;
        while (first<s.length()&&!U16_IS_SURROGATE(s[first])) ++first;
        if (first==s.length()) return;
        offsets.reserve(size_t(s.length())+1);
        for (int32_t i=0;i<s.length();++i) {
            offsets.push_back(expanded.length());
            expanded.append(unit(s[i]));
        }
        offsets.push_back(expanded.length());
        if (expanded.isBogus()) throw Limit("regular expression subject");
    }
    const Text &text() const { return offsets.empty()?original:expanded; }
    int32_t offset(int32_t index) const { return offsets.empty()?index:offsets.at(size_t(index)); }
    int32_t index(int32_t offset) const {
        if (offset<0||offsets.empty()) return offset;
        return int32_t(std::lower_bound(offsets.begin(),offsets.end(),offset)-offsets.begin());
    }
};

std::string groupId(int32_t number) { return "g"+std::to_string(number); }
void appendEscape(std::string &out,char next,bool inside) {
    const bool inverted=next=='D'||next=='W'||next=='S';
    if (!inside||inverted) out+=inverted?"[^":"[";
    if (next=='d'||next=='D') out+="0-9";
    else if (next=='w'||next=='W') out+="a-zA-Z0-9_";
    else out+="\\u0009-\\u000d\\u0020\\u00a0\\u1680\\u2000-\\u200a\\u2028\\u2029\\u202f\\u205f\\u3000\\ufeff";
    if (!inside||inverted) out+=']';
}
int hexValue(char c) {
    if (c>='0'&&c<='9') return c-'0';
    if (c>='a'&&c<='f') return c-'a'+10;
    if (c>='A'&&c<='F') return c-'A'+10;
    return -1;
}
Text patternFor(RegexProgram &program,const std::string &source,const std::string &flags) {
    const bool unicode=flag(flags,'u');
    std::string out;
    bool inside=false;
    int32_t group=0;
    auto named=[&](const std::string &name) {
        for (const auto &entry:program.names) if (entry.first==name) return entry.second;
        return int32_t(0);
    };
    for (size_t i=0;i<source.size();++i) {
        const char ch=source[i];
        if (ch=='\\') {
            if (++i==source.size()) invalid("trailing backslash");
            const char next=source[i];
            if (std::string_view("DdWwSs").find(next)!=std::string_view::npos) {
                appendEscape(out,next,inside);
            } else if (!inside&&next=='k'&&source.compare(i+1,1,"<")==0) {
                size_t end=source.find('>',i+2);
                if (end==std::string::npos) invalid("unclosed group reference");
                auto id=named(source.substr(i+2,end-i-2));
                if (!id) invalid("unknown or forward group reference");
                out+="\\k<"+groupId(id)+">";
                i=end;
            } else if (next=='u'&&unicode&&source.compare(i+1,1,"{")==0) {
                // ICU spells JavaScript's braced code point escape with x.
                out+="\\x";
            } else if (next=='u'&&!unicode&&i+4<source.size()&&hexValue(source[i+1])>=0) {
                int32_t code=0;
                for (unsigned j=0;j<4;++j) {
                    int digit=hexValue(source[i+1+j]);
                    if (digit<0) invalid("malformed Unicode escape");
                    code=code*16+digit;
                }
                if (U16_IS_SURROGATE(code)) out+=utf8(icu::UnicodeString(char16_t(code)));
                else out+=source.substr(i-1,6);
                i+=4;
            } else {
                if (std::string_view("AGKQRXZEz").find(next)!=std::string_view::npos)
                    invalid("unsupported escape");
                out+='\\';
                out+=next;
            }
            continue;
        }
        if (!inside&&ch=='(') {
            if (source.compare(i,3,"(?<")==0 && source.compare(i,4,"(?<=")!=0 && source.compare(i,4,"(?<!")!=0) {
                size_t end=source.find('>',i+3);
                if (end==std::string::npos) invalid("unclosed group name");
                auto name=source.substr(i+3,end-i-3);
                if (name.empty()||named(name)||std::isdigit(uint8_t(name[0]))) invalid("bad group name");
                for (unsigned char c:name) if (c<128&&!std::isalnum(c)&&c!='_'&&c!='$') invalid("bad group name");
                program.names.emplace_back(name,++group);
                out+="(?<"+groupId(group)+">";
                i=end;
                continue;
            }
            if (source.compare(i,2,"(?")!=0) ++group;
            else if (i+2>=source.size()||std::string_view(":=!<").find(source[i+2])==std::string_view::npos)
                invalid("unsupported group");
        }
        if (!inside&&ch=='$'&&!flag(flags,'m')) { out+="\\z"; continue; }
        if (!inside&&ch=='.'&&!flag(flags,'s')) { out+="[^\\r\\n\\u2028\\u2029]"; continue; }
        if (ch=='['&&!inside) {
            if (source.compare(i,3,"[^]")==0) {out+="[\\s\\S]"; i+=2; continue;}
            if (source.compare(i,2,"[]")==0) {out+="(?!)"; ++i; continue;}
            inside=true;
        } else if (ch==']') inside=false;
        out+=ch;
    }
    auto pattern=utf16(out);
    if (unicode) return pattern;
    Text result;
    for (int32_t i=0;i<pattern.length();++i) result.append(unit(pattern[i]));
    return result;
}

// Handle the script replacement grammar independently from ICU's escapes.
Text substitute(const Text &replacement,const Text &s,int32_t from,int32_t to,
                const List &groups,const V &named) {
    Text result;
    for (int32_t i=0;i<replacement.length();++i) {
        auto ch=replacement.charAt(i);
        if (ch!='$'||i+1==replacement.length()) { result.append(ch); continue; }
        auto next=replacement.charAt(i+1);
        if (next=='$') result.append(u'$');
        else if (next=='&') result.append(s,from,to-from);
        else if (next==96) result.append(s,0,from);
        else if (next==39) result.append(s,to,s.length()-to);
        else if (next=='<'&&named.ptr&&replacement.indexOf(u'>',i+2)>=0) {
            const auto end=replacement.indexOf(u'>',i+2);
            auto key=utf8(replacement.tempSubStringBetween(i+2,end));
            auto *property=named.ptr->own(key);
            if (property&&!property->value.none()) result.append(utf16(property->value.str()));
            i=end-1;
        } else if (next>='0'&&next<='9') {
            size_t index=next-'0';
            int second=replacement.charAt(i+2)-'0';
            if (second>=0&&second<=9&&index*10+second<groups.size()) {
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
    return std::max(0.,std::trunc(n));
}
void setCursor(Context &c,const V &re,double n) { c.put({{re,V("lastIndex")},V(n)}); }
V namedGroups(Context &c,const RegexProgram *program,const List &list) {
    if (!program||program->names.empty()) return {};
    auto object=c.make();
    object.ptr->prototype={};
    for (const auto &entry:program->names) {
        if (size_t(entry.second)>=list.size()) throw Limit("inconsistent capture count");
        object.ptr->store(entry.first,list[size_t(entry.second)]);
    }
    return object;
}
} // namespace

std::shared_ptr<const RegexProgram> Context::prepareRegex(const std::string &pattern,const std::string &flags) {
    if (pattern.size()>8192) invalid("pattern length exceeds 2048");
    const auto key=std::make_pair(pattern,flags);
    if (auto found=regexPrograms.find(key);found!=regexPrograms.end()) return found->second;
    if (pattern.size()>2048&&utf16(pattern).length()>2048) invalid("pattern length exceeds 2048");
    uint32_t options=0;
    if (flag(flags,'i')) options|=UREGEX_CASE_INSENSITIVE;
    if (flag(flags,'m')) options|=UREGEX_MULTILINE;
    if (flag(flags,'s')) options|=UREGEX_DOTALL;
    auto program=std::make_shared<RegexProgram>();
    const auto translated=pattern.empty()?utf16("(?:)"):patternFor(*program,pattern,flags);
    UErrorCode status=U_ZERO_ERROR;
    program->pattern.reset(icu::RegexPattern::compile(translated,options,status));
    verify(status);
    if (!program->pattern) throw Limit("regular expression allocation");
    if (regexPrograms.size()<128) regexPrograms.emplace(key,program);
    return program;
}
void Context::installRegex() {
    auto ctor=builtin("RegExp"),proto=make();
    global.ptr->store("RegExp",ctor,false);
    ctor.ptr->store("prototype",proto,false);
    ctor.ptr->own("prototype")->writable=ctor.ptr->own("prototype")->configurable=false;
    proto.ptr->store("constructor",ctor,false);
    for (const char *name:{"exec","test","toString"})
        proto.ptr->store(name,builtin(std::string("regex.")+name),false);
    for (const char *name:{"source","flags","global","hasIndices","dotAll","ignoreCase","multiline","sticky","unicode"})
        define(proto,name,builtin(std::string("regex.get.")+name),'g',false);
}
V Context::regex(const std::string &pattern,const std::string &flags) {
    auto out=make(Kind::RegExp);
    out.ptr->prototype=globalValue("RegExp").ptr->own("prototype")->value;
    out.ptr->name=pattern;
    out.ptr->builtin=canonicalFlags(flags);
    prepareRegex(pattern,out.ptr->builtin);
    out.ptr->store("lastIndex",V(0.),false);
    out.ptr->own("lastIndex")->configurable=false;
    return out;
}

bool Context::nextMatch(const V &iterator,V &value) {
    auto &re=iterator.ptr->backing;
    const auto &input=iterator.ptr->items[0];
    value=regexMethod("regex.exec",re,{input});
    if (value.type==Tag::Null) { re={}; value={}; return false; }
    if (value.ptr->items[0].text.empty()) {
        const auto index=int32_t(cursor(*this,re));
        setCursor(*this,re,advanceIndex(utf16(input.text),index,flag(re.ptr->builtin,'u')));
    }
    return true;
}

V Context::regexMethod(const std::string &name,const V &self,const List &args) {
    const V first=arg(args,0),second=arg(args,1);
    if (name=="RegExp") {
        const bool copy=first.kind(Kind::RegExp);
        if (copy&&second.none()&&newTarget().none()&&same(get({first,V("constructor")}),globalValue("RegExp")))
            return first;
        const auto source=copy?first.ptr->name:first.none()?"":textOf(first);
        const auto flags=second.none()?(copy?first.ptr->builtin:""):textOf(second);
        auto result=regex(source,flags);
        if (!newTarget().none()&&self.ptr) result.ptr->prototype=self.ptr->prototype;
        return result;
    }
    if (name=="regex.toString") {
        if (!self.ptr) fail("invalid regular expression receiver");
        const auto pattern=textOf(get({self,V("source")}));
        return V("/"+pattern+"/"+textOf(get({self,V("flags")})));
    }
    if (name.rfind("regex.get.",0)==0) {
        const auto key=name.substr(10);
        if (!self.kind(Kind::RegExp)) {
            if (same(self,globalValue("RegExp").ptr->own("prototype")->value))
                return key=="source"?V("(?:)"):key=="flags"?V(""):V{};
            fail("invalid regular expression receiver");
        }
        const auto &flags=self.ptr->builtin;
        if (key=="source") return V(sourceOf(self.ptr->name));
        if (key=="flags") return V(flags);
        return V(flag(flags,key=="hasIndices"?'d':key=="global"?'g':key=="ignoreCase"?'i':
                          key=="multiline"?'m':key=="dotAll"?'s':key=="unicode"?'u':'y'));
    }
    const bool exec=name=="regex.exec"||name=="regex.test";
    const bool replace=name=="string.replace"||name=="string.replaceAll";
    const bool search=name=="string.search",split=name=="string.split";
    const bool matchAll=name=="string.matchAll";
    if (exec&&!self.kind(Kind::RegExp)) fail("invalid regular expression receiver");
    if (!exec&&self.empty()) fail("invalid string receiver");
    const auto input=textOf(exec?first:self);
    V re=exec?self:first;
    if (!re.kind(Kind::RegExp)&&(search||name=="string.match"||matchAll))
        re=regex(first.none()?"":textOf(first),matchAll?"g":"");
    const bool literal=!re.kind(Kind::RegExp);
    const auto flags=literal?"":re.ptr->builtin;
    const bool global=flag(flags,'g'),unicode=flag(flags,'u'),sticky=flag(flags,'y');
    if ((name=="string.replaceAll"||matchAll)&&!literal&&!global) fail("expected a global pattern");
    if (matchAll) {
        auto clone=regex(re.ptr->name,flags);
        setCursor(*this,clone,cursor(*this,re));
        auto it=make(Kind::Iterator);
        it.ptr->prototype=cursorPrototype(*this,"RegExp String Iterator");
        it.ptr->builtin=it.ptr->prototype.ptr->own("next")->value.ptr->builtin;
        it.ptr->name="match-all";
        it.ptr->backing=clone;
        it.ptr->items.emplace_back(input);
        return it;
    }
    const Text s=utf16(input);
    const auto n=s.length();
    const auto count=split&&!second.none()?uint32(primitive(second).num()):UINT32_MAX;
    if (split&&!count) return array({});
    if (split&&first.none()) return array({V(input)});
    if (split&&first.type==Tag::String&&first.text.empty()) {
        const auto length=std::min(count,uint32_t(n));
        if (length>maxArray) throw Limit("string result limit");
        List parts;
        parts.reserve(length);
        for (uint32_t i=0;i<length;++i) parts.emplace_back(utf8(s.tempSubString(int32_t(i),1)));
        return array(std::move(parts));
    }

    const bool all=split||(!exec&&!search&&(global||name=="string.replaceAll"));
    Subject subject(s,unicode);
    UErrorCode status=U_ZERO_ERROR;
    std::shared_ptr<const RegexProgram> program;
    std::unique_ptr<icu::RegexMatcher> matcher;
    if (literal) {
        const Text needle=utf16(textOf(re));
        Subject pattern(needle,false);
        auto patternText=pattern.text();
        uint32_t options=UREGEX_LITERAL;
        if (patternText.isEmpty()) { options=0; patternText=utf16("(?:)"); }
        matcher=std::make_unique<icu::RegexMatcher>(patternText,subject.text(),options,status);
    } else {
        program=prepareRegex(re.ptr->name,flags);
        matcher.reset(program->pattern->matcher(subject.text(),status));
    }
    verify(status);
    if (!matcher) throw Limit("regular expression matcher allocation");
    auto &match=*matcher;
    match.setTimeLimit(250,status);
    match.setStackLimit(1<<20,status);
    verify(status);
    const auto replacement=replace&&!callable(second)?utf16(textOf(second)):Text{};
    // A global string operation starts at zero. A sticky non-global operation
    // and exec/test honor lastIndex. Search and split leave the caller's
    // cursor untouched. An anchored match cannot skip intervening text.
    const bool update=(global||sticky)&&!split&&!search;
    const bool anchored=sticky&&!split;
    if (global&&update&&!exec) setCursor(*this,re,0);
    const auto from=update?cursor(*this,re):0.;
    auto find=[&](int32_t i) {
        const auto at=subject.offset(i);
        const bool found=anchored?match.lookingAt(at,status):match.find(at,status);
        verify(status);
        return found;
    };
    bool found=from<=n&&find(int32_t(from));
    if (update&&!all) setCursor(*this,re,found?subject.index(match.end(status)):0);
    if (name=="regex.test") return V(found);
    if (search) return V(found?double(subject.index(match.start(status))):-1.);
    if (split&&n==0) return found?array({}):array({V(input)});
    Text result;
    List out;
    int32_t previous=0;
    const bool indices=!all&&!replace&&flag(flags,'d');
    while (found) {
        step();
        const auto start=subject.index(match.start(status)),end=subject.index(match.end(status));
        List groups,spans;
        for (int32_t i=0;i<=match.groupCount();++i) {
            auto a=subject.index(match.start(i,status)),b=subject.index(match.end(i,status));
            groups.push_back(a<0?V{}:V(utf8(s.tempSubStringBetween(a,b))));
            if (indices) spans.push_back(a<0?V{}:array({V(double(a)),V(double(b))}));
        }
        verify(status);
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
            } else result.append(substitute(replacement,s,start,end,groups,named));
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
