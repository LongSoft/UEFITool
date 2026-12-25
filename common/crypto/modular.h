/* modular.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef MODULAR_H
#define MODULAR_H
#include <stdint.h>
#include "../bounds_safety.h"

#ifdef __cplusplus
extern "C" {
#endif

// Arithmetic modulo an odd number, for the checks of public key signatures. They work on public data only, so
// nothing here has to run in constant time. The longest moduli are those of 8192-bit RSA keys
#define MODULAR_MAX_SIZE  1024
#define MODULAR_MAX_WORDS (MODULAR_MAX_SIZE / 4)

// A number in 32-bit words, the least significant first, with two more for the carries of a Montgomery
// multiplication. As a fixed array, every index into it is checked where bounds safety is on
struct modular_number {
    uint32_t word[MODULAR_MAX_WORDS + 2];
};

// A modulus with the two values that Montgomery multiplication needs
struct modular_modulus {
    struct modular_number n;
    struct modular_number r2; // 2^(64 * words) mod n
    uint32_t words;
    uint32_t inverse; // -1/n mod 2^32
};

// Read and write big-endian numbers of size bytes, a multiple of 4 up to MODULAR_MAX_SIZE
void modular_from_bytes(struct modular_number* U_NONNULL number, const uint8_t* U_COUNTED_BY(size) U_NONNULL bytes,
                        uint32_t size);
void modular_to_bytes(uint8_t* U_COUNTED_BY(size) U_NONNULL bytes, uint32_t size,
                      const struct modular_number* U_NONNULL number);

// Sets an odd modulus from its bytes, as above
void modular_set_modulus(struct modular_modulus* U_NONNULL modulus,
                         const uint8_t* U_COUNTED_BY(size) U_NONNULL bytes, uint32_t size);

// Compares the lowest words of two numbers
int modular_below(const struct modular_number* U_NONNULL a, const struct modular_number* U_NONNULL b,
                  uint32_t words);
int modular_is_zero(const struct modular_number* U_NONNULL a, uint32_t words);

// a + b, a - b and a * b / 2^(32 * words), all mod n, for numbers below n. The result may be one of them.
// Numbers in Montgomery form, multiplied by 2^(32 * words), stay in it through all three
void modular_add(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                 const struct modular_number* U_NONNULL b, const struct modular_modulus* U_NONNULL modulus);
void modular_subtract(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                      const struct modular_number* U_NONNULL b, const struct modular_modulus* U_NONNULL modulus);
void modular_multiply(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                      const struct modular_number* U_NONNULL b, const struct modular_modulus* U_NONNULL modulus);

// Into Montgomery form and back
void modular_enter(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                   const struct modular_modulus* U_NONNULL modulus);
void modular_leave(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL a,
                   const struct modular_modulus* U_NONNULL modulus);

// base^exponent, both the base and the result in Montgomery form, the exponent of exponent_words words
void modular_power(struct modular_number* U_NONNULL result, const struct modular_number* U_NONNULL base,
                   const struct modular_number* U_NONNULL exponent, uint32_t exponent_words,
                   const struct modular_modulus* U_NONNULL modulus);

#ifdef __cplusplus
}
#endif
#endif // MODULAR_H
