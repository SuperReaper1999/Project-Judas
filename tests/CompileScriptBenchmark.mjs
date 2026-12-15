import {writeFileSync, readFileSync} from 'node:fs';
import {compileExamples} from '../scripts/native_objects.mjs';
const {run}=await import('data:text/javascript;base64,'+readFileSync('tests/ScriptBenchmark.js').toString('base64'));

const {source}=compileExamples(['tests/ScriptBenchmark.js']);
writeFileSync(process.argv[2],source+'\ndouble expectedResult() { return '+run()+'; }\n');
