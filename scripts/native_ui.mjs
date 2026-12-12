import {counterRead} from './native_session.mjs';
import {saveRequest} from './native_saves.mjs';
// Closed UI subset. Only generated identifiers and encoded literal bytes
// reach the C++ source. Keep handles per instance and out of saved state.
export function lowerUI(ts, methods, layout, literal, check) {
    const K = ts.SyntaxKind;
    const phases = new Map([['start','Start'],['restore','Restore'],['uiUpdate','Update'],['update','Frame'],
        ['onUI','Event'],['destroy','Destroy']]);
    const flags = new Map([['visible','Visible'],['enabled','Enabled'],['modal','Modal']]);
    const prop = e => ts.isPropertyAccessExpression(e) && !e.questionDotToken;
    const self = e => prop(e) && e.expression.kind === K.ThisKeyword;
    const service = (e,key) => ts.isIdentifier(e) && layout.imports.get(e.text)?.[key] === true;
    const state = e => layout.temporary(e) ?? (prop(e) && self(e.expression) && e.expression.name.text === 'state' &&
        layout.fields.has(e.name.text) ? e.name.text : null);
    const transient = new Map();
    const called = new Set(), active = new Set();
    let serial = 0;

    function method(name, arg = '') {
        const fn = methods.get(name);
        check(fn, !active.has(name) && serial < 64 && active.size < 8, 'recursive or excessive UI calls');
        called.add(name);
        active.add(name);
        const index = serial++;
        const event = name === 'onUI', frame = name === 'uiUpdate' || name === 'update';
        const param = fn.parameters[0];
        check(fn, fn.parameters.length <= 1 && (!param || (ts.isIdentifier(param.name) &&
            !param.initializer && !param.dotDotDotToken && !layout.imports.has(param.name.text))) &&
            (event || frame || !!param === !!arg), 'invalid UI method parameters');
        const variable = param?.name.text;
        const snapshots = new Map(), locals = new Map(), results = new Map(), tokens = new Map();
        const saveCall = e => ts.isCallExpression(e) && !e.questionDotToken && prop(e.expression) &&
            service(e.expression.expression,'saves');
        function token(e) {
            if (ts.isIdentifier(e) && tokens.has(e.text)) return tokens.get(e.text);
            if (state(e) && !layout.booleans.has(state(e))) return 'state.get(' + layout.fields.get(state(e)) + ')';
            if (ts.isNumericLiteral(e) && Number.isSafeInteger(Number(e.text))) return Number(e.text).toExponential();
            check(e,false,'expected a numeric save request token');
        }
        function status(e) {
            if (ts.isConditionalExpression(e) && e.whenFalse.kind === K.NullKeyword)
                return '(' + condition(e.condition) + ' ? ' + status(e.whenTrue) + ' : std::nullopt)';
            check(e,saveCall(e) && e.expression.name.text === 'status' && e.arguments.length === 1,
                'expected saves.status(token)');
            return 'ui.status(' + token(e.arguments[0]) + ')';
        }
        function snapshotField(e) {
            if (prop(e) && ts.isIdentifier(e.expression) && snapshots.has(e.expression.text))
                return snapshots.get(e.expression.text) + '.value().get(' + literal(e.name.text) + ')';
        }
        function text(e) {
            if (ts.isTemplateExpression(e)) {
                const parts = ['std::string(' + literal(e.head.text) + ')'];
                for (const span of e.templateSpans) {
                    const call = span.expression;
                    const fixed = ts.isCallExpression(call) && !call.questionDotToken && prop(call.expression) &&
                        call.expression.name.text === 'toFixed' && snapshotField(call.expression.expression);
                    if (fixed || snapshotField(call) || ts.isConditionalExpression(call)) {
                        if (fixed) check(call,call.arguments.length === 1 && ts.isNumericLiteral(call.arguments[0]) &&
                            call.arguments[0].text === '2','expected toFixed(2)');
                        parts.push(fixed ? 'fixedTwo(' + fixed + ')' : snapshotField(call) ?
                            'integerText(' + snapshotField(call) + ')' : text(call),
                            'std::string(' + literal(span.literal.text) + ')');
                        continue;
                    }
                    check(call,layout.standardMath && ts.isCallExpression(call) && !call.questionDotToken &&
                        prop(call.expression) && ts.isIdentifier(call.expression.expression) &&
                        call.expression.expression.text === 'Math' && call.expression.name.text === 'round' &&
                        call.arguments.length === 1, 'expected Math.round numeric UI interpolation');
                    parts.push('roundedText(' + numeric(call.arguments[0]) + ')',
                        'std::string(' + literal(span.literal.text) + ')');
                }
                return '(' + parts.join(' + ') + ')';
            }
            if (state(e) && !layout.booleans.has(state(e)) && !layout.requests.has(state(e)))
                return 'integerText(' + token(e) + ')';
            const counter = counterRead(ts,e,layout,check,literal);
            if (counter) return 'std::to_string(ui.counter(' + counter + '))';
            if (ts.isParenthesizedExpression(e)) return text(e.expression);
            if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.PlusToken)
                return '(' + text(e.left) + ' + ' + text(e.right) + ')';
            if (ts.isConditionalExpression(e))
                return '(' + condition(e.condition) + ' ? ' + text(e.whenTrue) + ' : ' + text(e.whenFalse) + ')';
            if (prop(e) && ts.isIdentifier(e.expression) && results.has(e.expression.text)) {
                const key = e.name.text;
                check(e,['slot','operation','error','state','waitingFor'].includes(key),'unsupported save status field');
                return results.get(e.expression.text) + '.value().' + key;
            }
            return 'std::string(' + str(e) + ')';
        }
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
            if (state(e) && !layout.booleans.has(state(e)) && !layout.requests.has(state(e))) return token(e);
            if (ts.isNumericLiteral(e) && Number.isFinite(Number(e.text))) return Number(e.text).toExponential();
            if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.PlusToken)
                return '(' + numeric(e.left) + ' + ' + numeric(e.right) + ')';
            if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.AsteriskToken)
                return '(' + numeric(e.left) + ' * ' + numeric(e.right) + ')';
            check(e,false,'expected numeric UI state or frame delta');
        }
        const loopIds = new Map();
        function element(e) {
            if (!ts.isCallExpression(e) || e.questionDotToken || !prop(e.expression) ||
                service(e.expression.expression,'ui') || e.expression.name.text !== 'get' ||
                e.arguments.length !== 1) return null;
            const arg = e.arguments[0];
            const id = ts.isIdentifier(arg) && loopIds.has(arg.text) ? loopIds.get(arg.text) : str(arg);
            check(arg,arg.text !== '', 'expected nonempty element ID');
            return doc(e.expression.expression) + ', ' + id;
        }
        function flagArgs(target,key) {
            const item = element(target);
            check(target,!item || key !== 'modal','modal requires a document');
            return [item ? 'Element' : '', (item || doc(target)) + ', DocumentFlag::' + flags.get(key)];
        }
        function condition(e) {
            if (ts.isIdentifier(e) && snapshots.has(e.text)) return snapshots.get(e.text) + '.has_value()';
            if (snapshotField(e)) return 'bool(' + snapshotField(e) + ')';
            if (self(e) && transient.has(e.name.text)) return transient.get(e.name.text);
            if (ts.isPropertyAccessExpression(e) && e.questionDotToken && e.name.text === 'valid' &&
                layout.reference(e.expression)) return 'ui.entityValid(' + layout.reference(e.expression) + ')';
            if (prop(e) && service(e.expression,'saves') && e.name.text === 'busy') return 'ui.busy()';
            if (ts.isIdentifier(e) && results.has(e.text)) return results.get(e.text) + '.has_value()';
            if ((state(e) && !layout.booleans.has(state(e))) || (ts.isIdentifier(e) && tokens.has(e.text)))
                return 'bool(' + token(e) + ')';
            if (e.kind === K.TrueKeyword || e.kind === K.FalseKeyword) return e.kind === K.TrueKeyword ? 'true' : 'false';
            if (ts.isIdentifier(e) && e.text === variable && arg) return 'arg' + index;
            if (ts.isPrefixUnaryExpression(e) && e.operator === K.ExclamationToken) return '!(' + condition(e.operand) + ')';
            if (ts.isParenthesizedExpression(e)) return condition(e.expression);
            if (state(e) && layout.booleans.has(state(e))) return 'bool(state.get(' + layout.fields.get(state(e)) + '))';
            if (prop(e) && flags.has(e.name.text)) {
                const [item,args] = flagArgs(e.expression,e.name.text);
                return (item ? 'ui.elementFlag(' : 'ui.flag(') + args + ')';
            }
            if (ts.isCallExpression(e) && !e.questionDotToken && prop(e.expression) &&
                service(e.expression.expression,'input') && e.expression.name.text === 'pressed' && e.arguments.length === 1)
                return 'ui.pressed(' + str(e.arguments[0]) + ')';
            if (ts.isBinaryExpression(e)) {
                const op = e.operatorToken.kind;
                if (op === K.AmpersandAmpersandToken || op === K.BarBarToken)
                    return '(' + condition(e.left) + (op === K.AmpersandAmpersandToken ? ' && ' : ' || ') + condition(e.right) + ')';
                const l = e.left;
                if (prop(l) && ts.isIdentifier(l.expression) && results.has(l.expression.text) &&
                    [K.EqualsEqualsEqualsToken,K.ExclamationEqualsEqualsToken].includes(op))
                    return '(' + text(l) + (op === K.EqualsEqualsEqualsToken ? ' == ' : ' != ') + str(e.right) + ')';
                if (event && prop(l) && ts.isIdentifier(l.expression) && l.expression.text === variable &&
                    ['document','element','type'].includes(l.name.text) &&
                    [K.EqualsEqualsEqualsToken,K.ExclamationEqualsEqualsToken].includes(op))
                    return '(ui.' + l.name.text + (op === K.EqualsEqualsEqualsToken ? ' == ' : ' != ') + str(e.right) + ')';
            }
            return 'bool(' + doc(e) + ')';
        }
        function expression(e) {
            if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.PlusEqualsToken && state(e.left) &&
                !layout.requests.has(state(e.left)) && !layout.booleans.has(state(e.left)))
                return 'state.set(' + layout.fields.get(state(e.left)) + ', ' + numeric(e.left) + ' + ' + numeric(e.right) + ');';
            if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken && prop(e.left)) {
                const l = e.left, r = e.right, key = state(l) ?? l.name.text;
                if (name === 'destroy' && key === 'renderVisible' && self(l.expression) &&
                    l.expression.name.text === layout.entity) return 'ui.renderVisible(' + condition(r) + ');';
                if (self(l) && name === 'uiUpdate' && [K.TrueKeyword,K.FalseKeyword].includes(r.kind) &&
                    !state(l) && !layout.reference(l) && !layout.documents.has(key) && !methods.has(key) &&
                    !['__proto__','state','constructor',layout.entity,layout.binding].includes(key)) {
                    if (!transient.has(key)) {
                        check(l,transient.size < 8,'too many UI flags');
                        transient.set(key,'fields.flags[' + transient.size + ']');
                    }
                    return transient.get(key) + ' = ' + condition(r) + ';';
                }
                if (layout.reference(l)) {
                    check(r,r.kind === K.NullKeyword,'UI can only clear an entity reference');
                    return layout.reference(l) + ' = 0;';
                }
                if (state(l) && !layout.booleans.has(key) && saveCall(r))
                    return 'state.set(' + layout.fields.get(key) + ', ' + saveRequest(ts,r,literal,check) + ');';
                if (state(l) && layout.requests.has(key)) {
                    check(r,r.kind === K.NullKeyword,'expected save request or null');
                    return 'state.set(' + layout.fields.get(key) + ', 0);';
                }
                if (state(l)) return 'state.set(' + layout.fields.get(key) + ', ' +
                    (layout.booleans.has(key) ? condition(r) : numeric(r)) + ');';
                if (name === 'start' && self(l) && !layout.documents.has(key) &&
                    ts.isCallExpression(r) && prop(r.expression) && service(r.expression.expression,'ui') &&
                    r.expression.name.text === 'get') {
                    check(l, layout.documents.size < 8 && key !== 'state' && key !== layout.entity &&
                        key !== layout.binding && !methods.has(key) && !['constructor','__proto__'].includes(key),
                        'invalid UI document field');
                    layout.documents.set(key, layout.documents.size);
                }
                if (self(l) && layout.documents.has(key)) return doc(l) + ' = ' + doc(r) + ';';
                if (service(l.expression,'input') && key === 'pointerCapture') return 'ui.capture(' + condition(r) + ');';
                if (flags.has(key)) {
                    const [item,args] = flagArgs(l.expression,key);
                    return 'ui.set' + item + '(' + args + ', ' + condition(r) + ');';
                }
                const call = l.expression;
                if (key === 'text' && ts.isCallExpression(call) && !call.questionDotToken && prop(call.expression) &&
                    call.expression.name.text === 'get' && call.arguments.length === 1)
                    return 'ui.label(' + doc(call.expression.expression) + ', ' + str(call.arguments[0]) + ', ' + text(r) + ');';
            }
            if (ts.isCallExpression(e) && !e.questionDotToken && prop(e.expression)) {
                const obj = e.expression.expression, key = e.expression.name.text, args = e.arguments;
                if (service(obj,'console') && key === 'log' && args.length === 1)
                    return 'std::fprintf(stdout, "JS: %s\\n", std::string(' + str(args[0]) + ').c_str());';
                if (service(obj,'ui') && key === 'quit' && !args.length) return 'ui.quit();';
                if (service(obj,'scenes') && key === 'load' && args.length === 1)
                    return 'ui.scene(' + str(args[0]) + ');';
                if (service(obj,'scenes') && key === 'reload' && !args.length) return 'ui.reload();';
                if (key === 'focus' && args.length === 1 && obj.kind !== K.ThisKeyword)
                    return 'ui.focus(' + doc(obj) + ', ' + str(args[0]) + ');';
                if (service(obj,'world') && name === 'destroy' && key === 'clearView' && !args.length)
                    return 'ui.clearView();';
                if (self(e.expression) && layout.views.has(key)) {
                    check(e, ['start','restore'].includes(name) && args.length === 1 && prop(args[0]) &&
                        args[0].name.text === 'transform' && self(args[0].expression) &&
                        args[0].expression.name.text === layout.entity, 'expected startup camera with entity transform');
                    return '{ if (!ui.entities || !ui.properties) throw Retry{}; Motion motion{}; ' +
                        'motion.entities=ui.entities; motion.owner=ui.owner; ' + layout.views.get(key) +
                        '(state,*ui.properties,motion,queries(motion).transform(motion.owner)); }';
                }
                if (self(e.expression) && methods.has(key) && args.length <= 1 &&
                    (key === 'start' || !phases.has(key)) && !['constructor','fixedUpdate'].includes(key))
                    return method(key,args.length ? condition(args[0]) : '');
            }
            check(e,false,'unsupported UI call or assignment');
        }
        function statement(s, top = false) {
            if (ts.isBlock(s)) {
                const visible = [locals,results,tokens,snapshots].map(m => new Set(m.keys()));
                const body = s.statements.map(x => statement(x,true)).join('\n');
                [locals,results,tokens,snapshots].forEach((map,i) => {
                    for (const key of map.keys()) if (!visible[i].has(key)) map.delete(key);
                });
                return '{\n' + body + '\n}';
            }
            if (ts.isForOfStatement(s)) {
                const list = s.initializer, ids = s.expression;
                check(s,!s.awaitModifier && ts.isVariableDeclarationList(list) && list.flags & ts.NodeFlags.Const &&
                    list.declarations.length === 1 && ts.isIdentifier(list.declarations[0].name) &&
                    !list.declarations[0].initializer && ts.isArrayLiteralExpression(ids) &&
                    ids.elements.length > 0 && ids.elements.length <= 64 && !loopIds.size,
                    'expected bounded for-of over literal UI IDs');
                const key = list.declarations[0].name.text;
                check(s,key !== variable && key !== 'Math' && !layout.imports.has(key) &&
                    ![locals,results,tokens,snapshots].some(m => m.has(key)), 'shadowed UI loop binding');
                const values = ids.elements.map(id => {
                    check(id,id.text !== '', 'expected nonempty element ID');
                    return str(id);
                });
                loopIds.set(key,'elementId');
                const body = statement(s.statement);
                loopIds.delete(key);
                return 'for ([[maybe_unused]] auto elementId : {' + values.join(',') + '}) {' + body + '}';
            }
            if (ts.isIfStatement(s)) return 'if (' + condition(s.expression) + ') {' + statement(s.thenStatement) + '}' +
                (s.elseStatement ? ' else {' + statement(s.elseStatement) + '}' : '');
            if (ts.isReturnStatement(s) && !s.expression) return 'return;';
            if (ts.isExpressionStatement(s)) return expression(s.expression);
            if (top && ts.isVariableStatement(s) && (s.declarationList.flags & ts.NodeFlags.Const)) {
                return s.declarationList.declarations.map(d => {
                    const key = d.name.text, e = d.initializer;
                    check(d,ts.isIdentifier(d.name) && e && !locals.has(key) && !results.has(key) &&
                        !tokens.has(key) && !snapshots.has(key) && !loopIds.has(key) && key !== variable && !layout.imports.has(key),'expected unique UI local');
                    const id = 'local' + index + '_' + (locals.size + results.size + tokens.size + snapshots.size);
                    let value;
                    if (ts.isCallExpression(e) && !e.questionDotToken && prop(e.expression) && e.expression.name.text === 'scriptState') {
                        const receiver = e.expression.expression, slot = e.arguments[0];
                        check(e,name === 'update' && ts.isCallExpression(receiver) && !receiver.questionDotToken &&
                            service(receiver.expression,'entity') && receiver.arguments.length === 1 &&
                            ts.isStringLiteral(receiver.arguments[0]) && /^[1-9][0-9]{0,19}$/.test(receiver.arguments[0].text) &&
                            BigInt(receiver.arguments[0].text) <= 0xffffffffffffffffn && e.arguments.length === 1 &&
                            ts.isNumericLiteral(slot) && /^[1-9][0-9]*$/.test(slot.text) && Number.isSafeInteger(+slot.text),
                            'expected update snapshot with literal entity ID and slot');
                        value = 'ui.scriptState(' + receiver.arguments[0].text + 'ULL,' + slot.text + 'ULL)';
                        snapshots.set(key,id);
                    } else if (saveCall(e) && e.expression.name.text !== 'status') {
                        value = saveRequest(ts,e,literal,check);
                        tokens.set(key,id);
                    } else if (saveCall(e) || ts.isConditionalExpression(e)) {
                        value = status(e);
                        results.set(key,id);
                    } else {
                        value = doc(e);
                        locals.set(key,id);
                    }
                    return '[[maybe_unused]] const auto ' + id + ' = ' + value + ';';
                }).join('\n');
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
        check(fn,called.has(key) || key === 'constructor' || key === 'fixedUpdate' || key === 'onTriggerEnter','unsupported UI class member ' + key);
    return 'static void runUI([[maybe_unused]] UIContext &ui, UIPhase phase, [[maybe_unused]] State &state, [[maybe_unused]] UIFields &fields) {\n' +
        body.join('\n') + '\n}';
}
