// SPDX-License-Identifier: Apache-2.0
/* Compact ISO-18004 Pure-C QR Code encoder (Version 1..4, Byte mode, ECC Level L). */
#include "private/qr_encode.h"
#include <string.h>

typedef struct {
    int version;
    int size;
    int data_codewords;
    int ec_codewords;
    int align_center; /* 0 for version 1 */
} qr_ver_info_t;

static const qr_ver_info_t s_versions[4] = {
    {1, 21, 19,  7,  0}, /* max 17 bytes */
    {2, 25, 34, 10, 18}, /* max 32 bytes */
    {3, 29, 55, 15, 22}, /* max 53 bytes */
    {4, 33, 80, 20, 26}, /* max 78 bytes */
};

/* Precomputed 15-bit BCH format info for ECC-L (01) + masks 0..7, XORed with 0x5412 */
static const uint16_t s_format_ecc_l[8] = {
    0x77C4U, 0x72F3U, 0x7DAAU, 0x789DU,
    0x662FU, 0x6318U, 0x6C41U, 0x6976U,
};

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    uint8_t res = 0U;
    for (int i = 0; i < 8; ++i) {
        if (b & 1U) {
            res ^= a;
        }
        uint8_t hi = a & 0x80U;
        a <<= 1;
        if (hi) {
            a ^= 0x1DU; /* x^8 + x^4 + x^3 + x^2 + 1 */
        }
        b >>= 1;
    }
    return res;
}

static void rs_compute_ec(const uint8_t *data, int data_len, uint8_t *ec, int ec_len)
{
    uint8_t gen[24];
    memset(gen, 0, sizeof(gen));
    gen[0] = 1U;
    uint8_t root = 1U;
    for (int i = 0; i < ec_len; ++i) {
        for (int j = i + 1; j >= 1; --j) {
            gen[j] = (uint8_t)(gen[j] ^ gf_mul(gen[j - 1], root));
        }
        root = gf_mul(root, 2U);
    }

    memset(ec, 0, (size_t)ec_len);
    for (int i = 0; i < data_len; ++i) {
        uint8_t factor = (uint8_t)(data[i] ^ ec[0]);
        memmove(&ec[0], &ec[1], (size_t)(ec_len - 1));
        ec[ec_len - 1] = 0U;
        for (int j = 0; j < ec_len; ++j) {
            ec[j] = (uint8_t)(ec[j] ^ gf_mul(gen[j + 1], factor));
        }
    }
}

static void set_func(uint8_t *grid, uint8_t *is_func, int size, int x, int y, bool dark)
{
    if (x < 0 || y < 0 || x >= size || y >= size) return;
    grid[y * size + x] = dark ? 1U : 0U;
    is_func[y * size + x] = 1U;
}

static void draw_finder(uint8_t *grid, uint8_t *is_func, int size, int cx, int cy)
{
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            int x = cx + dx;
            int y = cy + dy;
            if (x < 0 || y < 0 || x >= size || y >= size) continue;
            int adx = dx < 0 ? -dx : dx;
            int ady = dy < 0 ? -dy : dy;
            int dist = adx > ady ? adx : ady;
            bool dark = (dist != 2 && dist != 4);
            set_func(grid, is_func, size, x, y, dark);
        }
    }
}

static void draw_alignment(uint8_t *grid, uint8_t *is_func, int size, int cx, int cy)
{
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int adx = dx < 0 ? -dx : dx;
            int ady = dy < 0 ? -dy : dy;
            int dist = adx > ady ? adx : ady;
            set_func(grid, is_func, size, cx + dx, cy + dy, (dist != 1));
        }
    }
}

static void draw_format_bits(uint8_t *grid, uint8_t *is_func, int size, int mask)
{
    uint16_t bits = s_format_ecc_l[mask & 7];
    /* Top-left copy */
    for (int i = 0; i <= 5; ++i) {
        set_func(grid, is_func, size, 8, i, ((bits >> i) & 1U) != 0U);
    }
    set_func(grid, is_func, size, 8, 7, ((bits >> 6) & 1U) != 0U);
    set_func(grid, is_func, size, 8, 8, ((bits >> 7) & 1U) != 0U);
    set_func(grid, is_func, size, 7, 8, ((bits >> 8) & 1U) != 0U);
    for (int i = 9; i < 15; ++i) {
        set_func(grid, is_func, size, 14 - i, 8, ((bits >> i) & 1U) != 0U);
    }
    /* Split bottom-left & top-right copy */
    for (int i = 0; i < 8; ++i) {
        set_func(grid, is_func, size, size - 1 - i, 8, ((bits >> i) & 1U) != 0U);
    }
    for (int i = 8; i < 15; ++i) {
        set_func(grid, is_func, size, 8, size - 15 + i, ((bits >> i) & 1U) != 0U);
    }
    /* Always-dark fixed module */
    set_func(grid, is_func, size, 8, size - 8, true);
}

static bool mask_cond(int mask, int x, int y)
{
    switch (mask) {
    case 0: return ((x + y) % 2) == 0;
    case 1: return (y % 2) == 0;
    case 2: return (x % 3) == 0;
    case 3: return ((x + y) % 3) == 0;
    case 4: return (((y / 2) + (x / 3)) % 2) == 0;
    case 5: return (((x * y) % 2) + ((x * y) % 3)) == 0;
    case 6: return ((((x * y) % 2) + ((x * y) % 3)) % 2) == 0;
    case 7: return ((((x + y) % 2) + ((x * y) % 3)) % 2) == 0;
    default: return false;
    }
}

static int score_penalty(const uint8_t *grid, int size)
{
    int penalty = 0;
    /* Rule 1: adjacent same-color runs in rows & cols */
    for (int y = 0; y < size; ++y) {
        int run = 1;
        for (int x = 1; x < size; ++x) {
            if (grid[y * size + x] == grid[y * size + x - 1]) {
                ++run;
                if (run == 5) penalty += 3;
                else if (run > 5) penalty += 1;
            } else {
                run = 1;
            }
        }
    }
    for (int x = 0; x < size; ++x) {
        int run = 1;
        for (int y = 1; y < size; ++y) {
            if (grid[y * size + x] == grid[(y - 1) * size + x]) {
                ++run;
                if (run == 5) penalty += 3;
                else if (run > 5) penalty += 1;
            } else {
                run = 1;
            }
        }
    }
    /* Rule 2: 2x2 solid blocks */
    for (int y = 0; y < size - 1; ++y) {
        for (int x = 0; x < size - 1; ++x) {
            uint8_t c = grid[y * size + x];
            if (c == grid[y * size + x + 1] &&
                c == grid[(y + 1) * size + x] &&
                c == grid[(y + 1) * size + x + 1]) {
                penalty += 3;
            }
        }
    }
    /* Rule 4: dark ratio balance */
    int dark = 0;
    int total = size * size;
    for (int i = 0; i < total; ++i) {
        dark += (int)grid[i];
    }
    int k = (dark * 20 - total * 10);
    if (k < 0) k = -k;
    penalty += (k / total) * 10;
    return penalty;
}

bool qr_encode_text(const char *text, qr_matrix_t *out)
{
    if (!text || !out) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    size_t len = strlen(text);
    if (len == 0U || len > 78U) {
        return false;
    }

    const qr_ver_info_t *ver = NULL;
    for (int i = 0; i < 4; ++i) {
        /* 4-bit mode + 8-bit length + len*8 bits + 4-bit terminator fits in data_codewords*8 */
        if ((int)len + 2 <= s_versions[i].data_codewords) {
            ver = &s_versions[i];
            break;
        }
    }
    if (!ver) {
        return false;
    }

    /* 1) Build Byte-mode bitstream into data_codewords + pad bytes (0xEC, 0x11) */
    uint8_t codewords[100];
    memset(codewords, 0, sizeof(codewords));
    int bit_pos = 0;
    #define APPEND_BITS(val, nbits)                                          \
        do {                                                                 \
            for (int _b = (nbits) - 1; _b >= 0; --_b) {                      \
                if (((val) >> _b) & 1U) {                                    \
                    codewords[bit_pos >> 3] |= (uint8_t)(0x80U >> (bit_pos & 7)); \
                }                                                            \
                ++bit_pos;                                                   \
            }                                                                \
        } while (0)

    APPEND_BITS(0x4U, 4);        /* Byte mode indicator */
    APPEND_BITS((uint32_t)len, 8); /* Character count (8 bits for v1..v9) */
    for (size_t i = 0U; i < len; ++i) {
        APPEND_BITS((uint8_t)text[i], 8);
    }
    int max_bits = ver->data_codewords * 8;
    int term = max_bits - bit_pos;
    if (term > 4) term = 4;
    if (term > 0) {
        APPEND_BITS(0U, term);
    }
    while ((bit_pos & 7) != 0) {
        ++bit_pos;
    }
    int byte_pos = bit_pos >> 3;
    const uint8_t pads[2] = {0xECU, 0x11U};
    int pad_i = 0;
    while (byte_pos < ver->data_codewords) {
        codewords[byte_pos++] = pads[pad_i & 1];
        ++pad_i;
    }
    #undef APPEND_BITS

    /* 2) Append Reed-Solomon error correction codewords (v1..v4 ECC-L all use 1 block!) */
    rs_compute_ec(codewords, ver->data_codewords, &codewords[ver->data_codewords], ver->ec_codewords);
    int total_cw = ver->data_codewords + ver->ec_codewords;

    /* 3) Place fixed function patterns */
    int sz = ver->size;
    uint8_t base_grid[QR_MAX_SIZE * QR_MAX_SIZE];
    uint8_t is_func[QR_MAX_SIZE * QR_MAX_SIZE];
    memset(base_grid, 0, sizeof(base_grid));
    memset(is_func, 0, sizeof(is_func));

    /* Timing patterns */
    for (int i = 0; i < sz; ++i) {
        set_func(base_grid, is_func, sz, 6, i, (i & 1) == 0);
        set_func(base_grid, is_func, sz, i, 6, (i & 1) == 0);
    }
    /* 3 finder patterns */
    draw_finder(base_grid, is_func, sz, 3, 3);
    draw_finder(base_grid, is_func, sz, sz - 4, 3);
    draw_finder(base_grid, is_func, sz, 3, sz - 4);
    /* Alignment pattern (v2..v4) */
    if (ver->align_center > 0) {
        draw_alignment(base_grid, is_func, sz, ver->align_center, ver->align_center);
    }
    /* Reserve format info modules */
    draw_format_bits(base_grid, is_func, sz, 0);

    /* 4) Place data + EC bits in standard upward/downward 2-column zigzag */
    int bit_idx = 0;
    int total_bits = total_cw * 8;
    for (int right = sz - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < sz; ++vert) {
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                bool upward = (((right + 1) & 2) == 0);
                int y = upward ? (sz - 1 - vert) : vert;
                if (!is_func[y * sz + x] && bit_idx < total_bits) {
                    bool dark = ((codewords[bit_idx >> 3] >> (7 - (bit_idx & 7))) & 1U) != 0U;
                    base_grid[y * sz + x] = dark ? 1U : 0U;
                    ++bit_idx;
                }
            }
        }
    }

    /* 5) Evaluate masks 0..7 and select lowest penalty */
    int best_mask = 0;
    int best_pen = 0x7FFFFFFF;
    uint8_t cand[QR_MAX_SIZE * QR_MAX_SIZE];

    for (int m = 0; m < 8; ++m) {
        memcpy(cand, base_grid, (size_t)(sz * sz));
        for (int y = 0; y < sz; ++y) {
            for (int x = 0; x < sz; ++x) {
                if (!is_func[y * sz + x] && mask_cond(m, x, y)) {
                    cand[y * sz + x] ^= 1U;
                }
            }
        }
        draw_format_bits(cand, is_func, sz, m);
        int pen = score_penalty(cand, sz);
        if (pen < best_pen) {
            best_pen = pen;
            best_mask = m;
            memcpy(out->modules, cand, (size_t)(sz * sz));
        }
    }

    (void)best_mask;
    out->size = sz;
    return true;
}
