/* rsa.c

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "rsa.h"
#include "../basetypes.h"
#include "../digest/sha2.h"
#include <string.h>

// A check works on public data only, so nothing here has to run in constant time. Keys go up to 4096 bits, well
// above Boot Guard's 2048 and 3072, and the longest hash is SHA384's
#define RSA_MAX_SIZE      512
#define RSA_MAX_WORDS     (RSA_MAX_SIZE / 4)
#define RSA_MAX_HASH_SIZE SHA384_HASH_SIZE

// A number in 32-bit words, the least significant first, with two more for the carries of a Montgomery
// multiplication. As a fixed array, every index into it is checked where bounds safety is on
struct rsa_number {
    uint32_t word[RSA_MAX_WORDS + 2];
};

// Reads a big-endian number of size bytes, a multiple of 4
static void rsa_from_bytes(struct rsa_number* U_NONNULL number, const uint8_t* U_COUNTED_BY(size) U_NONNULL bytes,
                           uint32_t size)
{
    const uint32_t words = size / 4;
    uint32_t i;
    memset(number, 0, sizeof(*number));
    for (i = 0; i < size; i++)
        number->word[words - 1 - i / 4] |= (uint32_t)bytes[i] << (8 * (3 - i % 4));
}

// Compares the lowest words of a with n, the words of a above them are the caller's
static int rsa_below(const struct rsa_number* U_NONNULL a, const struct rsa_number* U_NONNULL n, uint32_t words)
{
    uint32_t i = words;
    while (i-- > 0) {
        if (a->word[i] != n->word[i])
            return a->word[i] < n->word[i];
    }
    return 0;
}

static void rsa_subtract(struct rsa_number* U_NONNULL a, const struct rsa_number* U_NONNULL n, uint32_t words)
{
    uint64_t borrow = 0;
    uint32_t i;
    for (i = 0; i < words; i++) {
        const uint64_t difference = (uint64_t)a->word[i] - n->word[i] - borrow;
        a->word[i] = (uint32_t)difference;
        borrow = (difference >> 32) & 1;
    }
}

// Montgomery multiplication: a * b / 2^(32 * words) mod n, for an odd n and a, b below it. The result is written
// last, so it may be a or b
static void rsa_montgomery_multiply(struct rsa_number* U_NONNULL result, const struct rsa_number* U_NONNULL a,
                                    const struct rsa_number* U_NONNULL b, const struct rsa_number* U_NONNULL n,
                                    uint32_t words, uint32_t n_inverse)
{
    struct rsa_number t;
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

        m = t.word[0] * n_inverse;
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
    if (t.word[words] != 0 || !rsa_below(&t, n, words))
        rsa_subtract(&t, n, words);
    t.word[words] = 0;
    t.word[words + 1] = 0;
    *result = t;
}

// Returns base^exponent mod n, for an odd n and a base below it
static void rsa_power_modulo(struct rsa_number* U_NONNULL result, const struct rsa_number* U_NONNULL base,
                             uint32_t exponent, const struct rsa_number* U_NONNULL n, uint32_t words)
{
    struct rsa_number r2;
    struct rsa_number x;
    struct rsa_number one;
    uint32_t inverse = n->word[0];
    uint32_t i, j;
    int bit;

    // Each step doubles the low bits that are right in 1/n mod 2^32, and an odd n starts with three
    for (i = 0; i < 4; i++)
        inverse *= 2 - n->word[0] * inverse;
    inverse = 0 - inverse;

    // Montgomery form needs 2^(64 * words) mod n, which doubling 1 that many times gives
    memset(&r2, 0, sizeof(r2));
    r2.word[0] = 1;
    for (i = 0; i < 64 * words; i++) {
        uint32_t carry = 0;
        for (j = 0; j <= words; j++) {
            const uint32_t next = r2.word[j] >> 31;
            r2.word[j] = (r2.word[j] << 1) | carry;
            carry = next;
        }
        if (r2.word[words] != 0 || !rsa_below(&r2, n, words))
            rsa_subtract(&r2, n, words);
        r2.word[words] = 0;
    }

    memset(&one, 0, sizeof(one));
    one.word[0] = 1;
    rsa_montgomery_multiply(&x, base, &r2, n, words, inverse);
    rsa_montgomery_multiply(result, &one, &r2, n, words, inverse);
    for (bit = 31; bit >= 0; bit--) {
        rsa_montgomery_multiply(result, result, result, n, words, inverse);
        if ((exponent >> bit) & 1)
            rsa_montgomery_multiply(result, result, &x, n, words, inverse);
    }
    rsa_montgomery_multiply(result, result, &one, n, words, inverse);
}

// Hashes the data with an algorithm Boot Guard signs with, and returns the hash size, or 0 for another algorithm
static uint32_t rsa_hash(uint16_t algorithm, const uint8_t* U_COUNTED_BY(size) U_NONNULL data, uint32_t size,
                         uint8_t* U_COUNTED_BY(RSA_MAX_HASH_SIZE) U_NONNULL hash)
{
    if (algorithm == TCG_HASH_ALGORITHM_ID_SHA256) {
        sha256(data, size, hash);
        return SHA256_HASH_SIZE;
    }
    if (algorithm == TCG_HASH_ALGORITHM_ID_SHA384) {
        sha384(data, size, hash);
        return SHA384_HASH_SIZE;
    }
    return 0;
}

// 00 01 FF..FF 00, then the DER DigestInfo of the hash
static enum rsa_signature_check rsa_check_pkcs1(const uint8_t* U_COUNTED_BY(size) U_NONNULL em, uint32_t size,
                                                const uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash,
                                                uint32_t hash_size, uint16_t hash_algorithm)
{
    static const uint8_t sha256_info[] = { 0x30, 0x31, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                           0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
    static const uint8_t sha384_info[] = { 0x30, 0x41, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                           0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30 };
    const uint8_t* info = hash_algorithm == TCG_HASH_ALGORITHM_ID_SHA256 ? sha256_info : sha384_info;
    const uint32_t info_size = sizeof(sha256_info);
    uint32_t padding_end, i;
    int valid;

    if (size < 11 + info_size + hash_size)
        return RSA_SIGNATURE_INVALID;
    padding_end = size - info_size - hash_size - 1;
    valid = em[0] == 0x00 && em[1] == 0x01 && em[padding_end] == 0x00;
    for (i = 2; i < padding_end; i++)
        valid = valid && em[i] == 0xFF;
    valid = valid
        && memcmp(em + padding_end + 1, info, info_size) == 0
        && memcmp(em + (size - hash_size), hash, hash_size) == 0;
    return valid ? RSA_SIGNATURE_VALID : RSA_SIGNATURE_INVALID;
}

// PSS: masked DB, H, BCh. The top bit of a full-size modulus is outside the encoding, so it must be clear, and
// the salt is as long as DB leaves after its 00..00 01 start. The mask is MGF1, the hashes of H and a counter
static enum rsa_signature_check rsa_check_pss(const uint8_t* U_COUNTED_BY(size) U_NONNULL em, uint32_t size,
                                              const uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash,
                                              uint32_t hash_size, uint16_t hash_algorithm)
{
    uint8_t db[RSA_MAX_SIZE];
    uint8_t seed[RSA_MAX_HASH_SIZE + 4];
    uint8_t mask[RSA_MAX_HASH_SIZE];
    uint8_t prefixed[8 + RSA_MAX_HASH_SIZE + RSA_MAX_SIZE];
    uint8_t expected[RSA_MAX_HASH_SIZE];
    uint32_t db_size, done, counter, one, salt_size, i;

    if (size < hash_size + 2 || em[size - 1] != 0xBC || (em[0] & 0x80) != 0)
        return RSA_SIGNATURE_INVALID;
    db_size = size - hash_size - 1;
    memcpy(seed, em + db_size, hash_size);
    for (done = 0, counter = 0; done < db_size; counter++) {
        seed[hash_size] = (uint8_t)(counter >> 24);
        seed[hash_size + 1] = (uint8_t)(counter >> 16);
        seed[hash_size + 2] = (uint8_t)(counter >> 8);
        seed[hash_size + 3] = (uint8_t)counter;
        rsa_hash(hash_algorithm, seed, hash_size + 4, mask);
        for (i = 0; i < hash_size && done < db_size; i++, done++)
            db[done] = em[done] ^ mask[i];
    }
    db[0] &= 0x7F;
    one = 0;
    while (one < db_size && db[one] == 0)
        one++;
    if (one == db_size || db[one] != 0x01)
        return RSA_SIGNATURE_INVALID;

    salt_size = db_size - one - 1;
    memset(prefixed, 0, 8);
    memcpy(prefixed + 8, hash, hash_size);
    memcpy(prefixed + 8 + hash_size, db + one + 1, salt_size);
    rsa_hash(hash_algorithm, prefixed, 8 + hash_size + salt_size, expected);
    return memcmp(expected, em + db_size, hash_size) == 0 ? RSA_SIGNATURE_VALID : RSA_SIGNATURE_INVALID;
}

// Opens a signature with its public key, which gives the encoded message, as long as the modulus
static enum rsa_signature_check rsa_open(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                         uint32_t modulus_size, uint32_t exponent,
                                         const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                         uint32_t signature_size, uint8_t* U_COUNTED_BY(RSA_MAX_SIZE) U_NONNULL em)
{
    struct rsa_number n;
    struct rsa_number s;
    struct rsa_number m;
    uint32_t words, i;

    // An RSA modulus is odd, and one with its top bit set keeps the PSS encoding as long as the modulus
    if (modulus_size == 0 || modulus_size % 4 != 0 || modulus_size > RSA_MAX_SIZE)
        return RSA_SIGNATURE_NOT_SUPPORTED;
    if (signature_size != modulus_size || (modulus[0] & 0x80) == 0 || (modulus[modulus_size - 1] & 1) == 0)
        return RSA_SIGNATURE_INVALID;

    words = modulus_size / 4;
    rsa_from_bytes(&n, modulus, modulus_size);
    rsa_from_bytes(&s, signature, signature_size);
    if (!rsa_below(&s, &n, words))
        return RSA_SIGNATURE_INVALID;
    rsa_power_modulo(&m, &s, exponent, &n, words);
    for (i = 0; i < modulus_size; i++)
        em[i] = (uint8_t)(m.word[(modulus_size - 1 - i) / 4] >> (8 * ((modulus_size - 1 - i) % 4)));
    return RSA_SIGNATURE_VALID;
}

enum rsa_signature_check rsa_check_signature(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                             uint32_t modulus_size, uint32_t exponent,
                                             const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                             uint32_t signature_size, uint16_t scheme, uint16_t hash_algorithm,
                                             const uint8_t* U_COUNTED_BY(data_size) U_NONNULL data,
                                             uint32_t data_size)
{
    uint8_t em[RSA_MAX_SIZE];
    uint8_t hash[RSA_MAX_HASH_SIZE];
    enum rsa_signature_check opened;
    uint32_t hash_size;

    if (scheme != TCG_SIGNATURE_SCHEME_ID_RSASSA && scheme != TCG_SIGNATURE_SCHEME_ID_RSAPSS)
        return RSA_SIGNATURE_NOT_SUPPORTED;
    hash_size = rsa_hash(hash_algorithm, data, data_size, hash);
    if (hash_size == 0)
        return RSA_SIGNATURE_NOT_SUPPORTED;

    opened = rsa_open(modulus, modulus_size, exponent, signature, signature_size, em);
    if (opened != RSA_SIGNATURE_VALID)
        return opened;
    if (scheme == TCG_SIGNATURE_SCHEME_ID_RSASSA)
        return rsa_check_pkcs1(em, modulus_size, hash, hash_size, hash_algorithm);
    return rsa_check_pss(em, modulus_size, hash, hash_size, hash_algorithm);
}

enum rsa_signature_check rsa_signed_sha256(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                           uint32_t modulus_size, uint32_t exponent,
                                           const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                           uint32_t signature_size,
                                           uint8_t* U_COUNTED_BY(SHA256_HASH_SIZE) U_NONNULL hash)
{
    uint8_t em[RSA_MAX_SIZE];
    uint8_t signed_hash[SHA256_HASH_SIZE];
    enum rsa_signature_check result = rsa_open(modulus, modulus_size, exponent, signature, signature_size, em);
    if (result != RSA_SIGNATURE_VALID)
        return result;
    if (modulus_size < SHA256_HASH_SIZE)
        return RSA_SIGNATURE_INVALID;

    // The hash is the last part of the message, so comparing it with itself leaves the check of all in front of it
    memcpy(signed_hash, em + (modulus_size - SHA256_HASH_SIZE), SHA256_HASH_SIZE);
    result = rsa_check_pkcs1(em, modulus_size, signed_hash, SHA256_HASH_SIZE, TCG_HASH_ALGORITHM_ID_SHA256);
    if (result == RSA_SIGNATURE_VALID)
        memcpy(hash, signed_hash, SHA256_HASH_SIZE);
    return result;
}
