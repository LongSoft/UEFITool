/* ffsdumper.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
Copyright (c) 2018, LongSoft. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FFSDUMPER_H
#define FFSDUMPER_H

#include <map>
#include <set>
#include <string>
#include <vector>

#include "../common/basetypes.h"
#include "../common/ustring.h"
#include "../common/treemodel.h"
#include "../common/ffsparser.h"
#include "../common/ffsreport.h"
#include "../common/filesystem.h"
#include "../common/utility.h"
#include "searchpattern.h"

class FfsDumper {
public:
    enum DumpMode { DUMP_CURRENT, DUMP_ALL, DUMP_BODY, DUMP_UNC_DATA, DUMP_HEADER, DUMP_INFO, DUMP_FILE };

    static const UINT8 IgnoreSectionType = 0xFF;

    explicit FfsDumper(TreeModel* treeModel)
        : model(treeModel),
          dumped(false),
          volumesAsFiles(false),
          counterHeader(0),
          counterBody(0),
          counterUncData(0),
          counterRaw(0),
          counterInfo(0)
    { }
    ~FfsDumper() { };

    USTATUS dump(const UModelIndex & root, const UString & path, const DumpMode dumpMode = DUMP_CURRENT,
                 const UINT8 sectionType = IgnoreSectionType, const UString & selector = UString(),
                 const SearchPattern & searchPattern = SearchPattern());
    // Dumps the items with everything inside them, each into the folder that it has in a dump of the whole tree
    USTATUS dumpItems(const UModelIndex & root, const UString & path, const std::vector<UModelIndex> & items);
    USTATUS dumpPublicKeys(const std::vector<std::pair<UString, UByteArray>> & keys, const UString & path);

private:
    USTATUS recursiveDump(const UModelIndex & root, const UString & path, const DumpMode dumpMode,
                          const UINT8 sectionType, const UString & selector, const bool patternFound);
    USTATUS dumpFilesOfVolumes(const UModelIndex & index, const UString & path, const EFI_GUID & guid);
    USTATUS dumpFile(const UModelIndex & index, const UString & path);
    UModelIndex fileAround(const UModelIndex & index) const;
    bool isSelected(const UModelIndex & index, const UString & selector) const;
    bool holdsPattern(const UModelIndex & index) const;
    bool makePath(const UString & path) const;
    TreeModel* model;
    UString currentPath;
    UString dumpPath;
    bool dumped;
    bool volumesAsFiles; // A GUID in file mode, for which a volume gives its files
    int counterHeader, counterBody, counterUncData, counterRaw, counterInfo;
    std::set<UModelIndex> fileList;
    std::set<UModelIndex> chosenItems; // Those of dumpItems, which take the place of a selector
    SearchPattern pattern;
};

// Writes the report of an image into a file beside it
USTATUS writeReport(const UString & path, const std::vector<UString> & report);

// Dumps every item of an image into a folder, with a report of the tree
class UEFIDumper {
public:
    explicit UEFIDumper()
        : model(),
          ffsParser(&model),
          ffsReport(&model),
          currentBuffer(),
          initialized(false),
          dumped(false)
    { }
    ~UEFIDumper() { }

    USTATUS dump(const UByteArray & buffer, const UString & path);
    void setBruteForce(const bool enabled) { ffsParser.setBruteForce(enabled); }

private:
    USTATUS recursiveDump(const UModelIndex & root);

    TreeModel model;
    FfsParser ffsParser;
    FfsReport ffsReport;

    UString dumpPath;
    std::map<std::string, int> lastNumbers; // Of the items with the same name
    UByteArray currentBuffer;
    bool initialized;
    bool dumped;
};

#endif // FFSDUMPER_H
