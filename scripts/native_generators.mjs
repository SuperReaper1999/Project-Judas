// Generators and async helpers share suspension points. The
// pinned TypeScript emitter supplies labelled blocks and jumps, with helpers
// imported by name. They bind to engine C++ routines at build time. No tslib
// module, JS helper source or evaluator is packaged in the game.
import {SourceMap} from 'node:module';

import {optionalPrivate} from './native_classes.mjs';

const sources=new WeakMap();
const asyncFunctions=new WeakSet();
export const loweredAsyncFunction=node=>asyncFunctions.has(node);
const resumes=new WeakSet(),loweredGenerators=new WeakSet(),asyncGenerators=new WeakSet();
export const asyncGeneratorFunction=node=>asyncGenerators.has(node);
export const generatorFunction=node=>!!node.asteriskToken||loweredGenerators.has(node);
export const resumeBlock=node=>resumes.has(node);
export function sourcePosition(file,pos) {
    const loc=file.getLineAndCharacterOfPosition(pos);
    const remap=sources.get(file);
    return remap?remap(loc):loc;
}

export function suspendable(ts,node,check,instance=false,reserved=[]) {
    const parent=node.getSourceFile();
    const body=node.body, start=body.getStart();
    const loc=sourcePosition(parent,start);
    const asynchronous=!!node.modifiers?.some(m=>m.kind===ts.SyntaxKind.AsyncKeyword);
    const expression=!ts.isBlock(body);
    const line='export '+(asynchronous?'async ':'')+'function'+(node.asteriskToken?'*':'')+' __body__() '+
        (expression?'{return (':'');
    // Parse the original signature normally. This keeps arity, internal
    // function names, captures, defaults and destructuring in the usual path.
    const code=line+body.getText()+(expression?');}':'');
    const used=new Set(reserved), privateNames=new Map();
    const preserved=new Map();
    function reserveNames(n) {
        if (ts.isIdentifier(n)) used.add(n.text);
        ts.forEachChild(n,reserveNames);
    }
    reserveNames(body);
    // The wrapper lacks the enclosing class and the ES5 pass lowers arrows.
    // Thread lexical access through ordinary computed references so the
    // suspension transform retains receivers and evaluation order. These
    // identifiers become engine-owned slots, never global lookups.
    function unique(s) {
        while (used.has(s)||code.includes(s)) s+='$';
        used.add(s);
        return s;
    }
    const alias=unique('$judasArguments'), home=unique('$judasHome'), key=unique('$judasSuper');
    const stages=[],toKey=unique('$judasToKey');
    let needsHome=false,needsKey=false;
    const capture=context=>file=>{
        const f=context.factory;
        const id=(text,n)=>ts.setTextRange(f.createIdentifier(text),n);
        function privateKey(n) {
            if (!privateNames.has(n.text)) privateNames.set(n.text,unique('$judasPrivate'+privateNames.size));
            return id(privateNames.get(n.text),n);
        }
        // The ES5 emitter would split a nested class into tslib calls and
        // bind a nested method's super to the surrounding generator. Put
        // complete expressions aside during suspension lowering. Reinsert
        // their ASTs before printing so source maps and the ordinary native
        // class/closure machinery still apply.
        function preserve(n,visit,ownArguments) {
            // Only heritage, computed names and ordinary object values
            // may suspend the surrounding generator. Do not descend into
            // method bodies, fields or static blocks.
            let stop=0;
            function mark(child) {
                if (ts.isYieldExpression(child)||ts.isAwaitExpression(child)) stop=Math.max(stop,child.end);
                if (ts.isFunctionLike(child)||ts.isPropertyDeclaration(child)||
                    ts.isClassStaticBlockDeclaration(child)) {
                    if (child.name&&ts.isComputedPropertyName(child.name)) mark(child.name);
                    return;
                }
                ts.forEachChild(child,mark);
            }
            mark(n);
            // Before the last such yield, stage immediate evaluations in
            // order, including any observable ToPropertyKey conversions.
            const sequence=[];
            function take(expr,key=false) {
                const value=visit(expr);
                if (expr.pos>=stop) return value;
                const temp=unique('$judasStage'+stages.length);
                stages.push(f.createVariableDeclaration(temp));
                if (key) needsKey=true;
                const init=key?f.createCallExpression(id(toKey,expr),undefined,[value]):value;
                sequence.push(f.createAssignment(id(temp,expr),init));
                return id(temp,expr);
            }
            function computed(name) {
                return ts.isComputedPropertyName(name)?f.updateComputedPropertyName(name,take(name.expression,true)):name;
            }
            function member(child) {
                if (ts.isHeritageClause(child)) return ts.visitEachChild(child,
                    t=>f.updateExpressionWithTypeArguments(t,take(t.expression),t.typeArguments),context);
                if (ts.isPropertyAssignment(child)) {
                    if (!ts.isComputedPropertyName(child.name))
                        return f.updatePropertyAssignment(child,child.name,take(child.initializer));
                    const prop=take(child.name.expression);
                    const value=take(child.initializer);
                    // Convert after the value as in the ordinary emitter.
                    // If the value is unstaged the final literal does this.
                    if (child.initializer.pos<stop) {
                        needsKey=true;
                        sequence.push(f.createAssignment(prop,
                            f.createCallExpression(id(toKey,child.name),undefined,[prop])));
                    }
                    return f.updatePropertyAssignment(child,f.updateComputedPropertyName(child.name,prop),value);
                }
                if (ts.isShorthandPropertyAssignment(child)) {
                    if (!stop) return visit(child);
                    const value=!ownArguments&&child.name.text==='arguments'?id(alias,child.name):child.name;
                    return f.createPropertyAssignment(child.name,take(value));
                }
                if (ts.isSpreadAssignment(child)) {
                    if (child.getStart()>=stop) return visit(child);
                    // Snapshot enumerable properties before suspension.
                    const value=f.createObjectLiteralExpression([child]);
                    return f.updateSpreadAssignment(child,take(ts.setTextRange(value,child)));
                }
                if (!child.name||!ts.isComputedPropertyName(child.name)) return child;
                return ts.visitEachChild(child,p=>p===child.name?computed(p):p,context);
            }
            const expr=ts.isClassDeclaration(n)?ts.setTextRange(
                f.createClassExpression(undefined,n.name,undefined,n.heritageClauses,n.members),n):n;
            const restored=ts.visitEachChild(expr,member,context);
            const key=unique('$judasExpression'+preserved.size);
            preserved.set(key,restored);
            let token=id(key,n);
            if (sequence.length) token=f.createParenthesizedExpression(f.createCommaListExpression([...sequence,token]));
            if (!ts.isClassDeclaration(n)) return token;
            const init=f.createVariableDeclaration(n.name,undefined,undefined,token);
            return ts.setTextRange(f.createVariableStatement(undefined,
                f.createVariableDeclarationList([init],ts.NodeFlags.Let)),n);
        }
        function rewrite(n,ownArguments=false) {
            const inner=ownArguments||(ts.isFunctionLike(n)&&!ts.isArrowFunction(n));
            const visit=child=>rewrite(child,inner);
            if (ts.isClassLike(n)||ts.isObjectLiteralExpression(n)&&n.properties.some(p=>
                ts.isMethodDeclaration(p)||ts.isGetAccessor(p)||ts.isSetAccessor(p)))
                return preserve(n,visit,ownArguments);
            if (!inner&&ts.isShorthandPropertyAssignment(n)&&n.name.text==='arguments')
                return f.createPropertyAssignment(n.name,id(alias,n.name));
            if (!inner&&ts.isIdentifier(n)&&n.text==='arguments'&&n.parent?.name!==n)
                return id(alias,n);
            if (ts.isPropertyAccessExpression(n)&&ts.isPrivateIdentifier(n.name)) {
                const obj=visit(n.expression), prop=privateKey(n.name);
                return ts.setTextRange(ts.isOptionalChain(n)?
                    f.createElementAccessChain(obj,n.questionDotToken,prop):f.createElementAccessExpression(obj,prop),n);
            }
            if (ts.isPrivateIdentifier(n)) return privateKey(n);
            if ((ts.isElementAccessExpression(n)||ts.isPropertyAccessExpression(n))&&
                    n.expression.kind===ts.SyntaxKind.SuperKeyword) {
                needsHome=true;
                const ref=id(home,n.expression);
                const base=instance?f.createPropertyAccessExpression(ref,'prototype'):ref;
                const prop=n.name?f.createStringLiteral(n.name.text):visit(n.argumentExpression);
                const target=f.createCallExpression(id(key,n.expression),undefined,[prop,base]);
                return ts.setTextRange(f.createElementAccessExpression(f.createThis(),target),n);
            }
            return ts.visitEachChild(n,visit,context);
        }
        const wrapper=file.statements[0];
        if (!ts.isFunctionDeclaration(wrapper)||!wrapper.body) return file;
        let block=rewrite(wrapper.body);
        if (stages.length) block=f.updateBlock(block,[
            f.createVariableStatement(undefined,f.createVariableDeclarationList(stages)),...block.statements]);
        const updated=f.updateFunctionDeclaration(wrapper,wrapper.modifiers,wrapper.asteriskToken,
            wrapper.name,wrapper.typeParameters,wrapper.parameters,wrapper.type,block);
        return f.updateSourceFile(file,[updated]);
    };
    const restore=context=>file=>{
        function visit(n) {
            if (ts.isIdentifier(n)&&preserved.has(n.text))
                return ts.visitEachChild(preserved.get(n.text),visit,context);
            return ts.visitEachChild(n,visit,context);
        }
        return preserved.size?visit(file):file;
    };
    const result=ts.transpileModule(code,{
        transformers:{before:[capture],after:[restore]},
        fileName:'suspend.js',reportDiagnostics:true,
        compilerOptions:{allowJs:true,target:ts.ScriptTarget.ES5,module:ts.ModuleKind.ESNext,
            importHelpers:true,noEmitHelpers:true,downlevelIteration:true,sourceMap:true,removeComments:true}
    });
    const diagnostic=result.diagnostics?.find(d=>d.category===ts.DiagnosticCategory.Error&&!optionalPrivate(ts,d));
    if (diagnostic) check(node,false,ts.flattenDiagnosticMessageText(diagnostic.messageText,' '));
    const map=new SourceMap(JSON.parse(result.sourceMapText));
    const file=ts.createSourceFile(parent.fileName,result.outputText,ts.ScriptTarget.Latest,true,ts.ScriptKind.JS);
    sources.set(file,p=>{
        const entry=map.findEntry(p.line,p.character);
        if (entry.originalLine===undefined||entry.originalLine<0) return loc;
        return {line:loc.line+entry.originalLine,character:Math.max(0,entry.originalColumn+
            (entry.originalLine?0:loc.character-line.length))};
    });
    const supported=['__asyncGenerator','__asyncDelegator','__await','__asyncValues','__awaiter','__generator','__values','__read','__spreadArray','__rest','__assign',
        '__addDisposableResource','__disposeResources'];
    const helpers=new Map();
    let block;
    for (const decl of file.statements) {
        if (ts.isImportDeclaration(decl)&&decl.moduleSpecifier.text==='tslib') {
            for (const binding of decl.importClause.namedBindings.elements) {
                const name=(binding.propertyName??binding.name).text;
                check(node,supported.includes(name),'unsupported generator transform '+name);
                helpers.set(binding.name.text,'generator.'+name.slice(2));
            }
        } else if (ts.isFunctionDeclaration(decl)&&decl.name.text==='__body__') block=decl.body;
        else check(node,false,'unexpected generator transform');
    }
    check(node,block&&helpers.size&&!file.parseDiagnostics.length,'could not lower generator body');
    // The emitted resume callback receives the hidden suspension frame.
    // An authored arguments reference still belongs to the generator.
    function visit(n) {
        if (ts.isCallExpression(n)&&ts.isIdentifier(n.expression)&&
            helpers.get(n.expression.text)==='generator.generator'&&ts.isFunctionExpression(n.arguments[1])) {
            resumes.add(n.arguments[1]);
            // The transform can introduce nested generators for a captured
            // loop binding, or lower a nested authored generator. Recover
            // the owning function by the private helper, never its name.
            let owner=n.parent;
            while (owner&&!ts.isFunctionLike(owner)) owner=owner.parent;
            if (owner) loweredGenerators.add(owner);
        }
        // Nested async functions have lost their async modifier at this
        // point. Recover the callable kind without lowering the body twice.
        if (ts.isCallExpression(n)&&ts.isIdentifier(n.expression)) {
            const helper=helpers.get(n.expression.text);
            if (helper==='generator.asyncGenerator'||helper==='generator.awaiter') {
                let owner=n.parent;
                while (owner&&!ts.isFunctionLike(owner)) owner=owner.parent;
                if (owner) (helper==='generator.awaiter'?asyncFunctions:asyncGenerators).add(owner);
            }
        }
        ts.forEachChild(n,visit);
    }
    visit(block);
    if (needsKey) helpers.set(toKey,'generator.propertyKey');
    if (needsHome) helpers.set(key,'generator.superKey');
    return {block,helpers,alias,privateNames,home:needsHome?home:null};
}
