/* xmss.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef XMSS_H
#define XMSS_H

#include <stdint.h>
#include "../bounds_safety.h"

#ifdef __cplusplus
extern "C" {
#endif

#define XMSS_N               32 // Bytes of every hash, node and part of a key
#define XMSS_CHAINS          67 // Hash chains of a one-time signature, with 4 bits of the message on each
#define XMSS_MAX_HEIGHT      20 // Of the trees of the parameter sets with SHA-256
#define XMSS_SIGNATURE_PARTS (XMSS_CHAINS * XMSS_N)

enum xmss_signature_check { XMSS_SIGNATURE_VALID, XMSS_SIGNATURE_INVALID, XMSS_SIGNATURE_NOT_SUPPORTED };

// Checks an XMSS signature with SHA-256, n = 32 and w = 16 (XMSS-SHA2_h_256 of RFC 8391), made with the tree of
// the height given. The public key is the root and the seed, the signature the index of its leaf, the randomizer,
// the chains of the one-time signature and the path of nodes from the leaf up. All are big-endian, as the RFC
// writes them. A height of 0 or above XMSS_MAX_HEIGHT isn't supported
enum xmss_signature_check xmss_check_signature(const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL root,
                                               const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL seed, uint32_t index,
                                               const uint8_t* U_COUNTED_BY(XMSS_N) U_NONNULL randomizer,
                                               const uint8_t* U_COUNTED_BY(XMSS_SIGNATURE_PARTS) U_NONNULL chains,
                                               const uint8_t* U_COUNTED_BY(height* XMSS_N) U_NONNULL path,
                                               uint32_t height,
                                               const uint8_t* U_COUNTED_BY(message_size) U_NULLABLE message,
                                               uint32_t message_size);

#ifdef __cplusplus
}
#endif

#endif // XMSS_H
