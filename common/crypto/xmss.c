/* xmss.c

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "xmss.h"
#include "sha2.h"
#include <string.h>

// An address (ADRS) has 8 words: the layer, the tree (two words), the type, and four that depend on the type
#define XMSS_ADDRESS_WORDS 8
#define XMSS_ADDRESS_TYPE  3
#define XMSS_ADDRESS_LEAF  4 // Of a one-time key or an L-tree
#define XMSS_ADDRESS_CHAIN 5 // Or the height of a node in a tree
#define XMSS_ADDRESS_STEP  6 // In a chain, or the index of a node in a tree
#define XMSS_ADDRESS_KEY   7 // 0 for a key, 1 and 2 for the masks of the PRF

#define XMSS_TYPE_ONE_TIME 0
#define XMSS_TYPE_LTREE    1
#define XMSS_TYPE_TREE     2

// The first n bytes of what each hash function hashes, which keep them apart
#define XMSS_PREFIX_F       0
#define XMSS_PREFIX_H       1
#define XMSS_PREFIX_MESSAGE 2
#define XMSS_PREFIX_PRF     3

#define XMSS_LAST_STEP      15 // Of a chain, as w is 16
#define XMSS_MESSAGE_CHAINS 64 // The others sign the checksum

static void xmss_set_type(uint32_t* U_COUNTED_BY(XMSS_ADDRESS_WORDS) U_NONNULL address, uint32_t type)
{
    uint32_t i;
    address[XMSS_ADDRESS_TYPE] = type;
    for (i = XMSS_ADDRESS_LEAF; i < XMSS_ADDRESS_WORDS; i++)
        address[i] = 0;
}

static void xmss_put32(uint8_t* U_COUNTED_BY(4) U_NONNULL bytes, uint32_t value)
{
    bytes[0] = (uint8_t)(value >> 24);
    bytes[1] = (uint8_t)(value >> 16);
    bytes[2] = (uint8_t)(value >> 8);
    bytes[3] = (uint8_t)value;
}

// toByte(prefix, n), the key and the data, hashed. The data are one or two blocks of n bytes
static void xmss_hash(uint32_t prefix, const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL key,
                      const uint8_t* U_COUNTED_BY(size) U_NONNULL data, uint32_t size,
                      uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL hash)
{
    uint8_t buffer[4 * XMSS_N];
    if (size > 2 * XMSS_N)
        return;
    memset(buffer, 0, XMSS_N);
    xmss_put32(buffer + XMSS_N - 4, prefix);
    memcpy(buffer + XMSS_N, key, XMSS_N);
    memcpy(buffer + 2 * XMSS_N, data, size);
    sha256(buffer, 2 * XMSS_N + size, hash);
}

static void xmss_prf(const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL seed,
                     const uint32_t* U_COUNTED_BY(XMSS_ADDRESS_WORDS) U_NONNULL address,
                     uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL out)
{
    uint8_t bytes[XMSS_N];
    uint32_t i;
    for (i = 0; i < XMSS_ADDRESS_WORDS; i++)
        xmss_put32(bytes + 4 * i, address[i]);
    xmss_hash(XMSS_PREFIX_PRF, seed, bytes, XMSS_N, out);
}

// F of one block, or H of two, with the key and a mask for each block from the PRF of the seed and the address.
// The result may take the place of the data
static void xmss_masked_hash(uint32_t prefix, const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL seed,
                             uint32_t* U_COUNTED_BY(XMSS_ADDRESS_WORDS) U_NONNULL address,
                             const uint8_t* U_COUNTED_BY(blocks* XMSS_N) U_NONNULL data, uint32_t blocks,
                             uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL out)
{
    uint8_t key[XMSS_N];
    uint8_t mask[XMSS_N];
    uint8_t masked[2 * XMSS_N];
    uint32_t block, i;
    if (blocks > 2)
        return;
    address[XMSS_ADDRESS_KEY] = 0;
    xmss_prf(seed, address, key);
    for (block = 0; block < blocks; block++) {
        address[XMSS_ADDRESS_KEY] = block + 1;
        xmss_prf(seed, address, mask);
        for (i = 0; i < XMSS_N; i++)
            masked[block * XMSS_N + i] = data[block * XMSS_N + i] ^ mask[i];
    }
    xmss_hash(prefix, key, masked, blocks * XMSS_N, out);
}

// Takes a value of a chain from its step to the last one
static void xmss_chain(uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL value, uint32_t step,
                       const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL seed,
                       uint32_t* U_COUNTED_BY(XMSS_ADDRESS_WORDS) U_NONNULL address)
{
    for (; step < XMSS_LAST_STEP; step++) {
        address[XMSS_ADDRESS_STEP] = step;
        xmss_masked_hash(XMSS_PREFIX_F, seed, address, value, 1, value);
    }
}

// The steps each chain of the signature has taken: the message in 4-bit digits, the highest first, then the
// checksum of their distances to the last step, shifted to the top of 16 bits, in three digits
static void xmss_steps(const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL digest,
                       uint32_t* U_COUNTED_BY(XMSS_CHAINS) U_NONNULL steps)
{
    uint32_t checksum = 0;
    uint32_t i;
    for (i = 0; i < XMSS_MESSAGE_CHAINS; i += 2) {
        steps[i] = digest[i / 2] >> 4;
        steps[i + 1] = digest[i / 2] & 0x0F;
    }
    for (i = 0; i < XMSS_MESSAGE_CHAINS; i++)
        checksum += XMSS_LAST_STEP - steps[i];
    checksum <<= 4;
    steps[XMSS_MESSAGE_CHAINS] = (checksum >> 12) & 0x0F;
    steps[XMSS_MESSAGE_CHAINS + 1] = (checksum >> 8) & 0x0F;
    steps[XMSS_MESSAGE_CHAINS + 2] = (checksum >> 4) & 0x0F;
}

// The one-time public key, which the chains of the signature end in, hashed into one node by the L-tree
static void xmss_leaf(const uint8_t* U_COUNTED_BY(XMSS_SIGNATURE_PARTS) U_NONNULL chains,
                      const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL digest,
                      const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL seed, uint32_t index,
                      uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL leaf)
{
    uint8_t nodes[XMSS_SIGNATURE_PARTS];
    uint32_t steps[XMSS_CHAINS];
    uint32_t address[XMSS_ADDRESS_WORDS] = { 0 };
    uint32_t count = XMSS_CHAINS;
    uint32_t i;
    xmss_steps(digest, steps);
    memcpy(nodes, chains, XMSS_SIGNATURE_PARTS);
    xmss_set_type(address, XMSS_TYPE_ONE_TIME);
    address[XMSS_ADDRESS_LEAF] = index;
    for (i = 0; i < XMSS_CHAINS; i++) {
        address[XMSS_ADDRESS_CHAIN] = i;
        xmss_chain(nodes + i * XMSS_N, steps[i], seed, address);
    }

    // Pairs of nodes become one, level by level, and an odd one out goes up as it is
    xmss_set_type(address, XMSS_TYPE_LTREE);
    address[XMSS_ADDRESS_LEAF] = index;
    while (count > 1) {
        for (i = 0; i < count / 2; i++) {
            address[XMSS_ADDRESS_STEP] = i;
            xmss_masked_hash(XMSS_PREFIX_H, seed, address, nodes + 2 * i * XMSS_N, 2, nodes + i * XMSS_N);
        }
        if (count % 2 == 1)
            memmove(nodes + count / 2 * XMSS_N, nodes + (count - 1) * XMSS_N, XMSS_N);
        count = (count + 1) / 2;
        address[XMSS_ADDRESS_CHAIN] += 1;
    }
    memcpy(leaf, nodes, XMSS_N);
}

enum xmss_signature_check xmss_check_signature(const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL root,
                                               const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL seed, uint32_t index,
                                               const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL randomizer,
                                               const uint8_t* U_COUNTED_BY(XMSS_SIGNATURE_PARTS) U_NONNULL chains,
                                               const uint8_t* U_COUNTED_BY(height* XMSS_N) U_NONNULL path,
                                               uint32_t height,
                                               const uint8_t* U_COUNTED_BY(message_size) U_NULLABLE message,
                                               uint32_t message_size)
{
    uint8_t prefix[4 * XMSS_N];
    uint8_t digest[XMSS_N];
    uint8_t node[XMSS_N];
    uint8_t pair[2 * XMSS_N];
    uint32_t address[XMSS_ADDRESS_WORDS] = { 0 };
    uint32_t level;
    if (height == 0 || height > XMSS_MAX_HEIGHT)
        return XMSS_SIGNATURE_NOT_SUPPORTED;
    if (index >> height != 0)
        return XMSS_SIGNATURE_INVALID;

    // The digest the one-time key signs is H_msg of the randomizer, the root and the index, and the message
    memset(prefix, 0, sizeof(prefix));
    xmss_put32(prefix + XMSS_N - 4, XMSS_PREFIX_MESSAGE);
    memcpy(prefix + XMSS_N, randomizer, XMSS_N);
    memcpy(prefix + 2 * XMSS_N, root, XMSS_N);
    xmss_put32(prefix + 4 * XMSS_N - 4, index);
    sha256_two(prefix, sizeof(prefix), message, message_size, digest);
    xmss_leaf(chains, digest, seed, index, node);

    // The path gives the other node of each pair on the way up, on the right of a node whose index is even
    xmss_set_type(address, XMSS_TYPE_TREE);
    address[XMSS_ADDRESS_STEP] = index;
    for (level = 0; level < height; level++) {
        address[XMSS_ADDRESS_CHAIN] = level;
        address[XMSS_ADDRESS_STEP] >>= 1;
        if ((index >> level) % 2 == 0) {
            memcpy(pair, node, XMSS_N);
            memcpy(pair + XMSS_N, path + level * XMSS_N, XMSS_N);
        }
        else {
            memcpy(pair, path + level * XMSS_N, XMSS_N);
            memcpy(pair + XMSS_N, node, XMSS_N);
        }
        xmss_masked_hash(XMSS_PREFIX_H, seed, address, pair, 2, node);
    }
    if (memcmp(node, root, XMSS_N) != 0)
        return XMSS_SIGNATURE_INVALID;
    return XMSS_SIGNATURE_VALID;
}
