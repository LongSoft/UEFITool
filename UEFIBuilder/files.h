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

#include <string>
#include <vector>

#include "../common/ubytearray.h"

// The files of a run. All names are UTF-8, also on Windows, where the system has another code page for them

// The words behind the name of the program
std::vector<std::string> systemArguments(int argc, char* argv[]);

// Reads all of a file. False if it can't be read, or is too large for a byte array
bool readFile(const std::string & name, UByteArray & bytes);

bool isThere(const std::string & name);

// Whether the name is taken by something that isn't a file, such as a folder or a device
bool isNoFile(const std::string & name);

// Whether both names lead to one file, in whatever spelling or through a link. False if one of them isn't there
bool isSameFile(const std::string & first, const std::string & second);

struct NewFile {
    std::string name;
    UByteArray bytes;
};

// Writes files under other names first and then gives them their own, so that nobody finds a part of one. If one
// can't be written, all files that had the names stay as they were. Returns how many got their names, in their
// order: only a name that can't be given at the end leaves those in front of it
size_t writeFiles(const std::vector<NewFile> & files);

bool writeFile(const std::string & name, const UByteArray & bytes);

bool removeFile(const std::string & name);

// The name of a file without its folders
std::string nameAlone(const std::string & name);

// A name that is relative to the folder another file is in, as one for the working directory
std::string besideFile(const std::string & file, const std::string & name);

#endif // FILES_H
