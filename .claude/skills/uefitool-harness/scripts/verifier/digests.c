// SHA-1 and SHA-2
#include "verify.h"

#define MAX_BLOCK_SIZE 128
#define MAX_KNOWN      64

// The 32-bit algorithms keep their words in the lower halves
typedef struct {
    u16 algorithm;
    u32 block_size;
    u32 digest_size;
    u64 state[8];
    u8 block[MAX_BLOCK_SIZE];
    u32 used;
    u64 total;
} Hash;

typedef struct {
    u16 algorithm;
    Range range;
    u8 digest[MAX_DIGEST_SIZE];
} Known;

static const u32 K256[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static const u64 K512[80] = {
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
    0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
    0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
    0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
    0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
    0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
    0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
    0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
    0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
    0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
    0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
    0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
    0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
};

static const u64 START1[8] = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476, 0xc3d2e1f0, 0, 0, 0 };
static const u64 START256[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
static const u64 START384[8] = { 0xcbbb9d5dc1059ed8, 0x629a292a367cd507, 0x9159015a3070dd17, 0x152fecd8f70e5939,
                                 0x67332667ffc00b31, 0x8eb44a8768581511, 0xdb0c2e0d64f98fa7, 0x47b5481dbefa4fa4 };
static const u64 START512[8] = { 0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1,
                                 0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179 };

// The digests of single ranges, as several formats cover the same volume
static Known known[MAX_KNOWN];
static u32 known_count;

static u32 left32(u32 x, u32 n)
{
    return x << n | x >> (32 - n);
}

static u32 right32(u32 x, u32 n)
{
    return x >> n | x << (32 - n);
}

static u64 right64(u64 x, u32 n)
{
    return x >> n | x << (64 - n);
}

static u64 big_endian(const u8* bytes, u32 size)
{
    u64 value = 0;
    for (u32 i = 0; i < size; i++)
        value = value << 8 | bytes[i];
    return value;
}

static void block_sha1(u64* state, const u8* block)
{
    u32 w[80];
    u32 s[5];
    for (u32 i = 0; i < 16; i++)
        w[i] = (u32)big_endian(block + 4 * i, 4);
    for (u32 i = 16; i < 80; i++)
        w[i] = left32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (u32 i = 0; i < 5; i++)
        s[i] = (u32)state[i];
    for (u32 i = 0; i < 80; i++) {
        u32 f = (s[1] ^ s[2] ^ s[3]) + 0xca62c1d6;
        if (i < 20)
            f = ((s[1] & s[2]) | (~s[1] & s[3])) + 0x5a827999;
        else if (i < 40)
            f = (s[1] ^ s[2] ^ s[3]) + 0x6ed9eba1;
        else if (i < 60)
            f = ((s[1] & s[2]) | (s[1] & s[3]) | (s[2] & s[3])) + 0x8f1bbcdc;
        const u32 next = left32(s[0], 5) + f + s[4] + w[i];
        s[4] = s[3];
        s[3] = s[2];
        s[2] = left32(s[1], 30);
        s[1] = s[0];
        s[0] = next;
    }
    for (u32 i = 0; i < 5; i++)
        state[i] = (u32)(state[i] + s[i]);
}

static void block_sha256(u64* state, const u8* block)
{
    u32 w[64];
    u32 s[8];
    for (u32 i = 0; i < 16; i++)
        w[i] = (u32)big_endian(block + 4 * i, 4);
    for (u32 i = 16; i < 64; i++) {
        const u32 a = right32(w[i - 15], 7) ^ right32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const u32 b = right32(w[i - 2], 17) ^ right32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + a + w[i - 7] + b;
    }
    for (u32 i = 0; i < 8; i++)
        s[i] = (u32)state[i];
    for (u32 i = 0; i < 64; i++) {
        const u32 a = right32(s[4], 6) ^ right32(s[4], 11) ^ right32(s[4], 25);
        const u32 b = right32(s[0], 2) ^ right32(s[0], 13) ^ right32(s[0], 22);
        const u32 one = s[7] + a + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K256[i] + w[i];
        const u32 two = b + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        for (u32 k = 7; k > 0; k--)
            s[k] = s[k - 1];
        s[4] += one;
        s[0] = one + two;
    }
    for (u32 i = 0; i < 8; i++)
        state[i] = (u32)(state[i] + s[i]);
}

static void block_sha512(u64* state, const u8* block)
{
    u64 w[80];
    u64 s[8];
    for (u32 i = 0; i < 16; i++)
        w[i] = big_endian(block + 8 * i, 8);
    for (u32 i = 16; i < 80; i++) {
        const u64 a = right64(w[i - 15], 1) ^ right64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        const u64 b = right64(w[i - 2], 19) ^ right64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + a + w[i - 7] + b;
    }
    for (u32 i = 0; i < 8; i++)
        s[i] = state[i];
    for (u32 i = 0; i < 80; i++) {
        const u64 a = right64(s[4], 14) ^ right64(s[4], 18) ^ right64(s[4], 41);
        const u64 b = right64(s[0], 28) ^ right64(s[0], 34) ^ right64(s[0], 39);
        const u64 one = s[7] + a + ((s[4] & s[5]) ^ (~s[4] & s[6])) + K512[i] + w[i];
        const u64 two = b + ((s[0] & s[1]) ^ (s[0] & s[2]) ^ (s[1] & s[2]));
        for (u32 k = 7; k > 0; k--)
            s[k] = s[k - 1];
        s[4] += one;
        s[0] = one + two;
    }
    for (u32 i = 0; i < 8; i++)
        state[i] += s[i];
}

static int start(Hash* hash, u16 algorithm)
{
    const u64* state = START1;
    hash->algorithm = algorithm;
    hash->block_size = 64;
    hash->used = 0;
    hash->total = 0;
    switch (algorithm) {
        case SHA1: hash->digest_size = 20; break;
        case SHA256:
            hash->digest_size = 32;
            state = START256;
            break;
        case SHA384:
            hash->digest_size = 48;
            hash->block_size = 128;
            state = START384;
            break;
        case SHA512:
            hash->digest_size = 64;
            hash->block_size = 128;
            state = START512;
            break;
        default: return 0;
    }
    for (u32 i = 0; i < 8; i++)
        hash->state[i] = state[i];
    return 1;
}

static void add_block(Hash* hash, const u8* block)
{
    if (hash->algorithm == SHA1)
        block_sha1(hash->state, block);
    else if (hash->algorithm == SHA256)
        block_sha256(hash->state, block);
    else
        block_sha512(hash->state, block);
}

static void add(Hash* hash, const u8* bytes, u64 size)
{
    hash->total += size;
    while (size > 0) {
        if (hash->used == 0 && size >= hash->block_size) {
            add_block(hash, bytes);
            bytes += hash->block_size;
            size -= hash->block_size;
            continue;
        }
        hash->block[hash->used] = *bytes;
        hash->used++;
        bytes++;
        size--;
        if (hash->used == hash->block_size) {
            add_block(hash, hash->block);
            hash->used = 0;
        }
    }
}

// A bit that is set, zeros, and the number of bits in two words, which end the last block. No image has 2^64
// bits, so the first of two 64-bit words is zero
static void finish(Hash* hash, u8* out)
{
    static const u8 mark = 0x80;
    static const u8 zero = 0;
    const u64 bits = hash->total * 8;
    const u32 word_size = hash->block_size / 16;
    u8 size[8];
    add(hash, &mark, 1);
    while (hash->used != hash->block_size - 2 * word_size)
        add(hash, &zero, 1);
    while (hash->used != hash->block_size - 8)
        add(hash, &zero, 1);
    for (u32 i = 0; i < 8; i++)
        size[i] = (u8)(bits >> (56 - 8 * i));
    add(hash, size, 8);
    for (u32 i = 0; i < hash->digest_size; i++)
        out[i] = (u8)(hash->state[i / word_size] >> (8 * (word_size - 1 - i % word_size)));
}

static const Known* find_known(u16 algorithm, Range range)
{
    for (u32 i = 0; i < known_count; i++) {
        const Known* one = &known[i];
        if (one->algorithm == algorithm && one->range.offset == range.offset && one->range.size == range.size)
            return one;
    }
    return 0;
}

u32 digest_bytes(u16 algorithm, const u8* bytes, u32 size, u8* out)
{
    Hash hash;
    if (!start(&hash, algorithm))
        return 0;
    add(&hash, bytes, size);
    finish(&hash, out);
    return hash.digest_size;
}

u32 digest_blank(u16 algorithm, u64 size, u8* out)
{
    static const u8 blank = 0xff;
    Hash hash;
    if (!start(&hash, algorithm))
        return 0;
    for (u64 i = 0; i < size; i++)
        add(&hash, &blank, 1);
    finish(&hash, out);
    return hash.digest_size;
}

u32 digest(u16 algorithm, const Flash* flash, const Range* ranges, u32 count, u8* out)
{
    Hash hash;
    if (!start(&hash, algorithm))
        return 0;
    const Known* old = 0;
    if (count == 1)
        old = find_known(algorithm, ranges[0]);
    if (old) {
        for (u32 i = 0; i < hash.digest_size; i++)
            out[i] = old->digest[i];
        return hash.digest_size;
    }
    for (u32 i = 0; i < count; i++)
        add(&hash, flash->bytes + ranges[i].offset, ranges[i].size);
    finish(&hash, out);
    if (count == 1 && known_count < MAX_KNOWN) {
        Known* new = &known[known_count];
        known_count++;
        new->algorithm = algorithm;
        new->range = ranges[0];
        for (u32 i = 0; i < hash.digest_size; i++)
            new->digest[i] = out[i];
    }
    return hash.digest_size;
}
