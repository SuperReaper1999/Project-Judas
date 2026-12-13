// A declaration, parameter, loop binding or assignment pattern all unpack
// in source order. Arrays consume an iterator (including holes). Object
// rest excludes already visited keys without reading those getters twice.
export function patterns({ts,check,temp,lookup,expr,property,ref,referenceType,store}) {
    function assign(pattern,value,declare) {
        const out=[];
        function save(code) {
            const t=temp();
            out.push(t+'='+code);
            return t;
        }
        function consume(node,source,initializer) {
            if (ts.isParenthesizedExpression(node)) return consume(node.expression,source,initializer);
            if (ts.isBinaryExpression(node)&&node.operatorToken.kind===ts.SyntaxKind.EqualsToken)
                return consume(node.left,source,node.right);
            const array=ts.isArrayBindingPattern(node)||ts.isArrayLiteralExpression(node);
            const object=ts.isObjectBindingPattern(node)||ts.isObjectLiteralExpression(node);
            let target;
            if (!array&&!object&&!ts.isIdentifier(node)) {
                check(node,!declare&&!node.questionDotToken,'invalid assignment pattern');
                target=temp(referenceType(node));
                out.push(target+'='+ref(node,true));
            }
            if (initializer) {
                const fetched=save(source);
                source='('+fetched+'.none()?'+expr(initializer)+':'+fetched+')';
            }
            if (!array&&!object) {
                out.push(target?store(node,target,source):
                    lookup(node,node.text,!declare,declare)+'=canonical('+source+')');
                return;
            }
            const base=save('canonical('+source+')');
            if (array) {
                const cursor=save('c.iterator('+base+')'),start=out.length;
                for (const [i,entry] of node.elements.entries()) {
                    const next='c.nextValue('+cursor+')';
                    if (ts.isOmittedExpression(entry)) { out.push('(void)'+next); continue; }
                    const rest=entry.dotDotDotToken||ts.isSpreadElement(entry);
                    check(entry,!rest||i===node.elements.length-1,'rest must be last');
                    const name=ts.isBindingElement(entry)?entry.name:rest?entry.expression:entry;
                    consume(name,rest?'c.array(c.values('+cursor+'))':next,
                        ts.isBindingElement(entry)?entry.initializer:undefined);
                }
                const body=out.splice(start);
                out.push('([&]() { IteratorScope close{c,'+cursor+'}; '+
                    body.map(s=>'(void)('+s+');').join(' ')+' }())');
                return;
            }
            out.push('requireObject('+base+')');
            const excluded=[], entries=node.elements??node.properties;
            for (const [i,entry] of entries.entries()) {
                if (entry.dotDotDotToken||ts.isSpreadAssignment(entry)) {
                    check(entry,i===entries.length-1,'rest must be last');
                    consume(entry.name??entry.expression,'c.omit('+base+',{'+excluded.join(',')+'})');
                    continue;
                }
                const name=entry.propertyName??entry.name;
                check(entry,!!name,'invalid object binding');
                const key=ts.isComputedPropertyName(name)?save('V('+property(name)+')'):'V('+property(name)+')';
                excluded.push(key);
                const read='c.get({'+base+','+key+'})';
                if (ts.isBindingElement(entry)) consume(entry.name,read,entry.initializer);
                else if (ts.isShorthandPropertyAssignment(entry)) consume(entry.name,read,entry.objectAssignmentInitializer);
                else {
                    check(entry,ts.isPropertyAssignment(entry),'invalid assignment property');
                    consume(entry.initializer,read);
                }
            }
        }
        const rhs=save('canonical('+value+')');
        consume(pattern,rhs);
        return '('+out.join(',\n')+','+rhs+')';
    }
    function bind(node,value,declare=true) {
        if (ts.isIdentifier(node)) return lookup(node,node.text,!declare,declare)+'=canonical('+value+');\n';
        return '(void)'+assign(node,value,declare)+';\n';
    }
    return {bind,assign};
}
