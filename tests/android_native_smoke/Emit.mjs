import fs from 'node:fs';
import {compileExamples} from '../../scripts/native_objects.mjs';

const [input, output] = process.argv.slice(2);
fs.writeFileSync(output, compileExamples([input]).source);
