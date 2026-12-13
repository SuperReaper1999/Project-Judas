#include "RegexPattern.h"
#include "RegexSets.h"
#include "Text.h"
#include "Values.h"
#include <algorithm>
#include <climits>
#include <unicode/uchar.h>
#include <unicode/usetiter.h>

namespace JudasCompiled {
namespace {
using Text=icu::UnicodeString;
using Set=icu::UnicodeSet;
using Op=RegexProgram::Op;
using Node=RegexProgram::Node;
[[noreturn]] void invalid(const char *why) {
    fail(std::string("invalid regular expression: ")+why,"SyntaxError");
}
bool digit(int c) { return c>='0'&&c<='9'; }
bool one(int c,std::string_view chars) {
    return c>=0&&c<128&&chars.find(char(c))!=std::string_view::npos;
}
int hex(int c) {
    if (digit(c)) return c-'0';
    if ((c|32)>='a'&&(c|32)<='f') return (c|32)-'a'+10;
    return -1;
}
struct Flags {
    bool fold=false,dotAll=false,multiline=false;
};
struct Fragment {
    int first=-1,last=-1;
    bool repeatable=true;
};

// A fragment has exactly one unconnected exit. Concatenation in a
// lookbehind reverses those links, keeping alternative and capture order.
class Compiler {
    const Text &text;
    RegexProgram &out;
    const bool sets;
    Flags flags;
    int at=0,total=0;
    bool hasNames=false,reverse=false;
    struct Path { int group,index; };
    std::vector<Path> branches;
    std::vector<std::vector<Path>> namedPaths;
    std::vector<std::pair<int,std::string>> unresolved;

    int peek(int offset=0) const {
        return at+offset<text.length()?int(text[at+offset]):-1;
    }
    bool eat(int c) {
        if (peek()!=c) return false;
        ++at;
        return true;
    }
    int take(bool pairs) {
        int c=peek();
        if (c<0) invalid("unexpected end");
        ++at;
        if (pairs&&U16_IS_LEAD(c)&&peek()>=0&&U16_IS_TRAIL(peek())) {
            c=U16_GET_SUPPLEMENTARY(c,peek());
            ++at;
        }
        return c;
    }
    void size(size_t units) {
        if (units>maxSetExpansion-out.units) throw Limit("Unicode set expansion limit");
        out.units+=units;
    }
    Fragment emit(Op op,int value=0) {
        const int id=int(out.nodes.size());
        Node n{op};
        n.value=value;
        n.fold=flags.fold;
        n.reverse=reverse;
        out.nodes.push_back(n);
        size(sizeof(Node)/2);
        return {id,id};
    }
    Fragment then(Fragment a,Fragment b) {
        if (a.first<0) return b;
        if (b.first<0) return a;
        out.nodes[a.last].next=b.first;
        return {a.first,b.last};
    }
    Fragment character(int c) {
        return emit(Op::Char,flags.fold?regexFold(c,out.unicode):c);
    }

    // Decimal escape syntax depends on the number of captures, including
    // those still to the right. Count syntax, not parentheses inside sets.
    void countCaptures() {
        int bracket=0;
        for (int i=0;i<text.length();++i) {
            auto c=text[i];
            if (c=='\\') { ++i; continue; }
            if (c=='['&&(!bracket||sets)) ++bracket;
            else if (c==']'&&bracket) --bracket;
            else if (c=='('&&!bracket) {
                if (text.charAt(i+1)!='?') ++total;
                else if (text.charAt(i+2)=='<'&&!one(text.charAt(i+3),"!=")) {
                    ++total;
                    hasNames=true;
                }
            }
        }
    }

    int fixedHex(int length) {
        int value=0;
        for (int i=0;i<length;++i) {
            int d=hex(peek(i));
            if (d<0) return -1;
            value=value*16+d;
        }
        at+=length;
        return value;
    }
    int unicodeEscape(bool pairs) {
        if (pairs&&eat('{')) {
            int n=0;
            if (peek()=='}') invalid("missing code point");
            while (!eat('}')) {
                const int d=hex(peek());
                if (d<0||(n=n*16+d)>0x10ffff) invalid("invalid code point");
                ++at;
            }
            return n;
        }
        int c=fixedHex(4);
        if (c<0) {
            if (pairs) invalid("invalid Unicode escape");
            return 'u';
        }
        if (pairs&&U16_IS_LEAD(c)&&peek()=='\\'&&peek(1)=='u') {
            const auto start=at;
            at+=2;
            int tail=fixedHex(4);
            if (tail>=0&&U16_IS_TRAIL(tail)) return U16_GET_SUPPLEMENTARY(c,tail);
            at=start;
        }
        return c;
    }
    std::string name() {
        Text key;
        while (!eat('>')) {
            int c=take(true);
            if (c=='\\') {
                if (!eat('u')) invalid("invalid group name escape");
                c=unicodeEscape(true);
            }
            const bool first=key.isEmpty();
            if (c!='$'&&c!='_'&&!regexIdentifier(c,first)&&
                (first||(c!=0x200c&&c!=0x200d))) invalid("invalid group name");
            key.append(UChar32(c));
        }
        if (key.isEmpty()) invalid("empty group name");
        return utf8(key);
    }
    void declare(std::string key,int capture) {
        for (size_t i=0;i<out.names.size();++i) {
            if (out.names[i].first!=key) continue;
            const auto &path=namedPaths[i];
            // Two identical names must be in disjoint alternatives of a
            // common disjunction. Branch numbers are local to that group.
            bool disjoint=false;
            for (size_t j=0;j<std::min(path.size(),branches.size());++j) {
                if (path[j].group!=branches[j].group) break;
                if (path[j].index!=branches[j].index) { disjoint=true; break; }
            }
            if (!disjoint) invalid("duplicate group name");
        }
        namedPaths.push_back(branches);
        out.names.emplace_back(std::move(key),capture);
    }

    int escapedCharacter(bool inside) {
        int c=take(out.unicode);
        switch (c) {
        case 'n': return '\n';
        case 'r': return '\r';
        case 't': return '\t';
        case 'v': return '\v';
        case 'f': return '\f';
        case 'b': return '\b';
        case 'x': {
            int value=fixedHex(2);
            if (value>=0) return value;
            break;
        }
        case 'u': return unicodeEscape(out.unicode);
        case 'c': {
            const int d=peek();
            if (((d|32)>='a'&&(d|32)<='z')||(!out.unicode&&inside&&(digit(d)||d=='_'))) {
                ++at;
                return d%32;
            }
            if (!out.unicode) { --at; return '\\'; }
            break;
        }
        default:
            if (one(c,"^$\\.*+?()[]{}|/")||(inside&&c=='-')) return c;
            if (c=='0'&&!digit(peek())) return 0;
            if (c=='k'&&hasNames) invalid("invalid group reference");
            if (!out.unicode&&c>='0'&&c<='7') {
                int code=c-'0';
                const int digits=code<4?2:1;
                for (int i=0;i<digits&&peek()>='0'&&peek()<='7';++i)
                    code=code*8+take(false)-'0';
                return code;
            }
        }
        if (out.unicode) invalid("invalid Unicode mode escape");
        return c;
    }

    void close(Set &set) const {
        if (!flags.fold) return;
        if (out.unicode) regexClose(set);
        else {
            // Legacy /i uppercases one UTF-16 unit at a time. In particular
            // it must not introduce an ASCII letter from a non-ASCII unit.
            static const auto pairs=[] {
                std::vector<std::pair<int,int>> result;
                for (int c=0;c<=0xffff;++c) {
                    int upper=regexFold(c,false);
                    if (upper!=c) result.emplace_back(c,upper);
                }
                return result;
            }();
            for (auto [c,upper]:pairs) if (set.contains(c)) set.add(upper);
            for (auto [c,upper]:pairs) if (set.contains(upper)) set.add(c);
        }
    }
    bool classEscape() const {
        return peek()=='\\'&&(one(peek(1),"dDwWsS")||(out.unicode&&one(peek(1),"pP")));
    }
    Set escapedSet() {
        ++at;
        const auto c=take(false);
        if (c=='p'||c=='P') {
            if (!eat('{')) invalid("missing Unicode property");
            int begin=at;
            while (peek()!='}') {
                int v=take(false);
                if (!((v>='a'&&v<='z')||(v>='A'&&v<='Z')||digit(v)||v=='_'||v=='='))
                    invalid("invalid Unicode property");
            }
            auto result=regexProperty(text.tempSubStringBetween(begin,at),false);
            ++at;
            if (c=='P') result.complement();
            close(result);
            return result;
        }
        auto result=regexClass(c);
        if (out.unicode&&flags.fold&&(c=='w'||c=='W')) close(result);
        if (one(c,"DWS")) result.complement();
        return result;
    }
    Set bracket() {
        ++at;
        const bool negate=eat('^');
        Set plain,classes;
        auto scalar=[&]{ return eat('\\')?escapedCharacter(true):take(out.unicode); };
        while (!eat(']')) {
            const bool special=classEscape();
            const int lo=special?-1:scalar();
            if (special) classes.addAll(escapedSet());
            if (peek()=='-'&&peek(1)!=']') {
                ++at;
                if (special||classEscape()) {
                    if (out.unicode) invalid("invalid range endpoint");
                    if (!special) plain.add(lo);
                    plain.add('-');
                    if (classEscape()) classes.addAll(escapedSet());
                    else plain.add(scalar());
                } else {
                    const int hi=scalar();
                    if (hi<lo) invalid("reversed range");
                    plain.add(lo,hi);
                }
            } else if (!special) plain.add(lo);
        }
        close(plain);
        plain.addAll(classes);
        if (negate) plain.complement();
        return plain;
    }
    Fragment charset(Set letters) {
        if (letters.isBogus()) throw Limit("Unicode set allocation");
        size(size_t(letters.getRangeCount())*4);
        const int index=int(out.sets.size());
        auto &set=out.sets.emplace_back();
        if (letters.hasStrings()) {
            icu::UnicodeSetIterator it(letters);
            while (it.nextRange()) if (it.isString()) {
                const auto &s=it.getString();
                if (s.isEmpty()) { set.empty=true; continue; }
                size(4+size_t(s.length())*2);
                std::u32string word;
                for (int j=0;j<s.length();) {
                    const auto c=s.char32At(j);
                    j+=U16_LENGTH(c);
                    word+=char32_t(flags.fold?regexFold(c,true):c);
                }
                if (reverse) std::reverse(word.begin(),word.end());
                set.words[int32_t(word.front())].push_back(std::move(word));
            }
            for (auto &entry:set.words) {
                auto &words=entry.second;
                std::sort(words.begin(),words.end(),[](const auto &a,const auto &b) {
                    return a.size()==b.size()?a<b:a.size()<b.size();
                });
                words.erase(std::unique(words.begin(),words.end()),words.end());
            }
            letters.removeAllStrings();
        }
        set.letters=std::move(letters);
        if (set.letters.getRangeCount()>32) set.letters.freeze();
        if (set.letters.isBogus()) throw Limit("Unicode set allocation");
        return emit(Op::Set,index);
    }

    int integer() {
        int n=0;
        while (digit(peek())) {
            const int d=take(false)-'0';
            // Saturate very large bounds. The matcher work limit is
            // reached long before that many iterations are possible.
            n=n>(INT_MAX-d)/10?INT_MAX:n*10+d;
        }
        return n;
    }
    bool quantifier(int &low,int &high) {
        low=0;
        high=INT_MAX;
        if (eat('*')) return true;
        if (eat('+')) { low=1; return true; }
        if (eat('?')) { high=1; return true; }
        if (peek()!='{'||!digit(peek(1))) return false;
        const int begin=at++;
        low=integer();
        if (!eat(',')) high=low;
        else if (digit(peek())) high=integer();
        if (!eat('}')) { at=begin; return false; }
        if (low>high) invalid("reversed quantifier");
        return true;
    }
    Fragment repeat(Fragment part,int begin,int low,int high) {
        if (!part.repeatable) invalid("invalid assertion quantifier");
        const bool lazy=eat('?');
        if (!lazy&&part.first>=0&&part.first==part.last) {
            const auto &atom=out.nodes[part.first];
            if (atom.op==Op::Char||atom.op==Op::Dot||(atom.op==Op::Set&&
                out.sets[atom.value].words.empty()&&!out.sets[atom.value].empty)) {
                auto run=emit(Op::Run);
                auto &n=out.nodes[run.first];
                n.child=part.first;
                n.low=low;
                n.high=high;
                return run;
            }
        }
        const int slot=total+(++out.loops);
        auto init=emit(Op::Reset,slot),test=emit(Op::Repeat,slot);
        auto enter=emit(Op::Enter,slot),advance=emit(Op::Advance,slot);
        out.nodes[advance.first].low=low;
        out.nodes[enter.first].firstCapture=begin;
        out.nodes[enter.first].endCapture=out.captures+1;
        const auto body=then(then(enter,part),advance);
        auto &decision=out.nodes[test.first];
        decision.child=body.first;
        decision.low=low;
        decision.high=high;
        decision.lazy=lazy;
        out.nodes[body.last].next=test.first;
        return then(init,test);
    }
    Fragment reference() {
        const int id=int(out.references.size());
        if (eat('k')) {
            if (!eat('<')) invalid("invalid named backreference");
            unresolved.emplace_back(id,name());
            out.references.emplace_back();
        } else out.references.push_back({integer()});
        return emit(Op::Reference,id);
    }
    Fragment escape() {
        ++at;
        if (one(peek(),"bB")) {
            auto term=emit(Op::Boundary);
            out.nodes[term.first].negate=take(false)=='B';
            term.repeatable=false;
            return term;
        }
        if (peek()=='k'&&(hasNames||out.unicode)) return reference();
        if (digit(peek())&&peek()!='0') {
            const int start=at;
            const int index=integer();
            at=start;
            if (index<=total) return reference();
        }
        return character(escapedCharacter(false));
    }
    void modifiers() {
        bool remove=false;
        int seen=0,count=0;
        while (peek()!=':') {
            if (!remove&&eat('-')) { remove=true; count=0; continue; }
            const int c=take(false);
            const int flag=c=='i'?1:c=='m'?2:c=='s'?4:0;
            if (!flag||(seen&flag)) invalid("invalid group modifier");
            seen|=flag;
            ++count;
            if (c=='i') flags.fold=!remove;
            if (c=='s') flags.dotAll=!remove;
            if (c=='m') flags.multiline=!remove;
        }
        if (!count) invalid("empty group modifier");
        ++at;
    }
    Fragment group() {
        ++at;
        const auto saved=flags;
        const bool parent=reverse;
        bool capture=true,assertion=false,negate=false;
        std::string key;
        if (eat('?')) {
            capture=false;
            if (peek()=='<'&&!one(peek(1),"!=")) {
                ++at;
                key=name();
                capture=true;
            } else if (one(peek(),"!=<")) {
                reverse=eat('<');
                assertion=true;
                negate=take(false)=='!';
            } else if (!eat(':')) modifiers();
        }
        int id=0;
        if (capture) {
            id=++out.captures;
            if (!key.empty()) declare(std::move(key),id);
        }
        const auto body=disjunction();
        if (!eat(')')) invalid("unclosed group");
        const bool behind=reverse;
        flags=saved;
        reverse=parent;
        if (assertion) {
            auto result=emit(Op::Assertion);
            out.nodes[result.first].child=body.first;
            out.nodes[result.first].negate=negate;
            result.repeatable=!behind&&!out.unicode;
            return result;
        }
        if (!capture) return body;
        auto open=emit(Op::Open,id),close=emit(Op::Close,id);
        return then(then(open,body),close);
    }
    Fragment atom() {
        int c=peek();
        if (c=='^'||c=='$') {
            ++at;
            auto result=emit(c=='^'?Op::Begin:Op::End,flags.multiline);
            result.repeatable=false;
            return result;
        }
        if (eat('.')) return emit(Op::Dot,flags.dotAll);
        if (c=='(') return group();
        if (c=='['||classEscape()) {
            if (sets) return charset(readUnicodeSet(text,at,flags.fold));
            return charset(c=='['?bracket():escapedSet());
        }
        if (c=='\\') return escape();
        int lo,hi;
        if (quantifier(lo,hi)) invalid("missing quantifier operand");
        if (out.unicode&&one(c,"]{}")) invalid("unexpected pattern punctuation");
        if (sets&&(one(c,"-/")||(peek(1)==c&&one(c,"!#%&,:;<=>@\x60~"))))
            invalid("reserved Unicode sets punctuation");
        return character(take(out.unicode));
    }
    Fragment sequence() {
        Fragment chain;
        while (at<text.length()&&!one(peek(),"|)")) {
            const int begin=out.captures+1;
            auto part=atom();
            int low,high;
            if (quantifier(low,high)) part=repeat(part,begin,low,high);
            chain=reverse?then(part,chain):then(chain,part);
        }
        chain.repeatable=true;
        return chain;
    }
    Fragment disjunction() {
        if (branches.size()>=64) throw Limit("regular expression nesting limit");
        branches.push_back({at,0});
        auto result=sequence();
        if (peek()=='|') {
            auto end=emit(Op::Join);
            auto start=then(result,end);
            // Each branch must rejoin at the same outer continuation.
            // Link priorities from right to left, preserving source order.
            std::vector<int> paths{start.first};
            while (eat('|')) {
                ++branches.back().index;
                paths.push_back(then(sequence(),end).first);
            }
            int head=paths.back();
            for (size_t i=paths.size()-1;i>0;--i) {
                auto branch=emit(Op::Branch);
                out.nodes[branch.first].child=paths[i-1];
                out.nodes[branch.first].next=head;
                head=branch.first;
            }
            result={head,end.last};
        }
        branches.pop_back();
        return result;
    }
public:
    Compiler(const Text &source,const std::string &options,RegexProgram &result)
        :text(source),out(result),sets(options.find('v')!=std::string::npos) {
        out.unicode=sets||options.find('u')!=std::string::npos;
        flags.fold=options.find('i')!=std::string::npos;
        flags.dotAll=options.find('s')!=std::string::npos;
        flags.multiline=options.find('m')!=std::string::npos;
    }
    void compile() {
        countCaptures();
        out.first=disjunction().first;
        if (at!=text.length()||total!=out.captures) invalid("inconsistent capture groups");
        // A mandatory consuming atom after zero-width assertions can
        // reject a candidate before an expensive reverse scan. Never
        // speculate through a branch, optional atom or backreference.
        for (int i=out.first;i>=0;) {
            auto &n=out.nodes[i];
            if (n.op==Op::Assertion||n.op==Op::Boundary||n.op==Op::Open||n.op==Op::Close||n.op==Op::Join) {
                i=n.next;
                continue;
            }
            if (i!=out.first) {
                if (n.op==Op::Run&&n.low) out.filter=n.child;
                if (n.op==Op::Char||n.op==Op::Dot||n.op==Op::End||
                    (n.op==Op::Set&&!out.sets[n.value].empty&&out.sets[n.value].words.empty())) out.filter=i;
            }
            break;
        }
        for (const auto &[id,key]:unresolved) {
            auto &list=out.references[id];
            for (const auto &entry:out.names) if (entry.first==key) list.push_back(entry.second);
            if (list.empty()) invalid("unknown group reference");
            size(list.size()*2);
        }
    }
};
} // namespace

std::shared_ptr<const RegexProgram> compilePattern(const std::string &source,const std::string &flags) {
    if (source.size()>8192) invalid("pattern length exceeds 2048");
    const auto text=utf16(source);
    if (text.length()>2048) invalid("pattern length exceeds 2048");
    auto program=std::make_shared<RegexProgram>();
    Compiler(text,flags,*program).compile();
    return program;
}
} // namespace JudasCompiled
