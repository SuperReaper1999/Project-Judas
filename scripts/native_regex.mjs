// Check literal grammar while the author's location is available. The
// player receives the unmodified pattern. Some supported build hosts
// predate scoped modifiers and duplicate names in disjoint alternatives,
// so reduce only those constructs for the host's syntax checker.
function checkedPattern(pattern,flags) {
    const sets=flags.includes('v'),unicode=sets||flags.includes('u');
    const branches=[{id:-1,choice:0}],names=new Map();
    let out='',level=0;
    function disjoint(a,b) {
        for (let k=0;k<Math.min(a.length,b.length);k++) {
            if (a[k].id!==b[k].id) break;
            if (a[k].choice!==b[k].choice) return true;
        }
        return false;
    }
    for (let i=0;i<pattern.length;i++) {
        const c=pattern[i];
        out+=c;
        if (c==='\\') {
            if (unicode&&/[pP]/.test(pattern[i+1]??'')&&pattern[i+2]==='{') {
                const end=pattern.indexOf('}',i+3);
                const key=pattern.slice(i+3,end);
                if (key==='WSpace') throw Error('unknown Unicode property');
                // The player also accepts the empty Hrkt script, two newer
                // binary properties and four scripts added in Unicode 17.
                // Older build hosts only need to check surrounding syntax.
                if (end>=0&&(/^(?:IDSU|IDS_Unary_Operator|MCM|Modifier_Combining_Mark)$/.test(key)||
                    /^(?:scx?|Script|Script_Extensions)=(?:Hrkt|Katakana_Or_Hiragana|Berf|Beria_Erfe|Sidt|Sidetic|Tayo|Tai_Yo|Tols|Tolong_Siki)$/.test(key))) {
                    out+=pattern[i+1]+'{L}';
                    i=end;
                    continue;
                }
            }
            if (++i<pattern.length) out+=pattern[i];
            continue;
        }
        if (c==='['&&(!level||sets)) {
            if (++level>64) throw Error('Unicode set nesting limit');
            continue;
        }
        if (level) { if (c===']') --level; continue; }
        if (sets&&('-/'.includes(c)||(c===pattern[i+1]&&'!#%&,:;<=>@\x60~'.includes(c))))
            throw Error('reserved Unicode sets punctuation');
        if (c==='|') ++branches.at(-1).choice;
        if (c===')'&&branches.length>1) branches.pop();
        if (c!=='(') continue;
        if (branches.length>=64) throw Error('regular expression nesting limit');
        if (pattern.startsWith('(?<',i)&&!['=','!'].includes(pattern[i+3])) {
            const end=pattern.indexOf('>',i+3);
            if (end<0) throw Error('unclosed group name');
            const raw=pattern.slice(i+3,end);
            // Validate and decode escaped names before checking duplicate
            // alternatives. Keep numbering by retaining every capture.
            if (!/^(?:[$_\p{ID_Continue}\u200c\u200d]|\\u(?:[a-fA-F0-9]{4}|\{[a-fA-F0-9]+\}))+$/u.test(raw))
                throw Error('invalid group name');
            const declaration=new RegExp('(?<'+raw+'>)','u');
            const [name]=Object.keys(declaration.exec('').groups);
            const paths=names.get(name)??[];
            if (paths.some(other=>!disjoint(branches,other))) throw Error('duplicate group name');
            if (!paths.length) out+=pattern.slice(i+1,end+1);
            paths.push(branches.map(x=>({...x})));
            names.set(name,paths);
            i=end;
        } else if (pattern[i+1]==='?'&&/[ims-]/.test(pattern[i+2]??'')) {
            const head=/^\(\?([ims]*)(?:-([ims]+))?:/.exec(pattern.slice(i));
            const flags=head&&head[1]+(head[2]??'');
            if (!flags||new Set(flags).size!==flags.length) throw Error('invalid modifier');
            out+='?:';
            i+=head[0].length-1;
        }
        branches.push({id:i,choice:0});
    }
    return out;
}

export function regexLiteral(n,check) {
    const text=n.getText(),end=text.lastIndexOf('/');
    const pattern=text.slice(1,end),flags=text.slice(end+1);
    check(n,/^[dgimsuvy]*$/.test(flags)&&pattern.length<=2048,'unsupported regular expression flags or length');
    try { new RegExp(checkedPattern(pattern,flags),flags); }
    catch (e) { check(n,false,'invalid regular expression: '+e.message); }
    return {pattern,flags:[...flags].sort().join('')};
}
