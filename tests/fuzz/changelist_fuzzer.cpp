/* changelist_fuzzer.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 libFuzzer target: reads the input as a list of changes to one small image, and tries the changes if every line
 fits the image. It aborts when a list that was read doesn't read back as the same, when the list made of its
 changes doesn't mean the same ones, when a built image isn't as large as the opened one, or when the outcome
 names a difference that is a fault of the builder.
 With UEFITOOL_FUZZ_IMAGE set, the image the list is for is saved there.
 */

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../common/buildsession.h"
#include "../../common/changelist.h"
#include "../../common/crypto/sha2.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/listresolver.h"
#include "../../common/third-party/LZMA/LzmaCompress.h"
#include "../../common/types.h"
#include "../unit/image_helpers.h"
#include "../unit/parsed_image.h"

// Longer lists only repeat what shorter ones do
static const size_t INPUT_MAX_SIZE = 0x1000;

[[noreturn]] static void fail(const char* rule, const std::string & text)
{
    fprintf(stderr, "PARSER INVARIANT VIOLATED: %s %s\n", rule, text.c_str());
    abort();
}

static std::string packedSection(const std::string & data)
{
    // Room for data that packing makes longer
    static const size_t EXTRA_SIZE = 0x100;
    std::vector<UINT8> stream(data.size() * 2 + EXTRA_SIZE);
    UINT32 size = (UINT32)stream.size();
    if (LzmaCompress(reinterpret_cast<const UINT8*>(data.data()), (UINT32)data.size(), stream.data(), &size,
                     (UINT32)stream.size())
        != U_SUCCESS)
        fail("the image of the target", "can't be packed");
    return lzmaSection(std::string(reinterpret_cast<const char*>(stream.data()), size));
}

// A volume with the file A, which the packed volume has too, room, and a volume of modules that are linked for
// their place
static std::string openedBytes()
{
    static const UINT32 MODULES_ADDRESS = 0x820000;
    static const size_t VOLUME_SIZE = 0x1000;
    static const size_t DATA_SIZE = 0x40;
    const std::string inner = volumeOf(fileWith('A', DATA_SIZE), fileWith('B', DATA_SIZE));
    std::vector<std::string> files;
    files.push_back(fileWith('A', DATA_SIZE));
    files.push_back(ffsFile('P', EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                            packedSection(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, inner))));
    files.push_back(fileWith('D', DATA_SIZE));
    return ffsVolume(files, VOLUME_SIZE) + roomyVolumeWithModules(MODULES_ADDRESS);
}

// The image all lists are for, parsed once
struct OpenedImage {
    UByteArray bytes;
    TreeModel model;
    std::vector<Message> messages;

    OpenedImage() : bytes(toBytes(openedBytes()))
    {
        FfsParser parser(&model);
        if (parser.parse(bytes) != U_SUCCESS)
            fail("the image of the target", "can't be parsed");
        messages = parser.getMessages();
    }
    ParsedImage image() const
    {
        const ParsedImage parsed = { bytes, model, messages };
        return parsed;
    }
};

// What a file holds goes by its name, as an input rarely has the bytes of a whole file or section
static UByteArray contentsOf(const std::string & name, const std::string & input)
{
    const std::string raw = ffsSection(EFI_SECTION_RAW, input);
    if (name.find("ffs") != std::string::npos)
        return toBytes(ffsFile('Q', EFI_FV_FILETYPE_FREEFORM, raw));
    if (name.find("sct") != std::string::npos)
        return toBytes(raw);
    return toBytes(input);
}

static std::vector<UByteArray> filesOf(const ChangeList & list, const std::string & input)
{
    std::vector<UByteArray> files(list.lines.size());
    for (size_t i = 0; i < files.size(); i++) {
        if (!list.lines[i].file.isEmpty())
            files[i] = contentsOf(uToUtf8(list.lines[i].file), input);
    }
    return files;
}

static std::string textsOf(const std::vector<ListRemark> & remarks)
{
    std::string text;
    for (size_t i = 0; i < remarks.size(); i++)
        text += str(remarks[i].text) + "; ";
    return text;
}

// All that a list says, but for the numbers of its lines
static std::vector<std::string> partsOf(const ChangeList & list)
{
    std::vector<std::string> parts(1, textOf(list.imageHash));
    for (size_t i = 0; i < list.lines.size(); i++) {
        const ChangeLine & line = list.lines[i];
        parts.push_back(str(usprintf("%u", line.kind)));
        parts.push_back(itemSpecToText(line.item));
        parts.push_back(uToUtf8(line.file));
        for (size_t j = 0; j < line.patches.size(); j++)
            parts.push_back(patchToText(line.patches[j]));
    }
    return parts;
}

static ChangeList readBack(const ChangeList & list)
{
    const UByteArray text = writeChangeList(list);
    ChangeList again;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    if (!readChangeList(text, again, problems, notes))
        fail("a written list has a problem:", textsOf(problems) + "\n" + textOf(text));
    if (partsOf(list) != partsOf(again))
        fail("a written list reads back as another:", textOf(text));
    return again;
}

// The list made of changes has to mean the same changes. Those of patches have no file, which a line needs
static void checkListOf(const ParsedImage & image, const std::vector<ImageChange> & changes,
                        const std::string & input)
{
    for (size_t i = 0; i < changes.size(); i++) {
        if (changes[i].source.isEmpty() && !changes[i].bytes.isEmpty())
            return;
    }
    const ChangeList list = readBack(changeListOf(image, changes));
    const ResolvedList again = resolveChangeList(image, list, filesOf(list, input));
    if (!again.problems.empty() || again.changes.size() != changes.size())
        fail("the list of changes has a problem:", textsOf(again.problems) + "\n" + textOf(writeChangeList(list)));
    for (size_t i = 0; i < changes.size(); i++) {
        const ImageChange & change = again.changes[i];
        if (change.kind != changes[i].kind || change.index != changes[i].index || change.bytes != changes[i].bytes)
            fail("the list of changes means others:", textOf(writeChangeList(list)));
    }
}

// The session takes only whole files and sections, so a build has to put them where they belong. Only new bytes
// for other items, and new bodies, can read as something else
static void checkTree(const ParsedImage & image, const std::vector<ImageChange> & changes,
                      const BuildOutcome & outcome)
{
    for (size_t i = 0; i < outcome.refusals.size(); i++) {
        const BuildRefusal & refusal = outcome.refusals[i];
        bool isExplained = refusal.kind != RefusalKinds::OtherTree;
        for (size_t k = 0; k < changes.size() && !isExplained; k++) {
            const UINT8 type = image.model.type(changes[k].index);
            const bool isWhole = type == Types::File || type == Types::Section;
            const bool canReadOtherwise = changes[k].kind == ChangeKinds::ReplaceBody
                || (changes[k].kind == ChangeKinds::Replace && !isWhole);
            isExplained = canReadOtherwise && changes[k].index == refusal.tried.index;
        }
        if (!isExplained)
            fail("a build doesn't do what its changes say:", str(refusal.tried.text));
    }
}

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t size)
{
    static const OpenedImage opened;
    if (const char* path = getenv("UEFITOOL_FUZZ_IMAGE")) {
        if (FILE* f = fopen(path, "wb")) {
            fwrite(opened.bytes.constData(), 1, (size_t)opened.bytes.size(), f);
            fclose(f);
        }
    }
    if (size > INPUT_MAX_SIZE)
        return 0;

    const std::string input(reinterpret_cast<const char*>(data), size);
    ChangeList list;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    if (!readChangeList(toBytes(input), list, problems, notes))
        return 0;
    (void)readBack(list);

    // No input can guess the hash of the image, so every hash but one of zeros stands for it
    const ParsedImage image = opened.image();
    if (!list.imageHash.isEmpty() && list.imageHash != UByteArray(list.imageHash.size(), '\0')) {
        UINT8 hash[SHA256_HASH_SIZE] = { };
        sha256(opened.bytes.constData(), (unsigned long)opened.bytes.size(), hash);
        list.imageHash = UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
    }
    const ResolvedList resolved = resolveChangeList(image, list, filesOf(list, input));
    if (!resolved.problems.empty())
        return 0;
    checkListOf(image, resolved.changes, input);
    const BuildOutcome outcome = tryChanges(image, resolved.changes);
    if (!outcome.image.isEmpty() && outcome.image.size() != opened.bytes.size())
        fail("a built image has another size:", str(usprintf("%Xh", (UINT32)outcome.image.size())));
    checkTree(image, resolved.changes, outcome);
    return 0;
}
