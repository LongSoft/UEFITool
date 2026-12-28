/* unverifieditems_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the info says of items that aren't verified, as there are too many of them.
 */

#include <string>
#include <vector>

#include "../../common/formats/amd/amd_psp_signature.h"
#include "../../common/formats/ami/ami_hashed_rom_layout.h"
#include "../../common/formats/controllers/ene_firmware.h"
#include "../../common/formats/controllers/microchip_manifest.h"
#include "../../common/formats/coreboot/coreboot_vboot.h"
#include "../../common/formats/dell/dell_hash_table.h"
#include "../../common/formats/dell/dell_sist_block.h"
#include "../../common/formats/dell/dell_volume_hash_table.h"
#include "../../common/formats/hp/hp_boot_block.h"
#include "../../common/formats/hp/hp_boot_copy.h"
#include "../../common/formats/hp/hp_copy_table.h"
#include "../../common/formats/hp/hp_hash_table.h"
#include "../../common/formats/hp/hp_hash_table_signature.h"
#include "../../common/formats/hp/hp_range_table.h"
#include "../../common/formats/hp/hp_signature_page.h"
#include "../../common/formats/hp/hp_volume_blocks.h"
#include "../../common/formats/hp/hp_volume_signature.h"
#include "../../common/formats/insyde/insyde_sbb_digest.h"
#include "../../common/formats/insyde/insyde_stored_file.h"
#include "../../common/formats/intel/intel_cse_extension.h"
#include "../../common/formats/intel/intel_cpd_hashes.h"
#include "../../common/formats/intel/intel_fsp.h"
#include "../../common/formats/intel/intel_pfr.h"
#include "../../common/formats/intel/intel_ppam.h"
#include "../../common/formats/lenovo/lenovo_obb_digest.h"
#include "../../common/formats/lenovo/lenovo_tcpa_block.h"
#include "../../common/formats/microsoft/microsoft_slic.h"
#include "../../common/formats/misc/fasr_manifest.h"
#include "../../common/iteminfo.h"
#include "../../common/parsercontext.h"
#include "../../common/records.h"
#include "image_helpers.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("unverifieditems");

typedef void (*VerifyFunction)(ParserContext & context);
typedef void (*VerifyBelowFunction)(ParserContext & context, const UModelIndex & root);

struct LimitedList {
    UINT8 list;
    size_t limit;
    VerifyFunction verify;
    VerifyBelowFunction verifyBelow; // For the ones that need the root
    const char* label;
    const char* reason;
    UINT8 mechanism; // 0 without a record
};

// clang-format off
static const LimitedList limitedLists[] = {
    { ItemLists::PspFiles, 2048, verifyPspSignatures, NULL,
      "Signature", "not verified, the image has too many PSP files", 0 },
    { ItemLists::AmiHashedRomLayouts, MAX_VERIFIED_ITEMS, verifyAmiHashedRomLayouts, NULL,
      "Hashes", "not verified, the image has too many AMI hashed ROM layouts",
      IntegrityMechanisms::AmiHashedRomLayout },
    { ItemLists::SignedEneFirmware, MAX_VERIFIED_ITEMS, verifyEneFirmware, NULL,
      "Signature", "not verified, the image has too many signed ENE firmware images",
      IntegrityMechanisms::ControllerSignature },
    { ItemLists::ControllerManifests, MAX_VERIFIED_CONTROLLER_MANIFESTS, NULL, verifyControllerManifests,
      "Flash ranges", "not verified, the image has too many OPFN manifests",
      IntegrityMechanisms::ControllerRanges },
    { ItemLists::VbootBlocks, MAX_VERIFIED_ITEMS, verifyVbootBlocks, NULL,
      "Signatures", "not verified, the image has too many verified boot blocks",
      IntegrityMechanisms::VbootSignature },
    { ItemLists::DellHashTables, MAX_VERIFIED_ITEMS, verifyDellHashTables, NULL,
      "Hashes", "not verified, the image has too many Dell hash tables", IntegrityMechanisms::DellRanges },
    { ItemLists::DellSistBlocks, MAX_VERIFIED_ITEMS, verifyDellSistBlocks, NULL,
      "Signature", "not verified, the image has too many Dell SIST blocks", IntegrityMechanisms::DellSignature },
    { ItemLists::DellVolumeHashTables, MAX_VERIFIED_ITEMS, verifyDellVolumeHashTables, NULL,
      "Hashes", "not verified, the image has too many Dell volume hash tables",
      IntegrityMechanisms::DellVolumeHash },
    { ItemLists::HpBootBlocks, MAX_VERIFIED_ITEMS, verifyHpBootBlocks, NULL,
      "Signature", "not verified, the image has too many HP boot blocks", IntegrityMechanisms::HpSignature },
    { ItemLists::HpBootCopySignatures, MAX_VERIFIED_ITEMS, NULL, verifyHpBootCopies,
      "Signature", "not verified, the image has too many signed copies of the boot block",
      IntegrityMechanisms::HpSignature },
    { ItemLists::HpCopyTables, MAX_VERIFIED_ITEMS, verifyHpCopies, NULL,
      "Copies", "not compared, the image has too many HP copy tables", 0 },
    { ItemLists::HpHashTables, MAX_VERIFIED_ITEMS, verifyHpHashTables, NULL,
      "Hashes", "not verified, the image has too many HP flash hash tables", IntegrityMechanisms::HpHashTable },
    { ItemLists::HpHashTableSignatures, MAX_VERIFIED_ITEMS, verifyHpHashTableSignatures, NULL,
      "Signatures", "not verified, the image has too many signed HP flash hash tables",
      IntegrityMechanisms::HpHashTableSignature },
    { ItemLists::HpRangeTables, MAX_VERIFIED_ITEMS, verifyHpRangeTables, NULL,
      "Signature", "not verified, the image has too many HP range tables", IntegrityMechanisms::HpTableSignature },
    { ItemLists::HpSignaturePages, MAX_VERIFIED_ITEMS, NULL, verifyHpSignaturePages,
      "Signature", "not verified, the image has too many HP $FVMNSIG pages", IntegrityMechanisms::HpSignature },
    { ItemLists::HpVolumeBlocks, MAX_VERIFIED_ITEMS, NULL, verifyHpVolumeBlocks,
      "Signature or checksum", "not verified, the image has too many HP volume blocks",
      IntegrityMechanisms::HpSignature },
    { ItemLists::HpVolumeSignatures, MAX_VERIFIED_ITEMS, NULL, verifyHpVolumeSignatures,
      "Signature", "not verified, the image has too many HP volume signatures", IntegrityMechanisms::HpSignature },
    { ItemLists::InsydeSbbDigests, MAX_VERIFIED_ITEMS, verifyInsydeSbbDigests, NULL,
      "Hash", "not verified, the image has too many digests of the boot block",
      IntegrityMechanisms::InsydeSbbDigest },
    { ItemLists::InsydeStoredHashes, MAX_VERIFIED_ITEMS, verifyInsydeStoredFiles, NULL,
      "Capsule hash", "not verified, the image has too many files with a hash",
      IntegrityMechanisms::InsydeCapsuleHash },
    { ItemLists::CseBootPolicies, MAX_VERIFIED_ITEMS, verifyCseBootPolicies, NULL,
      "Boot policy hashes", "not verified, the image has too many CSE boot policies",
      IntegrityMechanisms::CseBootPolicyHash },
    { ItemLists::IntelFspManifests, MAX_VERIFIED_ITEMS, verifyIntelFspManifests, NULL,
      "Signature", "not verified, the image has too many FSP manifests",
      IntegrityMechanisms::FspManifestSignature },
    { ItemLists::IntelPfrBlocks, MAX_VERIFIED_PFR_BLOCKS, verifyPfrBlocks, NULL,
      "Signature", "not verified, the image has too many Intel PFR blocks", IntegrityMechanisms::PfrSignature },
    { ItemLists::PpamManifests, MAX_VERIFIED_ITEMS, verifyIntelPpamManifests, NULL,
      "Signature and hash", "not verified, the image has too many PPAM manifests", 0 },
    { ItemLists::LenovoObbDigests, MAX_VERIFIED_ITEMS, verifyLenovoObbDigests, NULL,
      "Volume hash", "not verified, the image has too many Lenovo volume hashes",
      IntegrityMechanisms::LenovoObbDigest },
    { ItemLists::LenovoTcpaBlocks, MAX_VERIFIED_ITEMS, verifyLenovoTcpaBlocks, NULL,
      "Hash", "not verified, the image has too many Lenovo TCPA blocks", IntegrityMechanisms::LenovoTcpaBlock },
    { ItemLists::SlicMarkers, MAX_VERIFIED_ITEMS, verifySlicMarkers, NULL,
      "Signature", "not verified, the image has too many SLIC markers", IntegrityMechanisms::SlicSignature },
    { ItemLists::FasrManifests, MAX_VERIFIED_ITEMS, verifyFasrManifests, NULL,
      "Measured volumes", "not verified, the image has too many FASR manifests",
      IntegrityMechanisms::FasrVolumeHash },
};
// clang-format on

TEST_CASE("Items behind the ones that are verified say so, with a record of it")
{
    const UINT32 itemSize = 0x1000;
    for (size_t i = 0; i < sizeof(limitedLists) / sizeof(limitedLists[0]); i++) {
        const LimitedList & limited = limitedLists[i];
        CAPTURE(std::string(limited.reason));
        ItemInfo expected; // It breaks long lines
        expected.phrases(limited.label, UString(limited.reason));
        const UByteArray bytes((int)itemSize * (int)(limited.limit + 2), '\0');
        TreeModel model;
        ParserContext context(&model);
        context.reset(bytes);
        const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("Image"), UString(),
                                               UString(), UByteArray(), bytes, UByteArray());
        std::vector<UModelIndex> items;
        for (UINT32 j = 0; j < limited.limit + 2; j++) {
            items.push_back(model.addItem(j * itemSize, Types::Padding, Subtypes::ZeroPadding, UString("Item"),
                                          UString(), UString("Info\n"), bytes.left((int)itemSize / 2),
                                          bytes.left((int)itemSize / 2), UByteArray(), root));
            context.verifyLater(limited.list, items.back());
        }
        if (limited.verify)
            limited.verify(context);
        else
            limited.verifyBelow(context, root);
        for (size_t j = 0; j < items.size(); j++) {
            CAPTURE(j);
            const bool isBehind = j >= limited.limit;
            const std::string info = str(model.info(items[j]));
            CHECK((info.find("\n" + str(expected.lines())) != std::string::npos) == isBehind);
            if (!isBehind)
                continue;
            const std::vector<INTEGRITY_RECORD> records = integrityOf(model, items[j]);
            REQUIRE(records.size() == (size_t)(limited.mechanism != 0));
            if (records.empty())
                continue;
            CHECK(records[0].mechanism == limited.mechanism);
            CHECK(records[0].result == IntegrityResults::NotVerified);
            CHECK(records[0].size == 0);
        }
    }
}

// Adds items with nothing in them, and returns how many of the first ones don't end with this line
static size_t itemsInFront(ParserContext & context, const UINT8 list, const size_t count,
                           void (*verify)(ParserContext &), const char* label, const char* reason)
{
    ItemInfo expected;
    expected.notVerified(label, reason);
    TreeModel* model = context.model;
    std::vector<UModelIndex> items;
    for (size_t i = 0; i < count; i++) {
        items.push_back(model->addItem((UINT32)i, Types::CpdPartition, Subtypes::CodeCpdPartition, UString("Item"),
                                       UString(), UString("Info\n"), UByteArray(), UByteArray(1, 'x'),
                                       UByteArray(), model->index(0, 0)));
        context.verifyLater(list, items.back());
    }
    verify(context);
    size_t inFront = 0;
    for (size_t i = 0; i < count; i++) {
        const bool isBehind = str(model->info(items[i])).find("\n" + str(expected.lines())) != std::string::npos;
        if (!isBehind) {
            CHECK(inFront == i);
            inFront++;
        }
    }
    return inFront;
}

TEST_CASE("CSE modules behind the ones that are compared with a hash in a manifest say so")
{
    const UByteArray bytes(0x1000, '\0');
    CPD_EXT_BOOT_POLICY policy = { };
    policy.ExtensionType = CPD_EXT_TYPE_BOOT_POLICY;
    policy.ExtensionLength = sizeof(policy);
    policy.ObbHashAlgorithm = CPD_EXT_BOOT_POLICY_SHA256;
    std::string systemInfo(CpdExtSystemInfoHashOffset, '\0');
    put(systemInfo, 0, CPD_EXT_TYPE_SYSTEM_INFO, 4);
    systemInfo += std::string(CpdExtSystemInfoSizeWithoutHash + SHA256_HASH_SIZE - systemInfo.size(), 'h');
    const struct {
        UINT8 extensions;
        UByteArray extension;
        UINT8 modules;
        size_t limit;
        VerifyFunction verify;
        const char* label;
        const char* reason;
    } cases[] = {
        { ItemLists::CseBootPolicies, UByteArray(reinterpret_cast<const char*>(&policy), sizeof(policy)),
          ItemLists::CseObbModules, 4, verifyCseBootPolicies, "Boot policy hash",
          "the image has too many modules with later parts of the BIOS" },
        { ItemLists::CseDefaultFilesHashes, toBytes(systemInfo), ItemLists::CseDefaultFiles, MAX_VERIFIED_ITEMS,
          verifyCseDefaultFiles, "Default files hash", "the image has too many modules with default files" },
    };
    for (size_t i = 0; i < 2; i++) {
        CAPTURE(i);
        TreeModel model;
        ParserContext context(&model);
        context.reset(bytes);
        const UModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, UString("Image"), UString(),
                                               UString(), UByteArray(), bytes, UByteArray());
        const UModelIndex extension =
            model.addItem(0, Types::CpdExtension, 0, UString("Extension"), UString(), UString(), UByteArray(),
                          cases[i].extension, UByteArray(), root);
        context.verifyLater(cases[i].extensions, extension);
        CHECK(itemsInFront(context, cases[i].modules, cases[i].limit + 2, cases[i].verify, cases[i].label,
                           cases[i].reason)
              == cases[i].limit);
    }
}

TEST_SUITE_END();

}
