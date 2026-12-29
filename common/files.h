/* files.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FILES_H
#define FILES_H

#include <map>
#include <string>
#include <vector>

#include "ubytearray.h"

// Files for all programs. All names are UTF-8, also on Windows, where the system has another code page for them

// Reads all of a file. False if it can't be read, or is too large for a byte array
bool readFile(const std::string & name, UByteArray & bytes);

// Reads a file below a folder, by a name with "/" between its parts that a list from anywhere can hold. No part of
// it may be a link, which could lead to another place. If it can't be read, the problem says why
bool readFileBelow(const std::string & folder, const std::string & name, UByteArray & bytes,
                   std::string & problem);

// Reads each file once, however often it is asked for, so that all who do get the same bytes and share them
class FilesByName {
public:
    bool read(const std::string & name, UByteArray & bytes);

private:
    std::map<std::string, UByteArray> known;
};

bool isThere(const std::string & name);

// Whether the name is taken by something that isn't a file, such as a folder or a device
bool isNoFile(const std::string & name);

// Whether there is a file that is protected against writing
bool isProtected(const std::string & name);

// Whether new files can be made in a folder
bool takesNewFiles(const std::string & folder);

// Whether both names lead to one file, in whatever spelling or through a link. False if one of them isn't there
bool isSameFile(const std::string & first, const std::string & second);

struct NewFile {
    std::string name;
    UByteArray bytes;
    bool replacesNone; // Its name isn't one that the user gave, so nothing may have it yet
};

// Writes files under other names first and then gives them their own, so that nobody finds a part of one. If one
// can't be written, none is, and all files that had the names stay as they were. Except on Windows, a new one gets
// the rights of the file it replaces, and a link stays one: the file that it leads to is replaced
bool writeFiles(const std::vector<NewFile> & files);

struct FileRename {
    std::string from;
    std::string to;
    bool replacesNone;
};

// Gives all files their new names, or none: what had a name before gets it back if a later one can't be given.
// The last name always has a file, the old or the new one, even if the program is stopped, so what matters most
// goes last
bool renameFiles(const std::vector<FileRename> & renames);

bool writeFile(const std::string & name, const UByteArray & bytes);

bool removeFile(const std::string & name);

// The name of a file without its folders
std::string nameAlone(const std::string & name);

// The folder a file is in, such as "." for a name alone
std::string folderOf(const std::string & name);

// A name that is relative to the folder another file is in, as one for the working directory
std::string besideFile(const std::string & file, const std::string & name);

#if defined(_WIN32)

std::wstring toWide(const std::string & text);
std::string fromWide(const std::wstring & wide);

// The name with all folders in front of it, or an empty one if the system knows none
std::wstring fullName(const std::wstring & name);

// The name to give to the system, which takes long ones only in a form of their own
std::wstring toSystem(const std::string & name);

#endif

#endif // FILES_H
