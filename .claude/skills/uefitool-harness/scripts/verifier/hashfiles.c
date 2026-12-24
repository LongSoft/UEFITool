// The hash files of AMI, Phoenix and Lenovo, Dell's table with the hashes of volumes, and Insyde's flash map
#include "verify.h"

#define GUID_SIZE   16
#define SHA256_SIZE 32
#define SHA384_SIZE 48
#define BLANK       0xffffffff // An address and a size that nobody wrote

// The header of a file in a volume, and that of a section in it. Both state their size in 3 bytes
#define FILE_HEADER_SIZE    24
#define FILE_DATA_SUM       0x11
#define FILE_STATE          0x17
#define FILE_SIZE           0x14
#define SECTION_HEADER_SIZE 4
#define SECTION_TYPE        3
#define RAW_SECTION         0x19
#define SECTION_ALIGNMENT   4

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

#define INSYDE_HEADER_SIZE   28
#define INSYDE_SIZE          4
#define INSYDE_FIRST_ENTRY   8
#define INSYDE_ENTRY_SIZE    12
#define INSYDE_ENTRY_FORMAT  16
#define INSYDE_REVISION      17
#define INSYDE_LAST_REVISION 4
#define INSYDE_BASE          20
#define INSYDE_AREA_OFFSET   32
#define INSYDE_AREA_SIZE     40
#define INSYDE_ATTRIBUTES    48
#define INSYDE_NOT_VERIFIED  3 // Modifiable, or marked to be ignored
#define INSYDE_HASH          52
#define INSYDE_SHA256_ENTRY  (INSYDE_HASH + SHA256_SIZE)

#define PHOENIX_HEADER_SIZE     12
#define PHOENIX_COUNT           8
#define PHOENIX_MAP_HEADER_SIZE 16
#define PHOENIX_MAP_COUNT       10
#define PHOENIX_MAP_MAX_COUNT   113
#define PHOENIX_MAP_ENTRY_SIZE  36
#define PHOENIX_MAP_AREA_SIZE   28
#define PHOENIX_MAP_AREA_OFFSET 32

#define LENOVO_LONG_SIZE 80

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

// 389CC6F2-1EA8-467B-AB8A-78E769AE2A15
static const u8 PHOENIX_FILE[GUID_SIZE] = { 0xf2, 0xc6, 0x9c, 0x38, 0xa8, 0x1e, 0x7b, 0x46,
                                            0xab, 0x8a, 0x78, 0xe7, 0x69, 0xae, 0x2a, 0x15 };
static const u8 PHOENIX_SIGNATURE[8] = { '$', 'H', 'A', 'S', 'H', 'T', 'B', 'L' };
static const u8 PHOENIX_MAP_SIGNATURE[] = { '_', 'F', 'L', 'A', 'S', 'H', '_', 'M', 'A', 'P' };
// F57757FC-2603-404F-AAE2-34C6232388E8, with the digest alone
static const u8 LENOVO_FILE[GUID_SIZE] = { 0xfc, 0x57, 0x77, 0xf5, 0x03, 0x26, 0x4f, 0x40,
                                           0xaa, 0xe2, 0x34, 0xc6, 0x23, 0x23, 0x88, 0xe8 };
// 9073C955-F663-4CFE-9C04-136E0CAF2836, which also says where the volume is
static const u8 LENOVO_LONG_FILE[GUID_SIZE] = { 0x55, 0xc9, 0x73, 0x90, 0x63, 0xf6, 0xfe, 0x4c,
                                                0x9c, 0x04, 0x13, 0x6e, 0x0c, 0xaf, 0x28, 0x36 };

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

// Makes the data of a file those of its first raw section
static int enter_raw_section(const Flash* flash, Range* data)
{
    while (data->size >= SECTION_HEADER_SIZE) {
        const u8* header = flash->bytes + data->offset;
        const u64 size = number(header, 3);
        const u64 next = (size + SECTION_ALIGNMENT - 1) / SECTION_ALIGNMENT * SECTION_ALIGNMENT;
        if (size < SECTION_HEADER_SIZE || size > data->size)
            return 0;
        if (header[SECTION_TYPE] == RAW_SECTION) {
            data->offset += SECTION_HEADER_SIZE;
            data->size = size - SECTION_HEADER_SIZE;
            return 1;
        }
        if (next > data->size)
            return 0;
        data->offset += next;
        data->size -= next;
    }
    return 0;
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

static void verify_insyde(const Flash* flash, u64 offset)
{
    static const u8 signature[4] = { 'H', 'F', 'D', 'M' };
    if (!is_inside(flash, offset, INSYDE_HEADER_SIZE)
        || !is_same(flash->bytes + offset, signature, sizeof(signature)))
        return;
    const u8* header = flash->bytes + offset;
    const u64 size = number(header + INSYDE_SIZE, 4);
    u8 sum = 0;
    for (u32 i = 0; i < INSYDE_HEADER_SIZE; i++)
        sum = (u8)(sum + header[i]);
    if (sum != 0 || header[INSYDE_REVISION] > INSYDE_LAST_REVISION || !is_inside(flash, offset, size))
        return;
    if (header[INSYDE_ENTRY_FORMAT] != 0 || number(header + INSYDE_ENTRY_SIZE, 4) != INSYDE_SHA256_ENTRY)
        return;
    const u64 base = number(header + INSYDE_BASE, 8);
    const u64 first = number(header + INSYDE_FIRST_ENTRY, 4);
    for (u64 at = first; at + INSYDE_SHA256_ENTRY <= size; at += INSYDE_SHA256_ENTRY) {
        const u8* entry = header + at;
        const u64 address = base + number(entry + INSYDE_AREA_OFFSET, 8);
        Range area;
        if (!(number(entry + INSYDE_ATTRIBUTES, 4) & INSYDE_NOT_VERIFIED)
            && range_at(flash, address, number(entry + INSYDE_AREA_SIZE, 8), &area))
            report("insyde", has_hash(flash, SHA256, &area, 1, entry + INSYDE_HASH) ? RIGHT : WRONG,
                   offset + at + INSYDE_HASH, &area, 1);
    }
}

// Returns the end of the last area in the flash map at this offset, 0 if there is none
static u64 end_of_flash_map(const Flash* flash, u64 offset)
{
    u64 end = 0;
    if (!is_inside(flash, offset, PHOENIX_MAP_HEADER_SIZE)
        || !is_same(flash->bytes + offset, PHOENIX_MAP_SIGNATURE, sizeof(PHOENIX_MAP_SIGNATURE)))
        return 0;
    const u64 count = number(flash->bytes + offset + PHOENIX_MAP_COUNT, 2);
    offset += PHOENIX_MAP_HEADER_SIZE;
    if (count > PHOENIX_MAP_MAX_COUNT || !is_inside(flash, offset, count * PHOENIX_MAP_ENTRY_SIZE))
        return 0;
    for (u64 i = 0; i < count; i++) {
        const u8* entry = flash->bytes + offset + i * PHOENIX_MAP_ENTRY_SIZE;
        const u64 other = number(entry + PHOENIX_MAP_AREA_OFFSET, 4) + number(entry + PHOENIX_MAP_AREA_SIZE, 4);
        if (other > end)
            end = other;
    }
    return end;
}

// Finds what Phoenix's offsets count from: the start of a flash image that is as large as its flash maps say and
// ends with this one. Without a flash map, or with some that disagree, it is the first volume. The start can lie
// in front of an image that was cut off, so the place of an offset is offset + *plus - *minus
static void find_phoenix_start(const Flash* flash, u64* plus, u64* minus)
{
    u64 size = 0;
    int is_clear = 1;
    for (u64 offset = 0; offset < flash->size; offset++) {
        const u64 end = end_of_flash_map(flash, offset);
        if (end != 0 && size != 0 && end != size)
            is_clear = 0;
        if (end != 0)
            size = end;
    }
    *plus = volume_count > 0 ? volumes[0].offset : 0;
    *minus = 0;
    if (size != 0 && is_clear) {
        *plus = flash->size;
        *minus = size;
    }
}

typedef struct {
    u64 place; // Of the first entry
    u64 count;
    u64 plus;
    u64 minus;
} PhoenixTable;

// Returns whether entry number i has a range, which is empty if it isn't in the image
static int phoenix_range(const Flash* flash, const PhoenixTable* table, u64 i, u32 hash_size, Range* range)
{
    const u8* entry = flash->bytes + table->place + i * (hash_size + 8) + hash_size;
    range->offset = number(entry, 4) + table->plus - table->minus;
    range->size = number(entry + 4, 4);
    if (range->size == 0)
        return 0;
    if (number(entry, 4) + table->plus < table->minus || !is_inside(flash, range->offset, range->size))
        range->size = 0;
    return 1;
}

// Returns whether the table can have hashes of this size: all its ranges are in the image then
static int fits(const Flash* flash, const PhoenixTable* table, u64 room, u32 hash_size)
{
    u32 used = 0;
    if (table->count > room / (hash_size + 8))
        return 0;
    for (u64 i = 0; i < table->count; i++) {
        Range range;
        if (!phoenix_range(flash, table, i, hash_size, &range))
            continue;
        if (range.size == 0)
            return 0;
        used++;
    }
    return used > 0;
}

// A range can be listed twice, the second time with a hash from before its data were there. The first one counts
static void verify_phoenix_entry(const Flash* flash, const PhoenixTable* table, u64 i, u32 hash_size)
{
    const u16 algorithm = hash_size == SHA256_SIZE ? SHA256 : SHA384;
    const u64 place = table->place + i * (hash_size + 8);
    Range range;
    if (!phoenix_range(flash, table, i, hash_size, &range))
        return;
    Verdict verdict = has_hash(flash, algorithm, &range, 1, flash->bytes + place) ? RIGHT : WRONG;
    for (u64 k = 0; k < i && verdict == WRONG; k++) {
        const u8* earlier = flash->bytes + table->place + k * (hash_size + 8);
        Range other;
        if (phoenix_range(flash, table, k, hash_size, &other)
            && other.offset == range.offset
            && other.size == range.size
            && has_hash(flash, algorithm, &other, 1, earlier))
            verdict = UNUSED;
    }
    report("phoenix", verdict, place, &range, 1);
}

// The header of some files states only the size of the table, so its end lies behind them
static void verify_phoenix(const Flash* flash, Range file)
{
    PhoenixTable table;
    if (file.size + FILE_HEADER_SIZE < PHOENIX_HEADER_SIZE
        || !is_inside(flash, file.offset, PHOENIX_HEADER_SIZE)
        || !is_same(flash->bytes + file.offset, PHOENIX_SIGNATURE, sizeof(PHOENIX_SIGNATURE)))
        return;
    u64 room = file.size + FILE_HEADER_SIZE - PHOENIX_HEADER_SIZE;
    table.place = file.offset + PHOENIX_HEADER_SIZE;
    table.count = number(flash->bytes + file.offset + PHOENIX_COUNT, 4);
    if (!is_inside(flash, table.place, room))
        room = flash->size - table.place;
    find_phoenix_start(flash, &table.plus, &table.minus);
    const int is_sha256 = fits(flash, &table, room, SHA256_SIZE);
    if (is_sha256 == fits(flash, &table, room, SHA384_SIZE))
        return;
    for (u64 i = 0; i < table.count; i++)
        verify_phoenix_entry(flash, &table, i, is_sha256 ? SHA256_SIZE : SHA384_SIZE);
}

// The digest belongs to each volume that has it
static void verify_lenovo(const Flash* flash, Range file, u64 size)
{
    Range found[MAX_VOLUMES];
    u32 count = 0;
    if (!enter_raw_section(flash, &file) || file.size != size)
        return;
    const u8* digest_of_volume = flash->bytes + file.offset;
    if (is_filled(digest_of_volume, SHA256_SIZE, 0xff))
        return;
    for (u32 i = 0; i < volume_count; i++) {
        if (has_hash(flash, SHA256, &volumes[i], 1, digest_of_volume)) {
            found[count] = volumes[i];
            count++;
        }
    }
    report("lenovo-obb-digest", count > 0 ? RIGHT : WRONG, file.offset, found, count);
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
        if (file_at(flash, offset, PHOENIX_FILE, &file))
            verify_phoenix(flash, file);
        if (file_at(flash, offset, LENOVO_FILE, &file))
            verify_lenovo(flash, file, SHA256_SIZE);
        if (file_at(flash, offset, LENOVO_LONG_FILE, &file))
            verify_lenovo(flash, file, LENOVO_LONG_SIZE);
        verify_dell(flash, offset);
        verify_insyde(flash, offset);
    }
}
