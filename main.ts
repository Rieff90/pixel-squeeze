import { mkdirSync, readFileSync, readdirSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { encodeInput } from './encoder.mjs';

// Environment overrides only locate the local grader's mounted directories, as in the kit starter.
const input = process.argv[2] ?? process.env.MAKEFUN_INPUT_DIR ?? '/input';
const output = process.argv[3] ?? process.env.MAKEFUN_OUTPUT_DIR ?? '/output';
for (const id of readdirSync(input).sort()) {
  const source = readFileSync(join(input, id, 'image.png'));
  const { png } = encodeInput(source);
  mkdirSync(join(output, id), { recursive: true });
  writeFileSync(join(output, id, 'image.png'), png);
}
