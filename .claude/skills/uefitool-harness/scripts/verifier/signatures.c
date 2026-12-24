// RSA signatures of both schemes that firmware uses, by the public key alone
#include "verify.h"

#define RSASSA         0x14 // The numbers of the schemes that the TCG gave them
#define RSAPSS         0x16
#define MAX_KEY_SIZE   512
#define MAX_WORDS      (MAX_KEY_SIZE / 4)
#define WORD_BITS      32
#define PSS_ZEROS      8 // In front of the hash and the salt
#define PSS_LAST_BYTE  0xbc
#define MAX_PREFIX     19
#define COUNTER_SIZE   4
#define OLDER_EXPONENT 17

typedef struct {
    u16 algorithm;
    u8 prefix[MAX_PREFIX]; // What names the algorithm in front of the hash
    u32 size;
} DigestInfo;

static const DigestInfo DIGEST_INFOS[] = {
    { SHA1, { 0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14 }, 15 },
    { SHA256,
      { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04,
        0x20 },
      19 },
    { SHA384,
      { 0x30, 0x41, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x02, 0x05, 0x00, 0x04,
        0x30 },
      19 },
    { SHA512,
      { 0x30, 0x51, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x03, 0x05, 0x00, 0x04,
        0x40 },
      19 },
};

typedef struct {
    u32 words[MAX_WORDS]; // The lowest one first
} Number;

static int is_below(const Number* left, const Number* right, u32 count)
{
    for (u32 i = count; i > 0; i--) {
        if (left->words[i - 1] != right->words[i - 1])
            return left->words[i - 1] < right->words[i - 1];
    }
    return 0;
}

static void subtract(Number* from, const Number* what, u32 count)
{
    u64 borrow = 0;
    for (u32 i = 0; i < count; i++) {
        const u64 difference = (u64)from->words[i] - what->words[i] - borrow;
        from->words[i] = (u32)difference;
        borrow = (difference >> WORD_BITS) & 1;
    }
}

// Both are below the modulus, and so is the result
static void add(Number* to, const Number* what, const Number* modulus, u32 count)
{
    u64 carry = 0;
    for (u32 i = 0; i < count; i++) {
        carry += (u64)to->words[i] + what->words[i];
        to->words[i] = (u32)carry;
        carry >>= WORD_BITS;
    }
    if (carry != 0 || !is_below(to, modulus, count))
        subtract(to, modulus, count);
}

// Bit by bit, which is slow but easy to see through. A signature needs 17 of these
static void multiply(Number* to, const Number* by, const Number* modulus, u32 count)
{
    Number product;
    for (u32 i = 0; i < count; i++)
        product.words[i] = 0;
    for (u32 bit = count * WORD_BITS; bit > 0; bit--) {
        const Number half = product;
        add(&product, &half, modulus, count);
        if ((by->words[(bit - 1) / WORD_BITS] >> ((bit - 1) % WORD_BITS)) & 1)
            add(&product, to, modulus, count);
    }
    *to = product;
}

// Writes the signature to the power of the exponent, big-endian. Returns 0 for one that isn't below the modulus
static int open_signature(const RsaKey* key, const u8* signature, u32 exponent, u8* out)
{
    const u32 count = key->size / 4;
    Number modulus, base, result;
    if (key->size == 0 || key->size > MAX_KEY_SIZE || key->size % 4 != 0 || !(key->modulus[key->size - 1] & 0x80))
        return 0;
    for (u32 i = 0; i < count; i++) {
        const u8* word = signature + key->size - 4 * (i + 1);
        modulus.words[i] = (u32)number(key->modulus + 4 * i, 4);
        base.words[i] = (u32)word[0] << 24 | (u32)word[1] << 16 | (u32)word[2] << 8 | word[3];
    }
    if (exponent == 0 || !is_below(&base, &modulus, count))
        return 0;
    u32 bit = 1U << (WORD_BITS - 1);
    while (!(exponent & bit))
        bit >>= 1;
    result = base;
    for (bit >>= 1; bit != 0; bit >>= 1) {
        const Number root = result;
        multiply(&result, &root, &modulus, count);
        if (exponent & bit)
            multiply(&result, &base, &modulus, count);
    }
    for (u32 i = 0; i < key->size; i++)
        out[i] = (u8)(result.words[(key->size - 1 - i) / 4] >> (8 * ((key->size - 1 - i) % 4)));
    return 1;
}

// 00 01, then FFh bytes, 00, the name of the algorithm and the hash
static int is_pkcs1(const u8* opened, u32 size, u16 algorithm, const u8* hash, u32 hash_size)
{
    const DigestInfo* info = 0;
    for (u32 i = 0; i < COUNT_OF(DIGEST_INFOS); i++) {
        if (DIGEST_INFOS[i].algorithm == algorithm)
            info = &DIGEST_INFOS[i];
    }
    if (!info || size < info->size + hash_size + 11)
        return 0;
    const u32 name = size - hash_size - info->size;
    return opened[0] == 0
        && opened[1] == 1
        && is_filled(opened + 2, name - 3, 0xff)
        && opened[name - 1] == 0
        && is_same(opened + name, info->prefix, info->size)
        && is_same(opened + size - hash_size, hash, hash_size);
}

// A masked block, a hash and BCh. The block is zeros, 01 and a salt, and the hash covers 8 zeros, the hash of the
// data and that salt
static int is_pss(u8* opened, u32 size, u16 algorithm, const u8* hash, u32 hash_size)
{
    u8 seed[MAX_DIGEST_SIZE + COUNTER_SIZE];
    u8 mask[MAX_DIGEST_SIZE];
    u8 salted[PSS_ZEROS + MAX_DIGEST_SIZE + MAX_KEY_SIZE];
    if (size < 2 * hash_size + 2 || opened[size - 1] != PSS_LAST_BYTE || (opened[0] & 0x80))
        return 0;
    const u32 block = size - hash_size - 1;
    for (u32 i = 0; i < hash_size; i++)
        seed[i] = opened[block + i];
    for (u32 i = 0; i < block; i++) {
        if (i % hash_size == 0) {
            const u32 counter = i / hash_size;
            for (u32 k = 0; k < COUNTER_SIZE; k++)
                seed[hash_size + k] = (u8)(counter >> (8 * (COUNTER_SIZE - 1 - k)));
            digest_bytes(algorithm, seed, hash_size + COUNTER_SIZE, mask);
        }
        opened[i] ^= mask[i % hash_size];
    }
    opened[0] &= 0x7f;
    u32 start = 0;
    while (start < block && opened[start] == 0)
        start++;
    if (start == block || opened[start] != 1)
        return 0;
    start++;
    for (u32 i = 0; i < PSS_ZEROS; i++)
        salted[i] = 0;
    for (u32 i = 0; i < hash_size; i++)
        salted[PSS_ZEROS + i] = hash[i];
    for (u32 i = start; i < block; i++)
        salted[PSS_ZEROS + hash_size + i - start] = opened[i];
    digest_bytes(algorithm, salted, PSS_ZEROS + hash_size + block - start, mask);
    return is_same(mask, opened + block, hash_size);
}

static int is_signed_with(const RsaKey* key, u32 exponent, u16 scheme, u16 algorithm, const u8* hash,
                          const u8* signature)
{
    u8 opened[MAX_KEY_SIZE];
    const u32 hash_size = digest_bytes(algorithm, hash, 0, opened);
    if (hash_size == 0 || !open_signature(key, signature, exponent, opened))
        return 0;
    if (scheme == RSASSA)
        return is_pkcs1(opened, key->size, algorithm, hash, hash_size);
    return scheme == RSAPSS && is_pss(opened, key->size, algorithm, hash, hash_size);
}

// Older modules use the exponent 17 whatever the key states
int is_signed(const RsaKey* key, u16 scheme, u16 algorithm, const u8* hash, const u8* signature)
{
    return is_signed_with(key, key->exponent, scheme, algorithm, hash, signature)
        || is_signed_with(key, OLDER_EXPONENT, scheme, algorithm, hash, signature);
}
