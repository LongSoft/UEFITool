/* modular.c

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "modular.h"
#include <string.h>

void modular_from_bytes(struct modular_number* U_NONNULL number, const uint8_t* U_COUNTED_BY(size) U_NONNULL bytes,
                        uint32_t size)
{
    const uint32_t words = size / 4;
    uint32_t i;
    memset(number, 0, sizeof(*number));
    for (i = 0; i < size; i++)
        number->word[words - 1 - i / 4] |= (uint32_t)bytes[i] << (8 * (3 - i % 4));
}

void modular_to_bytes(uint8_t* U_COUNTED_BY(size) U_NONNULL bytes, uint32_t size,
                      const struct modular_number* U_NONNULL number)
{
    uint32_t i;
    for (i = 0; i < size; i++)
        bytes[i] = (uint8_t)(number->word[(size - 1 - i) / 4] >> (8 * ((size - 1 - i) % 4)));
}

int modular_below(const struct modular_number* U_NONNULL a, const struct modular_number* U_NONNULL b,
                  uint32_t words)
{
    uint32_t i = words;
    while (i-- > 0) {
        if (a->word[i] != b->word[i])
            return a->word[i] < b->word[i];
    }
    return 0;
}

int modular_is_zero(const struct modular_number* U_NONNULL a, uint32_t words)
{
    uint32_t i;
    for (i = 0; i < words; i++) {
        if (a->word[i] != 0)
            return 0;
    }
    return 1;
}

// a - n, without the borrow out of the lowest words
static void modular_take(struct modular_number* U_NONNULL a, const struct modular_number* U_NONNULL n,
                         uint32_t words)
{
    uint64_t borrow = 0;
    uint32_t i;
    for (i = 0; i < words; i++) {
        const uint64_t difference = (uint64_t)a->word[i] - n->word[i] - borrow;
        a->word[i] = (uint32_t)difference;
        borrow = (difference >> 32) & 1;
    }
}

void modular_add(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                 const struct modular_number* U_NONNULL b, const struct modular_modulus* U_NONNULL modulus)
{
    struct modular_number t;
    uint64_t carry = 0;
    uint32_t i;
    memset(&t, 0, sizeof(t));
    for (i = 0; i < modulus->words; i++) {
        carry += (uint64_t)a->word[i] + b->word[i];
        t.word[i] = (uint32_t)carry;
        carry >>= 32;
    }
    if (carry != 0 || !modular_below(&t, &modulus->n, modulus->words))
        modular_take(&t, &modulus->n, modulus->words);
    *result = t;
}

void modular_subtract(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                      const struct modular_number* U_NONNULL b, const struct modular_modulus* U_NONNULL modulus)
{
    // n - b is below or equal to n, and a sum of n is taken back to 0
    struct modular_number t = modulus->n;
    modular_take(&t, b, modulus->words);
    modular_add(result, a, &t, modulus);
}

// The result is written last, so it may be a or b
void modular_multiply(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                      const struct modular_number* U_NONNULL b, const struct modular_modulus* U_NONNULL modulus)
{
    const struct modular_number* n = &modulus->n;
    const uint32_t words = modulus->words;
    struct modular_number t;
    uint32_t i, j;
    memset(&t, 0, sizeof(t));
    for (i = 0; i < words; i++) {
        uint64_t carry = 0;
        uint64_t sum;
        uint32_t m;
        for (j = 0; j < words; j++) {
            sum = (uint64_t)t.word[j] + (uint64_t)a->word[j] * b->word[i] + carry;
            t.word[j] = (uint32_t)sum;
            carry = sum >> 32;
        }
        sum = (uint64_t)t.word[words] + carry;
        t.word[words] = (uint32_t)sum;
        t.word[words + 1] = (uint32_t)(sum >> 32);

        m = t.word[0] * modulus->inverse;
        carry = ((uint64_t)t.word[0] + (uint64_t)m * n->word[0]) >> 32;
        for (j = 1; j < words; j++) {
            sum = (uint64_t)t.word[j] + (uint64_t)m * n->word[j] + carry;
            t.word[j - 1] = (uint32_t)sum;
            carry = sum >> 32;
        }
        sum = (uint64_t)t.word[words] + carry;
        t.word[words - 1] = (uint32_t)sum;
        t.word[words] = t.word[words + 1] + (uint32_t)(sum >> 32);
    }
    if (t.word[words] != 0 || !modular_below(&t, n, words))
        modular_take(&t, n, words);
    t.word[words] = 0;
    t.word[words + 1] = 0;
    *result = t;
}

void modular_set_modulus(struct modular_modulus* U_NONNULL modulus,
                         const uint8_t* U_COUNTED_BY(size) U_NONNULL bytes, uint32_t size)
{
    uint32_t i;
    modular_from_bytes(&modulus->n, bytes, size);
    modulus->words = size / 4;

    // Each step doubles the low bits that are right in 1/n mod 2^32, and an odd n starts with three
    modulus->inverse = modulus->n.word[0];
    for (i = 0; i < 4; i++)
        modulus->inverse *= 2 - modulus->n.word[0] * modulus->inverse;
    modulus->inverse = 0 - modulus->inverse;

    // Doubling 1 that many times gives 2^(64 * words) mod n
    memset(&modulus->r2, 0, sizeof(modulus->r2));
    modulus->r2.word[0] = 1;
    for (i = 0; i < 64 * modulus->words; i++)
        modular_add(&modulus->r2, &modulus->r2, &modulus->r2, modulus);
}

void modular_enter(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                   const struct modular_modulus* U_NONNULL modulus)
{
    modular_multiply(result, a, &modulus->r2, modulus);
}

void modular_leave(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                   const struct modular_modulus* U_NONNULL modulus)
{
    struct modular_number one;
    memset(&one, 0, sizeof(one));
    one.word[0] = 1;
    modular_multiply(result, a, &one, modulus);
}

void modular_power(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL base,
                   const struct modular_number* U_NONNULL exponent, uint32_t exponent_words,
                   const struct modular_modulus* U_NONNULL modulus)
{
    const struct modular_number x = *base;
    struct modular_number power;
    uint32_t bit = exponent_words * 32;
    memset(&power, 0, sizeof(power));
    power.word[0] = 1;
    modular_enter(&power, &power, modulus);
    while (bit-- > 0) {
        modular_multiply(&power, &power, &power, modulus);
        if ((exponent->word[bit / 32] >> (bit % 32)) & 1)
            modular_multiply(&power, &power, &x, modulus);
    }
    *result = power;
}
