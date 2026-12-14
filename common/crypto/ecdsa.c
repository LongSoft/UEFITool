/* ecdsa.c

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "ecdsa.h"
#include "modular.h"
#include <string.h>

// The curves y^2 = x^3 - 3x + b mod p of FIPS 186, whose point g makes n different points
struct ecdsa_curve {
    uint32_t size;
    uint8_t p[ECDSA_P384_SIZE];
    uint8_t n[ECDSA_P384_SIZE];
    uint8_t b[ECDSA_P384_SIZE];
    uint8_t g[2 * ECDSA_P384_SIZE];
};

static const struct ecdsa_curve ecdsa_curves[] = {
    {
        32,
        { 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
          0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF },
        { 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
          0xBC, 0xE6, 0xFA, 0xAD, 0xA7, 0x17, 0x9E, 0x84, 0xF3, 0xB9, 0xCA, 0xC2, 0xFC, 0x63, 0x25, 0x51 },
        { 0x5A, 0xC6, 0x35, 0xD8, 0xAA, 0x3A, 0x93, 0xE7, 0xB3, 0xEB, 0xBD, 0x55, 0x76, 0x98, 0x86, 0xBC,
          0x65, 0x1D, 0x06, 0xB0, 0xCC, 0x53, 0xB0, 0xF6, 0x3B, 0xCE, 0x3C, 0x3E, 0x27, 0xD2, 0x60, 0x4B },
        { 0x6B, 0x17, 0xD1, 0xF2, 0xE1, 0x2C, 0x42, 0x47, 0xF8, 0xBC, 0xE6, 0xE5, 0x63, 0xA4, 0x40, 0xF2,
          0x77, 0x03, 0x7D, 0x81, 0x2D, 0xEB, 0x33, 0xA0, 0xF4, 0xA1, 0x39, 0x45, 0xD8, 0x98, 0xC2, 0x96,
          0x4F, 0xE3, 0x42, 0xE2, 0xFE, 0x1A, 0x7F, 0x9B, 0x8E, 0xE7, 0xEB, 0x4A, 0x7C, 0x0F, 0x9E, 0x16,
          0x2B, 0xCE, 0x33, 0x57, 0x6B, 0x31, 0x5E, 0xCE, 0xCB, 0xB6, 0x40, 0x68, 0x37, 0xBF, 0x51, 0xF5 },
    },
    {
        48,
        { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
          0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE,
          0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF },
        { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
          0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xC7, 0x63, 0x4D, 0x81, 0xF4, 0x37, 0x2D, 0xDF,
          0x58, 0x1A, 0x0D, 0xB2, 0x48, 0xB0, 0xA7, 0x7A, 0xEC, 0xEC, 0x19, 0x6A, 0xCC, 0xC5, 0x29, 0x73 },
        { 0xB3, 0x31, 0x2F, 0xA7, 0xE2, 0x3E, 0xE7, 0xE4, 0x98, 0x8E, 0x05, 0x6B, 0xE3, 0xF8, 0x2D, 0x19,
          0x18, 0x1D, 0x9C, 0x6E, 0xFE, 0x81, 0x41, 0x12, 0x03, 0x14, 0x08, 0x8F, 0x50, 0x13, 0x87, 0x5A,
          0xC6, 0x56, 0x39, 0x8D, 0x8A, 0x2E, 0xD1, 0x9D, 0x2A, 0x85, 0xC8, 0xED, 0xD3, 0xEC, 0x2A, 0xEF },
        { 0xAA, 0x87, 0xCA, 0x22, 0xBE, 0x8B, 0x05, 0x37, 0x8E, 0xB1, 0xC7, 0x1E, 0xF3, 0x20, 0xAD, 0x74,
          0x6E, 0x1D, 0x3B, 0x62, 0x8B, 0xA7, 0x9B, 0x98, 0x59, 0xF7, 0x41, 0xE0, 0x82, 0x54, 0x2A, 0x38,
          0x55, 0x02, 0xF2, 0x5D, 0xBF, 0x55, 0x29, 0x6C, 0x3A, 0x54, 0x5E, 0x38, 0x72, 0x76, 0x0A, 0xB7,
          0x36, 0x17, 0xDE, 0x4A, 0x96, 0x26, 0x2C, 0x6F, 0x5D, 0x9E, 0x98, 0xBF, 0x92, 0x92, 0xDC, 0x29,
          0xF8, 0xF4, 0x1D, 0xBD, 0x28, 0x9A, 0x14, 0x7C, 0xE9, 0xDA, 0x31, 0x13, 0xB5, 0xF0, 0xB8, 0xC0,
          0x0A, 0x60, 0xB1, 0xCE, 0x1D, 0x7E, 0x81, 0x9D, 0x7A, 0x43, 0x1D, 0x7C, 0x90, 0xEA, 0x0E, 0x5F },
    },
};

// A point x / z^2, y / z^3, with all three numbers in Montgomery form. The point at infinity has a z of 0
struct ecdsa_point {
    struct modular_number x;
    struct modular_number y;
    struct modular_number z;
};

static void ecdsa_double(struct ecdsa_point* U_NONNULL result, const struct ecdsa_point* U_NONNULL a,
                         const struct modular_modulus* U_NONNULL p)
{
    struct modular_number delta, gamma, beta, alpha, t, u;
    struct ecdsa_point r;
    modular_multiply(&delta, &a->z, &a->z, p);
    modular_multiply(&gamma, &a->y, &a->y, p);
    modular_multiply(&beta, &a->x, &gamma, p);

    // alpha = 3 * (x - delta) * (x + delta)
    modular_subtract(&t, &a->x, &delta, p);
    modular_add(&u, &a->x, &delta, p);
    modular_multiply(&t, &t, &u, p);
    modular_add(&alpha, &t, &t, p);
    modular_add(&alpha, &alpha, &t, p);

    // x = alpha^2 - 8 * beta, with 4 * beta left in u
    modular_add(&t, &beta, &beta, p);
    modular_add(&u, &t, &t, p);
    modular_multiply(&r.x, &alpha, &alpha, p);
    modular_subtract(&r.x, &r.x, &u, p);
    modular_subtract(&r.x, &r.x, &u, p);

    // z = 2 * y * z
    modular_multiply(&r.z, &a->y, &a->z, p);
    modular_add(&r.z, &r.z, &r.z, p);

    // y = alpha * (4 * beta - x) - 8 * gamma^2
    modular_subtract(&t, &u, &r.x, p);
    modular_multiply(&r.y, &alpha, &t, p);
    modular_multiply(&t, &gamma, &gamma, p);
    modular_add(&t, &t, &t, p);
    modular_add(&t, &t, &t, p);
    modular_add(&t, &t, &t, p);
    modular_subtract(&r.y, &r.y, &t, p);
    *result = r;
}

static void ecdsa_add(struct ecdsa_point* U_NONNULL result, const struct ecdsa_point* U_NONNULL a,
                      const struct ecdsa_point* U_NONNULL b, const struct modular_modulus* U_NONNULL p)
{
    struct modular_number zz, u1, u2, s1, s2, h, hh, t;
    struct ecdsa_point r;
    if (modular_is_zero(&a->z, p->words)) {
        *result = *b;
        return;
    }
    if (modular_is_zero(&b->z, p->words)) {
        *result = *a;
        return;
    }
    modular_multiply(&zz, &b->z, &b->z, p);
    modular_multiply(&u1, &a->x, &zz, p);
    modular_multiply(&t, &zz, &b->z, p);
    modular_multiply(&s1, &a->y, &t, p);
    modular_multiply(&zz, &a->z, &a->z, p);
    modular_multiply(&u2, &b->x, &zz, p);
    modular_multiply(&t, &zz, &a->z, p);
    modular_multiply(&s2, &b->y, &t, p);

    // With the same x, the points are one, or their sum is the point at infinity, for which h gives a z of 0
    modular_subtract(&h, &u2, &u1, p);
    modular_subtract(&s2, &s2, &s1, p);
    if (modular_is_zero(&h, p->words) && modular_is_zero(&s2, p->words)) {
        ecdsa_double(result, a, p);
        return;
    }

    // x = s^2 - h^3 - 2 * u1 * h^2, y = s * (u1 * h^2 - x) - s1 * h^3, z = h * z1 * z2
    modular_multiply(&hh, &h, &h, p);
    modular_multiply(&u1, &u1, &hh, p);
    modular_multiply(&hh, &hh, &h, p);
    modular_multiply(&r.x, &s2, &s2, p);
    modular_subtract(&r.x, &r.x, &hh, p);
    modular_subtract(&r.x, &r.x, &u1, p);
    modular_subtract(&r.x, &r.x, &u1, p);
    modular_subtract(&t, &u1, &r.x, p);
    modular_multiply(&r.y, &s2, &t, p);
    modular_multiply(&t, &s1, &hh, p);
    modular_subtract(&r.y, &r.y, &t, p);
    modular_multiply(&t, &a->z, &b->z, p);
    modular_multiply(&r.z, &t, &h, p);
    *result = r;
}

// Reads a point and returns whether it is one of the curve
static int ecdsa_read_point(struct ecdsa_point* U_NONNULL point,
                            const uint8_t* U_COUNTED_BY(2 * size) U_NONNULL bytes, uint32_t size,
                            const struct ecdsa_curve* U_NONNULL curve, const struct modular_modulus* U_NONNULL p)
{
    struct modular_number right, t;
    modular_from_bytes(&point->x, bytes, size);
    modular_from_bytes(&point->y, bytes + size, size);
    if (!modular_below(&point->x, &p->n, p->words) || !modular_below(&point->y, &p->n, p->words))
        return 0;
    modular_enter(&point->x, &point->x, p);
    modular_enter(&point->y, &point->y, p);
    memset(&point->z, 0, sizeof(point->z));
    point->z.word[0] = 1;
    modular_enter(&point->z, &point->z, p);

    // y^2 - (x^2 * x - 3 * x + b) has to be 0
    modular_from_bytes(&right, curve->b, size);
    modular_enter(&right, &right, p);
    modular_multiply(&t, &point->x, &point->x, p);
    modular_multiply(&t, &t, &point->x, p);
    modular_add(&right, &right, &t, p);
    modular_subtract(&right, &right, &point->x, p);
    modular_subtract(&right, &right, &point->x, p);
    modular_subtract(&right, &right, &point->x, p);
    modular_multiply(&t, &point->y, &point->y, p);
    modular_subtract(&t, &t, &right, p);
    return modular_is_zero(&t, p->words);
}

// 1/a for a number in Montgomery form, which is a^(n - 2) for a prime n
static void ecdsa_invert(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                         const struct modular_modulus* U_NONNULL modulus)
{
    struct modular_number exponent = modulus->n;
    exponent.word[0] -= 2; // Both n and p of the curves end in more than 2
    modular_power(result, a, &exponent, modulus->words, modulus);
}

static int ecdsa_bit(const struct modular_number* U_NONNULL number, uint32_t bit)
{
    return (number->word[bit / 32] >> (bit % 32)) & 1;
}

enum ecdsa_signature_check ecdsa_check_signature(uint32_t size,
                                                 const uint8_t* U_COUNTED_BY(2 * size) U_NONNULL key,
                                                 const uint8_t* U_COUNTED_BY(2 * size) U_NONNULL signature,
                                                 const uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash,
                                                 uint32_t hash_size)
{
    const struct ecdsa_curve* curve = size == ECDSA_P256_SIZE ? &ecdsa_curves[0] : &ecdsa_curves[1];
    struct modular_modulus p, n;
    struct ecdsa_point g, q, both, sum;
    struct modular_number r, s, u1, u2, zero;
    uint8_t leading[ECDSA_P384_SIZE];
    uint32_t bit;

    if (size != curve->size)
        return ECDSA_SIGNATURE_INVALID;
    modular_set_modulus(&p, curve->p, size);
    modular_set_modulus(&n, curve->n, size);
    modular_from_bytes(&r, signature, size);
    modular_from_bytes(&s, signature + size, size);
    if (modular_is_zero(&r, n.words)
        || modular_is_zero(&s, n.words)
        || !modular_below(&r, &n.n, n.words)
        || !modular_below(&s, &n.n, n.words)
        || !ecdsa_read_point(&g, curve->g, size, curve, &p)
        || !ecdsa_read_point(&q, key, size, curve, &p))
        return ECDSA_SIGNATURE_INVALID;

    // The hash counts with its first bytes, as many as the curve has. It can be above n, but not above 2 * n
    memset(leading, 0, sizeof(leading));
    if (hash_size >= size)
        memcpy(leading, hash, size);
    else
        memcpy(leading + (size - hash_size), hash, hash_size);
    modular_from_bytes(&u1, leading, size);
    memset(&zero, 0, sizeof(zero));
    modular_add(&u1, &u1, &zero, &n);

    // u1 = hash / s and u2 = r / s, as a number in Montgomery form times one that isn't gives one that isn't
    modular_enter(&s, &s, &n);
    ecdsa_invert(&s, &s, &n);
    modular_multiply(&u1, &u1, &s, &n);
    modular_multiply(&u2, &r, &s, &n);

    // u1 * g + u2 * q
    ecdsa_add(&both, &g, &q, &p);
    memset(&sum, 0, sizeof(sum));
    for (bit = size * 8; bit-- > 0;) {
        ecdsa_double(&sum, &sum, &p);
        if (ecdsa_bit(&u1, bit) && ecdsa_bit(&u2, bit))
            ecdsa_add(&sum, &sum, &both, &p);
        else if (ecdsa_bit(&u1, bit))
            ecdsa_add(&sum, &sum, &g, &p);
        else if (ecdsa_bit(&u2, bit))
            ecdsa_add(&sum, &sum, &q, &p);
    }
    if (modular_is_zero(&sum.z, p.words))
        return ECDSA_SIGNATURE_INVALID;

    // The x of the sum mod n is r. p is below 2 * n, so taking n off once is enough
    ecdsa_invert(&sum.z, &sum.z, &p);
    modular_multiply(&sum.z, &sum.z, &sum.z, &p);
    modular_multiply(&sum.x, &sum.x, &sum.z, &p);
    modular_leave(&sum.x, &sum.x, &p);
    modular_add(&sum.x, &sum.x, &zero, &n);
    return memcmp(sum.x.word, r.word, size) == 0 ? ECDSA_SIGNATURE_VALID : ECDSA_SIGNATURE_INVALID;
}
