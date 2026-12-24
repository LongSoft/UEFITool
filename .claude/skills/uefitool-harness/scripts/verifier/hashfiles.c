// The hash files of AMI, and Dell's table with the hashes of volumes
#include "verify.h"

#define GUID_SIZE   16
#define SHA256_SIZE 32
#define BLANK       0xffffffff // An address and a size that nobody wrote

// The header of a file in a volume, and that of a section in it. Both state their size in 3 bytes
#define FILE_HEADER_SIZE    24
#define FILE_DATA_SUM       0x11
#define FILE_STATE          0x17
#define FILE_SIZE           0x14
#define SECTION_HEADER_SIZE 4
#define SECTION_TYPE        3
#define RAW_SECTION         0x19

#define VOLUME_LENGTH          0x20
#define VOLUME_SIGNATURE       0x28
#define VOLUME_HEADER_LENGTH   0x30
#define MIN_VOLUME_HEADER_SIZE 0x48
#define MAX_VOLUMES            64

#define AMI_SHORT_SIZE        80
#define AMI_LONG_SIZE         112
#define AMI_V2_RANGE_SIZE     40
#define AMI_V2_RANGES         2
#define AMI_V3_SEGMENTS       3
#define AMI_V3_RANGES         4
#define AMI_V3_ADDRESSES      32
#define AMI_V3_SIZES          44
#define AMI_V3_NESTED_ADDRESS 56
#define AMI_V3_NESTED_SIZE    60
#define AMI_V3_RESERVED       64
#define AMI_V3_RESERVED_SIZE  16

#define DELL_SIGNATURE_SIZE 8
#define DELL_ENTRY_SIZE     164
#define DELL_EQUAL_BYTES    8

typedef struct {
    u16 algorithm;
    u32 offset;
} PartOfEntry;

static const u8 AMI_FILES[][GUID_SIZE] = {
    // CBC91F44-A4BC-4A5B-8696-703451D0B053
    { 0x44, 0x1f, 0xc9, 0xcb, 0xbc, 0xa4, 0x5b, 0x4a, 0x86, 0x96, 0x70, 0x34, 0x51, 0xd0, 0xb0, 0x53 },
    // 98DB68E0-5AB6-4A48-80C8-EAC6C51180FC
    { 0xe0, 0x68, 0xdb, 0x98, 0xb6, 0x5a, 0x48, 0x4a, 0x80, 0xc8, 0xea, 0xc6, 0xc5, 0x11, 0x80, 0xfc },
    // E869E15D-9A95-433E-88AA-ECF0962D21D2
    { 0x5d, 0xe1, 0x69, 0xe8, 0x95, 0x9a, 0x3e, 0x43, 0x88, 0xaa, 0xec, 0xf0, 0x96, 0x2d, 0x21, 0xd2 },
};
static const u8 DELL_SIGNATURE[DELL_SIGNATURE_SIZE] = { '_', '_', 'M', 'H', 'T', 'S', '_', '_' };
static const PartOfEntry DELL_ENTRY[] = { { SHA1, 0 }, { SHA256, 20 }, { SHA384, 52 }, { SHA512, 100 } };

static Range volumes[MAX_VOLUMES];
static u32 volume_count;

// Returns whether a volume starts here, by its signature, its size and its checksum
static int volume_at(const Flash* flash, u64 offset, Range* volume)
{
    static const u8 signature[4] = { '_', 'F', 'V', 'H' };
    if (!is_inside(flash, offset, MIN_VOLUME_HEADER_SIZE))
        return 0;
    const u8* header = flash->bytes + offset;
    if (!is_same(header + VOLUME_SIGNATURE, signature, sizeof(signature)))
        return 0;
    const u32 header_size = (u32)number(header + VOLUME_HEADER_LENGTH, 2);
    volume->offset = offset;
    volume->size = number(header + VOLUME_LENGTH, 8);
    if (header_size < MIN_VOLUME_HEADER_SIZE
        || volume->size < header_size
        || !is_inside(flash, offset, volume->size))
        return 0;
    u32 sum = 0;
    for (u32 i = 0; i + 1 < header_size; i += 2)
        sum += (u32)number(header + i, 2);
    return (sum & 0xffff) == 0;
}

// Those that aren't part of another one
static void find_volumes(const Flash* flash)
{
    u64 offset = 0;
    volume_count = 0;
    while (offset < flash->size && volume_count < MAX_VOLUMES) {
        if (volume_at(flash, offset, &volumes[volume_count])) {
            offset += volumes[volume_count].size;
            volume_count++;
        }
        else {
            offset++;
        }
    }
}

// Returns whether a file with this GUID starts here. The checksum of its header leaves the state and the checksum
// of the data out
static int file_at(const Flash* flash, u64 offset, const u8* guid, Range* data)
{
    if (!is_inside(flash, offset, FILE_HEADER_SIZE) || !is_same(flash->bytes + offset, guid, GUID_SIZE))
        return 0;
    const u8* header = flash->bytes + offset;
    u8 sum = 0;
    for (u32 i = 0; i < FILE_HEADER_SIZE; i++) {
        if (i != FILE_DATA_SUM && i != FILE_STATE)
            sum = (u8)(sum + header[i]);
    }
    const u64 size = number(header + FILE_SIZE, 3);
    if (sum != 0 || size < FILE_HEADER_SIZE || !is_inside(flash, offset, size))
        return 0;
    data->offset = offset + FILE_HEADER_SIZE;
    data->size = size - FILE_HEADER_SIZE;
    return 1;
}

// Makes the data of a file those of its first section, if that is a raw one
static int enter_raw_section(const Flash* flash, Range* data)
{
    if (data->size < SECTION_HEADER_SIZE)
        return 0;
    const u8* header = flash->bytes + data->offset;
    const u64 size = number(header, 3);
    if (header[SECTION_TYPE] != RAW_SECTION || size < SECTION_HEADER_SIZE || size > data->size)
        return 0;
    data->offset += SECTION_HEADER_SIZE;
    data->size = size - SECTION_HEADER_SIZE;
    return 1;
}

// The firmware keeps the backup of its boot block only during an update. So the hash of the backup, which is as
// large and lies below, says nothing if it is wrong and that of the boot block is right
static void verify_ami_v2(const Flash* flash, u64 place)
{
    Range ranges[AMI_V2_RANGES];
    int is_used[AMI_V2_RANGES];
    int is_right[AMI_V2_RANGES];
    for (u32 i = 0; i < AMI_V2_RANGES; i++) {
        const u8* entry = flash->bytes + place + i * AMI_V2_RANGE_SIZE;
        const u64 address = number(entry + SHA256_SIZE, 4);
        is_used[i] = range_at(flash, address, number(entry + SHA256_SIZE + 4, 4), &ranges[i]);
        is_right[i] = is_used[i] && has_hash(flash, SHA256, &ranges[i], 1, entry);
    }
    for (u32 i = 0; i < AMI_V2_RANGES; i++) {
        const u32 other = 1 - i;
        Verdict verdict = WRONG;
        if (!is_used[i])
            continue;
        if (is_right[i])
            verdict = RIGHT;
        else if (is_right[other]
                 && ranges[i].size == ranges[other].size
                 && ranges[i].offset < ranges[other].offset)
            verdict = UNUSED;
        report("ami-v2", verdict, place + i * AMI_V2_RANGE_SIZE, &ranges[i], 1);
    }
}

// All ranges have one hash, so a single one that isn't in the image leaves nothing to say
static void verify_ami_v3(const Flash* flash, u64 place)
{
    const u8* data = flash->bytes + place;
    Range ranges[AMI_V3_RANGES];
    u32 count = 0;
    for (u32 i = 0; i < AMI_V3_RANGES; i++) {
        u64 address = number(data + AMI_V3_NESTED_ADDRESS, 4);
        u64 size = number(data + AMI_V3_NESTED_SIZE, 4);
        if (i < AMI_V3_SEGMENTS) {
            address = number(data + AMI_V3_ADDRESSES + 4 * i, 4);
            size = number(data + AMI_V3_SIZES + 4 * i, 4);
        }
        if (size == 0 || (address == BLANK && size == BLANK))
            continue;
        if (!range_at(flash, address, size, &ranges[count]))
            return;
        count++;
    }
    if (count > 0)
        report("ami-v3", has_hash(flash, SHA256, ranges, count, data) ? RIGHT : WRONG, place, ranges, count);
}

// The short form of version 3 is as large as version 2
static void verify_ami(const Flash* flash, Range file)
{
    if (!enter_raw_section(flash, &file))
        return;
    const u8* data = flash->bytes + file.offset;
    if (file.size == AMI_LONG_SIZE)
        verify_ami_v3(flash, file.offset);
    if (file.size != AMI_SHORT_SIZE)
        return;
    const u64 first = number(data + AMI_V3_ADDRESSES, 4);
    const u64 second = number(data + AMI_V3_ADDRESSES + 4, 4);
    if (is_filled(data + AMI_V3_RESERVED, AMI_V3_RESERVED_SIZE, 0xff) && (second == 0 || second > first))
        verify_ami_v3(flash, file.offset);
    else
        verify_ami_v2(flash, file.offset);
}

static int has_equal_bytes(const u8* entry)
{
    for (u32 i = 0; i + DELL_EQUAL_BYTES <= DELL_ENTRY_SIZE; i++) {
        if (is_filled(entry + i, DELL_EQUAL_BYTES, entry[i]))
            return 1;
    }
    return 0;
}

// The table doesn't tell the volume, so all that have the four hashes count
static void verify_dell_entry(const Flash* flash, u64 place)
{
    const u8* entry = flash->bytes + place;
    Range found[MAX_VOLUMES];
    u32 count = 0;
    for (u32 i = 0; i < volume_count; i++) {
        u32 same = 0;
        while (same < COUNT_OF(DELL_ENTRY)
               && has_hash(flash, DELL_ENTRY[same].algorithm, &volumes[i], 1, entry + DELL_ENTRY[same].offset))
            same++;
        if (same == COUNT_OF(DELL_ENTRY)) {
            found[count] = volumes[i];
            count++;
        }
    }
    report("dell-volume-hash", count > 0 ? RIGHT : WRONG, place, found, count);
}

static void verify_dell(const Flash* flash, u64 offset)
{
    if (!is_inside(flash, offset, DELL_SIGNATURE_SIZE)
        || !is_same(flash->bytes + offset, DELL_SIGNATURE, DELL_SIGNATURE_SIZE))
        return;
    offset += DELL_SIGNATURE_SIZE;
    while (is_inside(flash, offset, DELL_ENTRY_SIZE) && !has_equal_bytes(flash->bytes + offset)) {
        verify_dell_entry(flash, offset);
        offset += DELL_ENTRY_SIZE;
    }
}

void verify_hash_files(const Flash* flash)
{
    Range file;
    find_volumes(flash);
    for (u64 offset = 0; offset < flash->size; offset++) {
        for (u32 i = 0; i < COUNT_OF(AMI_FILES); i++) {
            if (file_at(flash, offset, AMI_FILES[i], &file))
                verify_ami(flash, file);
        }
        verify_dell(flash, offset);
    }
}
