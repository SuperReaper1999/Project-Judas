// Only the body of a synchronous generator needs suspension points. The
// pinned TypeScript emitter supplies labelled blocks and jumps, with helpers
// imported by name. They bind to engine C++ routines at build time. No tslib
// module, JS helper source or evaluator is packaged in the game.
import {SourceMap} from 'node:module';

import {optionalPrivate} from './native_classes.mjs';

const sources=new WeakMap();
const resumes=new WeakSet();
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
    const line='export function* __body__() ';
    // Parse the original signature normally. This keeps arity, internal
    // function names, captures, defaults and destructuring in the usual path.
    const code=line+body.getText();
    const used=new Set(reserved), privateNames=new Map();
    function validate(n,otherHome=false,otherClass=false) {
        if (ts.isFunctionLike(n))
            check(n,!n.modifiers?.some(m=>m.kind===ts.SyntaxKind.AsyncKeyword),'asynchronous functions are unsupported');
        if (ts.isIdentifier(n)) used.add(n.text);
        if (n.kind===ts.SyntaxKind.SuperKeyword)
            check(n,!otherHome,'super in a nested method inside a generator is unsupported');
        if (ts.isPrivateIdentifier(n))
            check(n,!otherClass,'private names in a nested class inside a generator are unsupported');
        const home=otherHome||ts.isMethodDeclaration(n)||ts.isGetAccessor(n)||ts.isSetAccessor(n)||ts.isClassLike(n);
        ts.forEachChild(n,child=>validate(child,home,otherClass||ts.isClassLike(n)));
    }
    validate(body);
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
    let needsHome=false;
    const capture=context=>file=>{
        const f=context.factory;
        const id=(text,n)=>ts.setTextRange(f.createIdentifier(text),n);
        function privateKey(n) {
            if (!privateNames.has(n.text)) privateNames.set(n.text,unique('$judasPrivate'+privateNames.size));
            return id(privateNames.get(n.text),n);
        }
        function rewrite(n,ownArguments=false) {
            const inner=ownArguments||(ts.isFunctionLike(n)&&!ts.isArrowFunction(n));
            const visit=child=>rewrite(child,inner);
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
        const updated=f.updateFunctionDeclaration(wrapper,wrapper.modifiers,wrapper.asteriskToken,
            wrapper.name,wrapper.typeParameters,wrapper.parameters,wrapper.type,rewrite(wrapper.body));
        return f.updateSourceFile(file,[updated]);
    };
    const result=ts.transpileModule(code,{
        transformers:{before:[capture]},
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
    const supported=['__generator','__values','__read','__spreadArray','__rest','__assign',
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
            helpers.get(n.expression.text)==='generator.generator'&&ts.isFunctionExpression(n.arguments[1]))
            resumes.add(n.arguments[1]);
        ts.forEachChild(n,visit);
    }
    visit(block);
    if (needsHome) helpers.set(key,'generator.superKey');
    return {block,helpers,alias,privateNames,home:needsHome?home:null};
}
