// First export slice: a deliberately closed integer language. Never splice
// user identifiers, literals, comments or expression text into C++ tokens.
import fs from 'node:fs';
import {loadTypeScript} from './typescript_tooling.mjs';

const [input, output] = process.argv.slice(2);
if (!input || !output) throw Error('usage: node scripts/compile_judasjs.mjs input.js output.cpp');
const ts = loadTypeScript();
const K = ts.SyntaxKind;
const text = fs.readFileSync(input, 'utf8');
const file = ts.createSourceFile(input, text, ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
class Unsupported extends Error {}
function requireForm(ok, reason) {
    if (!ok) throw new Unsupported(reason);
}

function compile() {
    requireForm(!file.parseDiagnostics.length, 'parse error');
    const marked = file.statements.filter(s => ts.isFunctionDeclaration(s) &&
        /(?:^|\n)[ \t]*\/\/ @judas-native i32\s*$/.test(text.slice(s.getFullStart(), s.getStart(file))));
    requireForm(marked.length === 1, 'expected one marked function');
    const fn = marked[0];
    requireForm(fn.name && fn.body && !fn.modifiers && !fn.asteriskToken &&
        fn.parameters.length > 0 && fn.parameters.length <= 8 && fn.getWidth(file) <= 8192,
        'expected a small ordinary function with 1–8 buffers');
    let serial = 0;
    const names = new Set([fn.name.text]);
    const arrays = new Map();
    function declare(id) {
        requireForm(ts.isIdentifier(id) && !names.has(id.text), 'unsupported binding or shadowing');
        names.add(id.text);
    }
    fn.parameters.forEach((param, i) => {
        requireForm(!param.initializer && !param.dotDotDotToken, 'simple parameters only');
        declare(param.name);
        arrays.set(param.name.text, 'args[' + i + ']');
    });
    function array(id) {
        requireForm(ts.isIdentifier(id) && arrays.has(id.text), 'expected array argument');
        return arrays.get(id.text);
    }
    function local(id, scope) {
        requireForm(ts.isIdentifier(id) && scope.has(id.text), 'expected local integer');
        return scope.get(id.text);
    }
    function value(e, scope) {
        if (ts.isIdentifier(e)) return local(e, scope);
        if (ts.isNumericLiteral(e) && /^\d+$/.test(e.getText(file)) && Number(e.text) <= 2147483647)
            return Number(e.text) + '.0';
        if (ts.isElementAccessExpression(e) && !e.questionDotToken)
            return array(e.expression) + '.get(' + value(e.argumentExpression, scope) + ')';
        if (ts.isPropertyAccessExpression(e) && !e.questionDotToken && e.name.text === 'length')
            return array(e.expression) + '.size()';
        if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.PlusToken)
            return 'double(checked(' + value(e.left, scope) + ' + ' + value(e.right, scope) + '))';
        throw new Unsupported('expression outside integer subset');
    }
    function condition(e, scope) {
        const op = ts.isBinaryExpression(e) && new Map([
            [K.LessThanToken, '<'], [K.EqualsEqualsEqualsToken, '==']
        ]).get(e.operatorToken.kind);
        requireForm(op, 'expected < or ===');
        return value(e.left, scope) + ' ' + op + ' ' + value(e.right, scope);
    }
    function declaration(list, scope) {
        requireForm(list && ts.isVariableDeclarationList(list) && (list.flags & ts.NodeFlags.Let) &&
            list.declarations.length === 1, 'expected one let binding');
        const d = list.declarations[0];
        requireForm(d.initializer, 'initializer required');
        declare(d.name);
        const initial = value(d.initializer, scope);
        const name = 'v' + serial++;
        scope.set(d.name.text, name);
        return 'double ' + name + ' = ' + initial;
    }
    function increment(e, scope) {
        requireForm(e && ts.isPostfixUnaryExpression(e) && e.operator === K.PlusPlusToken, 'expected local++');
        const name = local(e.operand, scope);
        return name + ' = checked(' + name + ' + 1.0)';
    }
    function block(body, outer, depth) {
        requireForm(ts.isBlock(body) && depth <= 8, 'expected shallow braced block');
        const scope = new Map(outer);
        const lines = [];
        for (const s of body.statements) {
            if (ts.isVariableStatement(s)) {
                lines.push(declaration(s.declarationList, scope) + ';');
            } else if (ts.isExpressionStatement(s)) {
                const e = s.expression;
                if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                    ts.isElementAccessExpression(e.left) && !e.left.questionDotToken) {
                    lines.push(array(e.left.expression) + '.set(' + value(e.left.argumentExpression, scope)
                        + ', ' + value(e.right, scope) + ');');
                } else lines.push(increment(e, scope) + ';');
            } else if (ts.isForStatement(s) && s.condition) {
                const loop = new Map(scope);
                lines.push('for (' + declaration(s.initializer, loop) + '; ' + condition(s.condition, loop)
                    + '; ' + increment(s.incrementor, loop) + ') {',
                    'if (!budget--) throw Retry{};', block(s.statement, loop, depth+1), '}');
            } else if (ts.isIfStatement(s) && !s.elseStatement) {
                lines.push('if (' + condition(s.expression, scope) + ') {',
                    block(s.thenStatement, scope, depth+1), '}');
            } else if (!depth && ts.isReturnStatement(s) && s.expression && s === body.statements.at(-1)) {
                lines.push('return ' + value(s.expression, scope) + ';');
            } else throw new Unsupported('unsupported statement');
        }
        return lines.join('\n');
    }
    requireForm(bodyEndsWithReturn(fn.body), 'final return required');
    const code = block(fn.body, new Map(), 0);
    // Byte identity also prevents stale native code running after a script edit.
    const bytes = Buffer.from(fn.getText(file));
    return `#include "scripting/NativeI32Runtime.h"
namespace JudasNativeI32 {
static JSValue invoke(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    static constexpr unsigned char source[] = {${[...bytes].join(',')}};
    return run<${arrays.size}>(ctx, argc, argv,
        {reinterpret_cast<const char*>(source), sizeof(source)}, [](auto& args) -> double {
        [[maybe_unused]] unsigned budget=65536;
${code}
    });
}
struct Register { Register() { entry=invoke; } };
static Register registration;
}
`;
}
function bodyEndsWithReturn(body) {
    return body.statements.length && ts.isReturnStatement(body.statements.at(-1));
}
try {
    fs.writeFileSync(output, compile());
} catch (error) {
    if (!(error instanceof Unsupported)) throw error;
    console.warn('JudasJS kept on QuickJS:', error.message);
    fs.writeFileSync(output, '// No eligible native kernel.\n');
}
