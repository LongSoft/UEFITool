/* parserinvariants.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "parserinvariants.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <string>

#include "bytereader.h"
#include "records.h"
#include "resolver.h"
#include "treeitem.h"
#include "utility.h"

static UString hex(UINT64 v)
{
    return usprintf("%" PRIX64 "h", v);
}

static const TreeItem* item(const UModelIndex & index)
{
    return static_cast<const TreeItem*>(index.internalPointer());
}

// Do the bytes of part equal data at pos?
static bool same(const UByteArray & part, const UByteArray & data, UINT64 pos)
{
    if (pos + (UINT64)part.size() > (UINT64)data.size())
        return false;
    return part.isEmpty() || !memcmp(part.constData(), data.constData() + pos, (size_t)part.size());
}

UString ParserInvariants::itemPath(const UModelIndex & index)
{
    std::vector<int> rows;
    for (UModelIndex i = index; i.isValid(); i = i.parent())
        rows.push_back(i.row());
    UString out;
    for (size_t k = rows.size(); k > 0; k--)
        out += (out.isEmpty() ? UString() : UString(".")) + usprintf("%d", rows[k - 1]);
    return out.isEmpty() ? UString("-") : out;
}

std::vector<InvariantViolation> ParserInvariants::verify(const UByteArray & image)
{
    violations.clear();
    ranges.clear();
    imageData = &image;
    checkRoot(image);
    for (int i = 0; i < model->rowCount(); i++)
        checkItem(model->index(i, 0), false);
    return violations;
}

void ParserInvariants::report(const UString & rule, const UModelIndex & index, const UString & text)
{
    InvariantViolation v;
    v.rule = rule;
    v.index = index;
    v.text = text;
    violations.push_back(v);
}

// R1: a single root item that covers the whole input image with its exact bytes
void ParserInvariants::checkRoot(const UByteArray & image)
{
    if (model->rowCount() != 1) {
        report("R1-roots", UModelIndex(), usprintf("%d top-level items, expected 1", model->rowCount()));
        if (model->rowCount() == 0)
            return;
    }
    const UModelIndex root = model->index(0, 0);
    if (model->offset(root) != 0)
        report("R1-offset", root, UString("offset is ") + hex(model->offset(root)) + UString(", expected 0"));
    if ((UINT64)model->fullSize(root) != (UINT64)image.size()) {
        report(
            "R1-size", root,
            UString("size is ") + hex(model->fullSize(root)) + UString(", image is ") + hex((UINT64)image.size()));
        return;
    }
    const TreeItem* r = item(root);
    if (!same(r->header(), image, 0)
        || !same(r->body(), image, r->headerSize())
        || !same(r->tail(), image, (UINT64)r->headerSize() + r->bodySize()))
        report("R1-data", root, "bytes differ from the input image");
}

void ParserInvariants::checkItem(const UModelIndex & index, const bool removed)
{
    const TreeItem* it = item(index);
    const UModelIndex parent = index.parent();
    const bool compressed = model->compressed(index);
    const bool parentCompressed = parent.isValid() && model->compressed(parent);

    // R3: compressed flag propagates down, and a compression boundary carries the decompressed data
    if (parentCompressed && !compressed)
        report("R3-flag", index, "child of a compressed item is not marked compressed");
    if (compressed && !parentCompressed && it->hasEmptyUncompressedData())
        report("R3-boundary", index, "compressed with an uncompressed parent, but has no uncompressed data");
    if (model->holdsUnpackedData(index) && model->packing(index) == COMPRESSION_ALGORITHM_NONE)
        report("R3-packing", index, "holds unpacked data, but doesn't say how they were packed");

    // R4: every physically present range appears once, unless one item contains the other. The rest of split data
    // is an item of its own and also part of the whole
    SPLIT_ITEM_REST_RECORD restRecord = { };
    if (!removed && (!compressed || !parentCompressed) && !model->record(index, restRecord)) {
        const std::pair<UINT32, UINT32> key(model->base(index), it->fullSize());
        std::map<std::pair<UINT32, UINT32>, UModelIndex>::const_iterator found = ranges.find(key);
        if (found == ranges.end()) {
            ranges[key] = index;
        }
        else {
            bool isAncestor = false;
            for (UModelIndex i = parent; i.isValid() && !isAncestor; i = i.parent())
                isAncestor = (i == found->second);
            if (!isAncestor)
                report("R4-duplicate", index,
                       UString("range ")
                           + hex(key.first)
                           + UString("+")
                           + hex(key.second)
                           + UString(" is also item [")
                           + itemPath(found->second)
                           + UString("]"));
        }
    }

    // R5: each kind of record once, each pad file GUID once, no two pins, recovery paths or integrity records
    // alike, one reference per field and one copy of a volume per place; R6: pins only on items with fixed
    // addresses; R7: reference fields in the item, found when they resolve; R8: integrity records of bytes of the
    // image, and signature blocks in the bytes of the item with the signature
    const std::vector<ItemRecord> records = it->records();
    std::map<UINT16, UINT32> kindCounts;
    std::set<std::string> padFileGuids;
    std::set<std::string> pins;
    std::set<std::string> recoveryPaths;
    std::set<UINT32> volumeCopies;
    std::set<UINT32> referenceFields;
    std::set<std::string> integrity;
    std::set<UINT32> integrityGroups;
    std::set<std::string> signatureBlocks;
    std::set<UINT8> rootSigners;
    for (size_t i = 0; i < records.size(); i++) {
        const ItemRecord & record = records[i];
        if (record.kind == RecordKinds::PadFileGuid) {
            const UByteArray guid = record.data.left((int)sizeof(EFI_GUID));
            if (!padFileGuids.insert(std::string(guid.constData(), (size_t)guid.size())).second)
                report("R5-facts", index, "two records of one pad file GUID");
        }
        else if (record.kind == RecordKinds::Pin) {
            if (!pins.insert(std::string(record.data.constData(), (size_t)record.data.size())).second)
                report("R5-facts", index, "two pins alike");
        }
        else if (record.kind == RecordKinds::RecoveryPath) {
            if (!recoveryPaths.insert(std::string(record.data.constData(), (size_t)record.data.size())).second)
                report("R5-facts", index, "two recovery paths alike");
        }
        else if (record.kind == RecordKinds::VolumeCopy) {
            VOLUME_COPY_RECORD copyRecord = { };
            if (!ByteReader(record.data).read(0, copyRecord))
                continue;
            if (!volumeCopies.insert(copyRecord.base).second || copyRecord.base == model->base(index))
                report("R5-facts", index,
                       UString("a copy of the volume recorded twice, or the volume itself, at ")
                           + hex(copyRecord.base));
        }
        else if (record.kind == RecordKinds::Reference) {
            REFERENCE_RECORD referenceRecord = { };
            if (!ByteReader(record.data).read(0, referenceRecord))
                continue;
            if (!referenceFields.insert(referenceRecord.field).second)
                report("R5-facts", index, "two references in one field");
            if ((UINT64)referenceRecord.field + referenceRecord.width > model->fullSize(index))
                report("R7-references", index,
                       UString("a reference field runs past the item at ") + hex(referenceRecord.field));
            ReferenceTarget target;
            if (resolveReference(model, index, referenceRecord, target) == (referenceRecord.notFound != 0)) {
                UString problem(" leads to no item");
                if (referenceRecord.notFound)
                    problem = UString(" marked not found resolves");
                report("R7-references", index, UString("a reference at ") + hex(referenceRecord.field) + problem);
            }
        }
        else if (record.kind == RecordKinds::Integrity) {
            INTEGRITY_RECORD integrityRecord = { };
            if (!ByteReader(record.data).read(0, integrityRecord))
                continue;
            integrityGroups.insert(integrityRecord.group);
            if (!integrity.insert(std::string(record.data.constData(), (size_t)record.data.size())).second)
                report("R5-facts", index, "two integrity records alike");
            if ((UINT64)integrityRecord.offset + integrityRecord.size
                > (UINT64)model->fullSize(model->index(0, 0)))
                report("R8-integrity", index,
                       UString("an integrity record runs past the image at ") + hex(integrityRecord.offset));
            if (integrityRecord.size == 0
                && (integrityRecord.mechanism != IntegrityMechanisms::BootGuardObb || integrityRecord.offset != 0))
                report("R8-integrity", index,
                       UString("an integrity record of size 0 at ") + hex(integrityRecord.offset));
        }
        else if (record.kind == RecordKinds::SignatureBlock) {
            SIGNATURE_BLOCK_RECORD blockRecord = { };
            if (!ByteReader(record.data).read(0, blockRecord))
                continue;
            if (!signatureBlocks.insert(std::string(record.data.constData(), (size_t)record.data.size())).second)
                report("R5-facts", index, "two signature blocks alike");
            const UINT64 start = model->base(index);
            const UINT64 end = start + model->fullSize(index);
            const bool inItem = model->inImage(index)
                && blockRecord.offset >= start
                && (UINT64)blockRecord.offset + blockRecord.size <= end;
            if (!inItem || blockRecord.size == 0 || integrityGroups.count(blockRecord.group) == 0)
                report("R8-integrity", index,
                       UString("a signature block without bytes of the item or a signature at ")
                           + hex(blockRecord.offset));
        }
        else if (record.kind == RecordKinds::StoredHash) {
            STORED_HASH_RECORD hashRecord = { };
            if (!ByteReader(record.data).read(0, hashRecord))
                continue;
            const UINT64 end = (UINT64)hashRecord.offset + hashOf(hashRecord.algorithm, UByteArray()).size();
            if (end > model->fullSize(index))
                report("R8-integrity", index,
                       UString("a stored hash runs past the item at ") + hex(hashRecord.offset));
        }
        else if (record.kind == RecordKinds::RootCertificate) {
            ROOT_CERTIFICATE_RECORD rootRecord = { };
            if (ByteReader(record.data).read(0, rootRecord) && !rootSigners.insert(rootRecord.signer).second)
                report("R5-facts", index, "two root certificates of one signer");
        }
        else {
            kindCounts[record.kind]++;
        }
    }
    for (std::map<UINT16, UINT32>::const_iterator kind = kindCounts.begin(); kind != kindCounts.end(); ++kind) {
        if (kind->second > 1)
            report("R5-facts", index, usprintf("%u records of kind %u, expected 1", kind->second, kind->first));
    }
    if (!pins.empty() && !model->hasFixedAddress(index))
        report("R6-pins", index, "a pin on an item in data decompressed at run time");

    // R9: split data starts with the item's body and goes on with the bytes of the image at its second place
    SPLIT_ITEM_RECORD splitRecord = { };
    if (model->record(index, splitRecord)) {
        const UByteArray whole = it->uncompressedData();
        if (splitRecord.firstSize != (UINT32)it->body().size()
            || !same(it->body(), whole, 0)
            || !same(whole.mid((int)splitRecord.firstSize), *imageData, splitRecord.restBase))
            report("R9-split", index, "split data differs from its two parts in the image");
    }

    if (model->rowCount(index) > 0)
        checkChildren(index);
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        checkItem(child, removed || model->action(child) == Actions::Remove);
    }
}

// R2: children tile the parent's data (body, or uncompressed data at a compression boundary and of a split item)
void ParserInvariants::checkChildren(const UModelIndex & index)
{
    const TreeItem* it = item(index);
    SPLIT_ITEM_RECORD splitRecord = { };
    const bool boundary =
        (model->compressed(index) && !it->hasEmptyUncompressedData()) || model->record(index, splitRecord);
    const UByteArray data = boundary ? it->uncompressedData() : it->body();
    const UINT64 start = it->headerSize();
    const UINT64 end = start + (UINT64)data.size();
    const UString where = boundary ? UString("uncompressed data") : UString("body");

    std::vector<std::pair<UINT64, int>> order;
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        if (model->action(child) != Actions::Remove)
            order.push_back(std::make_pair((UINT64)model->offset(child), i));
    }
    if (!std::is_sorted(order.begin(), order.end()))
        report("R2-order", index, "children are not in offset order");
    std::stable_sort(order.begin(), order.end());

    UINT64 expected = start;
    for (size_t k = 0; k < order.size(); k++) {
        const UModelIndex child = model->index(order[k].second, 0, index);
        const TreeItem* c = item(child);
        const UINT64 offset = order[k].first;
        const UINT64 size = c->fullSize();
        const UINT64 align = c->hasEmptyAlignmentBytes() ? 0 : (UINT64)c->alignmentBytes().size();
        if (offset > expected)
            report("R2-gap", index,
                   where
                       + UString(" bytes ")
                       + hex(expected)
                       + UString("..")
                       + hex(offset - 1)
                       + UString(" are not covered, next child is [")
                       + itemPath(child)
                       + UString("]"));
        else if (offset < expected)
            report("R2-overlap", child,
                   UString("starts at ") + hex(offset) + UString(", previous child ends at ") + hex(expected));
        if (offset < start || offset + size + align > end) {
            report("R2-bounds", child,
                   UString("range ")
                       + hex(offset)
                       + UString("..")
                       + hex(offset + size + align - 1)
                       + UString(" is outside parent ")
                       + where
                       + UString(" ")
                       + hex(start)
                       + UString("..")
                       + hex(end - 1));
        }
        else {
            const UINT64 pos = offset - start;
            if (!same(c->header(), data, pos)
                || !same(c->body(), data, pos + c->headerSize())
                || !same(c->tail(), data, pos + c->headerSize() + c->bodySize()))
                report("R2-data", child,
                       UString("bytes differ from parent ") + where + UString(" at ") + hex(offset));
            else if (align && !same(c->alignmentBytes(), data, pos + size))
                report("R2-data", child, UString("alignment bytes differ from parent ") + where);
        }
        expected = std::max(expected, offset + size + align);
    }
    if (expected < end)
        report("R2-gap", index,
               where
                   + UString(" bytes ")
                   + hex(expected)
                   + UString("..")
                   + hex(end - 1)
                   + UString(" after the last child are not covered"));
}
