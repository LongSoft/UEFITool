/* ffsdumper.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FFSDUMPER_H
#define FFSDUMPER_H

#include <set>
#include <vector>

#include "../common/basetypes.h"
#include "../common/ustring.h"
#include "../common/treemodel.h"
#include "../common/ffs.h"
#include "../common/filesystem.h"
#include "../common/utility.h"

class FfsDumper {
public:
    enum DumpMode { DUMP_CURRENT, DUMP_ALL, DUMP_BODY, DUMP_UNC_DATA, DUMP_HEADER, DUMP_INFO, DUMP_FILE };

    static const UINT8 IgnoreSectionType = 0xFF;

    explicit FfsDumper(TreeModel* treeModel)
        : model(treeModel),
          dumped(false),
          counterHeader(0),
          counterBody(0),
          counterUncData(0),
          counterRaw(0),
          counterInfo(0)
    { }
    ~FfsDumper() { };

    USTATUS dump(const UModelIndex & root, const UString & path, const DumpMode dumpMode = DUMP_CURRENT,
                 const UINT8 sectionType = IgnoreSectionType, const UString & selector = UString(),
                 const std::vector<UINT8> & pattern = std::vector<UINT8>(),
                 const std::vector<UINT8> & patternMask = std::vector<UINT8>());
    USTATUS dumpPublicKeys(const std::vector<std::pair<UString, UByteArray>> & keys, const UString & path);

private:
    USTATUS recursiveDump(const UModelIndex & root, const UString & path, const DumpMode dumpMode,
                          const UINT8 sectionType, const UString & selector, const bool patternFound);
    bool isSelected(const UModelIndex & index, const UString & selector) const;
    bool holdsPattern(const UModelIndex & index) const;
    bool holdsPattern(const UByteArray & data) const;
    bool makePath(const UString & path) const;
    USTATUS writeFile(const UString & filename, const UByteArray & data, const bool text = false);
    TreeModel* model;
    UString currentPath;
    UString dumpPath;
    bool dumped;
    int counterHeader, counterBody, counterUncData, counterRaw, counterInfo;
    std::set<UModelIndex> fileList;
    std::vector<UINT8> pattern, patternMask;
};
#endif // FFSDUMPER_H
