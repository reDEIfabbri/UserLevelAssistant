#ifndef ULA_SHA256_H
#define ULA_SHA256_H

#include <stddef.h>
#include <stdint.h>

/* In-process SHA-256 (FIPS 180-4). Used where a helper must hash bytes it
 * already holds in memory, so no exec of sha256sum and no re-read by path. */

typedef struct {
    uint32_t h[8];
    uint64_t len;      /* bytes processed */
    uint8_t buf[64];
    size_t used;
} ula_sha256_ctx;

void ula_sha256_init(ula_sha256_ctx *c);
void ula_sha256_update(ula_sha256_ctx *c, const void *data, size_t n);
void ula_sha256_final(ula_sha256_ctx *c, uint8_t out[32]);

/* Hex digest of data[0..n) into hex (65 bytes incl. NUL). */
void ula_sha256_hex(const void *data, size_t n, char hex[65]);

#endif
