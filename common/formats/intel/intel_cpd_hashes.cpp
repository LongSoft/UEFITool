/* intel_cpd_hashes.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The verification of the hashes a CSE partition holds. The result of each is shown at what it covers, and recorded
 at the item that holds the hash.
 */

#include "intel_cpd_hashes.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>

#include "../../bytereader.h"
#include "../../crypto/sha2.h"
#include "../../iteminfo.h"
#include "../../messages.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "intel_cpd.h"
#include "intel_cse_extension.h"

// The modules with the BIOS that a boot policy has hashes of
#define CSE_IBBL_MODULE "IBBL"
#define CSE_IBB_MODULE  "IBB"
#define CSE_OBB_MODULE  "OBB"

// The module with the default files
#define CSE_DEFAULT_FILES_MODULE "intl.cfg"

#define MAX_OBB_MODULES 4 // Real images have one or two, each in a partition of its own

// The hashes a manifest lists for the metadata of one module, each with the item that holds it
typedef std::map<std::string, UModelIndex> ListedHashes;

// A part of a partition, from its start up to its end
typedef std::pair<UINT32, UINT32> PartitionRange;

// The bytes of a hash, which extensions store in reverse order
static std::string storedHash(const UByteArray & data, const UINT32 offset, const UINT32 size)
{
    const std::string stored = byteString(data.mid(offset, size));
    return std::string(stored.rbegin(), stored.rend());
}

static UINT16 algorithmOf(const std::string & hash)
{
    return hash.size() == SHA384_HASH_SIZE ? TCG_HASH_ALGORITHM_ID_SHA384 : TCG_HASH_ALGORITHM_ID_SHA256;
}

// The hash of data by the algorithm of a stored one, which its size tells
static std::string computedHash(const std::string & stored, const UByteArray & data)
{
    return byteString(hashOf(algorithmOf(stored), data));
}

// An extension has its fixed part as header when entries follow it
static UByteArray extensionOf(const TreeModel* model, const UModelIndex & index)
{
    return model->header(index) + model->body(index);
}

static bool extensionType(const TreeModel* model, const UModelIndex & index, UINT32 & type)
{
    if (model->type(index) != Types::CpdExtension)
        return false;
    CPD_EXTENTION_HEADER header;
    const UByteArray extension = extensionOf(model, index);
    if (!ByteReader(extension).read(0, header))
        return false;
    type = header.Type;
    return true;
}

// Records one hash over ranges of the partition. One that goes over the cut of a split partition is in two places
static void recordHash(ParserContext & context, const CpdItems & directory, const UModelIndex & source,
                       const UINT8 mechanism, const UINT16 algorithm, const UINT8 result,
                       const std::vector<PartitionRange> & ranges)
{
    if (!context.model->inImage(source))
        return;
    context.integrityGroups++;
    const UINT32 group = context.integrityGroups;
    const UINT32 cut = directory.firstPartSize;
    for (size_t i = 0; i < ranges.size(); i++) {
        const UINT32 start = ranges[i].first;
        const UINT32 end = ranges[i].second;
        if (start < std::min(end, cut))
            context.addIntegrity(source, mechanism, algorithm, result, group, directory.base + start,
                                 std::min(end, cut) - start);
        const UINT32 restStart = std::max(start, cut);
        if (restStart < end)
            context.addIntegrity(source, mechanism, algorithm, result, group,
                                 directory.restBase + (restStart - cut), end - restStart);
    }
}

static std::vector<PartitionRange> rangeOf(const CpdItem & item)
{
    return std::vector<PartitionRange>(1, PartitionRange(item.offset, item.offset + item.size));
}

// Adds the hashes of one extension of a manifest by the names of the modules
static void addListedHashes(const TreeModel* model, const UModelIndex & extension,
                            std::map<UString, ListedHashes> & listed)
{
    UINT32 type = 0;
    if (!extensionType(model, extension, type))
        return;
    UINT32 hashOffset = 0;
    if (type == CPD_EXT_TYPE_PARTITION_INFO)
        hashOffset = (UINT32)offsetof(CPD_EXT_PARTITION_INFO_MODULE, MetadataHash);
    else if (type == CPD_EXT_TYPE_SIGNED_PACKAGE_INFO || type == CPD_EXT_TYPE_SIGNED_PACKAGE_INFO_EXT)
        hashOffset = (UINT32)CpdExtSignedPkgMetadataHashOffset;
    else
        return;
    for (int i = 0; i < model->rowCount(extension); i++) {
        const UModelIndex entry = model->index(i, 0, extension);
        const UByteArray body = model->body(entry);
        const UINT32 hashSize = (UINT32)body.size() - std::min((UINT32)body.size(), hashOffset);
        if (model->type(entry) != Types::CpdExtensionEntry
            || (hashSize != SHA256_HASH_SIZE && hashSize != SHA384_HASH_SIZE))
            continue;
        listed[model->name(entry)].insert(std::make_pair(storedHash(body, hashOffset, hashSize), entry));
    }
}

static std::map<UString, ListedHashes> listedHashes(const TreeModel* model, const CpdItems & directory)
{
    std::map<UString, ListedHashes> listed;
    for (size_t i = 0; i < directory.items.size(); i++) {
        const UModelIndex & index = directory.items[i].index;
        if (model->subtype(index) != Subtypes::ManifestCpdPartition)
            continue;
        for (int row = 0; row < model->rowCount(index); row++)
            addListedHashes(model, model->index(row, 0, index), listed);
    }
    return listed;
}

// Verifies the metadata of a module against the manifest. Two extensions can list it with different hashes, and
// one of them is enough. Returns false for metadata that has none of them
static bool verifyMetadata(ParserContext & context, const UByteArray & partition, const CpdItems & directory,
                           const CpdItem & metadata, const ListedHashes & hashes)
{
    const UByteArray data = partition.mid(metadata.offset, metadata.size);
    ListedHashes::const_iterator match = hashes.find(byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data)));
    if (match == hashes.end())
        match = hashes.find(byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA384, data)));
    const bool valid = match != hashes.end();
    if (!valid)
        match = hashes.begin();
    ItemInfo info;
    info.hash("Hash in the manifest", match->first, computedHash(match->first, data));
    context.model->addInfo(metadata.index, info.below());
    const UINT8 result = integrityResultOf(valid);
    recordHash(context, directory, match->second, IntegrityMechanisms::MeModuleHash, algorithmOf(match->first),
               result, rangeOf(metadata));
    if (!valid)
        context.msgError(CpdMessages::MetadataHashInvalid,
                         UString("Metadata doesn't match its hash in the manifest"), metadata.index);
    return valid;
}

// Verifies a module that wasn't unpacked against the hash in its metadata, and shows the result
static UINT8 verifyStoredModule(ParserContext & context, const UByteArray & partition, const CpdItem & module,
                                const std::string & stored)
{
    CPD_EXT_MODULE_ATTRIBUTES attributes = { };
    (void)ByteReader(module.attributes).read(0, attributes);
    const UByteArray data = partition.mid(module.offset, module.size);
    const std::string computed = computedHash(stored, data);
    const char* reason = NULL;
    if (stored == computed)
        reason = NULL;
    else if (isUniformByte(data, ERASED_BYTE))
        reason = "the module is erased";
    else if (attributes.Encryption != 0)
        reason = "the module is encrypted";
    else if (attributes.CompressionType != CPD_EXT_MODULE_COMPRESSION_TYPE_UNCOMPRESSED)
        reason = "the module isn't unpacked";

    static const char* const label = "Image hash";
    ItemInfo info;
    if (reason != NULL)
        info.notVerified(label, reason);
    else
        info.hash(label, stored, computed);
    context.model->addInfo(module.index, info.below());
    if (reason != NULL)
        return IntegrityResults::NotVerified;
    if (stored == computed)
        return IntegrityResults::Valid;
    context.msgError(CpdMessages::StoredModuleHashInvalid,
                     UString("Module doesn't match the hash in its metadata"), module.index);
    return IntegrityResults::Invalid;
}

// Verifies a module against the hash in its metadata and records the result, one of IntegrityResults. Returns 0
// for a module without a hash, and when other metadata of the same name gave the module its attributes
static UINT8 verifyModule(ParserContext & context, const UByteArray & partition, const CpdItems & directory,
                          const CpdItem & metadata, const CpdItem & module)
{
    const TreeModel* model = context.model;
    const UINT32 hashOffset = (UINT32)CpdExtModuleImageHashOffset;
    const UINT32 attributesSize = (UINT32)module.attributes.size();
    const UINT32 hashSize = attributesSize - std::min(attributesSize, hashOffset);
    if (hashSize != SHA256_HASH_SIZE && hashSize != SHA384_HASH_SIZE)
        return 0;
    const std::string stored = storedHash(module.attributes, hashOffset, hashSize);
    UModelIndex source;
    for (int row = 0; row < model->rowCount(metadata.index) && !source.isValid(); row++) {
        const UModelIndex extension = model->index(row, 0, metadata.index);
        if (extensionOf(model, extension) == module.attributes)
            source = extension;
    }
    if (!source.isValid())
        return 0;

    UINT8 result = module.imageHashResult;
    if (result == 0)
        result = verifyStoredModule(context, partition, module, stored);
    recordHash(context, directory, source, IntegrityMechanisms::MeModuleHash, algorithmOf(stored), result,
               rangeOf(module));
    return result;
}

// The hash of a partition covers all in front of its manifest and all behind it, up to the length the extension
// gives or, in some partitions, the end of the last item
struct PartitionHash {
    std::string hash;
    UINT32 length = 0;
};

static bool readPartitionHash(const TreeModel* model, const UModelIndex & extension, PartitionHash & result)
{
    UINT32 type = 0;
    if (!extensionType(model, extension, type))
        return false;
    const UByteArray data = extensionOf(model, extension);
    const ByteReader reader(data);
    CPD_EXT_PARTITION_INFO info;
    CPD_EXT_IFWI_PARTITION_MANIFEST manifest;
    if (type == CPD_EXT_TYPE_PARTITION_INFO && reader.read(0, info)) {
        result.hash = storedHash(data, (UINT32)offsetof(CPD_EXT_PARTITION_INFO, PartitionHash), SHA256_HASH_SIZE);
        result.length = info.PartitionLength;
        return true;
    }
    if (type == CPD_EXT_TYPE_IFWI_PARTITION_MANIFEST && reader.read(0, manifest)) {
        const UINT32 hashSize = manifest.HashSize;
        if (hashSize != SHA256_HASH_SIZE && hashSize != SHA384_HASH_SIZE)
            return false;
        result.hash =
            storedHash(data, (UINT32)offsetof(CPD_EXT_IFWI_PARTITION_MANIFEST, CompletePartitionHash), hashSize);
        result.length = manifest.CompletePartitionLength;
        return true;
    }
    return false;
}

// One way to hash a partition: up to this end, and with zeros for the checksum of its table or with the checksum
struct HashedPart {
    UINT32 end = 0;
    bool zeroedChecksum = false;

    HashedPart(const UINT32 partEnd, const bool zeroed) : end(partEnd), zeroedChecksum(zeroed) { }
};

static const UINT32 CHECKSUM_START = (UINT32)offsetof(CPD_REV2_HEADER, Checksum);
static const UINT32 CHECKSUM_END = CHECKSUM_START + (UINT32)sizeof(UINT32);

static std::vector<HashedPart> hashedParts(const UByteArray & partition, const CpdItem & manifest,
                                           const UINT32 length, const UINT32 itemsEnd)
{
    std::vector<HashedPart> parts;
    const UINT32 manifestEnd = manifest.offset + manifest.size;
    if (length >= manifestEnd && length <= (UINT32)partition.size())
        parts.push_back(HashedPart(length, false));
    if (length != itemsEnd)
        parts.push_back(HashedPart(itemsEnd, false));
    CPD_REV2_HEADER header;
    if (ByteReader(partition).read(0, header) && header.HeaderVersion == CPD_HEADER_VERSION_2)
        parts.push_back(HashedPart(itemsEnd, true));
    return parts;
}

// The bytes of a partition up to its length. What was parsed of it ends where another partition starts inside of
// it, or with the last item of one found by brute-force search, and then the image has the rest
static UByteArray wholePartition(ParserContext & context, const UByteArray & partition, const CpdItems & directory,
                                 const UModelIndex & extension, const UINT32 length)
{
    const bool isSplit = directory.firstPartSize != UINT32_MAX;
    const bool isLonger =
        length > (UINT32)partition.size() && (UINT64)directory.base + length <= (UINT64)context.openedImage.size();
    if (isSplit || !isLonger || !context.model->inImage(extension) || !context.takeHashingBudget(length))
        return partition;
    return context.openedImage.mid(directory.base, length);
}

static UByteArray hashedBytes(const UByteArray & partition, const CpdItem & manifest, const HashedPart & part)
{
    UByteArray front = partition.left(manifest.offset);
    if (part.zeroedChecksum)
        front = withZeroedField(front, CHECKSUM_START, CHECKSUM_END - CHECKSUM_START);
    const UINT32 manifestEnd = manifest.offset + manifest.size;
    return front + partition.mid(manifestEnd, part.end - manifestEnd);
}

static std::vector<PartitionRange> rangesOf(const CpdItem & manifest, const HashedPart & part)
{
    std::vector<PartitionRange> ranges;
    if (part.zeroedChecksum) {
        ranges.push_back(PartitionRange(0, CHECKSUM_START));
        ranges.push_back(PartitionRange(CHECKSUM_END, manifest.offset));
    }
    else {
        ranges.push_back(PartitionRange(0, manifest.offset));
    }
    ranges.push_back(PartitionRange(manifest.offset + manifest.size, part.end));
    return ranges;
}

// Verifies the hash an extension of the manifest has for the partition. It leaves open what it covers, so a hash
// that matches no known range is only invalid when something it covers is known to be changed
static void verifyPartitionHash(ParserContext & context, const UByteArray & partition, const CpdItems & directory,
                                const CpdItem & manifest, const UModelIndex & extension, const UINT32 itemsEnd,
                                const bool isChanged)
{
    PartitionHash stored;
    if (!readPartitionHash(context.model, extension, stored))
        return;
    static const char* const label = "Hash of partition data";
    ItemInfo info;
    if (stored.hash == std::string(stored.hash.size(), '\0')) {
        info.text(label, UString("not set"));
        context.model->addInfo(extension, info.below());
        return;
    }

    const UByteArray whole = wholePartition(context, partition, directory, extension, stored.length);
    const std::vector<HashedPart> parts = hashedParts(whole, manifest, stored.length, itemsEnd);
    const char* reason = "no known range matches";
    if (stored.length > (UINT32)whole.size())
        reason = "its end wasn't found";
    size_t matching = parts.size();
    for (size_t i = 0; i < parts.size() && matching == parts.size(); i++) {
        if (!context.takeHashingBudget(parts[i].end)) {
            reason = "there is too much to hash";
            break;
        }
        if (computedHash(stored.hash, hashedBytes(whole, manifest, parts[i])) == stored.hash)
            matching = i;
    }

    UINT8 result = IntegrityResults::NotVerified;
    if (matching < parts.size()) {
        result = IntegrityResults::Valid;
        info.result(label, true);
    }
    else if (isChanged) {
        result = IntegrityResults::Invalid;
        info.result(label, false);
    }
    else {
        info.notVerified(label, reason);
    }
    context.model->addInfo(extension, info.below());
    // Without a match, the record keeps to what was parsed
    size_t covered = matching;
    if (matching == parts.size())
        covered = parts[0].end > (UINT32)partition.size() ? 1 : 0;
    recordHash(context, directory, extension, IntegrityMechanisms::MePartitionHash, algorithmOf(stored.hash),
               result, rangesOf(manifest, parts[covered]));
}

static const char* const defaultFilesHashLabel = "Default files hash";

// The hash of the default files, which the System Info of a manifest has. Other extensions have none
static std::string defaultFilesHash(const TreeModel* model, const UModelIndex & extension)
{
    const UByteArray bytes = extensionOf(model, extension);
    UINT32 type = 0;
    if (!extensionType(model, extension, type) || type != CPD_EXT_TYPE_SYSTEM_INFO)
        return std::string();
    const UINT32 hashSize = cpdSystemInfoHashSize((UINT32)bytes.size());
    const std::string stored = storedHash(bytes, CpdExtSystemInfoHashOffset, hashSize);
    return stored.size() == hashSize ? stored : std::string();
}

static void verifyDefaultFiles(ParserContext & context, const UByteArray & partition, const CpdItems & directory,
                               const UModelIndex & extension, const CpdItem & module)
{
    const std::string stored = defaultFilesHash(context.model, extension);
    if (stored.empty() || !context.takeHashingBudget(module.size))
        return;
    ItemInfo info;
    if (stored == std::string(stored.size(), '\0')) {
        info.text(defaultFilesHashLabel, UString("not set"));
        context.model->addInfo(module.index, info.below());
        return;
    }

    const UByteArray data = partition.mid(module.offset, module.size);
    const std::string computed = computedHash(stored, data);
    UINT8 result = integrityResultOf(stored == computed);
    if (result == IntegrityResults::Invalid && isUniformByte(data, ERASED_BYTE)) {
        result = IntegrityResults::NotVerified;
        info.notVerified(defaultFilesHashLabel, "the module is erased");
    }
    else {
        info.hash(defaultFilesHashLabel, stored, computed);
    }
    context.model->addInfo(module.index, info.below());
    recordHash(context, directory, extension, IntegrityMechanisms::MeModuleHash, algorithmOf(stored), result,
               rangeOf(module));
    if (result == IntegrityResults::Invalid)
        context.msgError(CpdMessages::DefaultFilesHashInvalid,
                         UString("Module doesn't match the default files hash in the manifest"), module.index);
}

void verifyCpdHashes(ParserContext & context, const UByteArray & partition, const CpdItems & directory)
{
    const TreeModel* model = context.model;
    const std::vector<CpdItem> & items = directory.items;
    const std::map<UString, ListedHashes> listed = listedHashes(model, directory);
    std::map<UString, size_t> modules;
    const CpdItem* defaultFiles = NULL;
    UINT32 itemsEnd = 0;
    for (size_t i = 0; i < items.size(); i++) {
        itemsEnd = std::max(itemsEnd, items[i].offset + items[i].size);
        if (model->subtype(items[i].index) != Subtypes::CodeCpdPartition)
            continue;
        modules.insert(std::make_pair(items[i].name, i));
        if (items[i].name == UString(CSE_OBB_MODULE))
            context.verifyLater(ItemLists::CseObbModules, items[i].index);
        if (items[i].name == UString(CSE_DEFAULT_FILES_MODULE))
            defaultFiles = &items[i];
    }

    bool isChanged = false;
    for (size_t i = 0; i < items.size(); i++) {
        if (model->subtype(items[i].index) != Subtypes::MetadataCpdPartition)
            continue;
        UString name = items[i].name;
        name.chop(4); // The .met at its end
        // Some metadata without a module, such as that of a boot policy, is listed by its full name
        std::map<UString, ListedHashes>::const_iterator hashes = listed.find(name);
        if (hashes == listed.end())
            hashes = listed.find(items[i].name);
        if (hashes != listed.end() && !verifyMetadata(context, partition, directory, items[i], hashes->second))
            isChanged = true;
        if (hashes == listed.end() && !listed.empty()) {
            ItemInfo info;
            info.text("Hash in the manifest", UString("none"));
            context.model->addInfo(items[i].index, info.below());
        }
        const std::map<UString, size_t>::iterator module = modules.find(name);
        if (module == modules.end())
            continue;
        const UINT8 result = verifyModule(context, partition, directory, items[i], items[module->second]);
        if (result == IntegrityResults::Invalid)
            isChanged = true;
        // Many metadata entries can have the name of one module, which is hashed once
        if (result != 0)
            modules.erase(module);
    }

    for (size_t i = 0; i < items.size(); i++) {
        if (model->subtype(items[i].index) != Subtypes::ManifestCpdPartition)
            continue;
        for (int row = 0; row < model->rowCount(items[i].index); row++) {
            const UModelIndex extension = model->index(row, 0, items[i].index);
            verifyPartitionHash(context, partition, directory, items[i], extension, itemsEnd, isChanged);
            if (defaultFiles != NULL)
                verifyDefaultFiles(context, partition, directory, extension, *defaultFiles);
            else if (!defaultFilesHash(model, extension).empty())
                context.verifyLater(ItemLists::CseDefaultFilesHashes, extension);
        }
    }
}

typedef std::vector<UModelIndex> Modules;

// All modules in the directory of an item, in the order of their places
static Modules modulesNextTo(const TreeModel* model, const UModelIndex & item)
{
    const UModelIndex directory = model->parent(item);
    Modules modules;
    for (int row = 0; row < model->rowCount(directory); row++) {
        const UModelIndex index = model->index(row, 0, directory);
        if (model->type(index) == Types::CpdPartition && model->subtype(index) == Subtypes::CodeCpdPartition)
            modules.push_back(index);
    }
    return modules;
}

// Compares the hash of the modules, one behind the other, with a stored one. Returns one of IntegrityResults,
// which is NotVerified when the image had too much data to hash already
static UINT8 compareHash(ParserContext & context, const Modules & modules, const UByteArray & stored)
{
    const TreeModel* model = context.model;
    UINT64 size = 0;
    for (size_t i = 0; i < modules.size(); i++)
        size += model->fullSize(modules[i]);
    if (!context.takeHashingBudget(size))
        return IntegrityResults::NotVerified;
    UByteArray data;
    for (size_t i = 0; i < modules.size(); i++)
        data += model->header(modules[i]) + model->body(modules[i]);
    return integrityResultOf(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, data) == stored);
}

// A module split over two boot partitions is in two places, which no real one that a policy covers is
static void recordBootPolicyHash(ParserContext & context, const UModelIndex & policy, const Modules & modules,
                                 const UINT8 result)
{
    const TreeModel* model = context.model;
    bool isRecorded = model->inImage(policy);
    for (size_t i = 0; i < modules.size(); i++)
        isRecorded = isRecorded && model->records(modules[i], RecordKinds::SplitItem).empty();
    if (!isRecorded)
        return;
    context.integrityGroups++;
    for (size_t i = 0; i < modules.size(); i++)
        context.addIntegrity(policy, IntegrityMechanisms::CseBootPolicyHash, TCG_HASH_ALGORITHM_ID_SHA256, result,
                             context.integrityGroups, model->base(modules[i]), model->fullSize(modules[i]));
}

static const char* const bootPolicyHashLabel = "Boot policy hash";

// The first parts of the BIOS are next to the policy, and nothing changes them while the platform runs
static void verifyIbbModules(ParserContext & context, const UModelIndex & policy, const char* name,
                             const UByteArray & stored)
{
    const Modules modules = modulesNextTo(context.model, context.model->parent(policy));
    for (size_t i = 0; i < modules.size(); i++) {
        if (context.model->name(modules[i]) != UString(name))
            continue;
        const Modules covered(1, modules[i]);
        const UINT8 result = compareHash(context, covered, stored);
        ItemInfo line;
        if (result == IntegrityResults::NotVerified)
            line.notVerified(bootPolicyHashLabel, "there is too much to hash");
        else
            line.result(bootPolicyHashLabel, result == IntegrityResults::Valid);
        context.model->addInfoLine(modules[i], line.toString());
        recordBootPolicyHash(context, policy, covered, result);
        if (result == IntegrityResults::Invalid)
            context.msgError(CpdMessages::BootPolicyHashInvalid,
                             UString("Module doesn't match its hash in the CSE boot policy"), modules[i]);
    }
}

// What the hash of the last part of the BIOS can cover: the modules of its partition, all of them or those up to
// the OBB. An image with two such partitions has the modules of the other one in front of them
static std::vector<Modules> obbCandidates(const TreeModel* model, const Modules & obb)
{
    std::vector<Modules> candidates;
    for (size_t last = 0; last < obb.size(); last++) {
        const Modules all = modulesNextTo(model, obb[last]);
        const Modules upToObb(all.begin(), std::find(all.begin(), all.end(), obb[last]) + 1);
        candidates.push_back(upToObb);
        candidates.push_back(all);
        for (size_t first = 0; first < obb.size(); first++) {
            if (first == last)
                continue;
            const Modules others = modulesNextTo(model, obb[first]);
            candidates.push_back(others);
            candidates.back().insert(candidates.back().end(), upToObb.begin(), upToObb.end());
            candidates.push_back(others);
            candidates.back().insert(candidates.back().end(), all.begin(), all.end());
        }
    }
    return candidates;
}

// The covered modules, or none when no candidate has the hash
static Modules findObbModules(ParserContext & context, const Modules & obb, const UByteArray & stored)
{
    const std::vector<Modules> candidates = obbCandidates(context.model, obb);
    for (size_t i = 0; i < candidates.size(); i++) {
        if (compareHash(context, candidates[i], stored) == IntegrityResults::Valid)
            return candidates[i];
    }
    return Modules();
}

void verifyCseBootPolicies(ParserContext & context)
{
    const TreeModel* model = context.model;
    const Modules & policies = context.itemsToVerify[ItemLists::CseBootPolicies];
    const Modules & listed = context.itemsToVerify[ItemLists::CseObbModules];
    const Modules obb(listed.begin(), listed.begin() + std::min(listed.size(), (size_t)MAX_OBB_MODULES));
    std::vector<bool> isValid(obb.size(), false);
    bool isObbHashed = false;
    for (size_t i = 0; i < policies.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UByteArray extension = extensionOf(model, policies[i]);
        CPD_EXT_BOOT_POLICY policy;
        if (!ByteReader(extension).read(0, policy))
            continue;
        if (policy.IbblHashAlgorithm == CPD_EXT_BOOT_POLICY_SHA256)
            verifyIbbModules(context, policies[i], CSE_IBBL_MODULE,
                             extension.mid(offsetof(CPD_EXT_BOOT_POLICY, IbblHash), SHA256_HASH_SIZE));
        if (policy.IbbHashAlgorithm == CPD_EXT_BOOT_POLICY_SHA256)
            verifyIbbModules(context, policies[i], CSE_IBB_MODULE,
                             extension.mid(offsetof(CPD_EXT_BOOT_POLICY, IbbHash), SHA256_HASH_SIZE));
        if (policy.ObbHashAlgorithm != CPD_EXT_BOOT_POLICY_SHA256)
            continue;
        isObbHashed = true;
        const Modules covered =
            findObbModules(context, obb, extension.mid(offsetof(CPD_EXT_BOOT_POLICY, ObbHash), SHA256_HASH_SIZE));
        if (!covered.empty())
            recordBootPolicyHash(context, policies[i], covered, IntegrityResults::Valid);
        else if (!obb.empty())
            recordBootPolicyHash(context, policies[i], obb, IntegrityResults::NotVerified);
        for (size_t j = 0; j < obb.size(); j++)
            isValid[j] = isValid[j] || std::find(covered.begin(), covered.end(), obb[j]) != covered.end();
    }
    context.leaveUnverified(policies, MAX_VERIFIED_ITEMS, "Boot policy hashes", "CSE boot policies",
                            IntegrityMechanisms::CseBootPolicyHash, TCG_HASH_ALGORITHM_ID_SHA256);

    // The covered modules can hold variables, so a hash that differs is no sign of damage
    for (size_t i = 0; i < obb.size() && isObbHashed; i++) {
        ItemInfo line;
        if (isValid[i])
            line.result(bootPolicyHashLabel, true);
        else
            line.notVerified(bootPolicyHashLabel, "it can cover data that changes in use");
        context.model->addInfoLine(obb[i], line.toString());
    }
    if (isObbHashed)
        context.leaveUnverified(listed, MAX_OBB_MODULES, bootPolicyHashLabel,
                                "modules with later parts of the BIOS");
}

void verifyCseDefaultFiles(ParserContext & context)
{
    const TreeModel* model = context.model;
    const Modules & extensions = context.itemsToVerify[ItemLists::CseDefaultFilesHashes];
    const Modules & files = context.itemsToVerify[ItemLists::CseDefaultFiles];
    std::set<std::string> hashes;
    for (size_t i = 0; i < extensions.size(); i++) {
        const std::string stored = defaultFilesHash(model, extensions[i]);
        if (stored != std::string(stored.size(), '\0'))
            hashes.insert(stored);
    }
    if (hashes.empty())
        return;

    // Both algorithms are tried, as a manifest has the hash of only one of them
    for (size_t i = 0; i < files.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UByteArray data = model->header(files[i]) + model->body(files[i]);
        const bool isHashed = context.takeHashingBudget((UINT64)data.size() * 2);
        const bool isListed = isHashed
            && (hashes.count(computedHash(std::string(SHA256_HASH_SIZE, '\0'), data)) > 0
                || hashes.count(computedHash(std::string(SHA384_HASH_SIZE, '\0'), data)) > 0);
        ItemInfo line;
        if (isListed)
            line.result(defaultFilesHashLabel, true);
        else if (isHashed)
            line.notVerified(defaultFilesHashLabel, "no manifest has this one");
        else
            line.notVerified(defaultFilesHashLabel, "there is too much to hash");
        context.model->addInfo(files[i], line.below());
    }
    context.leaveUnverified(files, MAX_VERIFIED_ITEMS, defaultFilesHashLabel, "modules with default files");
}
