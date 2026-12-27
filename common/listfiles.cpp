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

#include <set>

#include "listresolver.h"

ListFiles readListFiles(const std::string & listName, const ChangeList & list)
{
    ListFiles files;
    FilesByName filesByName;
    for (size_t i = 0; i < list.lines.size(); i++) {
        const std::string given = uToUtf8(list.lines[i].file);
        const std::string name = besideFile(listName, given);
        UByteArray bytes = list.lines[i].bytes;
        if (!name.empty() && !filesByName.read(name, bytes)) {
            const ListRemark remark = { list.lines[i].line, uFromUtf8(given + " can't be read"),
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
    explicit ListSaver(const std::string & name) : listName(name) { }
    std::string nameFor(const ImageChange & change);
    std::vector<NewFile> files; // Those that have to be written

private:
    std::string listName;
    FilesByName known;

    std::string nameOfSource(const ImageChange & change);
    std::string nameOfNewFile(const UByteArray & bytes);
};

} // namespace

// The name of the file a change came from, as a line has it, or nothing if it can't lead to the same data
std::string ListSaver::nameOfSource(const ImageChange & change)
{
    const std::string source = uToUtf8(change.source);
    UByteArray bytes;
    if (source.empty() || !known.read(source, bytes) || bytes != change.bytes)
        return std::string();
    const std::string folder = listName.substr(0, listName.size() - nameAlone(listName).size());
    std::string name = source;
    if (source.compare(0, folder.size(), folder) == 0)
        name = source.substr(folder.size());
    if (!canNameFile(name) || besideFile(listName, name) != source)
        return std::string();
    return name;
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
    NewFile file = { std::string(), bytes };
    for (unsigned number = 1; file.name.empty(); number++) {
        const std::string name = listName + "." + std::to_string(number) + ".bin";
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

std::vector<NewFile> listToFiles(const ParsedImage & image, const std::vector<ImageChange> & changes,
                                 const std::string & listName)
{
    ListSaver saver(listName);
    std::vector<ImageChange> named = changes;
    for (size_t i = 0; i < named.size(); i++)
        named[i].source = uFromUtf8(saver.nameFor(named[i]));
    std::vector<NewFile> files = saver.files;
    const NewFile list = { listName, writeChangeList(changeListOf(image, named)) };
    files.push_back(list);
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
