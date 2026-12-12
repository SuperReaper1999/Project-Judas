// Closed UI subset. Only generated identifiers and encoded literal bytes
// reach the C++ source. Keep handles per instance and out of saved state.
export function lowerUI(ts, methods, layout, literal, check) {
    const K = ts.SyntaxKind;
    const phases = new Map([['start','Start'],['restore','Restore'],['uiUpdate','Update'],
        ['onUI','Event'],['destroy','Destroy']]);
    const flags = new Map([['visible','Visible'],['enabled','Enabled'],['modal','Modal']]);
    const prop = e => ts.isPropertyAccessExpression(e) && !e.questionDotToken;
    const self = e => prop(e) && e.expression.kind === K.ThisKeyword;
    const service = (e,key) => ts.isIdentifier(e) && layout.imports.get(e.text)?.[key] === true;
    const state = e => prop(e) && self(e.expression) && e.expression.name.text === 'state' &&
        layout.fields.has(e.name.text) ? e.name.text : null;
    const called = new Set(), active = new Set();
    let serial = 0;

    function method(name, arg = '') {
        const fn = methods.get(name);
        check(fn, !active.has(name) && serial < 64 && active.size < 8, 'recursive or excessive UI calls');
        called.add(name);
        active.add(name);
        const index = serial++;
        const event = name === 'onUI', frame = name === 'uiUpdate';
        const param = fn.parameters[0];
        check(fn, fn.parameters.length <= 1 && (!param || (ts.isIdentifier(param.name) &&
            !param.initializer && !param.dotDotDotToken && !layout.imports.has(param.name.text))) &&
            (event || frame || !!param === !!arg), 'invalid UI method parameters');
        const variable = param?.name.text;
        const locals = new Map();
        function str(e) {
            check(e, ts.isStringLiteral(e) && !e.text.includes('\0'), 'expected literal UI string');
            return literal(e.text);
        }
        function doc(e) {
            if (ts.isIdentifier(e) && locals.has(e.text)) return locals.get(e.text);
            if (self(e) && layout.documents.has(e.name.text))
                return 'fields.documents[' + layout.documents.get(e.name.text) + ']';
            if (ts.isCallExpression(e) && !e.questionDotToken && prop(e.expression) &&
                service(e.expression.expression,'ui') && e.expression.name.text === 'get' &&
                e.arguments.length === 1) return 'ui.find(' + str(e.arguments[0]) + ')';
            check(e,false,'expected UI document');
        }
        function numeric(e) {
            if (frame && ts.isIdentifier(e) && e.text === variable) return 'ui.dt';
            if (state(e) && !layout.booleans.has(state(e))) return 'state.get(' + layout.fields.get(state(e)) + ')';
            if (ts.isNumericLiteral(e) && Number.isFinite(Number(e.text))) return Number(e.text).toExponential();
            if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.PlusToken)
                return '(' + numeric(e.left) + ' + ' + numeric(e.right) + ')';
            check(e,false,'expected numeric UI state or frame delta');
        }
        function condition(e) {
            if (e.kind === K.TrueKeyword || e.kind === K.FalseKeyword) return e.kind === K.TrueKeyword ? 'true' : 'false';
            if (ts.isIdentifier(e) && e.text === variable && arg) return 'arg' + index;
            if (ts.isPrefixUnaryExpression(e) && e.operator === K.ExclamationToken) return '!(' + condition(e.operand) + ')';
            if (ts.isParenthesizedExpression(e)) return condition(e.expression);
            if (state(e) && layout.booleans.has(state(e))) return 'bool(state.get(' + layout.fields.get(state(e)) + '))';
            if (prop(e) && flags.has(e.name.text)) return 'ui.flag(' + doc(e.expression) + ', DocumentFlag::' + flags.get(e.name.text) + ')';
            if (ts.isCallExpression(e) && !e.questionDotToken && prop(e.expression) &&
                service(e.expression.expression,'input') && e.expression.name.text === 'pressed' && e.arguments.length === 1)
                return 'ui.pressed(' + str(e.arguments[0]) + ')';
            if (ts.isBinaryExpression(e)) {
                const op = e.operatorToken.kind;
                if (op === K.AmpersandAmpersandToken || op === K.BarBarToken)
                    return '(' + condition(e.left) + (op === K.AmpersandAmpersandToken ? ' && ' : ' || ') + condition(e.right) + ')';
                const l = e.left;
                if (event && prop(l) && ts.isIdentifier(l.expression) && l.expression.text === variable &&
                    ['document','element','type'].includes(l.name.text) &&
                    [K.EqualsEqualsEqualsToken,K.ExclamationEqualsEqualsToken].includes(op))
                    return '(ui.' + l.name.text + (op === K.EqualsEqualsEqualsToken ? ' == ' : ' != ') + str(e.right) + ')';
            }
            return 'bool(' + doc(e) + ')';
        }
        function expression(e) {
            if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken && prop(e.left)) {
                const l = e.left, r = e.right, key = l.name.text;
                if (state(l)) return 'state.set(' + layout.fields.get(key) + ', ' +
                    (layout.booleans.has(key) ? condition(r) : numeric(r)) + ');';
                if (self(l) && layout.documents.has(key)) return doc(l) + ' = ' + doc(r) + ';';
                if (service(l.expression,'input') && key === 'pointerCapture') return 'ui.capture(' + condition(r) + ');';
                if (flags.has(key)) return 'ui.set(' + doc(l.expression) + ', DocumentFlag::' + flags.get(key) + ', ' + condition(r) + ');';
                const call = l.expression;
                if (key === 'text' && ts.isCallExpression(call) && !call.questionDotToken && prop(call.expression) &&
                    call.expression.name.text === 'get' && call.arguments.length === 1)
                    return 'ui.label(' + doc(call.expression.expression) + ', ' + str(call.arguments[0]) + ', ' + str(r) + ');';
            }
            if (ts.isCallExpression(e) && !e.questionDotToken && prop(e.expression)) {
                const obj = e.expression.expression, key = e.expression.name.text, args = e.arguments;
                if (service(obj,'ui') && key === 'quit' && !args.length) return 'ui.quit();';
                if (service(obj,'scenes') && key === 'reload' && !args.length) return 'ui.reload();';
                if (key === 'focus' && args.length === 1 && obj.kind !== K.ThisKeyword)
                    return 'ui.focus(' + doc(obj) + ', ' + str(args[0]) + ');';
                if (self(e.expression) && methods.has(key) && args.length <= 1 &&
                    (key === 'start' || !phases.has(key)) && !['constructor','fixedUpdate'].includes(key))
                    return method(key,args.length ? condition(args[0]) : '');
            }
            check(e,false,'unsupported UI call or assignment');
        }
        function statement(s, top = false) {
            if (ts.isBlock(s)) return '{\n' + s.statements.map(x => statement(x,s === fn.body)).join('\n') + '\n}';
            if (ts.isIfStatement(s)) return 'if (' + condition(s.expression) + ') {' + statement(s.thenStatement) + '}' +
                (s.elseStatement ? ' else {' + statement(s.elseStatement) + '}' : '');
            if (ts.isReturnStatement(s) && !s.expression) return 'return;';
            if (ts.isExpressionStatement(s)) return expression(s.expression);
            if (top && ts.isVariableStatement(s) && (s.declarationList.flags & ts.NodeFlags.Const) &&
                s.declarationList.declarations.length === 1) {
                const d = s.declarationList.declarations[0];
                check(d,ts.isIdentifier(d.name) && d.initializer && !locals.has(d.name.text) &&
                    d.name.text !== variable && !layout.imports.has(d.name.text),'expected unique UI document local');
                const id = 'doc' + index + '_' + locals.size, value = doc(d.initializer);
                locals.set(d.name.text,id);
                return '[[maybe_unused]] const auto ' + id + ' = ' + value + ';';
            }
            check(s,false,'unsupported UI statement');
        }
        const code = statement(fn.body);
        active.delete(name);
        return '[&](' + (arg ? '[[maybe_unused]] bool arg' + index : '') + ') ' + code + '(' + arg + ');';
    }
    const body = [];
    for (const [name,phase] of phases)
        if (methods.has(name)) body.push('if (phase == UIPhase::' + phase + ') { ' + method(name) + ' }');
    for (const [key,fn] of methods)
        check(fn,called.has(key) || key === 'constructor' || key === 'fixedUpdate','unsupported UI class member ' + key);
    return 'static void runUI([[maybe_unused]] UIContext &ui, UIPhase phase, [[maybe_unused]] State &state, [[maybe_unused]] UIFields &fields) {\n' +
        body.join('\n') + '\n}';
}
