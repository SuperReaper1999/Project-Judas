#include "Values.h"
#include "Proxy.h"
#include <unicode/uchar.h>
#include "StandardLibrary.h"
#include "Text.h"
#include "RegexSets.h"
#include <algorithm>
#include <cctype>
#include <unicode/regex.h>

namespace JudasCompiled {
using V=Value;
using Text=icu::UnicodeString;
struct RegexProgram {
    std::unique_ptr<icu::RegexPattern> pattern;
    int32_t subjectBound=0;
    size_t units=0;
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
// ICU requires a finite maximum lookbehind width. A capture-free
// assertion cannot distinguish additional repetitions beyond the number
// of input units. Even a nullable operand has no observable empty trips.
// Retain the authored minimum and preserve a following lazy suffix.
bool boundRepeat(const std::string &source,size_t &i,int32_t bound,std::string &out) {
    int32_t min=0;
    if (source[i]=='+') min=1;
    else if (source[i]=='{') {
        size_t j=i+1;
        while (j<source.size()&&source[j]>='0'&&source[j]<='9') {
            if (min>0xffffff/10) invalid("repetition outside matcher limits");
            min=min*10+(source[j++]-'0');
        }
        if (j==i+1||source.compare(j,2,",}")!=0) return false;
        i=j+1;
    } else if (source[i]!='*') return false;
    out+="{"+std::to_string(min)+","+std::to_string(std::max(min,bound))+"}";
    return true;
}

Text patternFor(RegexProgram &program,const std::string &source,const std::string &flags,int32_t bound) {
    const bool sets=flag(flags,'v'),unicode=sets||flag(flags,'u');
    unsigned levels=0;
    std::string out;
    bool inside=false;
    int32_t group=0;
    std::vector<std::string> forward;
    struct Group {
        bool reverse,behind;
        int32_t captures;
        unsigned repeats;
    };
    std::vector<Group> stack;
    unsigned repeats=0;
    auto named=[&](const std::string &name) {
        for (const auto &entry:program.names) if (entry.first==name) return entry.second;
        return int32_t(0);
    };
    for (size_t i=0;i<source.size();++i) {
        const char ch=source[i];
        if (sets&&(ch=='['||(ch=='\\'&&i+1<source.size()&&(source[i+1]=='p'||source[i+1]=='P')))) {
            out+=unicodeSetPattern(source,i,flag(flags,'i'));
            if (out.size()>maxSetExpansion) throw Limit("Unicode set expansion limit");
            continue;
        }
        if (ch=='\\') {
            if (++i==source.size()) invalid("trailing backslash");
            const char next=source[i];
            if (sets&&next=='q') invalid("string disjunction requires a Unicode set");
            if (std::string_view("DdWwSs").find(next)!=std::string_view::npos) {
                appendEscape(out,next,inside);
            } else if (!inside&&next=='k'&&source.compare(i+1,1,"<")==0) {
                size_t end=source.find('>',i+2);
                if (end==std::string::npos) invalid("unclosed group reference");
                auto name=source.substr(i+2,end-i-2);
                if (auto id=named(name)) out+="\\k<"+groupId(id)+">";
                else {
                    // Before the capture has run, a forward reference
                    // matches an empty string. Keep a group for quantifiers.
                    if (!stack.empty()&&stack.back().reverse) invalid("forward reference in lookbehind");
                    forward.push_back(name);
                    out+="(?:)";
                }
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
        if (!inside&&!stack.empty()&&stack.back().reverse&&boundRepeat(source,i,bound,out)) {
            program.subjectBound=bound;
            ++repeats;
            continue;
        }
        if (!inside&&ch==')'&&!stack.empty()) {
            auto open=stack.back();
            stack.pop_back();
            // The bundled engine evaluates captures in reverse order here.
            // A forward ICU capture could select a different substring.
            if (open.behind&&open.repeats!=repeats&&open.captures!=group)
                invalid("captures in unbounded lookbehind");
        }
        if (!inside&&ch=='(') {
            const bool behind=source.compare(i,4,"(?<=")==0||source.compare(i,4,"(?<!")==0;
            const bool ahead=source.compare(i,3,"(?=")==0||source.compare(i,3,"(?!")==0;
            stack.push_back({behind||(!ahead&&!stack.empty()&&stack.back().reverse),behind,group,repeats});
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
            ++levels;
            inside=true;
        } else if (ch==']'&&inside) inside=--levels!=0;
        else if (inside&&(ch=='['||ch=='&')) out+='\\';
        out+=ch;
    }
    for (const auto &name:forward) if (!named(name)) invalid("unknown group reference");
    if (out.size()>maxSetExpansion) throw Limit("Unicode set expansion limit");
    auto pattern=utf16(out);
    if (unicode) return pattern;
    Text result;
    for (int32_t i=0;i<pattern.length();++i) result.append(unit(pattern[i]));
    return result;
}

// Handle the script replacement grammar independently from ICU's escapes.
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
    return std::min(9007199254740991.,std::max(0.,std::trunc(n)));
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

V wellKnown(Context &c,const std::string &key) {
    return c.get({c.builtin("Symbol"),V(key)});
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

std::shared_ptr<const RegexProgram> Context::prepareRegex(const std::string &pattern,const std::string &flags,
                                                          int32_t subjectUnits) {
    if (pattern.size()>8192) invalid("pattern length exceeds 2048");
    const auto key=std::make_pair(pattern,flags);
    auto found=regexPrograms.find(key);
    if (found!=regexPrograms.end()&&(!found->second->subjectBound||found->second->subjectBound>=subjectUnits))
        return found->second;
    if (pattern.size()>2048&&utf16(pattern).length()>2048) invalid("pattern length exceeds 2048");
    uint32_t options=0;
    if (flag(flags,'i')) options|=UREGEX_CASE_INSENSITIVE;
    if (flag(flags,'m')) options|=UREGEX_MULTILINE;
    if (flag(flags,'s')) options|=UREGEX_DOTALL;
    // Grow geometrically on longer subjects. Retry an exact width if the
    // conservative bucket would exceed ICU's maximum encoded lookbehind.
    int32_t bound=256;
    while (bound<subjectUnits&&bound<(1<<24)) bound*=2;
    std::shared_ptr<RegexProgram> program;
    for (;;) {
        program=std::make_shared<RegexProgram>();
        const auto translated=pattern.empty()?utf16("(?:)"):patternFor(*program,pattern,flags,bound);
        program->units=size_t(translated.length());
        UErrorCode status=U_ZERO_ERROR;
        program->pattern.reset(icu::RegexPattern::compile(translated,options,status));
        if (program->subjectBound&&(status==U_REGEX_LOOK_BEHIND_LIMIT||status==U_REGEX_NUMBER_TOO_BIG)) {
            const auto exact=std::max(subjectUnits,1);
            if (bound!=exact) { bound=exact; continue; }
            throw Limit("regular expression lookbehind width limit");
        }
        verify(status);
        if (!program->pattern) throw Limit("regular expression allocation");
        break;
    }
    // A short Unicode property can expand to thousands of alternatives.
    // Count expanded units too, and replace a narrower cached pattern only
    // after compilation has succeeded. Live matchers retain their program.
    const auto prior=found!=regexPrograms.end()?found->second->units:0;
    const auto total=cachedRegexUnits-prior+program->units;
    if ((prior||regexPrograms.size()<128)&&total<=maxSetExpansion) {
        regexPrograms.insert_or_assign(key,program);
        cachedRegexUnits=total;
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
        if (!first.empty()) {
            if ((name=="string.replaceAll"||name=="string.matchAll")&&isRegex(*this,first)) {
                const auto flags=get({first,V("flags")});
                if (flags.empty()||!flag(textOf(flags),'g')) fail("expected a global pattern");
            }
            auto method=get({first,wellKnown(*this,operation)});
            if (!method.empty())
                return invoke(method,first,operation=="split"||operation=="replace"?List{self,second}:List{self});
        }
        if (operation!="split"&&operation!="replace") {
            auto text=V(textOf(self));
            auto re=create({{builtin("RegExp"),{}},{first,operation=="matchAll"?V("g"):V{}}});
            return invoke(get({re,wellKnown(*this,operation)}),re,{text});
        }
    } else if (!self.ptr) fail("invalid regular expression receiver");
    const bool exec=name=="regex.exec",split=name=="regex.split"||name=="string.split";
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
    if (!literal&&split) {
        if (!sticky) flags+='y';
        re=create({{ctor,{}},{re,V(flags)}});
    }
    const Text s=utf16(input);
    const auto n=s.length();
    const auto count=split&&!second.none()?uint32(primitive(second).num()):UINT32_MAX;
    if (split&&!count) return array({});
    if (!literal&&!exec&&(!ordinaryMatcher(*this,re,flags)||(replace&&callable(second)))) {
        if (split) return splitByExec(*this,re,V(input),unicode,count);
        return viaExec(*this,re,V(input),global,unicode,replace,second,replacement);
    }
    if (split&&literal&&first.none()) return array({V(input)});
    if (split&&literal&&re.text().empty()) {
        const auto length=std::min(count,uint32_t(n));
        if (length>maxArray) throw Limit("string result limit");
        List parts;
        parts.reserve(length);
        for (uint32_t i=0;i<length;++i) parts.emplace_back(utf8(s.tempSubString(int32_t(i),1)));
        return array(std::move(parts));
    }

    const bool all=split||(!exec&&(global||name=="string.replaceAll"));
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
        program=prepareRegex(re.ptr->name,flags,n);
        matcher.reset(program->pattern->matcher(subject.text(),status));
    }
    verify(status);
    if (!matcher) throw Limit("regular expression matcher allocation");
    auto &match=*matcher;
    match.setTimeLimit(250,status);
    match.setStackLimit(1<<20,status);
    verify(status);
    // A global string operation starts at zero. A sticky non-global operation
    // and exec honor lastIndex. Split uses its own matcher.
    const bool update=(global||sticky)&&!split;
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
