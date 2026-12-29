/* intel_cse_extension.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the extensions of CSE manifests and module metadata, which the parser of CPD partitions calls.
 */

#include "intel_cse_extension.h"

#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"

// An empty name means the type is unknown
UString cpdExtensionTypeToUstring(const UINT32 type, const bool inMetadata)
{
    if (type == CPD_EXT_TYPE_IV_METADATA) {
        return inMetadata ? UString("IV Metadata") : UString("Key Revocation");
    }
    if (type == CPD_EXT_TYPE_IPL_METADATA) {
        return inMetadata ? UString("IPL Metadata") : UString("Sub-binary Info");
    }
    switch (type) {
        case CPD_EXT_TYPE_SYSTEM_INFO:             return UString("System Info");
        case CPD_EXT_TYPE_INIT_SCRIPT:             return UString("Init Script");
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS:     return UString("Feature Permissions");
        case CPD_EXT_TYPE_PARTITION_INFO:          return UString("Partition Info");
        case CPD_EXT_TYPE_SHARED_LIB_ATTRIBUTES:   return UString("Shared Lib Attributes");
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES:      return UString("Process Attributes");
        case CPD_EXT_TYPE_THREAD_ATTRIBUTES:       return UString("Thread Attributes");
        case CPD_EXT_TYPE_DEVICE_TYPE:             return UString("Device Type");
        case CPD_EXT_TYPE_MMIO_RANGE:              return UString("MMIO Range");
        case CPD_EXT_TYPE_SPEC_FILE_PRODUCER:      return UString("Spec File Producer");
        case CPD_EXT_TYPE_MODULE_ATTRIBUTES:       return UString("Module Attributes");
        case CPD_EXT_TYPE_LOCKED_RANGES:           return UString("Locked Ranges");
        case CPD_EXT_TYPE_CLIENT_SYSTEM_INFO:      return UString("Client System Info");
        case CPD_EXT_TYPE_USER_INFO:               return UString("User Info");
        case CPD_EXT_TYPE_KEY_MANIFEST:            return UString("Key Manifest");
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO:     return UString("Signed Package Info");
        case CPD_EXT_TYPE_ANTI_CLONING_SKU_ID:     return UString("Anti-cloning SKU ID");
        case CPD_EXT_TYPE_CAVS:                    return UString("cAVS");
        case CPD_EXT_TYPE_IMR_INFO:                return UString("IMR Info");
        case CPD_EXT_TYPE_RCIP_INFO:               return UString("RCIP Info");
        case CPD_EXT_TYPE_BOOT_POLICY:             return UString("Boot Policy");
        case CPD_EXT_TYPE_SECURE_TOKEN:            return UString("Secure Token");
        case CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST: return UString("IFWI Partition Manifest");
        case CPD_EXT_TYPE_FD_HASH:                 return UString("FD Hash");
        case CPD_EXT_TYPE_IOM_METADATA:            return UString("IOM Metadata");
        case CPD_EXT_TYPE_MGP_METADATA:            return UString("MGP Metadata");
        case CPD_EXT_TYPE_TBT_METADATA:            return UString("TBT Metadata");
        case CPD_EXT_TYPE_RID_METADATA:            return UString("RID Metadata");
        case CPD_EXT_TYPE_GMF_CERTIFICATE:         return UString("Golden Measurement File Certificate");
        case CPD_EXT_TYPE_GMF_BODY:                return UString("Golden Measurement File Body");
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT:        return UString("Extended Key Manifest");
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT: return UString("Extended Signed Package Info");
        case CPD_EXT_TYPE_PID_BINDING:             return UString("PID Binding");
        case CPD_EXT_TYPE_TARGET_PLATFORM_LIST:    return UString("Target Platform List");
        case CPD_EXT_TYPE_PARTITION_ENCRYPTION:    return UString("Partition Encryption Info");
        case CPD_EXT_TYPE_ENCRYPTION_KEYS_LIST:    return UString("Encryption Keys List");
        case CPD_EXT_TYPE_PORT_ID_LIST:            return UString("Port ID List");
        case CPD_EXT_TYPE_SPS_PLATFORM_ID:         return UString("SPS Platform ID");
        case CPD_EXT_TYPE_SE_SVN:                  return UString("SE SVN");
    }
    return UString();
}

// Key manifests and signed package infos share a 128-bit usage bitmap, one bit per kind of manifest. Adds the
// bitmap, the first byte first, and the names of the bits that are set
static void cpdUsagesInfo(ItemInfo & info, const UINT8* bitmap)
{
    static const struct {
        UINT8 bit;
        const char* name;
    } usages[] = {
        { 0, "CSE BUP" },
        { 1, "CSE main" },
        { 2, "PMC" },
        { 3, "CSE RBE" },
        { 4, "IA microcode" },
        { 5, "ROT key manifest" },
        { 6, "TCSS IOM" },
        { 7, "TCSS MG" },
        { 8, "TCSS TBT" },
        { 9, "WCOD" },
        { 10, "LOCL" },
        { 11, "Intel UTOK" },
        { 13, "SPHY" },
        { 14, "ICC" },
        { 15, "IDLM" },
        { 16, "ISI" },
        { 17, "SAMF" },
        { 18, "PPHY" },
        { 19, "GBST" },
        { 32, "OEM boot policy" },
        { 33, "OEM iUnit bootloader" },
        { 34, "OEM iUnit main" },
        { 35, "OEM cAVS image 0" },
        { 36, "OEM cAVS image 1" },
        { 37, "OEM IFWI" },
        { 38, "OEM OS bootloader" },
        { 39, "OEM OS kernel" },
        { 40, "OEM SMIP" },
        { 41, "OEM ISH" },
        { 42, "OEM ISH 2" },
        { 43, "OEM debug" },
        { 44, "OEM lifecycle" },
        { 45, "OEM key manifest" },
        { 47, "OEM attestation key" },
        { 49, "OEM cosign RBE" },
        { 50, "OEM cosign IDLM" },
        { 51, "OEM cosign BUP" },
        { 52, "OEM cosign PMC" },
        { 53, "OEM DnX IFWI" },
        { 54, "OEM Boot Guard key manifest" },
        { 55, "OEM FIT patch" },
        { 56, "OEM ACM" },
        { 57, "OEM FDV" },
        { 58, "OEM ISI" },
        { 96, "HBMI" },
        { 97, "OMSM" },
        { 98, "GTGP" },
        { 99, "MDFI" },
        { 100, "PCOD" },
        { 101, "PHYP" },
        { 102, "Type-C controller" },
        { 103, "option ROM" },
    };
    UString bytes;
    for (size_t i = 0; i < CPD_EXT_USAGE_BITMAP_SIZE; i++)
        bytes += usprintf("%02X", bitmap[i]);
    info.text("Usage bitmap", bytes);
    std::vector<UString> names;
    for (size_t i = 0; i < sizeof(usages) / sizeof(usages[0]); i++) {
        if (bitmap[usages[i].bit / 8] & (1U << (usages[i].bit % 8)))
            names.push_back(UString(usages[i].name));
    }
    if (!names.empty())
        info.names("Usages", names);
}

// The CSE stores the hashes it computes over data byte-reversed, and key and boot hashes as they are
static UString cpdHashToUstring(const UByteArray & data, const UINT32 offset, const UINT32 size,
                                const bool reversed)
{
    UByteArray hash = data.mid(offset, size);
    if (reversed) {
        std::reverse(hash.begin(), hash.end());
    }
    return UString(hash.toHex().constData());
}

// The default configuration hash is 32 or 48 bytes, and entries are 12 bytes: the two sizes of the fixed part
// leave different remainders of the size of an entry
UINT32 cpdSystemInfoHashSize(const UINT32 length)
{
    const UINT32 entrySize = (UINT32)sizeof(CPD_EXT_SYSTEM_INFO_ENTRY);
    if (length % entrySize == (CpdExtSystemInfoSizeWithoutHash + SHA384_HASH_SIZE) % entrySize)
        return SHA384_HASH_SIZE;
    return SHA256_HASH_SIZE;
}

static UString cpdNameToUstring(const UINT8* name, const size_t size)
{
    return uFromLatin1(reinterpret_cast<const char*>(name), size);
}

// The parameters of IPL metadata, separated by spaces
static UString cpdIplParameters(const CPD_EXT_IPL_METADATA & metadata)
{
    UString text;
    for (size_t i = 0; i < sizeof(metadata.Parameters) / sizeof(metadata.Parameters[0]); i++) {
        if (i > 0)
            text += UString(" ");
        text += usprintf("%08Xh", metadata.Parameters[i]);
    }
    return text;
}

static const char* cpdFirmwareSkuName(const UINT32 sku)
{
    switch (sku) {
        case CPD_EXT_FW_SKU_CORPORATE: return "corporate";
        case CPD_EXT_FW_SKU_CONSUMER:  return "consumer";
        case CPD_EXT_FW_SKU_SLIM:      return "slim";
        case CPD_EXT_FW_SKU_CHROME:    return "Chrome";
    }
    return NULL;
}

static const char* cpdKeyManifestTypeName(const UINT32 type)
{
    switch (type) {
        case CPD_EXT_KEY_MANIFEST_TYPE_CSE_ROT: return "CSE ROT";
        case CPD_EXT_KEY_MANIFEST_TYPE_OEM:     return "OEM";
        case CPD_EXT_KEY_MANIFEST_TYPE_OSSE:    return "OSSE";
    }
    return NULL;
}

static const char* cpdModuleTypeName(const UINT32 type)
{
    switch (type) {
        case CPD_EXT_MODULE_TYPE_PROCESS:        return "process";
        case CPD_EXT_MODULE_TYPE_SHARED_LIBRARY: return "shared library";
        case CPD_EXT_MODULE_TYPE_DATA:           return "data";
    }
    return NULL;
}

// Adds the info of an extension's own fields. Sets headerSize to the size of its fixed part when entries follow
// it, and leaves it zero otherwise. Warning gets a message to show
static void cpdExtensionInfo(const UINT32 type, const bool inMetadata, const UByteArray & extension,
                             ItemInfo & info, UINT32 & headerSize, UString & warning)
{
    static const std::vector<const char*> processFlags = { "fault tolerant",        "permanent",
                                                           "single instance",       "trusted send/receive sender",
                                                           "trusted notify sender", "public send/receive receiver",
                                                           "public notify receiver" };
    static const std::vector<const char*> skuCapabilities = { "full manageability",
                                                              "standard manageability",
                                                              "AMT",
                                                              NULL,
                                                              "Intel Touch",
                                                              NULL,
                                                              "Soft Creek",
                                                              "Outside In",
                                                              "H",
                                                              "LP",
                                                              "ISH",
                                                              NULL,
                                                              "PAVP",
                                                              "reduced crypto",
                                                              "RCA",
                                                              "PRTCM",
                                                              "HAP platform",
                                                              "IPv6",
                                                              "KVM",
                                                              NULL,
                                                              "DAL",
                                                              "TLS",
                                                              "CILA",
                                                              "WLAN",
                                                              "wireless display",
                                                              NULL,
                                                              "NAP",
                                                              "alarm clock",
                                                              "Secure Boot",
                                                              "PTT",
                                                              "DNS proxy" };
    const ByteReader reader(extension);
    const UINT32 length = (UINT32)extension.size();
    headerSize = 0;
    switch (type) {
        case CPD_EXT_TYPE_SYSTEM_INFO: {
            const UINT32 hashSize = cpdSystemInfoHashSize(length);
            UINT32 umaSize = 0;
            UINT32 chipsetVersion = 0;
            UINT32 pageableUmaSize = 0;
            if (length < CpdExtSystemInfoSizeWithoutHash + hashSize
                || !reader.read(CpdExtSystemInfoUmaSizeOffset, umaSize)
                || !reader.read(CpdExtSystemInfoChipsetVersionOffset, chipsetVersion)
                || !reader.read(CpdExtSystemInfoHashOffset + hashSize, pageableUmaSize))
                break;
            info.size("UMA size", umaSize);
            info.hex("Chipset version", chipsetVersion);
            info.text("Image default files hash",
                      cpdHashToUstring(extension, CpdExtSystemInfoHashOffset, hashSize, true));
            info.size("Pageable UMA size", pageableUmaSize);
            headerSize = CpdExtSystemInfoSizeWithoutHash + hashSize;
            break;
        }
        case CPD_EXT_TYPE_INIT_SCRIPT: {
            CPD_EXT_INIT_SCRIPT header;
            if (!reader.read(0, header))
                break;
            info.number("Entries", header.EntryCount);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS: {
            CPD_EXT_FEATURE_PERMISSIONS header;
            if (!reader.read(0, header))
                break;
            info.number("Entries", header.EntryCount);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_PARTITION_INFO: {
            CPD_EXT_PARTITION_INFO header;
            if (!reader.read(0, header))
                break;
            info.text("Partition name", cpdNameToUstring(header.PartitionName, sizeof(header.PartitionName)));
            info.hex("Partition length", header.PartitionLength);
            info.text("Partition hash",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_INFO, PartitionHash),
                                       sizeof(header.PartitionHash), true));
            info.hex("Version control number", header.Vcn);
            info.hex("Partition version major", header.PartitionVersionMajor);
            info.hex("Partition version minor", header.PartitionVersionMinor);
            info.hex("Data format version", header.DataFormatVersion);
            info.hex("Instance ID", header.InstanceId);
            info.hex("Flags", header.Flags, 8);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_SHARED_LIB_ATTRIBUTES: {
            CPD_EXT_SHARED_LIB_ATTRIBUTES attributes;
            if (!reader.read(0, attributes))
                break;
            info.size("Context size", attributes.ContextSize);
            info.size("Total allocated virtual space", attributes.TotalAllocVirtualSpace);
            info.hex("Code base address", attributes.CodeBaseAddress);
            info.size("TLS size", attributes.TlsSize);
            break;
        }
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES: {
            CPD_EXT_PROCESS_ATTRIBUTES attributes;
            if (!reader.read(0, attributes))
                break;
            info.bits("Flags", attributes.Flags, processFlags, 8);
            info.hex("Main thread ID", attributes.MainThreadId);
            info.hex("Code base address", attributes.CodeBaseAddress);
            info.size("Uncompressed code size", attributes.UncompressedCodeSize);
            info.size("CM0 heap size", attributes.Cm0HeapSize);
            info.size("BSS size", attributes.BssSize);
            info.size("Default heap size", attributes.DefaultHeapSize);
            info.hex("Main thread entry", attributes.MainThreadEntry);
            // The highest of the three words first
            info.text("Allowed system calls",
                      usprintf("%08X%08X%08Xh", attributes.AllowedSysCalls[2], attributes.AllowedSysCalls[1],
                               attributes.AllowedSysCalls[0]));
            info.hex("User ID", attributes.UserId);
            // Group IDs follow
            headerSize = sizeof(attributes);
            break;
        }
        case CPD_EXT_TYPE_THREAD_ATTRIBUTES:
        case CPD_EXT_TYPE_DEVICE_TYPE:
        case CPD_EXT_TYPE_MMIO_RANGE:
        case CPD_EXT_TYPE_LOCKED_RANGES:
        case CPD_EXT_TYPE_USER_INFO:
        case CPD_EXT_TYPE_TARGET_PLATFORM_LIST:
            // Nothing but entries after the type and length
            if (length >= sizeof(CPD_EXTENTION_HEADER)) {
                headerSize = sizeof(CPD_EXTENTION_HEADER);
            }
            break;
        case CPD_EXT_TYPE_SPEC_FILE_PRODUCER: {
            CPD_EXT_SPEC_FILE_PRODUCER header;
            if (!reader.read(0, header))
                break;
            info.hex("Major number", header.MajorNumber);
            info.hex("Flags", header.Flags, 4);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_MODULE_ATTRIBUTES: {
            CPD_EXT_MODULE_ATTRIBUTES attributes;
            if (!reader.read(0, attributes))
                break;
            info.hex("Compression type", attributes.CompressionType);
            info.hex("Encryption", attributes.Encryption);
            info.size("Uncompressed size", attributes.UncompressedSize);
            info.size("Compressed size", attributes.CompressedSize);
            info.hex("Global module ID", attributes.GlobalModuleId);
            info.text("Image hash",
                      cpdHashToUstring(extension, CpdExtModuleImageHashOffset,
                                       length - CpdExtModuleImageHashOffset, true));
            break;
        }
        case CPD_EXT_TYPE_CLIENT_SYSTEM_INFO: {
            CPD_EXT_CLIENT_SYSTEM_INFO sysInfo;
            if (!reader.read(0, sysInfo))
                break;
            const UINT32 sku = (sysInfo.FwSkuAttributes >> CPD_EXT_FW_SKU_SHIFT) & CPD_EXT_FW_SKU_MASK;
            const char* skuName = cpdFirmwareSkuName(sku);
            info.bits("FW SKU capabilities", sysInfo.FwSkuCapabilities, skuCapabilities, 8);
            info.hex("FW SKU attributes", sysInfo.FwSkuAttributes, 8);
            if (skuName == NULL)
                info.number("Firmware SKU", sku);
            else
                info.text("Firmware SKU", usprintf("%u (%s)", sku, skuName));
            info.number("Silicon class",
                        (sysInfo.FwSkuAttributes >> CPD_EXT_SILICON_CLASS_SHIFT) & CPD_EXT_SILICON_CLASS_MASK);
            break;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST: {
            CPD_EXT_KEY_MANIFEST header;
            if (!reader.read(0, header))
                break;
            const char* typeName = cpdKeyManifestTypeName(header.KeyManifestType);
            if (typeName == NULL)
                info.number("Key manifest type", header.KeyManifestType);
            else
                info.text("Key manifest type", usprintf("%u (%s)", header.KeyManifestType, typeName));
            info.number("Security version number", header.KeyManifestSvn);
            info.hex("OEM ID", header.OemId);
            info.hex("Key manifest ID", header.KeyManifestId);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO: {
            CPD_EXT_SIGNED_PACKAGE_INFO header;
            if (!reader.read(0, header))
                break;
            info.text("Package name", cpdNameToUstring(header.PackageName, sizeof(header.PackageName)));
            info.hex("Version control number", header.Vcn);
            info.hex("Security version number", header.Svn);
            cpdUsagesInfo(info, header.UsageBitmap);
            info.hex("Firmware type", header.FwType);
            info.hex("Firmware subtype", header.FwSubType);
            info.hex("NVM compatibility", header.NvmCompatibility & CPD_EXT_NVM_COMPATIBILITY_MASK);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_ANTI_CLONING_SKU_ID: {
            CPD_EXT_ANTI_CLONING_SKU_ID header;
            if (!reader.read(0, header))
                break;
            info.hex("SKU ID type", header.SkuType);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_IMR_INFO: {
            CPD_EXT_IMR_INFO header;
            if (!reader.read(0, header))
                break;
            info.number("Entries", header.EntryCount);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_BOOT_POLICY: {
            CPD_EXT_BOOT_POLICY policy;
            if (!reader.read(0, policy))
                break;
            info.text("NEM data size", usprintf("%Xh pages", policy.NemDataPages));
            info.hex("IBBL hash algorithm", policy.IbblHashAlgorithm);
            info.text("IBBL hash",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_BOOT_POLICY, IbblHash), sizeof(policy.IbblHash),
                                       false));
            info.hex("IBB hash algorithm", policy.IbbHashAlgorithm);
            info.text("IBB hash",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_BOOT_POLICY, IbbHash), sizeof(policy.IbbHash),
                                       false));
            info.hex("OBB hash algorithm", policy.ObbHashAlgorithm);
            info.text("OBB hash",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_BOOT_POLICY, ObbHash), sizeof(policy.ObbHash),
                                       false));
            info.hex("IBB flags", policy.IbbFlags, 8);
            info.hex("IBB MCHBAR", policy.IbbMchBar);
            info.hex("IBB VTDBAR", policy.IbbVtdBar);
            info.hex("PMRL base", policy.PmrlBase);
            info.hex("PMRL limit", policy.PmrlLimit);
            info.hex("PMRH base", policy.PmrhBase);
            info.hex("PMRH limit", policy.PmrhLimit);
            info.hex("IBB entry point", policy.IbbEntryPoint);
            info.number("IBB segments", policy.IbbSegmentCount);
            info.hex("Vendor attributes size", policy.VendorAttributesSize);
            break;
        }
        case CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST: {
            CPD_EXT_IFWI_PARTITION_MANIFEST attrHeader;
            if (!reader.read(0, attrHeader))
                break;
            UINT32 hashSize = attrHeader.HashSize;
            if (hashSize > sizeof(attrHeader.CompletePartitionHash)) {
                warning = usprintf("IFWI Partition Manifest hash size is %u, maximum allowed is %u, truncated",
                                   (UINT32)attrHeader.HashSize, (UINT32)sizeof(attrHeader.CompletePartitionHash));
                hashSize = sizeof(attrHeader.CompletePartitionHash);
            }
            info.text("Partition name",
                      cpdNameToUstring(attrHeader.PartitionName, sizeof(attrHeader.PartitionName)));
            info.hex("Partition length", attrHeader.CompletePartitionLength);
            info.hex("Partition version major", attrHeader.PartitionVersionMajor);
            info.hex("Partition version minor", attrHeader.PartitionVersionMinor);
            info.hex("Data format version", attrHeader.DataFormatVersion);
            info.hex("Instance ID", attrHeader.InstanceId);
            info.hex("Hash algorithm", attrHeader.HashAlgorithm);
            info.hex("Hash size", attrHeader.HashSize);
            info.hex("Action on update", attrHeader.ActionOnUpdate);
            info.yesNo("Support multiple instances", attrHeader.SupportMultipleInstances);
            info.yesNo("Support API version based update", attrHeader.SupportApiVersionBasedUpdate);
            info.yesNo("Obey full update rules", attrHeader.ObeyFullUpdateRules);
            info.yesNo("IFR enable only", attrHeader.IfrEnableOnly);
            info.yesNo("Allow cross point update", attrHeader.AllowCrossPointUpdate);
            info.yesNo("Allow cross hotfix update", attrHeader.AllowCrossHotfixUpdate);
            info.yesNo("Partial update only", attrHeader.PartialUpdateOnly);
            info.yesNo("Not measured", attrHeader.NotMeasured);
            // The private flags follow the hash
            const UINT32 hashOffset = offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionHash);
            UINT32 privateFlags = 0;
            if (reader.read(hashOffset + hashSize, privateFlags)) {
                info.yesNo("Ignore FWU disable policy",
                           (privateFlags & CPD_EXT_IFWI_PARTITION_FLAG_PRIVATE_IGNORE_FWU_DISABLE_POLICY) != 0);
            }
            // This hash is stored reversed
            info.text("Partition hash", cpdHashToUstring(extension, hashOffset, hashSize, true));
            break;
        }
        case CPD_EXT_TYPE_IOM_METADATA:
        case CPD_EXT_TYPE_MGP_METADATA:
        case CPD_EXT_TYPE_TBT_METADATA:
            if (length >= sizeof(CPD_EXT_TCSS_METADATA)) {
                headerSize = sizeof(CPD_EXT_TCSS_METADATA);
            }
            break;
        case CPD_EXT_TYPE_IV_METADATA: {
            // A key revocation extension in a manifest holds a whole manifest
            CPD_EXT_IV_METADATA metadata;
            if (!inMetadata || !reader.read(0, metadata))
                break;
            info.text("IV",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_IV_METADATA, Iv), sizeof(metadata.Iv), false));
            info.text("Image hash",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_IV_METADATA, ImageHash),
                                       sizeof(metadata.ImageHash), false));
            break;
        }
        case CPD_EXT_TYPE_IPL_METADATA: {
            // Sub-binary info in a manifest
            CPD_EXT_IPL_METADATA metadata;
            CPD_EXT_SUB_BINARY_INFO header;
            if (inMetadata && reader.read(0, metadata)) {
                info.text("Parameters", cpdIplParameters(metadata));
            }
            else if (!inMetadata && reader.read(0, header)) {
                info.number("Entries", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_RID_METADATA: {
            CPD_EXT_RID_METADATA metadata;
            if (!reader.read(0, metadata))
                break;
            std::vector<UString> rids;
            for (UINT32 i = 0; i < sizeof(metadata.Rids) / sizeof(metadata.Rids[0]); i++)
                rids.push_back(usprintf("%04Xh", metadata.Rids[i]));
            info.numbers("RIDs", rids);
            break;
        }
        case CPD_EXT_TYPE_GMF_CERTIFICATE: {
            CPD_EXT_GMF_CERTIFICATE header;
            if (!reader.read(0, header))
                break;
            info.size("Certificate size", header.CertificateSize);
            break;
        }
        case CPD_EXT_TYPE_PORT_ID_LIST: {
            CPD_EXT_PORT_ID_LIST header;
            if (!reader.read(0, header))
                break;
            info.number("Entries", header.EntryCount);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT: {
            CPD_EXT_KEY_MANIFEST_V2 header;
            if (!reader.read(0, header))
                break;
            info.number("Key manifest type", header.KeyManifestType);
            info.hex("OEM ID", header.OemId);
            info.hex("Key manifest ID", header.KeyManifestId);
            info.number("Keys", header.KeyCount);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT: {
            CPD_EXT_SIGNED_PACKAGE_INFO_V2 header;
            if (!reader.read(0, header))
                break;
            info.text("Package name", cpdNameToUstring(header.PackageName, sizeof(header.PackageName)));
            info.hex("Version control number", header.Vcn);
            info.hex("Security version number", header.Svn);
            info.hex("Usage", header.Usage);
            info.hex("Firmware type", header.FwType);
            info.hex("Firmware subtype", header.FwSubType);
            info.number("Modules", header.ModuleCount);
            headerSize = sizeof(header);
            break;
        }
        case CPD_EXT_TYPE_PARTITION_ENCRYPTION: {
            CPD_EXT_PARTITION_ENCRYPTION_INFO encryption;
            if (!reader.read(0, encryption))
                break;
            info.text("Test vector",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, TestVector),
                                       sizeof(encryption.TestVector), false));
            info.text("Test vector IV",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, TestVectorIv),
                                       sizeof(encryption.TestVectorIv), false));
            info.number("Wrap key SVN", encryption.WrapKeySvn);
            info.text("Wrapped CEK IV",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, WrappedCekIv),
                                       sizeof(encryption.WrappedCekIv), false));
            info.text("Wrapped CEK",
                      cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, WrappedCek),
                                       sizeof(encryption.WrappedCek), false));
            break;
        }
        case CPD_EXT_TYPE_SPS_PLATFORM_ID: {
            CPD_EXT_SPS_PLATFORM_ID platform;
            if (!reader.read(0, platform))
                break;
            info.text("Firmware type", cpdNameToUstring(platform.FwType, sizeof(platform.FwType)));
            info.text("Platform", cpdNameToUstring(platform.Platform, sizeof(platform.Platform)));
            break;
        }
    }
}

// Returns the size of the entry at offset in the entries of an extension, 0 when none fits, and adds its name and
// info
static UINT32 cpdExtensionEntry(const UINT32 type, const bool inMetadata, const UByteArray & header,
                                const UByteArray & entries, const UINT32 offset, const UINT32 number,
                                UString & name, ItemInfo & info)
{
    static const std::vector<const char*> bootTypeFlags = {
        "normal", "HAP", "HMRFPO", "temporary disable", "recovery", "safe mode", "FW update"
    };
    static const std::vector<const char*> initFlowFlags = {
        "IBL", "removable", "init immediately", "restart policy", "CM0 with UMA", "CM0 without UMA", "CM3"
    };
    const ByteReader reader(entries);
    const UINT32 entriesSize = (UINT32)entries.size();
    switch (type) {
        case CPD_EXT_TYPE_SYSTEM_INFO: {
            CPD_EXT_SYSTEM_INFO_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info.hex("Version major", entry.VersionMajor);
            info.hex("Version minor", entry.VersionMinor);
            info.hex("User ID", entry.UserId);
            info.hex("Key usage", entry.KeyUsage);
            info.hex("Flags", entry.Flags, 2);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_INIT_SCRIPT: {
            // Entries are 24 or 28 bytes, so the count gives their size
            CPD_EXT_INIT_SCRIPT script;
            CPD_EXT_INIT_SCRIPT_ENTRY entry;
            if (!ByteReader(header).read(0, script)
                || script.EntryCount == 0
                || entriesSize % script.EntryCount != 0
                || !reader.read(offset, entry)) {
                return 0;
            }
            const UINT32 entrySize = entriesSize / script.EntryCount;
            if (entrySize != sizeof(entry) && entrySize != sizeof(entry) + sizeof(UINT32)) {
                return 0;
            }
            name = cpdNameToUstring(entry.ModuleName, sizeof(entry.ModuleName));
            info.text("Partition name", cpdNameToUstring(entry.PartitionName, sizeof(entry.PartitionName)));
            info.bits("Init flow flags", entry.InitFlowFlags, initFlowFlags, 8);
            info.bits("Boot type flags", entry.BootTypeFlags, bootTypeFlags, 8);
            return entrySize;
        }
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS: {
            CPD_EXT_FEATURE_PERMISSIONS_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Feature %u", number);
            info.hex("User ID", entry.UserId);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_PARTITION_INFO: {
            CPD_EXT_PARTITION_INFO_MODULE entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            const char* typeName = cpdModuleTypeName(entry.Type);
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            if (typeName == NULL)
                info.hex("Type", entry.Type);
            else
                info.named("Type", entry.Type, UString(typeName));
            info.hex("Compression type", entry.Compression);
            info.size("Metadata size", entry.MetadataSize);
            info.text("Metadata hash",
                      cpdHashToUstring(entries,
                                       offset + (UINT32)offsetof(CPD_EXT_PARTITION_INFO_MODULE, MetadataHash),
                                       sizeof(entry.MetadataHash), true));
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES: {
            UINT16 groupId = 0;
            if (!reader.read(offset, groupId)) {
                return 0;
            }
            name = usprintf("Group %Xh", groupId);
            info.hex("Group ID", groupId);
            return sizeof(groupId);
        }
        case CPD_EXT_TYPE_THREAD_ATTRIBUTES: {
            CPD_EXT_THREAD_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Thread %u", number);
            info.size("Stack size", entry.StackSize);
            info.hex("Flags", entry.Flags, 8);
            info.hex("Scheduling policy", entry.SchedulingPolicy, 8);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_DEVICE_TYPE: {
            CPD_EXT_DEVICE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Device %Xh", entry.DeviceId);
            info.hex("Device ID", entry.DeviceId, 8);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_MMIO_RANGE: {
            CPD_EXT_MMIO_RANGE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("MMIO range %u", number);
            info.hex("Base address", entry.BaseAddress);
            info.hex("Size limit", entry.SizeLimit);
            info.hex("Flags", entry.Flags, 8);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_SPEC_FILE_PRODUCER: {
            CPD_EXT_SPEC_FILE_PRODUCER_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info.hex("Access mode", entry.AccessMode, 4);
            info.hex("User ID", entry.UserId);
            info.hex("Group ID", entry.GroupId);
            info.hex("Minor number", entry.MinorNumber);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_LOCKED_RANGES: {
            CPD_EXT_LOCKED_RANGE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Range %u", number);
            info.hex("Base", entry.RangeBase);
            info.size("Size", entry.RangeSize);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_USER_INFO: {
            // Most firmware adds a working directory to each entry; take that form when the length allows it
            const UINT32 longEntrySize = (UINT32)sizeof(CPD_EXT_USER_INFO_ENTRY) + CpdExtUserInfoWorkingDirSize;
            const UINT32 entrySize =
                (entriesSize % longEntrySize == 0) ? longEntrySize : (UINT32)sizeof(CPD_EXT_USER_INFO_ENTRY);
            CPD_EXT_USER_INFO_ENTRY entry;
            if (!reader.fits(offset, entrySize) || !reader.read(offset, entry)) {
                return 0;
            }
            info.hex("User ID", entry.UserId);
            info.size("NV storage quota", entry.NvStorageQuota);
            info.size("RAM storage quota", entry.RamStorageQuota);
            info.size("WOP quota", entry.WopQuota);
            name = usprintf("User %Xh", entry.UserId);
            if (entrySize != longEntrySize)
                return entrySize;
            const UByteArray dir = entries.mid(offset + (UINT32)sizeof(entry), CpdExtUserInfoWorkingDirSize);
            const UString workingDir = uFromLatin1(dir.constData(), (size_t)dir.size());
            info.text("Working directory", workingDir);
            if (!workingDir.isEmpty())
                name = workingDir;
            return entrySize;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST: {
            CPD_EXT_KEY_MANIFEST_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Key %u", number);
            cpdUsagesInfo(info, entry.UsageBitmap);
            info.hex("Policy", entry.Policy, 2);
            info.hex("Hash algorithm", entry.HashAlgorithm);
            info.hex("Hash size", entry.HashSize);
            info.text("Hash", cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), entry.HashSize, false));
            return (UINT32)sizeof(entry) + entry.HashSize;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO:
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT: {
            CPD_EXT_SIGNED_PACKAGE_INFO_MODULE entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            // Extended entries always end in a SHA-384 hash and leave its size zero
            const UINT32 hashSize =
                (type == CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT) ? SHA384_HASH_SIZE : (UINT16)entry.HashSize;
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info.hex("Type", entry.Type);
            info.hex("Hash algorithm", entry.HashAlgorithm);
            info.size("Hash size", entry.HashSize);
            info.size("Metadata size", entry.MetadataSize);
            // This hash is stored reversed
            info.text("Metadata hash",
                      cpdHashToUstring(entries, offset + CpdExtSignedPkgMetadataHashOffset, hashSize, true));
            return (UINT32)CpdExtSignedPkgMetadataHashOffset + hashSize;
        }
        case CPD_EXT_TYPE_ANTI_CLONING_SKU_ID: {
            // A 32- or 48-byte hash makes an entry 68 or 84 bytes long
            const UINT32 shortEntrySize = (UINT32)sizeof(CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY)
                + SHA256_HASH_SIZE
                + CpdExtAntiCloningSkuIdEntryTailSize;
            const UINT32 hashSize = (entriesSize % shortEntrySize == 0) ? SHA256_HASH_SIZE : SHA384_HASH_SIZE;
            CPD_EXT_ANTI_CLONING_SKU_ID_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Chunk %u", entry.Chunk);
            info.size("Size", entry.Size);
            info.text("Date", bcdDateText(entry.Year, entry.Month, entry.Day));
            info.text("Hash", cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), hashSize, false));
            return (UINT32)sizeof(entry) + hashSize + CpdExtAntiCloningSkuIdEntryTailSize;
        }
        case CPD_EXT_TYPE_IMR_INFO:     name = usprintf("Range %u", number); return CpdExtImrInfoEntrySize;
        case CPD_EXT_TYPE_IOM_METADATA:
        case CPD_EXT_TYPE_MGP_METADATA:
        case CPD_EXT_TYPE_TBT_METADATA: {
            CPD_EXT_TCSS_HASH_ENTRY entry;
            if (!reader.read(offset, entry) || entry.HashSize > SHA384_HASH_SIZE) {
                return 0;
            }
            name = usprintf("Hash %u", number);
            info.hex("Hash type", entry.HashType);
            info.hex("Hash algorithm", entry.HashAlgorithm);
            info.hex("Hash size", entry.HashSize);
            info.text("Hash", cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), entry.HashSize, false));
            return (UINT32)sizeof(entry) + entry.HashSize;
        }
        case CPD_EXT_TYPE_SUB_BINARY_INFO: {
            CPD_EXT_SUB_BINARY_INFO_ENTRY entry;
            if (inMetadata || !reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info.text("Version",
                      usprintf("%u.%u.%u.%u", entry.VersionMajor, entry.VersionMinor, entry.VersionHotfix,
                               entry.VersionBuild));
            info.hex("Metadata", entry.Metadata, 8);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT: {
            CPD_EXT_KEY_MANIFEST_V2_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Key %u", number);
            info.hex("Usage", entry.Usage);
            info.hex("Key type", entry.KeyType);
            info.hex("Flags", entry.Flags, 2);
            info.hex("Hash algorithm", entry.HashAlgorithm);
            info.number("Minimal SVN", entry.MinimalSvn);
            info.text("Hash",
                      cpdHashToUstring(entries, offset + (UINT32)offsetof(CPD_EXT_KEY_MANIFEST_V2_ENTRY, Hash),
                                       sizeof(entry.Hash), false));
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_PORT_ID_LIST: {
            CPD_EXT_PORT_ID_LIST_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            const UINT32 portId = entry.PortId;
            name = usprintf("Port %04Xh", portId);
            info.hex("Value", entry.Value, 8);
            if (portId == CpdExtPortIdCsme)
                info.named("Port ID", portId, UString("CSME"), 4);
            else
                info.hex("Port ID", portId, 4);
            info.yesNo("Unknown flag", entry.Flag != 0);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_TARGET_PLATFORM_LIST: {
            UINT64 hardwareId = 0;
            if (!reader.read(offset, hardwareId)) {
                return 0;
            }
            name = usprintf("Platform %u", number);
            info.text("Hardware ID", cpdHashToUstring(entries, offset, sizeof(hardwareId), false));
            return sizeof(hardwareId);
        }
    }
    return 0;
}

// The instance ID of a code partition is in one of two extensions of its manifest
static bool cpdInstanceId(const UINT32 type, const UByteArray & extension, UINT32 & instanceId)
{
    const ByteReader reader(extension);
    CPD_EXT_PARTITION_INFO partitionInfo;
    CPD_EXT_IFWI_PARTITION_MANIFEST partitionManifest;
    if (type == CPD_EXT_TYPE_PARTITION_INFO && reader.read(0, partitionInfo))
        instanceId = partitionInfo.InstanceId;
    else if (type == CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST && reader.read(0, partitionManifest))
        instanceId = partitionManifest.InstanceId;
    else
        return false;
    return true;
}

static USTATUS parseCpdExtensionEntries(ParserContext & context, const UModelIndex & index, const UINT32 type,
                                        const bool inMetadata)
{
    TreeModel* model = context.model;
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }

    UByteArray header = model->header(index);
    UByteArray body = model->body(index);
    // Child offsets are relative to the start of this item, so they include its header
    const UINT32 headerSize = (UINT32)header.size();
    const UINT32 bodySize = (UINT32)body.size();
    UINT32 offset = 0;
    for (UINT32 number = 0; offset < bodySize && number < MAX_CPD_EXTENSION_ENTRIES; number++) {
        UString name;
        ItemInfo info;
        const UINT32 entrySize = cpdExtensionEntry(type, inMetadata, header, body, offset, number, name, info);
        if (entrySize == 0 || entrySize > bodySize - offset) {
            break;
        }
        model->addItem(headerSize + offset, Types::CpdExtensionEntry, 0, name, UString(), info.lines(),
                       UByteArray(), body.mid(offset, entrySize), UByteArray(), index);
        offset += entrySize;
    }

    // Check if we parsed everything, add the rest at the end as padding
    if (offset < bodySize) {
        UByteArray padding = body.mid(offset, bodySize - offset);

        // Add tree item
        addPadding(model, headerSize + offset, padding, index);
    }

    return U_SUCCESS;
}

USTATUS parseCpdExtensionsArea(ParserContext & context, const UModelIndex & index, const UINT32 localOffset)
{
    TreeModel* model = context.model;
    if (!index.isValid()) {
        return U_INVALID_PARAMETER;
    }

    // Two types mean one thing in a metadata partition and another in a manifest
    const bool inMetadata = model->subtype(index) == Subtypes::MetadataCpdPartition;
    // A table can have several partitions of these names, such as a LOCL for each language, and from ME 11 on only
    // the instance ID in the manifest tells them apart
    const UModelIndex partition = index.parent();
    const UString partitionName = model->name(partition);
    const bool sharedName = partitionName == UString("LOCL")
        || partitionName == UString("WCOD")
        || partitionName == UString("PCOD")
        || partitionName == UString("DCOD");
    bool needsInstance = !inMetadata && sharedName;
    UByteArray body = model->body(index);
    const ByteReader reader(body);
    UINT32 offset = 0;
    UINT32 bodySize = (UINT32)body.size();
    CPD_EXTENTION_HEADER extHeader;
    while (reader.read(offset, extHeader) && !context.hasMaxItems(index)) {
        if (extHeader.Length < sizeof(extHeader) || bodySize - offset < extHeader.Length)
            break;
        UByteArray extension = body.mid(offset, extHeader.Length);
        UString name = cpdExtensionTypeToUstring(extHeader.Type, inMetadata);
        const bool known = !name.isEmpty();
        if (!known) {
            name = usprintf("Unknown %08Xh", extHeader.Type);
        }

        // The fixed part of an extension with entries is its item's header, and the entries its children
        UINT32 headerSize = 0;
        UString warning;
        ItemInfo info;
        info.hex("Type", extHeader.Type);
        cpdExtensionInfo(extHeader.Type, inMetadata, extension, info, headerSize, warning);
        UModelIndex extIndex =
            model->addItem(offset + localOffset, Types::CpdExtension, 0, name, UString(), info.lines(),
                           extension.left(headerSize), extension.mid(headerSize), UByteArray(), index);
        if (headerSize > 0) {
            parseCpdExtensionEntries(context, extIndex, extHeader.Type, inMetadata);
        }
        if (extHeader.Type == CPD_EXT_TYPE_BOOT_POLICY)
            context.verifyLater(ItemLists::CseBootPolicies, extIndex);
        UINT32 instanceId = 0;
        if (needsInstance && cpdInstanceId(extHeader.Type, extension, instanceId)) {
            model->setText(partition, usprintf("Instance %Xh", instanceId));
            model->addInfoLine(partition, usprintf("Instance ID: %Xh", instanceId));
            needsInstance = false;
        }
        if (!warning.isEmpty()) {
            context.msgWarning(CpdMessages::ExtensionHashTooBig, warning, extIndex);
        }
        if (!known) {
            context.msgWarning(CpdMessages::ExtensionTypeUnknown,
                               usprintf("CPD extension of unknown type %Xh found", extHeader.Type), extIndex);
        }

        offset += extHeader.Length;
    }

    // Check if we parsed everything, add the rest at the end as padding
    if (offset < bodySize) {
        UByteArray padding = body.mid(offset, bodySize - offset);

        // Add tree item
        addPadding(model, offset + localOffset, padding, index);
    }

    return U_SUCCESS;
}
