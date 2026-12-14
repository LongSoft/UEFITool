/* ecdsa.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef ECDSA_H
#define ECDSA_H
#include <stdint.h>
#include "../bounds_safety.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ECDSA_P256_SIZE 32
#define ECDSA_P384_SIZE 48

enum ecdsa_signature_check { ECDSA_SIGNATURE_VALID, ECDSA_SIGNATURE_INVALID };

// Checks an ECDSA signature of a hash on the curve P-256 or P-384, which the size of a coordinate tells: 32 or 48
// bytes. The key and the signature are two big-endian numbers of that size each. Another size, or a key that is no
// point of the curve, makes the signature invalid
enum ecdsa_signature_check ecdsa_check_signature(uint32_t size,
                                                 const uint8_t* U_COUNTED_BY(2 * size) U_NONNULL key,
                                                 const uint8_t* U_COUNTED_BY(2 * size) U_NONNULL signature,
                                                 const uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash,
                                                 uint32_t hash_size);

#ifdef __cplusplus
}
#endif
#endif // ECDSA_H
