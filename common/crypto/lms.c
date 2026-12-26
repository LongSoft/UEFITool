/* lms.c

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "lms.h"
#include "sha2.h"
#include <string.h>

// The two bytes behind I and q or a node number, which keep the hashes of the different jobs apart
#define LMS_DOMAIN_PUBLIC  0x8080 // The one-time public key, from the ends of its chains
#define LMS_DOMAIN_MESSAGE 0x8181
#define LMS_DOMAIN_LEAF    0x8282
#define LMS_DOMAIN_NODE    0x8383

// LMS_SHA256_M32_H5 to LMS_SHA256_M32_H25, whose trees have 5 to 25 levels in steps of 5
#define LMS_TYPE_FIRST    5
#define LMS_TYPE_LAST     9
#define LMS_HEIGHT_STEP   5
#define LMS_MAX_HEIGHT    25
#define LMOTS_TYPE_FIRST  1 // LMOTS_SHA256_N32_W1, then W2, W4 and W8
#define LMOTS_TYPE_LAST   4
#define LMOTS_MAX_CHAINS  265         // p of W1
#define LMOTS_DIGEST_SIZE (LMS_N + 2) // The message's hash and its checksum

// Where the parts of what is hashed stand
#define LMS_PREFIX_SIZE  (LMS_IDENTIFIER_SIZE + 4 + 2) // I, q or a node number, and a domain or a chain
#define LMS_CHAIN_STEP   (LMS_PREFIX_SIZE + 1)         // The step of a chain, behind its number
#define LMS_KEY_TYPE     0
#define LMS_KEY_OTS_TYPE 4
#define LMS_KEY_I        8
#define LMS_KEY_ROOT     (LMS_KEY_I + LMS_IDENTIFIER_SIZE)

// Bits per digit of the digest (w), chains (p), and how far the checksum is shifted to the top of its 16 bits
struct lmots_type {
    uint32_t bits;
    uint32_t chains;
    uint32_t shift;
};

// clang-format off
static const struct lmots_type lmots_types[LMOTS_TYPE_LAST] = {
    { 1, 265, 7 },
    { 2, 133, 6 },
    { 4, 67,  4 },
    { 8, 34,  0 },
};
// clang-format on

static uint32_t lms_get32(const uint8_t* U_COUNTED_BY(4) U_NONNULL bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) | ((uint32_t)bytes[2] << 8) | bytes[3];
}

static void lms_put32(uint8_t* U_COUNTED_BY(4) U_NONNULL bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

static void lms_put16(uint8_t* U_COUNTED_BY(2) U_NONNULL bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

// I, then q or a node number, then a domain or the number of a chain: the start of every hash
static void lms_prefix(uint8_t* U_COUNTED_BY(LMS_PREFIX_SIZE) U_NONNULL prefix,
                       const uint8_t* U_COUNTED_BY(LMS_IDENTIFIER_SIZE) U_NONNULL identifier, uint32_t number,
                       uint32_t domain)
{
    memcpy(prefix, identifier, LMS_IDENTIFIER_SIZE);
    lms_put32(prefix + LMS_IDENTIFIER_SIZE, number);
    lms_put16(prefix + LMS_IDENTIFIER_SIZE + 4, domain);
}

// The digit of the digest that the chain of this number signs
static uint32_t lms_digit(const uint8_t* U_COUNTED_BY(LMOTS_DIGEST_SIZE) U_NONNULL digest, uint32_t chain,
                          uint32_t bits)
{
    const uint32_t perByte = 8 / bits;
    const uint32_t shift = 8 - (bits * (chain % perByte) + bits);
    return (digest[chain / perByte] >> shift) & ((1U << bits) - 1);
}

// The height of the tree of an LMS type, or 0 for a type the RFC doesn't define
static uint32_t lms_height(uint32_t type)
{
    if (type < LMS_TYPE_FIRST || type > LMS_TYPE_LAST)
        return 0;
    return (type - LMS_TYPE_FIRST + 1) * LMS_HEIGHT_STEP;
}

static const struct lmots_type* U_NULLABLE lmots_find(uint32_t type)
{
    if (type < LMOTS_TYPE_FIRST || type > LMOTS_TYPE_LAST)
        return NULL;
    return &lmots_types[type - LMOTS_TYPE_FIRST];
}

// q, the LM-OTS type, C and the chains, then the LMS type and the path
static uint32_t lms_size_for(const struct lmots_type* U_NONNULL ots, uint32_t height)
{
    return 4 + 4 + LMS_N + ots->chains * LMS_N + 4 + height * LMS_N;
}

// The size of the LMS signature at the start of the bytes, from the types in it. Unknown types aren't supported,
// and a signature that doesn't fit the bytes is invalid
static enum hss_signature_check lms_size_of(const uint8_t* U_COUNTED_BY(size) U_NONNULL bytes, uint32_t size,
                                            uint32_t* U_NONNULL signature_size)
{
    const struct lmots_type* ots;
    uint32_t typeOffset;
    uint32_t height;
    if (size < 4 + 4)
        return HSS_SIGNATURE_INVALID;
    ots = lmots_find(lms_get32(bytes + 4));
    if (ots == NULL)
        return HSS_SIGNATURE_NOT_SUPPORTED;
    typeOffset = 4 + 4 + LMS_N + ots->chains * LMS_N;
    if (size < typeOffset + 4)
        return HSS_SIGNATURE_INVALID;
    height = lms_height(lms_get32(bytes + typeOffset));
    if (height == 0)
        return HSS_SIGNATURE_NOT_SUPPORTED;
    *signature_size = lms_size_for(ots, height);
    if (*signature_size > size)
        return HSS_SIGNATURE_INVALID;
    return HSS_SIGNATURE_VALID;
}

// The one-time public key, which the chains of the signature end in, given the digest's digits they start at
static void lmots_public_key(const uint8_t* U_COUNTED_BY(LMS_IDENTIFIER_SIZE) U_NONNULL identifier, uint32_t q,
                             uint32_t bits, uint32_t chain_count,
                             const uint8_t* U_COUNTED_BY(LMOTS_DIGEST_SIZE) U_NONNULL digest,
                             const uint8_t* U_COUNTED_BY(chain_count* LMS_N) U_NONNULL chains,
                             uint8_t* U_COUNTED_BY(LMS_N) U_NONNULL key)
{
    // The ends of the chains follow the prefix, as they are hashed together
    uint8_t ends[LMS_PREFIX_SIZE + LMOTS_MAX_CHAINS * LMS_N];
    uint8_t step[LMS_CHAIN_STEP + LMS_N];
    const uint32_t lastStep = (1U << bits) - 1;
    uint32_t chain;
    uint32_t j;
    if (chain_count > LMOTS_MAX_CHAINS)
        return;
    lms_prefix(ends, identifier, q, LMS_DOMAIN_PUBLIC);
    for (chain = 0; chain < chain_count; chain++) {
        uint8_t* end = ends + LMS_PREFIX_SIZE + chain * LMS_N;
        lms_prefix(step, identifier, q, chain);
        memcpy(end, chains + chain * LMS_N, LMS_N);
        for (j = lms_digit(digest, chain, bits); j < lastStep; j++) {
            step[LMS_PREFIX_SIZE] = (uint8_t)j;
            memcpy(step + LMS_CHAIN_STEP, end, LMS_N);
            sha256(step, sizeof(step), end);
        }
    }
    sha256(ends, LMS_PREFIX_SIZE + chain_count * LMS_N, key);
}

// The digest that the one-time key signs: the hash of the message behind its prefix and C, and the checksum of
// the distances of its digits to the last step, shifted to the top of 16 bits
static void lmots_digest(const uint8_t* U_COUNTED_BY(LMS_IDENTIFIER_SIZE) U_NONNULL identifier, uint32_t q,
                         const struct lmots_type* U_NONNULL ots,
                         const uint8_t* U_COUNTED_BY(LMS_N) U_NONNULL randomizer,
                         const uint8_t* U_COUNTED_BY(message_size) U_NULLABLE message, uint32_t message_size,
                         uint8_t* U_COUNTED_BY(LMOTS_DIGEST_SIZE) U_NONNULL digest)
{
    uint8_t prefix[LMS_PREFIX_SIZE + LMS_N];
    const uint32_t lastStep = (1U << ots->bits) - 1;
    uint32_t checksum = 0;
    uint32_t i;
    lms_prefix(prefix, identifier, q, LMS_DOMAIN_MESSAGE);
    memcpy(prefix + LMS_PREFIX_SIZE, randomizer, LMS_N);
    sha256_two(prefix, sizeof(prefix), message, message_size, digest);
    for (i = 0; i < LMS_N * 8 / ots->bits; i++)
        checksum += lastStep - lms_digit(digest, i, ots->bits);
    lms_put16(digest + LMS_N, checksum << ots->shift);
}

uint32_t lms_signature_size(const uint8_t* U_COUNTED_BY(LMS_PUBLIC_KEY_SIZE) U_NONNULL key)
{
    const uint32_t height = lms_tree_height(key);
    const struct lmots_type* ots = lmots_find(lms_get32(key + LMS_KEY_OTS_TYPE));
    if (height == 0 || ots == NULL)
        return 0;
    return lms_size_for(ots, height);
}

uint32_t lms_tree_height(const uint8_t* U_COUNTED_BY(LMS_PUBLIC_KEY_SIZE) U_NONNULL key)
{
    return lms_height(lms_get32(key + LMS_KEY_TYPE));
}

enum hss_signature_check lms_check_signature(const uint8_t* U_COUNTED_BY(LMS_PUBLIC_KEY_SIZE) U_NONNULL key,
                                             const uint8_t* U_COUNTED_BY(size) U_NONNULL signature, uint32_t size,
                                             const uint8_t* U_COUNTED_BY(message_size) U_NULLABLE message,
                                             uint32_t message_size)
{
    const uint8_t* identifier = key + LMS_KEY_I;
    const uint32_t height = lms_height(lms_get32(key + LMS_KEY_TYPE));
    const struct lmots_type* ots = lmots_find(lms_get32(key + LMS_KEY_OTS_TYPE));
    uint8_t digest[LMOTS_DIGEST_SIZE];
    uint8_t node[LMS_PREFIX_SIZE + 2 * LMS_N];
    uint8_t value[LMS_N];
    uint32_t chainsEnd;
    uint32_t q;
    uint32_t number;
    uint32_t level;
    if (height == 0 || ots == NULL)
        return HSS_SIGNATURE_NOT_SUPPORTED;
    if (size != lms_size_for(ots, height))
        return HSS_SIGNATURE_INVALID;
    chainsEnd = 4 + 4 + LMS_N + ots->chains * LMS_N;
    q = lms_get32(signature);
    if (lms_get32(signature + 4) != lms_get32(key + LMS_KEY_OTS_TYPE))
        return HSS_SIGNATURE_INVALID;
    if (lms_get32(signature + chainsEnd) != lms_get32(key + LMS_KEY_TYPE))
        return HSS_SIGNATURE_INVALID;
    if (q >> height != 0)
        return HSS_SIGNATURE_INVALID;

    lmots_digest(identifier, q, ots, signature + 4 + 4, message, message_size, digest);
    lmots_public_key(identifier, q, ots->bits, ots->chains, digest, signature + 4 + 4 + LMS_N, value);

    // The leaf is node 2^height + q. The path gives the other node of each pair on the way up, on the left of a
    // node whose number is odd
    number = (1U << height) + q;
    lms_prefix(node, identifier, number, LMS_DOMAIN_LEAF);
    memcpy(node + LMS_PREFIX_SIZE, value, LMS_N);
    sha256(node, LMS_PREFIX_SIZE + LMS_N, value);
    for (level = 0; level < height; level++) {
        const uint8_t* other = signature + chainsEnd + 4 + level * LMS_N;
        const uint32_t valueAt = LMS_PREFIX_SIZE + (number % 2) * LMS_N;
        const uint32_t otherAt = LMS_PREFIX_SIZE + (1 - number % 2) * LMS_N;
        number >>= 1;
        lms_prefix(node, identifier, number, LMS_DOMAIN_NODE);
        memcpy(node + valueAt, value, LMS_N);
        memcpy(node + otherAt, other, LMS_N);
        sha256(node, sizeof(node), value);
    }
    if (memcmp(value, key + LMS_KEY_ROOT, LMS_N) != 0)
        return HSS_SIGNATURE_INVALID;
    return HSS_SIGNATURE_VALID;
}

enum hss_signature_check hss_check_signature(const uint8_t* U_COUNTED_BY(HSS_PUBLIC_KEY_SIZE) U_NONNULL key,
                                             const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                             uint32_t signature_size,
                                             const uint8_t* U_COUNTED_BY(message_size) U_NULLABLE message,
                                             uint32_t message_size)
{
    const uint32_t levels = lms_get32(key);
    const uint8_t* levelKey = key + 4;
    uint32_t offset = 4;
    uint32_t level;
    if (levels == 0 || levels > HSS_MAX_LEVELS)
        return HSS_SIGNATURE_NOT_SUPPORTED;
    if (signature_size < 4 || lms_get32(signature) != levels - 1)
        return HSS_SIGNATURE_INVALID;

    // Each level but the last signs the public key of the next, which follows its signature
    for (level = 0; level < levels; level++) {
        const uint32_t left = signature_size - offset;
        uint32_t size = 0;
        enum hss_signature_check check = lms_size_of(signature + offset, left, &size);
        if (check != HSS_SIGNATURE_VALID)
            return check;
        if (level + 1 == levels) {
            if (size != left)
                return HSS_SIGNATURE_INVALID;
            return lms_check_signature(levelKey, signature + offset, size, message, message_size);
        }
        if (left - size < LMS_PUBLIC_KEY_SIZE)
            return HSS_SIGNATURE_INVALID;
        check = lms_check_signature(levelKey, signature + offset, size, signature + offset + size,
                                    LMS_PUBLIC_KEY_SIZE);
        if (check != HSS_SIGNATURE_VALID)
            return check;
        levelKey = signature + offset + size;
        offset += size + LMS_PUBLIC_KEY_SIZE;
    }
    return HSS_SIGNATURE_INVALID;
}
