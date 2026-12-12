// Compile object-based JudasJS to ordinary C++ functions. Source is parsed
// only on the build host. The player receives a closed registry of functions.
import fs from 'node:fs';
import path from 'node:path';
import {execFileSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {loadTypeScript} from './typescript_tooling.mjs';

const ts=loadTypeScript(), K=ts.SyntaxKind;
const root=fileURLToPath(new URL('../',import.meta.url));
const read=p=>fs.readFileSync(p,'utf8');
const api=new Set(JSON.parse(read(path.join(root,'docs/judasjs/api-inventory.json'))).symbols.map(x=>x.symbol));
const globals=new Set(['Math','String','Number','Boolean','Object','Array','JSON','Date','performance','Error','RangeError','ReferenceError',
    'SyntaxError','EvalError','URIError','InternalError','Function','Reflect',
    'TypeError','Int32Array','Set','Map','BigInt','console','Float64Array','Float32Array','BigInt64Array',
    'BigUint64Array','Uint8ClampedArray','Int8Array','Uint8Array','Int16Array','Uint16Array','Uint32Array','ArrayBuffer']);
const operators=new Map(Object.entries({'+':'Add','-':'Sub','*':'Mul','/':'Div','%':'Mod','**':'Pow','<':'Less',
    '<=':'Le','>':'Greater','>=':'Ge','===':'Strict','==':'Loose','!=':'Ne','!==':'StrictNe','>>>':'UShr',
    '<<':'Shl','>>':'Shr','^':'Xor','&':'BitAnd','|':'BitOr','instanceof':'Instance','in':'In'}));
const has=(s,k)=>s.modifiers?.some(m=>m.kind===k);
const ident=node=>ts.isIdentifier(node)||ts.isPrivateIdentifier(node);
const tag=s=>ts.isClassDeclaration(s)||ts.isFunctionDeclaration(s);
const literal=text=>'"'+[...Buffer.from(text)].map(b=>b>=32&&b<127&&![34,63,92].includes(b)?String.fromCharCode(b):
    '\\'+b.toString(8).padStart(3,'0')).join('')+'"';
const string=text=>text.includes('\0')?'std::string('+literal(text)+','+Buffer.byteLength(text)+')':literal(text);
const val=text=>'V('+string(text)+')';
function check(node,test,message) {
    if (test) return;
    const file=node.getSourceFile(), p=file.getLineAndCharacterOfPosition(node.getStart(file));
    throw Error(file.fileName+':'+(p.line+1)+':'+(p.character+1)+': native-only: '+message);
}
function unit(name,source) {
    const file=ts.createSourceFile(name,source,ts.ScriptTarget.Latest,true,ts.ScriptKind.JS);
    const diagnostic=file.parseDiagnostics[0];
    if (diagnostic) {
        const p=file.getLineAndCharacterOfPosition(diagnostic.start);
        throw Error(name+':'+(p.line+1)+':'+(p.character+1)+': native-only: '+diagnostic.messageText);
    }
    check(file,file.statements.length,'empty script');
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
function exported(file) {
    const set=new Set();
    function add(s,name) {
        check(s,!set.has(name),'duplicate export '+name);
        set.add(name);
    }
    for (const s of file.statements) {
        if (ts.isExportAssignment(s)) add(s,'default');
        else if (ts.isExportDeclaration(s)) {
            check(s,s.exportClause&&ts.isNamedExports(s.exportClause),'expected named module exports');
            for (const item of s.exportClause.elements) add(item,item.name.text);
        } else if (has(s,K.ExportKeyword)) {
            if (has(s,K.DefaultKeyword)) add(s,'default');
            else if (tag(s)) add(s,s.name.text);
            else if (ts.isVariableStatement(s)) for (const d of s.declarationList.declarations)
                for (const key of bindingNames(d.name)) add(s,key);
        }
    }
    return set;
}
const preamble='#include "scripting/compiled/Values.h"\n#include <limits>\nnamespace JudasCompiled {\nusing V = Value;\n';
const params='([[maybe_unused]] Context &c, [[maybe_unused]] const V &parent, [[maybe_unused]] const V &self, [[maybe_unused]] const List &args)';
const generatedKey=s=>s.name?.text??'$default';
function emitModule(record, registry, prefix) {
    const parts=[], dependencies=new Set();
    let serial=0;
    const name=()=>prefix+'_'+serial++;
    function resolve(s) {
        check(s,ts.isStringLiteral(s.moduleSpecifier),'expected string import');
        const spec=s.moduleSpecifier.text;
        const relative=spec==='judas'?spec:path.posix.join(path.posix.dirname(record.path),spec);
        check(s,(spec==='judas'||/^\.{1,2}\//.test(spec))&&registry.has(relative),'unregistered module '+spec);
        dependencies.add(relative);
        return relative;
    }
    function from(s,imported) {
        const m=resolve(s);
        check(s,registry.get(m).exports.has(imported),'module '+m+' has no export '+imported);
        return 'c.get({c.import('+string(m)+'),'+val(imported)+'})';
    }
    function fn(node,outer=null,opts={}) {
        const id=name(), top=ts.isSourceFile(node), arrow=ts.isArrowFunction(node);
        check(node,top||opts.initialize||(!node.asteriskToken&&!has(node,K.AsyncKeyword)&&node.body),
            'asynchronous functions and generators are unsupported');
        let depth=(outer?.depth??-1)+1;
        check(node,depth<=32,'function nesting limit');
        const local=new Map(outer?.vars), own=new Set();
        const temps=[];
        let count=0, hasFinally=false;
        const env={depth,vars:local,base:opts.base??outer?.base};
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
        function declare(n,key,constant=false,expr='',service='') {
            check(n,!own.has(key),'duplicate binding '+key);
            own.add(key);
            local.set(key,{depth,index:count++,constant,expr,service});
        }
        function lookup(n,key=n.text,write=false) {
            const binding=local.get(key);
            if (binding) {
                check(n,!write||!binding.constant,'assignment to constant '+key);
                return binding.expr||'slot(frame,'+(depth-binding.depth)+','+binding.index+')';
            }
            check(n,!write,'assignment to unbound name '+key);
            if (key==='undefined') return 'V{}';
            if (key==='NaN') return 'V(std::numeric_limits<double>::quiet_NaN())';
            if (key==='Infinity') return 'V(std::numeric_limits<double>::infinity())';
            if (key==='Function')
                check(n,ts.isPropertyAccessExpression(n.parent)&&n.parent.name.text==='prototype',
                    'dynamic code generation is unsupported');
            if (key==='globalThis') {
                if (record.path!=='judas') {
                    const member=n.parent;
                    check(n,ts.isPropertyAccessExpression(member)&&member.expression===n&&
                        (member.name.text==='console'||(['__judasNativeI32','__judasNativeF64'].includes(member.name.text)&&
                        ts.isCallExpression(member.parent)&&member.parent.questionDotToken)),'private engine global');
                }
                return 'c.global';
            }
            check(n,globals.has(key),'unknown binding '+key);
            return 'c.globalValue('+string(key)+')';
        }
        function property(n) {
            if (ts.isPrivateIdentifier(n)) return lookup(n)+'.text';
            if (ts.isComputedPropertyName(n)) return '('+expr(n.expression)+').str()';
            check(n,ident(n)||ts.isStringLiteral(n)||ts.isNumericLiteral(n),'unsupported property key');
            return string(n.text);
        }
        function ref(n) {
            check(n,ts.isElementAccessExpression(n)||ts.isPropertyAccessExpression(n),'expected property reference');
            if (ts.isPropertyAccessExpression(n)&&ts.isPrivateIdentifier(n.name))
                return 'Ref{'+expr(n.expression)+','+lookup(n.name)+',true}';
            const key=ts.isElementAccessExpression(n)?expr(n.argumentExpression):val(n.name.text);
            if (ts.isPropertyAccessExpression(n)&&ts.isIdentifier(n.expression)) {
                const service=local.get(n.expression.text)?.service;
                // A service is an ordinary object. Projects can attach data to it.
                // Diagnose an unknown required API call where its receiver is known.
                if (service && ts.isCallExpression(n.parent) && n.parent.expression===n &&
                    !n.parent.questionDotToken && [...api].some(k=>k.startsWith(service+'.')))
                    check(n,api.has(service+'.'+n.name.text),'unknown engine member '+service+'.'+n.name.text);
            }
            return 'Ref{'+expr(n.expression)+','+key+'}';
        }
        function argsFor(elements) {
            if (!elements.some(ts.isSpreadElement)) return 'List{'+elements.map(e=>'canonical('+expr(e)+')').join(',')+'}';
            const list=temp('List');
            return '('+list+'.clear(),'+elements.map(e=>ts.isSpreadElement(e)?
                'c.append('+list+','+expr(e.expression)+')':list+'.push_back(canonical('+expr(e)+'))').join(',')+
                ',std::move('+list+'))';
        }
        // The player keeps static source locations for active frames.
        // Construct the text of a stack only when an error actually occurs.
        const label=top?'<module>':ts.isConstructorDeclaration(node)?node.parent.name?.text||'<constructor>':
            node.name?.text||(ts.isVariableDeclaration(node.parent)&&node.parent.name.text)||'<anonymous>';
        function location(pos) {
            const loc=record.unit.getLineAndCharacterOfPosition(pos);
            return literal('    at '+label+' ('+record.path+':'+(loc.line+1)+':'+(loc.character+1)+')\n');
        }
        function invoke(n,construct) {
            const site=location(construct?n.expression.getStart():n.arguments.pos);
            const e=n.expression, actual=argsFor(n.arguments??[])+','+site;
            let target;
            if (e.kind===K.SuperKeyword || (ts.isPropertyAccessExpression(e)&&e.expression.kind===K.SuperKeyword)) {
                check(n,env.base,'unexpected super');
                const self=lookup(n,'$this'), base=lookup(n,env.base);
                target=e.kind===K.SuperKeyword?'Target{'+base+','+self+'}':
                    'c.superMember('+base+','+self+','+string(e.name.text)+')';
            } else if (ts.isPropertyAccessExpression(e)||ts.isElementAccessExpression(e))
                target='c.member('+ref(e)+','+!!e.questionDotToken+')';
            else target='Target{'+expr(e)+',V{}}';
            if (ts.isOptionalChain(n)) {
                const t=temp('Target');
                return '('+t+'='+target+','+t+'.fn.'+(n.questionDotToken?'empty()':'type==Tag::Optional')+
                    '?optional:c.call({'+t+','+actual+'}))';
            }
            const call='c.'+(construct?'create':'call')+'({'+target+','+actual+'})';
            if (e.kind===K.SuperKeyword&&opts.initializeAfterSuper)
                return '('+call+','+opts.initializeAfterSuper+'(c,parent,self,{}),self)';
            return call;
        }
        function binary(n) {
            const op=n.operatorToken.getText(),right=expr(n.right);
            const operation=(op,l,r)=>{
                if (['&&','||','??'].includes(op)) {
                    const left=temp();
                    return '('+left+'='+l+','+left+(op==='??'?'.empty()':'.truth()')+'?'+
                        (op==='||'?left+':'+r:r+':'+left)+')';
                }
                check(n,operators.has(op),'unsupported operator '+op);
                return 'binary(Op::'+operators.get(op)+',{'+l+','+r+'})';
            };
            if (ts.isAssignmentOperator(n.operatorToken.kind)) {
                const left=n.left;
                if (ts.isArrayLiteralExpression(left)&&op==='=') {
                    const src=temp(),out=[src+'='+right];
                    for (const [i,item] of left.elements.entries()) {
                        if (ts.isOmittedExpression(item)) continue;
                        const v='c.get({'+src+','+val(String(i))+'})';
                        out.push(ts.isIdentifier(item)?lookup(item,item.text,true)+'='+v:'c.put({'+ref(item)+','+v+'})');
                    }
                    return '('+out.join(',')+','+src+')';
                }
                check(n,!left.questionDotToken,'invalid optional assignment');
                const direct=ts.isIdentifier(left);
                const handle=direct?'':temp('Ref');
                const slot=direct?lookup(left,left.text,true):'c.get('+handle+')';
                let value=right;
                if (op!=='='&&!['??=','||=','&&='].includes(op)) value=operation(op.slice(0,-1),slot,right);
                let write=direct?'('+slot+'=canonical('+value+'))':'c.put({'+handle+','+value+'})';
                if (['??=','||=','&&='].includes(op)) write=operation(op.slice(0,-1),slot,write);
                return direct?write:'('+handle+'='+ref(left)+','+write+')';
            }
            return operation(op,expr(n.left),right);
        }
        function expr(n) {
            check(n,!!n,'expected expression');
            if (ts.isBigIntLiteral(n)) return 'bigint('+string(BigInt(n.text.slice(0,-1)).toString())+')';
            if (ts.isNumericLiteral(n)) {
                const v=Number(n.text);
                check(n,Number.isFinite(v),'invalid numeric literal');
                return 'V(double('+String(v)+(Number.isInteger(v)&&!String(v).includes('e')?'.0':'')+'))';
            }
            if (ts.isStringLiteralLike(n)) return val(n.text);
            if (ts.isTemplateExpression(n)) {
                let out='std::string('+string(n.head.text)+')';
                for (const s of n.templateSpans)
                    out+=' .append(('+expr(s.expression)+').str()).append('+string(s.literal.text)+')';
                return 'V('+out+')';
            }
            if (n.kind===K.NullKeyword) return 'nullValue';
            if (n.kind===K.TrueKeyword||n.kind===K.FalseKeyword) return 'V('+(n.kind===K.TrueKeyword)+')';
            if (n.kind===K.ThisKeyword) return lookup(n,'$this');
            if (ts.isIdentifier(n)) return lookup(n);
            if (n.kind===K.RegularExpressionLiteral) {
                const text=n.getText(), end=text.lastIndexOf('/');
                const pattern=text.slice(1,end), flags=text.slice(end+1);
                check(n,/^[gims]*$/.test(flags)&&pattern.length<=2048,'unsupported regular expression flags or length');
                try { new RegExp(pattern,flags); } catch { check(n,false,'invalid regular expression'); }
                check(n,!/\\[pPkKGRX]|\\[1-9]|\(\?(?!:)/.test(pattern),'unsupported regular expression feature');
                return 'c.regex('+string(pattern)+','+string(flags)+')';
            }
            if (ts.isParenthesizedExpression(n)) return 'canonical('+expr(n.expression)+')';
            if (ts.isTypeOfExpression(n)) return 'V(typeName('+expr(n.expression)+'))';
            if (ts.isDeleteExpression(n)) return 'c.erase('+ref(n.expression)+')';
            if (ts.isConditionalExpression(n)) return '(('+expr(n.condition)+').truth()?'+expr(n.whenTrue)+':'+expr(n.whenFalse)+')';
            if (ts.isPropertyAccessExpression(n)||ts.isElementAccessExpression(n)) return 'c.get('+ref(n)+','+!!n.questionDotToken+')';
            if (ts.isCallExpression(n)||ts.isNewExpression(n)) return invoke(n,ts.isNewExpression(n));
            if (ts.isBinaryExpression(n)) return binary(n);
            if (ts.isPrefixUnaryExpression(n)||ts.isPostfixUnaryExpression(n)) {
                const op=n.operator;
                if (op===K.PlusPlusToken||op===K.MinusMinusToken) {
                    const step=op===K.PlusPlusToken?1:-1,post=ts.isPostfixUnaryExpression(n);
                    if (!ts.isIdentifier(n.operand)) return 'c.update('+ref(n.operand)+','+step+','+post+')';
                    const target=lookup(n.operand,n.operand.text,true),old=temp();
                    return '('+old+'=V('+target+'.num()),'+target+'=V('+old+'.number+('+step+')),'+(post?old:target)+')';
                }
                const v='('+expr(n.operand)+')';
                if (op===K.ExclamationToken) return 'V(!'+v+'.truth())';
                if (op===K.MinusToken||op===K.PlusToken) return 'V('+(op===K.MinusToken?'-':'')+v+'.num())';
                if (op===K.TildeToken) return 'V(double(int32_t(~uint32('+v+'.num()))))';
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
            if (ts.isArrowFunction(n)||ts.isFunctionExpression(n)) return 'c.function('+fn(n,env)+',frame)';
            if (ts.isObjectLiteralExpression(n)) {
                const obj=temp(), operations=[obj+'=c.make()'];
                for (const p of n.properties) {
                    if (ts.isSpreadAssignment(p)) { operations.push('c.spread('+obj+','+expr(p.expression)+')');continue; }
                    check(p,p.name&&p.name.text!=='__proto__','unsupported object prototype');
                    const key=property(p.name);
                    let v,mode='v';
                    if (ts.isShorthandPropertyAssignment(p)) v=expr(p.name);
                    else if (ts.isPropertyAssignment(p)) v=expr(p.initializer);
                    else {
                        check(p,ts.isMethodDeclaration(p)||ts.isGetAccessor(p)||ts.isSetAccessor(p),'unsupported object member');
                        mode=ts.isGetAccessor(p)?'g':ts.isSetAccessor(p)?'s':'v';
                        v='c.function('+fn(p,env)+',frame)';
                    }
                    operations.push('c.define('+obj+','+key+','+v+",'"+mode+"')");
                }
                return '('+operations.join(',\n')+','+obj+')';
            }
            check(n,false,'unsupported expression '+K[n.kind]);
        }

        function bind(n,value) {
            if (ts.isIdentifier(n)) return lookup(n)+'=canonical('+value+');\n';
            check(n,ts.isArrayBindingPattern(n)||ts.isObjectBindingPattern(n),'expected binding pattern');
            const t=temp();
            let result=t+'='+value+';\n';
            for (const [i,item] of n.elements.entries()) {
                if (ts.isOmittedExpression(item)) continue;
                check(item,!item.dotDotDotToken,'rest binding in destructuring');
                const key=ts.isArrayBindingPattern(n)?val(String(i)):'V('+property(item.propertyName??item.name)+')';
                let source='c.get({'+t+','+key+'})';
                if (item.initializer) {
                    const a=temp();
                    source='('+a+'='+source+','+a+'.none()?'+expr(item.initializer)+':'+a+')';
                }
                result+=bind(item.name,source);
            }
            return result;
        }
        function variables(list,predeclare=false) {
            check(list,list.flags&(ts.NodeFlags.Const|ts.NodeFlags.Let),'expected block-scoped let or const');
            let out='';
            for (const item of list.declarations) {
                if (predeclare) for (const key of bindingNames(item.name))
                    declare(item,key,!!(list.flags&ts.NodeFlags.Const));
                else {
                    check(item,item.initializer||!(list.flags&ts.NodeFlags.Const),'missing const initializer');
                    out+=bind(item.name,item.initializer?expr(item.initializer):'V{}');
                }
            }
            return out;
        }
        function klass(s) {
            const key=generatedKey(s), target=lookup(s,key);
            const base=s.heritageClauses?.[0]?.types[0]?.expression;
            check(s,!base||ts.isIdentifier(base),'expected named base');
            const ctor=s.members.find(ts.isConstructorDeclaration);
            // A private name is allocated per class evaluation. It belongs
            // to a separate key space and never appears in own property names.
            let privateSetup='';
            for (const m of s.members) if (m.name&&ts.isPrivateIdentifier(m.name)&&!own.has(m.name.text)) {
                declare(m,m.name.text,true);
                privateSetup+=lookup(m.name)+'=c.privateKey();\n';
            }
            const fields=s.members.filter(ts.isPropertyDeclaration);
            const initializer=wantStatic=>{
                const list=fields.filter(field=>!!has(field,K.StaticKeyword)===wantStatic);
                for (const field of list)
                    check(field,!ts.isComputedPropertyName(field.name),'unsupported computed class field');
                return list.length?fn(s,env,{initialize:list,base:base?.text}):'';
            };
            const instanceInit=initializer(false), classInit=initializer(true);
            const parent=base?lookup(base):'V{}';
            const options={base:base?.text};
            let construct;
            if (ctor) construct=fn(ctor,env,{...options,initializeBeforeBody:!base&&instanceInit,
                initializeAfterSuper:base&&instanceInit});
            else {
                construct=name();
                parts.push('static V '+construct+params+' { '+
                    (base?'c.invoke('+parent.replace('slot(frame,','slot(parent,')+',self,args);':'')+
                    (instanceInit?instanceInit+'(c,parent,self,{});':'')+'return {}; }');
            }
            let out=privateSetup+target+'=c.klass('+construct+',frame,'+parent+','+string(s.name?.text??'')+');\n';
            const start=s.getChildren().find(t=>t.kind===K.ClassKeyword).getStart();
            out+=target+'.ptr->source='+literal(s.getSourceFile().text.slice(start,s.end))+';\n';
            for (const m of s.members) {
                if (ts.isConstructorDeclaration(m)||ts.isPropertyDeclaration(m)) continue;
                check(m,ts.isMethodDeclaration(m)||ts.isGetAccessor(m)||ts.isSetAccessor(m),'unsupported class member');
                const mode=ts.isGetAccessor(m)?'g':ts.isSetAccessor(m)?'s':'v';
                const obj=has(m,K.StaticKeyword)?target:'c.get({'+target+',V("prototype")})';
                out+='c.define('+obj+','+property(m.name)+',c.function('+fn(m,env,options)+',frame,'+
                    string(m.name.text??'')+"),'"+mode+"',false,"+ts.isPrivateIdentifier(m.name)+");\n";
            }
            if (classInit) out+=classInit+'(c,frame,'+target+',{});\n';
            return out;
        }
        function statements(stmts) {
            for (const s of stmts) {
                if (ts.isVariableStatement(s)) variables(s.declarationList,true);
                else if (tag(s)) declare(s,generatedKey(s),true);
                else if (ts.isImportDeclaration(s)) {
                    const which=resolve(s), clause=s.importClause;
                    if (clause?.name) declare(s,clause.name.text,true,from(s,'default'));
                    const names=clause?.namedBindings;
                    if (names&&ts.isNamespaceImport(names)) declare(s,names.name.text,true,'c.import('+string(which)+')');
                    else for (const item of names?.elements??[]) {
                        const key=(item.propertyName??item.name).text;
                        declare(item,item.name.text,true,from(s,key),which==='judas'?key:'');
                    }
                }
            }
            let body='',exports='';
            const publish=(key,v)=>{exports+='c.define(ns,'+string(key)+','+v+');\n';};
            function live(n,key,exportName=key) {
                const data=local.get(key);
                if (data&&!data.constant) {
                    // Mutable module variables are shared live bindings.
                    exports+='c.define(ns,'+string(exportName)+',c.function([]'+params+
                        ' -> V { return slot(parent,0,'+data.index+'); },frame),\'g\');\n';
                } else publish(exportName,lookup(n,key));
            }
            for (const s of stmts) if (ts.isFunctionDeclaration(s))
                body+=lookup(s,generatedKey(s))+'=c.function('+fn(s,env)+',frame,'+string(s.name?.text??'')+');\n';
            for (const s of stmts) {
                if (ts.isImportDeclaration(s)) continue;
                if (ts.isExportDeclaration(s)) {
                    for (const item of s.exportClause.elements) {
                        const source=(item.propertyName??item.name).text;
                        if (s.moduleSpecifier) publish(item.name.text,from(s,source));
                        else live(item,source,item.name.text);
                    }
                    continue;
                }
                if (ts.isExportAssignment(s)) {
                    check(s,!s.isExportEquals,'expected ES module export');
                    body+='c.define(ns,"default",'+expr(s.expression)+');\n';
                    continue;
                }
                if (ts.isClassDeclaration(s)) body+=scoped(()=>klass(s));
                else if (!ts.isFunctionDeclaration(s)) body+=statement(s);
                if (has(s,K.ExportKeyword)) {
                    if (tag(s)) live(s,generatedKey(s),has(s,K.DefaultKeyword)?'default':generatedKey(s));
                    else if (ts.isVariableStatement(s)) for (const d of s.declarationList.declarations)
                        for (const key of bindingNames(d.name)) live(d,key);
                }
            }
            return body+exports;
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
            return 'auto '+parent+'=frame;\n[[maybe_unused]] auto frame=c.scope('+parent+','+width+');\n'+code;
        }
        function statement(s) {
            const code=emitStatement(s);
            if (ts.isBlock(s)||!code) return code;
            return 'c.at('+location(s.getStart())+');\n'+code;
        }
        function emitStatement(s) {
            if (ts.isBlock(s)) return scoped(()=>'{\n'+statements(s.statements)+'}\n');
            if (ts.isExpressionStatement(s)) return '(void)('+expr(s.expression)+');\n';
            if (ts.isVariableStatement(s)) return variables(s.declarationList);
            if (ts.isEmptyStatement(s)) return '';
            if (ts.isReturnStatement(s)) {
                check(s,!top,'return outside function');
                const value=s.expression?'canonical('+expr(s.expression)+')':'V{}';
                return hasFinally?'throw Return{'+value+'};\n':'return '+value+';\n';
            }
            if (ts.isThrowStatement(s)) return 'throw Fault{'+expr(s.expression)+'};\n';
            if (ts.isIfStatement(s)) return 'if (('+expr(s.expression)+').truth()) {\n'+statement(s.thenStatement)+'}\n'+
                (s.elseStatement?'else {\n'+statement(s.elseStatement)+'}\n':'');
            if (ts.isForOfStatement(s)) return scoped(()=>{
                const list=s.initializer;
                check(s,!s.awaitModifier&&ts.isVariableDeclarationList(list)&&list.declarations.length===1,
                    'expected synchronous for-of declaration');
                const item=list.declarations[0], loop=name(), cursor=name(), sequence=expr(s.expression);
                return '{V '+loop+'; auto '+cursor+'=c.iterator('+sequence+');\n'+
                    'while (c.advance('+cursor+','+loop+')) { c.step();\n'+iteration(s.statement,()=>{
                    variables(list,true);
                    return bind(item.name,loop)+statement(s.statement);
                })+'}}\n';
            });
            if (ts.isForStatement(s)) return scoped(()=>'{\n'+iteration(s,fresh=>{
                const init=s.initializer;
                let out='';
                if (init&&ts.isVariableDeclarationList(init)) {
                    variables(init,true);
                    out+=variables(init);
                } else if (init) out+='(void)('+expr(init)+');\n';
                const rebind=fresh?'frame=c.nextIteration(frame)':'';
                if (fresh) out+=rebind+';\n';
                const update=s.incrementor?'(void)('+expr(s.incrementor)+')':'';
                return out+'for (;'+(s.condition?'('+expr(s.condition)+').truth()':'true')+';'+
                    [rebind,update].filter(Boolean).join(',')+') { c.step();\n'+statement(s.statement)+'}\n';
            })+'}\n');
            if (ts.isWhileStatement(s)) return 'while (('+expr(s.expression)+').truth()) { c.step();\n'+
                iteration(s.statement,()=>statement(s.statement))+'}\n';
            if (ts.isContinueStatement(s)||ts.isBreakStatement(s)) {
                check(s,!s.label,'labelled branch');
                return ts.isBreakStatement(s)?'break;\n':'continue;\n';
            }
            if (ts.isTryStatement(s)) {
                if (s.finallyBlock) hasFinally=true;
                let result=statement(s.tryBlock);
                if (s.catchClause) result=scoped(()=>{
                    const caught=name(),variable=s.catchClause.variableDeclaration;
                    let bindError='';
                    if (variable) {
                        for (const key of bindingNames(variable.name)) declare(variable,key);
                        bindError=bind(variable.name,'c.caught('+caught+')');
                    }
                    return 'try '+result+'catch ([[maybe_unused]] const Fault &'+caught+') {\n'+bindError+
                        statement(s.catchClause.block)+'}\n';
                });
                if (s.finallyBlock) {
                    const after=statement(s.finallyBlock);
                    result='try {\n'+result+'} catch (...) {\n'+after+' throw; }\n'+after;
                }
                return result;
            }
            check(s,false,'unsupported statement '+K[s.kind]);
        }
        let body='';
        if (top) {
            body='V ns=c.make();\n'+statements(node.statements)+'return ns;\n';
        } else {
            if (!arrow) {
                declare(node,'$this',true);
                body+=lookup(node,'$this')+'=self;\n';
            }
            for (const [i,p] of (node.parameters??[]).entries()) {
                for (const key of bindingNames(p.name)) declare(p,key);
                let arg='arg(args,'+i+')';
                if (p.dotDotDotToken) arg='c.array(List(args.begin()+std::min<size_t>('+i+',args.size()),args.end()))';
                if (p.initializer) arg='('+arg+'.none()?'+expr(p.initializer)+':'+arg+')';
                body+=bind(p.name,arg);
            }
            if (opts.initializeBeforeBody) body+=opts.initializeBeforeBody+'(c,parent,self,{});\n';
            if (opts.initialize) {
                for (const field of opts.initialize) {
                    body+='c.define(self,'+property(field.name)+','+(field.initializer?expr(field.initializer):'V{}')+
                        ",'v',"+!ts.isPrivateIdentifier(field.name)+','+ts.isPrivateIdentifier(field.name)+');\n';
                }
            } else {
                body+=ts.isBlock(node.body)?statements(node.body.statements):'return canonical('+expr(node.body)+');\n';
            }
            if (hasFinally) body='struct Return { V value; };\ntry {\n'+body+'} catch (const Return &r) { return r.value; }\n';
            body+='return {};\n';
        }
        parts.push('static V '+id+params+' {\n[[maybe_unused]] auto frame=c.scope(parent,'+count+');\n'+
            temps.join('\n')+'\nc.at('+location(node.getStart())+');\n'+body+'}');
        return id;
    }
    const main=fn(record.unit);
    return {main,source:parts.join('\n'),imports:[...dependencies]};
}

function makeRecord(id,relative,filename,source) {
    const file=unit(filename,source);
    const cls=file.statements.some(s=>ts.isClassDeclaration(s)&&has(s,K.DefaultKeyword));
    return {id,path:relative,unit:file,source,cls,exports:exported(file)};
}
const library=makeRecord('','judas','judas',librarySource());
export function compileLibrary() {
    const code=emitModule(library,new Map([['judas',library]]),'lib');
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
function emitProject(registry) {
    const fragments=[],entries=[],modules=[];
    for (const rec of registry.values()) {
        if (rec===library) continue;
        const code=emitModule(rec,registry,'module'+fragments.length);
        rec.imports=code.imports;
        fragments.push(code.source);
        entries.push('{'+literal(rec.id)+','+literal(rec.path)+',std::string_view('+literal(rec.source)+','+
            Buffer.byteLength(rec.source)+'),'+code.main+',{'+code.imports.map(literal).join(',')+'}}');
        modules.push({path:rec.path,kind:rec.cls?'class':'module',status:'supported',profile:'objects'});
    }
    const visiting=new Set(), visited=new Set(['judas']);
    function visit(record) {
        if (visited.has(record.path)) return;
        check(record.unit,!visiting.has(record.path),'cyclic dependency '+record.path);
        visiting.add(record.path);
        for (const name of record.imports) visit(registry.get(name));
        visiting.delete(record.path);
        visited.add(record.path);
    }
    for (const record of registry.values()) visit(record);
    const source=preamble+fragments.join('\n')+'\nconst std::vector<Module> &projectModules(){\n'+
        'static const std::vector<Module> all={\n'+entries.join(',\n')+'\n};\nreturn all;\n}\n}\n';
    return {source,modules};
}
if (path.resolve(process.argv[1])===fileURLToPath(import.meta.url)) {
    const [input,out,flag,tool]=process.argv.slice(2);
    const exporter=flag==='--project'?tool:flag;
    try {
        const source=input==='--library'?compileLibrary():compileObjects(input,exporter).source;
        if (!fs.existsSync(out)||read(out)!==source) fs.writeFileSync(out,source);
    } catch (e) {
        console.error(e.message);
        if (!e.message.includes('native-only:')) console.error(e.stack);
        process.exitCode=1;
    }
}
