import path from 'node:path';
// Resolve a single registered superclass without rewriting either source.
// Derived and base methods retain independent lexical imports.
export function resolveBase(ts, cls, project, check) {
    const file = cls.getSourceFile(), clauses = cls.heritageClauses;
    const type = clauses[0].types[0]?.expression;
    check(cls,project && !file.parseDiagnostics.length && clauses.length === 1 &&
        clauses[0].token === ts.SyntaxKind.ExtendsKeyword && clauses[0].types.length === 1 &&
        type && ts.isIdentifier(type) && cls.modifiers?.length === 2 &&
        cls.modifiers[0].kind === ts.SyntaxKind.ExportKeyword &&
        cls.modifiers[1].kind === ts.SyntaxKind.DefaultKeyword,
        'expected a registered default base class in a project export');
    const services = [];
    let spec, schema;
    for (const s of file.statements) {
        if (s === cls) continue;
        if (ts.isImportDeclaration(s) && ts.isStringLiteral(s.moduleSpecifier)) {
            if (s.moduleSpecifier.text === 'judas') services.push(s);
            else {
                check(s,!spec && s.importClause?.name?.text === type.text && !s.importClause.namedBindings &&
                    !s.attributes && /^\.\/[A-Za-z0-9_-]+\.js$/.test(s.moduleSpecifier.text),
                    'expected one default class import from a sibling');
                spec = s.moduleSpecifier.text;
            }
        } else {
            check(s,!schema && ts.isExportDeclaration(s) && s.moduleSpecifier &&
                ts.isStringLiteral(s.moduleSpecifier) && !s.attributes && s.exportClause &&
                ts.isNamedExports(s.exportClause) && s.exportClause.elements.length === 1 &&
                s.exportClause.elements[0].name.text === 'properties' && !s.exportClause.elements[0].propertyName,
                'expected properties re-export from base module');
            schema = s.moduleSpecifier.text;
        }
    }
    const base = spec && project.get(path.resolve(path.dirname(file.fileName),spec));
    check(cls,base?.cls && !base.failure && !base.cls.heritageClauses && (!schema || schema === spec),
        'expected registered non-derived base and matching properties module');
    const ctor = cls.members.find(ts.isConstructorDeclaration);
    const step = cls.members.find(m => ts.isMethodDeclaration(m) && ts.isIdentifier(m.name) && m.name.text === 'fixedUpdate');
    check(cls,ctor && step && cls.members.length === 2 && !step.modifiers && !step.asteriskToken,
        'expected derived constructor and fixedUpdate');
    for (const fn of [ctor,step]) {
        const arg = fn.parameters[0], first = fn.body?.statements[0], call = first?.expression;
        check(fn,fn.parameters.length === 1 && !arg.initializer && !arg.dotDotDotToken &&
            ts.isIdentifier(arg.name) && first && ts.isExpressionStatement(first) &&
            ts.isCallExpression(call) && !call.questionDotToken && call.arguments.length === 1 &&
            ts.isIdentifier(call.arguments[0]) && call.arguments[0].text === arg.name.text &&
            (fn === ctor ? call.expression.kind === ts.SyntaxKind.SuperKeyword :
                ts.isPropertyAccessExpression(call.expression) && !call.expression.questionDotToken &&
                call.expression.expression.kind === ts.SyntaxKind.SuperKeyword && call.expression.name.text === 'fixedUpdate'),
            'expected leading super call forwarding the parameter');
    }
    return {cls,base,services,spec,schema,ctor,step,name:type.text};
}
