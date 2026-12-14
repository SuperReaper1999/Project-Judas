export function construction() {
    const value = new RegExp('[a-z]+', 'yig');
    const same = RegExp(value), other = new RegExp(value), different = RegExp(other,'m');
    const errors = [];
    for(const [p,f] of [['abc','gg'],['','q'],['(',''],['[',''],['a{4,2}','']]) {
        try { new RegExp(p,f); } catch (e) { errors.push(e.name); }
    }
    return [value instanceof RegExp, same===value,other===value,value.source,value.flags,
        value.global,value.sticky,value.ignoreCase,value.multiline,String(value),
        different.flags,RegExp().source,new RegExp('a/b\n').source,Object.keys(value),
        Object.getOwnPropertyDescriptor(value,'lastIndex').configurable,errors];
}

export function anchored() {
    const s='D4 / D900';
    const pattern=/D(\d+)/y;
    const first=pattern.exec(s), a=pattern.lastIndex;
    const blocked=pattern.exec(s), b=pattern.lastIndex;
    pattern.lastIndex=5;
    const found=pattern.test(s), c=pattern.lastIndex;
    pattern.lastIndex=7;
    const search=s.search(pattern);
    const sequence=/[A-Z]/gy;
    return [first[0],first[1],a,blocked,b,found,c,search,pattern.lastIndex,
        'AB3CD'.match(sequence),sequence.lastIndex,'foo42'.match('\\d+')[0],
        'a1b'.search('[0-9]'), /end$/.test('end\n'), /end$/m.test('end\n')];
}

export function captures() {
    const line='oak:02 ash:17 leaf:4';
    const re=/(?<tree_name>[a-z]+):(?<amount>\d+)(?<extra>!?)\b/dg;
    const entry=re.exec(line);
    const result=[entry.index,entry.input,entry.groups,Object.getPrototypeOf(entry.groups)===null,
        entry.indices,entry.indices.groups,entry.indices.groups.tree_name===entry.indices[1]];
    const matches=line.matchAll(re);
    const initial=re.lastIndex;
    re.lastIndex=0;
    const remaining=[];
    for(const part of matches) remaining.push([part[1],part.groups.amount,part.index]);
    const missed=/(?<a>a)?b/d.exec('b');
    return [result,remaining,initial,re.lastIndex,matches.next().done,missed,missed.groups,
        missed.indices,missed.indices.groups, /([a-z]+)-\1/.test('four-four'),
        /(?<word>bar) \k<word>/.test('bar bar'), 'abc111xyz'.match(/(?<=abc)\d+(?=xyz)/)[0]];
}

export function replaceGroups() {
    const samples=['xy1','xy','xy9'];
    const changes=[];
    const re=/(?<key>\w{2})(?<n>\d)?/g;
    const source=samples.join(' ');
    const formatted=source.replace(re,'$<n>_$<key>_$<missing>');
    const mapped=source.replace(re,(all,key,n,offset,text,groups)=>{
        changes.push([all,key,n,offset,text,groups]);
        return groups.key+n;
    });
    return [formatted,mapped,changes,'a1b2c'.split(/(\d)/),'ab'.replaceAll('', '_')];
}

export function unicodePatterns() {
    const s='x🌙y';
    const all=re=>[...s.matchAll(re)].map(m=>[m[0],m.index]);
    const r=/./dug;
    const matches=[...s.matchAll(r)];
    const indices=matches.map(m=>m.indices[0]);
    return [s.match(/./g),s.match(/./gu),all(/(?:)/g),all(/(?:)/gu), s.split(/(?:)/),
        s.split(/(?:)/u),indices,/\ud83c/.test(s), /\u{1f319}/u.test(s),/\p{Letter}+/u.test('Été'),
        /\w/.test('é'),/\d/.test('٣'),/\s/u.test('\ufeff'),s.replaceAll('', '.')];
}

export function replacementTokens() {
    const format='$0/$00/$01/$09/$10/$11/$12/$99/$000/$$00/$<m>/$<x>';
    return ['ab'.replace(/(?<m>a)|(b)/g,format),'ab'.replaceAll('a',format),
        '123456789AB'.replace(/(.)(.)(.)(.)(.)(.)(.)(.)(.)(.)(.)/,format),
        'a😀a'.replace(/(?:)/gu,'$00'), 'aa'.replace(/a/g,'$00$&$00')];
}

export function escapingAndCompile() {
    const parts=["","abcd","9-foo","[a*(b)]/","_a#?,\'\"\\-\n\t\r\v\f",
        "\u0000\u007f\u0085\u00a0é中\u2028","🌲\ud800"];
    const escaped=parts.map(s=>[RegExp.escape(s),new RegExp(RegExp.escape(s)).test(s)]);
    const invalid=[];
    const re=/old/y;
    re.lastIndex=7;
    const same=re.compile("n(ew)","gi")===re;
    const before=[re.lastIndex,re.test("NEW"),re.lastIndex];
    for (const task of [()=>re.compile(/x/,"g"),()=>re.compile("["),
            ()=>RegExp.escape(42),()=>RegExp.prototype.compile.call({},"")]) {
        try {task();} catch(e) {invalid.push(e.name);}
    }
    const after=[String(re),re.lastIndex];
    re.compile(/other/mi);
    return [escaped,same,before,after,invalid,String(re),re.lastIndex,
        String(re.compile()),RegExp[Symbol.species]===RegExp];
}
export function symbolMethods() {
    const r=/([ab])/g;
    const s="a1b2";
    r.lastIndex=2;
    const a=[...r[Symbol.matchAll](s)].map(m=>[m[0],m.index]);
    const b=r[Symbol.search](s);
    const c=r[Symbol.split](s,4);
    const cursor=r.lastIndex;
    const d=r[Symbol.replace](s,"-$1-");
    const e=r[Symbol.match](s);
    const one=[..././[Symbol.matchAll]("abc")].map(m=>m[0]);
    const flags=Object.getOwnPropertyDescriptor(RegExp.prototype,"flags").get;
    return [a,b,c,cursor,d,e,r.lastIndex,one,
        flags.call({sticky:1,hasIndices:1,unicode:true,ignoreCase:1}),r.unicodeSets];
}
export function customStringHooks() {
    const protocol={
        [Symbol.match](x){return ["match",x];},
        [Symbol.search](x){return ["search",x];},
        [Symbol.replace](x,y){return ["replace",x,y];},
        [Symbol.matchAll](x){return ["all",x];},
        [Symbol.split](x,y){return ["split",x,y];},
        flags:"g"
    };
    const s="prefix42";
    const no=/prefix/;
    no[Symbol.match]=false;
    const source={source:"A",flags:"gi",[Symbol.match]:true};
    const err=[];
    for (const call of [()=>s.includes(source),()=>s.replaceAll(/x/,"y"),
            ()=>s.matchAll(/x/),()=>s.match({[Symbol.match]:1})]) {
        try {call();} catch(e) {err.push(e.name);}
    }
    return [s.match(protocol),s.search(protocol),s.replace(protocol,"a"),s.replaceAll(protocol,"b"),
        s.matchAll(protocol),s.split(protocol,2),"/prefix/".startsWith(no),String(new RegExp(source)),err];
}

export function customExecAndSpecies() {
    const log=[];
    class Word extends RegExp {
        static get [Symbol.species]() { log.push("species");return Word; }
        exec(s) { log.push(this.lastIndex+" "+this.flags);return super.exec(s); }
    }
    const r=new Word("x","g");
    const m="xbx".match(r);
    const p="xbx".replace(r,(match,at)=>{log.push("callback "+at);return at;});
    const it=[..."xox".matchAll(r)].map(x=>x.index);
    const a="xbx".split(r);
    const fake={lastIndex:5,exec(s){return {0:s,index:2,length:1};}};
    const b=RegExp.prototype.test.call(fake,"ok");
    const c=RegExp.prototype[Symbol.search].call(fake,"hello");
    let error="none";
    try {RegExp.prototype.test.call({exec(){return 0;}},"");} catch(e) {error=e.name;}
    return [log,m,p,it,a,b,c,fake.lastIndex,error];
}
export function setPatterns() {
    const r=/[[a-z]--[aeiou]]+/gv;
    const n=/[\p{Letter}&&\p{ASCII}]+/gv;
    const flags=String(new RegExp("😀","vdig"));
    let invalid="";
    try { new RegExp("a","uv"); } catch(e) {invalid=e.name;}
    return [r.flags,r.unicode,r.unicodeSets,"astro".match(r),"àbc!D".match(n),
        [..."x🌙".matchAll(/(?:)/gv)].map(m=>m.index),flags,invalid];
}

export function stringSets() {
    const tokens="abc ab ax a".match(/[\q{a|abc|ab}x]+/gv);
    const chosen=[..."🌎a✈️ab".matchAll(/(?<token>[\q{🌎a|✈️|ab}x])/gdv)]
        .map(m=>[m.groups.token,m.indices.groups.token]);
    const backtrack=/^[\q{a|ab}]b$/v.test('ab');
    const diff="lime lemon leg log".match(/[[\q{lime|lemon|leg|log}]--[\q{log|lime}]]/gv);
    const intersect="abdc".match(/[\q{ab|cd|b|d}&&\q{ab|xy|d}]/gv);
    const escaped="|$ x-y 😀a".match(/[\q{\|\$|x\-y|\u{1f600}a}]/gv);
    const empty=[..."Xa".matchAll(/[\q{|a}]/gv)].map(m=>[m.index,m[0]]);
    const folded="SS ss ß eé EÉ".match(/[\q{ss|Eé}]/giv);
    const constructed=new RegExp('[\\q{cat|dog|cat}]','vg');
    return [tokens,chosen,backtrack,diff,intersect,escaped,empty,folded,
        'cats and dogs'.replace(constructed,'pet'),constructed.source];
}

export function unicodePropertiesOfStrings() {
    const value='one 🇬🇧 two 🇨🇦!';
    const flags=/\p{RGI_Emoji_Flag_Sequence}/gv;
    const rest=/[\p{RGI_Emoji_Flag_Sequence}--\q{🇨🇦}]/gv;
    const emoji='a 1️⃣ b 👩🏽‍🚀 c 🌲 d 👩‍👧'.match(/\p{RGI_Emoji}/gv);
    const caps="AaKkK xyz".match(/[[a-z]--[k]]+/giv);
    return [value.match(flags),value.match(rest),emoji,caps,
        /[\p{Letter}&&\p{ASCII}]/iv.test('λ'),/[\q{\uD83D\uDE00x}]/v.test('😀x')];
}

export function setSyntaxErrors() {
    const issues=[];
    for (const src of ['[^\\q{xy}]','[a--]','[a&&b--c]','\\q{a}','[\\q{x]',
            '[\\q{\\d}]','[x-\\q{ab}]','\\P{RGI_Emoji}','[\\q{a}!!]','[a-b&&c]']) {
        try { new RegExp(src,'v');issues.push(src); }
        catch (e) { issues.push(e.name); }
    }
    return issues;
}

export function forwardReferences() {
    const match=/\k<second>(?<first>a)\k<second>(?<second>b)\k<first>/d.exec('xaba');
    const again=new RegExp('^\\k<a>(?<a>[A-Z]+)\\k<a>$','u');
    let error;
    try { new RegExp('\\k<missing>(?<ok>x)','u'); }catch(e) { error=e.name; }
    return [match?.groups,match?.indices,again.test('ABAB'),again.test('AAB'),error,
        /\k<late>+(?<late>z)/.test('z'),/\k<late>(?<late>x)/.test('x')];
}

export function expandingLookbehind() {
    const run=/(?<=start:a+)b/g;
    const indices=[];
    for (const length of [0,1,255,256,257,8193,7]) {
        const text="start:"+"a".repeat(length)+"b";
        run.lastIndex=0;
        indices.push([run.exec(text)?.index,run.lastIndex]);
    }
    const input="foo  1! fee 3! foo  45!";
    const words=[...input.matchAll(/(?<=foo\s*)(?<word>\d+)/gd)].map(x=>[x[0],x.indices.groups.word]);
    const suffixes=input.match(/(?<!foo +)\d+/g);
    const remaining=new RegExp('(?<=x(?:ab){2,})q','g');
    const codePoints="x😀😀Y".match(/(?<=x[😀]+)Y/u);
    return [indices,words,suffixes,"xababq xabq".replace(remaining,'!'),codePoints,
        /(?<=x\+\*a+)z/.test("x+*az"),/(?<=x[+*]b+)z/.test("x*bz"),/\\A/.test("\\A")];
}

export function flagReaders() {
    const seen=[],a=/x/ymigsud,b=/x/i;
    const first=a.flags;
    Object.defineProperty(a,'global',{configurable:true,get(){
        seen.push('own');
        Object.defineProperty(a,'ignoreCase',{value:false,configurable:true});
        return false;
    }});
    const edited=a.flags;
    delete a.global;
    delete a.ignoreCase;
    const proto=RegExp.prototype;
    const flags=Object.getOwnPropertyDescriptor(proto,'flags').get;
    const saved=Object.getOwnPropertyDescriptor(proto,'sticky');
    let after;
    try {
        Object.defineProperty(proto,'sticky',{get(){seen.push('proto');return true;}});
        after=b.flags;
    } finally { Object.defineProperty(proto,'sticky',saved); }
    const generic=flags.call(new Proxy({hasIndices:1,unicodeSets:true},{get(target,k){
        seen.push(k);
        return target[k];
    }}));
    const alt=Object.create(proto,{multiline:{get(){seen.push('derived');return true;}}});
    Object.setPrototypeOf(b,alt);
    const derived=b.flags;
    Object.setPrototypeOf(b,proto);
    b.exec=function(input) {seen.push(input);return null;};
    const unchanged='x'.replace(b,'new');
    return [first,edited,a.flags,after,generic,derived,b.flags,unchanged,seen];
}

export function reverseCaptures() {
    function result(r,s) {
        const m=r.exec(s);
        if (!m) return null;
        return [m.index,[...m],m.groups,m.indices,m.indices?.groups];
    }
    const subject="x+y=28 abc abcde";
    return [
        result(/(?<=(a+))b/,'aaab'),
        result(/(?<=\k<x>(?<x>a))b/,'aab'),
        result(/(?<=\k<x>(?<x>a))b/,'ab'),
        result(/(?<=([ab]+)([bc]+))$/d,'abc'),
        result(/(?<=([ab]{1,2})([bc]{1,2}))$/d,'abc'),
        result(/(?<=(?<key>[a-z]+)=)\d+/d,'currency=100'),
        result(/(?<=([a-z])+)x/d,'abcx'),
        result(/(?<!(x+))b/d,'ab'),
        result(/(?<=([a-z]+)(?=\d))\d+/d,'abc50'),
        result(/(?<=\1([a-z]+))!/d,'abcabc!'),
        result(/(?<=(😀+))x/du,'😀😀x'),
        result(/(?<=([a-z]+?)\+([a-z]+?))=/d,subject),
        subject.replace(/(?<=([a-z]+)\+([a-z]+))=/,'[$1 $2]')
    ];
}

export function expressionAlternatives() {
    const r=/(?<id>[0-9]+)|(?<id>[a-z]+)/dg;
    const tokens=[..."green 8 blue".matchAll(r)].map(m=>[m[0],m.groups.id,m.indices.groups.id]);
    const names=/(?:(?<k>x)|(?<k>y))\k<k>/.exec('ayyz');
    const source=/(?<\u0078>b)\k<x>/.exec('abb').groups;
    const output="code: 123".replace(/(?<part>[a-z]+)|(?<part>\d+)/g,'[$<part>]');
    const flags=/(?i:foo)(?-i:Bar)/;
    return [tokens,names[0],source,output,flags.test('FOOBar'),flags.test('FOObar'),
            /a(?s:.)b/.test('a\nb'),/(?m:^xyz$)/.test('w\nxyz\nk'),
            /(?s-i:F.)/i.test('f\n')];
}

export function captureRollback() {
    const cases=[
        [/(a)?b\1/,'b'],[/(?<q>x\k<q>)/,'x'],[/\1(a)/,'a'],[/(a\1)/,'a'],
        [/(?:(a)|(b))\1/,'b'],[/(a|(b))+c/,'abac'],[/(a+?)a\1/,'aaaaa'],
        [/(?:()|x)*y/,'xxy'],[/((a)?b)+/,'abbb'],[/(?:|z){2,5}/,'zz'],
        [/(?=(a+))a*b\1/,'baabac'],[/(?!(a))\1b/,'b'],[/(x)?(?:y|z)+/,'yz']
    ];
    return cases.map(([re,text])=>{
        const m=re.exec(text);
        return m&&[m.index,[...m],m.groups];
    });
}

export function wordAndCaseRules() {
    const s='Ωcaté\u0308cat😀_cat cat!';
    return [[...s.matchAll(/\bcat\b/g)].map(m=>m.index),/\Bé/.test('é'),
        /[a-z]/i.test('K'),/[a-z]/iu.test('K'),/\w/i.test('ſ'),/\w/iu.test('ſ'),
        /ss/i.test('ß'),/ß/iu.test('ss'),/Σ/i.test('ς'),/s/i.test('ſ'),
        /^a/m.test('\u0085a'),/\r$/m.test('\r\n'),/^\n/m.test('\r\n'),
        /\v/.test('\n'),/[\b]/.test('\b'),/[\d-a]/.test('-')];
}

export function runtimeGrammar() {
    const rows=[];
    function check(p,f,s){
        let result;
        try {
            const re=new RegExp(p,f), m=re.exec(s);
            result=m?[m.index,m[0],m.slice(1),m.groups??null,m.indices??null]:null;
        } catch(e){ result=e.name; }
        rows.push(result);
    }
    for(const [p,s] of [
        ['\\9','9'],['\\c1','1'],['\\k<q>','k<q>'],
        ['a{','a{'],['a}','a}'],['(?<a>x)(?<a>y)','xy'],['(?i:Hello)','HELLO'],['(?i-i:x)','x'],
        ['!!','!!'],['-/','-/'],['\\p{WSpace}',' '],['\\p{space}',' '],['\\p{sc=Hanb}','A'],
        ['\\A','A'],['\\G','G'],['\\K','K'],['\\R','R'],['\\Qx\\E','QxE'],['\\Bé','é'],['\\bcat\\b','écaté'],['\\bcat\\b','\u0308cat\u0308'],
        ['[\\b]','\b'],['\\z','z'],['\\h','h'],['\\H','H'],['\\p{L}','p{L}'],['\\p{letter}','猫'],['\\p{Letter}','猫'],
        ['\\p{L&}','a'],['\\p{garbage}','?'],['\\p{sc=Greek}','Σ'],['\\p{Script=greek}','Σ'],['\\p{scx=Grek}','Σ'],['\\p{Basic_Emoji}','✅'],
        ['\\p{blk=Greek}','Σ'],['\\p{Alphabetic}', 'w'], ['\\P{ASCII}','あ'],['\\p{ASCII_Hex_Digit}','9'],['\\p{EBase}','\u{1f600}'],['\\x','x'],
        ['\\N{A}','N{A}'],['\\u','u'],['\\u{61}','a'],['\\u{2}','uu'],['\\u{1f600}','\u{1f600}'],['\\uD83D\\uDE00','\u{1f600}'],
        ['\\1(a)','a'],['(a\\1)','a'],['(a)?b\\1','b'],['(?:(a)|(b))\\1','b'],['(?)',''],['\\0','\0'],['\\00','\0'],['\\11','\t'],['\\8','8'],['\\9','9'],['[\\1]','\x01'],['\\377','ÿ'],['\\400',' 0'],['a{','a{'],['a}','a}'],['[]',''],['[^]','\r'],['[&&]','&'],
        ['\\k<unknown>','k<unknown>'],['\\k<q>(?<q>v)','v'],['(?<q>x\\k<q>)','x'],['(?<a>a)?b\\k<a>','b'],
        ['(?<\\u0078>a)\\k<x>','aa'],['(?<x>a)\\k<\\u0078>','aa'],['(?<😀>a)','a'],['(?<α>a)','a'],['(?<x>a)|(?<x>b)','b'],
        ['(?i:a)','A'],['(?ims-x:x)','X'],['(?i-s:a.)','AB'],['\\cJ','\n'],['\\c1','\\c1'],['[\\c1]','\x11'],
        ['\\a','a'],['\\e','e'],['\\v','\n'],['\\v','\v'],['\\V','V'],['\\f','\f'],['\\_','_'],['\\-','-'],['\\!','!'],
        ['\\x2ec','.c'],['\\u002ec','.c'],['[\\d-a]','-'],['^a$','a\n'],['^^ab$','ab\n'],
        ['(?<=([ab]+)([bc]+))$','abc'],['(?<=(?<key>[a-z]+)=)\\d+','fuel=123'],['(?<=([ab]{1,2})([bc]{1,2}))$','abc'],
        ['(?<=\\k<x>(?<x>a))b','aab'],['(?<!a+)x','ax'],['(?<=a*)x','ax'],['(?<=([a-z])+)x','abcx']
    ]) for (const f of ['','u','v']) check(p,f,s);
    for (const f of ['i','iu','iv']) {
        for (const [p,s] of [['\\w','ſ'],['\\w','K'],['\\b','ſ'],['[a-z]','K'],['s','ſ'],['k','K'],['ss','ß'],['ß','ss'],['Σ','ς'],['A','a']])check(p,f,s);
    }
    for (const f of ['m','mu']) {
        for (const [p,s] of [['a$','a\u0085b'],['^a','\u0085a'],['a$','a\r\nb'],['^',''],['x.$','x\r\n'],['^\\n','\r\n'],['\\r$','\r\n']])check(p,f,s);
    }
    return rows;
}

export function unicodeProperties() {
    const upper='\u{16ea0}',lower='\u{16ebb}';
    const results=[
        /\p{Script=Beria_Erfe}/u.test(upper),/\p{scx=Berf}/v.test(lower),
        /\p{General_Category=Uppercase_Letter}/u.test(upper),/\p{Lu}/u.test(upper),
        /\p{Assigned}/u.test(lower),/\p{sc=Unknown}/u.test(upper),/\P{L}/u.test(lower),
        /\p{sc=Hrkt}/u.test('あ'),/\p{IDSU}/u.test('\u2ffe'),
        /\p{MCM}/u.test('\u0300'),/[\p{MCM}&&\p{Modifier_Combining_Mark}]/v.test('\u0300'),
        /\p{RGI_Emoji}/v.exec('\u{1f46f}\u{1f3fb}')[0],
        /\u{16ebb}/iu.test(upper),/[\u{16ea0}]/iv.test(lower),
        /\ua7ce/i.test('\ua7cf'),/[\ua7cf]/i.test('\ua7ce'),
        new RegExp('(?<'+upper+'>.)\\k<'+upper+'>','u').test('xx'),
    ];
    for(const prop of ['Script=Sidetic','sc=Tayo','Script_Extensions=Tolong_Siki',
        'scx=Katakana_Or_Hiragana','sc=Hrkt','sc=Aran','sc=Hntl','sc=Visp','WSpace']) {
        try { results.push(new RegExp('\\p{'+prop+'}','u').test('\u{10940}\u{1e6c0}\u{11db0}')); }
        catch(e) { results.push(e.name); }
    }
    return results;
}

export function observableLastIndex() {
    const re=/a/, log=[];
    const index={valueOf(){log.push('read');return 100;}};
    re.lastIndex=index;
    log.push(re.exec('a')[0],re.test('a'),'a'.match(re)[0],'a'.replace(re,'x'),re.lastIndex===index);
    re.lastIndex=Symbol();
    try { re.exec('a'); } catch(e) { log.push(e.name); }
    re.lastIndex={valueOf(){re.compile('b','y');return 1;}};
    log.push(re.exec('ab')[0],re.lastIndex);
    return log;
}
