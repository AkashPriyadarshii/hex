// Zero-dependency RFC 1952 gzip + RFC 1951 DEFLATE streaming decompressor.
// Used on Windows so Blood Hex unpacks .tzf.gz packs in-process without zlib1.dll or subprocesses.
#ifndef HEX_TINYASR_GZ_H
#define HEX_TINYASR_GZ_H

#include <stddef.h>

// Decompresses gzip file `src_path` to `dst_path`, enforcing `max_out_bytes`,
// verifying CRC32 and ISIZE for every gzip member, and rejecting truncated/corrupt input.
// Returns 1 on success, 0 on failure (writing a NUL-terminated reason into `err`).
int hex_tinyasr_gunzip_file(const char *src_path, const char *dst_path,
                            size_t max_out_bytes, char *err, size_t err_cap);

#endif
