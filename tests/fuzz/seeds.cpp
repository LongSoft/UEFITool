/* seeds.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Writes fuzzing seeds out of firmware images. For the whole-image target, these are small items of every format
 (volumes, capsules, microcode, ...), as the parser finds most of them on its own in a raw area. For the wrapped
 targets, they are the inputs the wrappers in fuzz_common.h expect.
 Usage: uefitool_seeds -o dir [--target t] [--max-size bytes] [--per-type count] image...
 */

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <string>

#include "../../common/basetypes.h"
#include "../../common/ubytearray.h"
#include "../../common/treemodel.h"
#include "../../common/treeitem.h"
#include "../../common/ffsparser.h"
#include "../../common/types.h"
#include "../../common/utility.h"
#include "fuzz_common.h"

enum SeedTarget { ImageTarget, NvramTarget, MeTarget, FitTarget };

// What the seeds are limited by, and what was written
struct SeedOutput {
    std::string dir;
    size_t maxSize;
    int maxPerType;
    std::set<UINT32> seen;
    std::map<UINT8, int> written;
    int total;
    int notWritten;
};

static bool hasChildOfType(const TreeModel & model, const UModelIndex & index, UINT8 type)
{
    return model.rowCount(index) > 0 && model.type(model.index(0, 0, index)) == type;
}

// What holds items of other formats, and is no format that needs seeds of its own
static bool isFrame(const UINT8 type)
{
    switch (type) {
        case Types::Root:
        case Types::Image:
        case Types::Region:
        case Types::Padding:
        case Types::File:
        case Types::Section:
        case Types::FreeSpace: return true;
        default:               return false;
    }
}

// An item of a format, and not a part of one, such as an entry of a store
static bool isWholeFormat(const TreeModel & model, const UModelIndex & index)
{
    if (isFrame(model.type(index)))
        return false;
    const UModelIndex parent = model.parent(index);
    if (!parent.isValid())
        return true;
    const UINT8 parentType = model.type(parent);
    return isFrame(parentType) || parentType == Types::Volume || parentType == Types::Capsule;
}

// The seed for the target that the item gives, or nothing
static UByteArray seedOf(const TreeModel & model, const UModelIndex & index, SeedTarget target)
{
    const UINT8 type = model.type(index);
    const UINT8 subtype = model.subtype(index);
    switch (target) {
        case ImageTarget:
            if (isWholeFormat(model, index))
                return static_cast<const TreeItem*>(index.internalPointer())->full();
            break;
        case NvramTarget:
            if (type == Types::Volume && subtype == Subtypes::NvramVolume)
                return UByteArray(1, '\0') + model.body(index);
            if (hasChildOfType(model, index, Types::NvarEntry))
                return UByteArray(1, '\x01') + model.body(index);
            break;
        case MeTarget:
            if (type == Types::Region && subtype == Subtypes::MeRegion)
                return model.body(index);
            break;
        default: break;
    }
    return UByteArray();
}

static void writeSeed(SeedOutput & output, const UByteArray & seed, const UINT8 type, const char* kind)
{
    if (seed.isEmpty() || (size_t)seed.size() > output.maxSize || output.written[type] >= output.maxPerType)
        return;
    const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const Bytef*>(seed.constData()), (uInt)seed.size());
    if (!output.seen.insert(crc).second)
        return;
    char name[64];
    snprintf(name, sizeof(name), "/%s-%08X.bin", kind, crc);
    std::ofstream f((output.dir + name).c_str(), std::ios::binary);
    f.write(seed.constData(), seed.size());
    f.close(); // Writes the rest of the buffer, which can fail as well
    if (!f) {
        output.notWritten++;
        return;
    }
    output.written[type]++;
    output.total++;
}

static void walk(const TreeModel & model, const UModelIndex & index, SeedTarget target, SeedOutput & output)
{
    char kind[8];
    snprintf(kind, sizeof(kind), "%02X", model.type(index));
    writeSeed(output, seedOf(model, index, target), model.type(index), kind);
    for (int i = 0; i < model.rowCount(index); i++)
        walk(model, model.index(i, 0, index), target, output);
}

// The size of the structure a FIT entry points to, if the FIT target parses that type
static UINT32 fitComponentSize(const UByteArray & image, UINT32 offset, const INTEL_FIT_ENTRY & entry)
{
    const UINT32 left = (UINT32)image.size() - offset;
    const UINT32* fields = reinterpret_cast<const UINT32*>(image.constData() + offset);
    switch (entry.Type) {
        case INTEL_FIT_TYPE_MICROCODE: // DataSize 0 means the old fixed size of 2000 bytes
            return left < 0x30 ? 0 : readUnaligned(fields + 7) == 0 ? 2048 : readUnaligned(fields + 8);
        case INTEL_FIT_TYPE_STARTUP_AC_MODULE: // In 4-byte units
            return left < 0x1C || readUnaligned(fields + 6) > 0x40000000 ? 0 : readUnaligned(fields + 6) * 4;
        case INTEL_FIT_TYPE_BOOT_GUARD_KEY_MANIFEST:
        case INTEL_FIT_TYPE_BOOT_GUARD_BOOT_POLICY:  return entry.Size;
        default:                                     return 0;
    }
}

// The FIT target input for an image that ends at 4 GB: its FIT, then the structures the entries point to,
// with their addresses changed to where the wrapper puts them. Microcode goes last, as space allows.
static UByteArray fitSeed(const UByteArray & image)
{
    const UINT32 size = (UINT32)image.size();
    if (size < INTEL_FIT_POINTER_OFFSET)
        return UByteArray();
    const UINT64 base = 0x100000000ULL - size;
    const UINT32 fitAddress =
        readUnaligned(reinterpret_cast<const UINT32*>(image.constData() + size - INTEL_FIT_POINTER_OFFSET));
    if (fitAddress < base || fitAddress - base > size - sizeof(INTEL_FIT_ENTRY))
        return UByteArray();
    const UINT32 fitOffset = (UINT32)(fitAddress - base);
    const INTEL_FIT_ENTRY header = *reinterpret_cast<const INTEL_FIT_ENTRY*>(image.constData() + fitOffset);
    if (header.Address != INTEL_FIT_SIGNATURE
        || header.Size < 2
        || header.Size > 0x1000
        || header.Size * sizeof(INTEL_FIT_ENTRY) > size - fitOffset)
        return UByteArray();
    UByteArray seed = image.mid(fitOffset, header.Size * sizeof(INTEL_FIT_ENTRY));
    for (int pass = 0; pass < 2; pass++) {
        for (UINT32 i = 1; i < header.Size; i++) {
            INTEL_FIT_ENTRY entry = reinterpret_cast<const INTEL_FIT_ENTRY*>(seed.constData())[i];
            if ((entry.Type == INTEL_FIT_TYPE_MICROCODE) != (pass == 1)
                || entry.Address < base
                || entry.Address >= 0x100000000ULL)
                continue;
            const UINT32 offset = (UINT32)(entry.Address - base);
            const UINT32 length = fitComponentSize(image, offset, entry);
            const UINT32 start = ((UINT32)seed.size() + 15) & ~15U;
            if (length == 0 || length > size - offset || length > FuzzImage::FIT_INPUT_MAX_SIZE - start)
                continue;
            seed += UByteArray(start - seed.size(), '\xFF') + image.mid(offset, length);
            entry.Address = FuzzImage::FIT_INPUT_ADDRESS + start;
            std::copy(reinterpret_cast<const char*>(&entry), reinterpret_cast<const char*>(&entry + 1),
                      seed.data() + i * sizeof(INTEL_FIT_ENTRY));
        }
    }
    // Keep the FIT checksum valid if it is checked
    if (header.ChecksumValid) {
        char & checksum = seed.data()[offsetof(INTEL_FIT_ENTRY, Checksum)];
        checksum = 0;
        checksum = (char)calculateChecksum8(reinterpret_cast<const UINT8*>(seed.constData()),
                                            header.Size * sizeof(INTEL_FIT_ENTRY));
    }
    return seed;
}

int main(int argc, char* argv[])
{
    SeedOutput output;
    output.maxSize = 256 * 1024;
    output.maxPerType = INT32_MAX;
    output.total = 0;
    output.notWritten = 0;
    SeedTarget target = ImageTarget;
    int first = 1;
    bool isKnown = true;
    for (; isKnown && first + 1 < argc && argv[first][0] == '-'; first += 2) {
        const std::string option = argv[first];
        const std::string value = argv[first + 1];
        if (option == "-o")
            output.dir = value;
        else if (option == "--max-size")
            output.maxSize = (size_t)strtoul(value.c_str(), NULL, 0);
        else if (option == "--per-type")
            output.maxPerType = atoi(value.c_str());
        else if (option == "--target" && value == "image")
            target = ImageTarget;
        else if (option == "--target" && value == "nvram")
            target = NvramTarget;
        else if (option == "--target" && value == "me")
            target = MeTarget;
        else if (option == "--target" && value == "fit")
            target = FitTarget;
        else
            isKnown = false;
    }
    if (!isKnown || output.dir.empty() || first >= argc || argv[first][0] == '-') {
        std::cerr
            << "Usage: uefitool_seeds -o dir [--target image|nvram|me|fit] [--max-size bytes]"
            << " [--per-type count] image..."
            << std::endl;
        return 2;
    }
    bool allRead = true;
    for (int i = first; i < argc; i++) {
        std::ifstream in(argv[i], std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.empty() || bytes.size() > (size_t)INT32_MAX) {
            std::cerr << "Not readable, empty or too large: " << argv[i] << std::endl;
            allRead = false;
            continue;
        }
        const UByteArray image(bytes.data(), (int32_t)bytes.size());
        if (target == FitTarget) {
            writeSeed(output, fitSeed(image), Types::IntelFit, "FIT");
            continue;
        }
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        for (int r = 0; r < model.rowCount(); r++)
            walk(model, model.index(r, 0), target, output);
    }
    std::cout << output.total << " seeds written to " << output.dir << std::endl;
    if (output.notWritten > 0)
        std::cerr << "Can't write " << output.notWritten << " seeds to " << output.dir << std::endl;
    return allRead && output.notWritten == 0 ? 0 : 1;
}
