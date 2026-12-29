/* intel_me_manifest_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the manifests of Intel's ME, TXE and CSE firmware.
 */

#include <cstddef>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../bytereader.h"
#include "../../ffsparser.h"
#include "../../messages.h"
#include "../../parserinvariants.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "intel_acm.h"
#include "intel_cse_extension.h"
#include "intel_me_manifest.h"

namespace {

TEST_SUITE_BEGIN("intel_me_manifest");

TEST_CASE("A manifest's header is its item's header, and its info lists the header's fields")
{
    // The manifest of codePartition is at 40h, with its extensions behind a header of 80h bytes
    std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    const size_t manifest = 0x40;
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderVersion), 0x10000, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Date), 0x20230113, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionMajor), 16, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionMinor), 1, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionBugfix), 30, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, VersionBuild), 2307, 2);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, SecurityVersion), 5, 4);

    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
    const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
    REQUIRE(item.isValid());
    CHECK(str(model.name(item)) == "FTPR.man");
    CHECK(model.header(item).size() == sizeof(CPD_MANIFEST_HEADER));
    CHECK(countItems(model, Types::CpdExtension, item) == 2);
    const std::string info = str(model.info(item));
    CHECK(info.find("\nHeader type: 4\nHeader length: 80h (128)\nHeader version: 10000h\n") != std::string::npos);
    CHECK(info.find("\nDate: 2023-01-13\n") != std::string::npos);
    CHECK(info.find("\nVersion: 16.1.30.2307\nSecurity version number: 5\n") != std::string::npos);
    CHECK(info.find("leaked") == std::string::npos);
}

// The PKCS#1 v1.5 signature with SHA-256, and the PSS signature with SHA-384, of the manifest of
// signedPartition, made with the published test key of manifestKeyModulus. Big-endian
static const char* manifestPkcs1Signature =
    "A721DC13049219084E623E5A51BBC9A1495BAF18FAF70FEC1716D603C19C35B1B38DA6B82B431F01ED449BD1AECB9E02"
    "F8A89DED2F7E78ED2782263D97C02941C37944C4EC537FDA9B7B7A9CF120C9A728982EACC7663C58B30A65D063E05FB0"
    "F5E9FA66FFAC0B8759C3D8A1E0BEEBFFA33F6C0A3956BCD1DA3D742D5EA054F1719F4C1540DAEA95F25F510DE7945B9C"
    "0C448F20763C03AA0C2ED76C240C14DB6B1F46310694501BC1CB72105FEC2D827BD41DE0978FDDD358A7DD5A5438F612"
    "6FE219B41DDF3FD9A2B61B208D70B42C4B82A180AAF552356B442FE298B4161A25FE067ABF618B9311F6A63D9C3A6814"
    "BA51ECC41C363D8F6DCABAF0EDEF8F37";
static const char* manifestPssSignature =
    "4F0B44FFD38AF1E6E7280F66331800839673E98AAC15D8AF4FA9892A703BF887FBBC82F1168BECD97251E2563DF72013"
    "244DB318C590AF6445DEC803BF970EB55B8401EA2B9EB77FBF1106CC3A85E6D3C2F0EF45ADE60D21CB32E6C73798825C"
    "304CAC7C958905B6E01FA0DC0B3CA0DA0BD6D8CB8E1305088BC4191BA00FCB919190869A5BDF1EB557BDBCF326C5C27A"
    "A3DBB55B06650EF87E83A49F329E861262B9ECAD49CF9F0B43FFCCF7C23D467634AC6EC3E1B28319BE39A3528A31CF45"
    "56330F4398EE047FEC34EE326FC076BAB00456585FC97C492B61BF2E49FE52F21612572787D14C05B7CEAD6A79F26F5B"
    "9589A1DF52213142C06AA1F99C62010E";

// The RSA signature of signedPartition of header version 41002h with manifestXmss, by RSASSA-PSS with SHA-384,
// made with the published test key of manifestKeyModulus. Big-endian
static const char* manifestPssXmssSignature =
    "4ADD7F4392DBC356166EE658F63CADC5DF416E0A8413388E207489F0AC470E29A016E65F43039E495C2DFA686A942E7A"
    "62598306951A59D687FC5C885A6DB4BB4CB58AC43BF0AE2725CC949C964B3E5E9DB7AAC4DCCAE029E88B7922F560B636"
    "002CEA56C17A8DF626BC9DC7165034F687088EF68E4EA0D124FCD0266BEC3388F0BB4B6587B51BCC9A8E6F325FD469F8"
    "A82282C0A76CDFF69CB42021B16808ED135B6E64E2D7CA7F2E8C74CCD5DA0112AEB2FBF60B33BB1E618729768F82EE52"
    "2970CA194F09D08B450B801FBF08E66E7569F50B92D3CBB6E05AF05DA88FDA961EBAF9B20D14A8F8FA1F0D125FE47567"
    "CFEBBA55C48F66D02D811777F525CD23";
// The XMSS key and signature of the SHA-384 of the same, made for these tests with a signer written from
// RFC 8391, as Intel stores them
static const char* manifestXmss =
    "29C49FD75FC47C24791F0455BEE86BBEDB03B8803EFE4218E55CFFA4419DC6D6536C4302E18B5F65B1A33A6E8018866FA363"
    "9CF0C6DE59A5B8FD4880CE3719384AA10000737387CBABF9195088E3198B4D9F07AF0C88ECE77D0B17212B2C21F61CF8969F"
    "27948C0FB3A7C935E72428FBFDE5BE5818F1D98373898FAD5FA3ED03D9E77CF86C0EA7E3F4503B6FD0BEF60C891556DDD3A5"
    "9045EEDD5DF3276F4F112454BB2B23CB93E157B7DE9E2F6212B57D08BA7DE1BAF0B049AB705FB44FE46819F6122E5AEE4C69"
    "C10AD01E056F080E4E778D6C21E5654E6F7EE9224A821232256CD43975FF83F6B22C17950EF54E94174114B7A21CB4EC33BD"
    "9CEC1FE01B03BD16EE6DC449A89D55E4514CD7C3CD1433A59C5C368935A753879AF845F9FA6800460B9FCC3BBA02CAEF934F"
    "6CF765B64BEB866703FB405F9B258EE1EEBDF3C5F785345533A9DEEACE197EE02F54051E5BF04176F3D1EDAD2CC7627C86A9"
    "027F471280270F415FD0D058DE59AEDE50FC738189EEFE3D58C5028F09EC8BA03A41356EC683C1D5AF50C50C514BA4725224"
    "D9808E33208648970E2B666833F4539C5B93AC3AE0FF8012787396B9E1524ACEBED48B5D77529EA88E5ACB8F2282319E5E02"
    "587A07523FC763DDDFAEC46F7FDE720E6CFFE8A5B71494A3AAECCDC8722153BD919011182DCB9BBE6FA8924BDAD81B717950"
    "7285DCE36EE6286981CD937EDB70AD66300817AF670DED2D4A7DFCFB16D756481FF2D5EC770490AC70AF141598554A87DF1A"
    "8A5CDCE68DF10B8E8B45263FF29AE640AC49DDEBAE7D3B3CC4F421670DDF13CF214F87714C269314EDB1DBA6CD63B110ECFB"
    "645EA907CF06456942E7843D9368E5D03B819076CF7E0721C4F874BD4CE608BD424CC21B71E183D6A04BBD8DEC1EFC613FED"
    "7EA8F479F632383B4FBC558BA4277C2225AACD6AC69A10FCC3454746CD6ABB7F422B6395E3D28BE698E523395E60F2081BE5"
    "02C9F48CDB194D454798F2591BC5D5970129A9B63A0CF55B9C1B1256E0C80A0EFAA1026BB16C0B1BCDB0ADCE39EDF9B60AE9"
    "33A801B8624A3104CB31225049BAA7678BA99FC7F86403630E151C8172B822B7273BFD6CC8CCBBA1DA0ABC28A0021586A739"
    "05A89CE7EDC20FCFAB9484A59A53F3C8D8B70F7D98509285B43290B1DD27A36C93ADAAD9BEC155413E63EC1440A485B7B794"
    "AE1BEF949975C55BED93884F211C029D50E54B505F9F98B6677A52ACC52611C6097E46A384CE6B5D37AC6109B9221A511763"
    "550044874FCB1EF4C1E82DB08C64AF48F48F831D26110C820E5129496919F3E278BCC8F23B7CBC5D98D66C6ED10D8519AA0A"
    "6B4DC1C1DDA1205857549A9799F771FAE4C4EF58AD3324B16A1AFC0363B26B37094CE7D34E0F702FEF4185CFE9C7775C6736"
    "E72BE4B0E3F7B3B2033197969BC4358F3DFB76A9F9515FF9E1DEE24415C398AE6D1BC42262FA9563CA563F736C94A50C4E27"
    "6E301A776D29624BE7D59C31D583C939FDDD41B2EAAEE827EDB8DC5978E937DDA6A04D83E5BFA7682D8B8716FBB359AB6CE9"
    "BFCAA88440E6A8E8183E5AE606AE8D2E57D3C0B16F3F67440F76311B5F2BD119D530B48E1371AE59C1DC99ADA8818D3570D1"
    "3FF1EC51ACC04059A13B1172E6D0DD71C7326911FC47F10390981DE9647BA5B66001E2236A562599321BF9FF270918F71A79"
    "7403566E72A00A26FD7682031A29ADA94BAF6AB0B9063E2F35ED095315E0F49B2CA82CF2A01DB666BFE8F364E147A45BA7B9"
    "BE7B6ED8E1F299670BEBCBEEA0EC9728ECEFE15469805FCDDBE244863749B5223E0D4E3CA62ECF971B1834937CAAD2FB4642"
    "C40979F0D25BA1A94260C8B175A322DA0BC8749F871BF424B8DAB49C401BAA058CE740F3A3B016E90BC3C4E4A35C017B6E9B"
    "C9B13BCC0367D799815F92CD6710225A46E6D8E6FFD9A2F59CAF5DC318A8986140FE7E2D0C235BED4C283DE4ADE901447A9D"
    "7DA1C5E301EB5769F79BAF4483748BC12DAFCD9956F8F40AC0F7801606C0E2263D8DA60D156E693DDC8863C2BF5928BB359D"
    "E2E5528BA2BADBE0353FAD1EEBBC905F49167D63C765835B337AC53ABAA7807138681855AEFB9FFD1145D4EC554C45FE294E"
    "58AE6749EF852553F3C27729E47FAEF5D28CB67E2772559F971B7CAEC4DC6AFD8B79A994892228126F4B73C48B3755A67AE2"
    "6700CC276A6BC018E052B62A943B3110ECDD224D08B068544B0CDE218EFB47408872EF8F10FF65D8A30C9A176791135DC62D"
    "7F4BA704F2EABBE331B2E7CDC689C10DE30569E73CFF42060A9891F19502FCDDA23C95875174AF565910E0CA69C1B871C04E"
    "B4A8382383A20177C99DF5FE31EB9084C6094A4C588DC48D2BE40B448757FFBCE400A6E61BF080FE0FEA8EBEB6CE410137B1"
    "9B58E9B3973232EC02BDF30B2E809DC833A960A7C08F069F2E510D03E242F7104913D155A85AC553D20F44EBAE3622CE9C00"
    "8004E2DAC5D2E2E6545CE60B2E353C1A320CC07173A5C3131DBD78B700096E4EF2A98E4CAA8362EAD1855B571E1A3C74C631"
    "5799FFF2203307085AB9AF7F8540B5A2838307C17803F2379998E12683D1524C954461A527C8E49D7D0C63BFA3CF1423C2B9"
    "83E8CB0460C061B70483BC7C3702EA7D123B509492DF48137E0A9F5BFCEA0618F987606CEE245B686CC56E7F28C7EF94455C"
    "B38B5C19A8D142C8BBEF11CB72F8FB26A23DC61A4164F8195ED6FE508340B4C5B02EF2E750ED2B3EB4110F34BF0567BC6B2F"
    "0A4D7C6237B6F67A3ABCA18EB592FC68CB562B0ED586BC8EF3AF2C096F53083C8A6F697BD9CC9A4EAE68A9E76015ED6EACFF"
    "920EA0FF016816007648799D19D117C4CD0DAC4356C5D18AEE3D2856A8E3A4959D71A3AE17D1565A12B996250BA375C9E97E"
    "BF1914830F49E29351FDEAC2F89E0BC09C9DE9214C5FED7747CCFEABD5AED9F80581E1FCB4E6B15D72DEB9EFBD70A86946A2"
    "F2394A14E7C41A64CF74D94FE07BFEE8CA00B721BEE397EFFAD7F193C31978647C2C5AF67C748B22A08F4CA9B12300C593B3"
    "784E2B628F22A02D25D2A16AF1C65D4EDF4EE11E4755668588A43FDF6E9AAB7EEC403C055A93B8028673FDBFBBDA17C09CD1"
    "FDF6AAF9F69A1128C2A2EC1AE9897CA47B788AC5668E1304FB1CC1E6474A9DA52B3569F67C9FDB543C74472C129B8475BCC6"
    "EDD6CE77DF3F08C3AA4AEDBC6E3C8967391DF12F673A64379A24840EEA71DD63981C48054C4979406FC84FFB0B6FC1276E24"
    "C9DD4B1AC36F498EFDB5F60C9180CADD473487C74C300FB5511E31622EDF32FDBCA20F62E1515E5D2312CD7A24C1B3617797"
    "DA37E81F547A3CE6B28550FF3E2939A4D0F63CC47B12D7CF873DF5FF8B31198009C9BA5F9BE926394FEDE73753E33A9C6798"
    "45FA80BEFE1E0E6791415F7F8215834F4F11455F6A65756900C4B35A6E9E7C9ABC73A6895C8609565F21F155E405DDEDD830"
    "005C03F82B5CD01F296383461FC835E430C3403037760B93995BDE9DDA1E341A5C8E8B23D17ECB93F2F015CD45DF48A7FA8D"
    "5EBBD81EBFFF44B9A1AE286F7844D93218A3AF1D55457572251A88AF3FA4CBC1D297320C83C84B0C2CC7FE2DB3C4D104651B"
    "3F0B8D425A48D49A8B815F2C6B56D8BC014AD12542D9ECC43073A8C391F4675B25AB4159CC40D2994E95D001EBB4D5E38E0D"
    "E15FCAEB090F34E73AFC1AFE52CF919E805EE974F65229F899B5443136C96C605A91BDC097A6859AD58AE23F1939F26C1D0A"
    "7D438D8F68D38D1A1B898C97B5485F6D9D80B47790C85218450346A22EC8CA15F51CBD37BF8C2B077DD502B50E0B566BD477"
    "1294160E34779DB845C270443891D61B04DE40B081BD4F10958587C39BD3AC0C5C07D00E109CFE22A077D54967C89F29439F"
    "5BE2C8A5B7D3";

// The partition of codePartition, with the test key, the signature and the XMSS block given in its manifest's
// header, behind which the extensions follow. The manifest is at 40h, the length of its entry at 24h
static std::string signedPartition(const UINT32 headerVersion, const std::string & signature,
                                   const std::string & xmss = std::string())
{
    std::string partition = codePartition("FTPR", 2, CPD_EXT_TYPE_PARTITION_INFO, 0x1000, 0x1000);
    const size_t manifest = 0x40;
    const std::string modulus = bytesOfHex(manifestKeyModulus);
    std::string exponent(4, '\0');
    put(exponent, 0, 0x10001, 4);
    const std::string keyArea = std::string(modulus.rbegin(), modulus.rend())
        + exponent
        + std::string(signature.rbegin(), signature.rend())
        + xmss;
    const size_t manifestSize =
        sizeof(CPD_MANIFEST_HEADER) + 0x10 + sizeof(CPD_EXT_PARTITION_INFO) + keyArea.size();
    partition.insert(manifest + sizeof(CPD_MANIFEST_HEADER), keyArea);
    partition.resize(0x1000);
    put(partition, 0x24, manifestSize, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderLength),
        (sizeof(CPD_MANIFEST_HEADER) + keyArea.size()) / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, HeaderVersion), headerVersion, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, Size), manifestSize / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, ModulusSize), modulus.size() / 4, 4);
    put(partition, manifest + offsetof(CPD_MANIFEST_HEADER, ExponentSize), 1, 4);
    return partition;
}

TEST_CASE("The RSA signature of a manifest covers its header up to the key and all behind the header")
{
    const std::string pkcs1 = bytesOfHex(manifestPkcs1Signature);
    const std::string pss = bytesOfHex(manifestPssSignature);
    const std::string zeros(pkcs1.size(), '\0');
    const struct {
        UINT32 headerVersion;
        const std::string & signature;
        bool zeroKey;
        size_t changed; // The offset of a byte changed in the partition, or 0
        const char* line;
        UINT8 result;     // Of the integrity records, or 0 for none
        UINT16 algorithm; // Of the hash they name
    } cases[] = {
        { ME_MANIFEST_HEADER_VERSION_PKCS1, pkcs1, false, 0, "RSA signature: valid", IntegrityResults::Valid,
          TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PKCS1, pkcs1, false, 0x40 + 0x284 + 0x1C, "RSA signature: invalid",
          IntegrityResults::Invalid, TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PKCS1, pkcs1, false, 0x40 + 0x24, "RSA signature: invalid",
          IntegrityResults::Invalid, TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PSS, pss, false, 0, "RSA signature: valid", IntegrityResults::Valid,
          TCG_HASH_ALGORITHM_ID_SHA384 },
        { ME_MANIFEST_HEADER_VERSION_PSS, pkcs1, false, 0, "RSA signature: invalid", IntegrityResults::Invalid,
          TCG_HASH_ALGORITHM_ID_SHA384 },
        { 0x20000, pkcs1, false, 0, "RSA signature: not verified, the header version is unknown",
          IntegrityResults::NotVerified, TCG_HASH_ALGORITHM_ID_SHA256 },
        { ME_MANIFEST_HEADER_VERSION_PKCS1, zeros, true, 0, "RSA signature: not set", 0, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string partition = signedPartition(cases[i].headerVersion, cases[i].signature);
        if (cases[i].zeroKey)
            partition.replace(0x40 + sizeof(CPD_MANIFEST_HEADER), 0x204, std::string(0x204, '\0'));
        if (cases[i].changed != 0)
            partition[cases[i].changed] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
        const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find(std::string("\nExponent size: 4h (4)\n") + cases[i].line)
              != std::string::npos);
        const bool invalid = cases[i].result == IntegrityResults::Invalid;
        CHECK((messagePosition(parser, MeMessages::ManifestSignatureInvalid) >= 0) == invalid);

        // The header up to the key and the extensions, as two parts of one group
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
        const size_t expectedParts = cases[i].result == 0 ? 0 : 2;
        REQUIRE(parts.size() == expectedParts);
        if (expectedParts == 0) {
            CHECK(model.coverage(item) == ItemCoverage::None);
            continue;
        }
        CHECK(isCoveredBySignature(model, item, (UINT32)sizeof(CPD_MANIFEST_HEADER), 0x204, cases[i].result));
        const UINT32 expected[2][2] = {
            { model.base(item), (UINT32)sizeof(CPD_MANIFEST_HEADER) },
            { model.base(item) + 0x284, 0x10 + (UINT32)sizeof(CPD_EXT_PARTITION_INFO) },
        };
        for (size_t j = 0; j < 2; j++) {
            CHECK(parts[j].offset == expected[j][0]);
            CHECK(parts[j].size == expected[j][1]);
            CHECK(parts[j].group == parts[0].group);
            CHECK(parts[j].mechanism == IntegrityMechanisms::MeManifestSignature);
            CHECK(parts[j].algorithm == cases[i].algorithm);
            CHECK(parts[j].result == cases[i].result);
        }
    }
}

TEST_CASE("The signature of a key file in a partition is verified as that of a manifest is")
{
    const struct {
        const char* name;
        size_t changed; // The offset of a byte changed in the partition, or 0
        const char* line;
        UINT8 result; // Or 0 for no record
    } cases[] = {
        { "rot.key", 0, "\nRSA signature: valid", IntegrityResults::Valid },
        { "oem.key", 0x40 + 0x24, "\nRSA signature: invalid", IntegrityResults::Invalid },
        { "oem.key", 0x40 + offsetof(CPD_MANIFEST_HEADER, HeaderId), NULL, 0 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string partition =
            signedPartition(ME_MANIFEST_HEADER_VERSION_PKCS1, bytesOfHex(manifestPkcs1Signature));
        const size_t entry = partition.find("FTPR.man");
        REQUIRE(entry != std::string::npos);
        partition.replace(entry, 8, std::string(cases[i].name) + std::string(1, '\0'));
        if (cases[i].changed != 0)
            partition[cases[i].changed] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
        const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::CodeCpdPartition);
        REQUIRE(item.isValid());
        CHECK(str(model.name(item)) == cases[i].name);
        const bool isSigned = cases[i].line != NULL;
        const std::string line = isSigned ? cases[i].line : "RSA signature";
        CHECK((str(model.info(item)).find(line) != std::string::npos) == isSigned);
        const bool invalid = cases[i].result == IntegrityResults::Invalid;
        CHECK((messagePosition(parser, MeMessages::ManifestSignatureInvalid) >= 0) == invalid);
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
        const size_t recorded = cases[i].result == 0 ? 0 : 2;
        REQUIRE(parts.size() == recorded);
        if (cases[i].result != 0)
            CHECK(isCoveredBySignature(model, item, (UINT32)sizeof(CPD_MANIFEST_HEADER), 0x204, cases[i].result));
    }
}

TEST_CASE("What the signature of a manifest covers ends with the manifest, whatever size its header states")
{
    const std::string whole =
        signedPartition(ME_MANIFEST_HEADER_VERSION_PKCS1, bytesOfHex(manifestPkcs1Signature));
    const size_t sizeField = 0x40 + offsetof(CPD_MANIFEST_HEADER, Size);
    const UByteArray wholeBytes = toBytes(whole);
    LE_UINT32 field = 0;
    REQUIRE(ByteReader(wholeBytes).read(sizeField, field));
    const UINT32 stated = field;
    const struct {
        UINT32 size;   // Stated, in units of 4 bytes
        size_t length; // Of the partition
    } cases[] = {
        { stated + 1, whole.size() },
        { 0x20000060, whole.size() },
        { stated, 0x40 + (size_t)stated * 4 - 1 },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string partition = whole.substr(0, cases[i].length);
        put(partition, sizeField, cases[i].size, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
        const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find("its sizes don't fit the manifest") != std::string::npos);
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
        REQUIRE(parts.size() == 2);
        CHECK(parts[1].offset == model.base(item) + 0x284);
        CHECK(parts[1].offset + parts[1].size == model.base(item) + model.fullSize(item));
        CHECK(parts[1].result == IntegrityResults::NotVerified);
    }
}

TEST_CASE("The XMSS signature of a manifest covers the SHA-384 of what its RSA signature covers")
{
    const std::string pss = bytesOfHex(manifestPssXmssSignature);
    const std::string xmss = bytesOfHex(manifestXmss);
    const size_t xmssOffset = 0x40 + 0x284;
    const size_t headerLength = 0x284 + sizeof(INTEL_ACM_XMSS);
    const struct {
        bool withXmss;
        size_t changed; // The offset of a byte changed in the partition, or 0
        const char* lines;
        UINT8 rsaResult;
        UINT8 xmssResult;
    } cases[] = {
        { true, 0, "RSA signature: valid\nXMSS signature: valid", IntegrityResults::Valid,
          IntegrityResults::Valid },
        { true, 0x40 + headerLength + 0x1C, "RSA signature: invalid\nXMSS signature: invalid",
          IntegrityResults::Invalid, IntegrityResults::Invalid },
        { true, xmssOffset + offsetof(INTEL_ACM_XMSS, WotsSignature) + 0x100,
          "RSA signature: valid\nXMSS signature: invalid", IntegrityResults::Valid, IntegrityResults::Invalid },
        { true, 0x40 + sizeof(CPD_MANIFEST_HEADER) + 5, "RSA signature: invalid\nXMSS signature: valid",
          IntegrityResults::Invalid, IntegrityResults::Valid },
        { false, 0, "RSA signature: invalid\nXMSS signature: not verified, the header has no room for it",
          IntegrityResults::Invalid, IntegrityResults::NotVerified },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        const std::string block = cases[i].withXmss ? xmss : std::string();
        std::string partition = signedPartition(ME_MANIFEST_HEADER_VERSION_PSS_XMSS, pss, block);
        if (cases[i].changed != 0)
            partition[cases[i].changed] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(partition)) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(toBytes(partition)).empty());
        const UModelIndex item = firstOfSubtype(model, Types::CpdPartition, Subtypes::ManifestCpdPartition);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find(std::string("\nExponent size: 4h (4)\n") + cases[i].lines)
              != std::string::npos);
        const bool rsaInvalid = cases[i].rsaResult == IntegrityResults::Invalid;
        const bool xmssInvalid = cases[i].xmssResult == IntegrityResults::Invalid;
        CHECK((messagePosition(parser, MeMessages::ManifestSignatureInvalid) >= 0) == rsaInvalid);
        CHECK((messagePosition(parser, MeMessages::ManifestXmssSignatureInvalid) >= 0) == xmssInvalid);

        // The same two parts for each signature, in a group of its own
        const std::vector<INTEGRITY_RECORD> parts = integrityOf(model, item);
        REQUIRE(parts.size() == 4);
        const UINT32 signedEnd = cases[i].withXmss ? (UINT32)headerLength : 0x284;
        const UINT32 keyOffset = (UINT32)sizeof(CPD_MANIFEST_HEADER);
        const bool isInvalid = rsaInvalid || xmssInvalid;
        const bool isValid =
            cases[i].rsaResult == IntegrityResults::Valid && cases[i].xmssResult == IntegrityResults::Valid;
        UINT8 worst = IntegrityResults::NotVerified;
        if (isInvalid)
            worst = IntegrityResults::Invalid;
        else if (isValid)
            worst = IntegrityResults::Valid;
        CHECK(isCoveredBySignature(model, item, keyOffset, signedEnd - keyOffset, worst));
        const UINT32 expected[2][2] = {
            { model.base(item), (UINT32)sizeof(CPD_MANIFEST_HEADER) },
            { model.base(item) + signedEnd, 0x10 + (UINT32)sizeof(CPD_EXT_PARTITION_INFO) },
        };
        for (size_t j = 0; j < parts.size(); j++) {
            CAPTURE(j);
            const bool isXmss = j >= 2;
            CHECK(parts[j].offset == expected[j % 2][0]);
            CHECK(parts[j].size == expected[j % 2][1]);
            CHECK(parts[j].group == parts[j - j % 2].group);
            CHECK(parts[j].algorithm == TCG_HASH_ALGORITHM_ID_SHA384);
            if (isXmss) {
                CHECK(parts[j].mechanism == IntegrityMechanisms::MeManifestXmss);
                CHECK(parts[j].result == cases[i].xmssResult);
            }
            else {
                CHECK(parts[j].mechanism == IntegrityMechanisms::MeManifestSignature);
                CHECK(parts[j].result == cases[i].rsaResult);
            }
        }
        CHECK(parts[2].group != parts[0].group);
    }
}

TEST_SUITE_END();

}
