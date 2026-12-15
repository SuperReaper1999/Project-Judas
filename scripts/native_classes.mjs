// TypeScript 5.9 parses obj?.#x with a full JS AST, then flags it as a
// TypeScript restriction. Accept just this property form. Lexical checks
// still resolve the private name and reject illegal writes and deletes.
export function optionalPrivate(ts,d) {
    if (d.code!==18030||!d.file||d.start===undefined) return false;
    const n=ts.getTokenAtPosition(d.file,d.start);
    return ts.isPrivateIdentifier(n)&&n.parent&&ts.isPropertyAccessExpression(n.parent)&&
        n.parent.name===n&&ts.isOptionalChain(n.parent);
}

// Enter private slots while the surrounding class scope is active.
// Accessors are one brand with two methods. Their identities must be
// shared across instances but distinct on each evaluation of the class.
export function classMembers(s,{ts,has,check,name,declare,lookup,computed,property}) {
    const K=ts.SyntaxKind;
    let out='';
    // The private environment is lexical. Allocate every brand
    // before evaluating any computed key or static initializer.
    const privates=new Map(), methods=new Map();
    const mode=m=>ts.isGetAccessor(m)?'g':ts.isSetAccessor(m)?'s':
        ts.isPrivateIdentifier(m.name)&&ts.isMethodDeclaration(m)?'m':'v';
    for (const m of s.members) {
        // The parser can accept type-only syntax even with ScriptKind.JS.
        // Silently dropping those tokens changes the authored program.
        if (ts.isPropertyDeclaration(m)) {
            const annotation=m.exclamationToken||m.questionToken||m.type;
            if (annotation) check(annotation,false,'TypeScript field annotations are not valid JudasJS');
        }
        if (!m.name||!ts.isPrivateIdentifier(m.name)) continue;
        const key=m.name.text, prior=privates.get(key), kind=mode(m), shared=!!has(m,K.StaticKeyword);
        check(m,key!=='#constructor','invalid private constructor name');
        if (prior) {
            check(m,shared===prior.shared&&['gs','sg'].includes(prior.kind+kind),'duplicate private name '+key);
            prior.kind+=kind;
        } else {
            privates.set(key,{kind,shared});
            declare(m,key,true);
            out+=lookup(m.name)+'=c.privateKey();\n';
        }
        if (!shared&&kind!=='v') {
            const hidden='<'+name()+'>';
            declare(m,hidden,true);
            methods.set(m,{hidden,kind});
        }
    }
    for (const m of s.members) {
        if (m.name&&ts.isComputedPropertyName(m.name)) {
            const hidden='<'+name()+'>';
            declare(m,hidden,true);
            out+=lookup(m,hidden)+'=V('+property(m.name)+');\n';
            computed.set(m.name,hidden);
        }
    }
    return {out,mode,methods};
}
