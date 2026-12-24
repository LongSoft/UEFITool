// The manifests of Intel Boot Guard that the FIT leads to: their signatures, the hash of the key that signs the
// boot policy, and the hashes of the initial boot block (IBB)
#include "verify.h"

#define FOUR_GB        0x100000000ULL
#define TAG_SIZE       8
#define FIT_POINTER    0x40 // From 4 GB downwards
#define FIT_ENTRY_SIZE 16
#define FIT_COUNT      8
#define FIT_TYPE       14
#define FIT_TYPE_MASK  0x7f
#define KEY_MANIFEST   0x0b
#define BOOT_POLICY    0x0c

#define VERSION           8
#define VERSION_2         0x20
#define SIGNATURE_OFFSET  12 // Of the field with the offset of the key signature, in version 2
#define MIN_MANIFEST_SIZE 16
#define HASH_HEADER_SIZE  4
#define KM_V1_HASH        12
#define KM_V2_HASH_COUNT  22
#define KM_V2_FIRST_HASH  24
#define KM_V2_USAGE_SIZE  8
#define KM_USAGE_POLICY   1

#define KEY_HEADER_SIZE       6
#define KEY_ALGORITHM         1
#define KEY_BITS              4
#define KEY_RSA               1
#define EXPONENT_SIZE         4
#define SIGNATURE_HEADER_SIZE 7
#define SIGNATURE_BITS        3
#define SIGNATURE_HASH        5
#define MAX_KEY_BITS          4096

#define POLICY_V1_HEADER_SIZE 16
#define POLICY_V2_HEADER_SIZE 10 // Where its field is
#define ELEMENT_V1_SIZE       9
#define ELEMENT_V2_SIZE       12
#define ELEMENT_TOTAL_SIZE    10
#define IBB_V1_HASH           96 // Its header, from the start of the element
#define IBB_V1_SEGMENT_COUNT  132
#define IBB_V2_POST_HASH      60
#define IBB_V2_HASH_COUNT     6
#define IBB_V2_HASHES         8
#define IBB_V2_COUNT_FIELD    3
#define SEGMENT_SIZE          12
#define SEGMENT_FLAGS         2
#define SEGMENT_ADDRESS       4
#define SEGMENT_LENGTH        8
#define MAX_SEGMENTS          255

typedef struct {
    u64 offset; // Of the manifest
    u64 signed_size;
    u64 size;
    RsaKey key;
    u16 scheme;
    u16 algorithm;
    const u8* signature;
} Manifest;

static int has_tag(const Flash* flash, u64 offset, const char* tag)
{
    return is_inside(flash, offset, TAG_SIZE) && is_same(flash->bytes + offset, (const u8*)tag, TAG_SIZE);
}

// Reads the key and the signature at this offset, which end the manifest
static int read_key_signature(const Flash* flash, u64 offset, Manifest* manifest)
{
    if (!is_inside(flash, offset, KEY_HEADER_SIZE + EXPONENT_SIZE))
        return 0;
    const u8* key = flash->bytes + offset;
    const u32 bits = (u32)number(key + KEY_BITS, 2);
    const u32 size = bits / 8;
    if (number(key + KEY_ALGORITHM, 2) != KEY_RSA || size == 0 || bits > MAX_KEY_BITS)
        return 0;
    const u64 header = offset + KEY_HEADER_SIZE + EXPONENT_SIZE + size;
    if (!is_inside(flash, header, SIGNATURE_HEADER_SIZE + size))
        return 0;
    const u8* signature = flash->bytes + header;
    manifest->key.modulus = key + KEY_HEADER_SIZE + EXPONENT_SIZE;
    manifest->key.size = size;
    manifest->key.exponent = (u32)number(key + KEY_HEADER_SIZE, EXPONENT_SIZE);
    manifest->scheme = (u16)number(signature, 2);
    manifest->algorithm = (u16)number(signature + SIGNATURE_HASH, 2);
    manifest->signature = signature + SIGNATURE_HEADER_SIZE;
    manifest->size = header + SIGNATURE_HEADER_SIZE + size - manifest->offset;
    return number(signature + SIGNATURE_BITS, 2) == bits;
}

static int read_key_manifest(const Flash* flash, u64 offset, Manifest* manifest)
{
    if (!has_tag(flash, offset, "__KEYM__") || !is_inside(flash, offset, MIN_MANIFEST_SIZE))
        return 0;
    const u8* bytes = flash->bytes + offset;
    manifest->offset = offset;
    manifest->signed_size = KM_V1_HASH + HASH_HEADER_SIZE + number(bytes + KM_V1_HASH + 2, 2);
    if (bytes[VERSION] >= VERSION_2)
        manifest->signed_size = number(bytes + SIGNATURE_OFFSET, 2);
    return is_inside(flash, offset, manifest->signed_size)
        && read_key_signature(flash, offset + manifest->signed_size, manifest);
}

// Returns the size of an IBB element of version 1, 0 if it isn't there
static u64 size_of_ibb_v1(const Flash* flash, u64 offset)
{
    if (!has_tag(flash, offset, "__IBBS__") || !is_inside(flash, offset, IBB_V1_SEGMENT_COUNT + 1))
        return 0;
    return IBB_V1_SEGMENT_COUNT + 1 + (u64)flash->bytes[offset + IBB_V1_SEGMENT_COUNT] * SEGMENT_SIZE;
}

// In version 1 no element says how large it is, so the one with the signature is searched behind the IBB
static int read_boot_policy(const Flash* flash, u64 offset, Manifest* manifest)
{
    if (!has_tag(flash, offset, "__ACBP__") || !is_inside(flash, offset, MIN_MANIFEST_SIZE))
        return 0;
    const u8* bytes = flash->bytes + offset;
    manifest->offset = offset;
    if (bytes[VERSION] >= VERSION_2) {
        manifest->signed_size = number(bytes + SIGNATURE_OFFSET, 2);
        return is_inside(flash, offset, manifest->signed_size)
            && read_key_signature(flash, offset + manifest->signed_size, manifest);
    }
    const u64 ibb = size_of_ibb_v1(flash, offset + POLICY_V1_HEADER_SIZE);
    u64 end = offset + POLICY_V1_HEADER_SIZE + ibb;
    while (ibb != 0 && is_inside(flash, end, TAG_SIZE) && !has_tag(flash, end, "__PMSG__"))
        end++;
    manifest->signed_size = end - offset;
    return ibb != 0
        && has_tag(flash, end, "__PMSG__")
        && read_key_signature(flash, end + ELEMENT_V1_SIZE, manifest);
}

static void verify_signature(const Flash* flash, const char* mechanism, const Manifest* manifest)
{
    const Range range = { manifest->offset, manifest->signed_size };
    u8 hash[MAX_DIGEST_SIZE];
    if (digest(manifest->algorithm, flash, &range, 1, hash) == 0)
        return;
    const int is_right =
        is_signed(&manifest->key, manifest->scheme, manifest->algorithm, hash, manifest->signature);
    report(mechanism, is_right ? RIGHT : WRONG, range.offset + range.size, &range, 1);
}

// Tells whether a hash with a header in front of it is that of the key
static void verify_key_hash(const Flash* flash, u64 offset, const RsaKey* key)
{
    u8 hash[MAX_DIGEST_SIZE];
    const u8* header = flash->bytes + offset;
    const u32 size = digest_bytes((u16)number(header, 2), key->modulus, key->size, hash);
    if (size == 0 || size != number(header + 2, 2) || !is_inside(flash, offset, HASH_HEADER_SIZE + size))
        return;
    report("boot-policy-key", is_same(hash, header + HASH_HEADER_SIZE, size) ? RIGHT : WRONG,
           offset + HASH_HEADER_SIZE, 0, 0);
}

static void verify_policy_key(const Flash* flash, const Manifest* manifest, const RsaKey* key)
{
    const u8* bytes = flash->bytes + manifest->offset;
    const u64 end = manifest->offset + manifest->signed_size;
    if (bytes[VERSION] < VERSION_2) {
        verify_key_hash(flash, manifest->offset + KM_V1_HASH, key);
        return;
    }
    if (manifest->signed_size < KM_V2_FIRST_HASH)
        return;
    const u64 count = number(bytes + KM_V2_HASH_COUNT, 2);
    u64 offset = manifest->offset + KM_V2_FIRST_HASH;
    for (u64 i = 0; i < count && offset + KM_V2_USAGE_SIZE + HASH_HEADER_SIZE <= end; i++) {
        const u64 hash = offset + KM_V2_USAGE_SIZE;
        if (number(flash->bytes + offset, KM_V2_USAGE_SIZE) & KM_USAGE_POLICY)
            verify_key_hash(flash, hash, key);
        offset = hash + HASH_HEADER_SIZE + number(flash->bytes + hash + 2, 2);
    }
}

// Reads the segments that are hashed. Returns 0 if one of them isn't in the image
static u32 read_segments(const Flash* flash, u64 offset, u32 count, Range* segments)
{
    u32 used = 0;
    if (!is_inside(flash, offset, (u64)count * SEGMENT_SIZE))
        return 0;
    for (u32 i = 0; i < count; i++) {
        const u8* segment = flash->bytes + offset + (u64)i * SEGMENT_SIZE;
        if (number(segment + SEGMENT_FLAGS, 2) != 0)
            continue;
        if (!range_at(flash, number(segment + SEGMENT_ADDRESS, 4), number(segment + SEGMENT_LENGTH, 4),
                      &segments[used]))
            return 0;
        used++;
    }
    return used;
}

static void verify_ibb_hash(const Flash* flash, u64 offset, const Range* segments, u32 count)
{
    u8 hash[MAX_DIGEST_SIZE];
    const u8* header = flash->bytes + offset;
    if (!is_inside(flash, offset, HASH_HEADER_SIZE))
        return;
    const u32 size = digest((u16)number(header, 2), flash, segments, count, hash);
    if (size == 0 || size != number(header + 2, 2) || !is_inside(flash, offset, HASH_HEADER_SIZE + size))
        return;
    report("boot-guard-ibb", is_same(hash, header + HASH_HEADER_SIZE, size) ? RIGHT : WRONG,
           offset + HASH_HEADER_SIZE, segments, count);
}

static void verify_ibb_v1(const Flash* flash, u64 offset)
{
    Range segments[MAX_SEGMENTS];
    const u32 count = read_segments(flash, offset + IBB_V1_SEGMENT_COUNT + 1,
                                    flash->bytes[offset + IBB_V1_SEGMENT_COUNT], segments);
    if (count > 0)
        verify_ibb_hash(flash, offset + IBB_V1_HASH, segments, count);
}

// Returns the offset behind a hash with a header, or 0 if that is behind the end
static u64 behind_hash(const Flash* flash, u64 offset, u64 end)
{
    if (offset == 0 || offset + HASH_HEADER_SIZE > end)
        return 0;
    offset += HASH_HEADER_SIZE + number(flash->bytes + offset + 2, 2);
    return offset <= end ? offset : 0;
}

// The hash of the part behind the IBB, the entry point, the hashes, that of the rest of the BIOS and the segments
static void verify_ibb_v2(const Flash* flash, u64 offset, u64 end)
{
    Range segments[MAX_SEGMENTS];
    const u64 numbers = behind_hash(flash, offset + IBB_V2_POST_HASH, end);
    if (numbers == 0 || numbers + IBB_V2_HASHES > end)
        return;
    const u64 hash_count = number(flash->bytes + numbers + IBB_V2_HASH_COUNT, 2);
    u64 at = numbers + IBB_V2_HASHES;
    for (u64 i = 0; i < hash_count && at != 0; i++)
        at = behind_hash(flash, at, end);
    at = behind_hash(flash, at, end);
    if (at == 0 || at + IBB_V2_COUNT_FIELD >= end)
        return;
    const u32 count =
        read_segments(flash, at + IBB_V2_COUNT_FIELD + 1, flash->bytes[at + IBB_V2_COUNT_FIELD], segments);
    at = numbers + IBB_V2_HASHES;
    for (u64 i = 0; i < hash_count && count > 0; i++) {
        verify_ibb_hash(flash, at, segments, count);
        at = behind_hash(flash, at, end);
    }
}

static void verify_ibbs(const Flash* flash, const Manifest* policy)
{
    const u8* bytes = flash->bytes + policy->offset;
    const u64 end = policy->offset + policy->signed_size;
    if (bytes[VERSION] < VERSION_2) {
        verify_ibb_v1(flash, policy->offset + POLICY_V1_HEADER_SIZE);
        return;
    }
    u64 offset = policy->offset + number(bytes + POLICY_V2_HEADER_SIZE, 2);
    while (offset + ELEMENT_V2_SIZE <= end) {
        const u64 size = number(flash->bytes + offset + ELEMENT_TOTAL_SIZE, 2);
        if (size < ELEMENT_V2_SIZE || offset + size > end)
            return;
        if (has_tag(flash, offset, "__IBBS__"))
            verify_ibb_v2(flash, offset, offset + size);
        offset += size;
    }
}

typedef int (*Reader)(const Flash*, u64, Manifest*);

// Reads the manifest of a type that the FIT lists. If it lists several places, all need to have the same bytes, as
// nothing says which one the processor takes
static int find_manifest(const Flash* flash, Range fit, u32 type, Reader read, Manifest* manifest)
{
    u32 places = 0;
    u32 equal = 0;
    for (u64 at = FIT_ENTRY_SIZE; at < fit.size; at += FIT_ENTRY_SIZE) {
        const u8* entry = flash->bytes + fit.offset + at;
        Manifest other;
        Range start;
        if ((entry[FIT_TYPE] & FIT_TYPE_MASK) != type || !range_at(flash, number(entry, 8), TAG_SIZE, &start))
            continue;
        places++;
        if (!read(flash, start.offset, &other))
            continue;
        if (equal == 0)
            *manifest = other;
        if (other.size == manifest->size
            && is_same(flash->bytes + other.offset, flash->bytes + manifest->offset, (u32)other.size))
            equal++;
    }
    return equal > 0 && equal == places;
}

void verify_boot_guard(const Flash* flash)
{
    Range pointer, fit;
    Manifest key_manifest, policy;
    if (!range_at(flash, FOUR_GB - FIT_POINTER, 4, &pointer)
        || !range_at(flash, number(flash->bytes + pointer.offset, 4), FIT_ENTRY_SIZE, &fit)
        || !has_tag(flash, fit.offset, "_FIT_   "))
        return;
    fit.size = number(flash->bytes + fit.offset + FIT_COUNT, 3) * FIT_ENTRY_SIZE;
    if (!is_inside(flash, fit.offset, fit.size))
        return;
    const int has_key_manifest = find_manifest(flash, fit, KEY_MANIFEST, read_key_manifest, &key_manifest);
    const int has_policy = find_manifest(flash, fit, BOOT_POLICY, read_boot_policy, &policy);
    if (has_key_manifest)
        verify_signature(flash, "key-manifest-signature", &key_manifest);
    if (has_key_manifest && has_policy)
        verify_policy_key(flash, &key_manifest, &policy.key);
    if (has_policy) {
        verify_signature(flash, "boot-policy-signature", &policy);
        verify_ibbs(flash, &policy);
    }
}
