// The verifier as a program for files, which proves it on images whose hashes are known to be right.
// Usage: program IMAGE TOP [SWAP]       the bytes from TOP on are at 4 GB and above, and a top swap has exchanged
//                                       the two blocks of SWAP bytes below them. Both numbers are hexadecimal
//        program --digest IMAGE ALGORITHM OFFSET SIZE [OFFSET SIZE]...
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "verify.h"

#define FOUR_GB    0x100000000
#define MAX_RANGES 8

void put(char c)
{
    putchar(c);
}

static u8* read_file(const char* path, u64* size)
{
    FILE* file = fopen(path, "rb");
    if (!file)
        return 0;
    fseek(file, 0, SEEK_END);
    const long end = ftell(file);
    fseek(file, 0, SEEK_SET);
    u8* bytes = 0;
    if (end >= 0)
        bytes = malloc((size_t)end + (end == 0)); // Not a byte more, so that a sanitizer sees any read behind it
    if (bytes && fread(bytes, 1, (size_t)end, file) != (size_t)end) {
        free(bytes);
        bytes = 0;
    }
    fclose(file);
    *size = (u64)end;
    return bytes;
}

static int print_digest(const Flash* flash, int count, char** numbers)
{
    Range ranges[MAX_RANGES];
    u8 out[MAX_DIGEST_SIZE];
    const u16 algorithm = (u16)strtoul(numbers[0], 0, 16);
    const u32 range_count = (u32)(count - 1) / 2;
    if (range_count > MAX_RANGES)
        return 1;
    for (u32 i = 0; i < range_count; i++) {
        ranges[i].offset = strtoull(numbers[1 + 2 * i], 0, 16);
        ranges[i].size = strtoull(numbers[2 + 2 * i], 0, 16);
        if (!is_inside(flash, ranges[i].offset, ranges[i].size))
            return 1;
    }
    const u32 size = digest(algorithm, flash, ranges, range_count, out);
    for (u32 i = 0; i < size; i++)
        printf("%02x", out[i]);
    printf("\n");
    return size == 0;
}

int main(int count, char** arguments)
{
    Flash flash;
    const int is_digest = count > 3 && strcmp(arguments[1], "--digest") == 0;
    if (count != 3 && count != 4 && !is_digest) {
        fprintf(stderr, "usage: program IMAGE TOP [SWAP]\n");
        return 2;
    }
    u8* const bytes = read_file(arguments[1 + is_digest], &flash.size);
    if (!bytes) {
        fprintf(stderr, "can't read %s\n", arguments[1 + is_digest]);
        return 2;
    }
    flash.bytes = bytes;
    int result = 0;
    if (is_digest) {
        result = print_digest(&flash, count - 3, arguments + 3);
    }
    else {
        const u64 top = strtoull(arguments[2], 0, 16);
        if (top < flash.size)
            flash.size = top;
        flash.address = FOUR_GB - flash.size;
        flash.swap = count == 4 ? strtoull(arguments[3], 0, 16) : 0;
        if (flash.swap > flash.size / 2) {
            fprintf(stderr, "the blocks of the top swap are larger than the image\n");
            free(bytes);
            return 2;
        }
        verify_all(&flash);
    }
    free(bytes);
    return result;
}
