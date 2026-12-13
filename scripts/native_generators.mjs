// Only the body of a synchronous generator needs suspension points. The
// pinned TypeScript emitter supplies labelled blocks and jumps, with helpers
// imported by name. They bind to engine C++ routines at build time. No tslib
// module, JS helper source or evaluator is packaged in the game.
import {SourceMap} from 'node:module';

const sources=new WeakMap();
const resumes=new WeakSet();
export const resumeBlock=node=>resumes.has(node);
export function sourcePosition(file,pos) {
    const loc=file.getLineAndCharacterOfPosition(pos);
    const remap=sources.get(file);
    return remap?remap(loc):loc;
}

export function suspendable(ts,node,check) {
    const parent=node.getSourceFile();
    const body=node.body, start=body.getStart();
    const loc=sourcePosition(parent,start);
    const line='export function* __body__() ';
    // Parse the original signature normally. This keeps arity, internal
    // function names, captures, defaults and destructuring in the usual path.
    const code=line+body.getText();
    function validate(n) {
        check(n,!ts.isPrivateIdentifier(n)&&n.kind!==ts.SyntaxKind.SuperKeyword,
            'private names and super inside a generator are unsupported');
        if (ts.isFunctionLike(n))
            check(n,!n.modifiers?.some(m=>m.kind===ts.SyntaxKind.AsyncKeyword),'asynchronous functions are unsupported');
        ts.forEachChild(n,validate);
    }
    validate(body);
    // ES5 lowering also replaces arrows with ordinary functions. Capture
    // arguments before that pass so nested arrows see the generator call,
    // while an ordinary nested function still gets its own arguments.
    let alias='$judasArguments';
    while (code.includes(alias)) alias+='$';
    const capture=context=>file=>{
        const f=context.factory;
        const replacement=n=>ts.setTextRange(f.createIdentifier(alias),n);
        function rewrite(n) {
            if (ts.isFunctionLike(n)&&!ts.isArrowFunction(n)) return n;
            if (ts.isShorthandPropertyAssignment(n)&&n.name.text==='arguments')
                return f.createPropertyAssignment(n.name,replacement(n.name));
            if (ts.isIdentifier(n)&&n.text==='arguments'&&n.parent?.name!==n)
                return replacement(n);
            return ts.visitEachChild(n,rewrite,context);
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
    const diagnostic=result.diagnostics?.find(d=>d.category===ts.DiagnosticCategory.Error);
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
    return {block,helpers,alias};
}
