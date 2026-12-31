// Unit tests for libs/hex_host/tinyasr_shim.c + tinyasr_gz.c on Windows (stubbed tinyasr.h).
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "tinyasr_shim.h"

static uint32_t g_last_threads = 999u;
static char g_last_lang[32] = "";
static const char *g_next_push = "[]";
static const char *g_next_finish = "[]";
static const char *g_next_file_pieces[4] = { NULL };
static size_t g_next_file_idx = 0;
static const char *g_session_err = NULL;

struct tinyasr_models { int dummy; };
struct tinyasr_session { int dummy; };
struct tinyasr_file { int dummy; };

static struct tinyasr_models g_m;
static struct tinyasr_session g_s;
static struct tinyasr_file g_f;

struct tinyasr_models *tinyasr_load_file(const char *a, const char *v, char *err, size_t elen) {
    (void)v;
    DWORD attr = a ? GetFileAttributesA(a) : INVALID_FILE_ATTRIBUTES;
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        if (err && elen) snprintf(err, elen, "missing asr file");
        return NULL;
    }
    return &g_m;
}
int tinyasr_set_para_file(struct tinyasr_models *m, const char *p, char *err, size_t elen) {
    (void)m; (void)p; (void)err; (void)elen; return 1;
}
void tinyasr_free(struct tinyasr_models *m) { (void)m; }
uint32_t tinyasr_chunk_ms(const struct tinyasr_models *m) { (void)m; return 320u; }
uint32_t tinyasr_lang_count(const struct tinyasr_models *m) { (void)m; return 3u; }
void tinyasr_set_threads(struct tinyasr_models *m, uint32_t t) { (void)m; g_last_threads = t; }

struct tinyasr_session *tinyasr_session_new(const struct tinyasr_models *m, const char *lang,
                                            double (*clock)(void), uint32_t beam, int low_cpu,
                                            char *err, size_t elen) {
    (void)m; (void)clock; (void)beam; (void)low_cpu;
    snprintf(g_last_lang, sizeof(g_last_lang), "%s", lang ? lang : "");
    if (g_session_err) { if (err && elen) snprintf(err, elen, "%s", g_session_err); return NULL; }
    return &g_s;
}
const char *tinyasr_session_push(struct tinyasr_session *s, const float *pcm, size_t n) {
    (void)s; (void)pcm; (void)n; return g_next_push;
}
const char *tinyasr_session_finish(struct tinyasr_session *s) { (void)s; return g_next_finish; }
void tinyasr_session_free(struct tinyasr_session *s) { (void)s; }

struct tinyasr_file *tinyasr_file_new(const struct tinyasr_models *m, const char *lang, uint32_t beam,
                                      char *err, size_t elen) {
    (void)m; (void)beam; (void)err; (void)elen;
    snprintf(g_last_lang, sizeof(g_last_lang), "%s", lang ? lang : "");
    g_next_file_idx = 0;
    return &g_f;
}
void tinyasr_file_push(struct tinyasr_file *f, const float *pcm, size_t n) { (void)f; (void)pcm; (void)n; }
void tinyasr_file_finish(struct tinyasr_file *f) { (void)f; }
const char *tinyasr_file_next(struct tinyasr_file *f) {
    (void)f;
    if (g_next_file_idx >= 4 || !g_next_file_pieces[g_next_file_idx]) return NULL;
    return g_next_file_pieces[g_next_file_idx++];
}
void tinyasr_file_free(struct tinyasr_file *f) { (void)f; }

static uint32_t test_crc32(const unsigned char *buf, size_t len) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++) {
        c ^= buf[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (uint32_t)-(int32_t)(c & 1u));
    }
    return c ^ 0xFFFFFFFFu;
}

static void write_file(const char *path, const void *data, size_t len) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    if (len > 0) assert(fwrite(data, 1, len, fp) == len);
    assert(fclose(fp) == 0);
}

static void write_stored_gzip(const char *path, const char *payload, size_t len) {
    FILE *fp = fopen(path, "wb");
    assert(fp != NULL);
    unsigned char hdr[10] = { 0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0, 0x03 };
    unsigned char blk[5] = { 0x01, (unsigned char)(len & 0xff), (unsigned char)(len >> 8),
                             (unsigned char)((len ^ 0xffff) & 0xff), (unsigned char)((len ^ 0xffff) >> 8) };
    uint32_t crc = test_crc32((const unsigned char *)payload, len);
    uint32_t isz = (uint32_t)len;
    assert(fwrite(hdr, 1, sizeof(hdr), fp) == sizeof(hdr));
    assert(fwrite(blk, 1, sizeof(blk), fp) == sizeof(blk));
    assert(fwrite(payload, 1, len, fp) == len);
    assert(fwrite(&crc, 4, 1, fp) == 1);
    assert(fwrite(&isz, 4, 1, fp) == 1);
    assert(fclose(fp) == 0);
}

int main(void) {
    char base[MAX_PATH] = {0};
    assert(GetTempPathA(sizeof(base), base) > 0);
    char dir[MAX_PATH] = {0};
    snprintf(dir, sizeof(dir), "%sbh-tz-win-%lu", base, (unsigned long)GetCurrentProcessId());
    CreateDirectoryA(dir, NULL);

    char vad_path[MAX_PATH], raw_en_path[MAX_PATH], raw_custom_path[MAX_PATH], gz_path[MAX_PATH], bad_gz_path[MAX_PATH];
    snprintf(vad_path, sizeof(vad_path), "%s\\silero_vad.onnx", dir);
    snprintf(raw_en_path, sizeof(raw_en_path), "%s\\en-ru-uk.tzf", dir);
    snprintf(raw_custom_path, sizeof(raw_custom_path), "%s\\custom.tzf", dir);
    snprintf(gz_path, sizeof(gz_path), "%s\\en-ru-uk.tzf.gz", dir);
    snprintf(bad_gz_path, sizeof(bad_gz_path), "%s\\bad.tzf.gz", dir);

    write_file(vad_path, "VAD", 3);
    write_file(raw_en_path, "TZF7", 4);
    write_file(raw_custom_path, "TZF7", 4);
    write_stored_gzip(gz_path, "TZF7payload", 11);
    unsigned char bad_gz[18] = { 0x1f, 0x8b, 0x08, 0x00, 0, 0, 0, 0, 0, 0x03, 0x0b, 0x89, 0x72, 0x33, 0x07, 0x00, 0, 0 };
    write_file(bad_gz_path, bad_gz, sizeof(bad_gz));

    assert(hex_tinyasr_path_supported("en-ru-uk.tzf.gz") == 1);
    assert(hex_tinyasr_path_supported("custom.TZF") == 1);
    assert(hex_tinyasr_path_supported("model.gguf") == 0);

    assert(_putenv_s("BLOOD_HEX_TINYASR_DIR", dir) == 0);
    assert(_putenv_s("BLOOD_HEX_TINYASR_THREADS", "") == 0);

    uint64_t caps[7] = {0};
    uint8_t err[512] = {0};
    assert(hex_tinyasr_load(bad_gz_path, 0, caps, 7, err, sizeof(err)) == NULL);
    assert(err[0] != '\0');

    // Real pure-C RFC 1952 gzip unpack succeeds and honors thread cap <= 4.
    HexTinyAsr *h = hex_tinyasr_load(gz_path, 0, caps, 7, err, sizeof(err));
    assert(h != NULL);
    assert(caps[0] == 1u && caps[1] == 0u && caps[3] == 3u && caps[6] == 0u);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uint32_t expect_t = si.dwNumberOfProcessors > 4 ? 4u : (si.dwNumberOfProcessors > 1 ? (uint32_t)si.dwNumberOfProcessors : 0u);
    assert(g_last_threads == expect_t);

    HexTinyAsr *hc = hex_tinyasr_load(raw_custom_path, 6, caps, 7, err, sizeof(err));
    assert(hc != NULL && g_last_threads == 6u);
    assert(hex_tinyasr_stream_begin(h, (const uint8_t *)"ru", 2, err, sizeof(err)) == 0);
    assert(strcmp(g_last_lang, "en") == 0);
    assert(hex_tinyasr_stream_begin(hc, (const uint8_t *)"ru", 2, err, sizeof(err)) == 0);
    assert(strcmp(g_last_lang, "ru") == 0);
    assert(hex_tinyasr_stream_begin(hc, (const uint8_t *)"en-GB", 5, err, sizeof(err)) == 0);
    assert(strcmp(g_last_lang, "en") == 0);
    hex_tinyasr_free(hc);

    // Clamped stream_begin error length.
    char long_err[200];
    memset(long_err, 'E', sizeof(long_err) - 1);
    long_err[sizeof(long_err) - 1] = '\0';
    g_session_err = long_err;
    uint8_t small_err[16] = {0};
    assert(hex_tinyasr_stream_begin(h, (const uint8_t *)"en", 2, small_err, sizeof(small_err)) == -16);
    assert(strlen((const char *)small_err) == 15u);
    g_session_err = NULL;

    // Streaming events: partial, eou-only, empty, clear, key-order independence, join:true, malformed.
    assert(hex_tinyasr_stream_begin(h, (const uint8_t *)"en", 2, err, sizeof(err)) == 0);
    uint64_t meta[2] = {99, 99};
    uint8_t out[1024] = {0};
    float pcm[160] = {0};

    g_next_push = "[{\"type\":\"partial\",\"open\":[{\"text\":\"Hello\",\"start\":0.1,\"end\":0.3}],\"tail\":[{\"text\":\"wor\",\"start\":0.3,\"end\":0.4}]}]";
    assert(hex_tinyasr_stream_feed(h, pcm, 160, meta, 2, out, sizeof(out)) == 9);
    assert(meta[0] == 1u && meta[1] == 1u && memcmp(out, "Hello wor", 9) == 0);

    g_next_push = "[{\"type\":\"eou\",\"at\":1.0,\"p\":0.9}]";
    assert(hex_tinyasr_stream_feed(h, pcm, 160, meta, 2, out, sizeof(out)) == 9 && meta[0] == 0u);

    g_next_push = "[]";
    assert(hex_tinyasr_stream_feed(h, pcm, 160, meta, 2, out, sizeof(out)) == 9 && meta[0] == 0u);

    g_next_push = "[{\"type\":\"partial\",\"tail\":[{\"text\":\"TAIL\",\"start\":0.2,\"end\":0.3}],\"open\":[{\"text\":\"OPEN\",\"start\":0.1,\"end\":0.2}]}]";
    assert(hex_tinyasr_stream_feed(h, pcm, 160, meta, 2, out, sizeof(out)) == 9 && memcmp(out, "OPEN TAIL", 9) == 0);

    g_next_push = "[{\"type\":\"commit\",\"words\":[{\"text\":\"OLD\",\"start\":0.1,\"end\":0.2}]}]";
    assert(hex_tinyasr_stream_feed(h, pcm, 160, meta, 2, out, sizeof(out)) == 3 && memcmp(out, "OLD", 3) == 0);

    g_next_push = "[{\"type\":\"partial\",\"open\":[{\"text\":\",\",\"start\":0.2,\"end\":0.25,\"join\":true}],\"tail\":[]}]";
    assert(hex_tinyasr_stream_feed(h, pcm, 160, meta, 2, out, sizeof(out)) == 4 && memcmp(out, "OLD,", 4) == 0);

    g_next_finish = "[{\"words\":[{\"text\":\"NEW\",\"start\":0.1,\"end\":0.2},{\"text\":\"\\n\\n\",\"start\":0.2,\"end\":0.2,\"join\":true},{\"text\":\"Next\",\"start\":0.3,\"end\":0.4,\"join\":true}],\"type\":\"replace\"}]";
    assert(hex_tinyasr_stream_finish(h, meta, 2, out, sizeof(out)) == 9 && memcmp(out, "NEW\n\nNext", 9) == 0);

    // Abort in stream_feed reports structured error.
    assert(hex_tinyasr_stream_begin(h, (const uint8_t *)"en", 2, err, sizeof(err)) == 0);
    hex_tinyasr_set_abort(h, 1);
    assert(hex_tinyasr_stream_feed(h, pcm, 160, meta, 2, out, sizeof(out)) == -1);
    assert(meta[0] == 7u && meta[1] == 0u && memcmp(out, "aborted", 7) == 0);

    // Offline transcribe rounds word timings.
    hex_tinyasr_set_abort(h, 0);
    g_next_file_pieces[0] = "[{\"text\":\"Hi\",\"start\":0.1239,\"end\":0.4566}]";
    g_next_file_pieces[1] = NULL;
    assert(hex_tinyasr_transcribe(h, pcm, 160, (const uint8_t *)"en", 2, 1, meta, 2, out, sizeof(out)) == 2);
    int32_t counts[3] = {0};
    hex_tinyasr_timing_counts(h, counts, 3);
    assert(counts[0] == 3 && counts[2] == 1);
    int64_t ms[2] = {0};
    assert(hex_tinyasr_timing_row(h, 1, 0, ms, 2, out, sizeof(out)) == 2 && ms[0] == 124 && ms[1] == 457);

    hex_tinyasr_free(h);
    DeleteFileA(bad_gz_path);
    DeleteFileA(gz_path);
    DeleteFileA(raw_custom_path);
    DeleteFileA(raw_en_path);
    DeleteFileA(vad_path);
    RemoveDirectoryA(dir);
    printf("ok: test_tinyasr_shim_win passed\n");
    return 0;
}
