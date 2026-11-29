#include <stdint.h>

// Integer arguments only; the atanh series avoids any imported math library in freestanding WASM.
static double log2_count(uint32_t n) {
  if (n < 2) return 0;
  uint32_t e = 31u - (uint32_t)__builtin_clz(n);
  double m = (double)n / (double)(1u << e);
  double z = (m - 1.0) / (m + 1.0), z2 = z * z;
  return (double)e + 2.8853900817779268 * z * (1.0 + z2 * (1.0/3.0 + z2 * (1.0/5.0 + z2 * (1.0/7.0 + z2/9.0))));
}

#define MAX_ROW 8192
static uint8_t trial[5][MAX_ROW];
static uint16_t seen[65536];
static uint16_t stamp = 0;

static inline uint8_t paeth(int a, int b, int c) {
  int p = a + b - c;
  int pa = p > a ? p - a : a - p;
  int pb = p > b ? p - b : b - p;
  int pc = p > c ? p - c : c - p;
  if (pa <= pb && pa <= pc) return (uint8_t)a;
  return pb <= pc ? (uint8_t)b : (uint8_t)c;
}

static void filter_one(int type, const uint8_t *cur, const uint8_t *prev, uint32_t n, uint32_t bpp, uint8_t *out) {
  for (uint32_t i = 0; i < n; i++) {
    int a = i >= bpp ? cur[i - bpp] : 0;
    int b = prev ? prev[i] : 0;
    int c = prev && i >= bpp ? prev[i - bpp] : 0;
    int pred = type == 0 ? 0 : type == 1 ? a : type == 2 ? b : type == 3 ? ((a + b) >> 1) : paeth(a, b, c);
    out[i] = (uint8_t)(cur[i] - pred);
  }
}

static uint32_t pair_cost(const uint8_t *row, uint32_t n) {
  if (++stamp == 0) {
    for (uint32_t i = 0; i < 65536; i++) seen[i] = 0;
    stamp = 1;
  }
  uint32_t distinct = 0;
  for (uint32_t i = 1; i < n; i++) {
    uint32_t pair = ((uint32_t)row[i - 1] << 8) | row[i];
    if (seen[pair] != stamp) { seen[pair] = stamp; distinct++; }
  }
  return distinct;
}

static uint32_t minsum_cost(const uint8_t *row, uint32_t n) {
  uint32_t sum = 0;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t v = row[i];
    sum += v < 128 ? v : 256 - v;
  }
  return sum;
}

static double entropy_cost(const uint8_t *row, uint32_t n) {
  uint32_t hist[256] = {0};
  for (uint32_t i = 0; i < n; i++) hist[row[i]]++;
  double total = (double)n * log2_count(n);
  for (uint32_t i = 0; i < 256; i++) if (hist[i] > 1) total -= (double)hist[i] * log2_count(hist[i]);
  return total;
}

// A bounded LZ77 estimate for filter selection. Chosen rows form the dictionary; each trial has
// its own short chain, so evaluating one filter cannot contaminate the next filter's score.
static int32_t lz_head[65536], lz_chain[32768], local_head[65536], local_chain[MAX_ROW + 1];
static uint32_t local_stamp[65536], local_epoch;
static uint32_t hash3(const uint8_t *p) { return ((uint32_t)p[0] * 251u * 251u + (uint32_t)p[1] * 251u + p[2]) & 65535; }
static uint32_t match_len(const uint8_t *a, const uint8_t *b, uint32_t n) {
  uint32_t i = 0;
  while (i + 8 <= n) { uint64_t x, y; __builtin_memcpy(&x, a + i, 8); __builtin_memcpy(&y, b + i, 8); if (x != y) break; i += 8; }
  while (i < n && a[i] == b[i]) i++;
  return i;
}
static double lz_cost(uint8_t *all, uint32_t at, uint32_t n, uint32_t mode) {
  uint32_t hist[256] = {0};
  if (mode == 9) for (uint32_t i = 0; i < n; i++) hist[all[at + i]]++;
  double literal[256];
  for (uint32_t i = 0; i < 256; i++) literal[i] = mode == 9 ? 1.0 + log2_count(n + 256) - log2_count(hist[i] + 1) : 8.0;
  if (++local_epoch == 0) { for (uint32_t i = 0; i < 65536; i++) local_stamp[i] = 0; local_epoch = 1; }
  double cost = 0;
  uint32_t p = 0;
  while (p < n) {
    uint32_t len = 2, distance = 0, max = n - p < 258 ? n - p : 258;
    if (max >= 3) {
      uint32_t h = hash3(all + at + p);
      int32_t q = local_stamp[h] == local_epoch ? local_head[h] : -1;
      for (uint32_t steps = 0; q >= 0 && steps < 12; steps++) {
        if (all[at + q + len - 1] == all[at + p + len - 1]) {
          uint32_t k = match_len(all + at + p, all + at + q, max);
          if (k > len) { len = k; distance = p - q; if (k == max) break; }
        }
        q = local_chain[q];
      }
      if (len < max) {
        q = lz_head[h];
        for (uint32_t steps = 0; q >= 0 && at + p - (uint32_t)q <= 32768 && steps < 24; steps++) {
          if (all[q + len - 1] == all[at + p + len - 1]) {
            uint32_t k = match_len(all + at + p, all + q, max);
            if (k > len) { len = k; distance = at + p - q; if (k == max) break; }
          }
          int32_t next = lz_chain[q & 32767]; if (next >= q) break; q = next;
        }
      }
    }
    uint32_t used = 1;
    if (len >= 3) {
      uint32_t lextra = len <= 10 ? 0 : len == 258 ? 0 : (31u - __builtin_clz(len - 3)) - 2;
      uint32_t dextra = distance <= 4 ? 0 : (31u - __builtin_clz(distance - 1)) - 1;
      double match = (len == 258 ? 3.0 : 5.0) + 3.0 + lextra + dextra;
      if (match < literal[all[at + p]] * len) { cost += match; used = len; }
      else cost += literal[all[at + p]];
    } else cost += literal[all[at + p]];
    for (uint32_t i = p; i < p + used && i + 2 < n; i++) {
      uint32_t h = hash3(all + at + i);
      local_chain[i] = local_stamp[h] == local_epoch ? local_head[h] : -1;
      local_stamp[h] = local_epoch; local_head[h] = i;
    }
    p += used;
  }
  return cost;
}

// mode 0..4: fixed PNG filter; 5: minsum; 6: distinct pairs; 7: entropy;
// 8/9: bounded LZ77 cost with fixed/estimated literal costs and a committed 32 KiB dictionary.
__attribute__((export_name("filter_image")))
void filter_image(uint32_t samples_ptr, uint32_t width, uint32_t height, uint32_t bpp, uint32_t mode, uint32_t out_ptr) {
  const uint8_t *samples = (const uint8_t *)(uintptr_t)samples_ptr;
  uint8_t *out = (uint8_t *)(uintptr_t)out_ptr;
  uint32_t stride = width * bpp;
  if (mode >= 8) for (uint32_t i = 0; i < 65536; i++) lz_head[i] = -1;
  for (uint32_t y = 0; y < height; y++) {
    const uint8_t *cur = samples + (uint64_t)y * stride;
    const uint8_t *prev = y ? cur - stride : 0;
    uint8_t *dst = out + (uint64_t)y * (stride + 1);
    uint32_t best_type = mode <= 4 ? mode : 0;
    double best = 1e100;
    if (mode > 4) {
      for (uint32_t t = 0; t < 5; t++) {
        filter_one(t, cur, prev, stride, bpp, trial[t]);
        double cost;
        if (mode >= 8) {
          dst[0] = t;
          for (uint32_t i = 0; i < stride; i++) dst[i + 1] = trial[t][i];
          cost = lz_cost(out, y * (stride + 1), stride + 1, mode);
        } else cost = mode == 5 ? (double)minsum_cost(trial[t], stride)
                          : mode == 6 ? (double)pair_cost(trial[t], stride)
                                      : entropy_cost(trial[t], stride);
        if (cost < best) { best = cost; best_type = t; }
      }
    }
    dst[0] = (uint8_t)best_type;
    if (mode <= 4) filter_one(best_type, cur, prev, stride, bpp, dst + 1);
    else for (uint32_t i = 0; i < stride; i++) dst[i + 1] = trial[best_type][i];
    if (mode >= 8) {
      uint32_t at = y * (stride + 1), end = at + stride + 1;
      for (uint32_t p = at; p + 2 < end; p++) {
        uint32_t h = hash3(out + p);
        lz_chain[p & 32767] = lz_head[h];
        lz_head[h] = p;
      }
    }
  }
}
