// Emit the same exported function list as prove_language.py. Leave scenes,
// cross-module linking and the judas import to the real player comparison.
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileExamples} from '../scripts/native_objects.mjs';

const files=fs.readFileSync(process.argv[3],'utf8').trimEnd().split(/\r?\n/);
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

// These cases have distinct, exact answers on the migration VM and in
// ECMAScript. Never derive either expectation from a live runtime.
const contracts=JSON.parse(fs.readFileSync(new URL('compiled_language/migration_expectations.json',import.meta.url)));
const pairs=[];
for (const [key,values] of Object.entries(contracts)) {
    const [stem,name]=key.split('.');
    const i=modules.findIndex(m=>path.basename(m.path)===stem+'.js');
    if (i<0||!names[i].includes(name)||key!==stem+'.'+name)
        throw Error('missing independent migration example '+key);
    const literal=value=>JSON.stringify(JSON.stringify(value));
    pairs.push('    if (file=='+JSON.stringify(modules[i].path)+' && name=='+JSON.stringify(name)+
        ') return {'+literal(values.native)+','+literal(values.mixed)+'};');
}
fs.appendFileSync(process.argv[2],
    '\nstd::vector<std::string> migrationContract(const std::string &file,const std::string &name) {\n'+
    pairs.join('\n')+'\n    return {};\n}\n');
fs.appendFileSync(process.argv[2],'size_t migrationContractCount() { return '+pairs.length+'; }\n');
