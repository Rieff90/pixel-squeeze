// Minimal PNG transport for the contest's stored RGBA input.
// The independent make.fun decoder is used by the external test runner.
import { inflateSync } from 'node:zlib';

const signature = Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]);
const table = new Uint32Array(256);
for (let n = 0; n < 256; n++) {
  let c = n;
  for (let k = 0; k < 8; k++) c = c & 1 ? (c >>> 1) ^ 0xedb88320 : c >>> 1;
  table[n] = c >>> 0;
}
function crc(bytes) {
  let c = 0xffffffff;
  for (const b of bytes) c = table[(c ^ b) & 255] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}
function chunk(type, data) {
  const out = Buffer.alloc(data.length + 12);
  out.writeUInt32BE(data.length, 0);
  out.write(type, 4, 4, 'ascii');
  out.set(data, 8);
  out.writeUInt32BE(crc(out.subarray(4, data.length + 8)), data.length + 8);
  return out;
}
export function readInput(bytes) {
  bytes = Buffer.from(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (!bytes.subarray(0, 8).equals(signature)) throw new Error('PNG signature');
  let width = 0, height = 0;
  const streams = [];
  for (let at = 8; at + 12 <= bytes.length;) {
    const n = bytes.readUInt32BE(at);
    const type = bytes.toString('ascii', at + 4, at + 8);
    if (at + n + 12 > bytes.length) throw new Error('Truncated PNG');
    const data = bytes.subarray(at + 8, at + 8 + n);
    if (type === 'IHDR') {
      width = data.readUInt32BE(0); height = data.readUInt32BE(4);
      if (n !== 13 || data[8] !== 8 || data[9] !== 6 || data[10] || data[11] || data[12]) throw new Error('Expected RGBA8 noninterlaced input');
    } else if (type === 'IDAT') streams.push(data);
    at += n + 12;
  }
  if (!width || !height || !streams.length) throw new Error('Missing input image');
  const stride = width * 4;
  const raw = inflateSync(Buffer.concat(streams), { maxOutputLength: (stride + 1) * height });
  if (raw.length !== (stride + 1) * height) throw new Error('Input row count');
  const rgba = Buffer.allocUnsafe(stride * height);
  for (let y = 0; y < height; y++) {
    const off = y * (stride + 1);
    if (raw[off] !== 0) throw new Error('Contest input must use filter zero');
    rgba.set(raw.subarray(off + 1, off + stride + 1), y * stride);
  }
  return { width, height, rgba };
}
export function writePng(width, height, form, zlib) {
  const hdr = Buffer.alloc(13);
  hdr.writeUInt32BE(width, 0); hdr.writeUInt32BE(height, 4);
  hdr[8] = 8; hdr[9] = form.type;
  const parts = [signature, chunk('IHDR', hdr)];
  if (form.palette) parts.push(chunk('PLTE', form.palette));
  if (form.alpha) parts.push(chunk('tRNS', form.alpha));
  parts.push(chunk('IDAT', zlib), chunk('IEND', Buffer.alloc(0)));
  return Buffer.concat(parts);
}
