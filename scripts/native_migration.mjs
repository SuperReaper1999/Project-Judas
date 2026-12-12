// Rank compiler diagnostics separately from potential later blockers.
// Identical files can resolve different imports, so never reuse an acceptance result.
import {createHash} from 'node:crypto';

export function inspectMigration(ts, file, aliases, partial, callbacks) {
    const findings = [];
    function note(node, feature) {
        const pos = file.getLineAndCharacterOfPosition(node.getStart(file));
        findings.push({feature,line:pos.line+1,column:pos.character+1});
    }
    function visit(node) {
        if (ts.isPropertyAccessExpression(node) && ts.isIdentifier(node.expression) &&
            aliases.has(node.expression.text)) {
            const symbol = aliases.get(node.expression.text) + '.' + node.name.text;
            if (!partial.has(symbol)) note(node,'unverified API ' + symbol);
        }
        if (ts.isMethodDeclaration(node) && !callbacks.has(node.name.getText(file)))
            note(node,'other method ' + node.name.getText(file));
        if (ts.isVariableDeclaration(node) && !node.initializer && ts.isVariableDeclarationList(node.parent) &&
            (node.parent.flags & ts.NodeFlags.Let)) note(node,'uninitialized let');
        if (ts.isForOfStatement(node)) note(node,'for of');
        if (ts.isTryStatement(node)) note(node,'try');
        if (ts.isSwitchStatement(node)) note(node,'switch');
        if (ts.isClassDeclaration(node) && node.heritageClauses) note(node,'inheritance');
        if (ts.isBinaryExpression(node) && ts.isElementAccessExpression(node.left) &&
            node.operatorToken.kind === ts.SyntaxKind.EqualsToken) note(node,'indexed assignment');
        if (ts.isIfStatement(node) && node.elseStatement) note(node,'if/else');
        ts.forEachChild(node,visit);
    }
    visit(file);
    return {sha256:createHash('sha256').update(file.text).digest('hex'), findings};
}

export function rankMigration(projects) {
    const files = projects.flatMap(p => p.modules.filter(m => m.status !== 'supported')
        .map(m => ({...m,project:p.project})));
    function groups(keys) {
        const map = new Map();
        for (const file of files) for (const key of new Set(keys(file))) {
            if (!map.has(key)) map.set(key,[]);
            map.get(key).push(file);
        }
        return [...map].map(([key,group]) => ({
            key, modules:group.length, distinctSources:new Set(group.map(m => m.sha256)).size,
            projects:new Set(group.map(m => m.project)).size,
            files:group.map(({project,path}) => ({project,path}))
        })).sort((a,b) => b.modules-a.modules || b.projects-a.projects || a.key.localeCompare(b.key));
    }
    const sources = groups(m => [m.sha256]);
    return {blocked:files.length, distinctSources:sources.length,
        duplicates:sources.filter(g => g.modules > 1),
        firstErrors:groups(m => [m.diagnostic?.split('native-only: ').at(-1) || 'unknown']),
        review:groups(m => m.findings.map(f => f.feature))};
}

// Compare by registered path. Equal totals can conceal unrelated losses.
export function compareMigration(previous,current) {
    function index(report) {
        const result = new Map();
        for (const p of report.projects.slice(0,report.summary.bundledProjects))
            for (const m of p.modules) result.set(JSON.stringify([p.project,m.path]),m);
        return result;
    }
    const before = index(previous), after = index(current);
    const changes = {accepted:[],regressions:[],removed:[],added:[],changedDiagnostics:[]};
    for (const id of new Set([...before.keys(),...after.keys()])) {
        const a = before.get(id), b = after.get(id);
        const [project,path] = JSON.parse(id);
        const item = {project,path,previous:a?.diagnostic,current:b?.diagnostic};
        if (!a) changes.added.push(item);
        else if (!b) changes.removed.push(item);
        else if (a.status !== b.status)
            changes[b.status === 'supported' ? 'accepted' : 'regressions'].push(item);
        else if (a.diagnostic !== b.diagnostic) changes.changedDiagnostics.push(item);
    }
    return changes;
}
