// Lossless colour reductions. Palette words are explicitly unsigned RGBA keys.
const keyOf = (r, g, b, a) => (r | g << 8 | b << 16 | a << 24) >>> 0;

function paletteForm(rgba, entries, label) {
  const lookup = new Map();
  const palette = Buffer.alloc(entries.length * 3);
  let alphaLength = 0;
  for (let i = 0; i < entries.length; i++) {
    const e = entries[i];
    lookup.set(e.key, i);
    palette[i * 3] = e.r; palette[i * 3 + 1] = e.g; palette[i * 3 + 2] = e.b;
    if (e.a !== 255) alphaLength = i + 1;
  }
  const alpha = alphaLength ? Buffer.from(entries.slice(0, alphaLength).map(e => e.a)) : null;
  const samples = Buffer.allocUnsafe(rgba.length / 4);
  for (let i = 0, j = 0; i < rgba.length; i += 4, j++) {
    const idx = lookup.get(keyOf(rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]));
    if (idx === undefined) throw new Error('Palette lookup failed');
    samples[j] = idx;
  }
  return { type: 3, bpp: 1, samples, palette, alpha, label };
}
export function formsOf(rgba) {
  let opaque = true, grey = true, binaryAlpha = true, transparent = -1, oneTransparent = true;
  let counts = new Map();
  for (let i = 0; i < rgba.length; i += 4) {
    const r = rgba[i], g = rgba[i + 1], b = rgba[i + 2], a = rgba[i + 3];
    if (r !== g || r !== b) grey = false;
    if (a !== 255) {
      opaque = false;
      if (a !== 0) binaryAlpha = false;
      const rgb = r << 16 | g << 8 | b;
      if (transparent < 0) transparent = rgb;
      else if (transparent !== rgb) oneTransparent = false;
    }
    if (counts) {
      const key = keyOf(r, g, b, a), item = counts.get(key);
      if (item) item.count++;
      else if (counts.size < 256) counts.set(key, { r, g, b, a, key, count: 1, first: counts.size });
      else counts = null;
    }
  }
  let keyed = !opaque && binaryAlpha && oneTransparent;
  if (keyed) for (let i = 0; i < rgba.length; i += 4) {
    if (rgba[i + 3] === 255 && (rgba[i] << 16 | rgba[i + 1] << 8 | rgba[i + 2]) === transparent) { keyed = false; break; }
  }
  const forms = [];
  if (counts) {
    const entries = [...counts.values()];
    const alphaFirst = (a, b) => (a.a === 255) - (b.a === 255) || a.a - b.a;
    const orderings = [
      ['palette-count', entries.slice().sort((a, b) => alphaFirst(a, b) || b.count - a.count || a.key - b.key)],
      ['palette-luma', entries.slice().sort((a, b) => alphaFirst(a, b) || (299 * a.r + 587 * a.g + 114 * a.b) - (299 * b.r + 587 * b.g + 114 * b.b) || a.key - b.key)],
      ['palette-first', entries.slice().sort((a, b) => alphaFirst(a, b) || a.first - b.first)],
    ];
    const seen = new Set();
    for (const [label, order] of orderings) {
      const signature = order.map(e => e.key).join(',');
      if (!seen.has(signature)) { forms.push(paletteForm(rgba, order, label)); seen.add(signature); }
    }
  }
  let type, bpp, alpha = null;
  if (grey) {
    type = opaque || keyed ? 0 : 4; bpp = type === 0 ? 1 : 2;
    if (keyed) alpha = Buffer.from([0, transparent & 255]);
  } else {
    type = opaque || keyed ? 2 : 6; bpp = type === 2 ? 3 : 4;
    if (keyed) alpha = Buffer.from([0, transparent >>> 16, 0, transparent >>> 8 & 255, 0, transparent & 255]);
  }
  // Keep the direct representation even for palette images: PNG filters can make it competitive.
  const samples = type === 6 ? rgba : Buffer.allocUnsafe(rgba.length / 4 * bpp);
  if (type !== 6) for (let i = 0, j = 0; i < rgba.length; i += 4) {
    samples[j++] = rgba[i];
    if (type === 2) { samples[j++] = rgba[i + 1]; samples[j++] = rgba[i + 2]; }
    else if (type === 4) samples[j++] = rgba[i + 3];
  }
  forms.push({ type, bpp, samples, palette: null, alpha, label: `channels-${type}` });
  return forms;
}
