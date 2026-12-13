#include "RegexSets.h"
#include "RegexPattern.h"
#include "Text.h"
#include "Values.h"
#include <algorithm>
#include <initializer_list>
#include <unicode/uchar.h>
#include <unicode/uniset.h>

namespace JudasCompiled {
namespace {
using Set=icu::UnicodeSet;
using Text=icu::UnicodeString;

#include "RegexUnicode.inc"

[[noreturn]] void invalid(const char *reason) {
    fail(std::string("invalid regular expression: ")+reason,"SyntaxError");
}
bool one(UChar32 c,std::string_view chars) {
    return c>=0&&c<=127&&chars.find(char(c))!=std::string_view::npos;
}

// In v mode a set can contain both code points and whole strings. Resolve
// the set algebra *before* generating the matching alternatives. Doing
// this by textual substitution loses intersections, empty strings and the
// distinction between a literal dash and subtraction.
struct Parser {
    const Text &text;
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
        if (fold) regexClose(s);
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
            result=regexProperty(name,true);
        } else result=regexClass(escape);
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

bool exactAlias(std::string_view name, const char *shortName, const char *longName) {
    return (shortName&&name==shortName)||(longName&&name==longName);
}
bool alias(UProperty property,const std::string &name) {
    const auto id=u_getPropertyValueEnum(property,name.c_str());
    if (id==UCHAR_INVALID_CODE) return false;
    if (exactAlias(name,u_getPropertyValueName(property,id,U_SHORT_PROPERTY_NAME),
                         u_getPropertyValueName(property,id,U_LONG_PROPERTY_NAME))) return true;
    if (property==UCHAR_SCRIPT) return name=="Qaai"||name=="Qaac";
    return name=="cntrl"||name=="digit"||name=="punct"||name=="Combining_Mark";
}

// ICU accepts loose aliases, blocks, POSIX classes and property expressions.
// JS accepts only exact property names and a subset of the Unicode database.
bool accepted(const std::string &name,bool strings) {
    if (name=="WSpace") return false;
    auto eq=name.find('=');
    if (eq!=std::string::npos) {
        auto key=name.substr(0,eq),value=name.substr(eq+1);
        if (key=="gc"||key=="General_Category") return alias(UCHAR_GENERAL_CATEGORY_MASK,value);
        if (key=="sc"||key=="scx"||key=="Script"||key=="Script_Extensions") return alias(UCHAR_SCRIPT,value);
        return false;
    }
    if (name=="Any"||name=="ASCII"||name=="Assigned"||alias(UCHAR_GENERAL_CATEGORY_MASK,name)) return true;
    if (name=="Basic_Emoji"||name=="Emoji_Keycap_Sequence"||name=="RGI_Emoji"||
        name=="RGI_Emoji_Modifier_Sequence"||name=="RGI_Emoji_Flag_Sequence"||
        name=="RGI_Emoji_Tag_Sequence"||name=="RGI_Emoji_ZWJ_Sequence") return strings;
    const auto prop=u_getPropertyEnum(name.c_str());
    if (prop<UCHAR_BINARY_START||prop>=UCHAR_BINARY_LIMIT) return false;
    const auto *canonical=u_getPropertyName(prop,U_LONG_PROPERTY_NAME);
    if (!canonical||(!exactAlias(name,u_getPropertyName(prop,U_SHORT_PROPERTY_NAME),canonical)&&name!="space"))
        return false;
    constexpr std::string_view binary[]={
        "ASCII_Hex_Digit","Alphabetic","Bidi_Control","Bidi_Mirrored","Case_Ignorable","Cased",
        "Changes_When_Casefolded","Changes_When_Casemapped","Changes_When_Lowercased",
        "Changes_When_NFKC_Casefolded","Changes_When_Titlecased","Changes_When_Uppercased",
        "Dash","Default_Ignorable_Code_Point","Deprecated","Diacritic","Emoji","Emoji_Component",
        "Emoji_Modifier","Emoji_Modifier_Base","Emoji_Presentation","Extended_Pictographic","Extender",
        "Grapheme_Base","Grapheme_Extend","Hex_Digit","ID_Continue","ID_Start","IDS_Binary_Operator",
        "IDS_Trinary_Operator","IDS_Unary_Operator","Ideographic","Join_Control","Logical_Order_Exception","Lowercase",
        "Math","Modifier_Combining_Mark","Noncharacter_Code_Point","Pattern_Syntax","Pattern_White_Space","Quotation_Mark",
        "Radical","Regional_Indicator","Sentence_Terminal","Soft_Dotted","Terminal_Punctuation",
        "Unified_Ideograph","Uppercase","Variation_Selector","White_Space","XID_Continue","XID_Start"
    };
    return std::find(std::begin(binary),std::end(binary),canonical)!=std::end(binary);
}

// ICU's aliases must pass the exact JS grammar above. Use their canonical
// names only to look up the data delta, before folding or complementing.
const char *shortName(UProperty key,const std::string &value) {
    return u_getPropertyValueName(key,u_getPropertyValueEnum(key,value.c_str()),U_SHORT_PROPERTY_NAME);
}

std::string canonicalName(const std::string &name,bool &addedScript) {
    const auto eq=name.find('=');
    if (eq!=std::string::npos) {
        const auto key=name.substr(0,eq),value=name.substr(eq+1);
        if (key=="sc"||key=="scx"||key=="Script"||key=="Script_Extensions") {
            const std::string prefix=key=="sc"||key=="Script"?"sc=":"scx=";
            for (const auto &script:additionalScripts) if (value==script.code||value==script.name) {
                addedScript=true;
                return prefix+std::string(script.code);
            }
            if (auto code=shortName(UCHAR_SCRIPT,value)) return prefix+code;
        } else if (auto code=shortName(UCHAR_GENERAL_CATEGORY_MASK,value)) return code;
    } else {
        if (auto code=shortName(UCHAR_GENERAL_CATEGORY_MASK,name)) return code;
        if (auto key=u_getPropertyEnum(name.c_str());key>=UCHAR_BINARY_START&&key<UCHAR_BINARY_LIMIT)
            if (auto value=u_getPropertyName(key,U_LONG_PROPERTY_NAME)) return value;
    }
    return name;
}
} // namespace

icu::UnicodeSet regexProperty(const Text &name,bool strings) {
    const auto spelling=utf8(name);
    bool addedScript=false;
    const auto key=canonicalName(spelling,addedScript);
    Set result;
    if (!addedScript) {
        if (!accepted(spelling,strings)) invalid("unknown Unicode property");
        UErrorCode error=U_ZERO_ERROR;
        result.applyPattern(Text(u"\\p{").append(name).append(u'}'),error);
        if (U_FAILURE(error)) invalid("invalid Unicode property");
    }
    for (const auto &change:unicodeChanges) if (key==change.name) {
        for (auto range:change.add) result.add(range.first,range.last);
        for (auto range:change.remove) result.remove(range.first,range.last);
        break;
    }
    // Some ISO codes exposed by ICU have no corresponding Unicode script.
    if (result.isEmpty()&&key!="sc=Hrkt"&&key!="scx=Hrkt"&&
        (key.rfind("sc=",0)==0||key.rfind("scx=",0)==0)) invalid("unknown script property");
    if (strings&&key.rfind("RGI_Emoji",0)==0) {
        for (const auto &word:additionalEmoji)
            if (key=="RGI_Emoji"||key==word.name) result.add(Text(word.text));
    }
    if (result.isBogus()) throw Limit("Unicode property allocation");
    return result;
}

bool regexIdentifier(int32_t c,bool first) {
    static const auto start=regexProperty(Text(u"ID_Start"),false);
    static const auto more=regexProperty(Text(u"ID_Continue"),false);
    return (first?start:more).contains(c);
}

int32_t regexFold(int32_t c,bool unicode) {
    if (c<0) return c;
    if (c>=additionalPairs[0].upper&&c<=std::end(additionalPairs)[-1].lower) {
        for (auto pair:additionalPairs) {
            if (unicode&&c==pair.upper) return pair.lower;
            if (!unicode&&c==pair.lower) return pair.upper;
        }
    }
    if (unicode) return u_foldCase(c,U_FOLD_CASE_DEFAULT);
    const auto upper=u_toupper(c);
    return c>=128&&upper<128?c:upper;
}

void regexClose(Set &set) {
    set.closeOver(USET_SIMPLE_CASE_INSENSITIVE);
    for (auto pair:additionalPairs) {
        if (set.contains(pair.lower)) set.add(pair.upper);
        else if (set.contains(pair.upper)) set.add(pair.lower);
    }
}

icu::UnicodeSet regexClass(int c) {
    Set result;
    if (c=='w'||c=='W') result.add('A','Z').add('a','z').add('0','9').add('_');
    else if (c=='s'||c=='S') {
        result.add(9,13).add(32).add(0xa0).add(0x1680).add(0x2000,0x200a)
            .add(0x2028,0x2029).add(0x202f).add(0x205f).add(0x3000).add(0xfeff);
    } else if (c=='d'||c=='D') result.add('0','9');
    else invalid("invalid character class");
    return result;
}

icu::UnicodeSet readUnicodeSet(const Text &source,int &start,bool fold) {
    Parser parser{source,fold,start};
    auto value=parser.peek()=='['?parser.nested():parser.escapes();
    start=parser.i;
    return value;
}
} // namespace JudasCompiled
