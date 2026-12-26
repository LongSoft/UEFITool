/* certificate_chains.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Chains of certificates for the tests, and signatures of the text "signed data" by the first one of each. The keys
 were made for them alone and are gone.
 */

#ifndef CERTIFICATE_CHAINS_H
#define CERTIFICATE_CHAINS_H

#include <string>

struct TestChain {
    std::string certificates; // One behind the other, the root last
    std::string signature;    // Of the text
};

const char* const TEST_SIGNED_TEXT = "signed data";

TestChain rsaPssChain();      // Three certificates, all signed with RSASSA-PSS
TestChain rsaIdsChain();      // Two of them with PKCS#1 signatures. The subject of the first one has IDs
TestChain rsaSha384Chain();   // Three, signed with PKCS#1 and SHA-384. The signature of the text has SHA-256
TestChain ecdsaVendorChain(); // Three, all on the curve P-384
TestChain ecdsaChipChain();   // Two

#endif // CERTIFICATE_CHAINS_H
