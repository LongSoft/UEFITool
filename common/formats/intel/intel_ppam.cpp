/* intel_ppam.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Intel's PPAM, a monitor in SMM that reports which resources SMM code can reach, and its manifest.
 */

#include "intel_ppam.h"

#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../ffs.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../uefi/uefi_pkcs7.h"

const UByteArray INTEL_PPAM_MODULE_FILE_GUID("\x07\x41\x3D\x94\x78\x5D\x33\x42\xA3\x82\x62\x60\x06\x2C\x55\x4C",
                                             16);
const UByteArray INTEL_PPAM_MANIFEST_FILE_GUID("\xE0\xAE\x8F\x6C\x21\x65\x7A\x47\x83\xBF\x0D\x65\x98\xDD\x28\xA2",
                                               16);
const UByteArray INTEL_PPAM_VENDOR_GUID("\x7D\xA5\xAE\x5A\x7E\x1C\xEE\x48\x8E\xDB\x5D\x28\x31\xF7\x8C\xEE", 16);

// The bytes of the section behind the module or the manifest
static void addRest(TreeModel* model, const UINT32 offset, const UByteArray & rest, const UModelIndex & section)
{
    if (!rest.isEmpty())
        addPadding(model, offset, rest, section);
}

static UString vendorText(const EFI_GUID & vendor)
{
    const UByteArray bytes(reinterpret_cast<const char*>(&vendor), sizeof(vendor));
    if (bytes == INTEL_PPAM_VENDOR_GUID)
        return UString("Intel");
    return guidToUString(vendor, false);
}

// The size of the module is in its software header, and it fits into the section
static bool readModule(const ByteReader & reader, INTEL_PPAM_HARDWARE_HEADER & hardware,
                       INTEL_PPAM_SOFTWARE_HEADER & software)
{
    if (!reader.read(0, hardware) || !reader.read(INTEL_PPAM_SOFTWARE_HEADER_OFFSET, software))
        return false;
    const UINT32 size = software.StaticImageSize;
    return size >= INTEL_PPAM_HEADER_SIZE && reader.fits(0, size);
}

static UString moduleInfo(const INTEL_PPAM_HARDWARE_HEADER & hardware, const INTEL_PPAM_SOFTWARE_HEADER & software)
{
    ItemInfo info;
    info.text("Spec version", usprintf("%u.%u", software.SpecVersionMajor, software.SpecVersionMinor));
    const bool hasVendor = software.SpecVersionMajor == INTEL_PPAM_SPEC_VERSION_MAJOR
        && software.SpecVersionMinor == INTEL_PPAM_SPEC_VERSION_MINOR;
    if (hasVendor) {
        info.hex("Version", software.Version, 8);
        info.text("Vendor", vendorText(software.Vendor));
    }
    info.text("Identifier", guidToUString(software.Identifier, false));
    info.size("Static image size", software.StaticImageSize);
    info.size("Memory per processor", software.PerProcessorMemorySize);
    info.size("Additional memory", software.AdditionalMemorySize);
    info.hex("Entry point offset", hardware.EipOffset);
    return info.lines();
}

USTATUS parseIntelPpamModule(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    INTEL_PPAM_HARDWARE_HEADER hardware;
    INTEL_PPAM_SOFTWARE_HEADER software;
    if (!readModule(ByteReader(data), hardware, software))
        return U_INVALID_STORE;

    const UINT32 size = software.StaticImageSize;
    const UINT32 offset = model->headerSize(index);
    const UModelIndex module = model->addItem(offset, Types::PpamModule, 0, UString("PPAM module"), UString(),
                                              moduleInfo(hardware, software), data.left(INTEL_PPAM_HEADER_SIZE),
                                              data.mid(INTEL_PPAM_HEADER_SIZE, size - INTEL_PPAM_HEADER_SIZE),
                                              UByteArray(), Movable, index);
    context.verifyLater(ItemLists::PpamModules, module);
    addRest(model, offset + size, data.mid(size), index);
    return U_SUCCESS;
}

// The fields and hashes of a manifest, and how much of the section the manifest takes
struct PpamManifest {
    PpamManifest() : subtype(0), headerSize(0), size(0) { }

    UINT8 subtype;
    UINT32 headerSize;
    UINT32 size;
    INTEL_PPAM_MANIFEST_HEADER header;
    INTEL_PPAM_MANIFEST_HASHES hashes;
};

static bool readFields(const UByteArray & bytes, PpamManifest & manifest)
{
    const ByteReader reader(bytes);
    if (!reader.read(0, manifest.header) || !reader.read(sizeof(manifest.header), manifest.hashes))
        return false;
    return memcmp(manifest.header.Name, INTEL_PPAM_MANIFEST_NAME, sizeof(manifest.header.Name)) == 0;
}

// A manifest stands on its own, or a signature that holds it follows the header of a signed one
static bool readManifest(const UByteArray & data, PpamManifest & manifest)
{
    if (readFields(data, manifest)) {
        manifest.subtype = Subtypes::UnsignedPpamManifest;
        manifest.headerSize = sizeof(manifest.header);
        manifest.size = sizeof(manifest.header) + sizeof(manifest.hashes);
        return true;
    }
    INTEL_PPAM_SIGNED_MANIFEST_HEADER header;
    if (!ByteReader(data).read(0, header)
        || header.Version != INTEL_PPAM_SIGNED_MANIFEST_VERSION
        || header.SignatureOffset != sizeof(header)
        || (UINT64)header.SignatureOffset + header.SignatureSize > (UINT64)data.size())
        return false;
    manifest.subtype = Subtypes::SignedPpamManifest;
    manifest.headerSize = sizeof(header);
    manifest.size = header.SignatureOffset + header.SignatureSize;
    return readFields(pkcs7Content(data.mid(header.SignatureOffset, header.SignatureSize)), manifest);
}

static UString manifestInfo(const INTEL_PPAM_MANIFEST_HEADER & header)
{
    ItemInfo info;
    info.number("Manifest version", header.Version);
    info.text("Vendor", vendorText(header.Vendor));
    info.number("PPAM ID", header.Id);
    info.hex("PPAM version", header.PpamVersion, 8);
    info.hex("SVN", header.Svn, 8);
    const std::vector<const char*> flags = { "preproduction", "debug" };
    info.bits("Flags", header.Flags, flags, 4);
    return info.lines();
}

USTATUS parseIntelPpamManifest(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    const UByteArray data = model->body(index);
    PpamManifest manifest;
    if (!readManifest(data, manifest))
        return U_INVALID_STORE;

    const UINT32 offset = model->headerSize(index);
    const UModelIndex item = model->addItem(
        offset, Types::PpamManifest, manifest.subtype, UString("PPAM manifest"), UString(),
        manifestInfo(manifest.header), data.left(manifest.headerSize),
        data.mid(manifest.headerSize, manifest.size - manifest.headerSize), UByteArray(), Movable, index);
    context.verifyLater(ItemLists::PpamManifests, item);
    addRest(model, offset + manifest.size, data.mid(manifest.size), index);
    return U_SUCCESS;
}

// The bytes of the manifest itself: those of the item, or those its signature holds
static UByteArray manifestBytes(const TreeModel* model, const UModelIndex & item)
{
    if (model->subtype(item) == Subtypes::SignedPpamManifest)
        return pkcs7Content(model->body(item));
    return model->header(item) + model->body(item);
}

static void verifySignature(ParserContext & context, const UModelIndex & item, ItemInfo & info)
{
    const Pkcs7Signature result = verifyPkcs7SignatureOfContent(context.model->body(item));
    if (!result.signer.isEmpty())
        info.text("Signer", result.signer);
    if (result.signer.contains(UString(INTEL_PPAM_DEBUG_SIGNER_WORD)))
        context.msgWarning(PpamMessages::DebugSigned, UString("PPAM manifest is signed with a debug key"), item);
    if (result.notVerified) {
        info.notVerified("Signature", result.notVerified);
        return;
    }
    info.result("Signature", result.result == IntegrityResults::Valid);
    if (result.result == IntegrityResults::Invalid)
        context.msgError(PpamMessages::SignatureInvalid, UString("PPAM manifest signature is invalid"), item);
}

// The hashes are of the module in the manifest's volume, when it holds one only
static const char* findModule(ParserContext & context, const UModelIndex & manifest, UModelIndex & module)
{
    TreeModel* model = context.model;
    const UModelIndex volume = model->findParentOfType(manifest, Types::Volume);
    const std::vector<UModelIndex> & modules = context.itemsToVerify[ItemLists::PpamModules];
    size_t found = 0;
    for (size_t i = 0; i < modules.size(); i++) {
        if (model->findParentOfType(modules[i], Types::Volume) != volume)
            continue;
        module = modules[i];
        found++;
    }
    if (found == 0)
        return "its volume has no module";
    if (found > 1)
        return "its volume has several modules";
    return NULL;
}

// A hash that is zero isn't set. Says whether a set one is invalid
static bool hashInvalid(const char* label, const UINT8* stored, const size_t size, const UByteArray & module,
                        ItemInfo & info)
{
    const std::string storedHash(reinterpret_cast<const char*>(stored), size);
    if (storedHash == std::string(size, '\0'))
        return false;
    UINT8 computed[SHA384_HASH_SIZE];
    if (size == SHA384_HASH_SIZE)
        sha384(module.constData(), (unsigned long)module.size(), computed);
    else
        sha256(module.constData(), (unsigned long)module.size(), computed);
    const std::string computedHash(reinterpret_cast<const char*>(computed), size);
    info.hash(label, storedHash, computedHash);
    return storedHash != computedHash;
}

static void verifyModuleHashes(ParserContext & context, const UModelIndex & item,
                               const INTEL_PPAM_MANIFEST_HASHES & hashes, ItemInfo & info)
{
    TreeModel* model = context.model;
    UModelIndex module;
    const char* reason = findModule(context, item, module);
    if (reason == NULL && !context.takeHashingBudget(model->header(module).size() + model->body(module).size()))
        reason = "there is too much to hash";
    if (reason != NULL) {
        info.notVerified("Module hash", reason);
        return;
    }

    const UByteArray bytes = model->header(module) + model->body(module);
    const bool sha256Invalid = hashInvalid("Module SHA-256", hashes.Sha256, sizeof(hashes.Sha256), bytes, info);
    const bool sha384Invalid = hashInvalid("Module SHA-384", hashes.Sha384, sizeof(hashes.Sha384), bytes, info);
    // A warning only: vendors ship a newer module with the manifest of an older one
    if (sha256Invalid || sha384Invalid)
        context.msgWarning(PpamMessages::ModuleHashInvalid,
                           UString("PPAM module has an invalid hash in its manifest"), item);
}

static UString hashLines(const INTEL_PPAM_MANIFEST_HASHES & hashes)
{
    UString lines;
    const std::string sha256(reinterpret_cast<const char*>(hashes.Sha256), sizeof(hashes.Sha256));
    const std::string sha384(reinterpret_cast<const char*>(hashes.Sha384), sizeof(hashes.Sha384));
    if (sha256 != std::string(sha256.size(), '\0'))
        lines += UString("SHA-256: ") + hexBytes(sha256) + UString("\n");
    if (sha384 != std::string(sha384.size(), '\0'))
        lines += UString("SHA-384: ") + hexBytes(sha384) + UString("\n");
    return lines;
}

static void verifyManifest(ParserContext & context, const UModelIndex & item)
{
    TreeModel* model = context.model;
    PpamManifest manifest;
    if (!readFields(manifestBytes(model, item), manifest))
        return;
    ItemInfo results;
    if (model->subtype(item) == Subtypes::SignedPpamManifest)
        verifySignature(context, item, results);
    verifyModuleHashes(context, item, manifest.hashes, results);
    model->addInfoLine(item, results.lines());

    context.securityInfo += usprintf("Intel PPAM manifest found at base %Xh\n", model->base(item));
    context.securityInfo += manifestInfo(manifest.header) + UString("\n");
    context.securityInfo += hashLines(manifest.hashes) + results.toString() + UString("\n");
}

void verifyIntelPpamManifests(ParserContext & context)
{
    const std::vector<UModelIndex> & manifests = context.itemsToVerify[ItemLists::PpamManifests];
    for (size_t i = 0; i < manifests.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifyManifest(context, manifests[i]);
}
