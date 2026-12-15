// Build only repository-owned probes. Player, Play and mod compilers never
// receive the option to access the raw dispatcher.
import fs from 'node:fs';
import {compileBindingProbes} from '../scripts/native_objects.mjs';
fs.writeFileSync(process.argv[2],compileBindingProbes(process.argv.slice(3)));
