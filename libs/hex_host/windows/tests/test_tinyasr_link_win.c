// Fast link-and-ABI smoke test against the real compiled Rust tinyasr.lib on Windows.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "tinyasr.h"
#include "tinyasr_shim.h"

int main(void) {
    uint32_t ver = tinyasr_version();
    assert(ver > 0u);
    assert(hex_tinyasr_path_supported("en-ru-uk.tzf.gz") == 1);
    assert(hex_tinyasr_path_supported("model.tzf") == 1);
    assert(hex_tinyasr_path_supported("model.gguf") == 0);

    uint64_t caps[7] = {0};
    uint8_t err[512] = {0};
    HexTinyAsr *h = hex_tinyasr_load("does-not-exist-tinyasr.tzf", 0, caps, 7, err, sizeof(err));
    assert(h == NULL);
    assert(err[0] != '\0');
    printf("ok: test_tinyasr_link_win passed (tinyasr_version=%u, err='%s')\n", ver, (const char *)err);
    return 0;
}
