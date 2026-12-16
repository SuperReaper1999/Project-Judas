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

// Preserve the exact JSON text. Re-parsing changes integer precision,
// property ordering, escapes and other observable serialization details.
const fixture=file=>JSON.parse(fs.readFileSync(new URL('compiled_language/'+file,import.meta.url)));
const observations=new Map(Object.entries(fixture('observations.json')));
const contracts=new Map(Object.entries(fixture('migration_expectations.json')));
const count=contracts.size;
const expected=modules.map(({path:file},i)=>names[i].map(name=>{
    const stem=path.basename(file,'.js');
    if (stem==='CompiledSurface') return JSON.stringify(fixture('standard_library.json'));
    const key=stem+'.'+name, answer=observations.get(key);
    if (!observations.delete(key)||typeof answer!=='string') throw Error('missing observation '+key);
    JSON.parse(answer);
    if (!contracts.has(key)) return answer;
    const pair=contracts.get(key);
    contracts.delete(key);
    if (answer!==JSON.stringify(pair.mixed)) throw Error('invalid historical contract '+key);
    return JSON.stringify(pair.native);
}));
if (observations.size||contracts.size)
    throw Error('unused observations '+[...observations.keys(),...contracts.keys()].join(', '));
fs.appendFileSync(process.argv[2],
    '\nstd::vector<std::vector<std::string>> compiledExpectations() {\n    return {\n'+
    expected.map(group=>'        {'+group.map(value=>JSON.stringify(value)).join(',')+'}').join(',\n')+
    '\n    };\n}\nsize_t migrationContractCount() { return '+count+'; }\n');

// These additional local-calendar answers came from the pre-retirement
// runner in each zone. Preserve full result strings, including UTC offsets.
const dates=modules.findIndex(({path:file})=>path.basename(file)==='dates.js');
const calendar=fixture('calendar.json');
const zones=['UTC','America/New_York'];
if (dates<0||Object.keys(calendar).length!==zones.length) throw Error('missing calendar control');
const extra=zones.map(zone=>{
    const row=calendar[zone];
    if (!row||Object.keys(row).length!==names[dates].length) throw Error('invalid calendar for '+zone);
    return [zone,...names[dates].map(name=>{
        const result=row[name];
        if (typeof result!=='string') throw Error('missing '+zone+' result for '+name);
        JSON.parse(result);
        return result;
    })];
});
fs.appendFileSync(process.argv[2],
    '\nstd::vector<std::vector<std::string>> calendarExpectations() {\n    return {\n'+
    extra.map(row=>'        {'+row.map(x=>JSON.stringify(x)).join(',')+'}').join(',\n')+
    '\n    };\n}\n');
