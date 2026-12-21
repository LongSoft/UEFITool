/* layoutlog.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Items of an image replaced, and what that changes.
 */

#include "layoutlog.h"

#include <algorithm>
#include <string>
#include <vector>

#include "../../common/bytereader.h"
#include "../../common/formats/hp/hp_version_block.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_pe.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/itemplaces.h"
#include "../../common/parserinvariants.h"
#include "../../common/rebaseimage.h"
#include "../../common/records.h"
#include "../../common/resolver.h"
#include "../../common/types.h"
#include "../../common/utility.h"

// Differences behind the first few say nothing new
static const size_t MAX_PROBLEMS = 20;

namespace {

namespace Operations {
enum : UINT8 { GrowByte, GrowFile, GrowPage, Shrink, Remove, Double, Count };
}

static const UINT32 GROWTHS[] = { 1, 8, 0x1000 }; // In bytes, for the first operations

// What one build does
struct LayoutStep {
    UINT8 operation;
    bool isPacked;
    bool isFile;
    UModelIndex item;
    UByteArray newBody;
};

// Compares the trees from before and after a step. The room between files is the builder's to arrange
class LayoutComparison {
public:
    LayoutComparison(const TreeModel & before, const TreeModel & after, const LayoutStep & layoutStep)
        : oldModel(before),
          newModel(after),
          step(layoutStep),
          oldPlaces(&before)
    { }
    std::vector<std::string> find();
    UModelIndex copyOfItem() const { return copy; }

private:
    const TreeModel & oldModel;
    const TreeModel & newModel;
    const LayoutStep & step;
    ItemPlaces oldPlaces;
    std::vector<std::string> problems;
    UModelIndex copy; // Of a doubled item, in the new tree

    void add(const UModelIndex & oldItem, const UModelIndex & newItem, const std::string & text);
    void compareChildren(const UModelIndex & oldParent, const UModelIndex & newParent);
    void compareItems(const UModelIndex & oldItem, const UModelIndex & newItem);
    bool hasBody(const UModelIndex & oldItem, const UModelIndex & newItem, const UByteArray & expected);
    void compareBodies(const UModelIndex & oldItem, const UModelIndex & newItem, const UByteArray & expected);
    void comparePins(const UModelIndex & index);
};

} // namespace

static const char* operationName(const UINT8 operation)
{
    switch (operation) {
        case Operations::GrowByte: return "grow by 1h";
        case Operations::GrowFile: return "grow by 8h";
        case Operations::GrowPage: return "grow by 1000h";
        case Operations::Shrink:   return "shrink";
        case Operations::Remove:   return "remove";
        default:                   return "double";
    }
}

static bool isIn(const TreeModel & model, const UModelIndex & index, const UModelIndex & holder)
{
    UModelIndex item = index;
    while (item.isValid() && item != holder)
        item = model.parent(item);
    return item.isValid();
}

static bool isRoom(const TreeModel & model, const UModelIndex & index)
{
    const UINT8 type = model.type(index);
    const UByteArray body = model.body(index);
    const bool isPadFile = type == Types::File && model.subtype(index) == EFI_FV_FILETYPE_PAD;
    const bool isEmpty = isUniformByte(body, ERASED_BYTE) || isUniformByte(body, (UINT8)~ERASED_BYTE);
    return type == Types::FreeSpace || (isPadFile && isEmpty);
}

// The parser puts the pieces of data it doesn't understand into an item of their own, unless they are all that
// their parent holds. So it is the pieces that are compared, wherever they are
static void addContent(const TreeModel & model, const UModelIndex & parent, std::vector<UModelIndex> & items)
{
    for (int i = 0; i < model.rowCount(parent); i++) {
        const UModelIndex item = model.index(i, 0, parent);
        if (model.type(item) == Types::Padding && model.rowCount(item) > 0)
            addContent(model, item, items);
        else if (!isRoom(model, item))
            items.push_back(item);
    }
}

static std::vector<UModelIndex> contentOf(const TreeModel & model, const UModelIndex & parent)
{
    std::vector<UModelIndex> items;
    addContent(model, parent, items);
    return items;
}

void LayoutComparison::add(const UModelIndex & oldItem, const UModelIndex & newItem, const std::string & text)
{
    problems.push_back("[" + path(oldItem) + "] now [" + path(newItem) + "] " + text);
}

// Code that runs in place has other addresses in it when it moved, in its volume or with it
// An image with nothing to relocate only states another base. The parser has a message for a wrong one
static bool hasOtherBaseOnly(const UByteArray & left, const UByteArray & right)
{
    const int from = (int)offsetof(EFI_IMAGE_TE_HEADER, ImageBase);
    const int to = from + (int)sizeof(UINT64);
    return left.size() == right.size() && left.left(from) == right.left(from) && left.mid(to) == right.mid(to);
}

// The block ends with a checksum over its volume
static bool hasOtherChecksumOnly(const UByteArray & left, const UByteArray & right)
{
    const int size = (int)offsetof(HP_VERSION_BLOCK, Checksum);
    return left.size() == right.size() && left.left(size) == right.left(size);
}

bool LayoutComparison::hasBody(const UModelIndex & oldItem, const UModelIndex & newItem,
                               const UByteArray & expected)
{
    const UByteArray found = newModel.body(newItem);
    if (oldModel.type(oldItem) == Types::HpVersionBlock)
        return found == expected || hasOtherChecksumOnly(expected, found);
    const UINT8 subtype = oldModel.subtype(oldItem);
    const bool isCode =
        oldModel.type(oldItem) == Types::Section && (subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE);
    if (!isCode)
        return found == expected;
    const UINT32 inImage = newModel.base(newItem) - oldModel.base(oldItem);
    const UINT32 inVolume = inImage
        - newModel.base(newModel.findParentOfType(newItem, Types::Volume))
        + oldModel.base(oldModel.findParentOfType(oldItem, Types::Volume));
    // Code linked for its place has to be linked for the new one, where it can be
    const UINT8 scope = oldPlaces.scopeOf(oldItem);
    UINT32 distance = 0;
    if (scope == LinkScopes::Image)
        distance = inImage;
    else if (scope == LinkScopes::Volume)
        distance = inVolume;
    UByteArray relinked = expected;
    if (distance != 0 && rebaseImage(relinked, distance))
        return relinked == found;
    if (found == expected)
        return true;
    const UINT32 distances[] = { inImage, inVolume };
    for (size_t i = 0; i < 2; i++) {
        UByteArray linked = expected;
        if (rebaseImage(linked, distances[i]) && linked == found)
            return true;
    }
    return subtype == EFI_SECTION_TE && hasOtherBaseOnly(expected, found);
}

void LayoutComparison::compareBodies(const UModelIndex & oldItem, const UModelIndex & newItem,
                                     const UByteArray & expected)
{
    if (!hasBody(oldItem, newItem, expected))
        add(oldItem, newItem, "has another body, at " + hex(newModel.base(newItem)));
}

void LayoutComparison::compareItems(const UModelIndex & oldItem, const UModelIndex & newItem)
{
    if (oldModel.type(oldItem) != newModel.type(newItem)
        || oldModel.subtype(oldItem) != newModel.subtype(newItem)
        || oldModel.name(oldItem) != newModel.name(newItem)) {
        add(oldItem, newItem, "is of another kind");
        return;
    }
    if (oldItem == step.item && !step.newBody.isEmpty()) {
        compareBodies(oldItem, newItem, step.newBody);
        return;
    }
    // The parser keeps the used space a volume states only where the files end
    const bool hadUsedSpace = !oldModel.records(oldItem, RecordKinds::VolumeUsedSpace).empty();
    if (hadUsedSpace && newModel.records(newItem, RecordKinds::VolumeUsedSpace).empty())
        add(oldItem, newItem, "states another used space than its files take");
    const bool holdsChange = isIn(oldModel, step.item, oldItem);
    const bool hasSameHeader = oldModel.header(oldItem) == newModel.header(newItem);
    if (!holdsChange && hasSameHeader && hasBody(oldItem, newItem, oldModel.body(oldItem)))
        return;
    if (oldModel.rowCount(oldItem) == 0 && newModel.rowCount(newItem) == 0) {
        compareBodies(oldItem, newItem, oldModel.body(oldItem));
        if (oldModel.header(oldItem) != newModel.header(newItem))
            add(oldItem, newItem, "has another header");
        return;
    }
    compareChildren(oldItem, newItem);
}

void LayoutComparison::compareChildren(const UModelIndex & oldParent, const UModelIndex & newParent)
{
    std::vector<UModelIndex> expected = contentOf(oldModel, oldParent);
    const std::vector<UModelIndex> found = contentOf(newModel, newParent);
    const std::vector<UModelIndex>::iterator changed = std::find(expected.begin(), expected.end(), step.item);
    if (changed != expected.end() && step.operation == Operations::Remove)
        expected.erase(changed);
    else if (changed != expected.end() && step.operation == Operations::Double) {
        // The copy goes behind the item
        const size_t copyPlace = (size_t)(changed - expected.begin()) + 1;
        expected.insert(changed, step.item);
        if (copyPlace < found.size())
            copy = found[copyPlace];
    }
    if (expected.size() != found.size())
        add(oldParent, newParent,
            "has " + std::to_string(found.size()) + " items, not " + std::to_string(expected.size()));
    for (size_t i = 0; i < std::min(expected.size(), found.size()) && problems.size() < MAX_PROBLEMS; i++)
        compareItems(expected[i], found[i]);
}

static bool hasFixedPlace(const TreeModel & model, const UModelIndex & index)
{
    const std::vector<ItemRecord> pins = model.records(index, RecordKinds::Pin);
    for (size_t i = 0; i < pins.size(); i++) {
        PIN_RECORD pinRecord = { };
        if (ByteReader(pins[i].data).read(0, pinRecord) && pinRecord.reason != PinReasons::RunsInPlace)
            return true;
    }
    return false;
}

// Looks the items that must not move up by their places
void LayoutComparison::comparePins(const UModelIndex & index)
{
    if (!oldModel.inImage(index))
        return;
    if (hasFixedPlace(oldModel, index) && !isIn(oldModel, index, step.item)) {
        UModelIndex found = newModel.findByBase(oldModel.base(index));
        while (found.isValid()
               && newModel.base(found) == oldModel.base(index)
               && (newModel.type(found) != oldModel.type(index)
                   || newModel.subtype(found) != oldModel.subtype(index)))
            found = newModel.parent(found);
        if (!found.isValid() || newModel.base(found) != oldModel.base(index))
            add(index, found, "has to stay at " + hex(oldModel.base(index)) + ", and isn't there");
    }
    for (int i = 0; i < oldModel.rowCount(index); i++)
        comparePins(oldModel.index(i, 0, index));
}

std::vector<std::string> LayoutComparison::find()
{
    compareChildren(UModelIndex(), UModelIndex());
    comparePins(oldModel.index(0, 0));
    if (problems.size() > MAX_PROBLEMS)
        problems.resize(MAX_PROBLEMS);
    return problems;
}

// Whether the item can be taken for a step. One without items in it takes more bytes at its end, and raw data less
static bool fitsStep(const TreeModel & model, ItemPlaces & places, const UModelIndex & index,
                     const LayoutStep & step)
{
    const UINT8 type = model.type(index);
    const UINT8 subtype = model.subtype(index);
    const bool isLeaf = model.rowCount(index) == 0 && model.bodySize(index) > 0;
    const UINT8 wantedType = step.isFile ? Types::File : Types::Section;
    if (type != wantedType || model.inImage(index) == step.isPacked)
        return false;
    VOLUME_RECORD volumeRecord = { };
    if (!model.record(model.findParentOfType(index, Types::Volume), volumeRecord) || volumeRecord.ffsVersion == 0)
        return false;
    if (step.isFile && (subtype == EFI_FV_FILETYPE_PAD || model.type(model.parent(index)) != Types::Volume))
        return false;
    // The header of a file can say that its data has a checksum, so it needs some
    const bool isOnlySection = !step.isFile && model.rowCount(model.parent(index)) == 1;
    if (step.operation == Operations::Remove && isOnlySection)
        return false;
    if (step.operation == Operations::Remove || step.operation == Operations::Double)
        return places.stayReason(index).reason == StayReasons::None;
    bool isRaw = subtype == EFI_SECTION_RAW;
    if (step.isFile)
        isRaw = subtype == EFI_FV_FILETYPE_RAW || subtype == EFI_FV_FILETYPE_FREEFORM;
    if (step.operation == Operations::Shrink)
        return isLeaf && isRaw && model.bodySize(index) > sizeof(EFI_GUID);
    return isLeaf && (isRaw || subtype == EFI_SECTION_PE32 || subtype == EFI_SECTION_TE);
}

static void collectItemsFor(const TreeModel & model, ItemPlaces & places, const UModelIndex & index,
                            const LayoutStep & step, std::vector<UModelIndex> & items)
{
    SPLIT_ITEM_RECORD splitRecord = { };
    if (model.action(index) == Actions::Remove || model.record(index, splitRecord))
        return;
    if (fitsStep(model, places, index, step))
        items.push_back(index);
    for (int i = 0; i < model.rowCount(index); i++)
        collectItemsFor(model, places, model.index(i, 0, index), step, items);
}

static ItemChanges changesOf(const TreeModel & model, LayoutStep & step)
{
    ItemChanges changes;
    if (step.operation == Operations::Remove) {
        changes.removals.push_back(step.item);
        return changes;
    }
    if (step.operation == Operations::Double) {
        const ItemInsertion insertion = { step.item, InsertPlaces::Behind, model.full(step.item) };
        changes.insertions.push_back(insertion);
        return changes;
    }
    const UByteArray body = model.body(step.item);
    step.newBody = body;
    // A shrunk body keeps its first and last quarters, so that what ends an item still does, such as the jump
    // of a reset vector at the end of a volume
    const int half = body.size() / 2;
    if (step.operation == Operations::Shrink)
        step.newBody = body.left(half / 2) + body.right(half - half / 2);
    else
        step.newBody += UByteArray((int)GROWTHS[step.operation], 'Z');
    const ItemReplacement replacement = { step.item, step.newBody, true };
    changes.replacements.push_back(replacement);
    return changes;
}

static void dumpFailure(std::ostream & out, const FfsBuilder & builder, const ReplaceResult & result)
{
    out << "error " << (unsigned)result.error << " missing " << hex(result.missing) << '\n';
    const std::vector<BuildLogEntry> log = builder.log();
    for (size_t i = 0; i < log.size(); i++) {
        const bool isBlocker = result.blockedBy.isValid() && log[i].index == result.blockedBy;
        if (log[i].result == BuildResults::Failed || (isBlocker && log[i].result == BuildResults::Stays))
            out << buildLogLine(log[i]);
    }
}

// How many references lead into an item. In other bytes their target can lie elsewhere
static size_t countReferencesInto(const TreeModel & model, const UModelIndex & index, const UModelIndex & target)
{
    size_t count = 0;
    const std::vector<ItemRecord> records = model.records(index, RecordKinds::Reference);
    for (size_t i = 0; i < records.size(); i++) {
        REFERENCE_RECORD reference = { };
        ReferenceTarget found = { };
        if (ByteReader(records[i].data).read(0, reference)
            && resolveReference(&model, index, reference, found)
            && isIn(model, found.item, target))
            count += 1;
    }
    for (int i = 0; i < model.rowCount(index); i++)
        count += countReferencesInto(model, model.index(i, 0, index), target);
    return count;
}

static void dumpStep(std::ostream & out, const ParsedImage & image, const ParseOptions & options,
                     LayoutStep & step)
{
    const char* const kind = step.isFile ? "file" : "section";
    const char* const where = step.isPacked ? " in packed data" : " in the image";
    out << "# " << operationName(step.operation) << " [" << path(step.item) << "] " << kind << where << '\n';
    const ItemChanges changes = changesOf(image.model, step);
    FfsBuilder builder(&image.model);
    UByteArray built;
    const ReplaceResult result = builder.build(image.model.index(0, 0), changes, built);
    if (result.error != ReplaceErrors::None) {
        dumpFailure(out, builder, result);
        return;
    }
    size_t counts[BuildResults::Unchanged + 1] = { 0 };
    const std::vector<BuildLogEntry> log = builder.log();
    for (size_t i = 0; i < log.size(); i++)
        counts[log[i].result] += 1;
    out
        << "built moved="
        << counts[BuildResults::Moved]
        << " linked="
        << counts[BuildResults::Linked]
        << " notLinked="
        << counts[BuildResults::NotLinked]
        << " grown="
        << counts[BuildResults::Grown]
        << '\n';
    if (built.size() != image.bytes.size())
        out << "problem size " << hex((UINT64)built.size()) << ", was " << hex((UINT64)image.bytes.size()) << '\n';

    TreeModel newModel;
    FfsParser parser(&newModel);
    (void)parseImage(parser, options, built);
    LayoutComparison comparison(image.model, newModel, step);
    const std::vector<std::string> problems = comparison.find();
    if (comparison.copyOfItem().isValid())
        out << "copy [" << path(comparison.copyOfItem()) << "]\n";
    for (size_t i = 0; i < problems.size(); i++)
        out << "problem " << problems[i] << '\n';
    const std::vector<InvariantViolation> broken = ParserInvariants(&newModel).verify(built);
    for (size_t i = 0; i < broken.size(); i++)
        out << "problem now [" << path(broken[i].index) << "] " << esc(str(broken[i].text)) << '\n';
    const std::vector<Message> messages = parser.getMessages();
    const ParsedImage changed = { built, newModel, messages };
    const std::vector<BuildEffect> effects = effectsOf(image, changed);
    size_t expected = countReferencesInto(image.model, image.model.index(0, 0), step.item);
    for (size_t i = 0; i < effects.size(); i++) {
        const bool isTarget = effects[i].kind == BuildEffectKinds::OtherTarget;
        if (isTarget && expected > 0)
            expected -= 1;
        else if (isTarget)
            out << "problem [" << path(effects[i].index) << "] " << esc(str(effects[i].text)) << '\n';
        else if (effects[i].kind == BuildEffectKinds::NewMessage)
            out << "message [" << path(effects[i].index) << "] " << esc(str(effects[i].text)) << '\n';
    }
}

void dumpLayouts(std::ostream & out, const ParsedImage & image, const ParseOptions & options, const size_t count)
{
    static const size_t PLACES = 4; // Files and sections, in the image and in packed data
    static const size_t ALL_STEPS = Operations::Count * PLACES;
    static const size_t STRIDE = 7;  // Shares no divisor with the number of steps, so every step comes up once
    static const size_t SPREAD = 31; // A prime, so that images take items from all over their lists
    const size_t seed =
        (size_t)image.bytes.size() / 0x1000 + (size_t)image.model.rowCount(image.model.index(0, 0));
    ItemPlaces places(&image.model);
    for (size_t i = 0, done = 0; i < ALL_STEPS && done < count; i++) {
        const size_t number = (seed + i * STRIDE) % ALL_STEPS;
        LayoutStep step = { (UINT8)(number / PLACES), (number & 1) != 0, (number & 2) != 0, UModelIndex(),
                            UByteArray() };
        std::vector<UModelIndex> items;
        collectItemsFor(image.model, places, image.model.index(0, 0), step, items);
        if (items.empty())
            continue;
        step.item = items[(seed + number) * SPREAD % items.size()];
        dumpStep(out, image, options, step);
        done++;
    }
    out << "done\n";
}
