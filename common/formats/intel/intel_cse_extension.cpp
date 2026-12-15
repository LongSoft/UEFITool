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
#include "../../messagenumbers.h"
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
        case CPD_EXT_TYPE_SPS_PLATFORM_ID:         return UString("SPS Platform ID");
        case CPD_EXT_TYPE_SE_SVN:                  return UString("SE SVN");
    }
    return UString();
}

// A value with the names of its bits, the lowest one first, as lines that start with a line break
static UString cpdFlagsInfo(const char* label, const UINT32 value, const std::vector<const char*> & names)
{
    ItemInfo info;
    info.bits(label, value, names, sizeof(value) * 2);
    return info.below();
}

// Key manifests and signed package infos share a 128-bit usage bitmap, one bit per kind of manifest
static UString cpdUsagesInfo(const UINT8* bitmap)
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
    std::vector<UString> names;
    for (size_t i = 0; i < sizeof(usages) / sizeof(usages[0]); i++) {
        if (bitmap[usages[i].bit / 8] & (1U << (usages[i].bit % 8)))
            names.push_back(UString(usages[i].name));
    }
    if (names.empty())
        return UString();
    ItemInfo info;
    info.names("Usages", names);
    return info.below();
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

static UString cpdNameToUstring(const UINT8* name, const size_t size)
{
    return uFromLatin1(reinterpret_cast<const char*>(name), size);
}

// Returns the info of an extension's own fields, each line starting with a line break. Sets headerSize to the
// size of its fixed part when entries follow it, and leaves it zero otherwise. Warning gets a message to show.
static UString cpdExtensionInfo(const UINT32 type, const bool inMetadata, const UByteArray & extension,
                                UINT32 & headerSize, UString & warning)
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
    UString info;
    headerSize = 0;
    switch (type) {
        case CPD_EXT_TYPE_SYSTEM_INFO: {
            // The default configuration hash is 32 or 48 bytes, so the fixed part is 64 or 80 bytes, and entries
            // are 12 bytes: the two leave different remainders of 12
            const UINT32 hashSize =
                (length % sizeof(CPD_EXT_SYSTEM_INFO_ENTRY) == 8) ? SHA384_HASH_SIZE : SHA256_HASH_SIZE;
            UINT32 umaSize = 0, chipsetVersion = 0, pageableUmaSize = 0;
            if (length >= 32 + hashSize
                && reader.read(8, umaSize)
                && reader.read(12, chipsetVersion)
                && reader.read(16 + hashSize, pageableUmaSize)) {
                info += usprintf("\nUMA size: %Xh (%u)\nChipset version: %Xh", umaSize, umaSize, chipsetVersion);
                info += UString("\nImage default files hash: ") + cpdHashToUstring(extension, 16, hashSize, true);
                info += usprintf("\nPageable UMA size: %Xh (%u)", pageableUmaSize, pageableUmaSize);
                headerSize = 32 + hashSize;
            }
            break;
        }
        case CPD_EXT_TYPE_INIT_SCRIPT: {
            CPD_EXT_INIT_SCRIPT header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS: {
            CPD_EXT_FEATURE_PERMISSIONS header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_PARTITION_INFO: {
            CPD_EXT_PARTITION_INFO header;
            if (reader.read(0, header)) {
                info += UString("\nPartition name: ")
                    + cpdNameToUstring(header.PartitionName, sizeof(header.PartitionName));
                info += usprintf("\nPartition length: %Xh", header.PartitionLength);
                info += UString("\nPartition hash: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_INFO, PartitionHash),
                                       sizeof(header.PartitionHash), true);
                info += usprintf(
                    "\nVersion control number: %Xh\nPartition version major: %Xh\nPartition version minor: "
                    "%Xh\nData format version: %Xh\nInstance ID: %Xh\nFlags: %08Xh",
                    header.Vcn, header.PartitionVersionMajor, header.PartitionVersionMinor,
                    header.DataFormatVersion, header.InstanceId, header.Flags);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_SHARED_LIB_ATTRIBUTES: {
            CPD_EXT_SHARED_LIB_ATTRIBUTES attributes;
            if (reader.read(0, attributes)) {
                info += usprintf(
                    "\nContext size: %Xh (%u)\nTotal allocated virtual space: %Xh (%u)\nCode base address: "
                    "%Xh\nTLS size: %Xh (%u)",
                    attributes.ContextSize, attributes.ContextSize, attributes.TotalAllocVirtualSpace,
                    attributes.TotalAllocVirtualSpace, attributes.CodeBaseAddress, attributes.TlsSize,
                    attributes.TlsSize);
            }
            break;
        }
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES: {
            CPD_EXT_PROCESS_ATTRIBUTES attributes;
            if (reader.read(0, attributes)) {
                info += cpdFlagsInfo("Flags", attributes.Flags, processFlags);
                info +=
                    usprintf("\nMain thread ID: %Xh\nCode base address: %Xh\nUncompressed code size: %Xh (%u)\n"
                             "CM0 heap size: %Xh (%u)\nBSS size: %Xh (%u)\nDefault heap size: %Xh (%u)\n"
                             "Main thread entry: %Xh\nAllowed system calls: %08X%08X%08Xh\nUser ID: %Xh",
                             attributes.MainThreadId, attributes.CodeBaseAddress, attributes.UncompressedCodeSize,
                             attributes.UncompressedCodeSize, attributes.Cm0HeapSize, attributes.Cm0HeapSize,
                             attributes.BssSize, attributes.BssSize, attributes.DefaultHeapSize,
                             attributes.DefaultHeapSize, attributes.MainThreadEntry, attributes.AllowedSysCalls[2],
                             attributes.AllowedSysCalls[1], attributes.AllowedSysCalls[0], attributes.UserId);
                // Group IDs follow
                headerSize = sizeof(attributes);
            }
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
            if (reader.read(0, header)) {
                info += usprintf("\nMajor number: %Xh\nFlags: %04Xh", header.MajorNumber, header.Flags);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_MODULE_ATTRIBUTES: {
            CPD_EXT_MODULE_ATTRIBUTES attributes;
            if (reader.read(0, attributes)) {
                info += usprintf("\nCompression type: %Xh\nEncryption: %Xh", attributes.CompressionType,
                                 attributes.Encryption);
                info += usprintf("\nUncompressed size: %Xh (%u)\nCompressed size: %Xh (%u)\n"
                                 "Global module ID: %Xh\nImage hash: ",
                                 attributes.UncompressedSize, attributes.UncompressedSize,
                                 attributes.CompressedSize, attributes.CompressedSize, attributes.GlobalModuleId)
                    + cpdHashToUstring(extension, CpdExtModuleImageHashOffset,
                                       length - CpdExtModuleImageHashOffset, true);
            }
            break;
        }
        case CPD_EXT_TYPE_CLIENT_SYSTEM_INFO: {
            CPD_EXT_CLIENT_SYSTEM_INFO sysInfo;
            if (reader.read(0, sysInfo)) {
                const UINT32 sku = (sysInfo.FwSkuAttributes >> 4) & 0x7;
                info += cpdFlagsInfo("FW SKU capabilities", sysInfo.FwSkuCapabilities, skuCapabilities);
                info += usprintf("\nFW SKU attributes: %08Xh\nFirmware SKU: %u", sysInfo.FwSkuAttributes, sku);
                if (sku == 0) {
                    info += UString(" (corporate)");
                }
                else if (sku == 1) {
                    info += UString(" (consumer)");
                }
                else if (sku == 2) {
                    info += UString(" (slim)");
                }
                else if (sku == 5) {
                    info += UString(" (Chrome)");
                }
                info += usprintf("\nSilicon class: %u", (sysInfo.FwSkuAttributes >> 12) & 0xF);
            }
            break;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST: {
            CPD_EXT_KEY_MANIFEST header;
            if (reader.read(0, header)) {
                info += usprintf("\nKey manifest type: %u", header.KeyManifestType);
                if (header.KeyManifestType == 1) {
                    info += UString(" (CSE ROT)");
                }
                else if (header.KeyManifestType == 2) {
                    info += UString(" (OEM)");
                }
                else if (header.KeyManifestType == 3) {
                    info += UString(" (OSSE)");
                }
                info += usprintf("\nSecurity version number: %u\nOEM ID: %Xh\nKey manifest ID: %Xh",
                                 header.KeyManifestSvn, header.OemId, header.KeyManifestId);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO: {
            CPD_EXT_SIGNED_PACKAGE_INFO header;
            if (reader.read(0, header)) {
                const UINT8* usage = header.UsageBitmap;
                info +=
                    UString("\nPackage name: ") + cpdNameToUstring(header.PackageName, sizeof(header.PackageName));
                info += usprintf("\nVersion control number: %Xh\nSecurity version number: %Xh\n"
                                 "Usage bitmap: %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
                                 header.Vcn, header.Svn, usage[0], usage[1], usage[2], usage[3], usage[4],
                                 usage[5], usage[6], usage[7], usage[8], usage[9], usage[10], usage[11], usage[12],
                                 usage[13], usage[14], usage[15]);
                info += cpdUsagesInfo(header.UsageBitmap);
                info += usprintf("\nFirmware type: %Xh\nFirmware subtype: %Xh\nNVM compatibility: %Xh",
                                 header.FwType, header.FwSubType, header.NvmCompatibility & 0x3);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_ANTI_CLONING_SKU_ID: {
            CPD_EXT_ANTI_CLONING_SKU_ID header;
            if (reader.read(0, header)) {
                info += usprintf("\nSKU ID type: %Xh", header.SkuType);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_IMR_INFO: {
            CPD_EXT_IMR_INFO header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_BOOT_POLICY: {
            CPD_EXT_BOOT_POLICY policy;
            if (reader.read(0, policy)) {
                const UINT32 ibblHash = offsetof(CPD_EXT_BOOT_POLICY, IbblHash);
                const UINT32 ibbHash = offsetof(CPD_EXT_BOOT_POLICY, IbbHash);
                const UINT32 obbHash = offsetof(CPD_EXT_BOOT_POLICY, ObbHash);
                info += usprintf("\nNEM data size: %Xh pages\nIBBL hash algorithm: %Xh\nIBBL hash: ",
                                 policy.NemDataPages, policy.IbblHashAlgorithm)
                    + cpdHashToUstring(extension, ibblHash, sizeof(policy.IbblHash), false);
                info += usprintf("\nIBB hash algorithm: %Xh\nIBB hash: ", policy.IbbHashAlgorithm)
                    + cpdHashToUstring(extension, ibbHash, sizeof(policy.IbbHash), false);
                info += usprintf("\nOBB hash algorithm: %Xh\nOBB hash: ", policy.ObbHashAlgorithm)
                    + cpdHashToUstring(extension, obbHash, sizeof(policy.ObbHash), false);
                info += usprintf("\nIBB flags: %08Xh\nIBB MCHBAR: %" PRIX64 "h\nIBB VTDBAR: %" PRIX64 "h\n"
                                 "PMRL base: %Xh\nPMRL limit: %Xh\nPMRH base: %Xh\nPMRH limit: %Xh\n"
                                 "IBB entry point: %Xh\nIBB segments: %u\nVendor attributes size: %Xh",
                                 policy.IbbFlags, policy.IbbMchBar, policy.IbbVtdBar, policy.PmrlBase,
                                 policy.PmrlLimit, policy.PmrhBase, policy.PmrhLimit, policy.IbbEntryPoint,
                                 policy.IbbSegmentCount, policy.VendorAttributesSize);
            }
            break;
        }
        case CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST: {
            CPD_EXT_IFWI_PARTITION_MANIFEST attrHeader;
            if (!reader.read(0, attrHeader)) {
                break;
            }
            UINT32 hashSize = attrHeader.HashSize;
            if (hashSize > sizeof(attrHeader.CompletePartitionHash)) {
                warning = usprintf("IFWI Partition Manifest hash size is %u, maximum allowed is %u, truncated",
                                   attrHeader.HashSize, (UINT32)sizeof(attrHeader.CompletePartitionHash));
                hashSize = sizeof(attrHeader.CompletePartitionHash);
            }
            info += UString("\nPartition name: ")
                + cpdNameToUstring(attrHeader.PartitionName, sizeof(attrHeader.PartitionName));
            info +=
                usprintf("\nPartition length: %Xh\nPartition version major: %Xh\nPartition version minor: %Xh\n"
                         "Data format version: %Xh\nInstance ID: %Xh\nHash algorithm: %Xh\nHash size: %Xh\n"
                         "Action on update: %Xh",
                         attrHeader.CompletePartitionLength, attrHeader.PartitionVersionMajor,
                         attrHeader.PartitionVersionMinor, attrHeader.DataFormatVersion, attrHeader.InstanceId,
                         attrHeader.HashAlgorithm, attrHeader.HashSize, attrHeader.ActionOnUpdate);
            info +=
                UString("\nSupport multiple instances: ") + (attrHeader.SupportMultipleInstances ? "Yes" : "No");
            info += UString("\nSupport API version based update: ")
                + (attrHeader.SupportApiVersionBasedUpdate ? "Yes" : "No");
            info += UString("\nObey full update rules: ") + (attrHeader.ObeyFullUpdateRules ? "Yes" : "No");
            info += UString("\nIFR enable only: ") + (attrHeader.IfrEnableOnly ? "Yes" : "No");
            info += UString("\nAllow cross point update: ") + (attrHeader.AllowCrossPointUpdate ? "Yes" : "No");
            info += UString("\nAllow cross hotfix update: ") + (attrHeader.AllowCrossHotfixUpdate ? "Yes" : "No");
            info += UString("\nPartial update only: ") + (attrHeader.PartialUpdateOnly ? "Yes" : "No");
            info += UString("\nNot measured: ") + (attrHeader.NotMeasured ? "Yes" : "No");
            // The private flags follow the hash
            const UINT32 hashOffset = offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionHash);
            UINT32 privateFlags = 0;
            if (reader.read(hashOffset + hashSize, privateFlags)) {
                info += UString("\nIgnore FWU disable policy: ")
                    + ((privateFlags & CPD_EXT_IFWI_PARTITION_FLAG_PRIVATE_IGNORE_FWU_DISABLE_POLICY) ? "Yes"
                                                                                                      : "No");
            }
            // This hash is stored reversed
            info += UString("\nPartition hash: ") + cpdHashToUstring(extension, hashOffset, hashSize, true);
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
            if (inMetadata && reader.read(0, metadata)) {
                info += UString("\nIV: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_IV_METADATA, Iv), sizeof(metadata.Iv), false);
                info += UString("\nImage hash: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_IV_METADATA, ImageHash),
                                       sizeof(metadata.ImageHash), false);
            }
            break;
        }
        case CPD_EXT_TYPE_IPL_METADATA: {
            if (inMetadata) {
                CPD_EXT_IPL_METADATA metadata;
                if (reader.read(0, metadata)) {
                    info += usprintf("\nParameters: %08Xh %08Xh %08Xh %08Xh", metadata.Parameters[0],
                                     metadata.Parameters[1], metadata.Parameters[2], metadata.Parameters[3]);
                }
            }
            else {
                CPD_EXT_SUB_BINARY_INFO header;
                if (reader.read(0, header)) {
                    info += usprintf("\nEntries: %u", header.EntryCount);
                    headerSize = sizeof(header);
                }
            }
            break;
        }
        case CPD_EXT_TYPE_RID_METADATA: {
            CPD_EXT_RID_METADATA metadata;
            if (reader.read(0, metadata)) {
                std::vector<UString> rids;
                for (UINT32 i = 0; i < sizeof(metadata.Rids) / sizeof(metadata.Rids[0]); i++)
                    rids.push_back(usprintf("%04Xh", metadata.Rids[i]));
                ItemInfo ridInfo;
                ridInfo.numbers("RIDs", rids);
                info += ridInfo.below();
            }
            break;
        }
        case CPD_EXT_TYPE_GMF_CERTIFICATE: {
            CPD_EXT_GMF_CERTIFICATE header;
            if (reader.read(0, header)) {
                info += usprintf("\nCertificate size: %Xh (%u)", header.CertificateSize, header.CertificateSize);
            }
            break;
        }
        case CPD_EXT_TYPE_DWORD_LIST: {
            CPD_EXT_DWORD_LIST header;
            if (reader.read(0, header)) {
                info += usprintf("\nEntries: %u", header.EntryCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT: {
            CPD_EXT_KEY_MANIFEST_V2 header;
            if (reader.read(0, header)) {
                info += usprintf("\nKey manifest type: %u\nOEM ID: %Xh\nKey manifest ID: %Xh\nKeys: %u",
                                 header.KeyManifestType, header.OemId, header.KeyManifestId, header.KeyCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT: {
            CPD_EXT_SIGNED_PACKAGE_INFO_V2 header;
            if (reader.read(0, header)) {
                info +=
                    UString("\nPackage name: ") + cpdNameToUstring(header.PackageName, sizeof(header.PackageName));
                info += usprintf("\nVersion control number: %Xh\nSecurity version number: %Xh\nUsage: %Xh\n"
                                 "Firmware type: %Xh\nFirmware subtype: %Xh\nModules: %u",
                                 header.Vcn, header.Svn, header.Usage, header.FwType, header.FwSubType,
                                 header.ModuleCount);
                headerSize = sizeof(header);
            }
            break;
        }
        case CPD_EXT_TYPE_PARTITION_ENCRYPTION: {
            CPD_EXT_PARTITION_ENCRYPTION_INFO encryption;
            if (reader.read(0, encryption)) {
                info += UString("\nTest vector: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, TestVector),
                                       sizeof(encryption.TestVector), false);
                info += UString("\nTest vector IV: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, TestVectorIv),
                                       sizeof(encryption.TestVectorIv), false);
                info += usprintf("\nWrap key SVN: %u", encryption.WrapKeySvn);
                info += UString("\nWrapped CEK IV: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, WrappedCekIv),
                                       sizeof(encryption.WrappedCekIv), false);
                info += UString("\nWrapped CEK: ")
                    + cpdHashToUstring(extension, offsetof(CPD_EXT_PARTITION_ENCRYPTION_INFO, WrappedCek),
                                       sizeof(encryption.WrappedCek), false);
            }
            break;
        }
        case CPD_EXT_TYPE_SPS_PLATFORM_ID: {
            CPD_EXT_SPS_PLATFORM_ID platform;
            if (reader.read(0, platform)) {
                info += UString("\nFirmware type: ") + cpdNameToUstring(platform.FwType, sizeof(platform.FwType));
                info += UString("\nPlatform: ") + cpdNameToUstring(platform.Platform, sizeof(platform.Platform));
            }
            break;
        }
    }
    return info;
}

// Returns the size of the entry at offset in the entries of an extension, 0 when none fits, and its name and info
static UINT32 cpdExtensionEntry(const UINT32 type, const bool inMetadata, const UByteArray & header,
                                const UByteArray & entries, const UINT32 offset, const UINT32 number,
                                UString & name, UString & info)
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
            info = usprintf("Version major: %Xh\nVersion minor: %Xh\nUser ID: %Xh\nKey usage: %Xh\nFlags: %02Xh",
                            entry.VersionMajor, entry.VersionMinor, entry.UserId, entry.KeyUsage, entry.Flags);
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
            info =
                UString("Partition name: ") + cpdNameToUstring(entry.PartitionName, sizeof(entry.PartitionName));
            info += cpdFlagsInfo("Init flow flags", entry.InitFlowFlags, initFlowFlags);
            info += cpdFlagsInfo("Boot type flags", entry.BootTypeFlags, bootTypeFlags);
            return entrySize;
        }
        case CPD_EXT_TYPE_FEATURE_PERMISSIONS: {
            CPD_EXT_FEATURE_PERMISSIONS_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Feature %u", number);
            info = usprintf("User ID: %Xh", entry.UserId);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_PARTITION_INFO: {
            CPD_EXT_PARTITION_INFO_MODULE entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info = usprintf("Type: %Xh", entry.Type);
            if (entry.Type == 0) {
                info += UString(" (process)");
            }
            else if (entry.Type == 1) {
                info += UString(" (shared library)");
            }
            else if (entry.Type == 2) {
                info += UString(" (data)");
            }
            info +=
                usprintf("\nCompression type: %Xh\nMetadata size: %Xh (%u)\nMetadata hash: ", entry.Compression,
                         entry.MetadataSize, entry.MetadataSize)
                + cpdHashToUstring(entries, offset + (UINT32)offsetof(CPD_EXT_PARTITION_INFO_MODULE, MetadataHash),
                                   sizeof(entry.MetadataHash), true);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_PROCESS_ATTRIBUTES: {
            UINT16 groupId = 0;
            if (!reader.read(offset, groupId)) {
                return 0;
            }
            name = usprintf("Group %Xh", groupId);
            info = usprintf("Group ID: %Xh", groupId);
            return sizeof(groupId);
        }
        case CPD_EXT_TYPE_THREAD_ATTRIBUTES: {
            CPD_EXT_THREAD_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Thread %u", number);
            info = usprintf("Stack size: %Xh (%u)\nFlags: %08Xh\nScheduling policy: %08Xh", entry.StackSize,
                            entry.StackSize, entry.Flags, entry.SchedulingPolicy);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_DEVICE_TYPE: {
            CPD_EXT_DEVICE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Device %Xh", entry.DeviceId);
            info = usprintf("Device ID: %08Xh", entry.DeviceId);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_MMIO_RANGE: {
            CPD_EXT_MMIO_RANGE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("MMIO range %u", number);
            info = usprintf("Base address: %Xh\nSize limit: %Xh\nFlags: %08Xh", entry.BaseAddress, entry.SizeLimit,
                            entry.Flags);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_SPEC_FILE_PRODUCER: {
            CPD_EXT_SPEC_FILE_PRODUCER_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info = usprintf("Access mode: %04Xh\nUser ID: %Xh\nGroup ID: %Xh\nMinor number: %Xh", entry.AccessMode,
                            entry.UserId, entry.GroupId, entry.MinorNumber);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_LOCKED_RANGES: {
            CPD_EXT_LOCKED_RANGE_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Range %u", number);
            info = usprintf("Base: %Xh\nSize: %Xh (%u)", entry.RangeBase, entry.RangeSize, entry.RangeSize);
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
            info = usprintf(
                "User ID: %Xh\nNV storage quota: %Xh (%u)\nRAM storage quota: %Xh (%u)\nWOP quota: %Xh (%u)",
                entry.UserId, entry.NvStorageQuota, entry.NvStorageQuota, entry.RamStorageQuota,
                entry.RamStorageQuota, entry.WopQuota, entry.WopQuota);
            name = usprintf("User %Xh", entry.UserId);
            if (entrySize == longEntrySize) {
                UByteArray dir = entries.mid(offset + (UINT32)sizeof(entry), CpdExtUserInfoWorkingDirSize);
                const UString workingDir = uFromLatin1(dir.constData(), (size_t)dir.size());
                info += UString("\nWorking directory: ") + workingDir;
                if (!workingDir.isEmpty()) {
                    name = workingDir;
                }
            }
            return entrySize;
        }
        case CPD_EXT_TYPE_KEY_MANIFEST: {
            CPD_EXT_KEY_MANIFEST_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            const UINT8* usage = entry.UsageBitmap;
            name = usprintf("Key %u", number);
            info = usprintf("Usage bitmap: %02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X",
                            usage[0], usage[1], usage[2], usage[3], usage[4], usage[5], usage[6], usage[7],
                            usage[8], usage[9], usage[10], usage[11], usage[12], usage[13], usage[14], usage[15]);
            info += cpdUsagesInfo(entry.UsageBitmap);
            info += usprintf("\nPolicy: %02Xh\nHash algorithm: %Xh\nHash size: %Xh\nHash: ", entry.Policy,
                             entry.HashAlgorithm, entry.HashSize)
                + cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), entry.HashSize, false);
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
                (type == CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT) ? SHA384_HASH_SIZE : entry.HashSize;
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            // This hash is stored reversed
            info = usprintf("Type: %Xh\nHash algorithm: %Xh\nHash size: %Xh (%u)\n", entry.Type,
                            entry.HashAlgorithm, entry.HashSize, entry.HashSize);
            info += usprintf("Metadata size: %Xh (%u)\nMetadata hash: ", entry.MetadataSize, entry.MetadataSize)
                + cpdHashToUstring(entries, offset + CpdExtSignedPkgMetadataHashOffset, hashSize, true);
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
            info = usprintf("Size: %Xh (%u)\nDate: %04X-%02X-%02X\nHash: ", entry.Size, entry.Size, entry.Year,
                            entry.Month, entry.Day)
                + cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), hashSize, false);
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
            info = usprintf("Hash type: %Xh\nHash algorithm: %Xh\nHash size: %Xh\nHash: ", entry.HashType,
                            entry.HashAlgorithm, entry.HashSize)
                + cpdHashToUstring(entries, offset + (UINT32)sizeof(entry), entry.HashSize, false);
            return (UINT32)sizeof(entry) + entry.HashSize;
        }
        case CPD_EXT_TYPE_SUB_BINARY_INFO: {
            CPD_EXT_SUB_BINARY_INFO_ENTRY entry;
            if (inMetadata || !reader.read(offset, entry)) {
                return 0;
            }
            name = cpdNameToUstring(entry.Name, sizeof(entry.Name));
            info = usprintf("Version: %u.%u.%u.%u\nMetadata: %08Xh", entry.VersionMajor, entry.VersionMinor,
                            entry.VersionHotfix, entry.VersionBuild, entry.Metadata);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_KEY_MANIFEST_EXT: {
            CPD_EXT_KEY_MANIFEST_V2_ENTRY entry;
            if (!reader.read(offset, entry)) {
                return 0;
            }
            name = usprintf("Key %u", number);
            info =
                usprintf("Usage: %Xh\nKey type: %Xh\nFlags: %02Xh\nHash algorithm: %Xh\nMinimal SVN: %u\nHash: ",
                         entry.Usage, entry.KeyType, entry.Flags, entry.HashAlgorithm, entry.MinimalSvn)
                + cpdHashToUstring(entries, offset + (UINT32)offsetof(CPD_EXT_KEY_MANIFEST_V2_ENTRY, Hash),
                                   sizeof(entry.Hash), false);
            return sizeof(entry);
        }
        case CPD_EXT_TYPE_DWORD_LIST: {
            UINT32 value = 0;
            if (!reader.read(offset, value)) {
                return 0;
            }
            name = usprintf("Entry %u", number);
            info = usprintf("Value: %08Xh", value);
            return sizeof(value);
        }
        case CPD_EXT_TYPE_TARGET_PLATFORM_LIST: {
            UINT64 hardwareId = 0;
            if (!reader.read(offset, hardwareId)) {
                return 0;
            }
            name = usprintf("Platform %u", number);
            info = UString("Hardware ID: ") + cpdHashToUstring(entries, offset, sizeof(hardwareId), false);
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
    for (UINT32 number = 0; offset < bodySize; number++) {
        UString name, info;
        const UINT32 entrySize = cpdExtensionEntry(type, inMetadata, header, body, offset, number, name, info);
        if (entrySize == 0 || entrySize > bodySize - offset) {
            break;
        }
        model->addItem(headerSize + offset, Types::CpdExtensionEntry, 0, name, UString(), info, UByteArray(),
                       body.mid(offset, entrySize), UByteArray(), Fixed, index);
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
    bool needsInstance = !inMetadata
        && (partitionName == UString("LOCL")
            || partitionName == UString("WCOD")
            || partitionName == UString("PCOD")
            || partitionName == UString("DCOD"));
    UByteArray body = model->body(index);
    const ByteReader reader(body);
    UINT32 offset = 0;
    UINT32 bodySize = (UINT32)body.size();
    CPD_EXTENTION_HEADER extHeader;
    while (reader.read(offset, extHeader)) {
        if (extHeader.Length > 0 && bodySize - offset >= extHeader.Length) {
            UByteArray extension = body.mid(offset, extHeader.Length);
            UString name = cpdExtensionTypeToUstring(extHeader.Type, inMetadata);
            const bool known = !name.isEmpty();
            if (!known) {
                name = usprintf("Unknown %08Xh", extHeader.Type);
            }

            // The fixed part of an extension with entries is its item's header, and the entries its children
            UINT32 headerSize = 0;
            UString warning;
            UString info = usprintf("Type: %Xh", extHeader.Type)
                + cpdExtensionInfo(extHeader.Type, inMetadata, extension, headerSize, warning);
            UModelIndex extIndex =
                model->addItem(offset + localOffset, Types::CpdExtension, 0, name, UString(), info,
                               extension.left(headerSize), extension.mid(headerSize), UByteArray(), Fixed, index);
            if (headerSize > 0) {
                parseCpdExtensionEntries(context, extIndex, extHeader.Type, inMetadata);
            }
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
        else
            break;
    }

    // Check if we parsed everything, add the rest at the end as padding
    if (offset < bodySize) {
        UByteArray padding = body.mid(offset, bodySize - offset);

        // Add tree item
        addPadding(model, offset + localOffset, padding, index);
    }

    return U_SUCCESS;
}
