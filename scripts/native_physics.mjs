// Spatial queries are synchronous snapshots. The generated filter's lists
// only live until the engine call returns.
export function spatialCall(ts, call, resolve, scalar, literal, check) {
    const K = ts.SyntaxKind;
    const name = call.expression.name.text;
    const args = call.arguments;
    function vector(e) {
        const v = resolve(e);
        check(e,v?.type === 'Vector','expected a Vec3 for physics.' + name);
        return v.id;
    }
    if (name === 'gravity') {
        check(call,args.length === 1,'expected physics.gravity(point)');
        return {type:'Vector',id:'queries(motion).gravity(' + vector(args[0]) + ')'};
    }
    const sphere = name === 'sphereCast';
    check(call,sphere || name === 'raycast','unsupported physics method ' + name);
    const n = sphere ? 4 : 3;
    check(call,args.length === n || args.length === n+1,'wrong physics.' + name + ' arity');
    const fields = new Map(), lists = ['includeLayers','excludeLayers','requiredTags','excludedTags','ignored'];
    if (args[n]) {
        check(args[n],ts.isObjectLiteralExpression(args[n]),'expected literal spatial query filter');
        for (const field of args[n].properties) {
            check(field,ts.isPropertyAssignment(field) && ts.isIdentifier(field.name),
                'expected named spatial query option');
            const key = field.name.text, v = field.initializer;
            check(field,!fields.has(key),'duplicate spatial query option ' + key);
            if (key === 'includeSensors') {
                check(v,v.kind === K.TrueKeyword || v.kind === K.FalseKeyword,'expected boolean includeSensors');
                fields.set(key,v.kind === K.TrueKeyword);
                continue;
            }
            check(field,lists.includes(key),'unknown spatial query option ' + key);
            check(v,ts.isArrayLiteralExpression(v) && v.elements.length <= (key === 'ignored' ? 256 : 64),
                'expected bounded array for ' + key);
            const items = v.elements.map(item => {
                if (key === 'ignored') {
                    const ref = resolve(item);
                    check(item,ref?.type === 'EntityRef','expected an ignored entity');
                    return ref.id + '.id';
                }
                check(item,ts.isStringLiteral(item) && !item.text.includes('\0'),'expected literal category name');
                return literal(item.text);
            });
            fields.set(key,'{' + items.join(', ') + '}');
        }
    }
    const options = [fields.get('includeSensors') ?? false, fields.has('includeLayers'),
        ...lists.map(key => fields.get(key) ?? '{}')];
    const values = [sphere,vector(args[0]),sphere ? scalar(args[1]) : '0.0',
        vector(args[n-2]),scalar(args[n-1]),'QueryFilter{' + options.join(', ') + '}'];
    return {type:'QueryHit',id:'queries(motion).cast(' + values.join(', ') + ')'};
}
