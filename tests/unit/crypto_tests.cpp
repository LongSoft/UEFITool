/* crypto_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The RSA check of Boot Guard manifests verifies both signature schemes, and tells keys it can't handle from
 signatures that fail.
 */

#include <cstdlib>

#include "unit_tests.h"
#include "../../common/basetypes.h"
#include "../../common/crypto/rsa.h"
#include "../../common/digest/sha2.h"

// A 1024-bit key with exponent 65537, and its signatures of "UEFITool RSA test", made for these tests and checked
// with Go's crypto/rsa. Boot Guard keys are larger, but the check works the same for any size
static const char* rsaModulus =
    "B064AA1B7100B19D5F5731D6E4747D623F3B6DB02647F94A27A54A8BF583666FDBBF73FE308943219F037C3309669000"
    "7F73D2C4FE36A242A411866D336E7DF5234DA545139A2C7B2189865438ABF0A3E8173C547F6DD20A49B6B2958009F9EF"
    "A94EA6AEDD11D077C3C085B072019249A132D492DAD4BE50A9E4B419006E12EF";
static const char* rsaPkcs1Sha256 =
    "6596AD8FA405B81D8CEB3C982CA2409B5D19384040786DECB578AE5FF3934D54417C8FFEB44EC24062B18B84219B0374"
    "4268BB0875B8B4D77243E415DEB63476A7398C70A65AB4B29410B8C3859B746A7998FE76EF294B359460E3BFA8D1B823"
    "6D34BD8F648D6D8BA3ACC7AAE150E4A7B7BA65EC835898E9828776F0FE6BA70D";
static const char* rsaPssSha384 =
    "1966E96F8D3BE377910A9D25D2D7BA7359C63C610DD4D80AC98139C2E24138434AFACCD5AE0D941FD879124E5C302493"
    "868AB7B587ED9CA5ADACC990D2CFF8F7C915497442597DB352247D588B32D7BFE5489C5E27373146AE41D0C45D4CB9AE"
    "11AA9482AC08BB63CFF5BE1A2995966A7266B157A70BA4AF852B66FD4A4DAA21";
static const char* rsaPssSha256NoSalt =
    "1A7FAB9A7196FF69774F5D00F31ED1B949E00D541EEFAFC7B2020C25722552D4D36FEDE9D3002FC56DABE34B3E6AD721"
    "4883413B19CF152A71046106197836D6FE46827E8FB5E1E1B272B1D484E1FD3EC234952388EEE2A26F5F1686795650CC"
    "637730E12E5602F340A080BACE1DA05D730D2B63F726B60E122F9CED91B02363";

static UByteArray fromHex(const char* hex)
{
    UByteArray bytes;
    for (size_t i = 0; hex[i] && hex[i + 1]; i += 2) {
        const char pair[3] = { hex[i], hex[i + 1], '\0' };
        bytes += (char)strtoul(pair, NULL, 16);
    }
    return bytes;
}

static rsa_signature_check checkRsa(const UByteArray & modulus, const UINT32 exponent,
                                    const UByteArray & signature, const UINT16 scheme, const UINT16 hashAlgorithm,
                                    const UByteArray & data)
{
    return rsa_check_signature(reinterpret_cast<const UINT8*>(modulus.constData()), (UINT32)modulus.size(),
                               exponent, reinterpret_cast<const UINT8*>(signature.constData()),
                               (UINT32)signature.size(), scheme, hashAlgorithm,
                               reinterpret_cast<const UINT8*>(data.constData()), (UINT32)data.size());
}

TEST_CASE("The hash that an RSA signature holds can be read with the key it was made with")
{
    const UByteArray n = fromHex(rsaModulus);
    const UByteArray data("UEFITool RSA test", 17);
    UINT8 expected[SHA256_HASH_SIZE];
    sha256(data.constData(), (size_t)data.size(), expected);
    const struct {
        const char* signature;
        int changed; // Offset of a changed byte of the signature, or -1
        rsa_signature_check result;
    } cases[] = {
        { rsaPkcs1Sha256, -1, RSA_SIGNATURE_VALID },
        { rsaPkcs1Sha256, 5, RSA_SIGNATURE_INVALID },
        { rsaPssSha256NoSalt, -1, RSA_SIGNATURE_INVALID },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        UByteArray signature = fromHex(cases[i].signature);
        if (cases[i].changed >= 0)
            signature[cases[i].changed] = (char)(signature.at(cases[i].changed) ^ 1);
        UINT8 hash[SHA256_HASH_SIZE] = { };
        CHECK(rsa_signed_sha256(reinterpret_cast<const UINT8*>(n.constData()), (UINT32)n.size(), 65537,
                                reinterpret_cast<const UINT8*>(signature.constData()), (UINT32)signature.size(),
                                hash)
              == cases[i].result);
        CHECK((memcmp(hash, expected, sizeof(hash)) == 0) == (cases[i].result == RSA_SIGNATURE_VALID));
    }
}

TEST_CASE("RSA signatures of both Boot Guard schemes verify, and a change to the data or the signature fails them")
{
    const UByteArray n = fromHex(rsaModulus);
    const UByteArray data("UEFITool RSA test", 17);
    const UByteArray pkcs1 = fromHex(rsaPkcs1Sha256);
    const UByteArray pss = fromHex(rsaPssSha384);
    CHECK(checkRsa(n, 65537, pkcs1, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_VALID);
    CHECK(checkRsa(n, 65537, pss, TCG_SIGNATURE_SCHEME_ID_RSAPSS, TCG_HASH_ALGORITHM_ID_SHA384, data)
          == RSA_SIGNATURE_VALID);

    // An empty salt leaves the 01 byte last in the PSS data block
    CHECK(checkRsa(n, 65537, fromHex(rsaPssSha256NoSalt), TCG_SIGNATURE_SCHEME_ID_RSAPSS,
                   TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_VALID);

    UByteArray otherData = data;
    otherData[0] = 'u';
    CHECK(checkRsa(n, 65537, pkcs1, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, otherData)
          == RSA_SIGNATURE_INVALID);
    CHECK(checkRsa(n, 65537, pss, TCG_SIGNATURE_SCHEME_ID_RSAPSS, TCG_HASH_ALGORITHM_ID_SHA384, otherData)
          == RSA_SIGNATURE_INVALID);
    UByteArray otherSignature = pss;
    otherSignature[100] = (char)(otherSignature[100] ^ 1);
    CHECK(checkRsa(n, 65537, otherSignature, TCG_SIGNATURE_SCHEME_ID_RSAPSS, TCG_HASH_ALGORITHM_ID_SHA384, data)
          == RSA_SIGNATURE_INVALID);
    CHECK(checkRsa(n, 65537, pkcs1, TCG_SIGNATURE_SCHEME_ID_RSAPSS, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_INVALID);
    CHECK(checkRsa(n, 3, pkcs1, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_INVALID);
}

TEST_CASE("RSA keys and schemes the check can't handle are told apart from signatures that fail")
{
    const UByteArray n = fromHex(rsaModulus);
    const UByteArray data("UEFITool RSA test", 17);
    const UByteArray pkcs1 = fromHex(rsaPkcs1Sha256);
    CHECK(checkRsa(n, 65537, pkcs1, TCG_SIGNATURE_SCHEME_ID_ECDSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_NOT_SUPPORTED);
    CHECK(checkRsa(n, 65537, pkcs1, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SM3, data)
          == RSA_SIGNATURE_NOT_SUPPORTED);
    const UByteArray hugeKey(516, (char)0xFF);
    CHECK(checkRsa(hugeKey, 65537, hugeKey, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_NOT_SUPPORTED);

    // A signature must be below the modulus and as long, and a modulus is odd with its top bit set
    CHECK(checkRsa(n, 65537, n, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_INVALID);
    CHECK(checkRsa(n, 65537, pkcs1.left(124), TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_INVALID);
    UByteArray evenKey = n;
    evenKey[127] = (char)(evenKey[127] & 0xFE);
    CHECK(checkRsa(evenKey, 65537, pkcs1, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_INVALID);
    const UByteArray zeroKey(128, '\0');
    CHECK(checkRsa(zeroKey, 65537, pkcs1, TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256, data)
          == RSA_SIGNATURE_INVALID);
}
