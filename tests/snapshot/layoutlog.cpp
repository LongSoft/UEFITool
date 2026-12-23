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

#include <set>
#include <string>
#include <vector>

#include "../../common/buildoutcome.h"
#include "../../common/bytereader.h"
#include "../../common/formats/phoenix/phoenix_volume.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/itemplaces.h"
#include "../../common/parserinvariants.h"
#include "../../common/records.h"
#include "../../common/resolver.h"
#include "../../common/treecomparison.h"
#include "../../common/types.h"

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
    const UModelIndex volume = model.findParentOfType(index, Types::Volume);
    VOLUME_RECORD volumeRecord = { };
    const bool hasFfsFiles = model.record(volume, volumeRecord) && volumeRecord.ffsVersion != 0;
    const bool hasPhoenixFiles =
        model.type(volume) == Types::Volume && model.subtype(volume) == Subtypes::PhoenixVolume;
    if (!hasFfsFiles && !hasPhoenixFiles)
        return false;
    // Files of older Phoenix firmware can only be replaced
    const bool isReplaced = step.operation != Operations::Remove && step.operation != Operations::Double;
    if (isPhoenixFile(&model, index) && !isReplaced)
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

static ItemChanges changesOf(const TreeModel & model, const LayoutStep & step)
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
    UByteArray newBody = body;
    // A shrunk body keeps its first and last quarters, so that what ends an item still does, such as the jump
    // of a reset vector at the end of a volume
    const int half = body.size() / 2;
    if (step.operation == Operations::Shrink)
        newBody = body.left(half / 2) + body.right(half - half / 2);
    else
        newBody += UByteArray((int)GROWTHS[step.operation], 'Z');
    const ItemReplacement replacement = { step.item, newBody, true };
    changes.replacements.push_back(replacement);
    return changes;
}

static const char* refusalName(const UINT8 kind)
{
    switch (kind) {
        case RefusalKinds::Build:      return "build";
        case RefusalKinds::NotParsed:  return "not-parsed";
        case RefusalKinds::OtherTree:  return "tree";
        case RefusalKinds::NewMessage: return "message";
        case RefusalKinds::NotLinked:  return "not-linked";
        case RefusalKinds::Container:  return "container";
        default:                       return "capsule";
    }
}

// What a user would be told about a build: the kinds of refusals, each once, and the risks of the questions
static void dumpOutcome(std::ostream & out, const std::vector<BuildRefusal> & refusals,
                        const std::vector<BuildQuestion> & questions)
{
    out << "outcome";
    if (refusals.empty() && questions.empty())
        out << " clean";
    std::set<UINT8> kinds;
    for (size_t i = 0; i < refusals.size(); i++)
        kinds.insert(refusals[i].kind);
    if (!kinds.empty())
        out << " refused";
    for (std::set<UINT8>::const_iterator kind = kinds.begin(); kind != kinds.end(); ++kind)
        out << ' ' << refusalName(*kind);
    if (!questions.empty())
        out << " asks";
    for (size_t i = 0; i < questions.size(); i++)
        out << ' ' << str(riskName(questions[i].risk));
    out << '\n';
}

// The risks that the effects of a build stand for, for a check of the questions
static void dumpEffects(std::ostream & out, const std::vector<BuildEffect> & effects)
{
    std::set<UINT8> risks;
    for (size_t i = 0; i < effects.size(); i++) {
        switch (effects[i].kind) {
            case BuildEffectKinds::BreaksHash:    risks.insert(RiskKinds::BrokenHash); break;
            case BuildEffectKinds::MayBreakHash:  risks.insert(RiskKinds::UnverifiedHash); break;
            case BuildEffectKinds::RecoveryPath:  risks.insert(RiskKinds::Recovery); break;
            case BuildEffectKinds::OtherTarget:   risks.insert(RiskKinds::MovedTarget); break;
            case BuildEffectKinds::WrongChecksum: risks.insert(RiskKinds::WrongChecksum); break;
        }
    }
    if (risks.empty())
        return;
    out << "effects";
    for (std::set<UINT8>::const_iterator risk = risks.begin(); risk != risks.end(); ++risk)
        out << ' ' << str(riskName(*risk));
    out << '\n';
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
                     const LayoutStep & step)
{
    const char* const kind = step.isFile ? "file" : "section";
    const char* const where = step.isPacked ? " in packed data" : " in the image";
    out << "# " << operationName(step.operation) << " [" << path(step.item) << "] " << kind << where << '\n';
    const ItemChanges changes = changesOf(image.model, step);
    FfsBuilder builder(&image.model);
    UByteArray built;
    const ReplaceResult result = builder.build(image.model.index(0, 0), changes, built);
    std::vector<BuildRefusal> refusals = refusalsBefore(image.model, changes);
    if (result.error != ReplaceErrors::None) {
        dumpFailure(out, builder, result);
        refusals.push_back(refusalOf(image.model, changes, result, builder.log()));
        dumpOutcome(out, refusals, std::vector<BuildQuestion>());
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
    TreeComparison comparison(image.model, newModel, changes);
    const std::vector<TreeDifference> differences = comparison.find();
    if (comparison.inserted(0).isValid())
        out << "copy [" << path(comparison.inserted(0)) << "]\n";
    for (size_t i = 0; i < differences.size(); i++)
        out
            << "problem ["
            << path(differences[i].before)
            << "] now ["
            << path(differences[i].after)
            << "] "
            << esc(str(differences[i].text))
            << '\n';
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
    dumpEffects(out, effects);
    const BuildOutcome outcome = judgeBuild(image, changed, changes, log);
    refusals.insert(refusals.end(), outcome.refusals.begin(), outcome.refusals.end());
    for (size_t i = 0; i < outcome.notes.size(); i++)
        out << "note [" << path(outcome.notes[i].index) << "] " << esc(str(outcome.notes[i].text)) << '\n';
    dumpOutcome(out, refusals, outcome.questions);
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
        LayoutStep step = { (UINT8)(number / PLACES), (number & 1) != 0, (number & 2) != 0, UModelIndex() };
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
