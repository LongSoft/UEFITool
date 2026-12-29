/* console_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the command line and the usual streams of the console tools.
 */

#include <iostream>
#include <string>
#include <vector>

#include "../../common/console.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("console");

#if defined(_WIN32)

TEST_CASE("The words of a command line keep the letters that the system's code page lacks")
{
    const std::wstring program = L"\"C:\\a b\\UEFIBuild.exe\"";
    const std::vector<std::string> words = wordsOf((program + L" \"b\u00E4r \u0416.bin\" remove \"\"").c_str());
    REQUIRE(words.size() == 3);
    CHECK(words[0] == "b\xC3\xA4r \xD0\x96.bin");
    CHECK(words[1] == "remove");
    CHECK(words[2].empty());
    CHECK(wordsOf(program.c_str()).empty());
}

#else

TEST_CASE("The words of a run are those behind the name of the program")
{
    char program[] = "UEFIBuild";
    char first[] = "image.bin";
    char second[] = "a b";
    char* words[] = { program, first, second };
    const std::vector<std::string> found = systemArguments(3, words);
    REQUIRE(found.size() == 2);
    CHECK(found[0] == "image.bin");
    CHECK(found[1] == "a b");
    CHECK(systemArguments(0, words).empty());
}

TEST_CASE("Text goes to the usual streams")
{
    CHECK(&systemOutput() == &std::cout);
    CHECK(&systemErrors() == &std::cerr);
}

#endif

TEST_CASE("The usual streams are as before once the ones for a console are gone")
{
    std::streambuf* const output = std::cout.rdbuf();
    std::streambuf* const errors = std::cerr.rdbuf();
    {
        const ConsoleStreams streams;
        CHECK(std::cout.rdbuf() == systemOutput().rdbuf());
        CHECK(std::cerr.rdbuf() == systemErrors().rdbuf());
    }
    CHECK(std::cout.rdbuf() == output);
    CHECK(std::cerr.rdbuf() == errors);
}

TEST_SUITE_END();

}
