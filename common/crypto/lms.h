/* lms.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LMS_H
#define LMS_H

#include <stdint.h>
#include "../bounds_safety.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LMS_N               32                                    // Bytes of every hash, node and part of a key
#define LMS_IDENTIFIER_SIZE 16                                    // Of I, which tells the trees of the keys apart
#define LMS_PUBLIC_KEY_SIZE (4 + 4 + LMS_IDENTIFIER_SIZE + LMS_N) // The two types, I and the root
#define HSS_PUBLIC_KEY_SIZE (4 + LMS_PUBLIC_KEY_SIZE)             // The number of levels and the top key
#define HSS_MAX_LEVELS      8

enum hss_signature_check { HSS_SIGNATURE_VALID, HSS_SIGNATURE_INVALID, HSS_SIGNATURE_NOT_SUPPORTED };

// The size of the signatures made with an LMS public key, or 0 if the RFC doesn't define one of its types
uint32_t lms_signature_size(const uint8_t* U_COUNTED_BY(LMS_PUBLIC_KEY_SIZE) U_NONNULL key);

// The height of the tree of an LMS public key, or 0 if the RFC doesn't define its type
uint32_t lms_tree_height(const uint8_t* U_COUNTED_BY(LMS_PUBLIC_KEY_SIZE) U_NONNULL key);

// Checks one LMS signature, without the levels of HSS around it
enum hss_signature_check lms_check_signature(const uint8_t* U_COUNTED_BY(LMS_PUBLIC_KEY_SIZE) U_NONNULL key,
                                             const uint8_t* U_COUNTED_BY(size) U_NONNULL signature, uint32_t size,
                                             const uint8_t* U_COUNTED_BY(message_size) U_NULLABLE message,
                                             uint32_t message_size);

// Checks an HSS signature of RFC 8554 with the LMS and LM-OTS types of SHA-256 that the RFC defines. The public
// key and the signature are as the RFC writes them, big-endian. A type the RFC doesn't define isn't supported,
// and a signature whose size doesn't match its types is invalid
enum hss_signature_check hss_check_signature(const uint8_t* U_COUNTED_BY(HSS_PUBLIC_KEY_SIZE) U_NONNULL key,
                                             const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                             uint32_t signature_size,
                                             const uint8_t* U_COUNTED_BY(message_size) U_NULLABLE message,
                                             uint32_t message_size);

#ifdef __cplusplus
}
#endif

#endif // LMS_H
