/* seeds.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Writes small items that the parser finds on its own in a raw area (volumes, BPDT stores, microcode, ...)
 out of firmware images, as fuzzing seeds. Usage: uefitool_seeds -o dir [--max-size bytes] image...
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

static bool wanted(UINT8 type)
{
    return type == Types::Volume || type == Types::Capsule || type == Types::BpdtStore
        || type == Types::IntelMicrocode || type == Types::AmdMicrocode
        || type == Types::InsydeFlashDeviceMapStore || type == Types::DellDvarStore;
}

static void walk(const TreeModel & model, const UModelIndex & index, const std::string & dir, size_t maxSize,
                 std::set<UINT32> & seen, int & written)
{
    const TreeItem* item = static_cast<const TreeItem*>(index.internalPointer());
    if (wanted(model.type(index)) && item->fullSize() <= maxSize) {
        const UByteArray full = item->full();
        const UINT32 crc = (UINT32)crc32(0, (const Bytef*)full.constData(), (uInt)full.size());
        if (seen.insert(crc).second) {
            char name[64];
            snprintf(name, sizeof(name), "/%02X-%08X.bin", model.type(index), crc);
            std::ofstream f((dir + name).c_str(), std::ios::binary);
            f.write(full.constData(), full.size());
            written++;
        }
    }
    for (int i = 0; i < model.rowCount(index); i++)
        walk(model, model.index(i, 0, index), dir, maxSize, seen, written);
}

int main(int argc, char* argv[])
{
    std::string dir;
    size_t maxSize = 256 * 1024;
    int first = 1;
    for (; first < argc && argv[first][0] == '-'; first++) {
        if (!strcmp(argv[first], "-o") && first + 1 < argc)
            dir = argv[++first];
        else if (!strcmp(argv[first], "--max-size") && first + 1 < argc)
            maxSize = (size_t)strtoul(argv[++first], NULL, 0);
    }
    if (dir.empty() || first >= argc) {
        std::cerr << "Usage: uefitool_seeds -o dir [--max-size bytes] image..." << std::endl;
        return 2;
    }
    std::set<UINT32> seen;
    int written = 0;
    for (int i = first; i < argc; i++) {
        std::ifstream in(argv[i], std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (bytes.empty() || bytes.size() > (size_t)INT32_MAX)
            continue;
        TreeModel model;
        FfsParser parser(&model);
        (void)parser.parse(UByteArray(bytes.data(), (int32_t)bytes.size()));
        for (int r = 0; r < model.rowCount(); r++)
            walk(model, model.index(r, 0), dir, maxSize, seen, written);
    }
    std::cout << written << " seeds written to " << dir << std::endl;
    return 0;
}
