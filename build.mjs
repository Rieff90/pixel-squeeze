// Build-time only: node build.mjs <path-to-zig>. Runtime needs only the emitted WASM.
import { spawnSync } from 'node:child_process';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
const root = fileURLToPath(new URL('.', import.meta.url));
const zig = process.argv[2];
if (!zig) throw new Error('Usage: node build.mjs <zig executable>');
for (const name of ['filter', 'deflate']) {
  const initialMemory = name === 'deflate' ? 134217728 : 33554432;
  const result = spawnSync(zig, ['cc', '-target', 'wasm32-freestanding', '-O3', '-msimd128', '-fno-builtin', '-nostdlib', `${root}${name}.c`, '-Wl,--no-entry', '-Wl,--export-memory', '-Wl,--export=__heap_base', `-Wl,--initial-memory=${initialMemory}`, '-Wl,--max-memory=268435456', '-Wl,--strip-all', '-o', `${root}${name}.wasm`], { encoding: 'utf8', timeout: 180000 });
  if (result.error || result.status !== 0) throw new Error(`${name}: ${result.error ?? result.stderr}`);
  const bytes = readFileSync(`${root}${name}.wasm`), mod = new WebAssembly.Module(bytes);
  const imports = WebAssembly.Module.imports(mod);
  if (imports.length) throw new Error(`Unexpected WASM imports: ${JSON.stringify(imports)}`);
  console.log(JSON.stringify({ name, bytes: bytes.length, imports: imports.length }));
}
