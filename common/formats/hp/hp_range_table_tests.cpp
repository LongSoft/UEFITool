/* hp_range_table_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of HP's tables of signed flash ranges.
 */

#include <algorithm>
#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../rawarea.h"
#include "../../records.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "hp_range_table.h"

namespace {

TEST_SUITE_BEGIN("hp_range_table");

// The signatures of HP's signed range tables in the images below, made with the published test key of
// manifestKeyModulus. Big-endian
static const char hpRangesV2Signature1[] =
    "A19DE54179CFE398842F947812C61AB9834576E5CF15F1D984DACF465ED54D3A40B298337AFC99087D75D75C2E40AD55"
    "110CBB05A3F6577AD43D8D6AC50274CC9DE0AE0A69795B6B04B3906B3D60599A061A3BC4E962CF700F05AC6D54F10D9B"
    "5D20D4A8F671B86E65A7C13DF5888C39805A984FBDA11E19A19717787A545376354BBFD9A7C810A7F9D8D9B4E73678E8"
    "AEAF2E7117CB472F2782122C3FC42EF6458D9C35E4FCAA76BC9DF3F9A865EA07548176708F234999DC434A48F316ECA5"
    "B88D89D987B899FD9DC5F2A37EF95CFCB92924F4A8793C2F2A5DCE0EE7974D57DE030D195A91DC69DAEF9654CD805D92"
    "811BF7AC26C2005A43399DE3E271287B";

static const char hpRangesV2Signature2[] =
    "A020E2AD8B2DF0A22AAD5D98D76610106295248CF512EC44A6FFB9D273AE4A238AAFA183E4F5F0A87407934745AC43C9"
    "D31E1679AA4900B38ECDFC4E988897FC48EADD20638E31C5FCDA6087E44532A86F0F6314B61456F861C7C961CD5F9847"
    "7D10DE11DACDA8D39683B4688313CDDB5884E47F43C2879B12FD702CE983AB583775FBD884A05890BF458CA19F3145F6"
    "6EB3842A56A12E7C3B7EE52EC3B8054B4E926DFD39DF4D2798B4B14B1B888A3A636CBB48FCD16459DB2C739FA07D0B04"
    "9B22417225DC713E1FA1700A7F31A7E5295F8321EE118348D77F680DB2E222F95DB2336AF5C231A6271CEABF3C845F70"
    "41967D52BE6A8EBED9AF9D484B418B65";

static const char hpRangesV2TableSignature[] =
    "A02AEF9E5313BF07280B01F7CA75C769CE68617B577587FB265021FC18A234CF6939D4BC138D1C35BFEBEE901700BC17"
    "A59394D52B63D612FAD2E6FE2A5C1FDC443A5731673B8CA426D8042E65FC9A4DC107885567B9A255F3BA665429FA032B"
    "AEB2E5CC4CE3BC708BA7B63A8CABB5AEF2C434D334146DEC6204D3CDC5F0B6C8C1B37F8556D71D23C38432539FB8519E"
    "BB0D87096785EFCF7EA29D87B3E480CA3FF267DCC25715D34D6BBF115166A7A4F3A320BE73316B4BC2E0D3920FF35EE1"
    "548CBFD448FAAB2152D7438321250FB927D65AB6558A72EF8ED0A4E1DE1C577FC63FC6A70B37CEE9009BF9C28E03693E"
    "9DC3DC0D98FEEC5456984D9E7D6A76E2";

static const char hpRangesV2HeaderSignature[] =
    "74DF2EC81F655CC9E84F67DBA8F8D3C363B3C85AD37BF816447D409D2B265B91AD7AA8E4A4B05CC40F96A56D79FBB023"
    "9F51D85157E2D3D0B895AF00B02F1C1828C6DAD7E122B884A9085533842BD8AA7A5252A223FD337680FD1889077EA206"
    "7AA8B486293571AE4CDA22C41371D244806CA787E3DA268729A93CF8E1B03680E499805ACD057C215EEDAD0B3268F5A5"
    "EADDB1388FBED4AFE5951FB1647B166226AFDEE457F97B7209824AF92EC4F0D8B3EB3EFE47176D3099366CD36C2843B6"
    "414311DB8D4F0BDBBDA82527493713B0DFC5FF94CD70FF2404421FA3D7AC8C19E7C4683A6D3DB4CA3D9889B5DF635125"
    "5B7DE0EFB254AE9CC28068ACBE5C4043";

static const char hpRangesV1Signature1[] =
    "8FAF84CA6B72FF3BEB3C275597C8B324D51D8E8440A1B448D39A52F55D9120ADA924D702A7D652A798C9CCBE1759E815"
    "EA917596B48BAB96104B08B606BC5283F6289236962D7FEFC0E2A0F5DCBE8CCC7D5CF6547DA2D9B7B35BF16997A76463"
    "5D2216DEE1B4BD807BF1FA348234506207F1AD0E6944CDF3D810AAF0CCFDE2A187DFD816B8D7E0719541ACF5612372C3"
    "97E1A18D12BE64EE30384B3F1AD55641AA39CEE3776D73BF95E74532F1ABA9E4DAF8DFBE148DB0E90B8855BEEA0ADE3B"
    "5A2336DB1DC06D9D9975A5094E80E615D3E2CA4F9F62ED2F639EA6BDF34EA1CA10162EFE09BFD48D1E15B7AFE28D0750"
    "7FB2E3457C2E58C8A57D206D74532D2E";

static const char hpRangesV1Signature2[] =
    "21D8398A4C6E94A51A4D7F38DD59BF43B408F9E3609EB68FA343E4684702EF22427E06D5DDC95BD7810CC51FC476A42D"
    "0AC977B2324F1EC9CA4237E21AB4F9E2E8B89C542AA960FBD38277A6624BD92FE9D9E59E778570FF04D832DDD64CC9B7"
    "47E262D62A73DBA481E93A3A2AB496675109E7A4AB4431A8E29CF5A5C458059E9CA9FFB82E7FAA111EC09C9B42825FE4"
    "2EC19E2C17A1E514DF170FD2C3A67676FA7113540000DA4F01C32FEDE8CD4F838C8EC8D7E5C2973507565DF6F922A866"
    "CC94FE504BDEAE294992632BF7D5EFF2220C3A19F501745F47A31DE047447258CF40B99E4FFFF79991AE4A877EC2E2B9"
    "44E396B69BC63AE40F6BE3EA294D2308";

static const char hpRangesV1TableSignature[] =
    "96B73AAC6B0CB3EE7A9083FBB5011B42EC21A6A8970D529F1FFA54E943A8631F39DB3745D0E9A2102BF3C51A109330B9"
    "C9905A246A55F9F6FBE8EF45FB0BB034B7B52DA33A33ED89093E6EA21957B3CBF5D8677C4B712C85C1D4182886D20DA3"
    "07CBA8931FFF28E449825693C04271E58B0AE90AD3C2A8C6D28DB93AF234A9C788298944E43934C85CDA9BC29EFA4D00"
    "7C17CBEAC54BC0FEB3531498A3A5BC24E5B459409827BC4A807C080ED7AF9D322910CFB63FB1FA608EEBBA23D604AF5F"
    "A9EBAC74C6FAC181DCEF6A3527BA3A0CE96226E2E1B9AF3BD4208CB52239D212FB694F8DAE41F78F8166BFEFCDBE41BC"
    "0FBF139CBF0A8DD02A5FB35D1B20B86F";

static const char hpRangesV1HeaderSignature[] =
    "B8BC8AB0C7752A1E32CA0B5707099A2C702E9756AFC1E0DFF5E4A4C15470EE8B926A06E3A0459B8238E4A6E723B7D5DE"
    "D8C047739CC0716C02FE513D80FCD0D0072FF42F152226DA21807043DA631FA8335A974BBAA4108948BD3E0739C36794"
    "1A708405DFEDD8511F3C1AC9E85A6FADD4860BF9923A6728C42E888CA8D8A68931718BB9F3A2CCD9CC86A48D1BE59CF2"
    "53E8FD753892DCA3D82746202EB32A7639B975DB936D32811C2AAD000A2BA54AD4DACE9F0FEC1D2AED32685EC80A62F1"
    "0D811C6FA470CBE665A0B66C1783E1E0BF7EBD3334EBD57EE95D0513DE3ADBF83A376787005F4EB3EE052AD9F4392C9F"
    "F45C38D0A522B62938DDC19E3EEF79D2";

static const char hpRangesSplitSignature1[] =
    "17EBEBF0D7015C7F9FB1BF79C82A7523730F339719C628A54F3D8ED806B4501C6105D88361D0AA2002E50FC32988C748"
    "678BC6460E737332A84E4DD76BDEB5443F4AE8F8EE9665B52CD304C92B7E83551CCABA92EE31A32E8ACDAE70DBA05C97"
    "795B1C83263F5B2CECF9DABC6DE0F471CF8D34D21D21615D9EA977B2EF1EB36D51AF8FB42595CDAB350EBA12D75E4A36"
    "BBF87153EC155E4CD58A210C1CB16504160F5442EA928DE0EDA1BC15EEF7939BE374F2500CD728CA956057BEA13614B6"
    "CC6559CE433CD5858A24DFF9D326FDCFBE8ECEE78E0D97A79471D78164949E2D0135D716C1EC068E90C2FAA906479972"
    "E32D00383AD4C8AEA543EC24920B4EFF";

static const char hpRangesSplitTableSignature[] =
    "9F7A712A966324654F2F92C6C54DE86F105E56719B4F41D00B855509540C7F88995823D2FAC973154787743BC47BB265"
    "1939F5686B129C2C1961E588F0540C6D6329BA67F28677A521D424F3EADEFA6A26376F6D07377DB530DD2B106BC95409"
    "29A449BFFD1C101795C26F71FEB8B648055F67A0CC2D426E48346315414DBEDF70D9EE2A87C0C68611821047D961F408"
    "E284D3DC32DC4650C53387DE872B485C05AE4A779A113D0A19711F06415D2BB539A141D9A6947FCA56B7875723AABD88"
    "1B36651AE9F653B81474D0A8F1EAC9CA065ED88D4C817607A54D63D1A8AF0D5123A3BB26D13E7BFA5092EAA69FBD1F40"
    "EF489B97788E39FEF34897371FFDDF29";

static const char hpRangesSplitHeaderSignature[] =
    "2ACD506A626CAC9C4471F62A6423BB2BBBB142D103EC720A9CF0D35C4DDD3B100963AC349D6A0E53228E0CD9C237DA00"
    "23938197344152B422D58E44383276363D22B5399657E5BBECD833F780C63CB34416BE2BA40B6DB2C6680F8C01C7338A"
    "F8D866C05D559D6EED685348C98B0D812D27E3564E739FB184AE0F41122842A2F81BCFF807B9BFE5A72910DF193392CF"
    "2B42D4106EAE98D98072F50C80EBD75033AFD843CDF4906EB1E6A5F9BC4D25334AB56B781FE95B6CE869A9DD6CDA29A1"
    "3098EB010BF22964AE653541F4D8B46CF6E59D4950EB80FB448305B9627E3B410E4116B10C63E3BD9B0A39A6F46D3638"
    "26963E9EC32C077EA7A7A3D7AA909568";

static UINT32 hpTestAddress(const UINT32 offset)
{
    return 0xFFFF0000UL + offset;
}

// HP's signed range table of version 1 or 2 with four ranges, the signatures of one or two of them, and a header
// with a name, a date, a version and more ranges, given by their offsets from the header's own size field
static std::string hpRangeTable(const UINT32 version, const std::vector<std::pair<UINT32, UINT32>> & ranges,
                                const std::vector<std::pair<UINT32, std::pair<UINT32, UINT32>>> & named,
                                const std::vector<const char*> & signatures)
{
    std::string table(0x678, '\xFF');
    table.replace(0, 0x10, std::string(0x10, '\0'));
    put(table, 0x4, version, 4);
    put(table, 0xC, 0x100, 4);
    for (size_t i = 0; i < ranges.size(); i++) {
        const UINT32 address = ranges[i].second != 0 ? hpTestAddress(ranges[i].first) : 0xFFFFFFFF;
        put(table, 0x10 + i * 8, address, 4);
        put(table, 0x14 + i * 8, ranges[i].second, 4);
    }
    const UINT32 header = 0x230;
    table.replace(header, 0x148, std::string(0x148, '\0'));
    put(table, header, 0x140, 4);
    put(table, header + 4, 0x234, 4);
    put(table, header + 8, version, 4);
    table.replace(header + 0x10, 3, "S95");
    put(table, header + 0x20, 2026, 4);
    put(table, header + 0x24, 10, 2);
    put(table, header + 0x26, 12, 2);
    put(table, header + 0x28, 25, 2);
    put(table, header + 0x2E, 1, 2);
    for (size_t i = 0; i < named.size(); i++) {
        put(table, header + named[i].first, hpTestAddress(named[i].second.first), 4);
        put(table, header + named[i].first + 4, named[i].second.second, 4);
    }
    // The signatures of the two ranges, then those of the table and the header
    const UINT32 places[] = { 0x30, 0x130, 0x378, 0x478 };
    for (size_t i = 0; i < signatures.size(); i++) {
        if (signatures[i] == NULL)
            continue;
        const std::string signature = bytesOfHex(signatures[i]);
        table.replace(places[i], signature.size(), std::string(signature.rbegin(), signature.rend()));
    }
    return table;
}

// A 64 KB flash image without a volume top file: the second range, controller firmware with the key, the table,
// and the first range 1000h behind the table, followed by what the table names. A table with two signatures comes
// with a twin, which would stand 1000h in front of the second range
static std::string hpRangeImage(const std::string & firmware, const std::string & table, const bool twin = true)
{
    std::string image(0x10000, '\xFF');
    image.replace(0, 0x1000, std::string(0x1000, '\x66'));
    image.replace(0x1000, firmware.size(), firmware);
    image.replace(0x2000, table.size(), table);
    image.replace(0x3000, 0x1000, std::string(0x1000, '\x11'));
    image.replace(0x4000, 0x800, std::string(0x800, '\x22'));
    image.replace(0x4800, 0x100, std::string(0x100, '\x33'));
    image.replace(0x4900, 0x100, std::string(0x100, '\x44'));
    image.replace(0x4A00, 0x100, std::string(0x100, '\x55'));
    image.replace(0x5000, 0x1000, ffsVolume(std::vector<std::string>(), 0x1000));
    if (twin)
        image.replace(0x6000, table.size(), table);
    return image;
}

static std::string hpRangeTableV2()
{
    return hpRangeTable(
        2, { { 0x3000, 0x800 }, { 0, 0x800 }, { 0x3000, 0x1000 }, { 0, 0x1000 } },
        { { 0x49, { 0x4000, 0x800 } },
          { 0x11E, { 0x4800, 0x100 } },
          { 0x126, { 0x4900, 0x100 } },
          { 0x12E, { 0x4A00, 0x100 } } },
        { hpRangesV2Signature1, hpRangesV2Signature2, hpRangesV2TableSignature, hpRangesV2HeaderSignature });
}

// The ranges of the table above, which are items in it. The last two are those of its signatures, whose checks
// are in their info
static void checkHpRangeItems(const TreeModel & model, const UModelIndex & table, const std::string & firstCheck,
                              const std::string & secondCheck)
{
    const struct {
        const char* name;
        const char* info;
        std::string check;
    } ranges[] = {
        { "Flash range", "Range address: FFFF3000h\nRange size: 800h (2048)", "" },
        { "Flash range", "Range address: FFFF0000h\nRange size: 800h (2048)", "" },
        { "Signed flash range", "Range address: FFFF3000h\nRange size: 1000h (4096)", firstCheck },
        { "Signed flash range", "Range address: FFFF0000h\nRange size: 1000h (4096)", secondCheck },
    };
    REQUIRE(model.rowCount(table) == 4);
    for (int i = 0; i < 4; i++) {
        CAPTURE(i);
        const UModelIndex range = model.index(i, 0, table);
        CHECK(model.type(range) == Types::HpRangeTableEntry);
        CHECK(str(model.name(range)) == ranges[i].name);
        CHECK(str(model.text(range)) == "");
        CHECK(model.offset(range) == 0x10 + (UINT32)i * 8);
        CHECK(model.fullSize(range) == 8);
        const std::string info = str(model.info(range));
        CHECK(info.find(ranges[i].info) != std::string::npos);
        CHECK(info.find(ranges[i].check) != std::string::npos);
        CHECK((info.find("Signature ") != std::string::npos) == (i >= 2));
    }
}

// Checks what the two signatures of a version 2 table cover of the table itself. They leave out the reserved field
// in front of the version
static void checkTableSignatures(const TreeModel & model, const UModelIndex & table, const UINT8 startResult,
                                 const UINT8 headerResult)
{
    const std::vector<INTEGRITY_RECORD> found = integrityOf(model, table, IntegrityMechanisms::HpTableSignature);
    REQUIRE(found.size() == 2);
    const UINT32 base = model.base(table);
    CHECK(found[0].offset == base + 4);
    CHECK(found[0].size == 0x234);
    CHECK(found[0].result == startResult);
    CHECK(found[1].offset == base + 0x238);
    CHECK(found[1].size == 0x140);
    CHECK(found[1].result == headerResult);
    CHECK(found[0].group != found[1].group);
    CHECK(model.coverage(table) == ItemCoverage::Partial);
    CHECK(model.coverageResult(table) == std::max(startResult, headerResult));
}

TEST_CASE("HP's signed range table is an item, and its signatures are checked over every range they cover")
{
    const struct {
        size_t changed; // Offset of a changed byte, or 0
        bool table;
        bool first;
        bool second;
    } cases[] = {
        { 0, true, true, true },        { 0x3010, true, false, true },  { 0x10, true, true, false },
        { 0x4010, true, false, false }, { 0x4A10, true, false, false }, { 0x2241, false, true, true },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string bytes = hpRangeImage(hpControllerFirmware(), hpRangeTableV2());
        if (cases[i].changed != 0)
            bytes[cases[i].changed] ^= 1;
        const UByteArray image = toBytes(bytes);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(image) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::HpRangeTable);
        REQUIRE(item.isValid());
        CHECK(model.name(item) == UString("HP signed range table"));
        CHECK(model.base(item) == 0x2000);
        CHECK(model.headerSize(item) == 0x10);
        CHECK(model.bodySize(item) == 0x20);
        CHECK(model.fullSize(item) == 0x678);
        const std::string info = str(model.info(item));
        if (cases[i].table) {
            CHECK(model.text(item) == UString("S95 01.25.00"));
            CHECK(info.find("Version: 2\nPlatform: S95\nBIOS version: 01.25.00\nDate: 12.10.2026\n")
                  != std::string::npos);
        }
        const std::string others = "Signature covers: address FFFF4000h, size 800h\n"
                                   "Signature covers: address FFFF4A00h, size 100h\n"
                                   "Signature covers: address FFFF4800h, size 100h\n"
                                   "Signature covers: address FFFF4900h, size 100h\n";
        const char* firstResult = cases[i].first ? "valid" : "invalid";
        const char* secondResult = cases[i].second ? "valid" : "invalid";
        const std::string checks[] = {
            "Signature covers: address FFFF3000h, size 1000h\n" + others + "Signature 1: " + firstResult,
            "Signature covers: address FFFF0000h, size 1000h\n" + others + "Signature 2: " + secondResult,
        };
        if (cases[i].changed != 0x2241 && cases[i].changed != 0x10)
            checkHpRangeItems(model, item, checks[0], checks[1]);
        else if (cases[i].changed == 0x2241)
            checkHpRangeItems(model, item, "Signature 1: not verified, the table's signature is invalid",
                              "Signature 2: not verified, the table's signature is invalid");
        const std::vector<Message> messages = parser.getMessages();
        for (size_t j = 0; j < messages.size(); j++) {
            for (int k = 1; k <= 2; k++) {
                if (str(messages[j].text).find("Signature " + std::to_string(k) + " of") != std::string::npos)
                    CHECK((model.type(messages[j].index) == Types::HpRangeTableEntry
                           && messages[j].index.row() == 1 + k));
            }
        }
        const char* tableSignatureInfo = cases[i].table ? "Table signature: valid" : "Table signature: invalid";
        CHECK(info.find(tableSignatureInfo) != std::string::npos);
        CHECK(hasMessage(parser, "HP signed range table has an invalid signature of its own") != cases[i].table);
        const UINT8 headerResult = cases[i].table ? IntegrityResults::Valid : IntegrityResults::Invalid;
        checkTableSignatures(model, item, IntegrityResults::Valid, headerResult);
        // Without a right signature of the table's own, nothing proves the key or the ranges
        CHECK((info.find("Signature 1: valid") != std::string::npos) == (cases[i].table && cases[i].first));
        CHECK((info.find("Signature 2: valid") != std::string::npos) == (cases[i].table && cases[i].second));
        CHECK(hasMessage(parser, "Signature 1 of the HP signed range table is invalid") != cases[i].first);
        CHECK(hasMessage(parser, "Signature 2 of the HP signed range table is invalid") != cases[i].second);
        if (cases[i].table) {
            const std::vector<INTEGRITY_RECORD> integrity =
                integrityOf(model, item, IntegrityMechanisms::HpRanges);
            REQUIRE(integrity.size() == 10);
            const UINT32 offsets[] = { 0x3000, 0x4000, 0x4A00, 0x4800, 0x4900 };
            for (size_t j = 0; j < integrity.size(); j++) {
                CHECK(integrity[j].mechanism == IntegrityMechanisms::HpRanges);
                CHECK(integrity[j].group == integrity[j / 5 * 5].group);
                const UINT32 rangeOffset = j == 5 ? 0 : offsets[j % 5];
                CHECK(integrity[j].offset == rangeOffset);
                const bool valid = j < 5 ? cases[i].first : cases[i].second;
                const UINT8 rangeResult = valid ? IntegrityResults::Valid : IntegrityResults::Invalid;
                CHECK(integrity[j].result == rangeResult);
            }
            CHECK(str(parser.getSecurityInfo())
                      .find("Public key: in the controller firmware at base 1000h\nSignature 1 covers:\n"
                            "Address: FFFF3000h Size: 1000h\nAddress: FFFF4000h Size: 800h\n"
                            "Address: FFFF4A00h Size: 100h\nAddress: FFFF4800h Size: 100h\n"
                            "Address: FFFF4900h Size: 100h\nSignature 2 covers:\nAddress: FFFF0000h Size: 1000h\n")
                  != std::string::npos);
        }
        CHECK(ParserInvariants(&model).verify(image).empty());
    }
}

TEST_CASE("HP's signed range table of version 1 finds its key in SMSC controller firmware")
{
    // The second signature covers one more range, which no field of the table tells
    const std::string table = hpRangeTable(
        1, { { 0x3000, 0x800 }, { 0, 0x800 }, { 0x3000, 0x1000 }, { 0, 0x1000 } },
        { { 0x38, { 0x4000, 0x800 } }, { 0x48, { 0x4800, 0x100 } }, { 0x50, { 0x4900, 0x100 } } },
        { hpRangesV1Signature1, hpRangesV1Signature2, hpRangesV1TableSignature, hpRangesV1HeaderSignature });
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes = hpRangeImage(smscControllerFirmware(), table);
        if (i == 1)
            bytes[0x4910] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::HpRangeTable);
        REQUIRE(item.isValid());
        const std::string info = str(model.info(item));
        CHECK(info.find("Version: 1\n") != std::string::npos);
        CHECK(info.find("Signature 1: valid") != std::string::npos);
        const char* secondSignatureInfo = i == 0 ? "Signature 2: valid" : "Signature 2: invalid";
        CHECK(info.find(secondSignatureInfo) != std::string::npos);
        CHECK(hasMessage(parser, "Signature 2 of the HP signed range table is invalid") == (i == 1));
    }
}

TEST_CASE("HP's signed range table is not verified without a key, and only its ranges in the image are")
{
    const std::string whole = hpRangeImage(hpControllerFirmware(), hpRangeTableV2());
    SUBCASE("No controller firmware, so no key")
    {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(hpRangeImage(std::string(), hpRangeTableV2()))) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::HpRangeTable);
        REQUIRE(item.isValid());
        CHECK(str(model.info(item)).find("Signature: not verified, the image doesn't hold the key")
              != std::string::npos);
        checkHpRangeItems(model, item, "Signature 1: not verified, the image doesn't hold the key",
                          "Signature 2: not verified, the image doesn't hold the key");
        CHECK_FALSE(hasMessage(parser, "HP signed range table"));
        CHECK(integrityOf(model, item, IntegrityMechanisms::HpRanges).empty());
        checkTableSignatures(model, item, IntegrityResults::NotVerified, IntegrityResults::NotVerified);
    }
    SUBCASE("No controller firmware, but the last block of one of the tables is the key")
    {
        std::string bytes = hpRangeImage(std::string(), hpRangeTableV2());
        const std::string modulus = bytesOfHex(manifestKeyModulus);
        bytes.replace(0x6578, modulus.size(), std::string(modulus.rbegin(), modulus.rend()));
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        checkHpRangeItems(model, firstItem(model, Types::HpRangeTable), "Signature 1: valid",
                          "Signature 2: valid");
        CHECK(messageCount(parser, "HP signed range table") == 0);
        CHECK(str(parser.getSecurityInfo())
                  .find("HP signed range table found at base 2000h\nS95 01.25.00\n"
                        "Public key: in the HP signed range table at base 6000h\n")
              != std::string::npos);
    }
    SUBCASE("Data behind the flash image shifts the addresses, but the table stands 1000h before its range")
    {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(whole + std::string(0x1000, '\xFF'))) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::HpRangeTable)));
        CHECK(info.find("Signature 1: valid") != std::string::npos);
        CHECK(info.find("Signature 2: valid") != std::string::npos);
        // They are shown as the table gives them
        std::string security = str(parser.getSecurityInfo());
        security = security.substr(0, security.find("HP signed range table found at base 6000h"));
        CHECK(security.find("Signature 1 covers:\nAddress: FFFF3000h Size: 1000h\nAddress: FFFF4000h Size: 800h\n")
              != std::string::npos);
        CHECK(security.find("Signature 2 covers:\nAddress: FFFF0000h Size: 1000h\nAddress: FFFF4000h Size: 800h\n")
              != std::string::npos);
    }
    SUBCASE("The second range lies in front of the image")
    {
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(whole.substr(0x1000))) == U_SUCCESS);
        const std::string info = str(model.info(firstItem(model, Types::HpRangeTable)));
        CHECK(info.find("Signature 1: valid") != std::string::npos);
        CHECK(info.find("Signature 2: not verified, a range lies outside of the image") != std::string::npos);
        CHECK_FALSE(hasMessage(parser, "Signature 2 of the HP signed range table is invalid"));
    }
}

TEST_CASE("A signed range without the table in front of it isn't in the image, but one right behind its table is")
{
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        std::string bytes = hpRangeImage(hpControllerFirmware(), hpRangeTableV2(), false);
        const int changedOffset = i == 0 ? 0x10 : 0x3010;
        bytes[changedOffset] ^= 1;
        // A table with other ranges is no second copy
        const std::string other = hpRangeTable(2, { { 0x7000, 0x800 }, { 0, 0 }, { 0x7000, 0x1000 }, { 0, 0 } },
                                               { { 0x49, { 0xF000, 0x1000 } } }, { NULL, NULL, NULL, NULL });
        bytes.replace(0x6000, other.size(), other);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::HpRangeTable);
        const std::string info = str(model.info(item));
        const char* firstSignatureInfo = i == 0 ? "Signature 1: valid" : "Signature 1: invalid";
        CHECK(info.find(firstSignatureInfo) != std::string::npos);
        const char* secondSignatureInfo;
        if (i == 0)
            secondSignatureInfo = "Signature 2: not verified, the image doesn't hold this copy";
        else
            secondSignatureInfo = "Signature 2: valid";
        CHECK(info.find(secondSignatureInfo) != std::string::npos);
        CHECK(hasMessage(parser, "of the HP signed range table is invalid") == (i == 1));
        const size_t ranges = i == 0 ? 5 : 10;
        CHECK(integrityOf(model, item, IntegrityMechanisms::HpRanges).size() == ranges);
    }
}

TEST_CASE("A signed range with another table inside covers two volumes, and a mismatch there gives no message")
{
    const std::string table = hpRangeTable(
        2, { { 0x3000, 0x1800 }, { 0, 0 }, { 0x3000, 0x1800 }, { 0, 0 } }, { { 0x49, { 0xF000, 0x1000 } } },
        { hpRangesSplitSignature1, NULL, hpRangesSplitTableSignature, hpRangesSplitHeaderSignature });
    std::string first(0x1000, '\x11');
    std::string other(0x800, '\x66');
    put(first, 0x20, first.size(), 8);
    first.replace(0x28, 4, "_FVH");
    put(other, 0x20, other.size(), 8);
    other.replace(0x28, 4, "_FVH");
    std::string bytes = hpRangeImage(hpControllerFirmware(), table);
    bytes.replace(0x3000, first.size(), first);
    bytes.replace(0x4000, 0x1000, std::string(0x1000, '\xFF'));
    bytes.replace(0x4000, table.size(), table);
    bytes.replace(0x7000, other.size(), other);
    for (int i = 0; i < 2; i++) {
        CAPTURE(i);
        if (i == 1)
            bytes[0x7100] ^= 1;
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(bytes)) == U_SUCCESS);
        const UModelIndex item = firstItem(model, Types::HpRangeTable);
        const std::string info = str(model.info(item));
        std::string expected = "Signature 1: valid";
        if (i != 0)
            expected = "Signature 1: invalid\n  another table lies inside the signed range";
        CHECK(info.find(expected) != std::string::npos);
        // Two of its ranges aren't used, and the signature covers less than the range it is for
        CHECK(str(model.name(model.index(1, 0, item))) == "Unused flash range");
        CHECK(str(model.info(model.index(1, 0, item))).find("Range address: FFFFFFFFh\nRange size: 0h (0)")
              != std::string::npos);
        CHECK(str(model.info(model.index(2, 0, item))).find("Range address: FFFF3000h\nRange size: 1800h (6144)\n")
              != std::string::npos);
        const char* coveredRanges;
        if (i == 0)
            coveredRanges = "Signature covers: address FFFF3000h, size 1000h\n"
                            "Signature covers: address FFFF7000h, size 800h\n";
        else
            coveredRanges = "Signature covers: address FFFF3000h, size 1800h\n";
        CHECK(str(model.info(model.index(2, 0, item))).find(coveredRanges) != std::string::npos);
        CHECK(str(model.name(model.index(3, 0, item))) == "Unused flash range");
        CHECK(info.find("Signature 2") == std::string::npos);
        CHECK_FALSE(hasMessage(parser, "of the HP signed range table is invalid"));
    }
}

TEST_CASE("HP's signed range table in the free space of a volume is an item of the volume")
{
    std::string volume = ffsVolume(std::vector<std::string>(), 0x2000);
    volume.replace(0x1000, 0x678, hpRangeTableV2());
    const UByteArray image = toBytes(volume);
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    const UModelIndex table = firstItem(model, Types::HpRangeTable);
    REQUIRE(table.isValid());
    CHECK(model.name(table) == UString("HP signed range table"));
    CHECK(model.type(table.parent()) == Types::Volume);
    CHECK_FALSE(hasMessage(parser, "Non-UEFI data found in volume free space"));
    CHECK(ParserInvariants(&model).verify(image).empty());
}

TEST_CASE("Data that only starts like HP's signed range table stays padding")
{
    const struct {
        size_t offset;
        UINT32 value;
    } changes[] = {
        { 0x4, 0 }, { 0x4, 4 }, { 0x4, 3 }, { 0x8, 1 }, { 0xC, 0x180 }, { 0x230, 0x144 }, { 0x234, 0 }
    };
    for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++) {
        CAPTURE(i);
        std::string table = hpRangeTableV2();
        put(table, changes[i].offset, changes[i].value, 4);
        TreeModel model;
        FfsParser parser(&model);
        REQUIRE(parser.parse(toBytes(hpRangeImage(hpControllerFirmware(), table))) == U_SUCCESS);
        CHECK_FALSE(firstItem(model, Types::HpRangeTable).isValid());
    }
}

TEST_CASE("The ranges of HP's signed range table aren't hashed when there is too much of them")
{
    TreeModel model;
    ParserContext context(&model);
    context.openedImage = toBytes(hpRangeImage(smscControllerFirmware(), hpRangeTableV2()));
    const UModelIndex image = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("Image"), UString(),
                                            UString(), UByteArray(), context.openedImage, UByteArray());
    parseRawArea(context, image);
    context.hashingBudget = 0x100;
    verifyHpRangeTables(context);
    const std::string info = str(model.info(firstItem(model, Types::HpRangeTable)));
    CHECK(info.find("Table signature: valid") != std::string::npos);
    CHECK(info.find("Signature 1: not verified, there is too much to hash") != std::string::npos);
}

TEST_SUITE_END();

}
