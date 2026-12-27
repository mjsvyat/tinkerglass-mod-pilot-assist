/* The formats: RFC 1950-1952 (deflate, zlib, gzip), PNG, Mapbox Vector Tile 2.1. All sizes come from the net: nothing is taken for granted.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#include "pack.h"

#include <stdlib.h>
#include <string.h>

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

/* ---- the file ------------------------------------------------------------ */

int pa_pack_open(pa_pack *p, const uint8_t *b, size_t size) {
    memset(p, 0, sizeof *p);
    if (size < 32 || memcmp(b, "PAMAP1\0", 8)) return -1;
    const uint32_t n = le32(b + 28);
    if (n > PA_PACK_TILES || 32 + (size_t)n * 24 > size) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const size_t off = le32(b + 32 + i * 24 + 16), len = le32(b + 32 + i * 24 + 20);
        if (off > size || len > size - off) return -1;
    }
    *p = (pa_pack){ .b = b, .size = size, .lat = (int32_t)le32(b + 8), .lon = (int32_t)le32(b + 12), .near_m = le32(b + 16), .far_m = le32(b + 20), .when = le32(b + 24), .n = (int)n };
    if (p->lat < -850000000 || p->lat > 850000000 || p->lon < -1800000000 || p->lon > 1800000000) return -1;
    return p->near_m && p->near_m <= 100000 && p->far_m && p->far_m <= 100000 ? 0 : -1;
}

const uint8_t *pa_pack_find(const pa_pack *p, int kind, int z, int x, int y, size_t *len) {
    for (int i = 0; i < p->n; i++) {
        const uint8_t *e = p->b + 32 + (size_t)i * 24;
        if (le32(e) != (uint32_t)kind || le32(e + 4) != (uint32_t)z || le32(e + 8) != (uint32_t)x || le32(e + 12) != (uint32_t)y) continue;
        *len = le32(e + 20);
        return p->b + le32(e + 16);
    }
    return NULL;
}

/* ---- deflate ------------------------------------------------------------- */

#define FAST 10
typedef struct { uint16_t fast[1 << FAST], count[16], sym[288]; } codes;        /* fast: length << 12 | symbol; 0: longer than FAST bits */
typedef struct { const uint8_t *p, *end; uint32_t bits; int have, bad; uint8_t *out; size_t n, cap, max; } flate;

static void codes_make(codes *c, const uint8_t *len, int n) {
    uint16_t at[16], code = 0, next[16];
    memset(c, 0, sizeof *c);
    for (int i = 0; i < n; i++) c->count[len[i]]++;
    c->count[0] = 0;
    at[0] = at[1] = 0;
    for (int i = 1; i < 15; i++) at[i + 1] = (uint16_t)(at[i] + c->count[i]);
    for (int i = 1; i < 16; i++) { code = (uint16_t)((code + c->count[i - 1]) << 1); next[i] = code; }
    for (int i = 0; i < n; i++) {
        const int l = len[i];
        if (!l) continue;
        c->sym[at[l]++] = (uint16_t)i;
        unsigned v = next[l]++, r = 0;
        if (l > FAST) continue;
        for (int k = 0; k < l; k++) r |= (v >> k & 1) << (l - 1 - k);
        for (; r < 1 << FAST; r += 1u << l) c->fast[r] = (uint16_t)(l << 12 | i);
    }
}

static void fill(flate *f, int n) {
    while (f->have < n) {
        if (f->p < f->end) f->bits |= (uint32_t)*f->p++ << f->have;
        else if (f->p++ >= f->end + 4) { f->bad = 1; f->have = 32; return; }
        f->have += 8;
    }
}

static unsigned take(flate *f, int n) {
    if (!n) return 0;
    fill(f, n);
    const unsigned v = f->bits & ((1u << n) - 1);
    f->bits >>= n; f->have -= n;
    return v;
}

static int symbol(flate *f, const codes *c) {
    fill(f, 15);
    const unsigned e = c->fast[f->bits & ((1 << FAST) - 1)];
    if (e) { f->bits >>= e >> 12; f->have -= (int)(e >> 12); return (int)(e & 0xfff); }
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int)take(f, 1);
        const int n = c->count[l];
        if (code - n < first) return c->sym[index + code - first];
        index += n; first = (first + n) << 1; code <<= 1;
    }
    f->bad = 1;
    return 256;
}

static int room(flate *f, size_t n) {
    if (f->n + n <= f->cap) return 1;
    size_t cap = f->cap * 2 > f->n + n ? f->cap * 2 : f->n + n;
    if (cap > f->max) cap = f->max;
    uint8_t *o = f->n + n <= cap ? realloc(f->out, cap) : NULL;
    if (!o) { f->bad = 1; return 0; }
    f->out = o; f->cap = cap;
    return 1;
}

static void inflate(flate *f) {
    static const uint16_t lbase[] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
    static const uint8_t lmore[] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
    static const uint16_t dbase[] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
    static const uint8_t dmore[] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
    static const uint8_t order[] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    codes *lit = malloc(2 * sizeof *lit), *dist = lit + 1;
    int last = 0;
    if (!lit) { f->bad = 1; return; }
    while (!last && !f->bad) {
        last = (int)take(f, 1);
        const unsigned type = take(f, 2);
        uint8_t len[320] = { 0 };
        if (type == 0) {
            take(f, f->have & 7);
            const unsigned n = take(f, 16), not = take(f, 16);
            if (f->bad || (n ^ not) != 0xffff || !room(f, n)) { f->bad = 1; break; }
            for (unsigned i = 0; i < n && !f->bad; i++) f->out[f->n++] = (uint8_t)take(f, 8);
            continue;
        }
        if (type == 3) { f->bad = 1; break; }
        if (type == 1) {
            for (int i = 0; i < 288; i++) len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
            codes_make(lit, len, 288);
            memset(len, 5, 30);
            codes_make(dist, len, 30);
        } else {
            const int nl = (int)take(f, 5) + 257, nd = (int)take(f, 5) + 1, nc = (int)take(f, 4) + 4;
            if (nl > 286 || nd > 30) { f->bad = 1; break; }
            uint8_t c[19] = { 0 };
            for (int i = 0; i < nc; i++) c[order[i]] = (uint8_t)take(f, 3);
            codes_make(lit, c, 19);
            for (int i = 0; i < nl + nd && !f->bad;) {
                const int s = symbol(f, lit);
                if (s < 16) { len[i++] = (uint8_t)s; continue; }
                const int was = s == 16 && i ? len[i - 1] : 0;
                int n = s == 16 ? 3 + (int)take(f, 2) : s == 17 ? 3 + (int)take(f, 3) : 11 + (int)take(f, 7);
                if (s > 18 || (s == 16 && !i) || i + n > nl + nd) { f->bad = 1; break; }
                while (n--) len[i++] = (uint8_t)was;
            }
            if (f->bad) break;
            codes_make(dist, len + nl, nd);
            codes_make(lit, len, nl);
        }
        for (;;) {
            const int s = symbol(f, lit);
            if (f->bad || s == 256) break;
            if (s < 256) { if (!room(f, 1)) break; f->out[f->n++] = (uint8_t)s; continue; }
            if (s > 285) { f->bad = 1; break; }
            const size_t n = lbase[s - 257] + take(f, lmore[s - 257]);
            const int d = symbol(f, dist);
            if (f->bad || d > 29) { f->bad = 1; break; }
            const size_t back = dbase[d] + take(f, dmore[d]);
            if (back > f->n || !room(f, n)) { f->bad = 1; break; }
            for (size_t i = 0; i < n; i++, f->n++) f->out[f->n] = f->out[f->n - back];
        }
    }
    free(lit);
}

uint8_t *pa_unpack(const uint8_t *b, size_t n, size_t max, size_t *out) {
    size_t at = 0;
    *out = 0;
    if (n >= 18 && b[0] == 0x1f && b[1] == 0x8b && b[2] == 8) {
        const int flags = b[3];
        at = 10;
        if (flags & 4) at += 2 + (size_t)(b[10] | b[11] << 8);
        for (int k = 8; k <= 16; k *= 2) if (flags & k) { while (at < n && b[at]) at++; at++; }
        if (flags & 2) at += 2;
        if (at >= n) return NULL;
    } else if (n >= 6 && (b[0] & 15) == 8 && ((b[0] << 8 | b[1]) % 31) == 0 && !(b[1] & 32)) at = 2;
    else {
        uint8_t *o = n && n <= max ? malloc(n) : NULL;
        if (o) { memcpy(o, b, n); *out = n; }
        return o;
    }
    flate f = { .p = b + at, .end = b + n, .max = max };
    f.cap = n * 4 < max ? n * 4 : max;
    f.out = malloc(f.cap);
    if (!f.out) return NULL;
    inflate(&f);
    if (f.bad) { free(f.out); return NULL; }
    *out = f.n;
    return f.out;
}

/* ---- the terrain's PNG --------------------------------------------------- */

int pa_png_heights(const uint8_t *b, size_t n, int16_t *out, int stride) {
    enum { SIDE = 256, ROW = SIDE * 3 };
    if (n < 45 || memcmp(b, "\x89PNG\r\n\x1a\n", 8) || be32(b + 16) != SIDE || be32(b + 20) != SIDE || b[24] != 8 || b[25] != 2 || b[28]) return -1;
    uint8_t *z = malloc(n);
    size_t zn = 0, got = 0;
    if (!z) return -1;
    for (size_t i = 8; i + 12 <= n;) {
        const size_t len = be32(b + i);
        if (len > n - i - 12) break;
        if (!memcmp(b + i + 4, "IDAT", 4)) { memcpy(z + zn, b + i + 8, len); zn += len; }
        i += len + 12;
    }
    uint8_t *raw = pa_unpack(z, zn, (ROW + 1) * SIDE + 64, &got);
    free(z);
    if (!raw || got < (ROW + 1) * SIDE) { free(raw); return -1; }
    static const uint8_t none[ROW];
    const uint8_t *up = none;
    for (int y = 0; y < SIDE; y++) {
        const int how = raw[y * (ROW + 1)];
        uint8_t *r = raw + y * (ROW + 1) + 1;
        for (int x = 0; x < ROW; x++) {
            const int a = x >= 3 ? r[x - 3] : 0, u = up[x], c = x >= 3 ? up[x - 3] : 0;
            int add = 0;
            if (how == 1) add = a;
            else if (how == 2) add = u;
            else if (how == 3) add = (a + u) / 2;
            else if (how == 4) { const int pa = abs(u - c), pb = abs(a - c), pc = abs(a + u - 2 * c); add = pa <= pb && pa <= pc ? a : pb <= pc ? u : c; }
            r[x] = (uint8_t)(r[x] + add);
        }
        for (int x = 0; x < SIDE; x++) {
            double h = (r[x * 3] * 256.0 + r[x * 3 + 1] + r[x * 3 + 2] / 256.0 - 32768.0) / PA_HEIGHT_UNIT;
            out[y * stride + x] = (int16_t)(h < -32000 ? -32000 : h > 32000 ? 32000 : h);
        }
        up = r;
    }
    free(raw);
    return 0;
}

/* ---- the vector tile ----------------------------------------------------- */

typedef struct { const uint8_t *p, *end; int bad; } pb;
typedef struct { const uint8_t *p; size_t n; uint64_t v; } bytes;       /* a field: of a length, or a number */

static uint64_t varint(pb *b) {
    uint64_t v = 0;
    for (int s = 0; s < 64; s += 7) {
        if (b->p >= b->end) break;
        const uint8_t c = *b->p++;
        v |= (uint64_t)(c & 127) << s;
        if (!(c & 128)) return v;
    }
    b->bad = 1;
    return 0;
}

static int field(pb *b, bytes *f) {                     /* its number, 0: the end */
    if (b->p >= b->end || b->bad) return 0;
    const uint64_t k = varint(b);
    size_t n = 0;
    *f = (bytes){ 0 };
    switch (k & 7) {
    case 0: f->v = varint(b); break;
    case 1: n = 8; break;
    case 2: n = varint(b); break;
    case 5: n = 4; break;
    default: b->bad = 1;
    }
    if (b->bad || n > (size_t)(b->end - b->p) || !(k >> 3) || k >> 3 > 1000) { b->bad = 1; return 0; }
    f->p = b->p; f->n = n; b->p += n;
    return (int)(k >> 3);
}

static pb inside(bytes f) { return (pb){ f.p, f.p + f.n, 0 }; }

static void words(char *out, size_t cap, bytes v) {     /* cut between letters */
    size_t n = v.n < cap - 1 ? v.n : cap - 1;
    while (n && n < v.n && (v.p[n] & 0xc0) == 0x80) n--;
    memcpy(out, v.p, n);
    out[n] = 0;
}

enum { K_CLASS, K_NAME, K_LATIN, K_RANK, K_BRUNNEL, K_OWN, KEYS };
typedef struct { float *xy; int *part; int n, cap, parts, part_cap; } shape;

static int put(shape *s, float x, float y) {
    if (s->n == s->cap) {
        const int cap = s->cap ? s->cap * 2 : 1024;
        float *xy = cap <= 1 << 20 ? realloc(s->xy, (size_t)cap * 2 * sizeof *xy) : NULL;
        if (!xy) return -1;
        s->xy = xy; s->cap = cap;
    }
    s->xy[s->n * 2] = x; s->xy[s->n * 2 + 1] = y; s->n++;
    return 0;
}

static int begin(shape *s) {
    if (s->parts + 2 > s->part_cap) {
        const int cap = s->part_cap ? s->part_cap * 2 : 64;
        int *p = realloc(s->part, (size_t)cap * sizeof *p);
        if (!p) return -1;
        s->part = p; s->part_cap = cap;
    }
    s->part[s->parts++] = s->n;
    return 0;
}

static int geometry(shape *s, bytes g, int type) {
    pb b = inside(g);
    int64_t x = 0, y = 0;
    s->n = s->parts = 0;
    while (b.p < b.end) {
        const uint64_t c = varint(&b);
        const int what = (int)(c & 7);
        uint64_t n = c >> 3;
        if (b.bad || n > g.n) return -1;
        if (what == 7) {
            if (!s->parts) return -1;
            const int at = s->part[s->parts - 1];
            if (type == PA_AREA && s->n > at && put(s, s->xy[at * 2], s->xy[at * 2 + 1]) < 0) return -1;
            continue;
        }
        if (what != 1 && what != 2) return -1;
        while (n--) {
            const uint64_t dx = varint(&b), dy = varint(&b);
            if (b.bad) return -1;
            x += (int64_t)(dx >> 1) ^ -(int64_t)(dx & 1); y += (int64_t)(dy >> 1) ^ -(int64_t)(dy & 1);
            if (x < -100000 || x > 100000 || y < -100000 || y > 100000) return -1;
            if ((what == 1 || !s->parts) && begin(s) < 0) return -1;
            if (put(s, (float)x, (float)y) < 0) return -1;
        }
    }
    if (!s->parts) return -1;
    s->part[s->parts] = s->n;
    return 0;
}

static int layer_of(bytes l, const char *lang, pa_feature_fn *fn, void *ctx) {
    const char *const KEY[KEYS] = { "class", "name", "name:latin", "rank", "brunnel", lang ? lang : "" };
    int key[KEYS] = { -1, -1, -1, -1, -1, -1 }, nkeys = 0, nvals = 0, seen = 0;
    pa_feature f = { .extent = 4096 };
    shape s = { 0 };
    bytes v, *vals = NULL;
    for (int pass = 0; pass < 2; pass++) {
        pb b = inside(l);
        int k, n = 0;
        while ((k = field(&b, &v))) {
            if (k == 4) { if (pass && n < nvals) vals[n] = v; n++; }
            else if (k == 3 && !pass) { for (int i = 0; i < KEYS; i++) if (v.n == strlen(KEY[i]) && !memcmp(v.p, KEY[i], v.n)) key[i] = nkeys; nkeys++; }
            else if (k == 5 && !pass && v.v > 0 && v.v <= 65536) f.extent = (int)v.v;
        }
        if (b.bad) { free(vals); return -1; }
        if (!pass) { nvals = n; vals = calloc((size_t)n + 1, sizeof *vals); if (!vals) return -1; }
    }
    pb b = inside(l);
    int k, bad = 0;
    while (!bad && (k = field(&b, &v))) {
        if (k != 2) continue;
        pb fb = inside(v);
        bytes g = { 0 }, tags = { 0 }, x;
        int t;
        f.type = 0; f.cls[0] = f.name[0] = f.latin[0] = f.own[0] = 0; f.rank = 99; f.tunnel = 0;
        while ((t = field(&fb, &x))) { if (t == 3) f.type = (int)x.v; else if (t == 2) tags = x; else if (t == 4) g = x; }
        pb tb = inside(tags);
        while (tb.p < tb.end && !tb.bad) {
            const uint64_t ki = varint(&tb), vi = varint(&tb);
            if (tb.bad || vi >= (uint64_t)nvals) { bad = 1; break; }
            pb one = inside(vals[vi]);
            const int vt = field(&one, &x);
            if ((int)ki == key[K_RANK] && vt >= 4 && vt <= 6) f.rank = (int)(vt == 6 ? x.v >> 1 : x.v);
            if (vt != 1) continue;
            if ((int)ki == key[K_CLASS]) words(f.cls, sizeof f.cls, x);
            else if ((int)ki == key[K_NAME]) words(f.name, sizeof f.name, x);
            else if ((int)ki == key[K_LATIN]) words(f.latin, sizeof f.latin, x);
            else if ((int)ki == key[K_OWN]) words(f.own, sizeof f.own, x);
            else if ((int)ki == key[K_BRUNNEL]) f.tunnel = x.n == 6 && !memcmp(x.p, "tunnel", 6);
        }
        if (bad || fb.bad || f.type < PA_POINT || f.type > PA_AREA || geometry(&s, g, f.type) < 0) continue;
        f.xy = s.xy; f.part = s.part; f.parts = s.parts;
        fn(ctx, &f);
        seen++;
    }
    free(vals); free(s.xy); free(s.part);
    return bad || b.bad ? -1 : seen;
}

int pa_mvt(const uint8_t *b, size_t n, const char *layer, const char *lang, pa_feature_fn *fn, void *ctx) {
    pb all = { b, b + n, 0 };
    bytes l, v;
    int k, seen = 0;
    while ((k = field(&all, &l))) {
        if (k != 3) continue;
        pb in = inside(l);
        int t, mine = 0;
        while (!mine && (t = field(&in, &v))) if (t == 1) { mine = v.n == strlen(layer) && !memcmp(v.p, layer, v.n); break; }
        if (!mine) continue;
        const int r = layer_of(l, lang, fn, ctx);
        if (r < 0) return -1;
        seen += r;
    }
    return all.bad ? -1 : seen;
}
