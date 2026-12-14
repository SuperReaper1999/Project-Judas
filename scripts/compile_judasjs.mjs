import {resolveBase} from './native_inheritance.mjs';
import {counterRead,sessionCall} from './native_session.mjs';
import {bodyAccess,bodyCommands} from './native_body_access.mjs';
import {spatialCall} from './native_physics.mjs';
import {lowerUI} from './native_ui.mjs';
// Export a deliberately closed numeric subset. Never splice
// user identifiers, literals, comments or expression text into C++ tokens.
import {lowerMath, entityOperation} from './native_math.mjs';
import fs from 'node:fs';
import {execFileSync} from 'node:child_process';
import path from 'node:path';
import {loadTypeScript} from './typescript_tooling.mjs';

const [input, output] = process.argv.slice(2);
if (!input || !output) throw Error('usage: node scripts/compile_judasjs.mjs input.js output.cpp');
const ts = loadTypeScript();
const K = ts.SyntaxKind;
const wasmSmoke = process.argv[4] === '--wasm-i32-smoke-body';
const workerMode = process.argv[4] === '--worker-kernel';
const batch = process.argv[4] === '--coverage-batch';
const coverage = batch || process.argv[4] === '--coverage';
const projectMode = coverage || process.argv[4] === '--project';
const text = projectMode ? '' : fs.readFileSync(input, 'utf8');
const file = ts.createSourceFile(input, text, ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
const exclusive = text.trimStart().startsWith('// @judas-standalone\n') ||
    text.trimStart().startsWith('// @judas-standalone\r\n');
let location = file;
class Unsupported extends Error {
    constructor(reason) {
        const unit = location.getSourceFile();
        const {line, character} = unit.getLineAndCharacterOfPosition(location.getStart(unit));
        super(exclusive || projectMode || workerMode || wasmSmoke ? `${unit.fileName}:${line + 1}:${character + 1}: native-only: ${reason}` : reason);
    }
}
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

function member(node, name) {
    return ts.isPropertyAccessExpression(node) && !node.questionDotToken &&
        node.name.text === name && node.expression.kind === K.ThisKeyword;
}

function compile(fn, fp, id, layout = null, helperName = '', moduleData = null, assetPath = '') {
    const file = fn.getSourceFile();
    const fieldPath = node => layout?.temporary?.(node) ?? statePath(node);
    const trigger = id === 'onTriggerEnter';
    const frame = trigger || id === 'update' || id === 'presentationUpdate' || id === 'viewMethod';
    requireForm(fn.name && fn.body && (!fn.modifiers || helperName || id === 'buffers') && !fn.asteriskToken &&
        (layout || fn.parameters.length > 0) && fn.parameters.length <= 8 && fn.getWidth(file) <= 8192,
        'expected a small ordinary function with 1–8 buffers');
    // A jump can change velocity partway through a callback, even across
    // loop iterations. Explicit reads must then observe the live body.
    function containsImpulse(node) {
        return (ts.isCallExpression(node) && ts.isPropertyAccessExpression(node.expression) &&
            node.expression.name.text === 'applyImpulse') || ts.forEachChild(node,containsImpulse);
    }
    const liveVelocity = layout && !frame && (id === 'derived' || containsImpulse(fn.body));
    let serial = 0, cells = 0;
    const names = new Set([fn.name.text, ...(layout ? layout.imports.keys() : [])]);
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
        const binding = scope.get(id.text);
        requireForm(!binding?.pending, 'local may be uninitialized: ' + id.text);
        return binding;
    }
    // Data handles stay immutable and separate from numeric locals. Only
    // a numeric context unwraps the value, after checking its runtime kind.
    function dataRef(e, scope) {
        if (!layout) return null;
        if (ts.isIdentifier(e))
            return scope.get(e.text)?.data || layout.imports.get(e.text)?.data || null;
        if (ts.isParenthesizedExpression(e)) return dataRef(e.expression, scope);
        if (ts.isPropertyAccessExpression(e) && !e.questionDotToken && e.name.text !== 'length') {
            const parent = dataRef(e.expression, scope);
            return parent && parent + '.field(' + stringView(e.name.text) + ')';
        }
        if (ts.isElementAccessExpression(e) && !e.questionDotToken) {
            const parent = dataRef(e.expression, scope);
            if (!parent) return null;
            const key = e.argumentExpression;
            return parent + (ts.isStringLiteral(key) ? '.field(' + stringView(key.text) :
                '.at(' + value(key, scope)) + ')';
        }
        return search(e, scope, 'find');
    }
    function search(e, scope, method) {
        if (!layout || !ts.isCallExpression(e) || e.questionDotToken ||
            !ts.isPropertyAccessExpression(e.expression) || e.expression.questionDotToken ||
            e.expression.name.text !== method) return null;
        const parent = dataRef(e.expression.expression, scope);
        if (!parent) return null;
        const fn = e.arguments[0];
        requireForm(e.arguments.length === 1 && ts.isArrowFunction(fn) && !fn.modifiers &&
            fn.parameters.length === 1 && ts.isIdentifier(fn.parameters[0].name) &&
            !fn.parameters[0].initializer && !fn.parameters[0].dotDotDotToken && !ts.isBlock(fn.body),
            'expected one expression predicate');
        const key = fn.parameters[0].name.text;
        requireForm(!names.has(key) && !scope.has(key), 'predicate parameter shadows a binding');
        const item = 'item' + serial++;
        const localScope = new Map(scope);
        localScope.set(key, {data: item});
        return parent + '.' + method + '(budget, [&](DataRef ' + item + ') { return ' +
            condition(fn.body, localScope) + '; })';
    }
    function inputCall(e, predicate) {
        if (!layout || !ts.isCallExpression(e) || !ts.isPropertyAccessExpression(e.expression))
            return null;
        const callee = e.expression;
        if (!ts.isIdentifier(callee.expression) ||
            !layout.imports.get(callee.expression.text)?.input) return null;
        location = e;
        requireForm(!trigger, 'trigger callbacks do not support input snapshots');
        const op = callee.name.text;
        requireForm(!e.questionDotToken && !callee.questionDotToken &&
            ['axis','held','pressed','released'].includes(op), 'unsupported input method ' + op);
        requireForm(predicate === (op !== 'axis'), 'input.axis is numeric, action flags require a condition');
        requireForm(e.arguments.length === 1 && ts.isStringLiteral(e.arguments[0]),
            'input.' + op + ' requires one literal action name');
        return 'motion.action(InputRead::' + op + ', ' + stringView(e.arguments[0].text) + ')';
    }
    function buffer(node, scope) {
        return ts.isIdentifier(node) && scope.get(node.text)?.buffer;
    }
    function isSpatial(e) {
        return ts.isCallExpression(e) && !e.questionDotToken && ts.isPropertyAccessExpression(e.expression) &&
            !e.expression.questionDotToken && ts.isIdentifier(e.expression.expression) &&
            layout.imports.get(e.expression.expression.text)?.physics === true;
    }
    function mathValue(e, scope, initializer = false) {
        if (!layout) return null;
        const stored = layout.reference?.(e);
        if (stored) return {type:'EntityRef',id:'entityRef(motion,' + stored + ')'};
        if (ts.isPropertyAccessExpression(e) && e.name.text === 'valid') {
            const id = layout.reference?.(e.expression);
            if (id && e.questionDotToken)
                return {type:'bool',id:'(' + id + ' && queries(motion).exists(' + id + '))'};
            const ref = mathValue(e.expression,scope);
            if (ref?.type === 'EntityRef') return {type:'bool',id:ref.id + '.valid()'};
        }
        if (layout.booleans.has(fieldPath(e)))
            return {type:'bool',id:'(state.get(' + fieldIndex(e) + ') != 0)'};
        if (ts.isConditionalExpression(e)) {
            const yes = mathValue(e.whenTrue,scope), no = mathValue(e.whenFalse,scope);
            if (['Vector','Quaternion'].includes(yes?.type)) {
                requireForm(yes.type === no?.type,'expected matching conditional vector types');
                return {type:yes.type,id:'(' + condition(e.condition,scope) + ' ? ' + yes.id + ' : ' + no.id + ')'};
            }
        }
        if (ts.isCallExpression(e) && !e.questionDotToken && ts.isPropertyAccessExpression(e.expression) &&
            !e.expression.questionDotToken && e.expression.name.text === 'pointVelocity') {
            const owner = e.expression.expression;
            const ref = member(owner,layout.entity) ? {type:'EntityRef',id:'entityRef(motion,motion.owner)'} :
                mathValue(owner,scope);
            const point = e.arguments.length === 1 && mathValue(e.arguments[0],scope);
            requireForm(ref?.type === 'EntityRef' && point?.type === 'Vector','expected entity.pointVelocity(Vec3)');
            return {type:'Vector',id:'queries(motion).pointVelocity(' + ref.id + '.id, ' + point.id + ')'};
        }
        if (ts.isCallExpression(e) && !e.questionDotToken && ts.isPropertyAccessExpression(e.expression) &&
            !e.expression.questionDotToken && ts.isIdentifier(e.expression.expression) &&
            layout.imports.get(e.expression.expression.text)?.world && e.expression.name.text === 'fluidSample') {
            location = e;
            requireForm(e.arguments.length === 5,'expected fluidSample(point,up,halfHeight,radius,tangent)');
            const args = e.arguments.map((a,i) => {
                if (i === 2 || i === 3) return value(a,scope);
                const v = mathValue(a,scope);
                requireForm(v?.type === 'Vector','expected fluid sample Vec3');
                return v.id;
            });
            return {type:'FluidSample',id:'queries(motion).fluidSample(' + args.join(',') + ')'};
        }
        if (isSpatial(e)) {
            return spatialCall(ts, e, arg => member(arg,layout.entity)
                ? {type:'EntityRef',id:'entityRef(motion, motion.owner)'} : mathValue(arg,scope),
                arg => value(arg,scope), stringView, (node,ok,message) => {
                    location = node;
                    requireForm(ok,message);
                });
        }
        if (ts.isObjectLiteralExpression(e)) {
            const fields = objectFields(e);
            location = e;
            const axes = fields.has('w') ? ['w','x','y','z'] : ['x','y','z'];
            const type = fields.has('w') ? 'Quaternion' : 'Vector';
            requireForm(fields.size === axes.length && axes.every(key => fields.has(key)),
                'expected xyz vector or wxyz quaternion');
            return {type,id:type + '{' + axes.map(key => value(fields.get(key),scope)).join(', ') + '}'};
        }
        if (ts.isPropertyAccessExpression(e) && !e.questionDotToken) {
            const obj = e.expression;
            if (e.name.text === 'character' && member(obj,layout.entity))
                return {type:'CharacterRef',id:'CharacterRef{queries(motion),motion.owner}'};
            if (e.name.text === 'spriteAnimation' && member(obj,layout.entity))
                return {type:'Animation',id:'queries(motion).animation(motion.owner)'};
            if (e.name.text === 'flipX' && ts.isPropertyAccessExpression(obj) && !obj.questionDotToken &&
                obj.name.text === 'sprite' && member(obj.expression,layout.entity))
                return {type:'bool',id:'queries(motion).flippedX(motion.owner)'};
            const binding = bodyAccess.get(e.name.text);
            if (binding && member(obj,layout.entity))
                return {type:binding.type,id:'queries(motion).' + e.name.text + '(motion.owner)'};
            if (layout.binding && member(obj,layout.binding)) {
                const prop = layout.props.get(e.name.text);
                location = e;
                requireForm(prop,'unknown property ' + e.name.text);
                const read = 'properties.get(' + prop.index + ')';
                return prop.boolean ? {type:'bool',id:'(' + read + ' != 0)'} : {type:'double',id:read};
            }
            if (e.name.text === 'normal' && ts.isPropertyAccessExpression(obj) && !obj.questionDotToken &&
                obj.name.text === 'body2D') {
                const ref = member(obj.expression,layout.entity)
                    ? {type:'EntityRef',id:'entityRef(motion, motion.owner)'} : mathValue(obj.expression,scope);
                if (ref?.type === 'EntityRef')
                    return {type:'Vector',id:'queries(motion).planarNormal(' + ref.id + '.id)'};
            }
            if (e.name.text === 'transform' && member(obj, layout.entity))
                return {type:'RigidTransform',id:'queries(motion).transform(motion.owner)'};
            if (e.name.text === 'presentedTransform' && member(obj, layout.entity))
                return {type:'RigidTransform',id:'queries(motion).transform(motion.owner, true)'};
            if (e.name.text === 'position' && ts.isPropertyAccessExpression(obj) && !obj.questionDotToken &&
                obj.name.text === 'transform' && member(obj.expression, layout.entity))
                return {type:'Vector',id:'motion.position'};
            if (e.name.text === 'velocity' && member(obj,layout.entity)) {
                if (liveVelocity) return {type:'Vector',id:'queries(motion).velocity(motion.owner)'};
                layout.readsVelocity = true;
                return {type:'Vector',id:'motion.velocity'};
            }
        }
        if (ts.isCallExpression(e) && !e.questionDotToken && ts.isPropertyAccessExpression(e.expression) &&
            !e.expression.questionDotToken && e.expression.name.text === 'entity' &&
            ts.isIdentifier(e.expression.expression) && layout.imports.get(e.expression.expression.text)?.world) {
            location = e;
            if (e.arguments.length === 1) {
                const ref = dataRef(e.arguments[0], scope);
                if (ref) return {type:'EntityRef',id:'entityRef(motion, ' + ref + '.entityId())'};
            }
            requireForm(e.arguments.length === 1 && ts.isStringLiteral(e.arguments[0]) &&
                /^[1-9][0-9]{0,19}$/.test(e.arguments[0].text) && BigInt(e.arguments[0].text) <= 0xffffffffffffffffn,
                'world.entity requires a literal ID or a string ID from module data');
            return {type:'EntityRef', id:'entityRef(motion, ' + e.arguments[0].text + 'ULL)'};
        }
        if (ts.isPropertyAccessExpression(e) && !e.questionDotToken && e.name.text === 'mount') {
            const settings = e.expression;
            if (ts.isPropertyAccessExpression(settings) && !settings.questionDotToken &&
                settings.name.text === 'settings' && ts.isPropertyAccessExpression(settings.expression) &&
                !settings.expression.questionDotToken && settings.expression.name.text === 'wheel') {
                const entity = mathValue(settings.expression.expression, scope);
                if (entity?.type === 'EntityRef') return {type:'Vector',id:entity.id + '.mount()'};
            }
        }
        const query = entityOperation(ts, e, arg => {
            const data = mathValue(arg, scope);
            return data && {type:data.type, text:data.id};
        }, (node, ok, message) => { location = node; requireForm(ok,message); });
        if (query) return {type:query.type, id:query.text};
        if (ts.isElementAccessExpression(e) && !e.questionDotToken) {
            const list = mathValue(e.expression, scope);
            if (list?.type === 'PlanarVertices')
                return {type:'PlanarPoint',id:list.id + '.at(' + value(e.argumentExpression,scope) + ')'};
            if (list?.type === 'EntityList')
                return {type:'EntityRef', id:list.id + '.at(' + value(e.argumentExpression,scope) + ')'};
        }
        if (ts.isCallExpression(e) && !e.questionDotToken && ts.isIdentifier(e.expression) &&
            e.expression.text === 'Number' && !scope.has('Number') && !layout.imports.has('Number') &&
            e.arguments.length === 1 && ts.isPropertyAccessExpression(e.arguments[0]) &&
            !e.arguments[0].questionDotToken && e.arguments[0].name.text === 'id') {
            const entity = mathValue(e.arguments[0].expression,scope);
            if (entity?.type === 'EntityRef') return {type:'double',id:'double(' + entity.id + '.id)'};
        }
        if (ts.isIdentifier(e)) {
            const entry = scope.get(e.text) || layout.imports.get(e.text);
            requireForm(!entry?.pending, 'local may be uninitialized: ' + e.text);
            if (entry?.math && !entry.args) return entry;
        }
        if (ts.isCallExpression(e) && !e.questionDotToken && ts.isIdentifier(e.expression)) {
            const target = layout.imports.get(e.expression.text);
            if (!target?.math) return null;
            location = e;
            requireForm(initializer || !target.fields?.some(Boolean),
                'mutable helper call requires its own local declaration');
            requireForm(target.args && e.arguments.length >= target.min && e.arguments.length <= target.args.length,
                'wrong math helper arity');
            const args = e.arguments.map((a, i) => {
                const expected = target.args[i];
                if (expected === 'EntityRef' && member(a, layout.entity))
                    return 'entityRef(motion, motion.owner)';
                if (expected === 'double') return value(a, scope);
                if (expected === 'bool') {
                    if (a.kind === K.TrueKeyword || a.kind === K.FalseKeyword) return String(a.kind === K.TrueKeyword);
                    return condition(a,scope);
                }
                if (expected === 'double&') {
                    location = a;
                    const prefix = fieldPath(a);
                    const key = prefix ? prefix + '.' + target.fields[i] : target.fields[i];
                    requireForm(prefix !== null && layout.fields.has(key) && !layout.booleans.has(key),
                        'expected instance state with numeric field ' + target.fields[i]);
                    return 'state.at(' + layout.fields.get(key) + ')';
                }
                const arg = mathValue(a, scope);
                location = a;
                requireForm(arg?.type === expected, 'expected ' + expected + ' helper argument');
                return arg.id;
            });
            return {type:target.type, keys:target.keys, id:target.id + '(' + args.join(', ') + ')'};
        }
        if (ts.isPropertyAccessExpression(e) && !e.questionDotToken) {
            const base = mathValue(e.expression, scope);
            if (base) {
                location = e;
                if (base.type === 'CharacterRef' || base.type === 'CharacterState') {
                    const key = e.name.text, ref = base.type === 'CharacterRef';
                    const source = ref ? base.id + '.state()' : base.id;
                    if (key === 'state' && ref) return {type:'CharacterState',id:source};
                    const flag = key === 'supported' || (!ref && key === 'collided');
                    requireForm(flag || ['velocity','up','gravity','actualDisplacement','supportNormal','supportVelocity'].includes(key),
                        'unknown character field ' + key);
                    return {type:flag ? 'bool' : 'Vector',id:source + '.' + key};
                }
                if (base.type === 'FluidSample') {
                    const key = e.name.text;
                    requireForm(['immersion','density','velocity','acceleration'].includes(key),'unknown fluid sample field ' + key);
                    return {type:['immersion','density'].includes(key) ? 'double' : 'Vector',id:base.id + '.' + key};
                }
                if (base.type === 'Animation') {
                    const key = e.name.text;
                    requireForm(['ready','finished','playing','clip','error','events'].includes(key),
                        'unsupported animation snapshot field ' + key);
                    const type = key === 'events' ? 'AnimationEvents' : ['clip','error'].includes(key) ? 'Text' : 'bool';
                    return {type,id:base.id+'.require().'+key};
                }
                if (base.type === 'AnimationEvent' && e.name.text === 'name')
                    return {type:'Text',id:base.id};
                if (base.type === 'PlanarSnapshot') {
                    const fields = bodyAccess.get('body2D').fields;
                    requireForm(Object.hasOwn(fields,e.name.text),'unknown Body2DInfo field ' + e.name.text);
                    return {type:fields[e.name.text],id:base.id + '.require().' + e.name.text};
                }
                if (base.type === 'PlanarVertices' && e.name.text === 'length')
                    return {type:'double',id:'double(' + base.id + '.points.size())'};
                if (base.type === 'PlanarPoint' && ['x','y'].includes(e.name.text))
                    return {type:'double',id:base.id + '.' + e.name.text};
                if (base.type === 'QueryHit') {
                    const key = e.name.text, hit = base.id + '.require()';
                    if (key === 'entity') return {type:'EntityRef',id:'entityRef(motion, ' + hit + '.owner)'};
                    if (['point','normal'].includes(key)) return {type:'Vector',id:hit + '.' + key};
                    if (['distance','fraction'].includes(key)) return {type:'double',id:hit + '.' + key};
                    if (key === 'initialOverlap') return {type:'bool',id:hit + '.initialOverlap'};
                    throw new Unsupported('unsupported cast hit field ' + key);
                }
                const binding = bodyAccess.get(e.name.text);
                if (binding && base.type === 'EntityRef')
                    return {type:binding.type,id:'queries(motion).' + e.name.text + '(' + base.id + '.id)'};
                if (base.type === 'EntityRef' && e.name.text === 'transform')
                    return {type:'RigidTransform',id:base.id + '.transform()'};
                if (base.type === 'EntityRef' && e.name.text === 'presentedTransform')
                    return {type:'RigidTransform',id:'queries(motion).transform(' + base.id + '.id, true)'};
                if (base.type === 'RigidTransform' && e.name.text === 'position')
                    return {type:'Vector',id:base.id + '.position'};
                if (base.type === 'RigidTransform' && e.name.text === 'rotation')
                    return {type:'Quaternion',id:base.id + '.rotation'};
                if (base.type === 'EntityList' && e.name.text === 'length')
                    return {type:'double',id:base.id + '.size()'};
                if (base.type === 'EntityRef' && e.name.text === 'velocity')
                    return {type:'Vector',id:base.id + '.velocity()'};
                if (base.type === 'EntityRef' && e.name.text === 'children')
                    return {type:'EntityList',id:base.id + '.children()'};
                if (base.keys) {
                    const index = base.keys.indexOf(e.name.text);
                    requireForm(index >= 0, 'unknown numeric helper result field ' + e.name.text);
                    return {type:'double', id:base.id + '[' + index + ']'};
                }
                requireForm(['Vector','Quaternion'].includes(base.type) &&
                    (['x','y','z'].includes(e.name.text) || (base.type === 'Quaternion' && e.name.text === 'w')),
                    'invalid math component');
                return {type:'double', id:base.id + '.' + e.name.text};
            }
        }
        return null;
    }
    function value(e, scope) {
        if (layout) {
            const counter = counterRead(ts,e,layout,(node,ok,reason) => {
                location = node;
                requireForm(ok,reason);
            },stringView);
            if (counter) return 'double(queries(motion).counter(' + counter + '))';
        }
        if (layout && (ts.isElementAccessExpression(e) || ts.isPropertyAccessExpression(e)) &&
            !e.questionDotToken && buffer(e.expression, scope)) {
            const view = buffer(e.expression, scope);
            if (ts.isElementAccessExpression(e))
                return view + '.get(' + value(e.argumentExpression,scope) + ')';
            requireForm(e.name.text === 'length', 'expected buffer length');
            return view + '.size()';
        }
        if (layout && buffer(e, scope)) throw new Unsupported('expected indexed Int32Array access');
        const math = mathValue(e, scope);
        if (math) {
            location = e;
            requireForm(math.type === 'double', 'expected scalar math result');
            return math.id;
        }
        const action = inputCall(e, false);
        if (action) return action;
        location = e;
        const data = dataRef(e, scope);
        if (data) return data + '.number()';
        const index = search(e, scope, 'findIndex');
        if (index) return index;
        if (layout && ts.isPropertyAccessExpression(e) && !e.questionDotToken && e.name.text === 'length') {
            const parent = dataRef(e.expression, scope);
            if (parent) return parent + '.length()';
        }
        if (layout && ts.isCallExpression(e) && !e.questionDotToken && ts.isIdentifier(e.expression)) {
            const target = layout.imports.get(e.expression.text);
            requireForm(target && !target.data && !target.math && !target.buffers && e.arguments.length === target.arity, 'expected imported scalar function and matching arity');
            return target.id + '(motion, ' + e.arguments.map(arg => value(arg, scope)).join(', ') + ')';
        }
        if (moduleData && ts.isPropertyAccessExpression(e) && !e.questionDotToken &&
            ts.isIdentifier(e.expression) && !scope.has(e.expression.text)) {
            const record = moduleData.get(e.expression.text);
            requireForm(record?.numeric?.has(e.name.text),'expected numeric module field');
            return record.data + '.field(' + stringView(e.name.text) + ').number()';
        }
        if (layout && fieldPath(e))
            return 'state.get(' + fieldIndex(e) + ')';
        if ((layout || id === 'motion') && ts.isPropertyAccessExpression(e)) {
            const path = [];
            let root = e;
            while (ts.isPropertyAccessExpression(root) && !root.questionDotToken) {
                path.unshift(root.name.text);
                root = root.expression;
            }
            const axis = path.pop();
            const bound = layout ? root.kind === K.ThisKeyword && path.shift() === layout.entity
                : ts.isIdentifier(root) && root.text === fn.parameters[0].name.text;
            const vector = new Map([['velocity','velocity'], ['transform.position','position']])
                .get(path.join('.'));
            requireForm(bound &&
                vector && ['x','y','z'].includes(axis), 'expected a body velocity or transform.position component');
            if (layout && vector === 'velocity') layout.readsVelocity = true;
            return 'motion.' + vector + '.' + axis;
        }
        if (ts.isIdentifier(e)) return local(e, scope);
        if (ts.isNumericLiteral(e) && /^\d+$/.test(e.getText(file)) && Number(e.text) <= 2147483647)
            return Number(e.text) + '.0';
        if (!layout && !helperName && id !== 'motion' && ts.isElementAccessExpression(e) && !e.questionDotToken)
            return array(e.expression) + '.get(' + value(e.argumentExpression, scope) + ')';
        if (!layout && !helperName && ts.isPropertyAccessExpression(e) && !e.questionDotToken && e.name.text === 'length')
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
                if (layout && e.operatorToken.kind === K.PercentToken)
                    return 'finiteValue(std::fmod(' + value(e.left,scope) + ', ' + value(e.right,scope) + '))';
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
                if (layout) {
                    arity.set('exp',1);
                    arity.set('sqrt',1);
                    arity.set('abs',1);
                    arity.set('max',2);
                    arity.set('min',2);
                }
                requireForm(arity.get(name) === e.arguments.length, 'unsupported Math intrinsic');
                const args = e.arguments.map(arg => value(arg, scope));
                return 'finiteValue(std::' + name + '(' + args.join(', ') + '))';
            }
        }
        throw new Unsupported('expression outside numeric subset');
    }
    function condition(e, scope) {
        if (layout && (e.kind === K.TrueKeyword || e.kind === K.FalseKeyword)) return String(e.kind === K.TrueKeyword);
        if (trigger && ts.isPropertyAccessExpression(e) && !e.questionDotToken && e.name.text === 'lockRotation') {
            const body = e.expression, other = body.expression;
            if (ts.isPropertyAccessExpression(body) && !body.questionDotToken && body.name.text === 'body2D' &&
                ts.isPropertyAccessExpression(other) && !other.questionDotToken && other.name.text === 'other' &&
                ts.isIdentifier(other.expression) && arrays.has(other.expression.text))
                return 'queries(motion).body2D(motion.other).require().lockRotation';
        }
        if (layout && id === 'update' && ts.isPropertyAccessExpression(e) && e.questionDotToken &&
            ['modal','visible','enabled'].includes(e.name.text) && ts.isPropertyAccessExpression(e.expression) &&
            member(e.expression,e.expression.name.text) && layout.documents.has(e.expression.name.text)) {
            const flag = {modal:'Modal',visible:'Visible',enabled:'Enabled'}[e.name.text];
            return 'motion.documentFlag(' + layout.documents.get(e.expression.name.text) + ', DocumentFlag::' + flag + ')';
        }
        if (layout && layout.booleans.has(fieldPath(e))) return mathValue(e,scope).id;
        if (layout && ts.isPrefixUnaryExpression(e) && e.operator === K.ExclamationToken)
            return '!(' + condition(e.operand,scope) + ')';
        if (layout && (ts.isIdentifier(e) || isSpatial(e) ||
            (ts.isPropertyAccessExpression(e) && (bodyAccess.get(e.name.text)?.type === 'bool' ||
                ['character','supported','collided','flipX','ready','playing','finished','error','initialOverlap','valid','lockRotation','oneWay','body2D'].includes(e.name.text) ||
                (layout.binding && member(e.expression,layout.binding)))))) {
            const result = mathValue(e,scope);
            if (result?.type === 'CharacterRef') return result.id + '.present()';
            if (result?.type === 'Animation') return result.id+'.present';
            if (result?.type === 'Text') return '!'+result.id+'.empty()';
            if (result?.type === 'PlanarSnapshot') return result.id + '.present';
            if (result?.type === 'QueryHit') return result.id + '.hit';
            if (result?.type === 'bool') return result.id;
        }
        if (layout && ts.isPropertyAccessExpression(e) && !e.questionDotToken &&
            ['wheel','powertrain'].includes(e.name.text)) {
            const base = mathValue(e.expression, scope);
            if (base?.type === 'EntityRef') return base.id + '.has(Component::' + e.name.text + ')';
        }
        const action = inputCall(e, true);
        if (action) return '(' + action + ' != 0)';
        location = e;
        if (layout && ts.isIdentifier(e) && typeof scope.get(e.text) === 'string')
            return '(' + scope.get(e.text) + ' != 0)';
        if (layout && ts.isPropertyAccessExpression(e) && !e.questionDotToken && e.name.text === 'entity') {
            const hit = mathValue(e.expression,scope);
            if (hit?.type === 'QueryHit') return '(' + hit.id + '.require().owner != 0)';
        }
        if (layout && ts.isParenthesizedExpression(e)) return condition(e.expression, scope);
        if (layout && ts.isBinaryExpression(e)) {
            if ([K.EqualsEqualsEqualsToken,K.ExclamationEqualsEqualsToken].includes(e.operatorToken.kind)) {
                const lhs = textValue(e.left,scope);
                if (lhs) {
                    const rhs = textValue(e.right,scope);
                    requireForm(rhs,'expected a string comparison');
                    return '(' + lhs + (e.operatorToken.kind === K.EqualsEqualsEqualsToken ? ' == ' : ' != ') + rhs + ')';
                }
            }
            if ([K.AmpersandAmpersandToken, K.BarBarToken].includes(e.operatorToken.kind))
                return '(' + condition(e.left, scope) +
                    (e.operatorToken.kind === K.AmpersandAmpersandToken ? ' && ' : ' || ') +
                    condition(e.right, scope) + ')';
            if ([K.EqualsEqualsEqualsToken,K.ExclamationEqualsEqualsToken].includes(e.operatorToken.kind) &&
                ts.isStringLiteral(e.right)) {
                if (trigger && ts.isPropertyAccessExpression(e.left) && e.left.questionDotToken &&
                    e.left.name.text === 'kind') {
                    const body = e.left.expression, other = body.expression;
                    requireForm(ts.isPropertyAccessExpression(body) && body.questionDotToken &&
                        body.name.text === 'body2D' && ts.isPropertyAccessExpression(other) &&
                        !other.questionDotToken && other.name.text === 'other' && ts.isIdentifier(other.expression) &&
                        arrays.has(other.expression.text), 'expected event.other?.body2D?.kind');
                    const match = 'queries(motion).matchesPlanar(motion.other, ' + stringView(e.right.text) + ')';
                    return e.operatorToken.kind === K.EqualsEqualsEqualsToken ? match : '!' + match;
                }
                const lhs = mathValue(e.left,scope);
                if (lhs?.type === 'PlanarKind')
                    return lhs.id + (e.operatorToken.kind === K.EqualsEqualsEqualsToken ? ' == ' : ' != ') + stringView(e.right.text);
            }
            if (e.operatorToken.kind === K.EqualsEqualsEqualsToken) {
                const ref = dataRef(e.left, scope);
                if (ref) {
                    const other = dataRef(e.right, scope);
                    if (other) return ref + '.equals(' + other + ')';
                    if (ts.isStringLiteral(e.right)) return ref + '.isString(' + stringView(e.right.text) + ')';
                    if (e.right.kind === K.NullKeyword) return ref + '.isNull()';
                    if ([K.TrueKeyword, K.FalseKeyword].includes(e.right.kind))
                        return ref + '.isBoolean(' + (e.right.kind === K.TrueKeyword) + ')';
                    return ref + '.isNumber(' + value(e.right, scope) + ')';
                }
            }
        }
        const op = ts.isBinaryExpression(e) && new Map([
            [K.LessThanToken, '<'], [K.EqualsEqualsEqualsToken, '=='],
            ...(layout || helperName ? [[K.GreaterThanToken,'>'], [K.GreaterThanEqualsToken,'>='], [K.LessThanEqualsToken,'<=']] : [])
        ]).get(e.operatorToken.kind);
        requireForm(op, layout ? 'expected a supported numeric comparison' : 'expected < or ===');
        return value(e.left, scope) + ' ' + op + ' ' + value(e.right, scope);
    }
    function textValue(e,scope) {
        if (ts.isStringLiteral(e)) return stringView(e.text);
        if (ts.isConditionalExpression(e)) {
            const yes = textValue(e.whenTrue,scope);
            if (!yes) return null;
            const no = textValue(e.whenFalse,scope);
            requireForm(no,'expected two string alternatives');
            return '(' + condition(e.condition,scope) + ' ? ' + yes + ' : ' + no + ')';
        }
        if (ts.isIdentifier(e) || (ts.isPropertyAccessExpression(e) && !e.questionDotToken &&
            ['name','clip','error'].includes(e.name.text))) {
            const v = mathValue(e,scope);
            if (v?.type === 'Text') return v.id;
        }
        return null;
    }
    const immutable = new Set();
    function declaration(list, scope, d = list?.declarations?.[0]) {
        requireForm(list && ts.isVariableDeclarationList(list) &&
            ((list.flags & ts.NodeFlags.Let) || (layout && list.flags & ts.NodeFlags.Const)) &&
            (list.declarations.length === 1 || (layout && ts.isVariableStatement(list.parent))),
            'expected one local binding or a class local declaration list');
        location = d;
        if (layout && !d.initializer && (list.flags & ts.NodeFlags.Let) && ts.isVariableStatement(list.parent)) {
            declare(d.name);
            const slot = {id:'local'+serial++};
            scope.set(d.name.text,{pending:slot});
            return slot;
        }
        requireForm(d.initializer, 'initializer required');
        declare(d.name);
        if (list.flags & ts.NodeFlags.Const) immutable.add(d.name.text);
        const init = d.initializer;
        if (layout && ts.isCallExpression(init) && ts.isPropertyAccessExpression(init.expression) &&
            ['held','pressed','released'].includes(init.expression.name.text)) {
            const action = inputCall(init,true);
            if (action) {
                const id = 'flag' + serial++;
                scope.set(d.name.text, {math:true,id,type:'bool'});
                return '[[maybe_unused]] const bool ' + id + ' = ' + action + ' != 0';
            }
        }
        if (layout && ts.isBinaryExpression(init) && [K.AmpersandAmpersandToken,K.BarBarToken].includes(init.operatorToken.kind)) {
            const id = 'flag' + serial++;
            const test = condition(init,scope);
            scope.set(d.name.text,{math:true,id,type:'bool'});
            return '[[maybe_unused]] const bool ' + id + ' = ' + test;
        }
        if (layout && (ts.isConditionalExpression(init) || ts.isStringLiteral(init))) {
            const text = textValue(init,scope);
            if (text) {
                const key = 'text' + serial++;
                scope.set(d.name.text,{math:true,type:'Text',id:key});
                return '[[maybe_unused]] const std::string ' + key + '{' + text + '}';
            }
        }
        if (layout && ts.isBinaryExpression(init) && [K.GreaterThanToken,K.LessThanToken,
            K.GreaterThanEqualsToken,K.LessThanEqualsToken].includes(init.operatorToken.kind)) {
            const test = condition(init,scope), key = 'flag' + serial++;
            scope.set(d.name.text,{math:true,type:'bool',id:key});
            return '[[maybe_unused]] const bool ' + key + ' = ' + test;
        }
        if (layout && ts.isNewExpression(init)) {
            location = init;
            requireForm(ts.isIdentifier(init.expression) && init.expression.text === 'Int32Array' &&
                !names.has('Int32Array') && init.arguments?.length === 1, 'expected new Int32Array(length or literal)');
            const arg = init.arguments[0];
            const values = ts.isArrayLiteralExpression(arg) ? arg.elements : [];
            const size = ts.isArrayLiteralExpression(arg) ? values.length :
                ts.isNumericLiteral(arg) ? Number(arg.text) : NaN;
            requireForm(Number.isInteger(size) && size >= 0 && (cells += size) <= 8192,
                'expected fixed size, maximum 8192 Int32Array elements per callback');
            const name = 'buf' + serial++;
            const items = values.map((v,i) => name + '.set(' + i + ',' + value(v,scope) + ')');
            scope.set(d.name.text, {buffer:name});
            return 'std::array<int32_t,' + size + '> ' + name + 'Storage{}; IntBuffer ' + name +
                '{' + name + 'Storage.data(), ' + size + '};' + items.join(';');
        }
        if (layout && ts.isCallExpression(init) && !init.questionDotToken && ts.isIdentifier(init.expression)) {
            const target = layout.imports.get(init.expression.text);
            if (target?.buffers) {
                location = init;
                const args = init.arguments.map(a => buffer(a,scope));
                requireForm(args.length === target.arity && args.every(Boolean),
                    'expected local Int32Array arguments with matching arity');
                const name = 'v' + serial++;
                scope.set(d.name.text, name);
                return '[[maybe_unused]] double ' + name + ' = ' + target.id +
                    '(budget, {' + args.join(',') + '})';
            }
        }
        const math = mathValue(d.initializer, scope, true);
        if (math && math.type !== 'double') {
            const id = 'vec' + serial++;
            scope.set(d.name.text, {math:true, id, type:math.type, keys:math.keys});
            const qualifier = (list.flags & ts.NodeFlags.Let) ? '' : 'const ';
            return '[[maybe_unused]] ' + qualifier + 'auto ' + id + ' = ' + math.id;
        }
        const ref = dataRef(d.initializer, scope);
        if (ref) {
            const alias = 'data' + serial++;
            scope.set(d.name.text, {data: alias});
            return '[[maybe_unused]] const DataRef ' + alias + ' = ' + ref;
        }
        const initial = value(d.initializer, scope);
        const name = 'v' + serial++;
        scope.set(d.name.text, name);
        return 'double ' + name + ' = ' + initial;
    }
    function increment(e, scope) {
        requireForm(e && ts.isPostfixUnaryExpression(e) && e.operator === K.PlusPlusToken, 'expected local++');
        const name = local(e.operand, scope);
        requireForm(!immutable.has(e.operand.text), 'cannot increment a const binding');
        requireForm(typeof name === 'string', 'cannot increment a data reference');
        return name + (fp ? ' = finiteValue(' : ' = checked(') + name + ' + 1.0)';
    }
    let wroteVelocity = false, bareReturn = false;
    function fieldIndex(node) {
        location = node;
        requireForm(layout.fields.has(fieldPath(node)),
            'expected a declared numeric state field');
        return layout.fields.get(fieldPath(node));
    }
    function rigidPose(e,scope) {
        const fields = objectFields(e,true);
        requireForm(fields.size === 2 && fields.has('position') && fields.has('rotation'),
            'expected position and rotation');
        const position = mathValue(fields.get('position'),scope);
        const rotation = mathValue(fields.get('rotation'),scope);
        location = e;
        requireForm(position?.type === 'Vector' && rotation?.type === 'Quaternion',
            'expected Vec3 position and quaternion rotation');
        return 'RigidTransform{' + position.id + ', ' + rotation.id + '}';
    }
    function setView(call,scope) {
        const [pose,fov,range] = call.arguments;
        requireForm(call.arguments.length >= 1 && call.arguments.length <= 3, 'expected view pose, optional FOV and range');
        const fields = range ? objectFields(range) : new Map();
        for (const [key,node] of fields) {
            location = node;
            requireForm(['near','far','height','projection'].includes(key), 'unsupported view option ' + key);
        }
        const projection = fields.get('projection');
        if (projection) {
            location = projection;
            requireForm(ts.isStringLiteral(projection) && ['orthographic','perspective'].includes(projection.text),
                'expected perspective or orthographic projection');
        }
        const scalar = (arg,fallback) => arg ? value(arg,scope) : fallback;
        const args = [rigidPose(pose,scope),scalar(fov,70),scalar(fields.get('near'),.1),
            scalar(fields.get('far'),500),projection?.text === 'orthographic',scalar(fields.get('height'),10)];
        return 'queries(motion).setView(' + args.join(', ') + ');';
    }
    const updates = new Map([[K.EqualsToken,''], [K.PlusEqualsToken,'+'], [K.MinusEqualsToken,'-'],
        [K.AsteriskEqualsToken,'*'], [K.SlashEqualsToken,'/']]);
    function assignLocal(e, scope) {
        const key = e.left.text, binding = scope.get(key);
        const op = updates.get(e.operatorToken.kind);
        requireForm(binding && !immutable.has(key) && !arrays.has(key), 'expected mutable local ' + key);
        const slot = binding.pending;
        requireForm(!slot || !op, 'local may be uninitialized: ' + key);
        const rhs = mathValue(e.right,scope);
        const type = rhs?.type ?? 'double';
        const target = slot ? slot.id : binding.id ?? binding;
        const prior = slot ? slot.type : typeof binding === 'string' ? 'double' : binding.type;
        requireForm(['double','Vector','Quaternion'].includes(type) && (!prior || prior === type) &&
            (slot || typeof binding === 'string' || binding.math) && (!op || type === 'double'),
            'incompatible local assignment: ' + key);
        const code = rhs?.id ?? value(e.right,scope);
        if (slot) {
            slot.type = type;
            scope.set(key,type === 'double' ? target : {math:true,id:target,type});
        }
        return target + ' = ' + (op ? 'finiteValue(' + target + ' ' + op + ' (' + code + '))' : code) + ';';
    }
    function block(body, outer, depth, terminal = true, exitScope = null) {
        requireForm((ts.isBlock(body) || (layout && (ts.isExpressionStatement(body) || ts.isIfStatement(body) || ts.isReturnStatement(body)))) && depth <= 8,
            'expected shallow block or single expression');
        const inherited = new Set(names);
        const scope = new Map(outer);
        const lines = [];
        const statements = ts.isBlock(body) ? (id === 'derived' && !depth ? body.statements.slice(1) : body.statements) : [body];
        for (const s of statements) {
            location = s;
            const last = terminal && s === statements.at(-1);
            if (layout && ts.isReturnStatement(s) && !s.expression) {
                bareReturn = true;
                lines.push(frame ? 'return;' : 'return {};');
            } else if (ts.isVariableStatement(s)) {
                for (const d of s.declarationList.declarations) {
                    const decl = declaration(s.declarationList, scope, d);
                    lines.push(typeof decl === 'string' ? decl + ';' : decl);
                }
            } else if (ts.isExpressionStatement(s)) {
                const e = s.expression;
                if (layout && id === 'update' && ts.isCallExpression(e) && !e.questionDotToken &&
                    ts.isPropertyAccessExpression(e.expression) && !e.expression.questionDotToken &&
                    e.expression.name.text === 'reload' && ts.isIdentifier(e.expression.expression) &&
                    layout.imports.get(e.expression.expression.text)?.scenes && !e.arguments.length) {
                    lines.push('if (!motion.ui) throw Retry{};', 'motion.ui->reload();');
                } else if (layout && id === 'presentationUpdate' && ts.isCallExpression(e) && !e.questionDotToken &&
                    ts.isPropertyAccessExpression(e.expression) && member(e.expression,e.expression.name.text) &&
                    layout.views.has(e.expression.name.text)) {
                    const arg = e.arguments.length === 1 && mathValue(e.arguments[0],scope);
                    requireForm(arg?.type === 'RigidTransform','view helper requires one transform');
                    lines.push(layout.views.get(e.expression.name.text) + '(state, properties, motion, ' + arg.id + ');');
                } else if (layout && !frame && ts.isCallExpression(e) && !e.questionDotToken &&
                    ts.isPropertyAccessExpression(e.expression) && !e.expression.questionDotToken &&
                    e.expression.name.text === 'accelerate') {
                    const motor = mathValue(e.expression.expression,scope);
                    const arg = e.arguments.length === 1 && mathValue(e.arguments[0],scope);
                    requireForm(motor?.type === 'CharacterRef' && arg?.type === 'Vector','expected character.accelerate(Vec3)');
                    lines.push('queries(motion).characterAccelerate(' + motor.id + '.id, ' + arg.id + ');');
                } else if (layout && !frame && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                    ts.isPropertyAccessExpression(e.left) && !e.left.questionDotToken &&
                    e.left.name.text === 'velocity' && !member(e.left.expression,layout.entity) &&
                    mathValue(e.left.expression,scope)?.type === 'CharacterRef') {
                    const motor = mathValue(e.left.expression,scope), v = mathValue(e.right,scope);
                    requireForm(v?.type === 'Vector','expected character velocity Vec3');
                    lines.push('queries(motion).characterVelocity(' + motor.id + '.id, ' + v.id + ');');
                } else if (layout && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                    layout.reference?.(e.left)) {
                    const ref = e.right.kind === K.NullKeyword ? null : mathValue(e.right,scope);
                    requireForm(e.right.kind === K.NullKeyword || ref?.type === 'EntityRef',
                        'expected entity handle or null');
                    lines.push(layout.reference(e.left) + ' = ' + (ref ? ref.id + '.id' : '0') + ';');
                } else if (layout && ts.isCallExpression(e) && !e.questionDotToken &&
                    ts.isPropertyAccessExpression(e.expression) && !e.expression.questionDotToken &&
                    member(e.expression.expression,layout.entity) && e.expression.name.text === 'setSpriteAnimation') {
                    requireForm(e.arguments.length === 1 && ts.isObjectLiteralExpression(e.arguments[0]),
                        'expected sprite animation options');
                    const options = new Map();
                    for (const f of e.arguments[0].properties) {
                        location = f;
                        requireForm((ts.isPropertyAssignment(f) || (ts.isShorthandPropertyAssignment(f) &&
                            !f.objectAssignmentInitializer)) && ts.isIdentifier(f.name) && !options.has(f.name.text),
                            'expected unique animation setting');
                        options.set(f.name.text,f.initializer ?? f.name);
                    }
                    requireForm(options.size === 4 && ['clip','time','playing','loop'].every(k => options.has(k)),
                        'expected clip, time, playing and loop');
                    const clip = textValue(options.get('clip'),scope);
                    requireForm(clip,'expected string clip');
                    lines.push('queries(motion).play(motion.owner, ' + [clip,value(options.get('time'),scope),
                        condition(options.get('playing'),scope),condition(options.get('loop'),scope)].join(', ') + ');');
                } else if (layout && !frame && ts.isCallExpression(e) && !e.questionDotToken &&
                    ts.isPropertyAccessExpression(e.expression) && !e.expression.questionDotToken &&
                    !member(e.expression.expression,layout.entity) && e.expression.name.text === 'applyImpulse') {
                    const target = mathValue(e.expression.expression,scope);
                    const impulse = e.arguments.length === 1 && mathValue(e.arguments[0],scope);
                    requireForm(target?.type === 'EntityRef' && impulse?.type === 'Vector','expected entity impulse');
                    lines.push('queries(motion).applyImpulse(' + target.id + '.id, ' + impulse.id + ');');
                } else if (layout && sessionCall(ts,e,layout,'set')) {
                    const [key,amount] = e.arguments;
                    requireForm(e.arguments.length === 2 && ts.isStringLiteral(key) && !key.text.includes('\0'),
                        'expected session.set(literal key, integer)');
                    lines.push('queries(motion).setCounter(' + stringView(key.text) + ', ' + value(amount,scope) + ');');
                } else if (layout && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                    ts.isPropertyAccessExpression(e.left) && !e.left.questionDotToken &&
                    e.left.name.text === 'renderVisible' && member(e.left.expression,layout.entity)) {
                    lines.push('queries(motion).setVisible(motion.owner, ' + condition(e.right,scope) + ');');
                } else if (layout && ts.isPostfixUnaryExpression(e) && e.operator === K.PlusPlusToken && fieldPath(e.operand)) {
                    const index = fieldIndex(e.operand);
                    requireForm(!layout.booleans.has(fieldPath(e.operand)), 'expected numeric state increment');
                    lines.push('state.set(' + index + ', state.get(' + index + ') + 1.0);');
                } else if (layout && ts.isBinaryExpression(e) && ts.isIdentifier(e.left) && updates.has(e.operatorToken.kind)) {
                    lines.push(assignLocal(e,scope));
                } else if (layout && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                    ts.isElementAccessExpression(e.left) && !e.left.questionDotToken && buffer(e.left.expression,scope)) {
                    lines.push(buffer(e.left.expression,scope) + '.set(' + value(e.left.argumentExpression,scope) +
                        ', ' + value(e.right,scope) + ');');
                } else if (layout && ts.isBinaryExpression(e) &&
                    [K.EqualsToken,K.PlusEqualsToken,K.MinusEqualsToken,K.AsteriskEqualsToken].includes(e.operatorToken.kind) && fieldPath(e.left)) {
                    const index = fieldIndex(e.left);
                    if (layout.booleans.has(fieldPath(e.left))) {
                        requireForm(e.operatorToken.kind === K.EqualsToken, 'expected boolean assignment');
                        lines.push('state.set(' + index + ', ' + condition(e.right,scope) + ' ? 1.0 : 0.0);');
                        continue;
                    }
                    const prior = e.operatorToken.kind === K.EqualsToken ? '' :
                        'state.get(' + index + ') ' + (e.operatorToken.kind === K.PlusEqualsToken ? '+' :
                            e.operatorToken.kind === K.MinusEqualsToken ? '-' : '*') + ' ';
                    lines.push('state.set(' + index + ', ' + prior + '(' + value(e.right, scope) + '));');
                } else if (layout && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                    ts.isPropertyAccessExpression(e.left) && !e.left.questionDotToken &&
                    ts.isIdentifier(e.left.expression) && layout.imports.has(e.left.expression.text)) {
                    const record = layout.imports.get(e.left.expression.text);
                    const key = e.left.name.text;
                    requireForm(record.numeric?.has(key), 'expected existing numeric module field ' + key);
                    lines.push(record.data + '.assign(' + stringView(key) + ', ' + value(e.right, scope) + ');');
                } else if (layout && id === 'update' && last && ts.isBinaryExpression(e) &&
                    e.operatorToken.kind === K.EqualsToken && ts.isPropertyAccessExpression(e.left) &&
                    !e.left.questionDotToken && e.left.name.text === 'transform' && member(e.left.expression,layout.entity)) {
                    const fields = objectFields(e.right);
                    const position = fields.has('position') && mathValue(fields.get('position'),scope);
                    requireForm(fields.size === 1 && position?.type === 'Vector','expected position-only transform');
                    lines.push('queries(motion).setTransform(motion.owner, RigidTransform{' + position.id +
                        ', queries(motion).transform(motion.owner).rotation});');
                } else if (layout && !frame && last && ts.isBinaryExpression(e) &&
                    e.operatorToken.kind === K.EqualsToken && ts.isPropertyAccessExpression(e.left) &&
                    !e.left.questionDotToken && e.left.name.text === 'transform') {
                    const ref = mathValue(e.left.expression,scope);
                    requireForm(ref?.type === 'EntityRef','expected entity for transform assignment');
                    lines.push('queries(motion).setTransform(' + ref.id + '.id, ' + rigidPose(e.right,scope) + ');');
                } else if (layout && (id === 'presentationUpdate' || id === 'viewMethod') && last && ts.isCallExpression(e) &&
                    !e.questionDotToken && ts.isPropertyAccessExpression(e.expression) && !e.expression.questionDotToken &&
                    e.expression.name.text === 'setView' && ts.isIdentifier(e.expression.expression) &&
                    layout.imports.get(e.expression.expression.text)?.world) {
                    lines.push(setView(e,scope));
                } else if (layout && !frame && ts.isCallExpression(e) && !e.questionDotToken &&
                    ts.isPropertyAccessExpression(e.expression) && !e.expression.questionDotToken &&
                    member(e.expression.expression, layout.entity) &&
                    (e.expression.name.text === 'setSprite' || bodyCommands.some(c => c.name === e.expression.name.text))) {
                    const method = e.expression.name.text;
                    requireForm(e.arguments.length === 1,'expected one command argument');
                    if (method === 'setSprite') {
                        const options = objectFields(e.arguments[0]);
                        requireForm(options.size === 1 && options.has('flipX'),'expected setSprite({flipX})');
                        lines.push('queries(motion).flipSpriteX(motion.owner, ' + condition(options.get('flipX'),scope) + ');');
                    } else {
                        const tail = statements.at(-1);
                        const next = ts.isIfStatement(tail) && !tail.elseStatement ? tail.thenStatement : tail;
                        const spriteTail = terminal && statements.at(-2) === s && ts.isExpressionStatement(next) &&
                            ts.isCallExpression(next.expression) && ts.isPropertyAccessExpression(next.expression.expression) &&
                            next.expression.expression.name.text === 'setSprite';
                        requireForm(last || method === 'applyImpulse' || spriteTail,
                            'expected final body command or sprite update');
                        const v = mathValue(e.arguments[0],scope);
                        requireForm(v?.type === 'Vector','expected a Vec3');
                        lines.push('queries(motion).' + method + '(motion.owner, ' + v.id + ');');
                    }
                } else if (layout && !frame && !depth && last) {
                    if (ts.isCallExpression(e) && !e.questionDotToken && ts.isPropertyAccessExpression(e.expression) &&
                        !e.expression.questionDotToken && e.expression.name.text === 'setKinematicVelocity' &&
                        member(e.expression.expression, layout.entity)) {
                        requireForm(e.arguments.length === 1 || e.arguments.length === 2, 'expected linear and optional angular velocity');
                        const vectors = e.arguments.map(arg => {
                            const v = mathValue(arg,scope);
                            location = arg;
                            requireForm(v?.type === 'Vector','expected kinematic Vec3');
                            return v.id;
                        });
                        lines.push('queries(motion).kinematic(motion.owner, ' + vectors[0] + ', ' + (vectors[1] || 'Vector{}') + ');');
                        continue;
                    }
                    if (ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                        ts.isPropertyAccessExpression(e.left) && !e.left.questionDotToken &&
                        member(e.left.expression,layout.entity) && bodyAccess.has(e.left.name.text)) {
                        const key = e.left.name.text;
                        requireForm(bodyAccess.get(key).writable, 'read-only Entity.' + key);
                        const v = mathValue(e.right,scope);
                        requireForm(v?.type === 'Vector','expected Vec3 for Entity.' + key);
                        lines.push('queries(motion).set' + key[0].toUpperCase() + key.slice(1) +
                            '(motion.owner, ' + v.id + ');');
                        continue;
                    }
                    const fields = velocityFields(e, layout);
                    wroteVelocity = true;
                    const xyz = ['x','y','z'].map(axis => value(fields.get(axis), scope));
                    lines.push('return {' + xyz.join(', ') + '};');
                } else if (!layout && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
                    ts.isElementAccessExpression(e.left) && !e.left.questionDotToken) {
                    lines.push(array(e.left.expression) + '.set(' + value(e.left.argumentExpression, scope)
                        + ', ' + value(e.right, scope) + ');');
                } else lines.push(increment(e, scope) + ';');
            } else if (layout && ts.isForOfStatement(s)) {
                const list = s.initializer;
                requireForm(!s.awaitModifier && ts.isVariableDeclarationList(list) &&
                    (list.flags & (ts.NodeFlags.Let | ts.NodeFlags.Const)) && list.declarations.length === 1 &&
                    !list.declarations[0].initializer, 'expected for (const item of array)');
                const binding = list.declarations[0].name;
                declare(binding);
                if (ts.isPropertyAccessExpression(s.expression) && s.expression.name.text === 'events' &&
                    ts.isIdentifier(s.expression.expression) && scope.get(s.expression.expression.text)?.type === 'Animation') {
                    const events = mathValue(s.expression,scope);
                    requireForm(events?.type === 'AnimationEvents' && (list.flags & ts.NodeFlags.Const),
                        'expected const animation event');
                    const item = 'event' + serial++, loop = new Map(scope);
                    loop.set(binding.text,{math:true,type:'AnimationEvent',id:item});
                    lines.push('for (const auto &' + item + ' : ' + events.id + ') {',
                        'if (!budget--) throw Retry{};',block(s.statement,loop,depth+1,false),'}');
                    continue;
                }
                const ref = dataRef(s.expression,scope), view = buffer(s.expression,scope);
                requireForm(ref || view, 'expected imported array or Int32Array in for...of');
                const loop = new Map(scope), n = serial++;
                const item = 'item'+n, source = 'range'+n, index = 'index'+n;
                loop.set(binding.text,ref ? {data:item} : item);
                if (list.flags & ts.NodeFlags.Const) immutable.add(binding.text);
                lines.push('{', 'const auto '+source+' = '+(ref || view)+';',
                    'for (unsigned '+index+' = 0; '+index+' < '+source+(ref ? '.length()' : '.size()')+'; ++'+index+') {',
                    'if (!budget--) throw Retry{};',
                    '[[maybe_unused]] '+(ref ? 'const DataRef ' : 'double ')+item+' = '+source+
                        (ref ? '.at(' : '.get(')+index+');',
                    block(s.statement,loop,depth+1,false), '}', '}');
            } else if (ts.isForStatement(s) && s.condition) {
                const loop = new Map(scope);
                lines.push('for (' + declaration(s.initializer, loop) + '; ' + condition(s.condition, loop)
                    + '; ' + increment(s.incrementor, loop) + ') {',
                    'if (!budget--) throw Retry{};', block(s.statement, loop, depth+1, false), '}');
            } else if (layout && ts.isIfStatement(s) && s.elseStatement) {
                const yes = new Map(), no = new Map();
                lines.push('if (' + condition(s.expression,scope) + ') {',
                    block(s.thenStatement,scope,depth+1,last,yes), '} else {',
                    block(s.elseStatement,scope,depth+1,last,no), '}');
                // A loop may execute zero times. Only exhaustive branches
                // establish a new definite assignment in the enclosing scope.
                for (const [key,binding] of scope)
                    if (binding.pending && !yes.get(key).pending && !no.get(key).pending)
                        scope.set(key,yes.get(key));
            } else if (ts.isIfStatement(s) && !s.elseStatement) {
                if (layout && ts.isThrowStatement(s.thenStatement)) {
                    const error = s.thenStatement.expression;
                    location = error;
                    if (ts.isCallExpression(error) && !error.questionDotToken && ts.isIdentifier(error.expression) &&
                        error.expression.text === 'Error' && !names.has('Error') && error.arguments.length === 1) {
                        const message = textValue(error.arguments[0],scope);
                        requireForm(message,'expected string error');
                        lines.push('if (' + condition(s.expression,scope) + ') throw std::runtime_error(std::string(' +
                            message + '));');
                        continue;
                    }
                    requireForm(ts.isNewExpression(error) && ts.isIdentifier(error.expression) &&
                        error.expression.text === 'Error' && !names.has('Error') &&
                        error.arguments?.length === 1 && ts.isStringLiteral(error.arguments[0]),
                        'expected guard throwing Error with a literal message');
                    lines.push('if (' + condition(s.expression,scope) + ') throw std::runtime_error(std::string(' +
                        stringView(error.arguments[0].text) + '));');
                } else lines.push('if (' + condition(s.expression, scope) + ') {',
                    block(s.thenStatement, scope, depth+1, last), '}');
            } else if (!layout && !depth && ts.isReturnStatement(s) && s.expression && s === body.statements.at(-1)) {
                lines.push('return ' + value(s.expression, scope) + ';');
            } else throw new Unsupported('unsupported statement');
        }
        for (const key of names) if (!inherited.has(key)) {
            names.delete(key);
            immutable.delete(key);
        }
        if (exitScope) for (const [key,binding] of scope) exitScope.set(key,binding);
        return lines.map(line => typeof line === 'string' ? line :
            (line.type ? '[[maybe_unused]] ' + line.type + ' ' + line.id + ';' : '')).join('\n');
    }
    if (helperName) {
        const args = [...arrays.keys()].map((name, i) => [name, 'a' + i]);
        const scope = new Map(args), lines = [];
        for (const stmt of fn.body.statements.slice(0,-1)) {
            location = stmt;
            if (ts.isVariableStatement(stmt) && (stmt.declarationList.flags & ts.NodeFlags.Const)) {
                for (const d of stmt.declarationList.declarations) {
                    location = d;
                    requireForm(d.initializer && ts.isIdentifier(d.name) && !moduleData.has(d.name.text),
                        'expected initialized scalar helper local');
                    declare(d.name);
                    const initial = value(d.initializer,scope), name = 'v' + serial++;
                    lines.push('[[maybe_unused]] const double ' + name + ' = finiteValue(' + initial + ');');
                    scope.set(d.name.text,name);
                }
            } else {
                requireForm(ts.isIfStatement(stmt) && !stmt.elseStatement && ts.isThrowStatement(stmt.thenStatement),
                    'expected scalar helper declaration or throw guard');
                const error = stmt.thenStatement.expression;
                requireForm(ts.isNewExpression(error) && ts.isIdentifier(error.expression) &&
                    ['RangeError','Error'].includes(error.expression.text) && !names.has(error.expression.text) &&
                    !moduleData.has(error.expression.text) && error.arguments?.length === 1 &&
                    ts.isStringLiteral(error.arguments[0]), 'expected literal helper error');
                const {line,character} = file.getLineAndCharacterOfPosition(error.expression.getStart(file));
                const message = assetPath ? error.expression.text + ': ' + error.arguments[0].text +
                    '\n    at ' + fn.name.text + ' (' + assetPath + ':' + (line+1) + ':' + (character+1) + ')' :
                    error.arguments[0].text;
                lines.push('if (' + condition(stmt.expression,scope) + ') throw ScriptError(std::string(' +
                    stringView(message) + '));');
            }
        }
        const statement = fn.body.statements.at(-1);
        requireForm(statement && ts.isReturnStatement(statement) && statement.expression,
            'expected final scalar return expression');
        lines.push('return finiteValue(' + value(statement.expression,scope) + ');');
        return '[[maybe_unused]] static double ' + helperName + '([[maybe_unused]] const Motion &motion, ' +
            args.map(([, id]) => '[[maybe_unused]] double ' + id).join(', ') +
            ') {\n' + lines.join('\n') + '\n}';
    }
    if (layout) {
        requireForm(arrays.size <= 1, 'expected zero parameters or a delta time parameter');
        const argument = id === 'viewMethod' ? {math:true,type:'RigidTransform',id:'pose'} : 'dt';
        const code = block(fn.body, new Map(arrays.size && !trigger ? [[fn.parameters[0].name.text,argument]] : []), 0);
        if (frame) return code;
        requireForm(!bareReturn || !wroteVelocity, 'cannot skip a body velocity write');
        layout.writesVelocity = wroteVelocity;
        return wroteVelocity ? code : code + '\nreturn {};';
    }
    if (id === 'motion') {
        requireForm(arrays.size === 2, 'expected fixedUpdate(body, dt)');
        const [body, dt] = arrays.keys();
        const scope = new Map([[dt, 'dt']]);
        const lines = [];
        const statements = fn.body.statements;
        for (const statement of statements.slice(0, -1)) {
            location = statement;
            requireForm(ts.isVariableStatement(statement), 'expected let before final velocity write');
            lines.push(declaration(statement.declarationList, scope) + ';');
        }
        const statement = statements.at(-1);
        location = statement || fn;
        requireForm(statement && ts.isExpressionStatement(statement), 'missing final velocity write');
        const fields = velocityFields(statement.expression, body);
        const xyz = ['x','y','z'].map(axis => value(fields.get(axis), scope));
        lines.push('return {' + xyz.join(', ') + '};');
        return lines.join('\n');
    }
    requireForm(bodyEndsWithReturn(fn.body), 'final return required');
    const code = block(fn.body, new Map(), 0);
    if (id === 'buffers') return code;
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
// Explicit prototype for a single data-only buffer kernel. Reuse the
// checked native buffer emitter, not the JS runtime or a second evaluator.
if (workerMode) {
    const fn = file.statements[0];
    location = fn || file;
    requireForm(Buffer.byteLength(text) <= 8192 && !file.parseDiagnostics.length &&
        file.statements.length === 1 && ts.isFunctionDeclaration(fn) && fn.body &&
        !fn.asteriskToken && fn.parameters.length === 1 &&
        fn.modifiers?.length === 1 && fn.modifiers[0].kind === K.ExportKeyword,
        'worker kernel needs one exported synchronous function with one Int32Array parameter');
    const body = compile(fn, true, 'buffers');
    fs.writeFileSync(output, `#include "scripting/NativeFixed.h"
namespace JudasFixed {
inline double workerKernel([[maybe_unused]] unsigned &budget, std::array<IntBuffer,1> args) {
${body}
}
}
`);
    process.exit(0);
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
// Standalone validation only: exercise the same restricted numeric body
// lowering used by native kernels, without the QuickJS bridge. This is not
// a project exporter or a second script backend.
if (wasmSmoke) {
    const [fn] = file.statements;
    location = fn || file;
    requireForm(!file.parseDiagnostics.length && file.statements.length === 1 &&
        ts.isFunctionDeclaration(fn) && fn.body && !fn.modifiers && fn.parameters.length === 2 &&
        /(?:^|\n)[ \t]*\/\/ @judas-native i32\s*$/.test(text.slice(fn.getFullStart(),fn.getStart(file))),
        'expected one annotated i32 function with two buffers');
    function hasLoop(node) {
        return ts.isForStatement(node) || ts.isForOfStatement(node) || ts.isForInStatement(node) ||
            ts.isWhileStatement(node) || ts.isDoStatement(node) || ts.forEachChild(node,hasLoop);
    }
    requireForm(!hasLoop(fn),'loop budget exceptions are outside the freestanding smoke profile');
    fs.writeFileSync(output,compile(fn,false,'buffers')+'\n');
    process.exit(0);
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
    return startWrite(statement.expression, param.name.text);
}
function startWrite(expression, binding) {
    const components = velocityFields(expression, binding);
    for (const [axis, expr] of components) {
        location = expr;
        const negative = ts.isPrefixUnaryExpression(expr) && expr.operator === K.MinusToken;
        const literal = negative ? expr.operand : expr;
        requireForm(ts.isNumericLiteral(literal) && !/^0\d/.test(literal.getText()),
            'expected literal velocity');
        const value = Math.fround(Number(literal.text));
        requireForm(Number.isFinite(value), 'velocity exceeds float range');
        components.set(axis, (negative ? '-' : '') + value.toExponential() + 'f');
    }

    return 'static void begin(Body &body) { body.setVelocity(' +
        ['x','y','z'].map(axis => components.get(axis)).join(', ') + '); }';
}
function velocityFields(assignment, body) {
    location = assignment;
    requireForm(ts.isBinaryExpression(assignment) && assignment.operatorToken.kind === K.EqualsToken &&
        ts.isPropertyAccessExpression(assignment.left) && !assignment.left.questionDotToken &&
        (typeof body === 'string' ? ts.isIdentifier(assignment.left.expression) &&
            assignment.left.expression.text === body : member(assignment.left.expression, body.entity)) &&
        assignment.left.name.text === 'velocity' && ts.isObjectLiteralExpression(assignment.right),
        'expected body.velocity = {x, y, z}');
    const components = new Map();
    for (const field of assignment.right.properties) {
        location = field;
        requireForm(ts.isPropertyAssignment(field) && ts.isIdentifier(field.name) &&
            ['x','y','z'].includes(field.name.text) && !components.has(field.name.text),
            'expected unique velocity components');
        components.set(field.name.text, field.initializer);
    }
    requireForm(components.size === 3, 'expected x, y and z');
    return components;
}
// Resolve only sibling modules with pure scalar exports. Source bytes are
// embedded for package validation, and CMake tracks the same files.
const dependencies = [];
function statePath(node) {
    const names = [];
    while (ts.isPropertyAccessExpression(node) && !node.questionDotToken) {
        if (member(node, 'state')) return names.join('.');
        names.unshift(node.name.text);
        node = node.expression;
    }
    return null;
}
function numberLiteral(node) {
    const neg = ts.isPrefixUnaryExpression(node) && node.operator === K.MinusToken;
    const literal = neg ? node.operand : node;
    requireForm(ts.isNumericLiteral(literal) && !/^0\d/.test(literal.getText()) &&
        Number.isFinite(Number(literal.text)), 'expected finite numeric literal');
    return (neg ? '-' : '') + Number(literal.text).toExponential();
}
function objectFields(node, shorthand = false) {
    requireForm(ts.isObjectLiteralExpression(node), 'expected object literal');
    const fields = new Map();
    for (const f of node.properties) {
        location = f;
        requireForm((ts.isPropertyAssignment(f) || (shorthand && ts.isShorthandPropertyAssignment(f) &&
            !f.objectAssignmentInitializer)) && ts.isIdentifier(f.name) &&
            /^[A-Za-z_][A-Za-z0-9_]*$/.test(f.name.text) && f.name.text !== '__proto__' &&
            !fields.has(f.name.text), 'expected unique named field');
        fields.set(f.name.text, f.initializer ?? f.name);
    }
    return fields;
}
function stateFields(node, layout, initial, prefix = '', depth = 0) {
    requireForm(depth < 4, 'native state nesting exceeds four levels');
    for (const [name, value] of objectFields(node)) {
        location = value;
        if (ts.isObjectLiteralExpression(value)) {
            stateFields(value, layout, initial, prefix + name + '.', depth + 1);
        } else {
            requireForm(initial.length < 16, 'native state exceeds 16 numeric fields');
            layout.fields.set(prefix + name, initial.length);
            if (layout.requests && !depth && value.kind === K.NullKeyword) {
                // Request IDs start at one. The only supported observations of
                // this nullable field are truthiness and status(null) => status(0).
                layout.requests.add(name);
                initial.push(0);
            } else if (layout.booleans && !depth && [K.TrueKeyword,K.FalseKeyword].includes(value.kind)) {
                layout.booleans.add(name);
                initial.push(value.kind === K.TrueKeyword ? 1 : 0);
            } else if (!depth && layout.schema && ts.isPropertyAccessExpression(value) && !value.questionDotToken &&
                    ts.isIdentifier(value.expression) && value.expression.text === 'properties') {
                const prop = layout.props.get(value.name.text);
                requireForm(prop, 'unknown constructor property ' + value.name.text);
                if (prop.boolean) layout.booleans.add(name);
                layout.initializers.push('state.set(' + initial.length + ',properties.get(' + prop.index + '));');
                initial.push(prop.value);
            } else initial.push(numberLiteral(value));
        }
    }
}
function readSchema(stmt, layout) {
    const list = stmt.declarationList;
    const dec = list.declarations[0];
    if (dec?.initializer && ts.isArrowFunction(dec.initializer)) {
        location = dec.initializer;
        throw new Unsupported('unsupported module-level arrow function ' + dec.name.getText());
    }
    requireForm(!layout.schema && stmt.modifiers?.length === 1 &&
        stmt.modifiers[0].kind === K.ExportKeyword && list.flags & ts.NodeFlags.Const &&
        list.declarations.length === 1 && dec.name.text === 'properties' && dec.initializer,
        'expected export const properties');
    layout.schema = true;
    for (const [name, field] of objectFields(dec.initializer)) {
        location = field;
        const spec = objectFields(field);
        const type = spec.get('type');
        requireForm(type && ts.isStringLiteral(type) && ['number','boolean'].includes(type.text) &&
            spec.has('default') && spec.size === 2 && layout.props.size < 16,
            'expected number or boolean property with a default (up to 16)');
        const initial = spec.get('default'), boolean = type.text === 'boolean';
        location = initial;
        if (boolean) requireForm([K.TrueKeyword,K.FalseKeyword].includes(initial.kind),
            'expected a boolean property default');
        layout.props.set(name, {index:layout.props.size, boolean,
            value:boolean ? Number(initial.kind === K.TrueKeyword) : numberLiteral(initial)});
    }
}
// String values and keys are encoded as bytes, never raw C++ tokens.
function stringView(text) {
    const data = Buffer.from(text);
    requireForm(data.toString() === text, 'invalid Unicode string');
    const escaped = [...data].map(b => '\\' + b.toString(8).padStart(3, '0')).join('');
    return 'std::string_view{"' + escaped + '", ' + data.length + '}';
}
function compileData(root, id) {
    const nodes = [null];
    function visit(expr, index, key, depth) {
        location = expr;
        requireForm(depth <= 32, 'data nesting exceeds 32 levels');
        let type, text = '{}', value = '0', children = [];
        if (ts.isArrayLiteralExpression(expr)) {
            type = 'Array';
            children = expr.elements.map(item => ['', item]);
        } else if (ts.isObjectLiteralExpression(expr)) {
            type = 'Record';
            const keys = new Set();
            for (const field of expr.properties) {
                location = field;
                requireForm(ts.isPropertyAssignment(field) && (ts.isIdentifier(field.name) ||
                    ts.isStringLiteral(field.name)), 'expected a literal record field');
                const name = field.name.text;
                requireForm(name !== '__proto__' && !keys.has(name), 'duplicate or reserved record field');
                keys.add(name);
                children.push([name, field.initializer]);
            }
        } else if (ts.isStringLiteral(expr)) {
            type = 'String';
            text = stringView(expr.text);
        } else if (expr.kind === K.TrueKeyword || expr.kind === K.FalseKeyword) {
            type = 'Boolean';
            value = expr.kind === K.TrueKeyword ? '1' : '0';
        } else if (expr.kind === K.NullKeyword) {
            type = 'Null';
        } else {
            type = 'Number';
            value = numberLiteral(expr);
        }
        const first = nodes.length;
        nodes.length += children.length;
        nodes[index] = `{DataKind::${type}, ${key ? stringView(key) : '{}'}, ${value}, ${text}, ${first}, ${children.length}}`;
        children.forEach(([name, child], i) => visit(child, first + i, name, depth + 1));
    }
    visit(root, 0, '', 0);
    return `static constexpr DataNode ${id}Nodes[] = {
${nodes.join(',\n')}
};
[[maybe_unused]] static constexpr DataRef ${id}{${id}Nodes};`;
}
function mathDeclarations(statements, output, local = false) {
    return lowerMath(ts, statements, output, (node, ok, reason) => {
        location = node;
        requireForm(ok, reason);
    }, numberLiteral, stringView, local);
}
function arrowStatement(stmt) {
    return ts.isVariableStatement(stmt) && stmt.declarationList.declarations.some(
        d => d.initializer && ts.isArrowFunction(d.initializer));
}
function compileHelpers(unit, helpers, assetPath = '') {
    const exports = new Map();
    location = unit;
    requireForm(!unit.parseDiagnostics.length, 'invalid imported module');
    if (unit.statements.some(arrowStatement) && unit.statements.every(
        stmt => ts.isVariableStatement(stmt) || ts.isFunctionDeclaration(stmt))) {
        const math = mathDeclarations(unit.statements, helpers);
        return new Map([...math].filter(([,target]) => target.exported));
    }
    function addData(name, expr) {
        const id = 'literal' + helpers.length;
        helpers.push(compileData(expr, id));
        const numeric = new Set();
        if (ts.isObjectLiteralExpression(expr)) {
            for (const field of expr.properties) {
                if (ts.isNumericLiteral(field.initializer) || ts.isPrefixUnaryExpression(field.initializer))
                    numeric.add(field.name.text);
            }
        }
        exports.set(name, {data: numeric.size ? id + '.bind(motion.shared)' : id, numeric});
    }
    for (const fn of unit.statements) {
        location = fn;
        if (ts.isExportAssignment(fn)) {
            requireForm(!fn.isExportEquals && !exports.has('default'), 'expected one default data export');
            addData('default',fn.expression);
            continue;
        }
        if (ts.isImportDeclaration(fn) && fn.moduleSpecifier.text === 'judas')
            throw new Unsupported('judas services in shared helper modules are unsupported: ' +
                fn.importClause?.getText(unit));
        if (ts.isVariableStatement(fn)) {
            const list = fn.declarationList;
            requireForm(fn.modifiers?.length === 1 && fn.modifiers[0].kind === K.ExportKeyword &&
                (list.flags & ts.NodeFlags.Const), 'expected exported const data');
            for (const dec of list.declarations) {
                location = dec;
                requireForm(ts.isIdentifier(dec.name) && !exports.has(dec.name.text) && dec.initializer,
                    'expected unique initialized data export');
                addData(dec.name.text, dec.initializer);
            }
            continue;
        }
        requireForm(ts.isFunctionDeclaration(fn) && fn.name && !exports.has(fn.name.text) &&
            fn.modifiers?.length === 1 && fn.modifiers[0].kind === K.ExportKeyword,
            'expected a scalar function or literal data export');
        const id = 'helper' + helpers.length;
        helpers.push(compile(fn, true, 'helper', null, id, exports, assetPath));
        exports.set(fn.name.text, {id, arity: fn.parameters.length});
    }
    return exports;
}

function readImport(stmt, layout) {
    const input = stmt.getSourceFile().fileName;
    const dependencies = layout.dependencies;
    const clause = stmt.importClause;
    const spec = stmt.moduleSpecifier;
    if (ts.isStringLiteral(spec) && spec.text === 'judas') {
        requireForm(clause && !clause.name && clause.namedBindings && ts.isNamedImports(clause.namedBindings)
            && clause.namedBindings.elements.length && !stmt.attributes, 'expected named judas services');
        for (const item of clause.namedBindings.elements) {
            location = item;
            const service = (item.propertyName || item.name).text;
            const local = item.name.text;
            requireForm(['input','world','signals','ui','scenes','saves','physics','session','entity','console'].includes(service), 'unsupported judas service ' + service);
            requireForm(local !== 'Math' && !layout.imports.has(local), 'duplicate service binding ' + local);
            layout.imports.set(local, {[service]: true});
        }
        return;
    }
    requireForm(ts.isStringLiteral(spec) && /^\.\/[A-Za-z0-9_-]+\.js$/.test(spec.text) &&
        clause && (clause.name || clause.namedBindings?.elements?.length) &&
        (!clause.namedBindings || ts.isNamedImports(clause.namedBindings)) &&
        !stmt.attributes, 'expected named or default import from a sibling .js file');
    const name = spec.text.slice(2);
    const dir = path.dirname(path.resolve(input));
    const filename = path.join(dir, name);
    requireForm(fs.existsSync(filename) && fs.realpathSync(filename) === path.join(fs.realpathSync(dir), name)
        && fs.statSync(filename).isFile() && fs.statSync(filename).size <= 131072,
        'missing or invalid sibling module ' + name);
    requireForm(!dependencies.some(d => d.name === name) && dependencies.length < 16 &&
        name !== path.basename(input), 'duplicate, cyclic or excessive imports');
    const shared = layout.project?.get(filename);
    if (shared?.cls) {
        const seen = new Set();
        const pending = [filename];
        while (pending.length) {
            const current = pending.pop();
            requireForm(current !== path.resolve(input), 'cyclic class module imports');
            if (seen.has(current)) continue;
            seen.add(current);
            const script = layout.project.get(current);
            if (!script?.cls) continue;
            for (const dep of script.unit.statements) {
                if (ts.isImportDeclaration(dep) && ts.isStringLiteral(dep.moduleSpecifier) &&
                    dep.moduleSpecifier.text.startsWith('./'))
                    pending.push(path.resolve(dir,dep.moduleSpecifier.text));
            }
        }
    }
    requireForm(!layout.project || shared?.exports, 'expected registered scalar helper ' + name);
    const source = shared ? shared.source : fs.readFileSync(filename, 'utf8');
    const unit = shared ? shared.unit : ts.createSourceFile(filename, source, ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
    const exports = shared ? shared.exports : compileHelpers(unit, layout.helpers);
    if (clause.name) {
        location = clause.name;
        const local = clause.name.text, target = exports.get('default');
        requireForm(target?.data && local !== 'Math' && !layout.imports.has(local),
            'missing or duplicate default data import ' + local);
        layout.imports.set(local, target);
    }
    for (const item of clause.namedBindings?.elements ?? []) {
        location = item;
        const local = item.name.text;
        const target = exports.get((item.propertyName || item.name).text);
        requireForm(target && local !== 'Math' && !layout.imports.has(local),
            'missing or duplicate imported function ' + local);
        layout.imports.set(local, target);
    }
    dependencies.push({name, filename, source, shared});
}
function bytes(value) {
    return '{' + [...Buffer.from(value)].join(',') + '}';
}

// Event callbacks accept a closed set of numeric expressions. Bind every
// identifier to an engine field or a generated name before emitting C++.
function eventBindings(method, allowed, layout) {
    location = method;
    const p = method.parameters[0];
    requireForm(method.parameters.length === 1 && !p.initializer && !p.dotDotDotToken &&
        ts.isObjectBindingPattern(p.name), 'expected one destructured event');
    const names = new Map();
    for (const item of p.name.elements) {
        location = item;
        const key = item.propertyName || item.name;
        requireForm(!item.initializer && !item.dotDotDotToken && ts.isIdentifier(item.name) &&
            ts.isIdentifier(key) && allowed.includes(key.text) && !names.has(item.name.text) &&
            !layout.imports.has(item.name.text), 'unsupported event binding');
        names.set(item.name.text, key.text);
    }
    return names;
}
function signalCall(call, layout, op, count) {
    location = call;
    const prop = call.expression;
    requireForm(ts.isCallExpression(call) && !call.questionDotToken && ts.isPropertyAccessExpression(prop) &&
        !prop.questionDotToken && ts.isIdentifier(prop.expression) &&
        layout.imports.get(prop.expression.text)?.signals && prop.name.text === op &&
        call.arguments.length === count && ts.isStringLiteral(call.arguments[0]) &&
        /^[a-zA-Z0-9_.-]{1,128}$/.test(call.arguments[0].text),
        'expected signals.' + op + ' with literal channel');
    return stringView(call.arguments[0].text);
}
function compileCollision(method, layout) {
    const fields = eventBindings(method, ['normalImpulse','normal','relativeVelocity','point'], layout);
    const locals = new Map();
    const lines = [];
    let checked = false;
    function binding(e) { return ts.isIdentifier(e) && fields.get(e.text); }
    function number(e) {
        location = e;
        if (ts.isNumericLiteral(e)) return numberLiteral(e);
        if (ts.isIdentifier(e) && locals.has(e.text)) return locals.get(e.text);
        if (binding(e) === 'normalImpulse' && checked) return 'event.normalImpulse';
        if (ts.isPropertyAccessExpression(e) && !e.questionDotToken &&
            ['normal','relativeVelocity','point'].includes(binding(e.expression)) &&
            ['x','y','z'].includes(e.name.text)) return 'event.' + binding(e.expression) + '.' + e.name.text;
        if (ts.isParenthesizedExpression(e)) return number(e.expression);
        if (ts.isPrefixUnaryExpression(e) && e.operator === K.MinusToken) return '(-' + number(e.operand) + ')';
        if (ts.isBinaryExpression(e) && [K.PlusToken,K.MinusToken,K.AsteriskToken].includes(e.operatorToken.kind))
            return '(' + number(e.left) + ' ' + e.operatorToken.getText() + ' ' + number(e.right) + ')';
        throw new Unsupported('expected numeric contact expression or prior null impulse guard');
    }
    function guard(e) {
        location = e;
        requireForm(ts.isBinaryExpression(e), 'expected collision comparison');
        if (e.operatorToken.kind === K.BarBarToken) return '(' + guard(e.left) + ' || ' + guard(e.right) + ')';
        if (e.operatorToken.kind === K.EqualsEqualsToken && binding(e.left) === 'normalImpulse' &&
            e.right.kind === K.NullKeyword) {
            checked = true;
            return '!event.available';
        }
        requireForm(e.operatorToken.kind === K.LessThanToken, 'unsupported collision comparison');
        return number(e.left) + ' < ' + number(e.right);
    }
    const body = method.body.statements;
    for (const s of body.slice(0,-1)) {
        location = s;
        if (ts.isIfStatement(s) && !s.elseStatement && ts.isReturnStatement(s.thenStatement) &&
            !s.thenStatement.expression) {
            lines.push('if (' + guard(s.expression) + ') return;');
        } else {
            requireForm(ts.isVariableStatement(s) && (s.declarationList.flags & ts.NodeFlags.Const) &&
                !s.modifiers && s.declarationList.declarations.length === 1, 'expected contact guard or const');
            const dec = s.declarationList.declarations[0];
            requireForm(ts.isIdentifier(dec.name) && dec.initializer && !fields.has(dec.name.text) &&
                !layout.imports.has(dec.name.text) && !locals.has(dec.name.text), 'invalid contact local');
            const id = 'value' + locals.size;
            lines.push('[[maybe_unused]] const double ' + id + ' = ' + number(dec.initializer) + ';');
            locals.set(dec.name.text, id);
        }
    }
    const last = body.at(-1);
    requireForm(last && ts.isExpressionStatement(last), 'expected final signals.emit');
    const call = last.expression;
    lines.push('out.name = ' + signalCall(call, layout, 'emit', 2) + ';');
    const payload = call.arguments[1];
    requireForm(ts.isObjectLiteralExpression(payload) && payload.properties.length <= 16,
        'expected signal payload with up to 16 fields');
    const keys = new Set();
    for (const item of payload.properties) {
        location = item;
        requireForm((ts.isShorthandPropertyAssignment(item) && !item.objectAssignmentInitializer ||
            ts.isPropertyAssignment(item)) && ts.isIdentifier(item.name) &&
            /^[a-zA-Z_]\w{0,63}$/.test(item.name.text) && item.name.text !== '__proto__' &&
            !keys.has(item.name.text), 'invalid signal payload field');
        keys.add(item.name.text);
        const e = item.initializer || item.name;
        const vector = ['normal','relativeVelocity','point'].includes(binding(e));
        lines.push('out.' + (vector ? 'vectors' : 'numbers') + '.emplace(' + stringView(item.name.text) +
            ', ' + (vector ? 'event.' + binding(e) : number(e)) + ');');
    }
    return `static void collide([[maybe_unused]] const Contact &event, Signal &out) {
    ${lines.join('\n    ')}
}
static const Program program = [] {
    Program p{};
    p.source = source;
    p.standalone = true;
    p.collision = collide;
    return p;
}();`;
}
function compileReceiver(method, layout) {
    const fields = eventBindings(method, ['senderId','payload'], layout);
    const lines = [];
    for (const s of method.body.statements) {
        location = s;
        const e = s.expression;
        requireForm(ts.isExpressionStatement(s) && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
            layout.fields.has(statePath(e.left)) && !layout.booleans.has(statePath(e.left)), 'expected onSignal assignment to numeric state');
        const r = e.right;
        let code;
        if (ts.isPropertyAccessExpression(r) && !r.questionDotToken && ts.isIdentifier(r.expression) &&
            fields.get(r.expression.text) === 'payload') code = 'signal.number(' + stringView(r.name.text) + ')';
        else if (ts.isCallExpression(r) && !r.questionDotToken && ts.isIdentifier(r.expression) &&
            r.expression.text === 'Number' && !layout.imports.has('Number') && !fields.has('Number') &&
            r.arguments.length === 1 && ts.isIdentifier(r.arguments[0]) &&
            fields.get(r.arguments[0].text) === 'senderId') code = 'double(sender)';
        else throw new Unsupported('expected numeric payload field or Number(senderId)');
        lines.push('state.set(' + layout.fields.get(statePath(e.left)) + ', ' + code + ');');
    }
    requireForm(lines.length, 'empty onSignal callback');
    return `static void receive(State &state, [[maybe_unused]] uint64_t sender, [[maybe_unused]] const Signal &signal) {
    ${lines.join('\n    ')}
}`;
}
// Resolve named exports before class bodies, independent of asset registry order.
// Only closed helpers can be shared. They cannot access a slot or its imports.
function classFunctions(file, output, local = false) {
    const pure = file.statements.filter(stmt => arrowStatement(stmt) ||
        ts.isFunctionDeclaration(stmt) || (ts.isVariableStatement(stmt) && !stmt.modifiers &&
            stmt.declarationList.declarations[0]?.initializer &&
            ts.isObjectLiteralExpression(stmt.declarationList.declarations[0].initializer)));
    // Parameter indexing identifies the buffer ABI. Matrix helpers index
    // their own scratch rows and stay in the vector compiler.
    function usesBuffer(fn) {
        if (!ts.isFunctionDeclaration(fn) || !fn.body) return false;
        const params = new Set(fn.parameters.map(p => p.name.text));
        function visit(node) {
            if (ts.isElementAccessExpression(node) && ts.isIdentifier(node.expression) &&
                params.has(node.expression.text)) return true;
            return ts.forEachChild(node, visit);
        }
        return !!visit(fn.body);
    }
    const buffers = pure.filter(usesBuffer);
    const bindings = mathDeclarations(pure.filter(s => !buffers.includes(s)), output, local);
    for (const fn of buffers) {
        location = fn;
        requireForm(fn.name && !bindings.has(fn.name.text) && (!fn.modifiers ||
            (fn.modifiers.length === 1 && fn.modifiers[0].kind === K.ExportKeyword)),
            'expected unique synchronous buffer function');
        const id = (local ? 'localBuffer' : 'buffer') + output.length;
        const arity = fn.parameters.length;
        const body = compile(fn, true, 'buffers');
        output.push('[[maybe_unused]] static double ' + id + '(unsigned &budget, std::array<IntBuffer,' +
            arity + '> args) {\n' + body + '\n}');
        bindings.set(fn.name.text, {id, arity, buffers:true, exported:!!fn.modifiers});
    }
    for (const stmt of file.statements) {
        // A derived class resolves and validates its property re-export separately.
        if (file.statements.some(s => ts.isClassDeclaration(s) && s.heritageClauses)) break;
        if (!ts.isExportDeclaration(stmt) || stmt.moduleSpecifier || !stmt.exportClause ||
            !ts.isNamedExports(stmt.exportClause) || stmt.isTypeOnly) continue;
        for (const item of stmt.exportClause.elements) {
            location = item;
            const target = bindings.get(item.name.text);
            requireForm(!item.propertyName && !item.isTypeOnly && target && !target.exported,
                'expected named export of a local helper');
            target.exported = true;
        }
        pure.push(stmt);
    }
    return {pure, bindings};
}

// The constructor is declarative. Resolve names to row offsets at compile
// time and bind entity to the owning slot, never to a source-supplied ID.
function compileClass(cls, project = null, derived = null) {
    if (cls.heritageClauses) {
        const child = resolveBase(ts,cls,project,(node,ok,message) => {
            location = node;
            requireForm(ok,message);
        });
        return compileClass(child.base.cls,project,child);
    }
    const file = cls.getSourceFile();
    const input = file.fileName;
    const text = file.text;
    const deps = project ? [] : dependencies;
    location = cls;
    requireForm(!file.parseDiagnostics.length &&
        Buffer.byteLength(text) <= 131072 && !cls.heritageClauses &&
        cls.modifiers?.length === 2 && cls.modifiers[0].kind === K.ExportKeyword &&
        cls.modifiers[1].kind === K.DefaultKeyword, 'expected one export default class');
    const layout = {dependencies: deps, project, fields: new Map(), props: new Map(), imports: new Map(), helpers: []};
    const functions = project ? project.get(path.resolve(input)).functions : classFunctions(file, layout.helpers, true);
    const {pure} = functions;
    for (const [name, target] of functions.bindings) layout.imports.set(name, target);
    for (const stmt of file.statements) {
        if (stmt === cls || pure.includes(stmt)) continue;
        location = stmt;
        if (ts.isImportDeclaration(stmt)) readImport(stmt, layout);
        else if (ts.isVariableStatement(stmt)) readSchema(stmt, layout);
        else throw new Unsupported('expected only properties, math helpers, named imports and one default class');
    }
    location = cls;
    requireForm(!cls.name || (!layout.imports.has(cls.name.text) && cls.name.text !== 'Math' &&
        !(layout.schema && cls.name.text === 'properties')), 'class shadows module binding');
    const methods = new Map();
    function accessesUI(n) {
        if (ts.isPropertyAccessExpression(n) && ts.isIdentifier(n.expression) &&
            layout.imports.get(n.expression.text)?.ui) return true;
        if (ts.isPropertyAccessExpression(n) && n.name.text === 'scriptState') return true;
        return ts.forEachChild(n,accessesUI);
    }
    const frameUI = cls.members.some(m => ts.isMethodDeclaration(m) && m.name.text === 'update' && accessesUI(m));
    const logs = cls.members.some(m => ts.isMethodDeclaration(m) && ['start','destroy'].includes(m.name.text) &&
        m.body?.statements.some(s => {
            const call = s.expression;
            return call && ts.isCallExpression(call) && ts.isPropertyAccessExpression(call.expression) &&
                ts.isIdentifier(call.expression.expression) && layout.imports.get(call.expression.expression.text)?.console;
        }));
    const withUI = logs || frameUI || cls.members.some(m => ts.isMethodDeclaration(m) && ts.isIdentifier(m.name) &&
        ['uiUpdate','onUI'].includes(m.name.text));
    const temporary = new Map();
    layout.temporary = node => ts.isPropertyAccessExpression(node) && !node.questionDotToken &&
        node.expression.kind === K.ThisKeyword && temporary.has(node.name.text) ? '@' + node.name.text : null;
    // Null is also used for UI documents. Only classify a field as an
    // entity handle when the class tests it for validity.
    const handles = new Set(), references = new Map();
    function findHandles(node) {
        if (ts.isPropertyAccessExpression(node) && node.name.text === 'valid' &&
            ts.isPropertyAccessExpression(node.expression) && member(node.expression,node.expression.name.text))
            handles.add(node.expression.name.text);
        ts.forEachChild(node,findHandles);
    }
    findHandles(cls);
    layout.reference = node => ts.isPropertyAccessExpression(node) && member(node,node.name.text) &&
        references.has(node.name.text) ? 'state.references[' + references.get(node.name.text) + ']' : null;
    function addReference(key) {
        requireForm(references.size < 4 && !methods.has(key) && !temporary.has(key) &&
            !['state','constructor','__proto__',layout.entity,layout.binding].includes(key),
            'invalid or excessive temporary entity reference');
        references.set(key,references.size);
    }
    layout.initializers = [];
    layout.views = new Map();
    layout.documents = new Map();
    layout.booleans = new Set();
    layout.requests = new Set();
    for (const method of cls.members) {
        location = method;
        const name = ts.isConstructorDeclaration(method) ? 'constructor' :
            ts.isMethodDeclaration(method) && ts.isIdentifier(method.name) && method.name.text;
        requireForm(name && !method.modifiers && !method.asteriskToken && method.body,
            'expected ordinary synchronous class method');
        requireForm(!methods.has(name), 'duplicate class member ' + name);
        requireForm(withUI ? !['onSignal','onCollisionEnter','onTriggerStay',
            'onTriggerExit','onCollisionStay','onCollisionExit','onFracture','onOriginShift'].includes(name) :
            ['constructor','start','fixedUpdate','update','presentationUpdate','destroy',
                'onCollisionEnter','onTriggerEnter','onSignal','restore'].includes(name), 'unsupported class member ' + name);
        methods.set(name, method);
    }
    if (methods.has('onCollisionEnter')) {
        requireForm(!derived && methods.size === 1 && !layout.schema && deps.length === 0,
            'collision-only class cannot declare properties, helpers or other callbacks');
        return compileCollision(methods.get('onCollisionEnter'), layout);
    }
    const ctor = methods.get('constructor');
    location = ctor || cls;
    const param = ctor?.parameters[0];
    const stateOnly = ctor && !ctor.parameters.length && !layout.schema;
    const bindings = stateOnly ? [] : layout.schema ? ['entity','properties'] : ['entity'];
    requireForm((stateOnly || (ctor?.parameters.length === 1 && !param.initializer && !param.dotDotDotToken &&
        ts.isObjectBindingPattern(param.name) && param.name.elements.length === bindings.length &&
        param.name.elements.map(e => e.getText(file)).sort().join() === bindings.join())),
        'expected constructor binding entity, declared properties and state');
    const initial = [];
    for (const statement of ctor.body.statements) {
        location = statement;
        const e = statement.expression;
        requireForm(ts.isExpressionStatement(statement) && ts.isBinaryExpression(e) &&
            e.operatorToken.kind === K.EqualsToken && ts.isPropertyAccessExpression(e.left) &&
            member(e.left, e.left.name.text), 'expected this field assignment');
        const key = e.left.name.text;
        requireForm(!['__proto__','constructor','start','restore','fixedUpdate'].includes(key),
            'reserved instance field');
        requireForm(!methods.has(key) && !temporary.has(key) && !references.has(key) && !layout.documents.has(key) && key !== layout.entity &&
            key !== layout.binding, 'duplicate or shadowed instance member');
        if (e.right.kind === K.NullKeyword && handles.has(key)) {
            addReference(key);
        } else if (withUI && key !== 'state' && e.right.kind === K.NullKeyword) {
            requireForm(layout.documents.size < 8, 'too many UI document fields');
            layout.documents.set(key,layout.documents.size);
        } else if (key === 'state') {
            requireForm(!layout.hasState, 'duplicate state initializer');
            layout.hasState = true;
            stateFields(e.right, layout, initial);
        } else if (ts.isNumericLiteral(e.right) || ts.isPrefixUnaryExpression(e.right) ||
                   [K.TrueKeyword,K.FalseKeyword].includes(e.right.kind)) {
            const flag = [K.TrueKeyword,K.FalseKeyword].includes(e.right.kind);
            temporary.set(key, flag ? Number(e.right.kind === K.TrueKeyword) : numberLiteral(e.right));
            // Saved fields grow from the front. Scratch values grow from the
            // back so later derived state cannot change their generated indices.
            layout.fields.set('@' + key,16-temporary.size);
            if (flag) layout.booleans.add('@' + key);
        } else {
            requireForm(ts.isIdentifier(e.right) && bindings.includes(e.right.text) &&
                layout.entity !== key && layout.binding !== key, 'expected unique constructor binding');
            const field = e.right.text === 'entity' ? 'entity' : 'binding';
            requireForm(!layout[field], 'duplicate constructor binding');
            layout[field] = key;
        }
    }
    requireForm((stateOnly || layout.entity) && layout.hasState && (!layout.schema || layout.binding) &&
        (withUI || methods.has('onTriggerEnter') || methods.has('fixedUpdate') || methods.has('update') || methods.has('presentationUpdate')),
        'missing entity, properties, state or update callback');
    requireForm(!layout.requests.size || (withUI && !methods.has('fixedUpdate') &&
        [...layout.imports.values()].some(item => item.saves === true)),
        'nullable state requires a UI save request');
    // Keep the two frame clocks out of UI helper expansion. A direct UI
    // access in update still selects the existing UIPhase::Frame path.
    const uiMethods = new Map(methods);
    uiMethods.delete('presentationUpdate');
    if (!frameUI) uiMethods.delete('update');
    const cleanup = methods.get('destroy');
    const cleanupCall = cleanup?.body.statements[0]?.expression;
    const destroy = cleanup && (!withUI || cleanupCall?.expression?.name?.text === 'clearView') ? cleanup : null;
    if (destroy) uiMethods.delete('destroy');
    requireForm(!layout.requests.size || (!methods.has('presentationUpdate') &&
        (!methods.has('update') || frameUI)), 'nullable requests require UI-only frame callbacks');
    for (const stmt of methods.get('start')?.body.statements ?? []) {
        const e = stmt.expression;
        if (e && ts.isBinaryExpression(e) && e.operatorToken.kind === K.EqualsToken &&
            e.right.kind === K.NullKeyword && ts.isPropertyAccessExpression(e.left) &&
            member(e.left,e.left.name.text) && handles.has(e.left.name.text) && !references.has(e.left.name.text)) {
            location = stmt;
            addReference(e.left.name.text);
        }
    }
    layout.standardMath = !usesCustomMath(file);
    // Pose helpers are shared between startup and the interpolated presentation callback.
    const viewCode = [];
    if (withUI) for (const [name,method] of uiMethods) {
        if (['constructor','start','restore','update','uiUpdate','onUI','destroy','fixedUpdate',
            'onTriggerEnter'].includes(name) || method.parameters.length !== 1) continue;
        const last = method.body.statements.at(-1);
        const call = last && ts.isExpressionStatement(last) && last.expression;
        if (!call || !ts.isCallExpression(call) || !ts.isPropertyAccessExpression(call.expression) ||
            call.expression.name.text !== 'setView' || !ts.isIdentifier(call.expression.expression) ||
            !layout.imports.get(call.expression.expression.text)?.world) continue;
        location = method;
        const body = compile(method,true,'viewMethod',layout);
        const symbol = 'view' + viewCode.length;
        layout.views.set(name,symbol);
        uiMethods.delete(name);
        viewCode.push('[[maybe_unused]] static void ' + symbol +
            '([[maybe_unused]] State &state, [[maybe_unused]] const State &properties, ' +
            '[[maybe_unused]] const Motion &motion, [[maybe_unused]] RigidTransform pose) {\n' +
            '    [[maybe_unused]] unsigned budget=65536;\n' + body + '\n}');
    }
    const uiCode = withUI ? lowerUI(ts, uiMethods, layout, stringView, (node, valid, message) => {
        location = node;
        requireForm(valid, message);
    }) : '';
    const start = !withUI && methods.get('start');
    if (destroy) {
        location = destroy;
        const statement = destroy.body.statements[0];
        const call = statement?.expression;
        requireForm(!destroy.parameters.length && destroy.body.statements.length === 1 &&
            ts.isExpressionStatement(statement) && ts.isCallExpression(call) && !call.questionDotToken &&
            !call.arguments.length && ts.isPropertyAccessExpression(call.expression) && !call.expression.questionDotToken &&
            call.expression.name.text === 'clearView' && ts.isIdentifier(call.expression.expression) &&
            layout.imports.get(call.expression.expression.text)?.world, 'expected destroy() with world.clearView()');
    }
    let begin = '', channel = '', receiver = '', restored = '{}';
    if (!withUI && methods.has('restore')) {
        const restore = methods.get('restore');
        location = restore;
        const first = restore.body.statements[0];
        requireForm(methods.has('onSignal') && !restore.parameters.length &&
            restore.body.statements.length === 1 && ts.isExpressionStatement(first),
            'restore supports only a signal subscription for onSignal');
        restored = signalCall(first.expression, layout, 'subscribe', 1);
    }
    if (methods.has('onSignal')) {
        const subscription = start?.body.statements[0];
        requireForm(subscription && ts.isExpressionStatement(subscription),
            'onSignal requires signals.subscribe at start');
        channel = signalCall(subscription.expression, layout, 'subscribe', 1);
        receiver = compileReceiver(methods.get('onSignal'), layout);
    }
    if (start) {
        location = start;
        const statement = start.body.statements.at(-1);
        requireForm(!start.parameters.length && start.body.statements.length === (receiver ? 2 : 1) &&
            ts.isExpressionStatement(statement), 'expected start() velocity assignment');
        begin = startWrite(statement.expression, layout);
    }
    location = methods.get('fixedUpdate');
    const step = location ? compile(location, true, 'class', layout) : 'return {};';
    const frameCallbacks = ['update','presentationUpdate','onTriggerEnter'].map(name => {
        if (!methods.has(name) || (frameUI && name === 'update')) return '';
        location = methods.get(name);
        const body = compile(location,true,name,layout);
        return 'static void ' + name + 'Frame([[maybe_unused]] State &state, [[maybe_unused]] State &properties, ' +
            '[[maybe_unused]] const Motion &motion, [[maybe_unused]] double dt) {\n' +
            '    [[maybe_unused]] unsigned budget=65536;\n' + body + '\n}';
    });
    let extension = '';
    if (derived) {
        location = derived.cls;
        requireForm(!withUI && methods.has('fixedUpdate') && !layout.writesVelocity &&
            !!layout.schema === !!derived.schema && !deps.length,
            'expected independent base fixedUpdate without velocity assignment and matching properties');
        deps.push({name:derived.spec.slice(2),shared:derived.base});
        const child = {...layout, imports:new Map(), fields:new Map(layout.fields),
            booleans:new Set(layout.booleans), derived:true};
        for (const stmt of derived.services) readImport(stmt,child);
        requireForm(!child.imports.has(derived.name) && !child.imports.has(derived.cls.name?.text),
            'derived import conflicts with class binding');
        for (const stmt of derived.ctor.body.statements.slice(1)) {
            location = stmt;
            const e = stmt.expression;
            const key = ts.isExpressionStatement(stmt) && ts.isBinaryExpression(e) &&
                e.operatorToken.kind === K.EqualsToken && statePath(e.left);
            requireForm(key && !key.includes('.') && key !== '__proto__' && initial.length < 16 &&
                ![...child.fields.keys()].some(k => k.split('.')[0] === key),'expected new numeric state field');
            child.fields.set(key,initial.length);
            initial.push(numberLiteral(e.right));
        }
        location = derived.step;
        extension = compile(derived.step,true,'derived',child);
        requireForm(!child.writesVelocity,'derived velocity assignment is unsupported');
        layout.readsVelocity ||= child.readsVelocity;
    }
    const stateNames = Array.from({length:16},()=>'{}');
    for (const [key,index] of layout.fields)
        if (!key.startsWith('@') && !layout.requests.has(key)) stateNames[index] = stringView(key);
    const savedWidth = Math.max(4, initial.length);
    location = ctor;
    requireForm(savedWidth + temporary.size <= 16, 'saved and temporary fields exceed 16 slots');
    if (temporary.size) {
        while (initial.length < 16-temporary.size) initial.push(0);
        initial.push(...[...temporary.values()].reverse());
    }
    const props = [...layout.props].map(([name, prop]) =>
        '{"' + name + '",' + prop.value + ',' + prop.boolean + '}');
    const imported = project ? [] : deps.map((d,i) => 'static constexpr unsigned char dep' + i +
        '[] = ' + bytes(d.source) + ';');
    const modules = deps.map((d,i) => d.shared ? '{"' + d.name + '", ' + d.shared.symbol + '}' :
        '{"' + d.name +
        '", {reinterpret_cast<const char*>(dep' + i + '), sizeof(dep' + i + ')}}');
    if (modules.length) {
        requireForm(/^[A-Za-z0-9_-]+\.js$/.test(path.basename(input)), 'unsupported entry filename');
        modules.unshift('{"' + path.basename(input) + '", source}');
    }
    return `${layout.helpers.join('\n')}
${imported.join('\n')}
${modules.length ? 'static const Module manifest[] = {' + modules.join(',') + '};' : ''}
${props.length ? 'static const Property schema[] = {' + props.join(',') + '};' : ''}
${begin}
${viewCode.join('\n')}
${uiCode}
${receiver}
${frameCallbacks.join('\n')}
static Vector update([[maybe_unused]] State &state, [[maybe_unused]] State &properties,
                     [[maybe_unused]] const Motion &motion,
                     [[maybe_unused]] double dt) {
    [[maybe_unused]] unsigned budget=65536;
${derived ? '([&]() -> Vector {\n' + step + '\n})();\n' + extension : step}
}
static const Program program{source, 0, nullptr, true, ${begin ? 'begin' : 'nullptr'},
                             nullptr, State{{${initial.join(',')}}}, update, ${savedWidth},
                             ${props.length ? 'schema' : 'nullptr'}, ${props.length},
                             ${modules.length ? 'manifest' : 'nullptr'}, ${modules.length}
                             ${receiver ? ', nullptr, ' + channel + ', receive, ' + restored : ', nullptr, {}, nullptr, {}'},
                             ${!!layout.writesVelocity}, ${!!layout.readsVelocity},
                             ${withUI ? 'runUI' : 'nullptr'}, ${!methods.has('fixedUpdate')},
                             ${methods.has('update') && !frameUI ? 'updateFrame' : 'nullptr'},
                             ${methods.has('presentationUpdate') ? 'presentationUpdateFrame' : 'nullptr'},
                             ${!!destroy}, ${methods.has('onTriggerEnter') ? 'onTriggerEnterFrame' : 'nullptr'}, ${frameUI},
                             {{${stateNames.join(',')}}},
                             ${layout.initializers.length ? '[](State &state,const State &properties){' +
                                layout.initializers.join('') + '}' : 'nullptr'}};`;
}
// Compile the complete registered script set. Identity comes from the
// exporter's AssetDatabase, not class names, directory order or filenames.
function compileProject(projectFile, exporter, checkCpp) {
    const root = path.dirname(fs.realpathSync(projectFile));
    const scripts = JSON.parse(execFileSync(exporter, ['--script-index', projectFile],
        {encoding: 'utf8', maxBuffer: 16 * 1024 * 1024}));
    const project = new Map();
    const helpers = [], sources = [], classes = [], assets = [];
    const report = [];
    function check(entry, action) {
        try {
            action();
            report.push({path: entry.relative, status: 'supported', kind: entry.cls ? 'class' : 'module'});
        } catch (e) {
            if (!coverage || !(e instanceof Unsupported)) throw e;
            report.push({path: entry.relative, status: 'blocked', diagnostic: e.message});
        }
    }
    for (const record of scripts) {
        const {id, path: relative} = record;
        const filename = path.resolve(root, relative);
        if (!/^[a-fA-F0-9]{32}$/.test(id) || !filename.startsWith(root + path.sep) ||
            fs.realpathSync(filename) !== filename || fs.statSync(filename).size > 131072 ||
            project.has(filename))
            throw Error(projectFile + ': invalid or oversized script asset ' + relative);
        const source = fs.readFileSync(filename, 'utf8');
        const unit = ts.createSourceFile(filename, source, ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
        location = unit;

        const cls = unit.statements.find(ts.isClassDeclaration);
        const symbol = 'script' + project.size;
        const entry = {id, relative, symbol, source, unit, cls};
        if (cls) {
            try {
                entry.functions = classFunctions(unit, helpers);
                entry.exports = new Map([...entry.functions.bindings].filter(([,target]) => target.exported));
            } catch (e) {
                if (!coverage || !(e instanceof Unsupported)) throw e;
                entry.failure = e;
            }
        } else check(entry, () => {
            requireForm(unit.statements.length, 'empty script');
            entry.exports = compileHelpers(unit, helpers, relative);
        });
        project.set(filename, entry);
        sources.push(`static constexpr unsigned char ${symbol}Bytes[] = ${bytes(source)};
static const std::string_view ${symbol}{reinterpret_cast<const char*>(${symbol}Bytes), sizeof(${symbol}Bytes)};
static constexpr unsigned char ${symbol}Path[] = ${bytes(relative)};`);
    }
    for (const entry of project.values()) {
        const {id, symbol, cls} = entry;
        const scope = 'entry' + classes.length;
        if (entry.failure) check(entry, () => { throw entry.failure; });
        else if (cls) check(entry, () => classes.push(`namespace ${scope} {
static const auto source = ${symbol};
${compileClass(cls, project)}
}`));
        assets.push(`{"${id}", {reinterpret_cast<const char*>(${symbol}Path), sizeof(${symbol}Path)}, ${symbol}, ${cls ? '&' + scope + '::program' : 'nullptr'}}`);
    }
    const definitions = `#include "scripting/NativeData.h"
namespace JudasFixed {
${sources.join('\n')}
${helpers.join('\n')}
${classes.join('\n')}`;
    if (coverage) {
        const supported = report.filter(r => r.status === 'supported').length;
        // A partial registry can contain references to missing classes. Only
        // type-check definitions here, never emit a runnable partial project.
        if (supported && checkCpp)
            execFileSync(process.env.CXX || 'c++', ['-std=c++17','-Isrc','-x','c++','-fsyntax-only','-'],
                {input: definitions + '\n}\n',stdio:['pipe','ignore','inherit']});
        return {project: projectFile, registered: scripts.length, supported,
            blocked: scripts.length - supported, modules: report};
    }
    if (!classes.length) throw Error(projectFile + ': no registered native script classes');
    console.log(`JudasJS project: ${classes.length} classes, ${helpers.length} shared exports, ${assets.length} assets`);
    return `${definitions}\nstatic const ScriptAsset scripts[] = {
${assets.join(',\n')}
};
struct Registration {
    Registration() {
        project = scripts;
        projectSize = sizeof(scripts) / sizeof(scripts[0]);
    }
};
static Registration registration;
}
`;
}

if (projectMode) {
    // Reuse the parser process, never the asset registry or generated definitions.
    const compileOne = (project, check) => compileProject(project, process.argv[5], check);
    const result = batch ? JSON.parse(fs.readFileSync(input,'utf8')).map(
        ({project, checkCpp}) => compileOne(project, checkCpp)) :
        compileOne(input, process.argv[6] === '--check-cpp');
    const code = coverage ? JSON.stringify(result,null,2) + '\n' : result;
    if (!fs.existsSync(output) || fs.readFileSync(output, 'utf8') !== code)
        fs.writeFileSync(output, code);
    process.exit(0);
}

const classModule = exclusive && file.statements.find(ts.isClassDeclaration);
let start = '', control = '';
if (exclusive && !classModule) {
    location = fixed[1] || file;
    requireForm(fixed.length === 1, 'expected exactly one @judas-fixed function');
    for (const fn of file.statements) {
        if (fn === fixed[0]) continue;
        location = fn;
        requireForm(ts.isFunctionDeclaration(fn) && fn.name && fn.name.text !== fixed[0].name?.text,
            'expected distinct start or fixedUpdate function');
        if (fn.name.text === 'start' && !start) start = compileStart(fn);
        else if (fn.name.text === 'fixedUpdate' && !control) {
            control = `static Vector steer([[maybe_unused]] const Motion &motion, [[maybe_unused]] double dt) {
${compile(fn, true, 'motion')}
}`;
        } else throw new Unsupported('unsupported or duplicate callback ' + fn.name.text);
    }
    location = fixed[0];
}
let standalone = '';
if (classModule) {
    standalone = compileClass(classModule);
} else if (fixed.length) {
    try {
        requireForm(fixed.length === 1 && !file.parseDiagnostics.length && Buffer.byteLength(text) <= 131072,
            'expected one fixed script in a small valid module');
        const fn = fixed[0];
        const body = BigInt(/body=(\d+)\s*$/.exec(text.slice(fn.getFullStart(), fn.getStart(file)))[1]);
        requireForm(body <= 0xffffffffffffffffn, 'invalid body ID');
        const code = compile(fn, true, 'fixed');
        standalone = `${start}
${control}
static double advance(std::array<Row, 2> &args) {
    [[maybe_unused]] unsigned budget=65536;
${code}
}
static const Program program{source, ${body}ULL, advance, ${exclusive}${start ? ', begin' : ', nullptr'}${control ? ', steer' : ''}};
`;
    } catch (error) {
        if (!(error instanceof Unsupported)) throw error;
        if (exclusive) throw error;
        console.warn('JudasJS kept on QuickJS: fixed', error.message);
    }
}
if (standalone) standalone = `#include "scripting/NativeData.h"
namespace JudasFixed {
static constexpr unsigned char moduleBytes[] = {${[...Buffer.from(text)].join(',')}};
static const std::string_view source{reinterpret_cast<const char*>(moduleBytes), sizeof(moduleBytes)};
${standalone}
struct Registration { Registration() { compiled = &program; } };
static Registration registration;
}
`;
const numeric = entries.length && process.argv[4] !== '--fixed-only' ? `#include "scripting/NativeI32Runtime.h"
namespace JudasNativeI32 {
${entries.join('\n')}
}
` : '';
fs.writeFileSync(output, standalone + numeric || '// No eligible native kernel.\n');

if (process.argv[4] === '--depfile') {
    const escape = s => s.replaceAll('$', '$$$$').replace(/([ #])/g, '\\$1');
    fs.writeFileSync(process.argv[5], escape(output) + ': ' +
        [input, ...dependencies.map(d => d.filename)].map(escape).join(' ') + '\n');
}
