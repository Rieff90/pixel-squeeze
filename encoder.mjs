import { readFileSync } from 'node:fs';
import { constants, deflateSync } from 'node:zlib';
import { readInput, writePng } from './codec.mjs';
import { formsOf } from './forms.mjs';
import { optimalCompress } from './compression.mjs';

const module = new WebAssembly.Module(readFileSync(new URL('./filter.wasm', import.meta.url)));
if (WebAssembly.Module.imports(module).length) throw new Error('Filter WASM must be self-contained');
const { exports: kernel } = new WebAssembly.Instance(module, {});
const base = (Number(kernel.__heap_base.value) + 63) & ~63;
export function filter(samples, width, height, bpp, mode) {
  const stride = width * bpp, size = height * (stride + 1);
  if (stride > 8192 || samples.length !== stride * height || mode < 0 || mode > 9) throw new Error('Filter dimensions or mode');
  const output = (base + samples.length + 63) & ~63;
  const end = output + size;
  if (end > kernel.memory.buffer.byteLength) kernel.memory.grow(Math.ceil((end - kernel.memory.buffer.byteLength) / 65536));
  new Uint8Array(kernel.memory.buffer, base, samples.length).set(samples);
  kernel.filter_image(base, width, height, bpp, mode, output);
  // A copy keeps the result independent of the next use of shared WASM scratch memory.
  return Buffer.from(new Uint8Array(kernel.memory.buffer, output, size));
}
export function encode(rgba, width, height, { trace = null } = {}) {
  const candidates = [];
  let winner = null;
  const weigh = (candidate, z, stage, strategy) => {
    const { form, mode } = candidate;
    const bytes = 57 + z.length + (form.palette ? 12 + form.palette.length : 0) + (form.alpha ? 12 + form.alpha.length : 0);
    if (trace) trace({ form: form.label, mode, strategy, stage, bytes });
    if (!winner || bytes < winner.bytes) winner = { ...candidate, strategy, stage, bytes, z };
    return bytes;
  };
  const forms = formsOf(rgba);
  const hasGrey = forms.some(form => form.type === 0 || form.type === 4);
  const hasPalette = forms.some(form => form.type === 3);
  for (const form of forms) {
    // A grey channel is already a one-byte palette index without PLTE overhead.
    if (hasGrey && form.type === 3) continue;
    const modes = form.type === 3 ? [0, 5, 8] : hasPalette ? [0, 5, 8] : [0, 1, 2, 4, 5, 6, 7, 8, 9];
    for (const mode of modes) {
      const raw = filter(form.samples, width, height, form.bpp, mode);
      const z = deflateSync(raw, { level: 6, memLevel: 8 });
      const candidate = { form, mode, raw };
      candidate.screenBytes = weigh(candidate, z, 'screen', constants.Z_DEFAULT_STRATEGY);
      candidates.push(candidate);
    }
  }
  candidates.sort((a, b) => a.screenBytes - b.screenBytes);
  // Refine two screens; optimal-parse the runner-up only when its size is within 4%.
  const finalists = candidates.slice(0, 2);
  for (const candidate of finalists) {
    candidate.refinedBytes = Infinity;
    for (const strategy of [constants.Z_DEFAULT_STRATEGY, constants.Z_FILTERED]) {
      const bytes = weigh(candidate, deflateSync(candidate.raw, { level: 9, memLevel: 9, strategy }), 'zlib9', strategy);
      candidate.refinedBytes = Math.min(candidate.refinedBytes, bytes);
    }
  }
  finalists.sort((a, b) => a.refinedBytes - b.refinedBytes);
  for (const candidate of finalists) {
    if (candidate.refinedBytes * 100 > finalists[0].refinedBytes * 104) continue;
    weigh(candidate, optimalCompress(candidate.raw, { block: candidate.form.bpp === 1 && !candidate.form.palette ? 65536 : 262144, iterations: 3, budget: 192 }), 'optimal', 0);
  }
  const png = writePng(width, height, winner.form, winner.z);
  return { png, winner };
}
export function encodeInput(bytes, options) {
  const { rgba, width, height } = readInput(bytes);
  return encode(rgba, width, height, options);
}
