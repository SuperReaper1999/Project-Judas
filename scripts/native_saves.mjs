// Emit only validated literals. Do not evaluate project source at export time.
export function saveRequest(ts, call, literal, check) {
    const K = ts.SyntaxKind;
    const op = call.expression.name.text;
    const [slot, options] = call.arguments;
    check(call, ['save','load'].includes(op) && call.arguments.length >= 1 &&
        call.arguments.length <= 2 && ts.isStringLiteral(slot) && !slot.text.includes('\0'),
        'expected saves.save or saves.load with a literal slot');
    function data(node, depth) {
        check(node,depth < 16,'save options too deeply nested');
        if (ts.isObjectLiteralExpression(node)) {
            const result = Object.create(null);
            for (const field of node.properties) {
                check(field,ts.isPropertyAssignment(field) && (ts.isIdentifier(field.name) ||
                    ts.isStringLiteral(field.name)), 'expected literal save option or metadata property');
                const key = field.name.text;
                check(field,key !== '__proto__' && !(key in result),'invalid or duplicate save property');
                result[key] = data(field.initializer,depth + 1);
            }
            return result;
        }
        if (ts.isArrayLiteralExpression(node)) return node.elements.map(e => data(e,depth + 1));
        if (ts.isStringLiteral(node)) return node.text;
        if (ts.isNumericLiteral(node) && Number.isFinite(Number(node.text))) return Number(node.text);
        if (ts.isPrefixUnaryExpression(node) && node.operator === K.MinusToken &&
            ts.isNumericLiteral(node.operand)) return -data(node.operand,depth + 1);
        if (node.kind === K.TrueKeyword || node.kind === K.FalseKeyword) return node.kind === K.TrueKeyword;
        if (node.kind === K.NullKeyword) return null;
        check(node,false,'expected literal save metadata');
    }
    if (options) check(options,ts.isObjectLiteralExpression(options),'expected literal save options');
    const opts = options ? data(options,0) : {};
    check(call,Object.keys(opts).every(k => op === 'save' ? ['name','metadata'].includes(k) : k === 'migrate') &&
        (!('name' in opts) || typeof opts.name === 'string') &&
        (!('migrate' in opts) || typeof opts.migrate === 'boolean'), 'unsupported save/load options');
    const metadata = 'metadata' in opts ? JSON.stringify(opts.metadata) : '{}';
    return 'ui.request(' + [literal(op),literal(slot.text),literal(opts.name ?? ''),
        literal(metadata),opts.migrate ?? false].join(', ') + ')';
}
