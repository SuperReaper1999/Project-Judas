// Optional developer tooling only. Never downloads packages or searches old build caches.
import path from 'node:path';
import {createRequire} from 'node:module';
import {fileURLToPath} from 'node:url';

export function loadTypeScript(explicit, environment = process.env) {
  return findCompiler(explicit, environment, false);
}

// A warm editor cache needs the identity of the parser, without starting it.
export function typeScriptPath() {
  return findCompiler(undefined, process.env, true);
}

function findCompiler(explicit, environment, resolveOnly) {
  const require = createRequire(import.meta.url);
  const requested = explicit || environment.JUDAS_TYPESCRIPT;
  const candidates = requested ? [requested.startsWith('.') ? path.resolve(requested) : requested] : [
    'typescript',
    path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../tools/verification/node_modules/typescript'),
  ];
  const errors = [];
  for (const candidate of candidates) {
    try {
      if (resolveOnly) return require.resolve(candidate);
      const ts = require(candidate);
      if (typeof ts.createProgram !== 'function' || typeof ts.createSourceFile !== 'function')
        throw new Error('not a TypeScript compiler module');
      return ts;
    } catch (error) {
      errors.push(`${candidate}: ${error.message.split('\n')[0]}`);
    }
  }
  throw new Error('The JudasJS compiler could not find the TypeScript parser. ' +
    'Install the pinned parser with npm ci --prefix tools/verification, or set ' +
    'JUDAS_TYPESCRIPT / --typescript to an installed TypeScript module. ' +
    'Exported standalone games do not require the parser. ' + errors.join('\n'));
}
