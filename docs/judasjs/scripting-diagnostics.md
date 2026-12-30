# Find the failing script instance

Record the scene, entity, slot and callback at the first error. Reproduce with one script enabled and check the data rules below before debugging later failures.

[Full-world save warnings](../SCRIPT_DEBUGGING.md#check-a-full-world-save-before-playing)
are authoring advice. They never fault a slot or appear in `scripts.faults()`.

`scripts.faults()` returns a detached snapshot of currently faulted script slots,
newest first, at most 128 records. Each `ScriptFault` contains `entity`, `slot`,
`asset` (asset ID), `callback`, `message`, and `truncated`. Text fields are limited
to 4096 UTF-8 bytes; `truncated` identifies a shortened message. Full native
records remain available in the editor's script diagnostics and stderr.

An exception in `onUI` faults that entire owning script slot, just like an
exception in another callback. Its later callbacks do not run. Other slots
continue. The query does not clear faults, restart scripts, or resume execution
at an unsafe point. A deliberately reloaded or destroyed slot disappears from
this active snapshot.

The editor displays a persistent, noninteractive fault banner with the source,
callback, message and first stack line. Experimental and Debug runtimes enable
it by default. For standalone diagnostics use `JUDAS_SCRIPT_FAULT_OVERLAY=1`;
`0` disables the runtime banner. Editor Play explicitly enables it. The banner
does not intercept input, pause the world or replace detailed diagnostics.

```js
import {scripts, console} from 'judas';
for (const fault of scripts.faults()) {
  console.log(`${fault.entity}/${fault.slot} ${fault.callback}: ${fault.message}`);
}
```

A faulty script cannot report its own fault from callbacks that no longer run.
Use another healthy script or the editor. Keep save/quit UI in a small dedicated
slot if it needs to remain available independently of gameplay failures.

## Data rules

`scripts.rule(expression, ...inputs)` evaluates a small formula supplied at
runtime, for example by a scene's string property. It returns a finite number,
a Boolean, or an error string. **Never test the result by truthiness.** An
error string would pass that check. Compare a decision with `true` and validate
prices against the game's own range and rounding rules before spending coins.

```js
import {scripts} from 'judas';

export function canBuy(rule, open, stock, coins, price) {
  return scripts.rule(rule, open, stock, coins, price) === true;
}

canBuy('$0 && $1 > 0 && $2 >= $3', true, 3, 5, 2); // true
scripts.rule('($0 - $1) * $2', 3, 1, 2); // 4
```

Each call reads at most 512 bytes of formula text and eight positional inputs
(`$0` through `$7`). Supply primitive finite numbers or Booleans. Every
supplied input is checked, including unused ones. Literals are `true`, `false`
and one to nine decimal digits. Pass fractional values as inputs or use
division. Space, tab, CR and LF separate tokens. Parentheses group expressions.
Operators from strongest to weakest are

1. unary `!` and unary `-`
2. `*` and `/`
3. `+` and `-`
4. `<`, `<=`, `>`, `>=`
5. `==` and `!=` for two values of the same type
6. `&&`
7. `||`

Binary operators associate left. Arithmetic and ordering require numbers.
Logical operators require Booleans and evaluate both sides, so even
`false && (1 / 0 > 0)` returns `"division-by-zero"`. There is no coercion,
name lookup, property access, assignment, function call or script execution.
The parser stops at the first error it detects. Calls share no evaluation state.

| Error string | Meaning |
| --- | --- |
| `syntax` | Empty, incomplete, unsupported or trailing text |
| `type` | Wrong argument or operand type |
| `missing-input` | A single-digit slot has no supplied value |
| `limit` | More than 512 bytes, eight inputs, nine digits in a literal, 64 unary and binary operators combined, or 24 nested parser calls below the root (groups, unary operands and binary right operands) |
| `nonfinite` | Nonfinite number supplied or produced |
| `division-by-zero` | Division by positive or negative zero |

Run `python3 -B projects/native_delivery/Tests/prove_data_rule.py build NEW_EVIDENCE_DIR`
against a Linux build with `judas` and `judas_export`. The fixture uses scene
properties for a shop's price and purchase condition, then checks the same
purchases and rejected inputs again after reloading the scene.
