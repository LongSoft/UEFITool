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
#include "sha2.h"
#include "modular.h"
#include <string.h>

// Keys go up to 8192 bits, well above Boot Guard's 2048 and 3072, and the longest hash is SHA512's
#define RSA_MAX_SIZE      MODULAR_MAX_SIZE
#define RSA_MAX_HASH_SIZE SHA512_HASH_SIZE
#define RSA_MIN_EXPONENT  3

// Hashes the data with an algorithm that signatures are made with, and returns the hash size, or 0 for another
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
    if (algorithm == TCG_HASH_ALGORITHM_ID_SHA512) {
        sha512(data, size, hash);
        return SHA512_HASH_SIZE;
    }
    return 0;
}

// 00 01 FF..FF 00 in front of what is signed, with at least 8 bytes of FFh
static int rsa_is_padded(const uint8_t* U_COUNTED_BY(size) U_NONNULL em, uint32_t size, uint32_t signed_size)
{
    uint32_t padding_end, i;
    int valid;

    if (size < 11 || signed_size > size - 11)
        return 0;
    padding_end = size - signed_size - 1;
    valid = em[0] == 0x00 && em[1] == 0x01 && em[padding_end] == 0x00;
    for (i = 2; i < padding_end; i++)
        valid = valid && em[i] == 0xFF;
    return valid;
}

// The padding, then the DER DigestInfo of the hash
static enum rsa_signature_check rsa_check_pkcs1(const uint8_t* U_COUNTED_BY(size) U_NONNULL em, uint32_t size,
                                                const uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash,
                                                uint32_t hash_size, uint16_t hash_algorithm)
{
    static const uint8_t sha1_info[] = { 0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2B, 0x0E,
                                         0x03, 0x02, 0x1A, 0x05, 0x00, 0x04, 0x14 };
    static const uint8_t sha256_info[] = { 0x30, 0x31, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                           0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
    static const uint8_t sha384_info[] = { 0x30, 0x41, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                           0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04, 0x30 };
    static const uint8_t sha512_info[] = { 0x30, 0x51, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
                                           0x65, 0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04, 0x40 };
    const uint8_t* info = sha256_info;
    uint32_t info_size = sizeof(sha256_info);
    if (hash_algorithm == TCG_HASH_ALGORITHM_ID_SHA1) {
        info = sha1_info;
        info_size = sizeof(sha1_info);
    }
    if (hash_algorithm == TCG_HASH_ALGORITHM_ID_SHA384)
        info = sha384_info;
    if (hash_algorithm == TCG_HASH_ALGORITHM_ID_SHA512)
        info = sha512_info;
    if (!rsa_is_padded(em, size, info_size + hash_size)
        || memcmp(em + (size - hash_size - info_size), info, info_size) != 0
        || memcmp(em + (size - hash_size), hash, hash_size) != 0)
        return RSA_SIGNATURE_INVALID;
    return RSA_SIGNATURE_VALID;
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
    struct modular_modulus n;
    struct modular_number s;
    struct modular_number e;

    // No private key fits an even exponent, and with 1 every message is its own signature
    if (exponent < RSA_MIN_EXPONENT || exponent % 2 == 0)
        return RSA_SIGNATURE_INVALID;

    // An RSA modulus is odd. Some keys have fewer bits than their field, but the message is as long as the field
    // only if the first byte isn't 0
    if (modulus_size == 0 || modulus_size % 4 != 0 || modulus_size > RSA_MAX_SIZE)
        return RSA_SIGNATURE_NOT_SUPPORTED;
    if (signature_size != modulus_size || modulus[0] == 0 || (modulus[modulus_size - 1] & 1) == 0)
        return RSA_SIGNATURE_INVALID;

    modular_set_modulus(&n, modulus, modulus_size);
    modular_from_bytes(&s, signature, signature_size);
    if (!modular_below(&s, &n.n, n.words))
        return RSA_SIGNATURE_INVALID;
    memset(&e, 0, sizeof(e));
    e.word[0] = exponent;
    modular_enter(&s, &s, &n);
    modular_power(&s, &s, &e, 1, &n);
    modular_leave(&s, &s, &n);
    modular_to_bytes(em, modulus_size, &s);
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
    // The PSS encoding depends on the number of bits, and only keys that have all of them were seen with it
    if (scheme == TCG_SIGNATURE_SCHEME_ID_RSAPSS && modulus_size != 0 && modulus[0] < 0x80)
        return RSA_SIGNATURE_NOT_SUPPORTED;

    opened = rsa_open(modulus, modulus_size, exponent, signature, signature_size, em);
    if (opened != RSA_SIGNATURE_VALID)
        return opened;
    if (scheme == TCG_SIGNATURE_SCHEME_ID_RSASSA)
        return rsa_check_pkcs1(em, modulus_size, hash, hash_size, hash_algorithm);
    return rsa_check_pss(em, modulus_size, hash, hash_size, hash_algorithm);
}

enum rsa_signature_check rsa_signed_hash(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                         uint32_t modulus_size, uint32_t exponent,
                                         const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                         uint32_t signature_size, uint16_t hash_algorithm,
                                         uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash, uint32_t hash_size)
{
    uint8_t em[RSA_MAX_SIZE];
    uint8_t signed_hash[RSA_MAX_HASH_SIZE];
    enum rsa_signature_check result;
    uint32_t algorithm_size = 0;

    if (hash_algorithm == TCG_HASH_ALGORITHM_ID_SHA1)
        algorithm_size = SHA1_HASH_SIZE;
    if (hash_algorithm == TCG_HASH_ALGORITHM_ID_SHA256)
        algorithm_size = SHA256_HASH_SIZE;
    if (hash_algorithm == TCG_HASH_ALGORITHM_ID_SHA384)
        algorithm_size = SHA384_HASH_SIZE;
    if (algorithm_size == 0 || hash_size != algorithm_size)
        return RSA_SIGNATURE_NOT_SUPPORTED;
    result = rsa_open(modulus, modulus_size, exponent, signature, signature_size, em);
    if (result != RSA_SIGNATURE_VALID)
        return result;
    if (modulus_size < hash_size)
        return RSA_SIGNATURE_INVALID;

    // The hash is the last part of the message, so comparing it with itself leaves the check of all in front of it
    memcpy(signed_hash, em + (modulus_size - hash_size), hash_size);
    result = rsa_check_pkcs1(em, modulus_size, signed_hash, hash_size, hash_algorithm);
    if (result == RSA_SIGNATURE_VALID)
        memcpy(hash, signed_hash, hash_size);
    return result;
}

enum rsa_signature_check rsa_check_bare_hash(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                             uint32_t modulus_size, uint32_t exponent,
                                             const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                             uint32_t signature_size,
                                             const uint8_t* U_COUNTED_BY(hash_size) U_NULLABLE hash,
                                             uint32_t hash_size)
{
    uint8_t em[RSA_MAX_SIZE];
    const enum rsa_signature_check opened =
        rsa_open(modulus, modulus_size, exponent, signature, signature_size, em);
    if (opened != RSA_SIGNATURE_VALID)
        return opened;
    if (hash_size == 0
        || !rsa_is_padded(em, modulus_size, hash_size)
        || memcmp(em + (modulus_size - hash_size), hash, hash_size) != 0)
        return RSA_SIGNATURE_INVALID;
    return RSA_SIGNATURE_VALID;
}

enum rsa_signature_check rsa_zero_padded_hash(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                              uint32_t modulus_size, uint32_t exponent,
                                              const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                              uint32_t signature_size,
                                              uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash, uint32_t hash_size)
{
    uint8_t em[RSA_MAX_SIZE];
    uint32_t i;
    const enum rsa_signature_check opened =
        rsa_open(modulus, modulus_size, exponent, signature, signature_size, em);
    if (opened != RSA_SIGNATURE_VALID)
        return opened;
    if (hash_size >= modulus_size)
        return RSA_SIGNATURE_INVALID;
    for (i = 0; i < modulus_size - hash_size; i++) {
        if (em[i] != 0)
            return RSA_SIGNATURE_INVALID;
    }
    memcpy(hash, em + (modulus_size - hash_size), hash_size);
    return RSA_SIGNATURE_VALID;
}
