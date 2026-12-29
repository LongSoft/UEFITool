/* ami_capsule_header_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of the copy of the Aptio capsule header.
 */

#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../databases.h"
#include "../../messages.h"
#include "../../records.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../../utility.h"
#include "ami_capsule_header.h"
#include "ami_rom_layout.h"
#include "../uefi/uefi_capsule.h"
#include "../uefi/uefi_file.h"
#include "../uefi/uefi_section.h"
#include "../../crypto/sha2.h"

namespace {

TEST_SUITE_BEGIN("ami_capsule_header");

static const size_t COPY_SIZE = 0x800;
static const size_t LAYOUT_OFFSET = 0x458; // Right after a certificate with both key blocks
static const size_t SIGNING_KEY = 0x48;    // The modulus in the first key block
static const size_t ROOT_KEY = 0x258;      // The modulus in the second key block

static std::string area(const UINT32 address, const UINT32 size, const UINT32 type)
{
    std::string bytes(sizeof(AMI_ROM_AREA), '\0');
    put(bytes, offsetof(AMI_ROM_AREA, Address), address, 8);
    put(bytes, offsetof(AMI_ROM_AREA, Offset), address & 0xFFFFF, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Size), size, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Type), type, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Attributes), 0x20A, 4);
    return bytes;
}

// A copy with an RSA2048/SHA256 certificate whose keys are made of the bytes given, and a map of two areas
static std::string capsuleHeader(const char signingKey, const char rootKey)
{
    std::string header(COPY_SIZE, '\0');
    header.replace(0, sizeof(EFI_GUID), APTIO_SIGNED_CAPSULE_GUID.constData(), sizeof(EFI_GUID));
    put(header, offsetof(EFI_CAPSULE_HEADER, HeaderSize), COPY_SIZE, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, Flags), 0x10008, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), COPY_SIZE + 0x100000, 4);
    put(header, offsetof(APTIO_CAPSULE_HEADER, RomImageOffset), COPY_SIZE, 2);
    put(header, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), LAYOUT_OFFSET, 2);
    const size_t certificate = sizeof(APTIO_CAPSULE_HEADER);
    put(header, certificate, LAYOUT_OFFSET - certificate, 4);
    put(header, certificate + offsetof(WIN_CERTIFICATE, Revision), 0x200, 2);
    put(header, certificate + offsetof(WIN_CERTIFICATE, CertificateType), 0xEF1, 2);
    header.replace(certificate + sizeof(WIN_CERTIFICATE), sizeof(EFI_GUID),
                   EFI_CERT_TYPE_RSA2048_SHA256_GUID.constData(), sizeof(EFI_GUID));
    header.replace(SIGNING_KEY, 0x100, std::string(0x100, signingKey));
    header.replace(ROOT_KEY, 0x100, std::string(0x100, rootKey));
    const std::string map = area(0xFFF00000, 0x100000, AMI_ROM_AREA_VOLUME)
        + area(0xFFE00000, 0x20000, AMI_ROM_AREA_DATA)
        + std::string(sizeof(AMI_ROM_AREA), '\0');
    header.replace(LAYOUT_OFFSET, map.size(), map);
    return header;
}

// A volume with a section of the GUID that holds the data
static UByteArray sectionImage(const UByteArray & guid, const std::string & data)
{
    const std::string subtype(guid.constData(), sizeof(EFI_GUID));
    const std::string section = ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, subtype + data);
    return toBytes(ffsVolume({ ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, section) }, 0x1000));
}

TEST_CASE("The copy of the Aptio capsule header shows its certificate, and its map as a ROM layout")
{
    const UByteArray image = sectionImage(AMI_CAPSULE_HEADER_SECTION_GUID, capsuleHeader('\x11', '\x22'));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(parser.getMessages().empty());
    CHECK(ParserInvariants(&model).verify(image).empty());
    const UModelIndex index = firstItem(model, Types::AptioCapsuleHeader);
    REQUIRE(index.isValid());
    CHECK(str(model.name(index)) == "AMI Aptio capsule header");
    CHECK(str(model.info(index))
              .find("\nCapsule GUID: 4A3CA68B-7723-48FB-803D-578CC1FEC44D\nCapsule image size: 100800h (1050624)"
                    "\nFlags: 00010008h (persist across reset, not signed)\nCertificate type: RSA2048/SHA256")
          != std::string::npos);
    CHECK(model.headerSize(index) == LAYOUT_OFFSET);
    CHECK(model.bodySize(index) == COPY_SIZE - LAYOUT_OFFSET);

    // The map, and the space behind it, which move with the copy
    REQUIRE(model.rowCount(index) == 2);
    const UModelIndex layout = model.index(0, 0, index);
    CHECK(model.type(layout) == Types::AmiRomLayout);
    CHECK(model.rowCount(layout) == 2);
    CHECK(model.type(model.index(1, 0, index)) == Types::Padding);
}

TEST_CASE("A copy without a signature or a map shows what it has")
{
    std::string noCertificate = capsuleHeader('\x11', '\x22');
    noCertificate.replace(sizeof(APTIO_CAPSULE_HEADER), LAYOUT_OFFSET - sizeof(APTIO_CAPSULE_HEADER),
                          LAYOUT_OFFSET - sizeof(APTIO_CAPSULE_HEADER), '\0');
    std::string noMap = noCertificate;
    put(noMap, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), 0, 2);
    noMap.replace(LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, '\0');
    // Some have the certificate's header and the GUIDs of the hashes with zeros behind them, and a map with one
    // empty area
    std::string emptyCertificate = capsuleHeader('\0', '\0');
    const size_t hashType = sizeof(APTIO_CAPSULE_HEADER) + sizeof(WIN_CERTIFICATE_UEFI_GUID);
    emptyCertificate.replace(hashType, sizeof(EFI_GUID), EFI_HASH_ALGORITHM_SHA256_GUID.constData(),
                             sizeof(EFI_GUID));
    emptyCertificate.replace(LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, COPY_SIZE - LAYOUT_OFFSET, '\0');
    put(emptyCertificate, LAYOUT_OFFSET + offsetof(AMI_ROM_AREA, Address), 0xAA55, 8);
    std::string unknownArea = noCertificate;
    put(unknownArea, LAYOUT_OFFSET + offsetof(AMI_ROM_AREA, Type), 2, 4);
    const struct {
        std::string data;
        const char* certificate;
        size_t headerSize;
        int children;
    } cases[] = {
        { noCertificate, "\nCertificate: not set", LAYOUT_OFFSET, 2 },
        { noMap, "\nCertificate: not set", sizeof(APTIO_CAPSULE_HEADER), 0 },
        { emptyCertificate, "\nCertificate type: RSA2048/SHA256\nSignature: not set", LAYOUT_OFFSET, 2 },
        { unknownArea, "\nCertificate: not set", LAYOUT_OFFSET, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = sectionImage(AMI_CAPSULE_HEADER_SECTION_GUID, cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().empty());
        CHECK(ParserInvariants(&model).verify(image).empty());
        const UModelIndex index = firstItem(model, Types::AptioCapsuleHeader);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find(cases[i].certificate) != std::string::npos);
        CHECK(model.headerSize(index) == cases[i].headerSize);
        CHECK(model.rowCount(index) == cases[i].children);
    }
}

TEST_CASE("Only a signed Aptio capsule header whose map lies in the section is shown as a copy")
{
    const std::string copy = capsuleHeader('\x11', '\x22');
    std::string unsignedCapsule = copy;
    unsignedCapsule.replace(0, sizeof(EFI_GUID), APTIO_UNSIGNED_CAPSULE_GUID.constData(), sizeof(EFI_GUID));
    std::string mapBehind = copy;
    put(mapBehind, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), COPY_SIZE + 1, 2);
    std::string mapInHeader = copy;
    put(mapInHeader, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), sizeof(APTIO_CAPSULE_HEADER) - 1, 2);
    const struct {
        UByteArray guid;
        std::string data;
        int copies;
    } cases[] = {
        { AMI_CAPSULE_HEADER_SECTION_GUID, copy, 1 },
        { UByteArray(sizeof(EFI_GUID), '\x33'), copy, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, unsignedCapsule, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, mapBehind, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, mapInHeader, 0 },
        { AMI_CAPSULE_HEADER_SECTION_GUID, copy.substr(0, sizeof(APTIO_CAPSULE_HEADER) - 1), 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image = sectionImage(cases[i].guid, cases[i].data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(countItems(model, Types::AptioCapsuleHeader) == cases[i].copies);
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("A leaked signing or root key in the copy is reported")
{
    const char path[] = "ami_capsule_header_tests.pem";
    std::vector<std::pair<UString, UByteArray>> leaked;
    std::vector<UINT8> key(0x100, 0x11);
    leaked.push_back(std::make_pair(UString("Test key, not secret"), rsa2048PublicKeyPem(key.data())));
    REQUIRE(keyDatabaseExportToFile(path, leaked) == U_SUCCESS);
    initKeyDatabase(path);
    std::remove(path);

    const struct {
        char signingKey;
        char rootKey;
        const char* message;
        const char* info;
    } cases[] = {
        { '\x11', '\x22',
          "Aptio capsule header copy is signed with a leaked key (Test key, not secret), anyone can sign a "
          "modified image",
          "\nSigning key is leaked: Test key" },
        { '\x22', '\x11',
          "Aptio capsule header copy holds a leaked root key (Test key, not secret), anyone can sign capsules for "
          "firmware that trusts it",
          "\nRoot key is leaked: Test key" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const UByteArray image =
            sectionImage(AMI_CAPSULE_HEADER_SECTION_GUID, capsuleHeader(cases[i].signingKey, cases[i].rootKey));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(parser.getMessages().size() == 1);
        CHECK(messageLevel(parser, cases[i].message) == MessageLevels::Warning);
        const UModelIndex index = firstItem(model, Types::AptioCapsuleHeader);
        REQUIRE(index.isValid());
        CHECK(str(model.info(index)).find(cases[i].info) != std::string::npos);
    }
    initKeyDatabase(path); // Which is gone, so that the other tests have no leaked keys
}

// Signatures made with the published EDK2 test key of manifestKeyModulus over the test capsules below. The
// 10002 and 10006 ones sign PKCS#1 v1.5, the 10003 one RSASSA-PSS, and the PKCS#7 one is a bare SignedData with
// the EDK2 test certificate
static const char* SIGNATURE_10002 =
    "38FA102B215E3B389FECE07F98F66D37B348E0DEEF990AB1F5AEF436A2B70B1221E3D2C0136D3CBDC37AC1E9F9C2CB9F"
    "DF85420DEDB132FF4FEB2A578C2C6F095C9D747AAF9874DD182439876FAE5308678FF63588A699E3F1258056CE382680"
    "5B99D3055A61031780829902A68DE691A29F1A605F5E6D9E04458B8A1B7F15383D15D34EBCA0BE27E257052DCCAB3662"
    "B32902C1F5A573C91B1D2491A4137F1ADEF5C4DBA06789FBFB9B114C49EBDE67D29DEF943CC3A822F67776014F0725A7"
    "8C30BDBE63BEA3AD45CA0384F644E33CD622F3B2A693E93E268E5C0DBF4F1F459BC1747CC71B9FF443690EC5E78B8714"
    "5A478635989375C2AC90F77B455C1A6D";

static const char* ROOT_SIGNATURE_10002 =
    "50C28ACF7ED6D2DB8417CAFC822B7FDCD72655E41C6A0092FDF458F05BEAC4D1A56D33D3341BD0FC9157B217CEE5D364"
    "B6C5E55B01EE214EA8C3272FEB323F888FB964DE4686B7E6A6D07C8D795C84648ACEDA8E557F727B0F21476E12182EA5"
    "DD53A7468012BC94B903A2007F754A4F42A67434D25874692AC8851E42FDD1FD13ABA3CCD44C21D5F0810E7C8D8DFEAD"
    "69D692B5EAE220FDB102C0039710FE9E8936CB54752FE4C0F7760168D429FA68E909773806C3ACCA20FC06BF1D16C38E"
    "741C93B51CC4A61C581B51E3B5BFC17CB6B3B13D881753B32F97145C243D380AC0E3EFAD49FD24ABD260648824CB1A72"
    "25865D45A188C4A49BE277C9F31B86C1";

static const char* PSS_SIGNATURE_10003 =
    "8A9F9150C40E6DF7956D743C276F8613F6856B0DABAE0152620CE8DD9F816214818622B1683E9EB66A563F58A122FFAE"
    "D50180A1AA1CA1F3657D659062A839A4C0234ECDCEF2A589F1807E5F706A434BDBC5132ABC996ED55A88B80216B71B7F"
    "7A999681DF8341D4B7E3880ADCC2DDABF6DD72C48878F7CA426FC6D190CCC92FF7B1A5AE1D0457B9BB982292221124AF"
    "E3D991E7A1E483A68C062C728540E94E50ED02A76DBE09842CAD056BB6FCE8255B8822020B75B7306888B918B63EA960"
    "730A8B7EE07B0A092494F4FD500525891F7388874EB77D9E8DDEC78C0E55B223AE8CF2BDAF06D0C762D95E5493B92379"
    "BE7B21C9E0644DA1DB2A1872FD0B76A6";

static const char* SIGNATURE_10006 =
    "243306C65DF206EA80AF6A141B2EE5BA2BFEED382C57355E0A58BDF2A69163978DAD8631B7C98A7E815265EB7F35568F"
    "952C38BC62DE00CCBDD381C7B99030A4B6BA072014A1524B6289D9ED90182D373924DA7EAE4ACEE44DDA9F9FA35DB50B"
    "21E0D573B11ED07933A71D7FC8C65F5CDF1BA05674DF62E6D7A18C7E4BBF0E6D2A6BB1704F84D64EE7E5F54F1E8B95CC"
    "91A40C52A942096E460D111820A173A295FB20DFBD77063CFC48137994E5794613ADF4A3F9AC2507F2354ECF2FF1E154"
    "56881638BD5EF293EA0774835B71AD949749708968A3F32CC7393CC5BD7DC33A1E41D69994BF8F9067C4E70E41134C1C"
    "08A708AB4F917874586A6EF0207F61BD";

static const char* ROOT_SIGNATURE_10006 =
    "70D1487063368A5F62C99518648B074E3204D5FA9CF7C24EA3868A4D7A6C353F026B486BDB0F72396B81DDD15713E97D"
    "3D9B01239A38C6C49B8D2B6D1A8297E27E62D28C19E8B7785242C6BC74F0649275431B8C928CE44ABD167AC7354278AA"
    "DBB4AA9657A190AF39C946CAAF5074CB724FACA5FBB1D49C84E253FED6E0B55C89AA7B8DE65ED2C0AAFE16ADB9603E6F"
    "C57109B391962CA8AC73D72F30116E14B7F95B5F27FD67A20DE950B271A8F4068776A4B4015AE151C1F18E6935B4321E"
    "923CBE4A0380FA0CF3C80D459891B07BF314E9349F60B85145EC321AC1E0D8E1FBEDE46C123DF33266F7FCE25A84C793"
    "7EE6B501C1B1FF198358610C0A1A7216";

static const char* PKCS7_SIGNATURE_10000 =
    "308205F9020101310D300B0609608648016503040201300B06092A864886F70D010701A082042F3082042B30820313A0"
    "0302010202021003300D06092A864886F70D01010B05003074310B300906035504061302434E310B300906035504080C"
    "02534831123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493110300E0603550403"
    "0C07546573745375623122302006092A864886F70D010901161365646B6969407469616E6F636F72652E6F7267301E17"
    "0D3137303431303038333830345A170D3138303431303038333830345A3075310B300906035504061302434E310B3009"
    "06035504080C02534831123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B4949311130"
    "0F06035504030C0854657374436572743122302006092A864886F70D010901161365646B6969407469616E6F636F7265"
    "2E6F726730820122300D06092A864886F70D01010105000382010F003082010A0282010100F7BED8D5FF4DFD2258C260"
    "60C5CCA163A2BDE5FD146C7D61CC07F812A7F593D91E283A0AC67A075EDFC0159E93CAC83803915BC14BF94C9186C9CA"
    "17FA0A8CC37B6B088B8DA7248EAF26D1B3C51D5978749A28BA51E648F0AC44C786FE95ACE0354F5A2228175BAF5CDE8C"
    "677CEDD21A1F82A3E71A32501741CB102ACFAB206FEEC8ADF5F21A359FDC96A711DD9A9D5D04547C493B744F2983E663"
    "34D6BFE564C6C12041EC87A4BB88C66CAC9BBE98FA16D10FFFC6320090B77CE0FE6383C84029C5C7359C84E1AB15CA1E"
    "AA07FF84B873A2246F6A5827BE37336E8DD6E2C805C050FF5B1A03A9BD65D66A07C8EB9BC39A1309D0FE27E430745975"
    "902906F8AF0203010001A381C53081C230090603551D1304023000301106096086480186F84201010404030205A03033"
    "06096086480186F842010D042616244F70656E53534C2047656E65726174656420436C69656E74204365727469666963"
    "617465301D0603551D0E04160414C0084B828E22FF705ACFFA5F2110259CB6AF90F9301F0603551D23041830168014D6"
    "9D66D6497CFA208D5D75692A410A7A035AA5EB300E0603551D0F0101FF0404030205E0301D0603551D25041630140608"
    "2B0601050507030206082B06010505070304300D06092A864886F70D01010B050003820101003BBD81DDA64F6EEB7769"
    "30A02DE4CACA53D771567FF0BAA35A61032E72F40BA5C135D9F816321576C0E1E59A4DDF271ABB0A70FC4156916CBDCE"
    "41859040303EB0635227DAFBD56145113FBEF78467CBA0734F3F9D92BBC84B859A2FFBCB675EDCFE03AC302654961A1D"
    "C437124A469C85A6F7784FD54C4CCE3149B8D5861E5BB5122283524A09164A7C1941581C220F7717D5FA948AF4224EAB"
    "C4732AD8C6A78AE4A1E9C32324C19819FDBFE7C4F248879FAD74DED80DD3290476ECE6237D724E97F1FBBBEE074BD015"
    "080EDBF4D8A1479892868E47AD6A8D0B8326BB3F03F2214E2369D671E93CE92B43B30B68A83B6EC9E9176E5CC5E65418"
    "D20A2A0E292C318201A33082019F020101307A3074310B300906035504061302434E310B300906035504080C02534831"
    "123010060355040A0C095469616E6F436F7265310E300C060355040B0C0545444B49493110300E06035504030C075465"
    "73745375623122302006092A864886F70D010901161365646B6969407469616E6F636F72652E6F726702021003300B06"
    "09608648016503040201300D06092A864886F70D010101050004820100F04A91F8A8CBCB3FCC743D7612B55B32F595F8"
    "3704B5604BB6AAFF4C67116B1344681B94DF4E31C4BEE86CF9858FC155C09C8C1A4C2CEE759963D62F785182B6862D6E"
    "FB69FAA0440F818F11C9E6F77B2EA1F7FF4DFC843301D761E301EBE967D0B89C54E0E6DAD680D1AAB4D6A3156F1321EF"
    "D9BCDDD8F3EB867CC8D399DA97BF04CA895AC037B0A2CDC258FEBE3C2C850B19F1C6B4F3DEAFA589E5437BA7D9747AD6"
    "383689F8FBFFAF16AF832C06E987D831A4035C907A5AD9442F186BC49A074B19CDD0074D7813684DBF52BB6E9231A1D9"
    "A028F6F4C21AC6AB8EECD200CC002ADB6DD14524D4996AFBC7E582B78E9A07F73F391D69C4C3739AA1E398482A";

// A signed capsule whose image is a volume with a copy of the capsule's header, in a file the signature doesn't
// cover, so that one signature is verified in the capsule and in the copy
static const size_t SIGNED_IMAGE_SIZE = 0x3000;
static const size_t PKCS7_LAYOUT_OFFSET = 0x700; // Behind a PKCS#7 certificate
static const size_t ROOT_SIGNATURE = 0x358;      // The signature in the second key block

static std::string copyFile(const std::string & copy)
{
    const std::string subtype(AMI_CAPSULE_HEADER_SECTION_GUID.constData(), sizeof(EFI_GUID));
    return ffsFile(0x31, EFI_FV_FILETYPE_FREEFORM, ffsSection(EFI_SECTION_FREEFORM_SUBTYPE_GUID, subtype + copy));
}

static std::string imageWithCopy(const std::string & copy)
{
    return ffsVolume({ copyFile(copy) }, SIGNED_IMAGE_SIZE);
}

static std::string mapArea(const UINT32 offset, const UINT32 size, const UINT32 attributes)
{
    std::string bytes(sizeof(AMI_ROM_AREA), '\0');
    put(bytes, offsetof(AMI_ROM_AREA, Address), 0x100000000ULL - SIGNED_IMAGE_SIZE + offset, 8);
    put(bytes, offsetof(AMI_ROM_AREA, Offset), offset, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Size), size, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Type), AMI_ROM_AREA_VOLUME, 4);
    put(bytes, offsetof(AMI_ROM_AREA, Attributes), attributes, 4);
    return bytes;
}

// The header of the volume and the erased space behind the file are signed, the file with the copy isn't
static std::string signedMap()
{
    const std::string file = copyFile(std::string(COPY_SIZE, '\0'));
    const size_t fileStart = imageWithCopy(std::string(COPY_SIZE, '\0')).find(file);
    const size_t fileEnd = fileStart + file.size();
    return mapArea(0, (UINT32)fileStart, AMI_ROM_AREA_SIGNED)
        + mapArea((UINT32)fileStart, (UINT32)(fileEnd - fileStart), 0)
        + mapArea((UINT32)fileEnd, (UINT32)(SIGNED_IMAGE_SIZE - fileEnd), AMI_ROM_AREA_SIGNED)
        + std::string(sizeof(AMI_ROM_AREA), '\0');
}

static std::string signedHeader(const UINT32 flags, const std::string & certificateType,
                                const std::string & certificateData, const size_t layoutOffset)
{
    std::string header(COPY_SIZE, '\0');
    header.replace(0, sizeof(EFI_GUID), APTIO_SIGNED_CAPSULE_GUID.constData(), sizeof(EFI_GUID));
    put(header, offsetof(EFI_CAPSULE_HEADER, HeaderSize), COPY_SIZE, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, Flags), flags, 4);
    put(header, offsetof(EFI_CAPSULE_HEADER, CapsuleImageSize), COPY_SIZE + SIGNED_IMAGE_SIZE, 4);
    put(header, offsetof(APTIO_CAPSULE_HEADER, RomImageOffset), COPY_SIZE, 2);
    put(header, offsetof(APTIO_CAPSULE_HEADER, RomLayoutOffset), layoutOffset, 2);
    const size_t certificate = sizeof(APTIO_CAPSULE_HEADER);
    put(header, certificate, sizeof(WIN_CERTIFICATE_UEFI_GUID) + certificateData.size(), 4);
    put(header, certificate + offsetof(WIN_CERTIFICATE, Revision), 0x200, 2);
    put(header, certificate + offsetof(WIN_CERTIFICATE, CertificateType), 0xEF1, 2);
    header.replace(certificate + sizeof(WIN_CERTIFICATE), sizeof(EFI_GUID), certificateType);
    header.replace(certificate + sizeof(WIN_CERTIFICATE_UEFI_GUID), certificateData.size(), certificateData);
    const std::string map = signedMap();
    header.replace(layoutOffset, map.size(), map);
    return header;
}

// Both key blocks hold the published test key, with the signatures given
static std::string rsaHeader(const UINT32 flags, const std::string & signature, const std::string & rootSignature)
{
    const std::string sha256(EFI_HASH_ALGORITHM_SHA256_GUID.constData(), sizeof(EFI_GUID));
    const std::string key = bytesOfHex(manifestKeyModulus);
    const std::string data = sha256 + key + signature + sha256 + key + rootSignature;
    return signedHeader(flags, std::string(EFI_CERT_TYPE_RSA2048_SHA256_GUID.constData(), sizeof(EFI_GUID)), data,
                        LAYOUT_OFFSET);
}

// The header with the signatures put in, highest byte first, and the capsule of it and an image with its copy
static std::string rsaSigned(const UINT32 flags, const char* signature, const char* rootSignature)
{
    std::string header = rsaHeader(flags, bytesOfHex(signature), std::string(0x100, '\0'));
    if (rootSignature != NULL)
        header.replace(ROOT_SIGNATURE, 0x100, bytesOfHex(rootSignature));
    return header;
}

static std::string pkcs7Signed()
{
    return signedHeader(0x10000, std::string(EFI_CERT_TYPE_PKCS7_GUID.constData(), sizeof(EFI_GUID)),
                        bytesOfHex(PKCS7_SIGNATURE_10000), PKCS7_LAYOUT_OFFSET);
}

static std::string infoOf(const TreeModel & model, const UINT8 type)
{
    const UModelIndex index = firstItem(model, type);
    return index.isValid() ? str(model.info(index)) : std::string();
}

static size_t countIntegrity(const TreeModel & model, const UINT8 type, const UINT8 mechanism, const UINT8 result)
{
    const std::vector<INTEGRITY_RECORD> integrity = integrityOf(model, firstItem(model, type));
    size_t count = 0;
    for (size_t i = 0; i < integrity.size(); i++) {
        if (integrity[i].mechanism == mechanism && integrity[i].result == result)
            count++;
    }
    return count;
}

TEST_CASE("An Aptio capsule's signatures are verified, in the capsule and in the copy of its header")
{
    const std::string header = rsaSigned(0x10002, SIGNATURE_10002, ROOT_SIGNATURE_10002);
    const std::string image = imageWithCopy(header);
    const size_t freeSpace = image.size() - 0x10; // Behind the file of the copy, which is signed
    const size_t unused = COPY_SIZE - 0x10;       // Behind the map, which isn't
    const struct {
        const char* name;
        size_t offset;
        const char* capsule;
        const char* copy;
        const char* message;
        UINT8 result;
    } cases[] = {
        { "as signed", 0, "\nSignature: valid\nRoot signature: valid", "\nSignature: valid\nRoot signature: valid",
          NULL, IntegrityResults::Valid },
        { "a signed byte changed", COPY_SIZE + freeSpace, "\nSignature: invalid\nRoot signature: valid",
          "\nSignature: invalid\nRoot signature: valid", "Aptio capsule signature is invalid",
          IntegrityResults::Invalid },
        { "an unsigned byte changed", unused, "\nSignature: valid\nRoot signature: valid",
          "\nSignature: valid\nRoot signature: valid", NULL, IntegrityResults::Valid },
        { "the root signature changed", ROOT_SIGNATURE, "\nSignature: valid\nRoot signature: invalid",
          "\nSignature: valid\nRoot signature: valid",
          "Aptio capsule root signature of the signing key is invalid", IntegrityResults::Valid },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        std::string capsule = header + image;
        if (cases[i].offset != 0)
            capsule[cases[i].offset] = (char)(capsule[cases[i].offset] ^ 0x5A);
        const UByteArray bytes = toBytes(capsule);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(bytes).empty());
        CHECK(infoOf(model, Types::Capsule).find(cases[i].capsule) != std::string::npos);
        CHECK(infoOf(model, Types::AptioCapsuleHeader).find(cases[i].copy) != std::string::npos);
        if (cases[i].message != NULL)
            CHECK(messageLevel(parser, cases[i].message) == MessageLevels::Error);
        CHECK(messageLevel(parser, "Aptio capsule signature isn't verified") == -1);

        // The header's start and its map, and the two signed areas of the image
        const UINT8 result = cases[i].result;
        CHECK(countIntegrity(model, Types::Capsule, IntegrityMechanisms::AptioSignature, result) == 4);
        CHECK(countIntegrity(model, Types::AptioCapsuleHeader, IntegrityMechanisms::AptioSignature, result) == 4);
        const std::string info = cases[i].capsule;
        const bool isRootValid = info.find("Root signature: valid") != std::string::npos;
        CHECK(countIntegrity(model, Types::Capsule, IntegrityMechanisms::AptioRootSignature,
                             integrityResultOf(isRootValid))
              != 0);
    }
}

TEST_CASE("The Security tab lists the ranges an Aptio capsule's signatures cover, with their results")
{
    const std::string header = rsaSigned(0x10002, SIGNATURE_10002, ROOT_SIGNATURE_10002);
    const UByteArray bytes = toBytes(header + imageWithCopy(header));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bytes) == U_SUCCESS);
    const std::string security = str(parser.getSecurityInfo());
    // The image's areas, the header's start and the map, and what the root signs
    CHECK(security.find("AMI Aptio capsule found at base 0h\n"
                        "Signed range: 800h, size 48h\n"
                        "Signed range: 1074h, size 278Ch\n"
                        "Signed range: 0h, size 38h\n"
                        "Signed range: 458h, size 60h\n"
                        "Root-signed range: 20h, size 228h\n"
                        "Signature: valid\n"
                        "Root signature: valid\n")
          != std::string::npos);
    CHECK(security.find("AMI Aptio capsule header found at base 874h\nSigned range: 800h, size 48h\n")
          != std::string::npos);
}

TEST_CASE("An area an Aptio capsule's map lists twice is one signed range of the image")
{
    // The first area again in place of the end of the map, which the signature doesn't cover then
    std::string header = rsaSigned(0x10002, SIGNATURE_10002, ROOT_SIGNATURE_10002);
    const size_t end = LAYOUT_OFFSET + 3 * sizeof(AMI_ROM_AREA);
    header.replace(end, sizeof(AMI_ROM_AREA), header.substr(LAYOUT_OFFSET, sizeof(AMI_ROM_AREA)));
    const UByteArray bytes = toBytes(header + imageWithCopy(header));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(bytes) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(bytes).empty());
    CHECK(infoOf(model, Types::Capsule).find("\nSignature: invalid") != std::string::npos);
    CHECK(countIntegrity(model, Types::Capsule, IntegrityMechanisms::AptioSignature, IntegrityResults::Invalid)
          == 4);
}

TEST_CASE("Aptio capsules signed with RSASSA-PSS, with a root signature of the key only, and with PKCS#7 verify")
{
    const struct {
        const char* name;
        std::string header;
        const char* info;
    } cases[] = {
        { "PSS without a root signature", rsaSigned(0x10003, PSS_SIGNATURE_10003, NULL),
          "\nSignature: valid\nRoot signature: not set" },
        { "the root signing the key", rsaSigned(0x10006, SIGNATURE_10006, ROOT_SIGNATURE_10006),
          "\nSignature: valid\nRoot signature: valid" },
        { "PKCS#7", pkcs7Signed(),
          "\nSigner: TestCert\nIssuer: TestSub\nRoot certificate: not in the signature\nSignature: valid" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const UByteArray bytes = toBytes(cases[i].header + imageWithCopy(cases[i].header));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(infoOf(model, Types::Capsule).find(cases[i].info) != std::string::npos);
        CHECK(infoOf(model, Types::AptioCapsuleHeader).find(cases[i].info) != std::string::npos);
        CHECK(parser.getMessages().size() == 1); // That changes to the image break the signature
    }
}

TEST_CASE(
    "An Aptio capsule that holds more than its image is verified over its end, where a failure isn't certain")
{
    // Erased flash in front of the image, as in a capsule of a whole flash, and the image's copy, which is in it
    const std::string header = rsaSigned(0x10002, SIGNATURE_10002, ROOT_SIGNATURE_10002);
    const std::string capsule = header + std::string(0x1000, '\xFF') + imageWithCopy(header);
    const struct {
        const char* name;
        size_t changed;
        const char* capsule;
        const char* copy;
        int level;
    } cases[] = {
        { "as signed", 0, "\nSignature: valid", "\nSignature: valid", -1 },
        { "a signed byte changed", capsule.size() - 0x10,
          "\nSignature: not verified, the image it signs isn't certain", "\nSignature: invalid",
          MessageLevels::Warning },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        std::string data = capsule;
        if (cases[i].changed != 0)
            data[cases[i].changed] = (char)(data[cases[i].changed] ^ 0x5A);
        const UByteArray bytes = toBytes(data);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(bytes).empty());
        CHECK(infoOf(model, Types::Capsule).find(cases[i].capsule) != std::string::npos);
        CHECK(infoOf(model, Types::AptioCapsuleHeader).find(cases[i].copy) != std::string::npos);
        CHECK(messageLevel(parser, "Aptio capsule signature isn't verified, the image it signs isn't certain")
              == cases[i].level);
        CHECK(messageLevel(parser, "Aptio capsule signature is invalid") == -1);
        const std::vector<INTEGRITY_RECORD> records =
            integrityOf(model, firstItem(model, Types::Capsule), IntegrityMechanisms::AptioSignature);
        REQUIRE_FALSE(records.empty());
        const UINT8 result = cases[i].changed != 0 ? IntegrityResults::NotVerified : IntegrityResults::Valid;
        CHECK(records[0].result == result);
    }
}

TEST_CASE("An Aptio capsule signature that can't be verified says why, with a warning for the capsule")
{
    std::string outside = rsaSigned(0x10002, SIGNATURE_10002, ROOT_SIGNATURE_10002);
    put(outside, LAYOUT_OFFSET + 2 * sizeof(AMI_ROM_AREA) + offsetof(AMI_ROM_AREA, Size), SIGNED_IMAGE_SIZE, 4);
    const struct {
        const char* name;
        std::string header;
        const char* reason;
    } cases[] = {
        { "a table in the header", rsaSigned(0x10022, SIGNATURE_10002, ROOT_SIGNATURE_10002),
          "its header holds a table that isn't known" },
        { "an area outside the image", outside, "a signed area lies outside the image" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].name);
        const UByteArray bytes = toBytes(cases[i].header + imageWithCopy(cases[i].header));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(bytes) == U_SUCCESS);
        // Both reasons are too long for the line, so they go below the result
        const std::string info = std::string("\nSignature: not verified\n  ") + cases[i].reason;
        CHECK(infoOf(model, Types::Capsule).find(info) != std::string::npos);
        CHECK(infoOf(model, Types::AptioCapsuleHeader).find(info) != std::string::npos);
        CHECK(messageLevel(parser, std::string("Aptio capsule signature isn't verified, ") + cases[i].reason)
              == MessageLevels::Warning);
        CHECK(messageLevel(parser, "is invalid") == -1);
    }
}

TEST_CASE("All that the signature of an Aptio capsule covers counts for the limit of hashed data")
{
    const std::string header = rsaSigned(0x10002, SIGNATURE_10002, ROOT_SIGNATURE_10002);
    TreeModel model;
    ParserContext context(&model);
    context.hashingBudget = SIGNED_IMAGE_SIZE;
    const AptioSignature signature =
        verifyAptioSignature(context, toBytes(header), toBytes(imageWithCopy(header)), true);
    UINT64 size = 0;
    for (size_t i = 0; i < signature.ranges.size(); i++)
        size += signature.ranges[i].size;
    CHECK(signature.ranges.back().inHeader);
    CHECK(context.hashingBudget == SIGNED_IMAGE_SIZE - size);
}

TEST_CASE("The signature of an Aptio capsule isn't verified over too many areas or too much data")
{
    const std::string header = rsaSigned(0x10002, SIGNATURE_10002, ROOT_SIGNATURE_10002);
    const UByteArray image = toBytes(imageWithCopy(header));
    std::string manyAreas = header.substr(0, LAYOUT_OFFSET);
    for (int i = 0; i < 1025; i++)
        manyAreas += mapArea(0, 1, AMI_ROM_AREA_SIGNED);
    manyAreas += std::string(sizeof(AMI_ROM_AREA), '\0');
    const struct {
        std::string header;
        UINT64 budget;
        const char* line;
    } cases[] = {
        { header, SIGNED_IMAGE_SIZE, "Signature: valid" },
        { header, 0x100, "Signature: not verified, there is too much to hash" },
        { manyAreas, SIGNED_IMAGE_SIZE, "Signature: not verified, its map has too many signed areas" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        TreeModel model;
        ParserContext context(&model);
        context.hashingBudget = cases[i].budget;
        const AptioSignature signature = verifyAptioSignature(context, toBytes(cases[i].header), image, true);
        CHECK(str(signature.info.toString()).find(cases[i].line) == 0);
    }
}

TEST_SUITE_END();

}
