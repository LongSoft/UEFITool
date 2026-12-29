/* rsa.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef RSA_H
#define RSA_H
#include <stdint.h>
#include "../bounds_safety.h"

#ifdef __cplusplus
extern "C" {
#endif

enum rsa_signature_check { RSA_SIGNATURE_VALID, RSA_SIGNATURE_INVALID, RSA_SIGNATURE_NOT_SUPPORTED };

// Checks an RSASSA-PKCS1-v1_5 or RSASSA-PSS signature with SHA256, SHA384 or SHA512 of the data, as Boot Guard
// manifests and verified boot have them. The modulus and the signature are big-endian and of one size, a multiple
// of 32 bits up to 8192 bits. Scheme and hash are TCG algorithm IDs; others, and other keys, are reported as not
// supported. No signature is valid for an exponent that is even or below 3
enum rsa_signature_check rsa_check_signature(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                             uint32_t modulus_size, uint32_t exponent,
                                             const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                             uint32_t signature_size, uint16_t scheme, uint16_t hash_algorithm,
                                             const uint8_t* U_COUNTED_BY(data_size) U_NONNULL data,
                                             uint32_t data_size);

// Opens an RSASSA-PKCS1-v1_5 signature with SHA1, SHA256 or SHA384 and returns the hash it holds, in a buffer of
// the hash's size. It is for signatures of data that only the hash can tell, and tells a signature of other data
// from one that doesn't open with the key. The key and the signature are as above
enum rsa_signature_check rsa_signed_hash(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                         uint32_t modulus_size, uint32_t exponent,
                                         const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                         uint32_t signature_size, uint16_t hash_algorithm,
                                         uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash, uint32_t hash_size);

// Checks an RSASSA-PKCS1-v1_5 signature of a hash alone, without the DigestInfo that names its algorithm, as the
// oldest of Intel's modules have it. The key and the signature are as above
enum rsa_signature_check rsa_check_bare_hash(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                             uint32_t modulus_size, uint32_t exponent,
                                             const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                             uint32_t signature_size,
                                             const uint8_t* U_COUNTED_BY(hash_size) U_NULLABLE hash,
                                             uint32_t hash_size);

// Opens a signature of a hash with nothing but zeros in front of it, as Lenovo's TCPA blocks have it, and returns
// the hash in a buffer of its size. One that doesn't open that way was made with another key, or was changed. The
// key and the signature are as above
enum rsa_signature_check rsa_zero_padded_hash(const uint8_t* U_COUNTED_BY(modulus_size) U_NONNULL modulus,
                                              uint32_t modulus_size, uint32_t exponent,
                                              const uint8_t* U_COUNTED_BY(signature_size) U_NONNULL signature,
                                              uint32_t signature_size,
                                              uint8_t* U_COUNTED_BY(hash_size) U_NONNULL hash, uint32_t hash_size);

#ifdef __cplusplus
}
#endif
#endif // RSA_H
