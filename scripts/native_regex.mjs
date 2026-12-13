// Reject known semantic gaps at the literal, while its authored location
// is available. Dynamic constructors apply the runtime checks in Regex.cpp.
export function regexLiteral(n,check) {
    const text=n.getText(),end=text.lastIndexOf('/');
    const pattern=text.slice(1,end),flags=text.slice(end+1);
    check(n,/^[dgimsuvy]*$/.test(flags)&&pattern.length<=2048,'unsupported regular expression flags or length');
    try { new RegExp(pattern,flags); } catch { check(n,false,'invalid regular expression'); }
    const groups=[],seen=new Set();
    let sets=0,captures=0,repeats=0;
    for (let i=0;i<pattern.length;i++) {
        const c=pattern[i],reverse=groups.at(-1)?.reverse;
        if (c==='\\') {
            const escape=pattern[++i];
            check(n,!'AGKQRXZEz'.includes(escape),'unsupported regular expression escape');
            if (!sets&&reverse&&escape==='k'&&pattern[i+1]==='<')
                check(n,seen.has(pattern.slice(i+2,pattern.indexOf('>',i+2))),'forward reference in lookbehind');
        } else if (c==='['&&(!sets||flags.includes('v'))) ++sets;
        else if (sets) { if (c===']') --sets; }
        else if (c==='(') {
            const behind=pattern.startsWith('(?<=',i)||pattern.startsWith('(?<!',i);
            const ahead=pattern.startsWith('(?=',i)||pattern.startsWith('(?!',i);
            groups.push({behind,reverse:behind||(!ahead&&reverse),captures,repeats});
            if (!behind&&pattern.startsWith('(?<',i)) {
                seen.add(pattern.slice(i+3,pattern.indexOf('>',i+3)));
                ++captures;
            } else if (pattern[i+1]!=='?') ++captures;
        } else if (c===')') {
            const open=groups.pop();
            check(n,!open.behind||open.repeats===repeats||open.captures===captures,
                'captures in unbounded lookbehind are unsupported');
        } else if (reverse&&(c==='*'||c==='+'||(c==='{'&&/^\{\d+,\}/.test(pattern.slice(i))))) ++repeats;
    }
    return {pattern,flags:[...flags].sort().join('')};
}
