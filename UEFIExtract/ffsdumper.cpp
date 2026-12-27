/* ffsdumper.cpp

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
Copyright (c) 2018, LongSoft. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "ffsdumper.h"
#include "../common/bytereader.h"
#include "../common/formats/uefi/uefi_section.h"
#include "../common/formats/uefi/uefi_volume.h"
#include "../common/records.h"
#include "../common/utility.h"

#include <cctype>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

static bool isSameGuid(const EFI_GUID & first, const EFI_GUID & second)
{
    return memcmp(&first, &second, sizeof(first)) == 0;
}

// Whether an item's header holds the GUID at the offset. Padding has no header and most sections a 4-byte one, so
// it can't be read without checking
static bool isGuidInHeader(const UByteArray & header, const UINT32 offset, const EFI_GUID & guid)
{
    EFI_GUID found;
    return ByteReader(header).read(offset, found) && isSameGuid(found, guid);
}

// Compares the GUID of a file, or the one the header of any other item starts with. Not every file header starts
// with it
static bool isItemWithGuid(const TreeModel* model, const UModelIndex & index, const EFI_GUID & guid)
{
    FILE_RECORD fileRecord = { };
    if (model->record(index, fileRecord))
        return isSameGuid(fileRecord.guid, guid);
    return isGuidInHeader(model->header(index), 0, guid);
}

// Compares the subtype GUID of a freeform section, whose place depends on the size of the section
static bool isFreeformSectionWithGuid(const TreeModel* model, const UModelIndex & index, const EFI_GUID & guid)
{
    FREEFORM_GUIDED_SECTION_RECORD record = { };
    return model->record(index, record) && isSameGuid(record.guid, guid);
}

// Compares the GUID the tree shows for a volume: the one in its extended header, or without one that of its file
// system
static bool isVolumeWithGuid(const TreeModel* model, const UModelIndex & index, const EFI_GUID & guid)
{
    if (model->type(index) != Types::Volume)
        return false;
    VOLUME_RECORD record = { };
    if (model->record(index, record) && record.hasExtendedHeader)
        return isSameGuid(record.extendedHeaderGuid, guid);
    return isGuidInHeader(model->header(index), (UINT32)offsetof(EFI_FIRMWARE_VOLUME_HEADER, FileSystemGuid),
                          guid);
}

// The name of an item's folder in a dump: its row, and its text or name. The text of a volume isn't its name
static UString itemFolderName(const TreeModel* model, const UModelIndex & index)
{
    const bool useText = model->type(index) != Types::Volume && !model->text(index).isEmpty();
    const UString itemName = useText ? model->text(index) : model->name(index);
    UString name = usprintf("%d %s", index.row(), itemName.toLocal8Bit());
    fixFileName(name, false);
    return name;
}

// A GUID is written as 8-4-4-4-12 hex digits. ustringToGuid can't tell, as it takes any text that starts with one
static bool isGuidString(const UString & text)
{
    const std::string s(static_cast<const char*>(text.toLocal8Bit()));
    if (s.size() != 36)
        return false;
    for (size_t i = 0; i < s.size(); i++) {
        const bool dash = (i == 8 || i == 13 || i == 18 || i == 23);
        if (dash ? s[i] != '-' : !std::isxdigit((unsigned char)s[i]))
            return false;
    }
    return true;
}

// The text can come from the image, and a line end in it would let it write other fields
static UString infoText(const TreeModel & model, const UModelIndex & index)
{
    const UINT8 type = model.type(index);
    UString info = UString("Type: ") + itemTypeToUString(type) + UString("\n");
    info += UString("Subtype: ") + itemSubtypeToUString(type, model.subtype(index)) + UString("\n");
    if (!model.text(index).isEmpty())
        info += UString("Text: ") + inOneLine(model.text(index)) + UString("\n");
    return info + model.info(index) + UString("\n");
}

USTATUS FfsDumper::dump(const UModelIndex & root, const UString & path, const DumpMode dumpMode,
                        const UINT8 sectionType, const UString & selector, const SearchPattern & searchPattern)
{
    dumped = false;
    counterHeader = counterBody = counterUncData = counterRaw = counterInfo = 0;
    fileList.clear();
    pattern = searchPattern;
    EFI_GUID guid = { };
    volumesAsFiles = dumpMode == DUMP_FILE
        && sectionType == IgnoreSectionType
        && isGuidString(selector)
        && ustringToGuid(selector, guid);

    if (changeDirectory(path)) {
        fprintf(stderr, "Directory \"%s\" already exists.\n", static_cast<const char*>(path.toLocal8Bit()));
        return U_DIR_ALREADY_EXIST;
    }

    currentPath = path;
    dumpPath = path;

    USTATUS result = recursiveDump(root, path, dumpMode, sectionType, selector, false);
    if (!result && volumesAsFiles)
        result = dumpFilesOfVolumes(root, path, guid);
    if (result) {
        fprintf(stderr, "Dump into \"%s\" stopped: %s.\n", static_cast<const char*>(path.toLocal8Bit()),
                static_cast<const char*>(errorCodeToUString(result).toLocal8Bit()));
        return result;
    }
    else if (!dumped) {
        if (removeDirectory(path)) {
            printf("Removed directory \"%s\" since nothing was dumped.\n",
                   static_cast<const char*>(path.toLocal8Bit()));
        }
        return U_ITEM_NOT_FOUND;
    }

    return U_SUCCESS;
}

USTATUS FfsDumper::dumpItems(const UModelIndex & root, const UString & path,
                             const std::vector<UModelIndex> & items)
{
    chosenItems.insert(items.begin(), items.end());
    const USTATUS result = dump(root, path, DUMP_ALL);
    chosenItems.clear();
    return result;
}

// A GUID selects the files and volumes with that GUID, with everything in them, and freeform sections of that
// subtype GUID. In file mode, volumes are left to dumpFilesOfVolumes. Any other text selects the items with that
// name or text, with everything below them: ME partitions and CPD entries, for one, have no GUID to select them by
bool FfsDumper::isSelected(const UModelIndex & index, const UString & selector) const
{
    if (!chosenItems.empty()) {
        for (UModelIndex current = index; current.isValid(); current = model->parent(current)) {
            if (chosenItems.count(current) != 0)
                return true;
        }
        return false;
    }
    if (selector.isEmpty())
        return true;
    EFI_GUID guid;
    if (isGuidString(selector) && ustringToGuid(selector, guid)) {
        if (isFreeformSectionWithGuid(model, index, guid)
            || isItemWithGuid(model, index, guid)
            || isItemWithGuid(model, model->findParentOfType(index, Types::File), guid))
            return true;
        for (UModelIndex current = index; current.isValid() && !volumesAsFiles; current = model->parent(current)) {
            if (isVolumeWithGuid(model, current, guid))
                return true;
        }
        return false;
    }
    for (UModelIndex current = index; current.isValid(); current = model->parent(current)) {
        if (model->name(current) == selector || model->text(current) == selector)
            return true;
    }
    return false;
}

// The pattern is looked for in everything the dump of an item holds: the header and body of the item and of each
// item below it, and the uncompressed data the items below compressed ones are parsed from. A match may cross from
// a header into its body, or from one section into the next in uncompressed data
bool FfsDumper::holdsPattern(const UModelIndex & index) const
{
    if (pattern.isIn(model->header(index) + model->body(index)) || pattern.isIn(model->uncompressedData(index)))
        return true;
    for (int i = 0; i < model->rowCount(index); i++) {
        if (holdsPattern(model->index(i, 0, index)))
            return true;
    }
    return false;
}

// Folders are made only on the way to an item that is dumped, so dumping a few items leaves no empty folders for
// the rest of the tree. Names of item folders have no slashes, so the path below the dump folder splits at them
bool FfsDumper::makePath(const UString & path) const
{
    if (changeDirectory(path))
        return true;
    const std::string full(static_cast<const char*>(path.toLocal8Bit()));
    const std::string base(static_cast<const char*>(dumpPath.toLocal8Bit()));
    if (full.compare(0, base.size(), base) != 0)
        return false;
    size_t end = base.size();
    while (true) {
        const UString folder(full.substr(0, end).c_str());
        if (!changeDirectory(folder) && !makeDirectory(folder))
            return false;
        if (end >= full.size())
            return true;
        end = full.find('/', end + 1);
        if (end == std::string::npos)
            end = full.size();
    }
}

USTATUS FfsDumper::recursiveDump(const UModelIndex & index, const UString & path, const DumpMode dumpMode,
                                 const UINT8 sectionType, const UString & selector, const bool patternFound)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // The pattern is looked for once, in the topmost item a selector picks, which is dumped with everything in it.
    // Nothing inside an item without the pattern can hold it, so the item is skipped with all it holds
    bool found = patternFound;
    if (isSelected(index, selector)) {
        if (!found && !pattern.isEmpty()) {
            if (!holdsPattern(index))
                return U_SUCCESS;
            found = true;
        }

        if (!makePath(path)) {
            fprintf(stderr, "Cannot create directory \"%s\".\n", static_cast<const char*>(path.toLocal8Bit()));
            return U_DIR_CREATE;
        }

        if (currentPath != path) {
            counterHeader = counterBody = counterUncData = counterRaw = counterInfo = 0;
            currentPath = path;
        }

        // Outside DUMP_ALL only leaves are dumped, but a section type names the sections wanted, and those with
        // children, such as volume images and compressed sections, must be dumped too. Uncompressed data can be
        // parsed into children, so unc_data mode takes every item that has some
        const bool typedSection = sectionType != IgnoreSectionType && model->type(index) == Types::Section;
        const bool uncompressed = dumpMode == DUMP_UNC_DATA && !model->hasEmptyUncompressedData(index);
        if (fileList.count(index) == 0
            && (dumpMode == DUMP_ALL || model->rowCount(index) == 0 || typedSection || uncompressed)
            && (sectionType == IgnoreSectionType || model->subtype(index) == sectionType)) {

            if ((dumpMode == DUMP_ALL || dumpMode == DUMP_CURRENT || dumpMode == DUMP_HEADER)
                && !model->hasEmptyHeader(index)) {
                fileList.insert(index);

                UString filename;
                if (counterHeader == 0)
                    filename = usprintf("%s/header.bin", path.toLocal8Bit());
                else
                    filename = usprintf("%s/header_%d.bin", path.toLocal8Bit(), counterHeader);
                counterHeader++;

                const USTATUS result = writeFile(filename, model->header(index));
                if (result)
                    return result;

                dumped = true;
            }

            if ((dumpMode == DUMP_ALL || dumpMode == DUMP_CURRENT || dumpMode == DUMP_BODY)
                && !model->hasEmptyBody(index)) {
                fileList.insert(index);
                UString filename;
                if (counterBody == 0)
                    filename = usprintf("%s/body.bin", path.toLocal8Bit());
                else
                    filename = usprintf("%s/body_%d.bin", path.toLocal8Bit(), counterBody);
                counterBody++;

                const USTATUS result = writeFile(filename, model->body(index));
                if (result)
                    return result;

                dumped = true;
            }

            if ((dumpMode == DUMP_ALL || dumpMode == DUMP_CURRENT || dumpMode == DUMP_UNC_DATA)
                && !model->hasEmptyUncompressedData(index)) {
                fileList.insert(index);
                UString filename;
                if (counterUncData == 0)
                    filename = usprintf("%s/unc_data.bin", path.toLocal8Bit());
                else
                    filename = usprintf("%s/unc_data_%d.bin", path.toLocal8Bit(), counterUncData);
                counterUncData++;

                const USTATUS result = writeFile(filename, model->uncompressedData(index));
                if (result)
                    return result;

                dumped = true;
            }

            if (dumpMode == DUMP_FILE) {
                UModelIndex fileIndex = index;
                if (model->type(fileIndex) != Types::File) {
                    fileIndex = model->findParentOfType(index, Types::File);
                    if (!fileIndex.isValid())
                        fileIndex = index;
                }

                // We may select parent file during ffs extraction.
                if (fileList.count(fileIndex) == 0) {
                    fileList.insert(fileIndex);

                    UString filename;
                    if (counterRaw == 0)
                        filename = usprintf("%s/file.ffs", path.toLocal8Bit());
                    else
                        filename = usprintf("%s/file_%d.ffs", path.toLocal8Bit(), counterRaw);
                    counterRaw++;

                    const USTATUS result = writeFile(
                        filename, model->header(fileIndex) + model->body(fileIndex) + model->tail(fileIndex));
                    if (result)
                        return result;

                    dumped = true;
                }
            }
        }

        // Always dump info unless explicitly prohibited
        if ((dumpMode == DUMP_ALL || dumpMode == DUMP_CURRENT || dumpMode == DUMP_INFO)
            && (sectionType == IgnoreSectionType || model->subtype(index) == sectionType)) {
            const UString info = infoText(*model, index);

            UString filename;
            if (counterInfo == 0)
                filename = usprintf("%s/info.txt", path.toLocal8Bit());
            else
                filename = usprintf("%s/info_%d.txt", path.toLocal8Bit(), counterInfo);
            counterInfo++;

            const USTATUS result = writeFile(filename, UByteArray(info.toLocal8Bit()), true);
            if (result)
                return result;

            dumped = true;
        }
    }

    USTATUS result;

    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex childIndex = index.child(i, 0);
        UString childPath = path;
        if (dumpMode == DUMP_ALL || dumpMode == DUMP_CURRENT)
            childPath = path + UString("/") + itemFolderName(model, childIndex);
        result = recursiveDump(childIndex, childPath, dumpMode, sectionType, selector, found);
        if (result)
            return result;
    }

    return U_SUCCESS;
}

// Writes every file of each volume with the GUID, under the name of its item and in the folder a dump of all items
// has for the volume. Without their names, nobody finds one driver among the hundred of a volume
USTATUS FfsDumper::dumpFilesOfVolumes(const UModelIndex & index, const UString & path, const EFI_GUID & guid)
{
    const bool isSelectedVolume =
        isVolumeWithGuid(model, index, guid) && (pattern.isEmpty() || holdsPattern(index));
    for (int i = 0; i < model->rowCount(index); i++) {
        const UModelIndex child = model->index(i, 0, index);
        const UString childPath = path + UString("/") + itemFolderName(model, child);
        if (isSelectedVolume && model->type(child) == Types::File) {
            if (!makePath(path)) {
                fprintf(stderr, "Cannot create directory \"%s\".\n", static_cast<const char*>(path.toLocal8Bit()));
                return U_DIR_CREATE;
            }
            const USTATUS result = writeFile(childPath + UString(".ffs"),
                                             model->header(child) + model->body(child) + model->tail(child));
            if (result)
                return result;
            dumped = true;
        }
        const USTATUS result = dumpFilesOfVolumes(child, childPath, guid);
        if (result)
            return result;
    }
    return U_SUCCESS;
}

// Writes one file of the dump. A file that can't be created or written, often because its path is too long for
// the system, stops the dump with a message that names it, so an incomplete dump never goes unnoticed.
// Each key goes into the dump folder as "<kind> public key.pem", a name no item's folder or file has there
USTATUS FfsDumper::dumpPublicKeys(const std::vector<std::pair<UString, UByteArray>> & keys, const UString & path)
{
    for (size_t i = 0; i < keys.size(); i++) {
        const USTATUS result =
            writeFile(path + UString("/") + keys[i].first + UString(" public key.pem"), keys[i].second);
        if (result)
            return result;
    }
    return U_SUCCESS;
}

USTATUS FfsDumper::writeFile(const UString & filename, const UByteArray & data, const bool text)
{
    std::ofstream file(filename.toLocal8Bit(), text ? std::ofstream::out : std::ofstream::binary);
    if (!file) {
        fprintf(stderr, "Cannot create file \"%s\".\n", static_cast<const char*>(filename.toLocal8Bit()));
        return U_FILE_OPEN;
    }
    file.write(data.constData(), data.size());
    if (!file) {
        fprintf(stderr, "Cannot write file \"%s\".\n", static_cast<const char*>(filename.toLocal8Bit()));
        return U_FILE_WRITE;
    }
    return U_SUCCESS;
}

USTATUS UEFIDumper::dump(const UByteArray & buffer, const UString & inPath)
{
    UString path = UString(inPath) + UString(".dump");
    UString reportPath = UString(inPath) + UString(".report.txt");

    if (initialized) {
        // Check if called with a different buffer as before
        if (buffer != currentBuffer) {
            // Reinitialize if so
            initialized = false;
        }
    }

    if (!initialized) {
        // Fill currentBuffer
        currentBuffer = buffer;

        // Parse FFS structure
        USTATUS result = ffsParser.parse(buffer);
        if (result)
            return result;

        ffsParser.outputInfo();

        // Create ffsReport
        FfsReport ffsReport(&model);
        std::vector<UString> report = ffsReport.generate(ffsParser.getBruteForceFinds());
        if (report.size()) {
            std::ofstream ofs;
            ofs.open(reportPath.toLocal8Bit(), std::ofstream::out);
            for (size_t i = 0; i < report.size(); i++) {
                ofs << report[i].toLocal8Bit() << std::endl;
            }
            ofs.close();
        }

        initialized = true;
    }

    // Check for dump directory existence
    if (isExistOnFs(path))
        return U_DIR_ALREADY_EXIST;

    // Create dump directory and cd to it
    if (!makeDirectory(path))
        return U_DIR_CREATE;

    if (!changeDirectory(path))
        return U_DIR_CHANGE;

    dumped = false;
    USTATUS result = recursiveDump(model.index(0, 0));
    if (result)
        return result;
    if (!dumped)
        return U_ITEM_NOT_FOUND;

    return U_SUCCESS;
}

USTATUS UEFIDumper::recursiveDump(const UModelIndex & index)
{
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    // Construct file name
    UString orgName = uniqueItemName(index);
    UString name = orgName;
    // Names that are taken get a number of three digits
    const int lastNumber = 999;
    bool nameFound = false;
    for (int i = 1; i <= lastNumber; ++i) {
        if (!isExistOnFs(name + UString("_info.txt"))) {
            nameFound = true;
            break;
        }
        name = orgName + UString("_") + usprintf("%03d", i);
    }

    if (!nameFound) {
        printf("Cannot find unique name for \"%s\".\n", static_cast<const char*>(orgName.toLocal8Bit()));
        return U_ITEM_NOT_FOUND;
    }

    // Add header and body only for leaf sections
    if (model.rowCount(index) == 0) {
        // Header
        UByteArray data = model.header(index);
        if (!data.isEmpty()) {
            std::ofstream file;
            UString str = name + UString("_header.bin");
            file.open(str.toLocal8Bit(), std::ios::out | std::ios::binary);
            file.write(data.constData(), data.size());
            file.close();
        }

        // Body
        data = model.body(index);
        if (!data.isEmpty()) {
            std::ofstream file;
            UString str = name + UString("_body.bin");
            file.open(str.toLocal8Bit(), std::ios::out | std::ios::binary);
            file.write(data.constData(), data.size());
            file.close();
        }
    }
    // Info
    const UString info = infoText(model, index);

    std::ofstream file;
    UString str = name + UString("_info.txt");
    file.open(str.toLocal8Bit(), std::ios::out);
    file.write(info.toLocal8Bit(), info.length());
    file.close();

    dumped = true;

    // Process child items
    USTATUS result;
    for (int i = 0; i < model.rowCount(index); i++) {
        result = recursiveDump(index.child(i, 0));
        if (result)
            return result;
    }

    return U_SUCCESS;
}
