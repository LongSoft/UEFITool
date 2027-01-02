/* listfiles.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "listfiles.h"

#include <algorithm>
#include <map>
#include <set>

#include "listresolver.h"
#include "utef/changes.h"
#include "utef/values.h"
#include "utility.h"

namespace {

// What a file of a list holds, or why it can't be read
struct FileOfList {
    UByteArray bytes;
    std::string problem;
};

// Reads the files of a list
class ListFileReader {
public:
    ListFileReader(const std::string & name, const bool isOfAnyone) : listName(name), isFromAnyone(isOfAnyone) { }
    const FileOfList & read(const std::string & name);

private:
    std::string listName;
    bool isFromAnyone;
    std::map<std::string, FileOfList> known;
};

} // namespace

const FileOfList & ListFileReader::read(const std::string & name)
{
    const std::map<std::string, FileOfList>::const_iterator found = known.find(name);
    if (found != known.end())
        return found->second;
    FileOfList & file = known[name];
    if (isFromAnyone && isNoFile(listName))
        file.problem = " can't be read, as the list comes from a pipe and has no folder";
    else if (isFromAnyone)
        (void)readFileBelow(folderOf(listName), name, file.bytes, file.problem);
    else if (!listName.empty() && isNoFile(besideFile(listName, name)))
        // Reading a pipe would wait for somebody who writes to it. Only who names one for a single change means it
        file.problem = " can't be read, as it is no file";
    else if (!readFile(besideFile(listName, name), file.bytes))
        file.problem = " can't be read";
    return file;
}

// Whether a file still is the one that the list was written for
static std::string pinProblem(const ChangeLine & line, const UByteArray & bytes)
{
    if (line.hasFileSize && line.fileSize != (UINT64)bytes.size())
        return " has another size than the list says";
    if (!line.fileHash.isEmpty() && line.fileHash != hashOf(TCG_HASH_ALGORITHM_ID_SHA256, bytes))
        return " has another SHA-256 than the list says";
    return std::string();
}

ListFiles readListFiles(const std::string & listName, const ChangeList & list)
{
    ListFiles files;
    ListFileReader reader(listName, list.isUtef);
    for (size_t i = 0; i < list.lines.size(); i++) {
        const std::string given = uToUtf8(list.lines[i].file);
        const std::string name = besideFile(listName, given);
        UByteArray bytes = list.lines[i].bytes;
        std::string problem;
        if (!given.empty()) {
            const FileOfList & file = reader.read(given);
            bytes = file.bytes;
            problem = file.problem;
            if (problem.empty())
                problem = pinProblem(list.lines[i], bytes);
        }
        if (!problem.empty()) {
            const ListRemark remark = { list.lines[i].line, uFromUtf8(given + problem),
                                        std::vector<UModelIndex>() };
            files.unreadable.push_back(remark);
        }
        files.names.push_back(name);
        files.bytes.push_back(bytes);
    }
    return files;
}

namespace {

// Finds a name for the data of each change of a list that is saved
class ListSaver {
public:
    ListSaver(const std::string & name, const bool isUtefList) : listName(name), isUtef(isUtefList) { }
    std::string nameFor(const ImageChange & change);
    std::vector<NewFile> files; // Those that have to be written

private:
    std::string listName;
    bool isUtef;
    FilesByName known;

    std::string folder() const { return listName.substr(0, listName.size() - nameAlone(listName).size()); }
    bool canName(const std::string & name, const std::string & source, const UByteArray & bytes) const;
    std::string nameOfSource(const ImageChange & change);
    std::string nameOfNewFile(const UByteArray & bytes);
};

} // namespace

// Whether a line can have a name for the file a change came from. A list in the exchange format takes only names
// that every reader does
bool ListSaver::canName(const std::string & name, const std::string & source, const UByteArray & bytes) const
{
    if (!isUtef)
        return canNameFile(name) && besideFile(listName, name) == source;
    UByteArray found;
    std::string problem;
    return canNamePayload(name) && readFileBelow(folderOf(listName), name, found, problem) && found == bytes;
}

// The name of the file a change came from, as a line has it, or nothing if it can't lead to the same data
std::string ListSaver::nameOfSource(const ImageChange & change)
{
    const std::string source = uToUtf8(change.source);
    UByteArray bytes;
    if (source.empty() || !known.read(source, bytes) || bytes != change.bytes)
        return std::string();
    const std::string front = folder();
    std::string name = source;
    if (source.compare(0, front.size(), front) == 0)
        name = source.substr(front.size());
#if defined(_WIN32)
    if (isUtef)
        std::replace(name.begin(), name.end(), '\\', '/');
#endif
    return canName(name, source, bytes) ? name : std::string();
}

// A file beside the list that has the data already, or gets it
std::string ListSaver::nameOfNewFile(const UByteArray & bytes)
{
    std::set<std::string> taken;
    for (size_t i = 0; i < files.size(); i++) {
        if (files[i].bytes == bytes)
            return nameAlone(files[i].name);
        taken.insert(files[i].name);
    }
    // The name of the list can have characters that a name in the exchange format can't
    std::string front = listName + ".";
    if (isUtef && !canNamePayload(nameAlone(front) + "1.bin"))
        front = folder() + "changes.utef.";
    NewFile file = { std::string(), bytes, true };
    for (unsigned number = 1; file.name.empty(); number++) {
        const std::string name = front + std::to_string(number) + ".bin";
        UByteArray older;
        if (known.read(name, older) && older == bytes)
            return nameAlone(name);
        if (!isThere(name) && taken.count(name) == 0)
            file.name = name;
    }
    files.push_back(file);
    return nameAlone(file.name);
}

std::string ListSaver::nameFor(const ImageChange & change)
{
    if (change.kind == ChangeKinds::Remove || change.kind == ChangeKinds::Keep)
        return std::string();
    const std::string name = nameOfSource(change);
    return name.empty() ? nameOfNewFile(change.bytes) : name;
}

static bool isUtefName(const std::string & name)
{
    static const std::string ending = ".utef";
    if (name.size() < ending.size())
        return false;
    for (size_t i = 0; i < ending.size(); i++) {
        const char letter = name[name.size() - ending.size() + i];
        const bool isLarge = letter >= 'A' && letter <= 'Z';
        if (letter != ending[i] && (!isLarge || letter - 'A' + 'a' != ending[i]))
            return false;
    }
    return true;
}

std::vector<NewFile> listToFiles(const ParsedImage & image, const std::vector<ImageChange> & changes,
                                 const std::string & listName, const std::string & version)
{
    ListSaver saver(listName, isUtefName(listName));
    std::vector<ImageChange> named = changes;
    for (size_t i = 0; i < named.size(); i++)
        named[i].source = uFromUtf8(saver.nameFor(named[i]));
    std::vector<NewFile> files = saver.files;
    const ChangeList list = changeListOf(image, named);
    NewFile file = { listName, UByteArray(), false };
    if (isUtefName(listName))
        file.bytes = writeUtefChanges(image, list, "UEFITool", version);
    else
        file.bytes = writeChangeList(list);
    files.push_back(file);
    return files;
}

std::string outputProblem(const std::string & name, const std::string & image,
                          const std::vector<std::string> & used)
{
    const std::string folder = folderOf(name);
    if (!isThere(folder))
        return "The folder for " + name + " isn't there";
    if (isNoFile(name))
        return name + " isn't a file that can be replaced";
    if (isSameFile(name, image))
        return name + " is the image the changes are for, which stays as it is";
    for (size_t i = 0; i < used.size(); i++) {
        if (isSameFile(name, used[i]))
            return name + " is a file that the changes come from, which stays as it is";
    }
    if (!takesNewFiles(folder))
        return "No new file can be made in the folder for " + name;
    if (isProtected(name))
        return name + " is write-protected, so it stays as it is";
    return std::string();
}
