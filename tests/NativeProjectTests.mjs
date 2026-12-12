// Exercise the real exporter registry, including additions which aren't
// visible to a depfile from the previous build.
import assert from 'node:assert/strict';
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const build = path.resolve(process.argv[2]);
const dir = fs.mkdtempSync(path.join(build, 'project-test-'));
const game = path.join(dir, 'game');
const assets = path.join(game, 'Assets');
const cpp = path.join(dir, 'game.cpp');
function compile() {
    execFileSync(process.execPath, [path.join(root, 'scripts/compile_judasjs.mjs'),
        path.join(game, 'Delivery.judasproj'), cpp, '--project', path.join(build, 'judas_export')],
        {stdio: 'pipe'});
    return fs.readFileSync(cpp, 'utf8');
}
try {
    fs.cpSync(path.join(root, 'projects/native_delivery'), game, {recursive: true});
    const baseline = compile();
    assert.equal(baseline.match(/static double helper\d+\(/g)?.length, 1);
    assert.equal(baseline.match(/static const Program program\{/g)?.length, 2);
    const extra = path.join(assets, 'extra.js');
    fs.writeFileSync(extra, 'export default class Extra { update() {} }');
    assert.equal(compile(), baseline); // no sidecar yet
    const meta = extra + '.judasmeta';
    fs.writeFileSync(meta, 'JudasAssetMeta 1\nid "0123456789abcdef0123456789abcdef"\ntype script\nsource "Assets/extra.js"\n');
    assert.throws(compile, /extra\.js:1:\d+: native-only:/);
    fs.copyFileSync(path.join(assets, 'guide.js'), extra); // same class name, different asset ID
    const expanded = compile();
    assert.equal(expanded.match(/static const Program program\{/g)?.length, 3);
    assert.equal(expanded.match(/static double helper\d+\(/g)?.length, 1);
    fs.unlinkSync(meta);
    assert.equal(compile(), baseline);
    const steering = path.join(assets, 'steering.js');
    fs.appendFileSync(steering, '\n// Revised helper\n');
    assert.notEqual(compile(), baseline);
    fs.unlinkSync(steering + '.judasmeta');
    assert.throws(compile, /expected registered scalar helper/);
    console.log('PASS registry additions, removals, strict diagnostics and shared dependency identity');
} finally {
    fs.rmSync(dir, {recursive: true, force: true});
}
