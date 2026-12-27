// Finds the hashes and signatures of a flash image and tells which are right. It is written from the documents of
// the formats and shares no code with the parser or the builder, so that it can prove both wrong. It is built as a
// driver, which reads the flash of the running machine (driver.c), and as a program for files (program.c).
#ifndef VERIFY_H
#define VERIFY_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

typedef struct {
    u64 offset; // From the start of the image
    u64 size;
} Range;

typedef struct {
    const u8* bytes;
    u64 size;
    u64 address; // Of the first byte. The formats state places by it
    u64 swap;    // Size of each of the two blocks below 4 GB if a top swap has exchanged them, otherwise 0
} Flash;

// The algorithms by the numbers that the TCG gave them
#define SHA1            0x04
#define SHA256          0x0B
#define SHA384          0x0C
#define SHA512          0x0D
#define MAX_DIGEST_SIZE 64

#define COUNT_OF(array) (sizeof(array) / sizeof((array)[0]))

typedef enum {
    WRONG,
    RIGHT,
    UNUSED // Wrong, but nothing relies on it, such as the hash of a backup
} Verdict;

// verify.c: every number is little-endian, and every place is checked before anything is read there
int is_inside(const Flash* flash, u64 offset, u64 size);
int range_at(const Flash* flash, u64 address, u64 size, Range* range);
u64 number(const u8* bytes, u32 size);
int is_same(const u8* left, const u8* right, u32 size);
int is_filled(const u8* bytes, u32 size, u8 value);
int has_hash(const Flash* flash, u16 algorithm, const Range* ranges, u32 count, const u8* hash);
void report(const char* mechanism, Verdict verdict, u64 place, const Range* ranges, u32 count);
void write_text(const char* text);
void write_hex(u64 value);
void verify_all(const Flash* flash);

// digests.c: all return the size of the digest, or 0 for an unknown algorithm. The first one is for ranges of the
// image, one after another, and remembers digests by their range. The last one is for so many bytes of FFh
u32 digest(u16 algorithm, const Flash* flash, const Range* ranges, u32 count, u8* out);
u32 digest_bytes(u16 algorithm, const u8* bytes, u32 size, u8* out);
u32 digest_blank(u16 algorithm, u64 size, u8* out);

// volumes.c: the second one returns the place of the first volume in the innermost raw file with this place in it,
// or in the image if there is no such file
int volume_at(const Flash* flash, u64 offset, Range* volume);
u64 first_volume_around(const Flash* flash, u64 place);

// signatures.c
typedef struct {
    const u8* modulus; // Little-endian
    u32 size;
    u32 exponent;
} RsaKey;
// The signature is big-endian, and as large as the modulus
int is_signed(const RsaKey* key, u16 scheme, u16 algorithm, const u8* hash, const u8* signature);

// hashfiles.c
void verify_hash_files(const Flash* flash);

// bootguard.c
void verify_boot_guard(const Flash* flash);

// driver.c or program.c
void put(char c);

#endif
