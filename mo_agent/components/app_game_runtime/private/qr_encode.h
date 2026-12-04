// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Maximum QR size supported: Version 4 = 33x33 modules (up to 78 bytes in Byte mode ECC-L) */
#define QR_MAX_SIZE 33

typedef struct {
    int size; /* 21 (v1), 25 (v2), 29 (v3), or 33 (v4); 0 on failure */
    uint8_t modules[QR_MAX_SIZE * QR_MAX_SIZE]; /* 1 = dark module, 0 = light */
} qr_matrix_t;

/** Encode a UTF-8/ASCII string (1..78 bytes) into a scannable ISO-18004 QR Code (ECC-L). */
bool qr_encode_text(const char *text, qr_matrix_t *out);

static inline bool qr_get_module(const qr_matrix_t *qr, int x, int y)
{
    if (!qr || x < 0 || y < 0 || x >= qr->size || y >= qr->size) {
        return false;
    }
    return qr->modules[y * qr->size + x] != 0U;
}

#ifdef __cplusplus
}
#endif
