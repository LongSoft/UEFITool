// What all formats need: places in the image, numbers, and the lines with the verdicts
#include "verify.h"

static u32 verdicts;

int is_inside(const Flash* flash, u64 offset, u64 size)
{
    return offset <= flash->size && size <= flash->size - offset;
}

// Returns whether something of this size, which isn't empty, lies in the image at the address
int range_at(const Flash* flash, u64 address, u64 size, Range* range)
{
    if (size == 0 || address < flash->address)
        return 0;
    range->offset = address - flash->address;
    range->size = size;
    if (!is_inside(flash, range->offset, size))
        return 0;
    if (flash->swap == 0 || range->offset + size <= flash->size - 2 * flash->swap)
        return 1;
    // What lies in more than one of the exchanged blocks isn't in one piece in the image
    const u64 upper = flash->size - flash->swap;
    if (range->offset >= upper)
        range->offset -= flash->swap;
    else if (range->offset >= upper - flash->swap && range->offset + size <= upper)
        range->offset += flash->swap;
    else
        return 0;
    return 1;
}

u64 number(const u8* bytes, u32 size)
{
    u64 value = 0;
    for (u32 i = size; i > 0; i--)
        value = value << 8 | bytes[i - 1];
    return value;
}

int is_same(const u8* left, const u8* right, u32 size)
{
    for (u32 i = 0; i < size; i++) {
        if (left[i] != right[i])
            return 0;
    }
    return 1;
}

int is_filled(const u8* bytes, u32 size, u8 value)
{
    for (u32 i = 0; i < size; i++) {
        if (bytes[i] != value)
            return 0;
    }
    return 1;
}

int has_hash(const Flash* flash, u16 algorithm, const Range* ranges, u32 count, const u8* hash)
{
    u8 out[MAX_DIGEST_SIZE];
    const u32 size = digest(algorithm, flash, ranges, count, out);
    return size > 0 && is_same(out, hash, size);
}

void write_text(const char* text)
{
    for (; *text; text++)
        put(*text);
}

void write_hex(u64 value)
{
    u32 shift = 60;
    while (shift > 0 && value >> shift == 0)
        shift -= 4;
    for (;; shift -= 4) {
        put("0123456789ABCDEF"[value >> shift & 0xf]);
        if (shift == 0)
            break;
    }
}

// Writes the place of the hash or signature in the image, and what it covers
void report(const char* mechanism, Verdict verdict, u64 place, const Range* ranges, u32 count)
{
    static const char* const WORDS[] = { " wrong ", " right ", " unused " };
    verdicts++;
    write_text("[verify ");
    write_text(mechanism);
    write_text(WORDS[verdict]);
    write_hex(place);
    write_text("h ");
    if (count == 0)
        put('-');
    for (u32 i = 0; i < count; i++) {
        if (i > 0)
            put(',');
        write_hex(ranges[i].offset);
        write_text("h+");
        write_hex(ranges[i].size);
        put('h');
    }
    write_text("]\r\n");
}

void verify_all(const Flash* flash)
{
    write_text("\r\n");
    // After a top swap only the manifests of the second boot block count. A copy of a range in the other block
    // would make a wrong hash in a file look right
    if (flash->swap == 0)
        verify_hash_files(flash);
    verify_boot_guard(flash);
    write_text("[verify done ");
    write_hex(verdicts);
    write_text("]\r\n");
}
