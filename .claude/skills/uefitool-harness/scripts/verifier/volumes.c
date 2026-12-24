// Firmware volumes, and the files in them
#include "verify.h"

#define VOLUME_LENGTH          0x20
#define VOLUME_SIGNATURE       0x28
#define VOLUME_HEADER_LENGTH   0x30
#define VOLUME_EXTENDED_HEADER 0x34
#define EXTENDED_HEADER_LENGTH 16
#define MIN_VOLUME_HEADER_SIZE 0x48

#define FILE_ALIGNMENT         8
#define FILE_TYPE              0x12
#define FILE_ATTRIBUTES        0x13
#define FILE_SIZE              0x14
#define FILE_HEADER_SIZE       0x18
#define LARGE_FILE             1 // An attribute, with which the size is an 8-byte number behind the usual header
#define LARGE_FILE_HEADER_SIZE 0x20
#define RAW_FILE               1

// Returns whether a volume starts here, by its signature, its size and its checksum
int volume_at(const Flash* flash, u64 offset, Range* volume)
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

static int holds(const Range* range, u64 place)
{
    return place >= range->offset && place - range->offset < range->size;
}

static u64 first_file_of(const Flash* flash, const Range* volume)
{
    const u8* header = flash->bytes + volume->offset;
    const u64 extended = number(header + VOLUME_EXTENDED_HEADER, 2);
    if (extended != 0 && is_inside(flash, volume->offset + extended, EXTENDED_HEADER_LENGTH + 4))
        return extended + number(header + extended + EXTENDED_HEADER_LENGTH, 4);
    return number(header + VOLUME_HEADER_LENGTH, 2);
}

// Finds the raw file of a volume that has this place in its data. Free space reads as a file too large to be there
static int raw_file_around(const Flash* flash, const Range* volume, u64 place, Range* data)
{
    u64 at = first_file_of(flash, volume);
    for (;;) {
        at = (at + FILE_ALIGNMENT - 1) / FILE_ALIGNMENT * FILE_ALIGNMENT;
        if (at > volume->size || volume->size - at < LARGE_FILE_HEADER_SIZE)
            return 0;
        const u8* header = flash->bytes + volume->offset + at;
        u64 header_size = FILE_HEADER_SIZE;
        u64 size = number(header + FILE_SIZE, 3);
        if (header[FILE_ATTRIBUTES] & LARGE_FILE) {
            header_size = LARGE_FILE_HEADER_SIZE;
            size = number(header + FILE_HEADER_SIZE, 8);
        }
        if (size < header_size || size > volume->size - at)
            return 0;
        data->offset = volume->offset + at + header_size;
        data->size = size - header_size;
        if (holds(data, place))
            return header[FILE_TYPE] == RAW_FILE;
        at += size;
    }
}

// Goes inwards from the image. Each holder is a file in a volume of the one before, so this comes to its end
u64 first_volume_around(const Flash* flash, u64 place)
{
    Range holder = { 0, flash->size };
    u64 first = 0;
    int is_deeper = 1;
    while (is_deeper) {
        const u64 end = holder.offset + holder.size;
        int is_first = 1;
        is_deeper = 0;
        for (u64 offset = holder.offset; offset < end && !is_deeper;) {
            Range volume;
            if (!volume_at(flash, offset, &volume) || volume.size > end - offset) {
                offset++;
                continue;
            }
            if (is_first)
                first = offset;
            is_first = 0;
            is_deeper = holds(&volume, place) && raw_file_around(flash, &volume, place, &holder);
            offset += volume.size;
        }
    }
    return first;
}
