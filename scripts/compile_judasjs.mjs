// Export a deliberately closed numeric subset. Never splice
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

// Math intrinsics require the standard global. Conservatively decline
// lexical aliases, shadowing and direct writes visible in the module.
function usesCustomMath(node) {
    if (ts.isIdentifier(node) && node.text === 'Math') {
        const access = node.parent;
        if (!ts.isPropertyAccessExpression(access) || access.expression !== node) return true;
        const use = access.parent;
        if (ts.isBinaryExpression(use) && use.left === access &&
            use.operatorToken.kind >= K.FirstAssignment && use.operatorToken.kind <= K.LastAssignment)
            return true;
        if (ts.isDeleteExpression(use) || ts.isPostfixUnaryExpression(use) ||
            (ts.isPrefixUnaryExpression(use) && [K.PlusPlusToken, K.MinusMinusToken].includes(use.operator)))
            return true;
    }
    return ts.forEachChild(node, usesCustomMath);
}

function compile(fn, fp, id) {
    requireForm(fn.name && fn.body && !fn.modifiers && !fn.asteriskToken &&
        fn.parameters.length > 0 && fn.parameters.length <= 8 && fn.getWidth(file) <= 8192,
        'expected a small ordinary function with 1–8 buffers');
    let serial = 0;
    const names = new Set([fn.name.text]);
    if (fp) {
        requireForm(!usesCustomMath(file), 'nonstandard Math binding');
        names.add('Math');
    }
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
        if (!fp && ts.isBinaryExpression(e) && e.operatorToken.kind === K.PlusToken)
            return 'double(checked(' + value(e.left, scope) + ' + ' + value(e.right, scope) + '))';
        if (fp) {
            if (ts.isNumericLiteral(e) && /^(?:\d+\.?\d*|\.\d+)$/.test(e.getText(file))) {
                const number = Number(e.text);
                requireForm(Number.isFinite(number), 'non-finite literal');
                return number.toExponential();
            }
            if (ts.isParenthesizedExpression(e)) return '(' + value(e.expression, scope) + ')';
            if (ts.isPrefixUnaryExpression(e) && e.operator === K.MinusToken)
                return '(-(' + value(e.operand, scope) + '))';
            if (ts.isConditionalExpression(e))
                return '(' + condition(e.condition, scope) + ' ? ' + value(e.whenTrue, scope)
                    + ' : ' + value(e.whenFalse, scope) + ')';
            if (ts.isBinaryExpression(e)) {
                const op = new Map([[K.PlusToken, '+'], [K.MinusToken, '-'],
                    [K.AsteriskToken, '*'], [K.SlashToken, '/']]).get(e.operatorToken.kind);
                requireForm(op, 'unsupported floating-point operator');
                return 'finiteValue(' + value(e.left, scope) + ' ' + op + ' ' + value(e.right, scope) + ')';
            }
            if (ts.isCallExpression(e) && !e.questionDotToken &&
                ts.isPropertyAccessExpression(e.expression) && !e.expression.questionDotToken &&
                ts.isIdentifier(e.expression.expression) && e.expression.expression.text === 'Math') {
                const name = e.expression.name.text;
                const arity = new Map([['sin', 1], ['cos', 1], ['hypot', 2], ['atan2', 2]]);
                requireForm(arity.get(name) === e.arguments.length, 'unsupported Math intrinsic');
                const args = e.arguments.map(arg => value(arg, scope));
                return 'finiteValue(std::' + name + '(' + args.join(', ') + '))';
            }
        }
        throw new Unsupported('expression outside numeric subset');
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
        return name + (fp ? ' = finiteValue(' : ' = checked(') + name + ' + 1.0)';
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
    if (id === 'fixed') {
        requireForm(arrays.size === 2, 'fixed script takes body and state');
        return code;
    }
    // Byte identity also prevents stale native code running after a script edit.
    const bytes = Buffer.from(fn.getText(file));
    return `static constexpr unsigned char source${id}[] = {${[...bytes].join(',')}};
static JSValue kernel${id}(JSContext* ctx, int argc, JSValueConst* argv) {
    return run<${arrays.size}${fp ? ", double" : ""}>(ctx, argc, argv, [](auto& args) -> double {
        [[maybe_unused]] unsigned budget=65536;
${code}
    });
}
`;
}
function dispatch(suffix, ids) {
    return `static JSValue invoke${suffix}(JSContext* ctx, JSValueConst, int argc, JSValueConst* argv) {
    if (!argc || !JS_IsString(argv[0])) return JS_UNDEFINED;
    size_t length=0;
    const char* text=JS_ToCStringLen(ctx,&length,argv[0]);
    if (!text) return JS_EXCEPTION;
    const std::string_view key(text,length);
    JSValue (*selected)(JSContext*, int, JSValueConst*) = nullptr;
${ids.map(id => `    if (key == std::string_view(reinterpret_cast<const char*>(source${id}), sizeof(source${id})))
        selected = kernel${id};`).join('\n')}
    JS_FreeCString(ctx,text);
    return selected ? selected(ctx, argc, argv) : JS_UNDEFINED;
}
struct Register${suffix} { Register${suffix}() { entry${suffix}=invoke${suffix}; } };
static Register${suffix} registration${suffix};
`;
}
function bodyEndsWithReturn(body) {
    return body.statements.length && ts.isReturnStatement(body.statements.at(-1));
}
const entries = [];
for (const kind of ['i32', 'f64']) {
    const marked = file.statements.filter(s => ts.isFunctionDeclaration(s) &&
        /(?:^|\n)[ \t]*\/\/ @judas-native (i32|f64)\s*$/.exec(text.slice(s.getFullStart(), s.getStart(file)))?.[1] === kind);
    const ids = [];
    for (const fn of marked) {
        try {
            requireForm(!file.parseDiagnostics.length, 'parse error');
            requireForm(marked.length <= 16, 'too many marked functions');
            requireForm(marked.filter(other => other.name?.text === fn.name?.text).length === 1,
                'duplicate marked name');
            const id = kind + '_' + ids.length;
            entries.push(compile(fn, kind === 'f64', id));
            ids.push(id);
        } catch (error) {
            if (!(error instanceof Unsupported)) throw error;
            console.warn('JudasJS kept on QuickJS:', kind, fn.name?.text, error.message);
        }
    }
    if (ids.length) entries.push(dispatch(kind === 'f64' ? 'F64' : '', ids));
}
// Fixed instances use the same checked numeric syntax but a separate ABI.
// Guard the whole module, including the fallback and snapshot consumer.
const fixed = file.statements.filter(s => ts.isFunctionDeclaration(s) &&
    /(?:^|\n)[ \t]*\/\/ @judas-fixed body=[1-9]\d*\s*$/.test(text.slice(s.getFullStart(), s.getStart(file))));
const exclusive = text.trimStart().startsWith('// @judas-standalone\n') ||
    text.trimStart().startsWith('// @judas-standalone\r\n');
// Standalone start receives only the manifest body. Lower a checked
// velocity write without forwarding any raw source tokens to the player.
function compileStart(fn) {
    requireForm(ts.isFunctionDeclaration(fn) && fn.name?.text === 'start' &&
        !fn.modifiers && !fn.asteriskToken && fn.parameters.length === 1 &&
        fn.body?.statements.length === 1, 'expected start(body) with one velocity assignment');
    const param = fn.parameters[0];
    const statement = fn.body.statements[0];
    requireForm(ts.isIdentifier(param.name) && !param.initializer && !param.dotDotDotToken &&
        ts.isExpressionStatement(statement), 'expected a simple start parameter and statement');
    const assignment = statement.expression;
    requireForm(ts.isBinaryExpression(assignment) && assignment.operatorToken.kind === K.EqualsToken &&
        ts.isPropertyAccessExpression(assignment.left) && !assignment.left.questionDotToken &&
        ts.isIdentifier(assignment.left.expression) && assignment.left.expression.text === param.name.text &&
        assignment.left.name.text === 'velocity' && ts.isObjectLiteralExpression(assignment.right),
        'start can only assign body.velocity');
    const components = new Map();
    for (const field of assignment.right.properties) {
        requireForm(ts.isPropertyAssignment(field) && ts.isIdentifier(field.name) &&
            ['x','y','z'].includes(field.name.text) && !components.has(field.name.text),
            'expected unique velocity components');
        const expr = field.initializer;
        const negative = ts.isPrefixUnaryExpression(expr) && expr.operator === K.MinusToken;
        const literal = negative ? expr.operand : expr;
        requireForm(ts.isNumericLiteral(literal) && !/^0\d/.test(literal.getText(file)),
            'expected literal velocity');
        const value = Math.fround(Number(literal.text));
        requireForm(Number.isFinite(value), 'velocity exceeds float range');
        components.set(field.name.text, (negative ? '-' : '') + value.toExponential() + 'f');
    }
    requireForm(components.size === 3, 'expected x, y and z');
    return 'static void begin(Body &body) { body.setVelocity(' +
        ['x','y','z'].map(axis => components.get(axis)).join(', ') + '); }';
}
let start = '';
if (exclusive) {
    if (fixed.length !== 1 || file.statements.length > 2)
        throw Error('Standalone export requires one fixed function and an optional start');
    const extra = file.statements.find(s => s !== fixed[0]);
    if (extra) {
        requireForm(fixed[0].name?.text !== 'start', 'duplicate start');
        start = compileStart(extra);
    }
}
let standalone = '';
if (fixed.length) {
    try {
        requireForm(fixed.length === 1 && !file.parseDiagnostics.length && Buffer.byteLength(text) <= 131072,
            'expected one fixed script in a small valid module');
        const fn = fixed[0];
        const body = BigInt(/body=(\d+)\s*$/.exec(text.slice(fn.getFullStart(), fn.getStart(file)))[1]);
        requireForm(body <= 0xffffffffffffffffn, 'invalid body ID');
        const code = compile(fn, true, 'fixed');
        standalone = `#include "scripting/NativeFixed.h"
namespace JudasFixed {
${start}
static double advance(std::array<Row, 2> &args) {
    [[maybe_unused]] unsigned budget=65536;
${code}
}
static constexpr unsigned char moduleBytes[] = {${[...Buffer.from(text)].join(',')}};
static const Program program{{reinterpret_cast<const char*>(moduleBytes), sizeof(moduleBytes)}, ${body}ULL, advance, ${exclusive}${start ? ', begin' : ''}};
struct Registration { Registration() { compiled = &program; } };
static Registration registration;
}
`;
    } catch (error) {
        if (!(error instanceof Unsupported)) throw error;
        if (exclusive) throw error;
        console.warn('JudasJS kept on QuickJS: fixed', error.message);
    }
}
const numeric = entries.length && process.argv[4] !== '--fixed-only' ? `#include "scripting/NativeI32Runtime.h"
namespace JudasNativeI32 {
${entries.join('\n')}
}
` : '';
fs.writeFileSync(output, standalone + numeric || '// No eligible native kernel.\n');
