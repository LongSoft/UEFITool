/* seeds.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Writes fuzzing seeds out of firmware images. For the whole-image target, these are small items the parser finds
 on its own in a raw area (volumes, BPDT stores, microcode, ...). For the wrapped targets, they are the inputs
 the wrappers in fuzz_common.h expect. Usage: uefitool_seeds -o dir [--target t] [--max-size bytes] image...
 */

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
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

static bool hasChildOfType(const TreeModel & model, const UModelIndex & index, UINT8 type)
{
    return model.rowCount(index) > 0 && model.type(model.index(0, 0, index)) == type;
}

// The seed for the target that the item gives, or nothing
static UByteArray seedOf(const TreeModel & model, const UModelIndex & index, SeedTarget target)
{
    const UINT8 type = model.type(index);
    const UINT8 subtype = model.subtype(index);
    switch (target) {
        case ImageTarget:
            if (type == Types::Volume
                || type == Types::Capsule
                || type == Types::BpdtStore
                || type == Types::IntelMicrocode
                || type == Types::AmdMicrocode
                || type == Types::InsydeFlashDeviceMapStore
                || type == Types::DellDvarStore)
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

static void walk(const TreeModel & model, const UModelIndex & index, const std::string & dir, SeedTarget target,
                 size_t maxSize, std::set<UINT32> & seen, int & written)
{
    const UByteArray seed = seedOf(model, index, target);
    if (!seed.isEmpty() && (size_t)seed.size() <= maxSize) {
        const UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const Bytef*>(seed.constData()), (uInt)seed.size());
        if (seen.insert(crc).second) {
            char name[64];
            snprintf(name, sizeof(name), "/%02X-%08X.bin", model.type(index), crc);
            std::ofstream f((dir + name).c_str(), std::ios::binary);
            f.write(seed.constData(), seed.size());
            written++;
        }
    }
    for (int i = 0; i < model.rowCount(index); i++)
        walk(model, model.index(i, 0, index), dir, target, maxSize, seen, written);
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
    std::string dir;
    SeedTarget target = ImageTarget;
    size_t maxSize = 256 * 1024;
    int first = 1;
    for (; first < argc && argv[first][0] == '-'; first++) {
        if (!strcmp(argv[first], "-o") && first + 1 < argc)
            dir = argv[++first];
        else if (!strcmp(argv[first], "--max-size") && first + 1 < argc)
            maxSize = (size_t)strtoul(argv[++first], NULL, 0);
        else if (!strcmp(argv[first], "--target") && first + 1 < argc) {
            const std::string name = argv[++first];
            target = name == "nvram" ? NvramTarget
                : name == "me"       ? MeTarget
                : name == "fit"      ? FitTarget
                                     : ImageTarget;
        }
    }
    if (dir.empty() || first >= argc) {
        std::cerr
            << "Usage: uefitool_seeds -o dir [--target image|nvram|me|fit] [--max-size bytes] image..."
            << std::endl;
        return 2;
    }
    std::set<UINT32> seen;
    int written = 0;
    for (int i = first; i < argc; i++) {
        std::ifstream in(argv[i], std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.empty() || bytes.size() > (size_t)INT32_MAX)
            continue;
        const UByteArray image(bytes.data(), (int32_t)bytes.size());
        if (target == FitTarget) {
            const UByteArray seed = fitSeed(image);
            const UINT32 crc =
                (UINT32)crc32(0, reinterpret_cast<const Bytef*>(seed.constData()), (uInt)seed.size());
            if (!seed.isEmpty() && seen.insert(crc).second) {
                char name[64];
                snprintf(name, sizeof(name), "/FIT-%08X.bin", crc);
                std::ofstream((dir + name).c_str(), std::ios::binary).write(seed.constData(), seed.size());
                written++;
            }
            continue;
        }
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(image);
        for (int r = 0; r < model.rowCount(); r++)
            walk(model, model.index(r, 0), dir, target, maxSize, seen, written);
    }
    std::cout << written << " seeds written to " << dir << std::endl;
    return 0;
}
