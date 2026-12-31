// Zero-dependency streaming RFC 1952 gzip / RFC 1951 DEFLATE decompressor.
// Classic Huffman-table streaming algorithm (32 KiB sliding window, no external libraries).
#include "tinyasr_gz.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define GZ_MAXBITS   15
#define GZ_MAXLCODES 286
#define GZ_MAXDCODES 30
#define GZ_MAXCODES  (GZ_MAXLCODES + GZ_MAXDCODES)
#define GZ_FIXLCODES 288
#define GZ_WIN_SIZE  32768u
#define GZ_WIN_MASK  (GZ_WIN_SIZE - 1u)
#define GZ_IN_BUF    16384u

typedef struct {
    short count[GZ_MAXBITS + 1];
    short symbol[GZ_MAXLCODES];
} GzHuff;

typedef struct {
    FILE         *in;
    FILE         *out;
    unsigned char ibuf[GZ_IN_BUF];
    size_t        ipos;
    size_t        ilen;
    unsigned char win[GZ_WIN_SIZE];
    size_t        wpos;
    uint32_t      bitbuf;
    int           bitcnt;
    uint32_t      crc;
    uint32_t      member_out;
    size_t        total_out;
    size_t        max_out;
    int           eof;
    int           err;
    char         *errmsg;
    size_t        errcap;
} GzState;

static void gz_fail(GzState *s, const char *msg) {
    if (!s->err) {
        s->err = 1;
        if (s->errmsg && s->errcap > 0) snprintf(s->errmsg, s->errcap, "%s", msg);
    }
}

static uint32_t crc32_update(uint32_t crc, const unsigned char *buf, size_t len) {
    uint32_t c = crc ^ 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c ^= buf[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(c & 1u));
    }
    return c ^ 0xFFFFFFFFu;
}

static int gz_in_byte(GzState *s) {
    if (s->err) return -1;
    if (s->ipos >= s->ilen) {
        s->ilen = fread(s->ibuf, 1, sizeof(s->ibuf), s->in);
        s->ipos = 0;
        if (s->ilen == 0) {
            if (ferror(s->in)) gz_fail(s, "gzip read error");
            else s->eof = 1;
            return -1;
        }
    }
    return s->ibuf[s->ipos++];
}

static int gz_bits(GzState *s, int need) {
    uint32_t val = s->bitbuf;
    while (s->bitcnt < need) {
        int b = gz_in_byte(s);
        if (b < 0) {
            gz_fail(s, "unexpected EOF in gzip stream");
            return -1;
        }
        val |= ((uint32_t)b) << s->bitcnt;
        s->bitcnt += 8;
    }
    s->bitbuf = val >> need;
    s->bitcnt -= need;
    return (int)(val & ((1u << need) - 1u));
}

static int gz_flush(GzState *s) {
    if (s->wpos == 0) return 1;
    if (fwrite(s->win, 1, s->wpos, s->out) != s->wpos) {
        gz_fail(s, "cannot write unpacked TinyASR file");
        return 0;
    }
    s->crc = crc32_update(s->crc, s->win, s->wpos);
    s->wpos = 0;
    return 1;
}

static int gz_emit(GzState *s, unsigned char b) {
    if (s->total_out >= s->max_out) {
        gz_fail(s, "TinyASR model exceeds maximum unpacked size");
        return 0;
    }
    s->win[s->wpos++] = b;
    s->member_out++;
    s->total_out++;
    if (s->wpos == GZ_WIN_SIZE) return gz_flush(s);
    return 1;
}

static int gz_construct(GzHuff *h, const short *length, int n) {
    short offs[GZ_MAXBITS + 1];
    for (int len = 0; len <= GZ_MAXBITS; len++) h->count[len] = 0;
    for (int sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    int left = 1;
    for (int len = 1; len <= GZ_MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0) return left;
    }
    offs[1] = 0;
    for (int len = 1; len < GZ_MAXBITS; len++) offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (int sym = 0; sym < n; sym++) {
        if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (short)sym;
    }
    return left;
}

static int gz_decode(GzState *s, const GzHuff *h) {
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= GZ_MAXBITS; len++) {
        int b = gz_bits(s, 1);
        if (b < 0) return -1;
        code |= b;
        int count = h->count[len];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    gz_fail(s, "invalid Huffman code in gzip stream");
    return -1;
}

static int gz_codes(GzState *s, const GzHuff *lencode, const GzHuff *distcode) {
    static const short lens[29] = {
        3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
        35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258
    };
    static const short lext[29] = {
        0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2,
        3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0
    };
    static const short dists[30] = {
        1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193,
        257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577
    };
    static const short dext[30] = {
        0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6,
        7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13
    };
    for (;;) {
        int sym = gz_decode(s, lencode);
        if (sym < 0) return 0;
        if (sym < 256) {
            if (!gz_emit(s, (unsigned char)sym)) return 0;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29) { gz_fail(s, "invalid length symbol in gzip stream"); return 0; }
            int eb = lext[sym] ? gz_bits(s, lext[sym]) : 0;
            if (eb < 0) return 0;
            int len = lens[sym] + eb;
            int dsym = gz_decode(s, distcode);
            if (dsym < 0 || dsym >= 30) { gz_fail(s, "invalid distance symbol in gzip stream"); return 0; }
            int db = dext[dsym] ? gz_bits(s, dext[dsym]) : 0;
            if (db < 0) return 0;
            size_t dist = (size_t)(dists[dsym] + db);
            if (dist == 0 || dist > s->member_out || dist > GZ_WIN_SIZE) {
                gz_fail(s, "invalid back-reference distance in gzip stream");
                return 0;
            }
            while (len-- > 0) {
                unsigned char b = s->win[(s->wpos + GZ_WIN_SIZE - dist) & GZ_WIN_MASK];
                if (!gz_emit(s, b)) return 0;
            }
        }
    }
}

static int gz_stored(GzState *s) {
    s->bitbuf = 0;
    s->bitcnt = 0;
    int l0 = gz_in_byte(s), l1 = gz_in_byte(s), n0 = gz_in_byte(s), n1 = gz_in_byte(s);
    if (l0 < 0 || l1 < 0 || n0 < 0 || n1 < 0) { gz_fail(s, "truncated stored block"); return 0; }
    unsigned len = (unsigned)l0 | ((unsigned)l1 << 8);
    unsigned nlen = (unsigned)n0 | ((unsigned)n1 << 8);
    if ((len ^ 0xFFFFu) != nlen) { gz_fail(s, "invalid stored block length"); return 0; }
    for (unsigned i = 0; i < len; i++) {
        int b = gz_in_byte(s);
        if (b < 0) { gz_fail(s, "truncated stored block data"); return 0; }
        if (!gz_emit(s, (unsigned char)b)) return 0;
    }
    return 1;
}

static int gz_fixed(GzState *s) {
    static int built = 0;
    static GzHuff lencode, distcode;
    if (!built) {
        short lengths[GZ_FIXLCODES];
        int sym = 0;
        for (; sym < 144; sym++) lengths[sym] = 8;
        for (; sym < 256; sym++) lengths[sym] = 9;
        for (; sym < 280; sym++) lengths[sym] = 7;
        for (; sym < GZ_FIXLCODES; sym++) lengths[sym] = 8;
        gz_construct(&lencode, lengths, GZ_FIXLCODES);
        for (sym = 0; sym < GZ_MAXDCODES; sym++) lengths[sym] = 5;
        gz_construct(&distcode, lengths, GZ_MAXDCODES);
        built = 1;
    }
    return gz_codes(s, &lencode, &distcode);
}

static int gz_dynamic(GzState *s) {
    static const short order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    int nlen = gz_bits(s, 5), ndist = gz_bits(s, 5), ncode = gz_bits(s, 4);
    if (nlen < 0 || ndist < 0 || ncode < 0) return 0;
    nlen += 257; ndist += 1; ncode += 4;
    if (nlen > GZ_MAXLCODES || ndist > GZ_MAXDCODES) { gz_fail(s, "invalid dynamic Huffman counts"); return 0; }
    short lengths[GZ_MAXCODES];
    memset(lengths, 0, sizeof(lengths));
    for (int i = 0; i < ncode; i++) {
        int v = gz_bits(s, 3);
        if (v < 0) return 0;
        lengths[order[i]] = (short)v;
    }
    GzHuff lencode, distcode;
    if (gz_construct(&lencode, lengths, 19) != 0) { gz_fail(s, "invalid code-length Huffman table"); return 0; }
    int idx = 0;
    while (idx < nlen + ndist) {
        int sym = gz_decode(s, &lencode);
        if (sym < 0) return 0;
        if (sym < 16) {
            lengths[idx++] = (short)sym;
        } else {
            int len = 0, rep = 0;
            if (sym == 16) {
                if (idx == 0) { gz_fail(s, "invalid repeat in dynamic table"); return 0; }
                len = lengths[idx - 1];
                int eb = gz_bits(s, 2); if (eb < 0) return 0;
                rep = 3 + eb;
            } else if (sym == 17) {
                int eb = gz_bits(s, 3); if (eb < 0) return 0;
                rep = 3 + eb;
            } else {
                int eb = gz_bits(s, 7); if (eb < 0) return 0;
                rep = 11 + eb;
            }
            if (idx + rep > nlen + ndist) { gz_fail(s, "overflow in dynamic table"); return 0; }
            while (rep-- > 0) lengths[idx++] = (short)len;
        }
    }
    if (lengths[256] == 0) { gz_fail(s, "missing end-of-block symbol"); return 0; }
    if (gz_construct(&lencode, lengths, nlen) > 0 && nlen - lencode.count[0] != 1) {
        gz_fail(s, "incomplete literal/length Huffman table");
        return 0;
    }
    if (gz_construct(&distcode, lengths + nlen, ndist) > 0 && ndist - distcode.count[0] != 1) {
        gz_fail(s, "incomplete distance Huffman table");
        return 0;
    }
    return gz_codes(s, &lencode, &distcode);
}

static int gz_read_le32(GzState *s, uint32_t *out) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        int b = gz_in_byte(s);
        if (b < 0) { gz_fail(s, "truncated gzip trailer"); return 0; }
        v |= ((uint32_t)b) << (i * 8);
    }
    *out = v;
    return 1;
}

static int gz_member(GzState *s, int id1, int id2) {
    if (id1 != 0x1f || id2 != 0x8b) { gz_fail(s, "invalid gzip magic bytes"); return 0; }
    int cm = gz_in_byte(s), flg = gz_in_byte(s);
    if (cm != 8 || flg < 0 || (flg & 0xE0) != 0) { gz_fail(s, "unsupported gzip header"); return 0; }
    for (int i = 0; i < 6; i++) { if (gz_in_byte(s) < 0) { gz_fail(s, "truncated gzip header"); return 0; } }
    if (flg & 0x04) {
        int x0 = gz_in_byte(s), x1 = gz_in_byte(s);
        if (x0 < 0 || x1 < 0) { gz_fail(s, "truncated gzip extra field"); return 0; }
        int xlen = x0 | (x1 << 8);
        for (int i = 0; i < xlen; i++) { if (gz_in_byte(s) < 0) { gz_fail(s, "truncated gzip extra data"); return 0; } }
    }
    if (flg & 0x08) { int b; while ((b = gz_in_byte(s)) > 0) {} if (b < 0) { gz_fail(s, "truncated gzip name"); return 0; } }
    if (flg & 0x10) { int b; while ((b = gz_in_byte(s)) > 0) {} if (b < 0) { gz_fail(s, "truncated gzip comment"); return 0; } }
    if (flg & 0x02) { if (gz_in_byte(s) < 0 || gz_in_byte(s) < 0) { gz_fail(s, "truncated gzip header CRC"); return 0; } }
    s->bitbuf = 0; s->bitcnt = 0; s->crc = 0; s->member_out = 0; s->wpos = 0;
    int last = 0;
    do {
        last = gz_bits(s, 1);
        int type = gz_bits(s, 2);
        if (last < 0 || type < 0) return 0;
        int ok = (type == 0) ? gz_stored(s) : (type == 1) ? gz_fixed(s) : (type == 2) ? gz_dynamic(s) : 0;
        if (!ok) { if (!s->err) gz_fail(s, "invalid DEFLATE block type"); return 0; }
    } while (!last);
    if (!gz_flush(s)) return 0;
    s->bitbuf = 0; s->bitcnt = 0;
    uint32_t want_crc = 0, want_isize = 0;
    if (!gz_read_le32(s, &want_crc) || !gz_read_le32(s, &want_isize)) return 0;
    if (want_crc != s->crc) { gz_fail(s, "gzip CRC32 mismatch"); return 0; }
    if (want_isize != s->member_out) { gz_fail(s, "gzip ISIZE mismatch"); return 0; }
    return 1;
}

int hex_tinyasr_gunzip_file(const char *src_path, const char *dst_path,
                            size_t max_out_bytes, char *err, size_t err_cap) {
    if (err && err_cap > 0) err[0] = '\0';
    FILE *in = fopen(src_path, "rb");
    if (!in) { if (err && err_cap) snprintf(err, err_cap, "cannot open compressed TinyASR model"); return 0; }
    FILE *out = fopen(dst_path, "wb");
    if (!out) { fclose(in); if (err && err_cap) snprintf(err, err_cap, "cannot create TinyASR temp file"); return 0; }
    GzState st;
    memset(&st, 0, sizeof(st));
    st.in = in; st.out = out; st.max_out = max_out_bytes; st.errmsg = err; st.errcap = err_cap;
    int members = 0, ok = 1;
    for (;;) {
        int id1 = gz_in_byte(&st);
        if (id1 < 0) { if (st.err || members == 0) { if (!st.err) gz_fail(&st, "empty gzip file"); ok = 0; } break; }
        int id2 = gz_in_byte(&st);
        if (id2 < 0) { gz_fail(&st, "truncated gzip member header"); ok = 0; break; }
        if (!gz_member(&st, id1, id2)) { ok = 0; break; }
        members++;
    }
    fclose(in);
    if (fclose(out) != 0 && ok) { if (err && err_cap) snprintf(err, err_cap, "cannot flush TinyASR temp file"); ok = 0; }
    return ok;
}
