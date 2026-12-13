// Emit the same exported function list as prove_language.py. Leave scenes,
// cross-module linking and the judas import to the real player comparison.
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileExamples} from '../scripts/native_objects.mjs';

const folder=fileURLToPath(new URL('compiled_language/',import.meta.url));
const files=fs.readdirSync(folder).filter(name=>name.endsWith('.js')).sort().map(name=>path.join(folder,name));
files.push(fileURLToPath(new URL('CompiledSurface.js',import.meta.url)));
const {source,modules}=compileExamples(files);
const names=modules.map(({path:file})=>{
    if (path.basename(file).startsWith('_')) return [];
    const exported=[...fs.readFileSync(file,'utf8').matchAll(/^export function (\w+)\(/gm)].map(m=>m[1]);
    if (!exported.length) throw Error('no test exports in '+file);
    return exported;
});
fs.writeFileSync(process.argv[2],source+
    '\nstd::vector<std::vector<std::string>> compiledExamples() {\n    return {\n'+
    names.map(group=>'        {'+group.map(name=>JSON.stringify(name)).join(',')+'}').join(',\n')+
    '\n    };\n}\n');
