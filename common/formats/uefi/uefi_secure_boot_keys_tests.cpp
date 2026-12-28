/* uefi_secure_boot_keys_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "uefi_file.h"
#include "uefi_secure_boot_keys.h"
#include "uefi_vss.h"

namespace {

TEST_SUITE_BEGIN("uefi_secure_boot_keys");

static const char* const DBX_FILE_GUID = "E9057A9D40F7C344858B75586A8F9C8E";
static const char* const KEK_FILE_GUID = "69DEE79FEA0A0A47B50A139813649189";
static const char* const SHA256_TYPE = "2616C4C14C509240ACA941F936934328";
static const char* const X509_TYPE = "A159C0A5E494A74A87B5AB155C2BF072";
static const size_t GUID_SIZE = sizeof(EFI_GUID);
static const size_t SHA256_SIZE = 32;
static const size_t TIME_SIZE = sizeof(EFI_TIME);

// Made with a key that was thrown away, over dbx, its GUID, the attributes 27h, the time and the lists below
static const char* const DBX_SIGNATURE =
    "308202A806092A864886F70D010702A082029930820295020101310D300B0609608648016503040201300B06092A864886F7"
    "0D010701A08201AA308201A63082010FA003020102020101300D06092A864886F70D01010B05003019311730150603550403"
    "0C0E4578616D706C65205369676E6572301E170D3230303130323033303430355A170D3430303130323033303430355A3019"
    "3117301506035504030C0E4578616D706C65205369676E657230819F300D06092A864886F70D010101050003818D00308189"
    "02818100D38F13C5F2F4A6EEFD6F4C4EEF86B1E9D74489FF767D55FF7F40DE86FB119E3C1A602CEE345CB934F4B52DFEA8C0"
    "CD241BEE77BE4A42EACEE66BE3449D713F271F31C8B864006924F53FB237D2E589420B30CB5F05F1B2561647B455A1BDE3BB"
    "1F20CBC844DCC96ACB292C44AA105F83D8DEE9E710FE59DF86A26DA43730CFCF0203010001300D06092A864886F70D01010B"
    "05000381810009A2366E3B2470D0D2CA98654D46294720E6124FA3D99FD812D0634D3C929A6D235BBD32B68B8DC4FEC76A1A"
    "618DDB7CA0335A183E0D9837F1E4CE3497FFED1D16CAD147F9468EDE15712D00A84F0595704C959FF468317B4D57D4C24DBD"
    "B92FFC75DBDF18727011B143401433211221D89306FF67F47C3D7E28BC41C870FB753181C53081C2020101301E3019311730"
    "1506035504030C0E4578616D706C65205369676E6572020101300B0609608648016503040201300D06092A864886F70D0101"
    "0105000481808580EC77879B9F46282BE631C58E577C228B9BE7043927347EBA08190C128582E7651D9D19F058A77CD2ACB1"
    "90F39DCEA1E0EBFFD18EC755112D0B5D60EA8981B1ED06BA6BD1D247D23E7EADAD0C4902A7B863A55D9CF607DA885DC807D7"
    "8084BEF30A5B94441B2F7259C3BC195EFF3BE5A29CBC2582F90A97E1E9DB90002929";

// Another one, over the same variable with the attributes 67h of a value that is appended to it
static const char* const DBX_APPEND_SIGNATURE =
    "308202A806092A864886F70D010702A082029930820295020101310D300B0609608648016503040201300B06092A864886F7"
    "0D010701A08201AA308201A63082010FA003020102020101300D06092A864886F70D01010B05003019311730150603550403"
    "0C0E4578616D706C65205369676E6572301E170D3230303130323033303430355A170D3430303130323033303430355A3019"
    "3117301506035504030C0E4578616D706C65205369676E657230819F300D06092A864886F70D010101050003818D00308189"
    "02818100B6C65F1D2B08E4376FBAF4115FADFC5B95FF0BC5963D280CEAEB883504C7BBAEE432AF415D6FD4E1E6FEDAFE283F"
    "09BD742CEE5319E55E9F7115C95EAA27E9D3F28396A123D9653EBB695276E421983B084C6C69CCF762D7B87A3CF3C6A822E2"
    "4B041B32B8622E0D360F804D2E3C6FAB85C6119850B56F4B16059CDFAA7F4F130203010001300D06092A864886F70D01010B"
    "05000381810067F3C93805C49A70D309A1442BFA348727A2DE2D6914736A81DE9431BBCA3004D06F058A651354C610EA63A7"
    "E3237AF591FC14360A11FBBBC88B0A04FB715596A5596B4C0465BA2F387CBF725E1FBACE21A13D57AEA0373CE106FE904B7D"
    "FD7F30477799F8DD6E525786AAFE436D5FE47725E90C8A36585A0D0DDCBAA2A4A88E3181C53081C2020101301E3019311730"
    "1506035504030C0E4578616D706C65205369676E6572020101300B0609608648016503040201300D06092A864886F70D0101"
    "0105000481809901E75CFB3C4594A004127CCCF2F48228333F8EB6AF472B0983517CC75028BB47ED0AEE13D02B4B583E9B85"
    "C9AFB828D13F57EA72B655A2B84F1D3D57140030D5A53F6F69C75E39243494E647BBB2B752E10145600C12C6C9EFEF5517F5"
    "02DE01E8656431E647F044CB71FB6C183A103124B44E8B57C02A4411E0D142B14B16";

// The certificate of the signer, which the signature holds from this offset on
static const size_t CERTIFICATE_OFFSET = 0x3A;

static std::string certificate()
{
    const std::string signature = bytesOfHex(DBX_SIGNATURE);
    // A tag, 82h and a length of two bytes
    const size_t size =
        4 + ((UINT8)signature[CERTIFICATE_OFFSET + 2] << 8) + (UINT8)signature[CERTIFICATE_OFFSET + 3];
    return signature.substr(CERTIFICATE_OFFSET, size);
}

static std::string owner()
{
    std::string guid;
    for (size_t i = 0; i < GUID_SIZE; i++)
        guid += (char)(GUID_SIZE + i);
    return guid;
}

static std::string signatureList(const char* type, const std::vector<std::string> & signatures)
{
    std::string list = bytesOfHex(type) + std::string(sizeof(EFI_SIGNATURE_LIST) - GUID_SIZE, '\0');
    for (size_t i = 0; i < signatures.size(); i++)
        list += owner() + signatures[i];
    put(list, offsetof(EFI_SIGNATURE_LIST, SignatureListSize), list.size(), 4);
    put(list, offsetof(EFI_SIGNATURE_LIST, SignatureSize), GUID_SIZE + signatures[0].size(), 4);
    return list;
}

static std::string hashList()
{
    return signatureList(SHA256_TYPE, { std::string(SHA256_SIZE, '\xA1'), std::string(SHA256_SIZE, '\xB2') });
}

static std::string certificateList()
{
    return signatureList(X509_TYPE, { certificate() });
}

// 2024-05-06 07:08:09
static std::string time()
{
    std::string bytes(TIME_SIZE, '\0');
    put(bytes, offsetof(EFI_TIME, Year), 2024, 2);
    put(bytes, offsetof(EFI_TIME, Month), 5, 1);
    put(bytes, offsetof(EFI_TIME, Day), 6, 1);
    put(bytes, offsetof(EFI_TIME, Hour), 7, 1);
    put(bytes, offsetof(EFI_TIME, Minute), 8, 1);
    put(bytes, offsetof(EFI_TIME, Second), 9, 1);
    return bytes;
}

static std::string keyFile(const std::string & signature, const std::string & lists)
{
    std::string header(sizeof(WIN_CERTIFICATE), '\0');
    put(header, offsetof(WIN_CERTIFICATE, Length), sizeof(WIN_CERTIFICATE_UEFI_GUID) + signature.size(), 4);
    put(header, offsetof(WIN_CERTIFICATE, Revision), WIN_CERT_REVISION_2, 2);
    put(header, offsetof(WIN_CERTIFICATE, CertificateType), WIN_CERT_TYPE_EFI_GUID, 2);
    const std::string type(EFI_CERT_TYPE_PKCS7_GUID.constData(), GUID_SIZE);
    return time() + header + type + signature + lists;
}

static UByteArray imageWith(const std::string & fileGuid, const std::string & data)
{
    const std::string section = ffsSection(EFI_SECTION_RAW, data);
    return toBytes(ffsVolume({ ffsFileWithGuid(fileGuid, EFI_FV_FILETYPE_FREEFORM, section) }));
}

static bool holds(const TreeModel & model, const UModelIndex & index, const std::string & text)
{
    return (str(model.info(index)) + "\n").find(text) != std::string::npos;
}

TEST_CASE("A file with the first value of dbx shows its lists, and its signature is verified")
{
    const UByteArray image = imageWith(bytesOfHex(DBX_FILE_GUID), keyFile(bytesOfHex(DBX_SIGNATURE), hashList()));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex keys = firstItem(model, Types::SecureBootKeys);
    REQUIRE(keys.isValid());
    CHECK(str(model.name(keys)) == "Secure Boot keys");
    CHECK(holds(model, keys, "Variable: dbx\n"));
    CHECK(holds(model, keys, "Time: 2024-05-06T07:08:09.0\n"));
    CHECK(holds(model, keys, "Signature lists: 1\n"));
    CHECK(holds(model, keys, "Signature: valid\n"));
    CHECK(holds(model, keys, "Signer: Example Signer\nIssuer: the signer itself\n"));
    REQUIRE(model.rowCount(keys) == 1);

    const UModelIndex list = model.index(0, 0, keys);
    CHECK(model.type(list) == Types::SignatureList);
    CHECK(str(model.name(list)) == "SHA-256 hashes");
    CHECK(holds(model, list, "Signatures: 2\n"));
    CHECK(model.headerSize(list) == sizeof(EFI_SIGNATURE_LIST));
    CHECK(model.bodySize(list) == 2 * (GUID_SIZE + SHA256_SIZE));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("The signature of a file with keys is invalid for other lists, another time and another variable")
{
    std::string otherTime = keyFile(bytesOfHex(DBX_SIGNATURE), hashList());
    otherTime[offsetof(EFI_TIME, Day)] = 1;
    const struct {
        const char* fileGuid;
        std::string data;
    } files[] = { { DBX_FILE_GUID, keyFile(bytesOfHex(DBX_SIGNATURE), hashList() + hashList()) },
                  { DBX_FILE_GUID, otherTime },
                  { KEK_FILE_GUID, keyFile(bytesOfHex(DBX_SIGNATURE), hashList()) } };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(imageWith(bytesOfHex(files[i].fileGuid), files[i].data)) == U_SUCCESS);
        const UModelIndex keys = firstItem(model, Types::SecureBootKeys);
        REQUIRE(keys.isValid());
        CHECK(holds(model, keys, "Signature: invalid\n"));
    }
}

TEST_CASE("The signature of a file with keys is invalid when it holds something else that it signs")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string signature = pkcs7SignatureHolding(pkcs7SignedData());
    REQUIRE(parser.parse(imageWith(bytesOfHex(DBX_FILE_GUID), keyFile(signature, hashList()))) == U_SUCCESS);
    const UModelIndex keys = firstItem(model, Types::SecureBootKeys);
    REQUIRE(keys.isValid());
    CHECK(holds(model, keys, "Signature: invalid\n"));
    CHECK(holds(model, keys, "Signer: TestCert\n"));
}

TEST_CASE("A file with keys and no signature shows the certificate it holds")
{
    TreeModel model;
    FfsParser parser(&model);
    const std::string data = keyFile(std::string(), certificateList());
    REQUIRE(parser.parse(imageWith(bytesOfHex(KEK_FILE_GUID), data)) == U_SUCCESS);
    const UModelIndex keys = firstItem(model, Types::SecureBootKeys);
    REQUIRE(keys.isValid());
    CHECK(holds(model, keys, "Variable: KEK\n"));
    CHECK(holds(model, keys, "Signature: none\n"));
    const UModelIndex list = firstItem(model, Types::SignatureList);
    REQUIRE(list.isValid());
    CHECK(str(model.name(list)) == "X.509 certificate");
    CHECK(str(model.text(list)) == "Example Signer");
    CHECK(holds(model, list, "Issuer: Example Signer\n"));
    CHECK(holds(model, list, "Valid from: 2020-01-02\n"));
    CHECK(holds(model, list, "Valid until: 2040-01-02\n"));
    CHECK(holds(model, list, "Public key: RSA, 1024 bits\n"));
    CHECK(model.headerSize(list) == sizeof(EFI_SIGNATURE_LIST) + GUID_SIZE);
    CHECK(model.body(list) == toBytes(certificate()));
}

TEST_CASE("A file whose lists don't fill it, or don't fit into it, isn't taken for one with keys")
{
    std::string tooLong = hashList();
    put(tooLong, offsetof(EFI_SIGNATURE_LIST, SignatureListSize), tooLong.size() + 1, 4);
    std::string noSize = hashList();
    put(noSize, offsetof(EFI_SIGNATURE_LIST, SignatureSize), 0, 4);
    std::string oddSize = hashList();
    put(oddSize, offsetof(EFI_SIGNATURE_LIST, SignatureSize), GUID_SIZE + SHA256_SIZE - 1, 4);
    std::string bigHeader = hashList();
    put(bigHeader, offsetof(EFI_SIGNATURE_LIST, SignatureHeaderSize), 0xFFFFFFF0, 4);
    std::string noCertificate = keyFile(std::string(), hashList());
    put(noCertificate, TIME_SIZE, 0xFFFFFFFF, 4);
    const std::string files[] = { keyFile(std::string(), hashList() + "x"),
                                  keyFile(std::string(), tooLong),
                                  keyFile(std::string(), noSize),
                                  keyFile(std::string(), oddSize),
                                  keyFile(std::string(), bigHeader),
                                  noCertificate,
                                  time() };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWith(bytesOfHex(DBX_FILE_GUID), files[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::SecureBootKeys) == 0);
        CHECK(countItems(model, Types::SignatureList) == 0);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("The variables with keys show their lists, also behind an empty time, and others don't")
{
    const std::string lists = certificateList() + hashList();
    const struct {
        const char* name;
        std::string data;
        int children;
    } variables[] = { { "db", lists, 2 },
                      { "dbxDefault", hashList(), 1 },
                      { "KEK", std::string(TIME_SIZE, '\0') + certificateList(), 2 },
                      { "dbx", lists + "x", 0 },
                      { "Setup", lists, 0 } };
    for (size_t i = 0; i < sizeof(variables) / sizeof(variables[0]); i++) {
        CAPTURE(i);
        std::string store(sizeof(VSS2_VARIABLE_STORE_HEADER), '\0');
        store.replace(0, GUID_SIZE, std::string(NVRAM_VSS2_AUTH_VAR_KEY_DATABASE_GUID.constData(), GUID_SIZE));
        put(store, offsetof(VSS2_VARIABLE_STORE_HEADER, Format), NVRAM_VSS_VARIABLE_STORE_FORMATTED, 1);
        put(store, offsetof(VSS2_VARIABLE_STORE_HEADER, State), NVRAM_VSS_VARIABLE_STORE_HEALTHY, 1);
        store += vss2Variable(variables[i].name, variables[i].data);
        put(store, offsetof(VSS2_VARIABLE_STORE_HEADER, Size), store.size(), 4);
        const UByteArray image = toBytes(nvramVolume(store));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex variable = firstItem(model, Types::VssEntry);
        REQUIRE(variable.isValid());
        REQUIRE(str(model.text(variable)) == variables[i].name);
        CHECK(model.rowCount(variable) == variables[i].children);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A raw file that a certificate fills shows it")
{
    const UByteArray image = toBytes(ffsVolume({ ffsFile(0x61, EFI_FV_FILETYPE_RAW, certificate()) }));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex index = firstItem(model, Types::Certificate);
    REQUIRE(index.isValid());
    CHECK(model.type(model.parent(index)) == Types::File);
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("A raw section that a certificate fills shows it, and one with more behind it doesn't")
{
    const std::string bodies[] = { certificate(), certificate() + "x", certificate().substr(1) };
    for (size_t i = 0; i < sizeof(bodies) / sizeof(bodies[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWith(std::string(GUID_SIZE, '\x61'), bodies[i]);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex index = firstItem(model, Types::Certificate);
        REQUIRE(index.isValid() == (i == 0));
        CHECK(ParserInvariants(&model).verify(image).empty());
        if (!index.isValid())
            continue;
        CHECK(str(model.name(index)) == "X.509 certificate");
        CHECK(str(model.text(index)) == "Example Signer");
        CHECK(holds(model, index, "Valid until: 2040-01-02\n"));
    }
}

// What the signatures of dbx cover
static std::string signedDbx(const UINT8 attributes)
{
    const std::string guid = bytesOfHex("CBB219D73A3D9645A3BCDAD00E67656F");
    return std::string("d\0b\0x\0", 6) + guid + (char)attributes + std::string(3, '\0') + time() + hashList();
}

TEST_CASE("The signature of a file with keys is for a value that is written or appended, and can hold it")
{
    const UINT8 written = 0x27;
    const UINT8 appended = 0x67;
    const std::string signature = bytesOfHex(DBX_SIGNATURE);
    const std::string appendSignature = bytesOfHex(DBX_APPEND_SIGNATURE);
    const struct {
        std::string signature;
        bool isValid;
    } cases[] = {
        { appendSignature, true },
        { pkcs7SignatureHolding(signedDbx(written), signature), true },
        { pkcs7SignatureHolding(signedDbx(appended), appendSignature), true },
        // The signature is of other data than it holds
        { pkcs7SignatureHolding(signedDbx(appended), signature), false },
        { pkcs7SignatureHolding(signedDbx(written), appendSignature), false },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = imageWith(bytesOfHex(DBX_FILE_GUID), keyFile(cases[i].signature, hashList()));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex keys = firstItem(model, Types::SecureBootKeys);
        REQUIRE(keys.isValid());
        CHECK(holds(model, keys, "Signature: valid\n") == cases[i].isValid);
        CHECK(holds(model, keys, "Signature: invalid\n") == !cases[i].isValid);
        CHECK(holds(model, keys, "Signer: Example Signer\n"));
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_SUITE_END();

}
