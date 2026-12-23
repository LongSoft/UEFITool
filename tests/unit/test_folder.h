/* test_folder.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 A folder for the files of a test, which is empty and gone after it.
 */

#ifndef TEST_FOLDER_H
#define TEST_FOLDER_H

#include <string>
#include <vector>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../../UEFIBuilder/files.h"
#include "image_helpers.h"
#include "unit_tests.h"

struct TestFolder {
    std::string path;
    std::vector<std::string> names;

    explicit TestFolder(const std::string & name) : path(name)
    {
#if defined(_WIN32)
        REQUIRE(_mkdir(name.c_str()) == 0);
#else
        REQUIRE(mkdir(name.c_str(), S_IRWXU) == 0);
#endif
    }

    // Removing the folder fails when a file is in it that the test hasn't named
    ~TestFolder()
    {
        for (size_t i = 0; i < names.size(); i++)
            removeFile(names[i]);
#if defined(_WIN32)
        CHECK(_rmdir(path.c_str()) == 0);
#else
        CHECK(rmdir(path.c_str()) == 0);
#endif
    }

    // The path of a file that the test may make
    std::string file(const std::string & name)
    {
        names.push_back(path + "/" + name);
        return names.back();
    }

    std::string file(const std::string & name, const std::string & bytes)
    {
        const std::string filePath = file(name);
        REQUIRE(writeFile(filePath, toBytes(bytes)));
        return filePath;
    }
};

// Protects a file against writing, or takes that away again, without which Windows doesn't remove it
inline void setProtected(const std::string & name, const bool isOn)
{
#if defined(_WIN32)
    const int mode = isOn ? _S_IREAD : _S_IREAD | _S_IWRITE;
    REQUIRE(_chmod(name.c_str(), mode) == 0);
#else
    const mode_t mode = isOn ? S_IRUSR : S_IRUSR | S_IWUSR;
    REQUIRE(chmod(name.c_str(), mode) == 0);
#endif
}

// The user root may write everything, whatever is protected
inline bool isRoot()
{
#if defined(_WIN32)
    return false;
#else
    return geteuid() == 0;
#endif
}

inline std::string contentOf(const std::string & name)
{
    UByteArray bytes;
    if (!readFile(name, bytes))
        return "can't be read";
    return std::string(bytes.constData(), (size_t)bytes.size());
}

#endif // TEST_FOLDER_H
