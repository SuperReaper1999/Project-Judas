// Compile object-based JudasJS to ordinary C++ functions. Source is parsed
// only on the build host. The player receives a closed registry of functions.
import fs from 'node:fs';
import path from 'node:path';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {debugSites} from './native_debug.mjs';
import {controlFlow} from './native_statements.mjs';
import {linkProject} from './native_modules.mjs';
import {restoreWarnings} from './native_restore.mjs';
import {patterns} from './native_patterns.mjs';
import {numericBody,numericSpread} from './native_numeric.mjs';
import {suspendable,sourcePosition,resumeBlock,generatorFunction,asyncGeneratorFunction,loweredAsyncFunction} from './native_generators.mjs';
import {classMembers,optionalPrivate} from './native_classes.mjs';
import {declareHelpers,specialiseCall,specialiseBody} from './native_helpers.mjs';
import {regexLiteral} from './native_regex.mjs';
import {loadTypeScript} from './typescript_tooling.mjs';

const ts=loadTypeScript(), K=ts.SyntaxKind;
const root=fileURLToPath(new URL('../',import.meta.url));
const read=p=>fs.readFileSync(p,'utf8');
const inventory=JSON.parse(read(path.join(root,'docs/judasjs/api-inventory.json'))).symbols;
const api=new Set(inventory.map(x=>x.symbol));
const services=new Set(inventory.filter(x=>x.symbol.includes('.')).map(x=>x.symbol.split('.')[0]));
const callable=new Set(inventory.filter(x=>x.kinds.includes('class')||x.kinds.includes('function')).map(x=>x.symbol));
function knownMethod(service,key) {
    // The engine inventory lists declared members. The ordinary prototypes
    // still supply inherited methods such as world.hasOwnProperty and Entity.bind.
    return api.has(service+'.'+key) ||
        typeof Object.getOwnPropertyDescriptor(Object.prototype,key)?.value==='function' ||
        callable.has(service)&&typeof Object.getOwnPropertyDescriptor(Function.prototype,key)?.value==='function';
}
const lifecycle=new Set(['start','restore','update','fixedUpdate','uiUpdate','presentationUpdate','destroy',
    'onOriginShift','onUI','onCollisionEnter','onCollisionStay','onCollisionExit',
    'onTriggerEnter','onTriggerStay','onTriggerExit','onFracture','onSignal']);
const globals=new Set(['Promise','queueMicrotask','queueAsyncTask','DisposableStack','AsyncDisposableStack','AggregateError','SuppressedError','DOMException','Iterator','WeakMap','WeakSet','WeakRef','FinalizationRegistry','Proxy','RegExp','atob','btoa','escape','unescape','encodeURI','decodeURI','encodeURIComponent','decodeURIComponent','Symbol','parseInt','parseFloat','isFinite','isNaN','Math','String','Number','Boolean','Object','Array','JSON','Date','performance','Error','RangeError','ReferenceError',
    'SyntaxError','EvalError','URIError','InternalError','Function','Reflect',
    'TypeError','Int32Array','Set','Map','BigInt','console','Float64Array','Float32Array','Float16Array','BigInt64Array',
    'BigUint64Array','Uint8ClampedArray','Int8Array','Uint8Array','Int16Array','Uint16Array','Uint32Array','ArrayBuffer','SharedArrayBuffer','Atomics','DataView']);
const operators=new Map(Object.entries({'+':'Add','-':'Sub','*':'Mul','/':'Div','%':'Mod','**':'Pow','<':'Less',
    '<=':'Le','>':'Greater','>=':'Ge','===':'Strict','==':'Loose','!=':'Ne','!==':'StrictNe','>>>':'UShr',
    '<<':'Shl','>>':'Shr','^':'Xor','&':'BitAnd','|':'BitOr','instanceof':'Instance','in':'In'}));
const has=(s,k)=>s.modifiers?.some(m=>m.kind===k);
const ident=node=>ts.isIdentifier(node)||ts.isPrivateIdentifier(node);
const tag=s=>ts.isClassDeclaration(s)||ts.isFunctionDeclaration(s);
// Buffer.from replaces unmatched UTF-16 halves. Preserve them in source
// literals, which use the same lossless encoding as the compiled runtime.
function bytes(text) {
    if (!/[\ud800-\udfff]/u.test(text)) return Buffer.from(text);
    const out=[];
    for (const ch of text) {
        const code=ch.codePointAt(0);
        if (code>=0xd800&&code<=0xdfff) out.push(0xed,0x80|((code>>6)&63),0x80|(code&63));
        else out.push(...Buffer.from(ch));
    }
    return out;
}
const literal=text=>'"'+[...bytes(text)].map(b=>b>=32&&b<127&&![34,63,92].includes(b)?String.fromCharCode(b):
    '\\'+b.toString(8).padStart(3,'0')).join('')+'"';
const string=text=>text.includes('\0')?'std::string('+literal(text)+','+bytes(text).length+')':literal(text);
// Keep repeated literal evaluations, including embedded NULs, allocation
// free on a hit. The generated hash is a hint only. The world owns the bytes.
function val(text) {
    const data=bytes(text);
    let hash=2166136261;
    for (const b of data) hash=Math.imul(hash^b,16777619);
    return 'c.literal({'+literal(text)+','+data.length+'},'+(hash>>>0)+'u)';
}
function check(node,test,message) {
    if (test) return;
    const file=node.getSourceFile(), p=sourcePosition(file,node.getStart(file));
    throw Error(file.fileName+':'+(p.line+1)+':'+(p.character+1)+': native-only: '+message);
}
function unit(name,source) {
    const file=ts.createSourceFile(name,source,ts.ScriptTarget.Latest,true,ts.ScriptKind.JS);
    const diagnostic=file.parseDiagnostics.find(d=>!optionalPrivate(ts,d));
    if (diagnostic) {
        const p=file.getLineAndCharacterOfPosition(diagnostic.start);
        throw Error(name+':'+(p.line+1)+':'+(p.character+1)+': native-only: '+diagnostic.messageText);
    }
    return file;
}
function librarySource() {
    const catalogue=JSON.parse(read(path.join(root,'src/scripting/Modules.json')));
    return catalogue.libraries.map(({source})=>{
        const text=read(path.join(root,source)), match=text.match(/R"JS\(([\s\S]*?)\)JS"/);
        if (!match) throw Error('cannot read JudasJS library part '+source);
        return match[1];
    }).join('\n');
}
function bindingNames(pattern) {
    if (ts.isIdentifier(pattern)) return [pattern.text];
    return pattern.elements.flatMap(e=>ts.isOmittedExpression(e)?[]:bindingNames(e.name));
}
const preamble='#include "scripting/compiled/StandardLibrary.h"\n#include "scripting/compiled/Integers.h"\n#include <limits>\nnamespace JudasCompiled {\nusing V = Value;\n';
const params='([[maybe_unused]] Context &c, [[maybe_unused]] const V &parent, [[maybe_unused]] const V &self, [[maybe_unused]] const List &args)';
const generatedKey=s=>s.name?.text??'<default>';
function parameterCount(node) {
    const parameters=node?.parameters??[];
    const first=parameters.findIndex(p=>p.initializer||p.dotDotDotToken);
    return first<0?parameters.length:first;
}
function inferredName(node) {
    if (node.name?.text) return node.name.text;
    if (has(node,K.DefaultKeyword)||ts.isExportAssignment(node.parent)) return 'default';
    const owner=node.parent;
    if (ts.isVariableDeclaration(owner)||ts.isPropertyAssignment(owner)) return owner.name.text??'';
    if (ts.isBinaryExpression(owner)&&ts.isIdentifier(owner.left)&&owner.operatorToken.kind===K.EqualsToken)
        return owner.left.text;
    return '';
}
// Arrows inherit arguments and new.target from the enclosing function.
function usesLocal(node,predicate) {
    function visit(n) {
        if (ts.isClassLike(n)||ts.isFunctionLike(n)&&!ts.isArrowFunction(n)) return false;
        return predicate(n)||ts.forEachChild(n,visit);
    }
    return ts.forEachChild(node,visit);
}
function emitModule(record,prefix) {
    const parts=[],computed=new Map(),regexPrograms=new Set(),helperIds=new Map();
    let serial=0;
    const name=()=>prefix+'_'+serial++;
    // Functions refer to spans of the same embedded module bytes checked
    // by the loader. Map TypeScript's UTF-16 offsets to byte offsets once.
    const payload=prefix+'_source';
    // Eager initialisation is independent of reflection. Public judas
    // wrappers are authored classes and methods too. Only the private
    // implementation of built-in algorithms uses the native-code form.
    const offsets=record.intrinsic?null:new Uint32Array(record.source.length+1);
    if (offsets) {
        let index=0, byte=0;
        for (const ch of record.source) {
            byte+=Buffer.byteLength(ch);
            index+=ch.length;
            offsets[index]=byte;
        }
        parts.push('static constexpr char '+payload+'[]='+literal(record.source)+';');
    }
    function definition(node) {
        const file=node.getSourceFile();
        if (!offsets||file!==record.unit) return null;
        let start=node.getStart(),pos=start;
        if (ts.isClassLike(node)) {
            start=node.getChildren().find(t=>t.kind===K.ClassKeyword).getStart();
            pos=node.members.find(ts.isConstructorDeclaration)?.getStart()??node.end-1;
        } else if (ts.isFunctionDeclaration(node)||ts.isFunctionExpression(node)) {
            start=pos=node.getChildren().find(t=>t.kind===K.FunctionKeyword).getStart();
        } else if (node.name) {
            pos=node.name.getStart();
            if (has(node,K.StaticKeyword))
                start=node.getChildren().find(t=>t.kind!==K.SyntaxList&&t.kind!==K.StaticKeyword).getStart();
        }
        const loc=sourcePosition(file,pos);
        const key=name();
        parts.push('static constexpr FunctionSource '+key+'{std::string_view('+payload+'+'+
            offsets[start]+','+(offsets[node.end]-offsets[start])+'),'+literal(record.path)+','+
            (loc.line+1)+','+(loc.character+1)+'};');
        return key;
    }
    function fn(node,outer=null,opts={}) {
        const asynchronous=has(node,K.AsyncKeyword);
        const suspends=asynchronous||!!node.asteriskToken;
        if (asynchronous) {
            if (ts.isMethodDeclaration(node)&&has(node.parent,K.DefaultKeyword)&&!has(node,K.StaticKeyword))
                check(node,!lifecycle.has(node.name.text),'asynchronous gameplay callbacks are unsupported');
        }
        if (suspends&&!opts.validateGenerator) {
            // The host transform lowers const/let to function-scoped vars.
            // Check the original bindings and branches before it can obscure
            // invalid writes or diagnostics on either side of a yield.
            const size=parts.length, saved=serial;
            fn(node,outer,{...opts,validateGenerator:true});
            parts.length=size;
            serial=saved;
        }
        const id=helperIds.get(node)?.code??name(), top=ts.isSourceFile(node), arrow=ts.isArrowFunction(node);
        check(node,top||opts.initialize||node.body,'missing function body');
        let depth=(outer?.depth??-1)+1;
        check(node,depth<=32,'function nesting limit');
        const local=new Map(outer?.vars), own=new Set();
        const temps=[];
        let count=0, hasFinally=false;
        const env={depth,vars:local,home:arrow?outer?.home:opts.home};
        function temp(type='V') {
            const key=name();
            temps.push('[[maybe_unused]] '+type+' '+key+'{};');
            return key;
        }
        function scoped(body) {
            const saved=new Map(local), previous=new Set(own);
            own.clear();
            const out=body();
            local.clear(); own.clear();
            for (const [k,v] of saved) local.set(k,v);
            for (const k of previous) own.add(k);
            return out;
        }
        function declare(n,key,constant=false,expr='',service='',lexical=false) {
            check(n,!own.has(key),'duplicate binding '+key);
            own.add(key);
            local.set(key,{depth,index:count++,constant,expr,service,lexical});
        }
        function lookup(n,key=n.text,write=false,initialize=false) {
            const binding=local.get(key);
            if (binding) {
                check(n,!write||!binding.constant,'assignment to constant '+key);
                // Keep the ordinary environment whenever a local cell can
                // change, has special binding semantics or is very far away.
                const capture=opts.capture;
                if (capture&&binding.depth===outer.depth) {
                    if (!binding.constant||!binding.lexical||binding.expr||binding.index>=24||
                        key.startsWith('<')||key.startsWith('#')) capture.shared=true;
                    else capture.slots.add(binding.index);
                }
                const slot='slot(frame,'+(depth-binding.depth)+','+binding.index+')';
                const value=typeof binding.expr==='function'?binding.expr(slot):binding.expr||slot;
                return binding.lexical&&!initialize?'initialized('+value+','+string(key)+')':value;
            }
            check(n,!write,'assignment to unbound name '+key);
            if (key==='undefined') return 'V{}';
            if (key==='NaN') return 'V(std::numeric_limits<double>::quiet_NaN())';
            if (key==='Infinity') return 'V(std::numeric_limits<double>::infinity())';
            check(n,key!=='eval','eval is unsupported in native scripts; use a statically imported function');
            if (key==='Function')
                check(n,ts.isPropertyAccessExpression(n.parent)&&n.parent.name.text==='prototype',
                    'dynamic code generation is unsupported; replace Function with a declared function');
            if (key==='globalThis') {
                let base=n;
                while (ts.isParenthesizedExpression(base.parent)) base=base.parent;
                const member=base.parent;
                let property;
                if (ts.isPropertyAccessExpression(member)&&member.expression===base) property=member.name.text;
                if (ts.isElementAccessExpression(member)&&member.expression===base&&
                    ts.isStringLiteralLike(member.argumentExpression)) property=member.argumentExpression.text;
                if (property==='__judas') {
                    check(n,privateBindings.has(record),'private engine global');
                    return 'c.standard';
                }
                check(n,property!=='eval'&&property!=='Function','dynamic code generation is unsupported');
                return 'c.readNamed(c.global,"globalThis",'+n.getStart()+')';
            }
            if (record.intrinsic&&key==='__constructible') return 'c.builtin("internal.constructible")';
            if (record.intrinsic&&key==='__promiseState') return 'c.builtin("internal.promiseState")';
            check(n,globals.has(key),'unknown binding '+key);
            return 'c.readNamed(c.global,'+string(key)+','+n.getStart()+')';
        }
        function property(n) {
            if (computed.has(n)) return lookup(n,computed.get(n))+'.text()';
            if (ts.isPrivateIdentifier(n)) return lookup(n)+'.text()';
            if (ts.isComputedPropertyName(n)) return 'c.keyOf('+expr(n.expression)+')';
            check(n,ident(n)||ts.isStringLiteral(n)||ts.isNumericLiteral(n),'unsupported property key');
            return string(n.text);
        }
        function ref(n,writing=false) {
            if (superAccess(n)) {
                check(n,writing,'cannot delete a super property');
                return superRef(n);
            }
            check(n,ts.isElementAccessExpression(n)||ts.isPropertyAccessExpression(n),'expected property reference');
            if (ts.isPropertyAccessExpression(n)&&ts.isPrivateIdentifier(n.name))
                return 'Ref{'+expr(n.expression)+','+lookup(n.name)+'}';
            if (writing&&namedAccess(n))
                return 'NamedRef{'+expr(n.expression)+','+string(n.name.text)+','+n.name.getStart()+'}';
            let key=ts.isElementAccessExpression(n)?expr(n.argumentExpression):val(n.name.text);
            // Resolve an object key once before the RHS. A read-modify-write
            // must use the same primitive for both halves of the operation.
            if (writing&&ts.isElementAccessExpression(n)) key='c.primitive('+key+',Hint::String)';
            if (ts.isOptionalChain(n)) {
                // Do not evaluate a computed key after a short circuit.
                const base=temp(), skip=n.questionDotToken?'.empty()':'.type==Tag::Optional';
                return '('+base+'='+expr(n.expression)+','+base+skip+
                    '?Ref{optional,V{}}:Ref{'+base+','+key+'})';
            }
            return 'Ref{'+expr(n.expression)+','+key+'}';
        }
        function readProperty(n,call=false) {
            if (ts.isPropertyAccessExpression(n)&&ts.isIdentifier(n.expression)) {
                const service=local.get(n.expression.text)?.service;
                // A service is an ordinary object. Projects can attach data to it.
                // Diagnose an unknown required API call where its receiver is known.
                if (service && ts.isCallExpression(n.parent) && n.parent.expression===n &&
                    !n.parent.questionDotToken && services.has(service))
                    check(n,knownMethod(service,n.name.text),'unknown engine member '+service+'.'+n.name.text);
            }
            const safe=!!n.questionDotToken;
            if (ts.isPropertyAccessExpression(n)&&!ts.isPrivateIdentifier(n.name)) {
                return (call?'c.namedMember(':'c.readNamed(')+expr(n.expression)+','+
                    string(n.name.text)+','+n.name.getStart()+','+safe+')';
            }
            if (!call&&!record.debug&&!record.eager&&ts.isElementAccessExpression(n))
                return 'readElement(c,'+ref(n)+','+safe+')';
            return (call?'c.member(':'c.get(')+ref(n)+','+safe+')';
        }
        function argsFor(elements,borrow=false) {
            const item=e=>ts.isOmittedExpression(e)?'hole':'canonical('+expr(e)+')';
            if (!elements.some(ts.isSpreadElement)) return (borrow?'':'List')+'{'+elements.map(item).join(',')+'}';
            const list=temp('List');
            return '('+list+'.clear(),'+elements.map(e=>ts.isSpreadElement(e)?
                'c.append('+list+','+expr(e.expression)+')':list+'.push_back('+item(e)+')').join(',')+
                ',std::move('+list+'))';
        }
        // The player keeps static source locations for active frames.
        // Construct the text of a stack only when an error actually occurs.
        const label=top?'<module>':ts.isConstructorDeclaration(node)?node.parent.name?.text||'<constructor>':
            node.name?.text||(ts.isVariableDeclaration(node.parent)&&node.parent.name.text)||'<anonymous>';
        const debug=record.debug?debugSites({node,label,record,payload,local,depth:()=>depth,name,parts,literal}):null;
        const probe=n=>debug?debug.point(n,ts.isDebuggerStatement(n))+';\n':'';
        const instrument=body=>debug?debug.frame(body):body;
        const callSite=(n,site)=>debug?'('+debug.point(n)+','+site+')':site;
        function location(pos,file=node.getSourceFile()) {
            const loc=sourcePosition(file,pos);
            return literal('    at '+label+' ('+record.path+':'+(loc.line+1)+':'+(loc.character+1)+')\n');
        }
        function functionValue(n,options={},savedKey=null) {
            const kind=asyncGeneratorFunction(n)||has(n,K.AsyncKeyword)&&n.asteriskToken?'AsyncGenerator':
                has(n,K.AsyncKeyword)||loweredAsyncFunction(n)?'Async':generatorFunction(n)?'Generator':
                ts.isFunctionExpression(n)||ts.isFunctionDeclaration(n)?'Normal':'Method';
            const prefix=ts.isGetAccessor(n)?'get ':ts.isSetAccessor(n)?'set ':'';
            const member=n.name&&ts.isComputedPropertyName(n.name);
            const display=member?string(prefix)+'+computedName(c,'+(savedKey??property(n.name))+')':
                string(prefix+inferredName(n));
            const metadata=definition(n);
            let scope='frame', outerEnv=env;
            if (options.literalHome&&usesLocal(n,m=>m.kind===K.SuperKeyword)) {
                // Each evaluation of an object literal has its own home, even
                // when an extracted method outlives the surrounding loop.
                const vars=new Map(local);
                vars.set('<home>',{depth:depth+1,index:0,constant:true});
                outerEnv={depth:depth+1,vars};
                scope='c.methodScope(frame,'+options.literalHome+')';
                options={home:{key:'<home>'}};
            }
            // A local arrow saved in the same frame it closes over can
            // create a cycle on every loop iteration. Leaf arrows that only
            // read constants in this frame can carry those bindings directly.
            // Keep debugger frames and generated suspension scopes intact.
            const entry=n.parent;
            let capture;
            if (!top&&!record.debug&&!record.eager&&!has(n,K.AsyncKeyword)&&ts.isArrowFunction(n)&&entry&&
                ts.isVariableDeclaration(entry)&&entry.initializer===n&&ts.isIdentifier(entry.name)&&
                ts.isVariableDeclarationList(entry.parent)&&(entry.parent.flags&ts.NodeFlags.Const)&&
                n.getSourceFile()===record.unit&&!ts.forEachChild(n,captures)) {
                capture={slots:new Set(),shared:false};
                options={...options,capture};
            }
            const code=fn(n,outerEnv,options);
            let build='c.function('+code+','+scope+','+display+','+parameterCount(n)+',Flavor::'+kind+')';
            if (capture&&!capture.shared)
                build='captureConstants('+build+',{'+[...capture.slots].join(',')+'})';
            return metadata?'withSource('+build+','+metadata+')':build;
        }
        const derived=ts.isConstructorDeclaration(node)&&!!opts.base;
        const receiver=()=>lookup(node,'<this>',false,true);
        const finish=value=>derived?'c.finishDerived({'+value+','+receiver()+'})':value;
        const superAccess=n=>(ts.isPropertyAccessExpression(n)||ts.isElementAccessExpression(n))&&
            n.expression.kind===K.SuperKeyword;
        function superRef(n) {
            check(n,env.home,'unexpected super');
            check(n,!n.name||!ts.isPrivateIdentifier(n.name),'invalid private super access');
            const key=n.name?string(n.name.text):'c.keyOf('+expr(n.argumentExpression)+')';
            let home=lookup(n,env.home.key);
            if (env.home.instance) home='c.get({'+home+',V("prototype")})';
            return 'SuperRef{'+lookup(n,'<this>')+','+key+',c.prototypeOf('+home+')}';
        }
        const superMember=n=>superRef(n)+'.member(c)';
        const namedAccess=n=>ts.isPropertyAccessExpression(n)&&!ts.isPrivateIdentifier(n.name)&&!superAccess(n);
        const referenceType=n=>superAccess(n)?'SuperRef':namedAccess(n)?'NamedRef':'Ref';
        const store=(n,handle,value)=>superAccess(n)||namedAccess(n)?
            handle+'.write(c,'+value+')':'c.put({'+handle+','+value+'})';
        // A rest array used only to forward the original arguments need
        // not exist if neither lookup nor spreading can run authored code.
        // Keep the complete body for short calls, getters, proxies, custom
        // iterators and Play's inspectable local bindings.
        function forwardRest() {
            if (record.debug||suspends||!node.body||ts.isConstructorDeclaration(node)) return '';
            const params=node.parameters;
            if (params.some(p=>!ts.isIdentifier(p.name)||p.initializer)) return '';
            const count=params.length-1, rest=params[count].name.text;
            const items=ts.isBlock(node.body)?node.body.statements:null;
            if (items&&(items.length!==1||!ts.isReturnStatement(items[0]))) return '';
            const call=items?items[0].expression:node.body;
            if (!call||!ts.isCallExpression(call)||ts.isOptionalChain(call)||call.arguments.length!==params.length) return '';
            for (let i=0;i<=count;i++) {
                let arg=call.arguments[i];
                if (i===count) {
                    if (!ts.isSpreadElement(arg)) return '';
                    arg=arg.expression;
                }
                if (!ts.isIdentifier(arg)||arg.text!==params[i].name.text) return '';
            }
            const e=call.expression, simple=n=>ts.isIdentifier(n)&&n.text!==rest&&local.has(n.text)&&!local.get(n.text).expr;
            const site=location(call.arguments.pos,call.getSourceFile());
            let dispatch;
            if (simple(e)) {
                dispatch='const auto &fn='+lookup(e)+';\nif (callable(fn)) { c.at('+site+');return c.invoke(fn,{},args); }';
            } else if (ts.isPropertyAccessExpression(e)&&ts.isIdentifier(e.name)&&!ts.isOptionalChain(e)&&
                (simple(e.expression)||e.expression.kind===K.ThisKeyword||
                // Only the engine dispatcher has a fixed global receiver.
                // An authored globalThis getter must run once even on a miss.
                (e.name.text==='__judas'&&ts.isIdentifier(e.expression)&&e.expression.text==='globalThis'&&
                 !local.has('globalThis')))) {
                dispatch='const auto &owner='+expr(e.expression)+';\n'+
                    'if (owner.kind(Kind::Plain)) {\nconst auto *p=owner.ptr->own('+string(e.name.text)+');\n'+
                    'if (p&&!p->accessor&&callable(p->value)) { c.at('+site+');return c.invoke(p->value,owner,args); }\n}';
            } else return '';
            return 'if (c.canForward(args,'+count+')) {\n'+dispatch+'\n}\n';
        }
        function ungroup(n) {
            while (ts.isParenthesizedExpression(n)) n=n.expression;
            return n;
        }
        // Parentheses preserve the receiver of a reference. They do end
        // optional chaining: (null?.m)() must still evaluate args and throw.
        function callTarget(raw) {
            const e=ungroup(raw);
            if (superAccess(e)) return superMember(e);
            if (!ts.isPropertyAccessExpression(e)&&!ts.isElementAccessExpression(e))
                return 'Target{'+expr(raw)+',V{}}';
            const target=readProperty(e,true);
            if (e===raw||!ts.isOptionalChain(e)) return target;
            const t=temp('Target');
            return '('+t+'='+target+','+t+'.fn.type==Tag::Optional?Target{}:'+t+')';
        }
        let expanding=false;
        function invoke(n,construct) {
            const site=location(construct?n.expression.getStart():n.arguments.pos,n.getSourceFile());
            if (!construct&&!expanding&&!record.debug&&!record.eager) {
                const fast=specialiseCall(ts,n,env,site);
                if (fast) {
                    expanding=true;
                    const slow=invoke(n,false);
                    expanding=false;
                    return '([&]()->V {\n'+fast+'return '+slow+';\n}())';
                }
            }
            const e=n.expression;
            const numeric=!construct&&!ts.isOptionalChain(n)&&ts.isPropertyAccessExpression(e)&&
                ts.isIdentifier(e.expression)&&e.expression.text==='Math'&&!local.has('Math')&&
                n.arguments.length<=8&&!n.arguments.some(ts.isSpreadElement);
            const actual=argsFor(n.arguments??[],numeric)+','+callSite(n,site);
            if (e.kind===K.SuperKeyword) {
                check(n,derived,'super() requires a derived constructor');
                const value=receiver(), base=lookup(n,opts.base);
                const init=opts.initializeAfterSuper?opts.initializeAfterSuper+'(c,parent,'+value+',{}),':'';
                return '(c.initializeSuper('+value+',{{'+base+',self},'+actual+'}),'+init+value+')';
            }
            const target=callTarget(e);
            if (ts.isOptionalChain(n)) {
                const t=temp('Target');
                return '('+t+'='+target+','+t+'.fn.'+(n.questionDotToken?'empty()':'type==Tag::Optional')+
                    '?optional:c.call({'+t+','+actual+'}))';
            }
            if (numeric) return 'c.mathCall({'+target+','+actual+'})';
            const call='c.'+(construct?'create':'call')+'({'+target+','+actual+'})';
            if (!construct&&!record.debug&&!record.eager)
                return numericSpread(ts,n,env,depth,site,call);
            return call;
        }
        function binary(n) {
            const op=n.operatorToken.getText();
            if (!record.debug&&!record.eager&&(op==='==='||op==='!==')&&ts.isStringLiteralLike(n.right)) {
                const text=n.right.text;
                return 'testString('+expr(n.left)+',{'+literal(text)+','+bytes(text).length+'},'+(op==='===')+')';
            }
            const right=expr(n.right);
            const operation=(op,l,r)=>{
                if (['&&','||','??'].includes(op)) {
                    const left=temp();
                    return '('+left+'='+l+','+left+(op==='??'?'.empty()':'.truth()')+'?'+
                        (op==='||'?left+':'+r:r+':'+left)+')';
                }
                check(n,operators.has(op),'unsupported operator '+op);
                const code=operators.get(op), pair='{'+l+','+r+'}';
                if (!record.debug&&!record.eager&&['+','-','*','/','<','<=','>','>=','===','==','!==','!='].includes(op))
                    return 'numberPair<Op::'+code+'>(c,'+pair+')';
                return 'c.binary(Op::'+code+','+pair+')';
            };
            if (ts.isAssignmentOperator(n.operatorToken.kind)) {
                const left=ungroup(n.left);
                if ((ts.isArrayLiteralExpression(left)||ts.isObjectLiteralExpression(left))&&op==='=')
                    return assign(left,right,false);
                check(n,!left.questionDotToken,'invalid optional assignment');
                const direct=ts.isIdentifier(left);
                const handle=direct?'':temp(referenceType(left));
                const slot=direct?lookup(left,left.text,true):superAccess(left)?
                    handle+'.member(c).fn':namedAccess(left)?handle+'.read(c)':'c.get('+handle+')';
                let value=right;
                if (op!=='='&&!['??=','||=','&&='].includes(op)) value=operation(op.slice(0,-1),slot,right);
                let write=direct?'('+slot+'=canonical('+value+'))':store(left,handle,value);
                if (['??=','||=','&&='].includes(op)) write=operation(op.slice(0,-1),slot,write);
                return direct?write:'('+handle+'='+ref(left,true)+','+write+')';
            }
            if (op===',') return '((void)('+expr(n.left)+'),'+right+')';
            return operation(op,expr(n.left),right);
        }
        function expr(n) {
            check(n,!!n,'expected expression');
            if (ts.isAwaitExpression(n))
                check(n,asynchronous&&opts.validateGenerator,top?
                    'top-level await is unsupported; move await into an async helper':
                    'await requires an async function');
            if (n.kind===K.ImportKeyword)
                check(n,false,'dynamic import() is unsupported; use a static import at module scope');
            if (ts.isMetaProperty(n)&&n.keywordToken===K.ImportKeyword)
                check(n,false,'import.meta is unsupported in native scripts; use project-relative asset paths');
            if ((ts.isYieldExpression(n)||ts.isAwaitExpression(n))&&opts.validateGenerator)
                return n.expression?expr(n.expression):'V{}';
            if (ts.isBigIntLiteral(n)) {
                const v=BigInt(n.text.slice(0,-1));
                check(n,v.toString(2).length<=4096,'BigInt literal exceeds 4096 bits');
                return 'bigint('+string(v.toString())+')';
            }
            if (ts.isNumericLiteral(n)) {
                const v=Number(n.text);
                check(n,Number.isFinite(v),'invalid numeric literal');
                return 'V(double('+String(v)+(Number.isInteger(v)&&!String(v).includes('e')?'.0':'')+'))';
            }
            if (ts.isStringLiteralLike(n)) return val(n.text);
            if (ts.isTaggedTemplateExpression(n)) {
                const tag=n.tag,site=string(record.path+':'+name());
                const target=callTarget(tag);
                const template=n.template, spans=template.templateSpans??[];
                const parts=[template.head??template,...spans.map(s=>s.literal)];
                const cooked=parts.map(p=>(p.templateFlags&ts.TokenFlags.ContainsInvalidEscape)?'V{}':val(p.text));
                const raw=parts.map(p=>val((p.rawText??p.text).replace(/\r\n?/g,'\n')));
                const first='c.templateStrings('+site+',List{'+cooked.join(',')+'},List{'+raw.join(',')+'})';
                const args=[first,...spans.map(s=>'canonical('+expr(s.expression)+')')];
                return 'c.call({'+target+',List{'+args.join(',')+'},'+callSite(n,location(n.getStart(),n.getSourceFile()))+'})';
            }
            if (ts.isTemplateExpression(n)) {
                let out='std::string('+string(n.head.text)+')';
                for (const s of n.templateSpans)
                    out+=' .append(c.textOf('+expr(s.expression)+')).append('+string(s.literal.text)+')';
                return 'V('+out+')';
            }
            if (n.kind===K.NullKeyword) return 'nullValue';
            if (n.kind===K.TrueKeyword||n.kind===K.FalseKeyword) return 'V('+(n.kind===K.TrueKeyword)+')';
            if (n.kind===K.ThisKeyword) return local.has('<this>')?lookup(n,'<this>'):'V{}';
            if (ts.isMetaProperty(n)&&n.keywordToken===K.NewKeyword) return lookup(n,'<new.target>');
            if (superAccess(n)) return superMember(n)+'.fn';
            if (ts.isPrivateIdentifier(n)) {
                check(n,ts.isBinaryExpression(n.parent)&&n.parent.left===n&&n.parent.operatorToken.kind===K.InKeyword,
                    'private names require a receiver');
                return lookup(n);
            }
            if (ts.isIdentifier(n)) return lookup(n);
            if (n.kind===K.RegularExpressionLiteral) {
                const {pattern,flags}=regexLiteral(n,check);
                const args=string(pattern)+','+string(flags);
                regexPrograms.add('c.prepareRegex('+args+');');
                return 'c.regex('+args+')';
            }
            if (ts.isParenthesizedExpression(n)) return 'canonical('+expr(n.expression)+')';
            if (ts.isTypeOfExpression(n)) {
                const value=ungroup(n.expression);
                if (ts.isIdentifier(value)&&!local.has(value.text)&&!globals.has(value.text)&&
                    !['globalThis','undefined','Infinity','NaN'].includes(value.text)) return val('undefined');
                return 'V(typeName('+expr(value)+'))';
            }
            if (ts.isVoidExpression(n)) return '((void)('+expr(n.expression)+'),V{})';
            if (ts.isDeleteExpression(n)) {
                const value=ungroup(n.expression);
                check(n,!value.name||!ts.isPrivateIdentifier(value.name),'cannot delete a private member');
                check(n,!ts.isIdentifier(value),'cannot delete an unqualified identifier in a module');
                if (!ts.isPropertyAccessExpression(value)&&!ts.isElementAccessExpression(value))
                    return '((void)('+expr(value)+'),V(true))';
                return 'c.erase('+ref(value)+')';
            }
            if (ts.isConditionalExpression(n)) return '(('+expr(n.condition)+').truth()?'+expr(n.whenTrue)+':'+expr(n.whenFalse)+')';
            if (ts.isElementAccessExpression(n)&&ts.isArrayLiteralExpression(n.expression)) {
                const elements=n.expression.elements;
                if (elements.length<=16&&!elements.some(e=>ts.isSpreadElement(e)||ts.isOmittedExpression(e))) {
                    const values=argsFor(elements,true);
                    return 'c.literalIndex({'+values+','+expr(n.argumentExpression)+'})';
                }
            }
            if (ts.isPropertyAccessExpression(n)||ts.isElementAccessExpression(n)) return readProperty(n);
            if (ts.isCallExpression(n)||ts.isNewExpression(n)) return invoke(n,ts.isNewExpression(n));
            if (ts.isBinaryExpression(n)) return binary(n);
            if (ts.isPrefixUnaryExpression(n)||ts.isPostfixUnaryExpression(n)) {
                const op=n.operator;
                if (op===K.PlusPlusToken||op===K.MinusMinusToken) {
                    const step=op===K.PlusPlusToken?1:-1,post=ts.isPostfixUnaryExpression(n);
                    const operand=ungroup(n.operand);
                    if (superAccess(operand)||namedAccess(operand))
                        return ref(operand,true)+'.update(c,'+step+','+post+')';
                    if (!ts.isIdentifier(operand)) return 'c.update('+ref(operand,true)+','+step+','+post+')';
                    const target=lookup(operand,operand.text,true),old=temp();
                    return '('+old+'=toNumeric(c.primitive('+target+')),'+target+'=increment('+old+','+step+'),'+(post?old:target)+')';
                }
                const v='('+expr(n.operand)+')';
                if (op===K.ExclamationToken) return 'V(!'+v+'.truth())';
                if (op===K.MinusToken) return 'negate(c.primitive('+v+'))';
                if (op===K.PlusToken) return 'V(c.primitive('+v+').num())';
                if (op===K.TildeToken) return 'complement(c.primitive('+v+'))';
            }
            // Large pure data literals otherwise produce thousands of C++
            // temporaries and exception cleanups in one function. Embed data
            // once and materialize fresh native objects at each evaluation.
            if ((ts.isArrayLiteralExpression(n)||ts.isObjectLiteralExpression(n))&&n.getWidth()>2048) {
                const text=n.getText();
                let plain=true;
                try {
                    JSON.parse(text,(key,value)=>{
                        if (key==='__proto__'||(typeof value==='number'&&(!Number.isFinite(value)||Object.is(value,-0))))
                            plain=false;
                        return value;
                    });
                } catch { plain=false; }
                if (plain) return 'c.parse('+string(text)+')';
            }
            if (ts.isArrayLiteralExpression(n)) return 'c.array('+argsFor(n.elements)+')';
            if (ts.isArrowFunction(n)||ts.isFunctionExpression(n)) return functionValue(n);
            if (ts.isClassExpression(n)) return scoped(()=>{
                const key=generatedKey(n);
                const init=lexical(n,key,true)+klass(n);
                return '([&]() -> V {\n'+init+'return '+lookup(n,key)+';\n}())';
            });
            if (ts.isObjectLiteralExpression(n)) {
                const obj=temp(), operations=[obj+'=c.make()'];
                // The literal is fresh. Reserve fields before evaluating keys
                // or values so small records don't relocate earlier entries.
                if (n.properties.length>1)
                    operations.push(obj+'.ptr->properties.reserve('+n.properties.length+')');
                let prototype=false;
                for (const p of n.properties) {
                    if (ts.isSpreadAssignment(p)) { operations.push('c.spread('+obj+','+expr(p.expression)+')');continue; }
                    if (ts.isPropertyAssignment(p)&&p.name.text==='__proto__') {
                        check(p,!prototype,'duplicate object prototype');
                        prototype=true;
                        operations.push('c.setPrototype('+obj+','+expr(p.initializer)+')');
                        continue;
                    }
                    if (ts.isPropertyAssignment(p)&&ts.isComputedPropertyName(p.name)) {
                        // The bundled player evaluates the key expression
                        // first but converts it only after the value runs.
                        const key=temp(),value=temp();
                        operations.push(key+'='+expr(p.name.expression),value+'='+expr(p.initializer),
                            'c.define('+obj+',c.keyOf('+key+'),'+value+')');
                        continue;
                    }
                    let key=property(p.name);
                    if (ts.isComputedPropertyName(p.name)) {
                        const saved=temp('std::string');
                        operations.push(saved+'='+key);
                        key=saved;
                    }
                    let v,mode='v';
                    if (ts.isShorthandPropertyAssignment(p)) v=expr(p.name);
                    else if (ts.isPropertyAssignment(p)) v=expr(p.initializer);
                    else {
                        check(p,ts.isMethodDeclaration(p)||ts.isGetAccessor(p)||ts.isSetAccessor(p),'unsupported object member');
                        mode=ts.isGetAccessor(p)?'g':ts.isSetAccessor(p)?'s':'v';
                        v=functionValue(p,{literalHome:obj},key);
                    }
                    operations.push('c.define('+obj+','+key+','+v+",'"+mode+"')");
                }
                return '('+operations.join(',\n')+','+obj+')';
            }
            check(n,false,'unsupported expression '+K[n.kind]);
        }

        const {bind,assign}=patterns({ts,check,temp,lookup,expr,property,ref,referenceType,store});
        const blockScoped=list=>list.flags&ts.NodeFlags.BlockScoped;
        const using=list=>!!(list?.flags&ts.NodeFlags.Using);
        let resources;
        // One stack per lexical scope, including a fresh stack per for-of
        // iteration. C++ scope exit handles local return/break/continue.
        function managed(active,render) {
            if (!active) return render();
            const stack=name(),previous=resources;
            resources=stack;
            const body=render();
            resources=previous;
            return '{\nResourceScope '+stack+'{c};\ntry {\n'+body+
                '} catch (const Limit &) { throw; } catch (const Fault &failed) {\n'+
                stack+'.close(&failed); throw;\n} catch (...) { '+stack+'.close(); throw; }\n}\n';
        }
        function acquire(site,value) {
            check(site,resources,'using declaration requires a lexical block');
            return resources+'.acquire('+value+')';
        }
        function hoistVars(tree) {
            // Each var belongs to the nearest function, even inside a nested
            // block or loop. A repeated declaration does not reset its value.
            function visit(n) {
                if (ts.isFunctionLike(n)||ts.isClassLike(n)) return;
                if (ts.isVariableDeclarationList(n)&&!blockScoped(n)) {
                    for (const item of n.declarations) for (const key of bindingNames(item.name))
                        if (!own.has(key)) declare(item,key);
                }
                ts.forEachChild(n,visit);
            }
            visit(tree);
        }
        function lexical(n,key,constant=false) {
            declare(n,key,constant,'','',true);
            return lookup(n,key,false,true)+'=V(Tag::Uninitialized);\n';
        }
        function variables(list,predeclare=false) {
            const resource=using(list);
            if (resource) {
                check(list,(list.flags&ts.NodeFlags.AwaitUsing)!==ts.NodeFlags.AwaitUsing||
                    asynchronous&&opts.validateGenerator,'asynchronous disposal requires an async function');
                if (ts.isVariableStatement(list.parent)) {
                    const parent=list.parent.parent;
                    check(list,ts.isBlock(parent)||ts.isSourceFile(parent)||ts.isModuleBlock(parent),
                        'wrap using in a lexical block');
                }
                check(list,!ts.isForInStatement(list.parent),'using is invalid in for-in');
            }
            let out='';
            for (const item of list.declarations) {
                if (resource) {
                    check(item,ts.isIdentifier(item.name),'using requires an identifier');
                    check(item,item.initializer||ts.isForOfStatement(list.parent),'missing using initializer');
                }
                if (predeclare) {
                    if (blockScoped(list)) for (const key of bindingNames(item.name))
                        out+=lexical(item,key,resource||!!(list.flags&ts.NodeFlags.Const));
                } else {
                    check(item,item.initializer||!(list.flags&ts.NodeFlags.Const),'missing const initializer');
                    if (item.initializer||blockScoped(list))
                        out+=bind(item.name,resource?acquire(item,expr(item.initializer)):item.initializer?expr(item.initializer):'V{}');
                }
            }
            return out;
        }
        function klass(s) {
            const key=generatedKey(s), target=lookup(s,key,false,true);
            const base=s.heritageClauses?.[0]?.types[0]?.expression;
            const ctor=s.members.find(ts.isConstructorDeclaration);
            const parentKey=base?'<' +name()+'>':undefined;
            let out='';
            if (base) {
                declare(s,parentKey,true);
                out+=lookup(s,parentKey)+'=canonical('+expr(base)+');\n';
            }
            const parent=base?lookup(s,parentKey):'V{}';
            // A parameter or local can hide the class name. The method
            // still refers to the class that originally defined it.
            const homeKey='<'+name()+'>';
            declare(s,homeKey,true);
            const options={base:parentKey,home:{key:homeKey,instance:true}};
            const statics={base:parentKey,home:{key:homeKey}};
            const fields=classMembers(s,{ts,has,check,name,declare,lookup,computed,property});
            const {mode,methods}=fields;
            out+=fields.out;
            const initializer=wantStatic=>{
                const list=s.members.filter(field=>ts.isClassStaticBlockDeclaration(field)?wantStatic:
                    ts.isPropertyDeclaration(field)&&!!has(field,K.StaticKeyword)===wantStatic);
                return list.length||(!wantStatic&&methods.size)?
                    fn(s,env,{initialize:list,privateMethods:wantStatic?null:methods,...(wantStatic?statics:options)}):'';
            };
            const instanceInit=initializer(false), classInit=initializer(true);
            let construct;
            if (ctor) construct=fn(ctor,env,{...options,initializeBeforeBody:!base&&instanceInit,
                initializeAfterSuper:base&&instanceInit});
            else {
                construct=name();
                const original=parent.replace('slot(frame,','slot(parent,');
                parts.push('static V '+construct+params+' { '+
                    (base?'auto receiver=c.superCall({{'+original+',self},args});':'const auto &receiver=self;')+
                    (instanceInit?instanceInit+'(c,parent,receiver,{});':'')+'return receiver; }');
            }
            out+=target+'=c.klass('+construct+',frame,'+parent+','+string(inferredName(s))+','+parameterCount(ctor)+');\n';
            out+=lookup(s,homeKey)+'='+target+';\n';
            const metadata=definition(s);
            if (metadata) out+=target+'.ptr->source=&'+metadata+';\n';
            for (const m of s.members) {
                if (ts.isConstructorDeclaration(m)||ts.isPropertyDeclaration(m)||ts.isClassStaticBlockDeclaration(m)) continue;
                check(m,ts.isMethodDeclaration(m)||ts.isGetAccessor(m)||ts.isSetAccessor(m),'unsupported class member');
                const value=functionValue(m,has(m,K.StaticKeyword)?statics:options);
                if (methods.has(m)) {
                    out+=lookup(m,methods.get(m).hidden)+'='+value+';\n';
                    continue;
                }
                const obj=has(m,K.StaticKeyword)?target:'c.get({'+target+',V("prototype")})';
                out+='c.define('+obj+','+property(m.name)+','+value+
                    ",'"+mode(m)+"',false,"+ts.isPrivateIdentifier(m.name)+");\n";
            }
            if (classInit) out+=classInit+'(c,frame,'+target+',{});\n';
            return out;
        }
        function importExpression(dep,key,site) {
            const ns='c.import('+string(dep.path)+')';
            return key===undefined?ns:
                'c.readNamed('+ns+','+string(key)+','+site.getStart()+')';
        }
        function prepare(stmts) {
            let init='';
            for (const s of stmts) {
                if (ts.isVariableStatement(s)) init+=variables(s.declarationList,true);
                else if (ts.isClassDeclaration(s)||ts.isExportAssignment(s)) init+=lexical(s,generatedKey(s),true);
                else if (ts.isFunctionDeclaration(s)) declare(s,generatedKey(s),true);
                else if (ts.isImportDeclaration(s)) {
                    function imported(n) {
                        const {dep,key}=record.bindings.get(n.text);
                        // Module graph resolution identifies the exporting module, never
                        // the offset of a lexical slot in another translation unit.
                        const target=dep.exports.get(key);
                        const value=target?.owner&&!target.owner.eager?
                            slot=>'c.readImport('+slot+','+string(target.owner.path)+','+
                                string(target.key)+','+(target.owner!==dep)+')':importExpression(dep,key,n);
                        declare(n,n.text,true,value,dep.path==='judas'?key:'');
                    }
                    const clause=s.importClause, names=clause?.namedBindings;
                    if (clause?.name) imported(clause.name);
                    if (names&&ts.isNamespaceImport(names)) imported(names.name);
                    else for (const item of names?.elements??[]) imported(item.name);
                }
            }
            if (top&&stmts===node.statements&&!record.debug&&!record.eager)
                declareHelpers(ts,node,local,name,helperIds,id=>parts.push('static V '+id+params+';'));
            for (const s of stmts) if (ts.isFunctionDeclaration(s))
                init+=lookup(s,generatedKey(s))+'='+functionValue(s)+';\n';
            return init;
        }
        function statements(stmts,prepared=false) {
            const disposes=stmts.some(s=>ts.isVariableStatement(s)&&using(s.declarationList));
            return managed(disposes,()=>statementList(stmts,prepared));
        }
        function statementList(stmts,prepared) {
            let body=prepared?'':prepare(stmts);
            for (const s of stmts) {
                if (ts.isImportDeclaration(s)||ts.isExportDeclaration(s)) continue;
                if (ts.isExportAssignment(s))
                    body+=probe(s)+lookup(s,generatedKey(s),false,true)+'=canonical('+expr(s.expression)+');\n';
                else if (ts.isClassDeclaration(s)) body+=probe(s)+scoped(()=>klass(s));
                else if (!ts.isFunctionDeclaration(s)) body+=statement(s);
            }
            return body;
        }
        function publish() {
            let bindings='';
            for (const [key,binding] of record.exports) {
                let expression,index;
                if (binding.namespace) expression='c.import('+string(binding.namespace.path)+')';
                else if (binding.owner!==record)
                    expression=importExpression(binding.owner,binding.key,node);
                else {
                    check(binding.site,local.has(binding.local),'unbound export '+binding.local);
                    expression=lookup(binding.site,binding.local);
                    // The engine library is initialized eagerly and has no
                    // cyclic dependencies. Its constants need no getter.
                    if (record.eager&&local.get(binding.local).constant) {
                        bindings+='c.define(ns,'+string(key)+','+expression+');\n';
                        continue;
                    }
                    const target=local.get(binding.local);
                    if (!target.expr&&target.depth===depth) index=target.index;
                    expression=expression.replace('slot(frame,','slot(parent,');
                }
                const getter='[]'+params+' -> V { return '+expression+'; },frame';
                const method=index===undefined?'c.function('+getter+')':'c.binding('+getter+','+index+')';
                bindings+='c.define(ns,'+string(key)+','+method+",'g');\n";
            }
            return bindings;
        }
        // Closures can outlive their loop. Keep one environment per iteration
        // only if a nested function may retain the loop's lexical bindings.
        function captures(node) {
            return ts.isFunctionLike(node)||ts.isClassLike(node)||ts.forEachChild(node,captures);
        }
        function iteration(node,body) {
            if (!captures(node)) return body(false);
            const parent=name(), saved=count;
            count=0;
            env.depth=++depth;
            const code=body(true), width=count;
            env.depth=--depth;
            count=saved;
            if (!record.debug&&!record.eager)
                return 'LoopScope '+parent+'{c,'+temp()+',frame,'+width+'};\n'+
                    '[[maybe_unused]] auto &frame='+parent+'.frame;\n'+code;
            return 'auto '+parent+'=frame;\n[[maybe_unused]] auto frame=c.scope('+parent+','+width+');\n'+code;
        }
        // A broadcast has no loop-carried reads. Only peek at local slots:
        // imports, getters, empty loops and TDZ failures keep ordinary evaluation.
        function velocityBatch(s,ordinary) {
            if (record.debug||record.eager||s.awaitModifier||!ts.isForOfStatement(s)||
                !ts.isVariableDeclarationList(s.initializer)||!(s.initializer.flags&ts.NodeFlags.Const)||
                !ts.isIdentifier(s.expression)) return ordinary;
            const id=s.initializer.declarations[0].name;
            const body=ts.isBlock(s.statement)&&s.statement.statements.length===1?s.statement.statements[0]:s.statement;
            if (!ts.isIdentifier(id)||!ts.isExpressionStatement(body)) return ordinary;
            const e=body.expression;
            if (!ts.isBinaryExpression(e)||e.operatorToken.kind!==ts.SyntaxKind.EqualsToken||
                !ts.isPropertyAccessExpression(e.left)||e.left.name.text!=='velocity'||
                !ts.isIdentifier(e.left.expression)||e.left.expression.text!==id.text||!ts.isIdentifier(e.right)) return ordinary;
            const slots=[];
            for (const n of [s.expression,e.right]) {
                const binding=local.get(n.text);
                if (!binding||binding.expr||n.text===id.text||binding.depth!==depth) return ordinary;
                slots.push('slot(frame,0,'+binding.index+')');
            }
            return 'if (!velocityBatch(c,'+slots.join(',')+')) {\n'+ordinary+'}\n';
        }
        function statement(s) {
            if (ts.isDebuggerStatement(s)) return probe(s);
            const code=velocityBatch(s,emitStatement(s));
            if (ts.isBlock(s)||!code) return code;
            return 'c.at('+location(s.getStart(),s.getSourceFile())+');\n'+probe(s)+code;
        }
        const emitStatement=controlFlow({ts,debug,check,name,expr,scoped,iteration,prepare,statements,statement,
            variables,bind,using,managed,acquire,finish,markFinally:()=>{hasFinally=true;},returnsThroughFinally:()=>hasFinally,top,
            validateAwait:asynchronous&&opts.validateGenerator});
        let body='';
        if (top) {
            hoistVars(node);
            const setup=prepare(node.statements), execute=statements(node.statements,true);
            if (record.eager) {
                body='V ns=c.make();\n'+setup+execute+publish()+'return ns;\n';
            } else {
                // Declare functions and live exports before evaluating any
                // body in a cycle. Both phases share the same lexical frame.
                const run=name();
                parts.push('static V '+run+params+' {\n[[maybe_unused]] const auto &frame=parent;\n'+
                    temps.join('\n')+'\nc.at('+location(node.getStart())+');\n'+instrument(execute+'return {};\n')+'}');
                temps.length=0;
                body='[[maybe_unused]] const auto &ns=self;\n'+setup+publish()+
                    'return c.function('+run+',frame);\n';
            }
        } else {
            if (!arrow) {
                declare(node,'<this>',true,'','',derived);
                body+=receiver()+(derived?'=V(Tag::Uninitialized);\n':'=self;\n');
                if (ts.isFunctionExpression(node)&&node.name &&
                    !node.parameters.some(p=>bindingNames(p.name).includes(node.name.text))) {
                    declare(node,node.name.text,true);
                    body+=lookup(node.name)+'=c.callee();\n';
                }
                if (!opts.initialize&&!resumeBlock(node)&&(asynchronous&&node.asteriskToken||
                        usesLocal(node,n=>ts.isIdentifier(n)&&n.text==='arguments'))) {
                    declare(node,'arguments',true);
                    body+=lookup(node,'arguments')+'=c.arguments(args);\n';
                }
                if (!opts.initialize&&usesLocal(node,n=>ts.isMetaProperty(n)&&n.keywordToken===K.NewKeyword)) {
                    declare(node,'<new.target>',true);
                    body+=lookup(node,'<new.target>')+'=c.newTarget();\n';
                }
            }
            // Base fields exist before defaults and destructuring execute.
            // Derived fields still wait for the successful super() call.
            if (opts.initializeBeforeBody) body+=opts.initializeBeforeBody+'(c,parent,self,{});\n';
            for (const p of node.parameters??[]) for (const key of bindingNames(p.name)) body+=lexical(p,key);
            for (const [i,p] of (node.parameters??[]).entries()) {
                let arg='arg(args,'+i+')';
                if (p.dotDotDotToken) {
                    body+=forwardRest();
                    arg='c.array(List(args.begin()+std::min<size_t>('+i+',args.size()),args.end()))';
                }
                if (p.initializer) arg='('+arg+'.none()?'+expr(p.initializer)+':'+arg+')';
                body+=bind(p.name,arg);
            }
            if (opts.initialize) {
                // Methods are shared across instances, present before the
                // first field, and never inherited via Object.create.
                for (const [m,{hidden,kind}] of opts.privateMethods??[]) {
                    body+='c.define(self,'+property(m.name)+','+lookup(m,hidden)+",'"+kind+"',false,true);\n";
                }
                for (const field of opts.initialize) {
                    if (ts.isClassStaticBlockDeclaration(field)) {
                        body+=fn(field,env,{home:opts.home})+'(c,frame,self,{});\n';
                        continue;
                    }
                    body+=probe(field)+'c.define(self,'+property(field.name)+','+(field.initializer?expr(field.initializer):'V{}')+
                        ",'v',"+!ts.isPrivateIdentifier(field.name)+','+ts.isPrivateIdentifier(field.name)+');\n';
                }
            } else {
                let block=node.body;
                if (suspends&&!opts.validateGenerator) {
                    const lowered=suspendable(ts,node,check,env.home?.instance,local.keys());
                    block=lowered.block;
                    if (local.has('arguments')) local.set(lowered.alias,local.get('arguments'));
                    for (const [key,alias] of lowered.privateNames)
                        local.set(alias,{...local.get(key),internal:true});
                    if (lowered.home) local.set(lowered.home,{...local.get(env.home.key),internal:true});
                    for (const [helper,intrinsic] of lowered.helpers) {
                        // Nested generator methods can import the same
                        // suspension primitive as their enclosing method.
                        if (local.get(helper)?.generatorHelper===intrinsic) continue;
                        check(node,!local.has(helper),'generator helper shadows '+helper);
                        declare(node,helper,true,'c.builtin('+string(intrinsic)+')');
                        local.get(helper).generatorHelper=intrinsic;
                    }
                }
                if (ts.isBlock(block)) hoistVars(block);
                body+=ts.isBlock(block)?statements(block.statements):probe(block)+'return canonical('+expr(block)+');\n';
            }
            if (hasFinally) body='struct Return { V value; };\ntry {\n'+body+
                '} catch (const Return &r) { return '+finish('r.value')+'; }\n';
            body+='return '+finish('V{}')+';\n';
        }
        // Prepare shared patterns only for modules that are actually linked.
        // Each literal evaluation still creates its own object and lastIndex.
        if (top&&regexPrograms.size) body=[...regexPrograms].join('\n')+'\n'+body;
        // Keep small non-escaping activations off the object graph. A method
        // may itself close over its parent without capturing its own locals.
        const stack=!top&&!opts.initialize&&!suspends&&count<=24&&!ts.forEachChild(node,captures);
        const frame=stack?'LocalFrame<'+count+'> frame{parent}':'auto frame=c.scope(parent,'+count+')';
        const numeric=top||suspends||record.debug||record.eager||opts.initialize?'':
            numericBody(ts,node,outer)||specialiseBody(ts,helperIds.get(node),outer);
        parts.push('static V '+id+params+' {\n'+numeric+'[[maybe_unused]] '+frame+';\n'+
            temps.join('\n')+'\nc.at('+location(node.getStart())+');\n'+(top?body:instrument(body))+'}');
        return id;
    }
    const main=fn(record.unit);
    return {main,source:parts.join('\n'),imports:record.imports,payload};
}

function makeRecord(id,relative,filename,source) {
    const file=unit(filename,source);
    const cls=file.statements.some(s=>ts.isClassDeclaration(s)&&has(s,K.DefaultKeyword));
    return {id,path:relative,unit:file,source,cls};
}
const library=makeRecord('','judas','judas',librarySource());
// Authority is tied to compiler-created records, never to a path, imported
// metadata or an author-visible build option.
const privateBindings=new WeakSet([library]);
library.eager=true;
// Standard-library algorithms use the same compiler as gameplay. Their
// source is a trusted engine input, never read by an exported player.
export function compileStandardLibrary() {
    const pathName='src/scripting/compiled/StandardLibrary.js';
    const record=makeRecord('',pathName,pathName,read(path.join(root,pathName)));
    record.eager=true;
    record.intrinsic=true;
    linkProject(new Map([[record.path,record]]),{ts,check,has,tag,generatedKey,bindingNames});
    const code=emitModule(record,'standard');
    return preamble+code.source+'\nV buildStandardLibrary'+params+' { return '+code.main+'(c,parent,self,args); }\n}\n';
}
export function compileLibrary() {
    linkProject(new Map([['judas',library]]),{ts,check,has,tag,generatedKey,bindingNames});
    const code=emitModule(library,'lib');
    return preamble+code.source+'\nV buildLibrary'+params+' { return '+code.main+'(c,parent,self,args); }\n}\n';
}
export function compileObjects(file,exporter) {
    const folder=path.dirname(fs.realpathSync(file));
    const assets=JSON.parse(execFileSync(exporter,['--script-index',file],{encoding:'utf8',maxBuffer:16*1024*1024}));
    const registry=new Map([['judas',library]]);
    for (const {id,path:relative} of assets) {
        const filename=path.resolve(folder,relative);
        if (!/^[a-fA-F0-9]{32}$/.test(id)||!filename.startsWith(folder+path.sep)||
            fs.realpathSync(filename)!==filename||!fs.statSync(filename).isFile()||fs.statSync(filename).size>1024*1024||
            registry.has(relative)||relative!==path.relative(folder,filename))
            throw Error(file+': invalid or oversized script asset '+relative);
        registry.set(relative,makeRecord(id,relative,relative,read(filename)));
    }
    return emitProject(registry);
}

// Build-host syntax checks can use the exact emitter without a scene,
// asset importer or project. These units never enter the export path.
export function compileExamples(filenames) {
    const registry=new Map([['judas',library]]);
    for (const file of filenames)
        registry.set(file,makeRecord('',file,file,read(file)));
    return emitProject(registry);
}
// Only the ownership tests link the generated bindingProbes registry.
export function compileBindingProbes(files) {
    const registry=new Map([['judas',library]]);
    const fixtures=path.join(root,'tests/fixtures/bindings');
    for (const file of files) {
        if (path.dirname(fs.realpathSync(file))!==fixtures)
            throw new Error('private engine probes must come from the test fixture directory');
        const relative='Assets/'+path.basename(file);
        const record=makeRecord('',relative,relative,read(file));
        privateBindings.add(record);
        registry.set(relative,record);
    }
    return emitProject(registry,'bindingProbes').source;
}
// Play receives the editor's current asset snapshot (including its content
// view). Resolve the same closed graph as Export, then give each module a
// separate translation unit. Local names must not depend on registry order.
export function compilePlay(assets, standaloneMod=false, warnings=null) {
    const registry=new Map([['judas',library]]);
    for (const {id,path:relative,source} of assets) {
        if (!/^[a-fA-F0-9]{32}$/.test(id)||!relative||relative.includes('\0')||
            path.posix.isAbsolute(relative)||relative.startsWith('../')||
            path.posix.normalize(relative)!==relative||registry.has(relative)||Buffer.byteLength(source)>1024*1024)
            throw Error('invalid or oversized script asset '+relative);
        registry.set(relative,makeRecord(id,relative,relative,source));
    }
    linkProject(registry,{ts,check,has,tag,generatedKey,bindingNames});
    const sources=assets.map(({path})=>{
        const record=registry.get(path);
        record.debug=!standaloneMod;
        const code=emitModule(record,'play');
        const header=standaloneMod?'Numeric':'Debug';
        return '#include "scripting/compiled/'+header+'.h"\n'+preamble+code.source+'\nextern "C" __attribute__((visibility("default"))) '+
            'void '+(standaloneMod?'JUDAS_MOD_ENTRY':'judasPlayModule')+'(Module *out) {\n*out=Module'+moduleEntry(record,code)+';\n}\n}\n';
    });
    // An incomplete graph must report the real source error first. A deep
    // chain of helper calls can exceed the analyser's stack even when each
    // method compiles independently.
    if (warnings && !standaloneMod) {
        try { warnings.push(...restoreWarnings(registry,ts,lifecycle)); }
        catch (error) {
            if (!(error instanceof RangeError)) throw error;
            warnings.push('warning [restore] Setup too deeply nested to check. Test a full-world load after restart.');
        }
    }
    return sources;
}
function moduleEntry(record,code) {
    return '{'+literal(record.id)+','+literal(record.path)+',std::string_view('+code.payload+','+
        Buffer.byteLength(record.source)+'),'+code.main+',{'+code.imports.map(literal).join(',')+'}}';
}
function emitProject(registry,registryName='projectModules') {
    linkProject(registry,{ts,check,has,tag,generatedKey,bindingNames});
    const fragments=[],entries=[],modules=[];
    for (const rec of registry.values()) {
        if (rec===library) continue;
        const code=emitModule(rec,'module'+fragments.length);
        fragments.push(code.source);
        entries.push(moduleEntry(rec,code));
        modules.push({path:rec.path,kind:rec.cls?'class':'module',status:'supported',profile:'objects'});
    }
    const source='#include "scripting/compiled/Numeric.h"\n'+preamble+fragments.join('\n')+'\nconst std::vector<Module> &'+registryName+'(){\n'+
        'static const std::vector<Module> all={\n'+entries.join(',\n')+'\n};\nreturn all;\n}\n}\n';
    return {source,modules};
}
if (path.resolve(process.argv[1])===fileURLToPath(import.meta.url)) {
    const [input,out,flag,tool]=process.argv.slice(2);
    const exporter=flag==='--project'?tool:flag;
    try {
        const source=input==='--library'?compileLibrary():input==='--standard-library'?compileStandardLibrary():
            compileObjects(input,exporter).source;
        if (!fs.existsSync(out)||read(out)!==source) fs.writeFileSync(out,source);
    } catch (e) {
        console.error(e.message);
        if (!e.message.includes('native-only:')) console.error(e.stack);
        process.exitCode=1;
    }
}
