// Authoring advice only. Modern full-world loads run constructors, install
// this.state and call restore() instead of start(). Use the linked module ASTs
// from Play/preflight. Do not execute code or change the generated player.
export function restoreWarnings(registry, ts, lifecycle) {
    const K = ts.SyntaxKind;
    const warnings = new Set();
    const access = node => ts.isPropertyAccessExpression(node) || ts.isElementAccessExpression(node);
    const key = node => ts.isPropertyAccessExpression(node) ? node.name.text :
        ts.isElementAccessExpression(node) && ts.isStringLiteral(node.argumentExpression) ?
            node.argumentExpression.text : undefined;
    const field = node => access(node) && node.expression.kind === K.ThisKeyword ? key(node) : undefined;
    const literal = node => node && ts.isStringLiteralLike(node) ? node.text : undefined;
    const initialized = value => value && value.kind !== K.NullKeyword &&
        !(ts.isIdentifier(value) && value.text === 'undefined');
    const assigns = op => op === K.EqualsToken || op === K.QuestionQuestionEqualsToken || op === K.BarBarEqualsToken;

    // Prefer silence for optional behaviour. This is deliberately not a proof
    // that every path initializes a field or that an early return is correct.
    const exits = new WeakMap();
    function guarded(node, name) {
        function requires(test, truth) {
            if (field(test) === name) return truth;
            if (ts.isParenthesizedExpression(test)) return requires(test.expression, truth);
            if (ts.isPrefixUnaryExpression(test) && test.operator === K.ExclamationToken)
                return requires(test.operand, !truth);
            if (!ts.isBinaryExpression(test)) return false;
            const op = test.operatorToken.kind;
            if (op === (truth ? K.AmpersandAmpersandToken : K.BarBarToken))
                return requires(test.left, truth) || requires(test.right, truth);
            const comparisons = truth ? [K.ExclamationEqualsToken, K.ExclamationEqualsEqualsToken] :
                [K.EqualsEqualsToken, K.EqualsEqualsEqualsToken];
            return comparisons.includes(op) && field(test.left) === name && !initialized(test.right);
        }
        for (let n = node, p = n.parent; p && !ts.isFunctionLike(p); n = p, p = n.parent) {
            if (ts.isBinaryExpression(p) && p.right === n) {
                if (p.operatorToken.kind === K.AmpersandAmpersandToken && requires(p.left, true)) return true;
                if (p.operatorToken.kind === K.BarBarToken && requires(p.left, false)) return true;
            }
            if (ts.isIfStatement(p) && p.expression !== n && requires(p.expression, p.thenStatement === n)) return true;
            if (ts.isConditionalExpression(p) && p.condition !== n && requires(p.condition, p.whenTrue === n)) return true;
            if (ts.isBlock(p)) {
                if (!exits.has(p)) exits.set(p, p.statements.filter(s => {
                    if (!ts.isIfStatement(s)) return false;
                    const body = s.thenStatement;
                    return ts.isReturnStatement(body) || ts.isBlock(body) && body.statements.length &&
                        ts.isReturnStatement(body.statements.at(-1));
                }));
                if (exits.get(p).some(s => s.end <= n.pos && requires(s.expression, false))) return true;
            }
        }
        return false;
    }
    function needsValue(n) {
        const p = n.parent;
        if (access(p) || ts.isCallExpression(p)) return p.expression === n && !p.questionDotToken;
        if (ts.isForOfStatement(p)) return p.expression === n;
        if (ts.isPostfixUnaryExpression(p)) return true;
        if (ts.isPrefixUnaryExpression(p)) return [K.PlusPlusToken, K.MinusMinusToken].includes(p.operator);
        return ts.isBinaryExpression(p) && p.left === n &&
            p.operatorToken.kind >= K.PlusEqualsToken && p.operatorToken.kind <= K.CaretEqualsToken &&
            p.operatorToken.kind !== K.AmpersandAmpersandEqualsToken;
    }
    function declaration(record, name) {
        const binding = record.bindings.get(name);
        if (binding) {
            const target = binding.dep.exports.get(binding.key);
            if (!target?.owner) return;
            record = target.owner;
            name = target.local;
        }
        for (const item of record.unit.statements) {
            if (ts.isClassDeclaration(item) && (item.name?.text ?? '<default>') === name)
                return {record, node: item};
            if (ts.isVariableStatement(item))
                for (const d of item.declarationList.declarations)
                    if (d.name.text === name && d.initializer) return {record, node: d.initializer};
        }
    }
    function engineName(record, node) {
        if (ts.isIdentifier(node)) {
            const binding = record.bindings.get(node.text);
            if (binding?.dep === registry.get('judas')) return binding.key ?? '';
        } else if (access(node)) {
            const base = engineName(record, node.expression);
            if (base !== undefined) return base ? base + '.' + key(node) : key(node);
        }
    }
    // Imported scene controllers often keep their handles in a shared object.
    // Only treat a method as a binder if it both looks up engine references and
    // writes to that object. In particular, Function.prototype.bind is unrelated.
    const binders = new Map();
    function bindsHandles(record, name, method) {
        const target = declaration(record, name);
        if (!target || !ts.isObjectLiteralExpression(target.node)) return false;
        const member = target.node.properties.find(m => ts.isMethodDeclaration(m) && m.name.text === method);
        if (!member?.body) return false;
        if (!binders.has(member)) {
            let lookup = false, write = false;
            function visit(n) {
                if (ts.isCallExpression(n) &&
                    ['entity', 'world.entity', 'ui.get', 'ui.load'].includes(engineName(target.record, n.expression)))
                    lookup = true;
                if (ts.isBinaryExpression(n) && assigns(n.operatorToken.kind)) {
                    let left = n.left;
                    while (access(left)) left = left.expression;
                    if (left.kind === K.ThisKeyword) write = true;
                }
                if (!ts.isFunctionLike(n)) ts.forEachChild(n, visit);
            }
            visit(member.body);
            binders.set(member, lookup && write);
        }
        return binders.get(member);
    }

    function check(record, cls) {
        const chain = [], fields = new Set();
        let current = {record, node: cls};
        while (current) {
            const {node, record: owner} = current;
            if (!ts.isClassLike(node) || chain.some(entry => entry.node === node)) return;
            const methods = new Map();
            for (const m of node.members) {
                if (m.modifiers?.some(mod => mod.kind === K.StaticKeyword)) continue;
                if (ts.isConstructorDeclaration(m)) methods.set('constructor', m);
                if (ts.isMethodDeclaration(m)) methods.set(m.name.text, m);
                if (ts.isPropertyDeclaration(m) && initialized(m.initializer))
                    fields.add(m.name.text);
            }
            chain.push({node, owner, methods});
            const base = node.heritageClauses?.[0].types[0].expression;
            if (!base) break;
            current = ts.isIdentifier(base) && declaration(owner, base.text);
            if (!current) return; // Unknown inherited setup is not proof of missing setup.
        }
        function collect(roots, callbacks = false) {
            const seen = new Set(), writes = new Map(), reads = new Map(), setup = new Map(), receivers = new Set();
            function follow(name, first = 0) {
                const index = chain.findIndex((entry, i) => i >= first && entry.methods.has(name));
                if (index === -1) return;
                const {owner, methods} = chain[index], method = methods.get(name);
                if (seen.has(method)) return;
                seen.add(method);
                function visit(n) {
                    if (ts.isClassLike(n) || ts.isFunctionLike(n)) return;
                    if (ts.isCallExpression(n)) {
                        const callee = n.expression, service = engineName(owner, callee);
                        if (callee.kind === K.SuperKeyword) follow('constructor', index + 1);
                        else if (service === 'signals.subscribe' || service === 'ui.load') {
                            const [first, second] = n.arguments;
                            const lane = service === 'signals.subscribe' && !second ? 'fixed' : literal(second);
                            const id = JSON.stringify([service, literal(first), lane]);
                            setup.set(id, {node: n, service, label: service + '()'});
                        } else if (service === undefined && access(callee) && key(callee)) {
                            const object = callee.expression;
                            if (object.kind === K.ThisKeyword) follow(key(callee));
                            else if (object.kind === K.SuperKeyword) follow(key(callee), index + 1);
                            else if (ts.isIdentifier(object) && owner.bindings.has(object.text)) {
                                receivers.add(object.text);
                                if (bindsHandles(owner, object.text, key(callee)))
                                    setup.set(object.text + '.' + key(callee) + '()', {node: n, receiver: object.text});
                            }
                        }
                    }
                    const f = field(n);
                    if (f && f !== 'state') {
                        const p = n.parent;
                        if (ts.isBinaryExpression(p) && p.left === n && assigns(p.operatorToken.kind)) {
                            if (initialized(p.right) && !writes.has(f)) writes.set(f, n);
                        } else if (callbacks && !writes.has(f) && !reads.has(f) && needsValue(n) && !guarded(n, f)) {
                            reads.set(f, name);
                        }
                    }
                    ts.forEachChild(n, visit);
                }
                if (method.body) visit(method.body);
            }
            for (const root of roots) {
                // One callback's writes cannot guarantee another ran first.
                if (callbacks) { writes.clear(); seen.clear(); }
                follow(root);
            }
            return {writes, reads, setup, receivers};
        }
        const start = collect(['start']);
        if (!start.writes.size && !start.setup.size) return;
        const load = collect(['constructor', 'restore']);
        const later = collect([...lifecycle].filter(name => !['start', 'restore', 'destroy'].includes(name)), true);
        const risks = [];
        for (const [name, {node, receiver, service, label}] of start.setup) {
            if (load.setup.has(name) || later.setup.has(name)) continue;
            if (receiver && !later.receivers.has(receiver)) continue;
            if (service === 'ui.load' && !chain.some(c => c.methods.has('onUI') || c.methods.has('uiUpdate'))) continue;
            risks.push({node, label: label ?? name});
        }
        for (const [name, node] of start.writes) {
            if (fields.has(name) || load.writes.has(name) || !later.reads.has(name)) continue;
            risks.push({node, label: 'this.' + name + ' used by ' + later.reads.get(name) + '()'});
        }
        if (!risks.length) return;
        const site = risks[0].node, source = site.getSourceFile();
        const pos = source.getLineAndCharacterOfPosition(site.getStart(source));
        const examples = [...new Set(risks.map(r => r.label))].slice(0, 3).join(', ').replace(/\s+/g, ' ');
        warnings.add(source.fileName + ':' + (pos.line + 1) + ':' + (pos.character + 1) +
            ': warning [restore] Full-world loads skip start(). Check ' + examples.slice(0, 180) +
            '. Rebuild temporary values in restore() and keep saved values in this.state.');
    }
    for (const record of registry.values()) {
        if (record === registry.get('judas')) continue;
        const target = record.exports.get('default');
        if (target?.owner !== record) continue;
        let cls = target.site;
        if (ts.isExportAssignment(cls)) cls = cls.expression;
        if (!ts.isClassLike(cls)) cls = declaration(record, ts.isIdentifier(cls) ? cls.text : target.local)?.node;
        if (cls && ts.isClassLike(cls)) check(record, cls);
    }
    // Leave ample space for the export result in the editor's 64 KiB pipe.
    let bytes = 0;
    const report = [];
    for (const text of [...warnings].sort()) {
        bytes += Buffer.byteLength(text) + 1;
        if (bytes > 32768) {
            report.push('warning [restore] Further save warnings omitted. Recheck after addressing these.');
            break;
        }
        report.push(text);
    }
    return report;
}
