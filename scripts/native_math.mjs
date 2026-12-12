// The list remains ordered and the predicate is a component existence read.
// Arbitrary callbacks and side effects must stay outside this lowering.
export function entityOperation(ts, e, resolve, check) {
    if (!ts.isCallExpression(e) || e.questionDotToken || !ts.isPropertyAccessExpression(e.expression) ||
        e.expression.questionDotToken) return null;
    const op = e.expression.name.text;
    function callback(call) {
        const fn = call.arguments[0];
        check(call, call.arguments.length === 1 && ts.isArrowFunction(fn) && !fn.modifiers &&
            fn.parameters.length === 1 && ts.isIdentifier(fn.parameters[0].name) &&
            !fn.parameters[0].initializer && !fn.parameters[0].dotDotDotToken,
            'expected one simple entity predicate');
        return [fn.parameters[0].name.text,fn.body];
    }
    if (op === 'filter') {
        const list = resolve(e.expression.expression);
        check(e, list?.type === 'EntityList', 'filter requires an entity list');
        const [name, pred] = callback(e);
        const neg = ts.isPrefixUnaryExpression(pred) && pred.operator === ts.SyntaxKind.ExclamationToken;
        const prop = neg ? pred.operand : pred;
        check(prop, ts.isPropertyAccessExpression(prop) && !prop.questionDotToken &&
            ts.isIdentifier(prop.expression) && prop.expression.text === name &&
            ['wheel','powertrain'].includes(prop.name.text), 'expected wheel or powertrain component predicate');
        return {type:'EntityList', text:list.text + '.filter(Component::' + prop.name.text + ', ' + !neg + ')'};
    }
    if (op !== 'min' || !ts.isIdentifier(e.expression.expression) || e.expression.expression.text !== 'Math' ||
        e.arguments.length !== 1 || !ts.isSpreadElement(e.arguments[0])) return null;
    const map = e.arguments[0].expression;
    check(map, ts.isCallExpression(map) && !map.questionDotToken && ts.isPropertyAccessExpression(map.expression) &&
        !map.expression.questionDotToken && map.expression.name.text === 'map', 'expected spread of wheel mounts');
    const list = resolve(map.expression.expression);
    check(map, list?.type === 'EntityList', 'expected wheel entity list');
    const [name, body] = callback(map);
    check(body, ts.isBinaryExpression(body) && body.operatorToken.kind === ts.SyntaxKind.QuestionQuestionToken &&
        ts.isIdentifier(body.right) && body.right.text === 'Infinity' && name !== 'Infinity',
        'expected optional wheel mount with Infinity fallback');
    let n = body.left;
    const axis = ts.isPropertyAccessExpression(n) && n.name.text;
    check(n, ['x','y','z'].includes(axis), 'expected wheel mount component');
    for (const field of [axis,'mount','settings','wheel']) {
        check(n, ts.isPropertyAccessExpression(n) && n.name.text === field &&
            !!n.questionDotToken === (field === 'settings'), 'expected wheel?.settings.mount component');
        n = n.expression;
    }
    check(n, ts.isIdentifier(n) && n.text === name, 'expected mapped wheel entity');
    return {type:'double', text:list.text + '.minimumMount(&Vector::' + axis + ')'};
}

// Closed, pure module helpers. Infer monomorphic signatures from the uses
// of each argument. Emit callees before callers, rejecting dependency cycles.
export function lowerMath(ts, declarations, output, check, numberLiteral, stringView, local) {
    const K = ts.SyntaxKind;
    const bindings = new Map(), visiting = new Set(), functions = new Map();
    const prefix = (local ? 'localMath' : 'math') + output.length + '_';
    const code = [];
    const value = (type, text) => ({type, text});
    const scalar = text => value('double', text);
    function expect(e, v, type) {
        if (!v.type && v.param) v.type = type;
        if (v.type === 'Quaternion' && type === 'Vector') return 'xyz(' + v.text + ')';
        check(e, v.type === type, 'expected ' + type + ' in math helper');
        return v.text;
    }
    for (const stmt of declarations) {
        const variable = ts.isVariableStatement(stmt);
        const list = stmt.declarationList;
        if (variable) check(stmt, list.declarations.length === 1 && (list.flags & ts.NodeFlags.Const),
            'expected a single const helper');
        const decl = variable ? list.declarations[0] : stmt;
        check(stmt, decl.name && ts.isIdentifier(decl.name) && decl.name.text !== 'Math' &&
            !bindings.has(decl.name.text) && (!stmt.modifiers ||
                (stmt.modifiers.length === 1 && stmt.modifiers[0].kind === K.ExportKeyword)),
            'invalid math binding');
        const fn = variable ? decl.initializer : stmt;
        check(stmt, fn && !fn.asteriskToken && (!variable || !fn.modifiers), 'expected synchronous helper');
        const entry = {node: fn, id: prefix + bindings.size, exported: !!stmt.modifiers};
        bindings.set(decl.name.text, entry);
        if (ts.isArrowFunction(fn) || ts.isFunctionDeclaration(fn)) functions.set(decl.name.text, entry);
    }
    function resolve(name, origin) {
        const entry = bindings.get(name);
        check(origin, entry && !visiting.has(entry) && visiting.size < 48, 'unknown or recursive math binding ' + name);
        if (entry.type) return entry;
        visiting.add(entry);
        const fn = entry.node;
        const scope = new Map();
        let serial = 0;
        const num = e => expect(e, expr(e), 'double');
        const bool = e => {
            const result = expr(e);
            if (result.type === 'double') return '(finiteValue(' + result.text + ') != 0)';
            return expect(e, result, 'bool');
        };
        function expr(e) {
            if (ts.isIdentifier(e)) {
                if (scope.has(e.text)) {
                    const v = scope.get(e.text);
                    if (v.components) check(e, ts.isPropertyAccessExpression(e.parent) ||
                        (ts.isPropertyAssignment(e.parent) && ts.isReturnStatement(e.parent.parent.parent)),
                        'mutable vector cannot escape before return');
                    return v;
                }
                const target = resolve(e.text, e);
                check(e, !target.args, 'expected a math value');
                return value(target.type, target.id);
            }
            if (e.kind === K.TrueKeyword || e.kind === K.FalseKeyword)
                return value('bool', e.kind === K.TrueKeyword ? 'true' : 'false');
            if (ts.isPrefixUnaryExpression(e) && e.operator === K.ExclamationToken)
                return value('bool', '(!' + bool(e.operand) + ')');
            if (ts.isNumericLiteral(e)) return scalar(numberLiteral(e));
            if (ts.isParenthesizedExpression(e)) return expr(e.expression);
            if (ts.isPrefixUnaryExpression(e) && e.operator === K.MinusToken)
                return scalar('(-' + num(e.operand) + ')');
            if (ts.isElementAccessExpression(e) && !e.questionDotToken && ts.isIdentifier(e.expression)) {
                const row = scope.get(e.expression.text);
                check(e, row?.type === 'row', 'expected local numeric array, helper parameter indexing requires a buffer function');
                return scalar(row.text + '.get(' + num(e.argumentExpression) + ')');
            }
            if (ts.isBinaryExpression(e)) {
                const op = e.operatorToken.kind;
                if (op === K.PercentToken) return scalar('std::fmod(' + num(e.left) + ',' + num(e.right) + ')');
                if (op === K.AmpersandAmpersandToken)
                    return value('bool', '(' + bool(e.left) + ' && ' + bool(e.right) + ')');
                if (op === K.BarBarToken) {
                    if (!ts.isNumericLiteral(e.right)) return value('bool', '(' + bool(e.left) + ' || ' + bool(e.right) + ')');
                    return scalar('nonzero(' + num(e.left) + ', ' + num(e.right) + ')');
                }
                if (op === K.EqualsEqualsEqualsToken || op === K.ExclamationEqualsEqualsToken)
                    return value('bool', '(' + num(e.left) + (op === K.EqualsEqualsEqualsToken ? ' == ' : ' != ') + num(e.right) + ')');
                const compare = [K.GreaterThanToken, K.LessThanToken].includes(op);
                check(e, compare || [K.PlusToken,K.MinusToken,K.AsteriskToken,K.SlashToken].includes(op),
                    'unsupported math operator');
                return value(compare ? 'bool' : 'double',
                    '(' + num(e.left) + ' ' + e.operatorToken.getText() + ' ' + num(e.right) + ')');
            }
            if (ts.isConditionalExpression(e)) {
                const cond = bool(e.condition);
                const yes = expr(e.whenTrue), no = expr(e.whenFalse);
                check(e, yes.type && yes.type === no.type, 'conditional math shapes differ');
                return value(yes.type, '(' + cond + ' ? ' + yes.text + ' : ' + no.text + ')');
            }
            if (ts.isPropertyAccessExpression(e) && !e.questionDotToken) {
                const base = expr(e.expression), field = e.name.text;
                if (['children','transform','velocity'].includes(field)) {
                    expect(e, base, 'EntityRef');
                    const kind = {children:'EntityList', transform:'RigidTransform', velocity:'Vector'}[field];
                    return value(kind, base.text + '.' + field + '()');
                }
                if (base.field) {
                    check(e, base.field === field, 'only one mutable numeric field per parameter');
                    return scalar(base.text);
                }
                if (field === 'scale' || (base.type === 'ScaledTransform' && ['rotation','position'].includes(field))) {
                    expect(e, base, 'ScaledTransform');
                    return value(field === 'rotation' ? 'Quaternion' : 'Vector', base.text + '.' + field);
                }
                if (field === 'rotation' || field === 'position') {
                    expect(e, base, 'RigidTransform');
                    return value(field === 'rotation' ? 'Quaternion' : 'Vector', base.text + '.' + field);
                }
                if (field === 'powertrain' || field === 'wheel')
                    check(e, false, 'unsupported component handle ' + field + ' in helper');
                check(e, ['x','y','z','w'].includes(field), 'unknown math component ' + field);
                expect(e, base, field === 'w' ? 'Quaternion' : 'Vector');
                return scalar(base.text + '.' + field);
            }
            if (ts.isArrayLiteralExpression(e)) {
                check(e, e.elements.length && e.elements.length <= 64, 'expected bounded numeric result');
                const type = 'std::array<double,' + e.elements.length + '>';
                return value(type, type + '{{' + e.elements.map(num).join(',') + '}}');
            }
            if (ts.isObjectLiteralExpression(e)) {
                if (e.properties.length === 1 && ts.isSpreadAssignment(e.properties[0])) {
                    const source = expr(e.properties[0].expression);
                    check(e, ['Vector','Quaternion'].includes(source.type), 'expected vector copy');
                    return value(source.type, source.text);
                }
                if (e.properties.length === 2 && e.properties.some(ts.isSpreadAssignment)) {
                    const first = ts.isSpreadAssignment(e.properties[0]);
                    const extra = e.properties[first ? 1 : 0];
                    check(extra, ts.isPropertyAssignment(extra) && ts.isIdentifier(extra.name) &&
                        extra.name.text === 'w', 'expected a vector spread and w');
                    const v = expr(e.properties[first ? 0 : 1].expression);
                    // A trailing quaternion spread would overwrite w. Do not
                    // silently project such arguments to xyz at a caller.
                    if (!first) {
                        check(e, !v.type || v.type === 'Vector', 'expected Vec3 after w');
                        v.exactVector = true;
                    }
                    const source = expect(e, v, 'Vector');
                    return value('Quaternion', 'withW(' + source + ',' + num(extra.initializer) + ')');
                }
                const components = new Map();
                for (const p of e.properties) {
                    check(p, (ts.isPropertyAssignment(p) || (ts.isShorthandPropertyAssignment(p) &&
                        !p.objectAssignmentInitializer)) && ts.isIdentifier(p.name) &&
                        !components.has(p.name.text), 'expected unique vector components');
                    components.set(p.name.text, num(p.initializer || p.name));
                }
                const type = components.has('w') ? 'Quaternion' : 'Vector';
                const axes = type === 'Vector' ? ['x','y','z'] : ['w','x','y','z'];
                check(e, components.size === axes.length && axes.every(a => components.has(a)),
                    'expected xyz or wxyz components');
                return {...value(type, type + '{' + axes.map(a => components.get(a)).join(',') + '}'), fresh:true};
            }
            if (ts.isCallExpression(e) && !e.questionDotToken) {
                const query = entityOperation(ts, e, expr, check);
                if (query) return query;
                const f = e.expression;
                if (ts.isIdentifier(f) && !scope.has(f.text)) {
                    const target = resolve(f.text, e);
                    check(e, target.args && !target.fields.some(Boolean) && !target.keys && e.arguments.length >= target.min &&
                        e.arguments.length <= target.args.length, 'wrong math helper arity');
                    const args = e.arguments.map((a,i) => {
                        const arg = expr(a);
                        if (target.exactVectors[i]) {
                            check(a, !arg.type || arg.type === 'Vector', 'expected Vec3 after w');
                            arg.exactVector = true;
                        }
                        return expect(a, arg, target.args[i]);
                    });
                    return {...value(target.type, target.id + '(' + args.join(',') + ')'), fresh:target.fresh};
                }
                if (ts.isPropertyAccessExpression(f) && !f.questionDotToken &&
                    ts.isIdentifier(f.expression) && f.expression.text === 'Math') {
                    const op = f.name.text;
                    const arity = new Map([['sqrt',1],['sin',1],['cos',1],['abs',1],['sign',1],['min',2],['max',2],['hypot',3]]);
                    check(e, arity.get(op) === e.arguments.length || (op === 'hypot' && [2,4].includes(e.arguments.length)),
                        'unsupported math intrinsic or arity');
                    const args = e.arguments.map(num);
                    if (op === 'sign') return scalar('numberSign(' + args[0] + ')');
                    if (args.length === 4) return scalar('std::hypot(std::hypot(' + args.slice(0,2).join(',') +
                        '),std::hypot(' + args.slice(2).join(',') + '))');
                    return scalar('std::' + op + '(' + args.join(',') + ')');
                }
            }
            if (ts.isTemplateExpression(e)) {
                const parts = ['std::string(' + stringView(e.head.text) + ')'];
                for (const span of e.templateSpans) {
                    const call = span.expression;
                    check(call, ts.isCallExpression(call) && !call.questionDotToken &&
                        ts.isPropertyAccessExpression(call.expression) && !call.expression.questionDotToken &&
                        call.expression.name.text === 'toFixed' && call.arguments.length === 1 &&
                        ts.isNumericLiteral(call.arguments[0]) && call.arguments[0].text === '2',
                        'expected numeric toFixed(2) interpolation');
                    parts.push('fixedTwo(' + num(call.expression.expression) + ')',
                        'std::string(' + stringView(span.literal.text) + ')');
                }
                return value('std::string', '(' + parts.join(' + ') + ')');
            }
            if (ts.isCallExpression(e) && ts.isPropertyAccessExpression(e.expression))
                check(e, false, 'unsupported helper method ' + e.expression.name.text);
            check(e, false, 'unsupported math helper expression');
        }
        if (!functions.has(name)) {
            const result = expr(fn);
            check(fn, result.type === 'Vector' || result.type === 'Quaternion', 'expected constant vector');
            entry.type = result.type;
            code.push('[[maybe_unused]] static const auto ' + entry.id + ' = ' + result.text + ';');
        } else {
            check(fn, fn.body && fn.parameters.length <= 8 && fn.getWidth() <= 8192, 'invalid math helper');
            const params = [];
            entry.min = fn.parameters.length;
            for (const p of fn.parameters) {
                check(p, ts.isIdentifier(p.name) && !p.dotDotDotToken && !scope.has(p.name.text) &&
                    !bindings.has(p.name.text) && p.name.text !== 'Math', 'invalid math parameter');
                if (p.initializer) {
                    function validateDefault(node) {
                        if (ts.isIdentifier(node))
                            check(node, !scope.has(node.text), 'default argument depends on another parameter');
                        ts.forEachChild(node, validateDefault);
                    }
                    validateDefault(p.initializer);
                }
                const initial = p.initializer && expr(p.initializer);
                if (initial) entry.min = Math.min(entry.min, params.length);
                else check(p, entry.min === fn.parameters.length, 'required parameter after default');
                const local = {param:true, text:'p' + params.length, type:initial?.type, initial};
                scope.set(p.name.text, local);
                params.push(local);
            }
            // A quaternion can also be used as xyz, even before w is read.
            const divided = new Set();
            function mark(node) {
                if (ts.isPropertyAccessExpression(node) && ts.isIdentifier(node.expression) &&
                    node.name.text === 'scale' && scope.has(node.expression.text))
                    expect(node, scope.get(node.expression.text), 'ScaledTransform');
                if (ts.isBinaryExpression(node) && node.operatorToken.kind === K.SlashEqualsToken &&
                    ts.isPropertyAccessExpression(node.left) && ts.isIdentifier(node.left.expression))
                    divided.add(node.left.expression.text);
                if (ts.isBinaryExpression(node) && node.operatorToken.kind === K.EqualsToken &&
                    ts.isPropertyAccessExpression(node.left) && ts.isIdentifier(node.left.expression)) {
                    const base = scope.get(node.left.expression.text);
                    const field = node.left.name.text;
                    check(node, base && !base.initial && (!base.type || base.field === field) &&
                        !['__proto__','constructor'].includes(field), 'expected single mutable parameter field');
                    base.type = 'double&';
                    base.field = field;
                }
                if (ts.isPropertyAccessExpression(node) && ts.isIdentifier(node.expression) &&
                    node.name.text === 'w' && scope.has(node.expression.text))
                    expect(node, scope.get(node.expression.text), 'Quaternion');
                ts.forEachChild(node, mark);
            }
            mark(fn.body);
            function define(d, mutable = false) {
                check(d, ts.isIdentifier(d.name) && d.initializer && !scope.has(d.name.text) &&
                    !bindings.has(d.name.text) && d.name.text !== 'Math', 'invalid math local');
                if (ts.isArrayLiteralExpression(d.initializer)) {
                    const items = d.initializer.elements;
                    check(d, !mutable && items.length && items.length <= 64, 'expected a bounded const numeric array');
                    const id = 'row' + serial++;
                    const values = items.map(num);
                    scope.set(d.name.text, value('row', id));
                    return 'NumericRow<' + values.length + '> ' + id + '{{' + values.join(',') + '}};';
                }
                const result = expr(d.initializer);
                check(d, result.type && result.type !== 'row' && (!mutable || result.type === 'double'),
                    'expected typed local or mutable scalar');
                const id = 'v' + serial++;
                if (divided.has(d.name.text)) {
                    // A copied C++ value cannot reflect mutations visible through JS aliases.
                    check(d, result.fresh && ['Quaternion','Vector'].includes(result.type),
                        'component division requires a fresh vector or quaternion');
                    scope.set(d.name.text, {...value(result.type, id), components:true});
                    return 'auto ' + id + ' = ' + result.text + ';';
                }
                scope.set(d.name.text, {...value(result.type, id), mutable});
                return '[[maybe_unused]] ' + (mutable ? '' : 'const ') + 'auto ' + id + ' = ' + result.text + ';';
            }
            // Lower a single local assigned on every branch to a value expression.
            function branch(s, key) {
                if (ts.isIfStatement(s)) {
                    check(s, s.elseStatement, 'missing math else branch');
                    const cond = bool(s.expression), yes = branch(s.thenStatement,key), no = branch(s.elseStatement,key);
                    check(s, yes.type && yes.type === no.type, 'different branch result types');
                    return value(yes.type, '(' + cond + ' ? ' + yes.text + ' : ' + no.text + ')');
                }
                check(s, ts.isBlock(s) && s.statements.length, 'expected assignment block');
                const saved = new Map(scope), body = [];
                for (const decl of s.statements.slice(0,-1)) {
                    if (ts.isVariableStatement(decl)) {
                        const list = decl.declarationList;
                        check(decl, list.flags & (ts.NodeFlags.Const | ts.NodeFlags.Let),
                            'expected block-scoped branch local');
                        body.push(...list.declarations.map(d => define(d, !!(list.flags & ts.NodeFlags.Let))));
                        continue;
                    }
                    // Only branch-local writes can be enclosed in the value lambda.
                    const guarded = ts.isIfStatement(decl) && !decl.elseStatement;
                    const statement = guarded ? decl.thenStatement : decl;
                    const lhs = statement.expression?.left;
                    const base = lhs && ts.isElementAccessExpression(lhs) ? lhs.expression : lhs;
                    check(statement, base && ts.isIdentifier(base) && !saved.has(base.text) && base.text !== key,
                        'expected branch-local assignment');
                    const prefix = guarded ? 'if (' + bool(decl.expression) + ') ' : '';
                    body.push(prefix + write(statement));
                }
                const last = s.statements.at(-1), assignment = last.expression;
                check(last, ts.isExpressionStatement(last) && ts.isBinaryExpression(assignment) &&
                    assignment.operatorToken.kind === K.EqualsToken && ts.isIdentifier(assignment.left) &&
                    assignment.left.text === key, 'expected assignment to ' + key);
                const r = expr(assignment.right);
                scope.clear();
                for (const [k,v] of saved) scope.set(k,v);
                return value(r.type, '([&]{' + body.join(' ') + ' return ' + r.text + ';}())');
            }
            const lines = [], returns = [];
            function write(s) {
                const e = s.expression;
                if (ts.isExpressionStatement(s) && ts.isBinaryExpression(e) &&
                    e.operatorToken.kind === K.SlashEqualsToken && ts.isPropertyAccessExpression(e.left) &&
                    ts.isIdentifier(e.left.expression) && !e.left.questionDotToken) {
                    const local = scope.get(e.left.expression.text);
                    check(e, local?.components && s.parent === fn.body, 'expected fresh local component');
                    const field = num(e.left);
                    return field + ' = finiteValue(' + field + ' / ' + num(e.right) + ');';
                }
                check(s, ts.isExpressionStatement(s) && ts.isBinaryExpression(e) &&
                    e.operatorToken.kind === K.EqualsToken, 'expected local assignment');
                const lhs = e.left;
                if (ts.isPropertyAccessExpression(lhs) && !lhs.questionDotToken && ts.isIdentifier(lhs.expression)) {
                    const param = scope.get(lhs.expression.text);
                    check(lhs, param?.field === lhs.name.text, 'expected mutable numeric field');
                    return param.text + ' = finiteValue(' + num(e.right) + ');';
                }
                if (ts.isIdentifier(lhs)) {
                    const v = scope.get(lhs.text);
                    check(lhs, v?.mutable, 'assignment requires a mutable local');
                    return v.text + ' = ' + num(e.right) + ';';
                }
                check(lhs, ts.isElementAccessExpression(lhs) && !lhs.questionDotToken &&
                    ts.isIdentifier(lhs.expression) && scope.get(lhs.expression.text)?.type === 'row',
                    'expected local array write');
                return scope.get(lhs.expression.text).text + '.set(' + num(lhs.argumentExpression) +
                    ', ' + num(e.right) + ');';
            }
            // Multiple scalar locals may share an exhaustive initialization tree.
            // A branch sees a local only after its first assignment in that arm.
            function initialize(tree, locals) {
                if (ts.isIfStatement(tree)) {
                    check(tree,tree.elseStatement,'missing initialization branch');
                    lines.push('if (' + bool(tree.expression) + ') {');
                    initialize(tree.thenStatement,locals);
                    lines.push('} else {');
                    initialize(tree.elseStatement,locals);
                    lines.push('}');
                    return;
                }
                check(tree,ts.isBlock(tree),'expected braced assignments');
                for (const stmt of tree.statements) {
                    const e = stmt.expression;
                    check(stmt,ts.isExpressionStatement(stmt) && ts.isBinaryExpression(e) &&
                        e.operatorToken.kind === K.EqualsToken && ts.isIdentifier(e.left) &&
                        locals.has(e.left.text),'expected assignment to declared scalar');
                    const local = locals.get(e.left.text);
                    lines.push(local.text + ' = ' + num(e.right) + ';');
                    scope.set(e.left.text,local);
                }
                for (const key of locals.keys())
                    check(tree,scope.delete(key),'missing assignment to ' + key);
            }
            let result;
            if (ts.isBlock(fn.body)) {
                const stmts = fn.body.statements;
                for (let i=0; i<stmts.length-1; ++i) {
                    const s = stmts[i];
                    if (ts.isExpressionStatement(s)) {
                        lines.push(write(s));
                        continue;
                    }
                    if (ts.isIfStatement(s) && !s.elseStatement) {
                        const cond = bool(s.expression);
                        if (ts.isBlock(s.thenStatement)) {
                            const saved = new Map(scope);
                            const body = s.thenStatement.statements;
                            const last = body.at(-1);
                            check(s, last && ts.isReturnStatement(last) && last.expression, 'expected early return');
                            lines.push('if (' + cond + ') {');
                            for (const decl of body.slice(0,-1)) {
                                check(decl, ts.isVariableStatement(decl) && decl.declarationList.flags & ts.NodeFlags.Const,
                                    'expected const before early return');
                                lines.push(...decl.declarationList.declarations.map(d => define(d)));
                            }
                            const r = expr(last.expression);
                            returns.push(r.type);
                            lines.push('return ' + r.text + '; }');
                            scope.clear();
                            for (const [k,v] of saved) scope.set(k,v);
                        } else lines.push('if (' + cond + ') ' + write(s.thenStatement));
                        continue;
                    }
                    check(s, ts.isVariableStatement(s), 'expected math local');
                    const list = s.declarationList, d = list.declarations[0];
                    if (list.flags & ts.NodeFlags.Const) lines.push(...list.declarations.map(d => define(d)));
                    else if ((list.flags & ts.NodeFlags.Let) && d.initializer)
                        lines.push(...list.declarations.map(d => define(d, true)));
                    else if ((list.flags & ts.NodeFlags.Let) && list.declarations.length > 1) {
                        const locals = new Map();
                        for (const decl of list.declarations) {
                            const name = decl.name.text;
                            check(decl,ts.isIdentifier(decl.name) && !decl.initializer && !scope.has(name) &&
                                !bindings.has(name) && !locals.has(name) && name !== 'Math','expected distinct scalar locals');
                            const local = {...value('double','v' + serial++),mutable:true};
                            locals.set(name,local);
                            lines.push('double ' + local.text + ';');
                        }
                        while (ts.isVariableStatement(stmts[i+1]) &&
                            (stmts[i+1].declarationList.flags & ts.NodeFlags.Const)) {
                            for (const decl of stmts[++i].declarationList.declarations) {
                                check(decl,!locals.has(decl.name.text),'duplicate scalar local');
                                lines.push(define(decl));
                            }
                        }
                        check(s,i+1 < stmts.length-1 && ts.isIfStatement(stmts[i+1]),'expected exhaustive scalar initialization');
                        initialize(stmts[++i],locals);
                        for (const [key,local] of locals) scope.set(key,local);
                    } else {
                        check(s, list.flags & ts.NodeFlags.Let && list.declarations.length === 1 &&
                            !d.initializer && ts.isIdentifier(d.name) && !scope.has(d.name.text) &&
                            !bindings.has(d.name.text) && d.name.text !== 'Math' && i+1 < stmts.length-1,
                            'expected let followed by exhaustive assignment');
                        const r = branch(stmts[++i], d.name.text);
                        const id = 'v' + serial++;
                        scope.set(d.name.text, value(r.type,id));
                        lines.push('const auto ' + id + ' = ' + r.text + ';');
                    }
                }
                const last = stmts.at(-1);
                check(fn, last && ts.isReturnStatement(last) && last.expression, 'expected final math return');
                const record = last.expression;
                if (ts.isObjectLiteralExpression(record) && record.properties.length === 2 &&
                    record.properties.every(p => ts.isPropertyAssignment(p) && ts.isIdentifier(p.name)) &&
                    record.properties.map(p=>p.name.text).sort().join() === 'position,rotation') {
                    const parts = new Map(record.properties.map(p=>[p.name.text,p.initializer]));
                    const position = expect(record,expr(parts.get('position')),'Vector');
                    const rotation = expect(record,expr(parts.get('rotation')),'Quaternion');
                    result = value('RigidTransform','RigidTransform{' + position + ',' + rotation + '}');
                } else if (ts.isObjectLiteralExpression(record) && record.properties.length &&
                    record.properties.every(p => ts.isPropertyAssignment(p) && ts.isIdentifier(p.name) &&
                        !['w','x','y','z','__proto__'].includes(p.name.text))) {
                    entry.keys = record.properties.map(p => p.name.text);
                    check(record, new Set(entry.keys).size === entry.keys.length && entry.keys.length <= 16,
                        'expected unique numeric return fields');
                    const type = 'std::array<double,' + entry.keys.length + '>';
                    result = value(type, type + '{{' + record.properties.map(p => num(p.initializer)).join(',') + '}}');
                } else result = expr(record);
            } else result = expr(fn.body);
            check(fn, result.type && result.type !== 'row' && returns.every(type => type === result.type) && params.every(p => p.type), 'could not infer math signature');
            entry.type = result.type;
            entry.fresh = !returns.length && result.fresh;
            entry.args = params.map(p => p.type);
            entry.exactVectors = params.map(p => !!p.exactVector);
            entry.fields = params.map(p => p.field);
            const signature = params.map(p => p.type + ' ' + p.text +
                (p.initial ? ' = ' + p.initial.text : '')).join(', ');
            code.push('[[maybe_unused]] static ' + result.type + ' ' + entry.id + '(' + signature +
                ') {\n    ' + lines.concat('return ' + result.text + ';').join('\n    ') + '\n}');
        }
        visiting.delete(entry);
        return entry;
    }
    const result = new Map();
    for (const [name, entry] of bindings) {
        const target = resolve(name, entry.node);
        result.set(name, {...target, math:true});
    }
    if (code.length) output.push(code.join('\n'));
    return result;
}
