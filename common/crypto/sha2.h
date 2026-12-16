/* sha2.h

Copyright (c) 2017, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef SHA2_H
#define SHA2_H
#include "../bounds_safety.h"

#ifdef __cplusplus
extern "C" {
#endif

void sha256(const void* U_SIZED_BY(inlen) U_NULLABLE in, unsigned long inlen, void* U_SIZED_BY(32) U_NONNULL out);

// The hash of two pieces of data, one behind the other, without copying them into one: hash-based signatures put a
// prefix of their own in front of a message of any size
void sha256_two(const void* U_SIZED_BY(first_size) U_NULLABLE first, unsigned long first_size,
                const void* U_SIZED_BY(second_size) U_NULLABLE second, unsigned long second_size,
                void* U_SIZED_BY(32) U_NONNULL out);
void sha384(const void* U_SIZED_BY(inlen) U_NULLABLE in, unsigned long inlen, void* U_SIZED_BY(48) U_NONNULL out);
void sha512(const void* U_SIZED_BY(inlen) U_NULLABLE in, unsigned long inlen, void* U_SIZED_BY(64) U_NONNULL out);

#ifdef __cplusplus
}
#endif
#endif // SHA2_H
