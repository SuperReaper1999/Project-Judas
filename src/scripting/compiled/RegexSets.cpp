#include "RegexSets.h"
#include "Text.h"
#include "Values.h"
#include <algorithm>
#include <charconv>
#include <unicode/uchar.h>
#include <unicode/uniset.h>
#include <unicode/usetiter.h>

namespace JudasCompiled {
namespace {
using Set=icu::UnicodeSet;
using Text=icu::UnicodeString;

[[noreturn]] void invalid(const char *reason) {
    fail(std::string("invalid regular expression: ")+reason,"SyntaxError");
}
bool one(UChar32 c,std::string_view chars) {
    return c>=0&&c<=127&&chars.find(char(c))!=std::string_view::npos;
}

// In v mode a set can contain both code points and whole strings. Resolve
// the set algebra *before* passing alternatives to the ICU matcher. Doing
// this by textual substitution loses intersections, empty strings and the
// distinction between a literal dash and subtraction.
struct Parser {
    const Text text;
    const bool fold;
    int32_t i=0;
    UChar32 peek(int32_t ahead=0) const {
        return i+ahead<text.length()?text.char32At(i+ahead):-1;
    }
    UChar32 get() {
        const auto c=peek();
        if (c<0) invalid("unterminated Unicode set");
        i+=U16_LENGTH(c);
        return c;
    }
    bool eat(UChar32 c) {
        if (peek()!=c) return false;
        get();
        return true;
    }
    void expect(UChar32 c) {
        if (!eat(c)) invalid("malformed Unicode set");
    }
    UChar32 hex(int count) {
        UChar32 value=0;
        int n=0;
        while (count?n<count:peek()!='}') {
            const auto c=get();
            const int d=c>='a'&&c<='f'?int(c-'a'+10):c>='A'&&c<='F'?int(c-'A'+10):
                c>='0'&&c<='9'?int(c-'0'):-1;
            if (d<0||value>0x10ffff/16) invalid("invalid code point escape");
            value=value*16+d;
            ++n;
        }
        if (!n||value>0x10ffff) invalid("invalid code point escape");
        if (!count) expect('}');
        return value;
    }
    UChar32 character() {
        const auto c=get();
        if (c!='\\') {
            if (one(c,"()[]{}/-|")||(peek()==c&&one(c,"!#$%&*+,.:;<=>?@^\x60~")))
                invalid("reserved set punctuation");
            return c;
        }
        const auto escaped=get();
        switch (escaped) {
        case 'v': return 11;
        case 'f': return 12;
        case 'n': return 10;
        case 'r': return 13;
        case 't': return 9;
        case 'b': return 8;
        case '0':
            if (peek()>='0'&&peek()<='9') invalid("invalid decimal escape");
            return 0;
        case 'c': {
            auto letter=get();
            if ((letter|32)<'a'||(letter|32)>'z') invalid("invalid control escape");
            return letter%32;
        }
        case 'x': return hex(2);
        case 'u': {
            if (eat('{')) return hex(0);
            auto lead=hex(4);
            if (U16_IS_LEAD(lead)&&peek()=='\\'&&peek(1)=='u'&&peek(2)!='{') {
                const auto previous=i;
                i+=2;
                auto trail=hex(4);
                if (U16_IS_TRAIL(trail)) return U16_GET_SUPPLEMENTARY(lead,trail);
                i=previous;
            }
            return lead;
        }
        default:
            if (one(escaped,"^$\\.*+?()[]{}|/-&!#%,:;<=>@\x60~")) return escaped;
            invalid("invalid set escape");
        }
    }
    void close(Set &s) const {
        if (fold) s.closeOver(USET_SIMPLE_CASE_INSENSITIVE);
        if (s.isBogus()) throw Limit("Unicode set allocation");
    }
    Set escapes() {
        expect('\\');
        const auto escape=get();
        Set result;
        if (escape=='q') {
            expect('{');
            do {
                Text part;
                while (peek()!='}'&&peek()!='|') part.append(character());
                result.add(part);
            } while(eat('|'));
            expect('}');
        } else if (escape=='p'||escape=='P') {
            expect('{');
            const auto from=i;
            while (peek()!='}') {
                auto c=get();
                if (!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='='))
                    invalid("invalid Unicode property");
            }
            if (i==from) invalid("empty Unicode property");
            auto name=text.tempSubStringBetween(from,i);
            ++i;
            UErrorCode error=U_ZERO_ERROR;
            result.applyPattern(Text(u"\\p{").append(name).append(u'}'),error);
            if (U_FAILURE(error)) invalid("unknown Unicode property");
        } else if (escape=='w'||escape=='W') {
            result.add('A','Z').add('a','z').add('0','9').add('_');
        } else if (escape=='s'||escape=='S') {
            result.add(9,13).add(32).add(0xa0).add(0x1680).add(0x2000,0x200a)
                .add(0x2028,0x2029).add(0x202f).add(0x205f).add(0x3000).add(0xfeff);
        } else if (escape=='d'||escape=='D') result.add('0','9');
        else invalid("invalid Unicode set escape");
        close(result);
        if (one(escape,"PWSD")) {
            if (result.hasStrings()) invalid("cannot complement strings");
            result.complement();
        }
        return result;
    }
    char operation() const {
        const auto c=peek();
        return (c=='-'||c=='&')&&peek(1)==c?char(c):0;
    }
    Set operand(unsigned depth,bool allowRange,bool &range) {
        range=false;
        if (peek()=='[') return nested(depth+1);
        if (peek()=='\\'&&one(peek(1),"qPpDdSsWw")) return escapes();
        auto start=character(),end=start;
        if (allowRange&&peek()=='-'&&!operation()) {
            ++i;
            end=character();
            range=true;
            if (end<start) invalid("reversed character range");
        }
        Set result(start,end);
        close(result);
        return result;
    }
    Set nested(unsigned depth=0) {
        if (depth>=64) throw Limit("Unicode set nesting limit");
        expect('[');
        const bool inverted=eat('^');
        Set result;
        if (peek()!=']') {
            bool range=false;
            result=operand(depth,true,range);
            const auto op=operation();
            if (op&&range) invalid("expected nested range");
            while (peek()!=']') {
                if (operation()!=op) invalid("mixed set operators");
                if (op) {
                    i+=2;
                    if (op=='&'&&peek()=='&') invalid("invalid set intersection");
                }
                auto other=operand(depth,!op,range);
                if (op=='&') result.retainAll(other);
                else if (op=='-') result.removeAll(other);
                else result.addAll(other);
                if (result.isBogus()) throw Limit("Unicode set allocation");
            }
        }
        expect(']');
        if (inverted) {
            if (result.hasStrings()) invalid("cannot negate a set containing strings");
            result.complement();
        }
        return result;
    }
};

void scalar(std::string &out,UChar32 c) {
    char digits[8];
    auto last=std::to_chars(digits,digits+sizeof(digits),uint32_t(c),16);
    out+="\\x{";
    out.append(digits,last.ptr);
    out+='}';
}

void ranges(std::string &out,const Set &s) {
    out+='[';
    for (int32_t j=0;j<s.getRangeCount();++j) {
        auto a=s.getRangeStart(j),b=s.getRangeEnd(j);
        scalar(out,a);
        if (a!=b) {
            out+='-';
            scalar(out,b);
        }
    }
    out+=']';
}

std::string alternatives(const Set &s,bool fold) {
    if (s.isBogus()) throw Limit("Unicode set allocation");
    if (s.isEmpty()) return "(?!)";
    // ICU's case-insensitive literal strings permit multi-code-point
    // expansions. v+i requires simple folding per code point instead.
    std::string out=fold?"(?-i:":"(?:";
    bool seen=false,empty=false;
    auto separate=[&]{
        if (out.size()>maxSetExpansion) throw Limit("Unicode set expansion limit");
        if (seen) out+='|';
        seen=true;
    };
    if (s.hasStrings()) {
        std::vector<Text> strings;
        icu::UnicodeSetIterator it(s);
        while (it.nextRange()) if (it.isString()) {
            if (it.getString().isEmpty()) empty=true;
            else strings.push_back(it.getString());
        }
        std::sort(strings.begin(),strings.end(),[](const Text &a,const Text &b){
            return a.countChar32()>b.countChar32();
        });
        for (const auto &word:strings) {
            separate();
            for (int32_t i=0;i<word.length();) {
                auto c=word.char32At(i);
                i+=U16_LENGTH(c);
                if (fold&&u_hasBinaryProperty(c,UCHAR_CASED)) {
                    Set letters(c,c);
                    letters.closeOver(USET_SIMPLE_CASE_INSENSITIVE);
                    ranges(out,letters);
                } else scalar(out,c);
            }
        }
    }
    // A singleton may be a prefix of a longer word. Keep ordinary regex
    // backtracking available when the longer alternative cannot continue.
    if (s.getRangeCount()) {
        separate();
        ranges(out,s);
    }
    if (empty) separate();
    out+=')';
    if (out.size()>maxSetExpansion) throw Limit("Unicode set expansion limit");
    return out;
}
} // namespace

std::string unicodeSetPattern(const std::string &source,size_t &start,bool fold) {
    Parser parser{utf16(source.substr(start)),fold};
    auto result=parser.peek()=='['?parser.nested():parser.escapes();
    start+=utf8(parser.text.tempSubStringBetween(0,parser.i)).size()-1;
    return alternatives(result,fold);
}
} // namespace JudasCompiled
