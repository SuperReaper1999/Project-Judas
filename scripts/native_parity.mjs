import {bodyAccess,bodyCommands} from './native_body_access.mjs';
// Run from the repository root. Coverage tests compiler acceptance, not runtime behaviour.
import {inspectMigration,rankMigration,compareMigration} from './native_migration.mjs';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import {execFileSync} from 'node:child_process';
import {loadTypeScript} from './typescript_tooling.mjs';

const args = process.argv.slice(2);
const baseline = args.find(a => a.startsWith('--baseline='))?.slice(11);
const previous = baseline && JSON.parse(fs.readFileSync(baseline,'utf8'));
const verify = args.includes('--verify');
const [exporter, output, ...extras] = args.filter(arg => arg !== '--verify' && !arg.startsWith('--baseline='));
if (!output) throw Error('usage: node scripts/native_parity.mjs BUILD/judas_export report.json [--verify] [--baseline=OLD.json] [PROJECT...]');
const node = (...args) => execFileSync(process.execPath, args, {encoding:'utf8'});
node('scripts/native_bindings.mjs','--check');
const validation = JSON.parse(node('scripts/check_judasjs_api.mjs'));
const api = JSON.parse(fs.readFileSync('docs/judasjs/api-inventory.json'));
const ts = loadTypeScript();
const partial = new Set(['input.axis','input.held','input.pressed','input.released',
    'world.entity','signals.subscribe','signals.emit','Entity.children','Entity.transform',
    'world.setView','world.clearView','Entity.valid','Entity.presentedTransform',
    'Entity.character','Character.state','Character.velocity','Character.supported','Character.supportNormal',
    'Character.supportVelocity','Character.actualDisplacement','Character.gravity','Character.up',
    'Character.accelerate','world.fluidSample',
    'Entity.velocity','Entity.wheel','Entity.powertrain','Wheel.settings','Entity.body2D',
    'Entity.sprite','Entity.spriteAnimation','Entity.setSpriteAnimation',
    'session.get','session.set','Entity.renderVisible','physics.cast2D','Entity.pointVelocity','Entity.setSprite','physics.raycast','physics.sphereCast','physics.gravity','Entity.setKinematicVelocity',
    'console.log','Entity.scriptState','ui.get','ui.quit','input.pointerCapture','scenes.reload','scenes.load',
    'saves.busy','saves.status','saves.load','saves.save','UIDocument.get','UIDocument.modal',
    'UIDocument.enabled','UIDocument.visible','UIDocument.focus','UIElement.text','UIElement.visible','UIElement.enabled']);
for (const {name} of bodyCommands) partial.add('Entity.' + name);
for (const key of bodyAccess.keys()) partial.add('Entity.' + key);
const callbacks = new Set(['start','restore','fixedUpdate','update','presentationUpdate',
    'onTriggerEnter','onCollisionEnter','onSignal','uiUpdate','onUI','destroy']);
const symbols = new Map(api.symbols.map(s => [s.symbol, s]));
for (const name of partial) if (!symbols.has(name)) throw Error('unknown API ' + name);
for (const name of callbacks) if (!api.callbacks.includes(name)) throw Error('unknown callback ' + name);

function usage(filename) {
    const file = ts.createSourceFile(filename, fs.readFileSync(filename,'utf8'), ts.ScriptTarget.Latest, true, ts.ScriptKind.JS);
    const aliases = new Map(), members = new Set(), methods = new Set();
    for (const stmt of file.statements) {
        if (!ts.isImportDeclaration(stmt) || stmt.moduleSpecifier.text !== 'judas') continue;
        for (const item of stmt.importClause?.namedBindings?.elements ?? [])
            aliases.set(item.name.text, (item.propertyName ?? item.name).text);
    }
    function visit(e) {
        if (ts.isPropertyAccessExpression(e) && ts.isIdentifier(e.expression) && aliases.has(e.expression.text))
            members.add(aliases.get(e.expression.text) + '.' + e.name.text);
        if (ts.isMethodDeclaration(e) && api.callbacks.includes(e.name.getText(file)))
            methods.add(e.name.getText(file));
        ts.forEachChild(e, visit);
    }
    visit(file);
    return {...inspectMigration(ts,file,aliases,partial,callbacks), members:[...members].sort(), methods:[...methods].sort()};
}

const bundled = fs.readdirSync('projects',{withFileTypes:true})
    .filter(entry => entry.isDirectory())
    .flatMap(entry => {
        const folder = path.join('projects',entry.name);
        return fs.readdirSync(folder).filter(name => name.endsWith('.judasproj'))
            .map(name => path.join(folder,name));
    }).sort();
if (!bundled.length) throw Error('no bundled projects found');
const projects = [];
const temp = fs.mkdtempSync(path.join(os.tmpdir(),'judas-parity-'));
try {
    const report = path.join(temp,'coverage.json');
    const manifest = path.join(temp,'projects.json');
    const requests = [...bundled, ...extras].map((project,i) =>
        ({project, checkCpp:verify && i < bundled.length}));
    fs.writeFileSync(manifest,JSON.stringify(requests));
    node('scripts/compile_judasjs.mjs',manifest,report,'--coverage-batch',exporter);
    const results = JSON.parse(fs.readFileSync(report));
    if (results.length !== requests.length) throw Error('incomplete coverage batch');
    for (const [i,{project,checkCpp:check}] of requests.entries()) {
        const result = results[i];
        if (result.project !== project) throw Error('unexpected coverage project ' + result.project);
        if (check && result.supported) {
            result.cppCheck = 'definitions';
            if (!result.blocked && result.modules.some(m => m.kind === 'class')) {
                const generated = path.join(temp,'project.cpp');
                node('scripts/compile_judasjs.mjs',project,generated,'--project',exporter);
                execFileSync(process.env.CXX || 'c++',['-std=c++17','-Isrc','-fsyntax-only',generated],{stdio:'inherit'});
                result.cppCheck = 'strict-project';
            }
        }
        for (const module of result.modules)
            Object.assign(module, usage(path.join(path.dirname(project),module.path)));
        projects.push(result);
        console.log(project, result.supported + '/' + result.registered);
    }
} finally { fs.rmSync(temp,{recursive:true}); }
const modules = projects.flatMap(p => p.modules);
const count = (field,name) => modules.filter(m => m[field].includes(name)).length;
const status = (set,name) => set.has(name) ? 'partial' : 'unverified';
const bundledModules = projects.slice(0,bundled.length).flatMap(p => p.modules);
const summary = {bundledProjects:bundled.length, registered:bundledModules.length,
    accepted:bundledModules.filter(m => m.status === 'supported').length,
    complete:projects.slice(0,bundled.length).filter(p => p.registered && !p.blocked).map(p => p.project)};
console.log(summary);
const migration = rankMigration(projects.slice(0,bundled.length));
console.log('Blocked modules:',migration.blocked,'distinct sources:',migration.distinctSources);
for (const group of migration.firstErrors.slice(0,8))
    console.log(group.modules,'modules across',group.projects,'projects:',group.key);
const result = {validation, summary, projects, migration,
    symbols:api.symbols.map(({symbol,native,reference}) => ({symbol,native,reference,
        status:status(partial,symbol), directModules:count('members',symbol)})),
    callbacks:api.callbacks.map(name => ({name,status:status(callbacks,name), modules:count('methods',name)})),
    registeredOperations:api.nativeOperations};
if (previous) {
    result.changes = compareMigration(previous,result);
    for (const [name,items] of Object.entries(result.changes)) console.log(name,items.length);
    if (result.changes.regressions.length || result.changes.removed.length) process.exitCode = 1;
}
fs.writeFileSync(output, JSON.stringify(result,null,2)+'\n');

if (verify) {
    const build = path.dirname(path.resolve(exporter));
    for (const test of ['NativeBinding','NativeMigration','NativeMath','NativeJudasJS','NativeBuffer']) {
        const inputs = test === 'NativeMigration' ? [build,output] : [build];
        execFileSync(process.execPath, ['tests/' + test + 'Tests.mjs', ...inputs], {stdio:'inherit'});
    }
}
