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
 The image has volumes for each step a build takes when it lacks room, and a list names large files for them as
 drv0 to drv9.
 With UEFITOOL_FUZZ_IMAGE set, the image the list is for is saved there.
 */

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../common/buildsession.h"
#include "../../common/changelist.h"
#include "../../common/compression/packing.h"
#include "../../common/crypto/sha2.h"
#include "../../common/ffsparser.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/formats/uefi/uefi_section.h"
#include "../../common/listresolver.h"
#include "../../common/types.h"
#include "../../common/utef/changes.h"
#include "../../common/utef/values.h"
#include "../unit/image_helpers.h"
#include "../unit/parsed_image.h"

// Longer lists only repeat what shorter ones do
static const size_t INPUT_MAX_SIZE = 0x1000;

[[noreturn]] static void fail(const char* rule, const std::string & text)
{
    fprintf(stderr, "PARSER INVARIANT VIOLATED: %s %s\n", rule, text.c_str());
    abort();
}

// Data packed with an LZMA window of a size
static std::string packedSection(const std::string & data, const UINT32 window)
{
    // The settings of nearly every vendor, and a stream that ends without a mark
    static const UINT8 USUAL_CONTEXT = 0x5D;
    static const size_t STREAM_SIZE = 0x20;
    std::string stream(STREAM_SIZE, '\0');
    stream[0] = (char)USUAL_CONTEXT;
    put(stream, 1, window, sizeof(UINT32));
    const PackedData packed = packLike(toBytes(data), COMPRESSION_ALGORITHM_LZMA, toBytes(stream));
    if (packed.bytes.isEmpty())
        fail("the image of the target can't be packed:", str(packed.problem));
    return lzmaSection(textOf(packed.bytes));
}

static std::string packedFile(const char letter, const std::string & volume, const UINT32 window)
{
    return ffsFile((UINT8)letter, EFI_FV_FILETYPE_FIRMWARE_VOLUME_IMAGE,
                   packedSection(ffsSection(EFI_SECTION_FIRMWARE_VOLUME_IMAGE, volume), window));
}

// A volume with little room. Its packed drivers E to H pack shorter in another order, as E and G have most of
// their bytes in common, and so have F and H. The files I and J hold the same bytes, too far apart for the window
static std::string volumeWithLittleRoom()
{
    static const size_t COMMON_SIZE = 0x1000;
    static const size_t OWN_SIZE = 0x80;
    static const size_t DRIVERS_SIZE = 0x7000;
    static const size_t FILES_SIZE = 0x4000;
    static const UINT32 SMALL_WINDOW = 0x1000;
    static const size_t ROOM = 0x100;
    std::vector<std::string> drivers;
    for (char letter = 'E'; letter <= 'H'; letter++) {
        const UINT32 pair = (UINT32)(letter - 'E') % 2 + 1;
        drivers.push_back(noisyDriver(letter, noiseOf(COMMON_SIZE, pair) + noiseOf(OWN_SIZE, (UINT32)letter)));
    }
    const std::string same = ffsSection(EFI_SECTION_RAW, noiseOf(COMMON_SIZE, 'I'));
    std::vector<std::string> files;
    files.push_back(ffsFile('I', EFI_FV_FILETYPE_FREEFORM, same));
    files.push_back(ffsFile('J', EFI_FV_FILETYPE_FREEFORM, same));
    std::string both = packedVolume('R', drivers, DRIVERS_SIZE);
    both.resize(ALIGN8(both.size()), '\xFF');
    return volumeAround(both + packedFile('S', ffsVolume(files, FILES_SIZE), SMALL_WINDOW), ROOM);
}

// A volume with the file A, which the packed volume has too, room, a volume of modules that are linked for their
// place, and one with little room
static std::string openedBytes()
{
    static const UINT32 MODULES_ADDRESS = 0x820000;
    static const size_t VOLUME_SIZE = 0x1000;
    static const size_t DATA_SIZE = 0x40;
    static const UINT32 LARGE_WINDOW = 0x800000;
    std::vector<std::string> files;
    files.push_back(fileWith('A', DATA_SIZE));
    files.push_back(packedFile('P', volumeOf(fileWith('A', DATA_SIZE), fileWith('B', DATA_SIZE)), LARGE_WINDOW));
    files.push_back(fileWith('D', DATA_SIZE));
    return ffsVolume(files, VOLUME_SIZE) + roomyVolumeWithModules(MODULES_ADDRESS) + volumeWithLittleRoom();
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

// What a file holds goes by its name, as an input rarely has the bytes of a whole file or section. A name like
// drv7 stands for a driver that doesn't pack, and its digit for the size
static UByteArray contentsOf(const std::string & name, const std::string & input)
{
    static const std::string DRIVER = "drv";
    static const size_t SIZE_STEP = 0x200;
    static const size_t MOST_STEPS = 0x10;
    const size_t driver = name.find(DRIVER);
    if (driver != std::string::npos && driver + DRIVER.size() < name.size()) {
        const size_t steps = (UINT8)name[driver + DRIVER.size()] % MOST_STEPS + 1;
        return toBytes(noisyDriver('N', noiseOf(steps * SIZE_STEP, 'N')));
    }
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
        files[i] = list.lines[i].bytes;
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
    if (list.hasImageSize)
        parts.push_back(std::to_string(list.imageSize));
    for (size_t i = 0; i < list.lines.size(); i++) {
        const ChangeLine & line = list.lines[i];
        parts.push_back(str(usprintf("%u", line.kind)));
        parts.push_back(itemSpecToText(line.item));
        parts.push_back(uToUtf8(line.file));
        parts.push_back(textOf(line.fileHash));
        if (line.hasFileSize)
            parts.push_back(std::to_string(line.fileSize));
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

static bool areSame(const std::vector<ImageChange> & first, const std::vector<ImageChange> & second)
{
    if (first.size() != second.size())
        return false;
    for (size_t i = 0; i < first.size(); i++) {
        if (first[i].kind != second[i].kind
            || first[i].index != second[i].index
            || first[i].bytes != second[i].bytes)
            return false;
    }
    return true;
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
    if (!again.problems.empty())
        fail("the list of changes has a problem:", textsOf(again.problems) + "\n" + textOf(writeChangeList(list)));
    if (!areSame(changes, again.changes))
        fail("the list of changes means others:", textOf(writeChangeList(list)));
}

// A list has to mean the same changes in the exchange format, whichever form it had. A name that some reader
// refuses can't stay as it is there, and names stand for what a file holds here
static void checkExchanged(const ParsedImage & image, const ChangeList & list,
                           const std::vector<ImageChange> & changes, const std::string & input)
{
    for (const ChangeLine & line : list.lines) {
        if (!line.file.isEmpty() && !canNamePayload(uToUtf8(line.file)))
            return;
    }
    const UByteArray text = writeUtefChanges(image, list, "UEFITool", "1");
    ChangeList again;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    if (!readChangeList(text, again, problems, notes))
        fail("a list in the exchange format has a problem:", textsOf(problems) + "\n" + textOf(text));
    const ResolvedList resolved = resolveChangeList(image, again, filesOf(again, input));
    if (!resolved.problems.empty())
        fail("a list in the exchange format doesn't fit:", textsOf(resolved.problems) + "\n" + textOf(text));
    if (!areSame(changes, resolved.changes))
        fail("a list in the exchange format means other changes:", textOf(text));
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
    if (!isUtefStream(toBytes(input)))
        (void)readBack(list);

    // No input can guess the hash of the image, so every hash but one of zeros stands for it
    const ParsedImage image = opened.image();
    if (!list.imageHash.isEmpty() && list.imageHash != UByteArray(list.imageHash.size(), '\0')) {
        UINT8 hash[SHA256_HASH_SIZE] = { };
        sha256(opened.bytes.constData(), (unsigned long)opened.bytes.size(), hash);
        list.imageHash = UByteArray(reinterpret_cast<const char*>(hash), sizeof(hash));
    }
    // Every size but 0 stands for the one of the image, for the same reason
    if (list.hasImageSize && list.imageSize != 0)
        list.imageSize = (UINT64)opened.bytes.size();
    const ResolvedList resolved = resolveChangeList(image, list, filesOf(list, input));
    if (!resolved.problems.empty())
        return 0;
    checkListOf(image, resolved.changes, input);
    checkExchanged(image, list, resolved.changes, input);
    const BuildOutcome outcome = tryChanges(image, resolved.changes);
    if (!outcome.image.isEmpty() && outcome.image.size() != opened.bytes.size())
        fail("a built image has another size:", str(usprintf("%Xh", (UINT32)outcome.image.size())));
    checkTree(image, resolved.changes, outcome);
    return 0;
}
