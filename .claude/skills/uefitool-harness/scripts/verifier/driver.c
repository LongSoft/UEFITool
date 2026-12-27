// The verifier as a driver, which checks the flash of the machine it runs in and writes to the serial port. START
// and SIZE say where the flash is, and PORT where a serial port in memory is.
#include "verify.h"

#define SERIAL_PORT_X64 0x3F8

void put(char c)
{
#ifdef __x86_64__
    __asm__ volatile("outb %0, %1" : : "a"((u8)c), "Nd"((u16)SERIAL_PORT_X64));
#else
    *(volatile u8*)PORT = (u8)c;
#endif
}

// The compiler calls these two by itself
void* memset(void* bytes, int value, u64 size)
{
    volatile u8* to = bytes;
    for (u64 i = 0; i < size; i++)
        to[i] = (u8)value;
    return bytes;
}

void* memcpy(void* to, const void* from, u64 size)
{
    volatile u8* const out = to;
    const u8* const in = from;
    for (u64 i = 0; i < size; i++)
        out[i] = in[i];
    return to;
}

u64 entry(void* image, void* table)
{
    const Flash flash = { (const u8*)START, SIZE, START, 0 };
    (void)image;
    (void)table;
    verify_all(&flash);
    return 0;
}
