// Resolve the static ES module graph before emitting C++. Keep dependency
// order independent of declaration hoisting. Export aliases name a binding,
// including when the same binding arrives along two different star paths.
import path from 'node:path';

export function linkProject(registry,{ts,check,has,tag,generatedKey,bindingNames}) {
    const K=ts.SyntaxKind;
    function catalogue(record) {
        const explicit=new Map(), stars=[], bindings=new Map(), requests=new Set();
        const add=(site,name,binding)=>{
            check(site,!explicit.has(name),'duplicate export '+name);
            explicit.set(name,{site,...binding});
        };
        for (const s of record.unit.statements) {
            let dep;
            if (ts.isImportDeclaration(s)||ts.isExportDeclaration(s)&&s.moduleSpecifier) {
                const n=s.moduleSpecifier;
                check(s,n&&ts.isStringLiteral(n)&&!s.attributes,'expected string module specifier without attributes');
                const spec=n.text;
                const name=spec==='judas'?spec:path.posix.join(path.posix.dirname(record.path),spec);
                check(n,(spec==='judas'||(/^\.{1,2}\//.test(spec)&&name!=='judas'))&&registry.has(name),
                    'unregistered module '+spec);
                requests.add(name);
                dep=registry.get(name);
            }
            if (ts.isImportDeclaration(s)) {
                const clause=s.importClause, names=clause?.namedBindings;
                if (clause?.name) bindings.set(clause.name.text,{site:clause,dep,key:'default'});
                if (names&&ts.isNamespaceImport(names)) bindings.set(names.name.text,{site:names,dep});
                else for (const item of names?.elements??[])
                    bindings.set(item.name.text,{site:item,dep,key:(item.propertyName??item.name).text});
            } else if (ts.isExportAssignment(s)) {
                check(s,!s.isExportEquals,'expected ES module export');
                add(s,'default',{local:generatedKey(s)});
            } else if (ts.isExportDeclaration(s)) {
                if (!s.exportClause) stars.push(dep);
                else if (ts.isNamespaceExport(s.exportClause)) add(s,s.exportClause.name.text,{dep});
                else for (const item of s.exportClause.elements) {
                    const key=(item.propertyName??item.name).text;
                    add(item,item.name.text,dep?{dep,key}:{local:key});
                }
            } else if (has(s,K.ExportKeyword)) {
                if (tag(s)) add(s,has(s,K.DefaultKeyword)?'default':generatedKey(s),{local:generatedKey(s)});
                else if (ts.isVariableStatement(s))
                    for (const d of s.declarationList.declarations) for (const key of bindingNames(d.name))
                        add(d,key,{local:key});
                else check(s,false,'unsupported export declaration');
            }
        }
        Object.assign(record,{explicit,stars,bindings,imports:[...requests],names:new Set(explicit.keys())});
    }
    for (const record of registry.values()) catalogue(record);
    // Star exports can form cycles. Names propagate until the set is closed.
    let changed;
    do {
        changed=false;
        for (const rec of registry.values()) for (const dep of rec.stars)
            for (const key of dep.names) if (key!=='default'&&!rec.names.has(key)) {
                rec.names.add(key);
                changed=true;
            }
    } while (changed);

    const ambiguous=Symbol('ambiguous');
    function resolve(rec,key,seen=new Map()) {
        if (!rec.names.has(key)||seen.get(rec)?.has(key)) return;
        if (!seen.has(rec)) seen.set(rec,new Set());
        seen.get(rec).add(key);
        const item=rec.explicit.get(key);
        if (item) {
            const request=item.dep?item:rec.bindings.get(item.local);
            if (!request) return {owner:rec,local:item.local,key,site:item.site};
            if (request.key===undefined) return {namespace:request.dep};
            return resolve(request.dep,request.key,seen);
        }
        let found;
        for (const dep of rec.stars) {
            const next=resolve(dep,key,seen);
            if (!next) continue;
            if (next===ambiguous || found && (found.owner!==next.owner ||
                found.local!==next.local || found.namespace!==next.namespace)) return ambiguous;
            found=next;
        }
        return found;
    }
    for (const rec of registry.values()) {
        rec.exports=new Map();
        for (const key of [...rec.names].sort()) {
            const target=resolve(rec,key);
            if (rec.explicit.has(key))
                check(rec.explicit.get(key).site,target&&target!==ambiguous,'unresolved or ambiguous export '+key);
            if (target&&target!==ambiguous) rec.exports.set(key,target);
        }
    }
    for (const rec of registry.values()) for (const {site,dep,key} of rec.bindings.values()) {
        if (key!==undefined) check(site,dep.exports.has(key),'module '+dep.path+' has no unambiguous export '+key);
    }
}
