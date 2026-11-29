import { readFileSync } from 'node:fs';
const module = new WebAssembly.Module(readFileSync(new URL('./deflate.wasm', import.meta.url)));
if (WebAssembly.Module.imports(module).length) throw new Error('Compressor must be self-contained');
const { exports: wasm } = new WebAssembly.Instance(module, {});
export function optimalCompress(raw, { block = 32768, iterations = 2, budget = 64 } = {}) {
  if (raw.length > 4200000) throw new Error('Compressor input exceeds its workspace');
  new Uint8Array(wasm.memory.buffer, wasm.input_ptr(), raw.length).set(raw);
  const n = wasm.compress(raw.length, block, iterations, budget);
  if (!n || n > raw.length * 2 + 4096) throw new Error('Compression failed');
  return Buffer.from(new Uint8Array(wasm.memory.buffer, wasm.output_ptr(), n));
}
