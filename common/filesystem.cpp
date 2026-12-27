/* filesystem.c

Copyright (c) 2023, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

// Before our headers, as basetypes.h gives VOID a meaning that the headers of Windows don't expect. Without NOMINMAX
// these would make macros of min and max, which our headers use from the standard library
#if defined(_WIN32)
#if !defined(NOMINMAX)
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "filesystem.h"
#include "files.h"

#include <cstdio>
#include <string>

#if !defined(_WIN32)
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

// In UTF-8 on every system
static std::string nameOf(const UString & path)
{
#if defined(QT_CORE_LIB)
    return path.toStdString();
#else
    return std::string(path.toLocal8Bit());
#endif
}

bool readFileIntoBuffer(const UString & inPath, UByteArray & buf)
{
    return readFile(nameOf(inPath), buf);
}

USTATUS writeBufferIntoFile(const UString & path, const UByteArray & data, const bool isText)
{
#if defined(_WIN32)
    const wchar_t* const mode = isText ? L"w" : L"wb";
    FILE* const file = _wfopen(toSystem(nameOf(path)).c_str(), mode);
#else
    const char* const mode = isText ? "w" : "wb";
    FILE* const file = fopen(nameOf(path).c_str(), mode);
#endif
    if (!file)
        return U_FILE_OPEN;
    const size_t size = (size_t)data.size();
    const bool isWritten = size == 0 || fwrite(data.constData(), 1, size, file) == size;
    // What is still in a buffer is written when the file is closed, so that can fail too
    const bool isClosed = fclose(file) == 0;
    return isWritten && isClosed ? U_SUCCESS : U_FILE_WRITE;
}

#if defined(_WIN32)
bool isExistOnFs(const UString & path)
{
    return GetFileAttributesW(toSystem(nameOf(path)).c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool makeDirectory(const UString & dir)
{
    return CreateDirectoryW(toSystem(nameOf(dir)).c_str(), NULL) != 0;
}

bool removeDirectory(const UString & dir)
{
    return RemoveDirectoryW(toSystem(nameOf(dir)).c_str()) != 0;
}

UString getAbsPath(const UString & path)
{
    const std::string full = fromWide(fullName(toWide(nameOf(path))));
    return full.empty() ? path : UString(full.c_str());
}
#else
#if !defined(ACCESSPERMS)
#define ACCESSPERMS (S_IRWXU | S_IRWXG | S_IRWXO)
#endif
bool isExistOnFs(const UString & path)
{
    struct stat buf;
    return (stat(path.toLocal8Bit(), &buf) == 0);
}

bool makeDirectory(const UString & dir)
{
    return (mkdir(dir.toLocal8Bit(), ACCESSPERMS) == 0);
}

bool removeDirectory(const UString & dir)
{
    return (rmdir(dir.toLocal8Bit()) == 0);
}

UString getAbsPath(const UString & path)
{
    char* abs = realpath(path.toLocal8Bit(), nullptr);
    // Last is a non-standard extension for non-existent files
    UString new_path;
    if (abs)
        new_path = UString(abs);
    // realpath needs the path to exist, so a folder still to be made, such as a dump folder, gets the working
    // directory in front, as _fullpath gives on Windows. A relative path breaks once the working directory moves
    else if (path.length() && path[0] != '/') {
        char* cwd = static_cast<char*>(calloc(0x8000, 1));
        if (cwd && getcwd(cwd, 0x8000))
            new_path = UString(cwd) + UString("/") + path;
        else
            new_path = path;
        free(cwd);
    }
    else
        new_path = path;
    free(abs);
    return new_path;
}
#endif
