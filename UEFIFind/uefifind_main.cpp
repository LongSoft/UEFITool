/* uefifind_main.cpp

Copyright (c) 2018, LongSoft. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/
#include <iostream>
#include <fstream>
#include <string>
#include <vector>

#include "../version.h"
#include "../common/databases.h"
#include "../common/utility.h"
#include "uefifind.h"

// Says on stderr why the tool stops and returns the error code, so a failure is never only an exit code to
// look up
static int fail(const USTATUS status, const UString & message)
{
    std::cerr << "UEFIFind: " << message.toLocal8Bit() << std::endl;
    return (int)status;
}

// Says why an image can't be searched, as fail() does
static int failToParse(const USTATUS status, const UString & path)
{
    return fail(status,
                usprintf("cannot parse \"%s\": %s", path.toLocal8Bit(), errorCodeToUString(status).toLocal8Bit()));
}

// The scope a mode word stands for. The word deep searches everything as all does, but in the deep tree
static bool searchMode(const UString & word, UINT8 & mode, bool & deep)
{
    deep = word == UString("deep");
    if (word == UString("header"))
        mode = SEARCH_MODE_HEADER;
    else if (word == UString("body"))
        mode = SEARCH_MODE_BODY;
    else if (deep || word == UString("all"))
        mode = SEARCH_MODE_ALL;
    else
        return false;
    return true;
}

// clang-format off
void print_usage()
{
    std::cout << "UEFIFind " PROGRAM_VERSION << std::endl <<
        "Usage: UEFIFind {-h | --help | -v | -version}" << std::endl <<
        "       UEFIFind imagefile {header | body | all | deep} {list | count | sections} pattern" <<
        std::endl <<
        "         deep searches as all does, and also in the items of data that doesn't lead to UEFI PI," <<
        std::endl <<
        "         such as ME firmware, NVRAM stores and the FIT, which the other modes search as a whole." <<
        std::endl <<
        "         sections lists each file GUID with the type of the section the pattern is in, FF if none," <<
        std::endl <<
        "         as UEFIExtract -t takes it." << std::endl <<
        "       UEFIFind imagefile file patternsfile" << std::endl <<
        "         A pattern is hex digits, with . for any digit, or text:words for a text in ASCII or UTF-16," <<
        std::endl <<
        "         in small or capital letters. Each line of a file has a mode, a result and a pattern." <<
        std::endl;
}
// clang-format on

int main(int argc, char* argv[])
{
    UEFIFind w;
    USTATUS result;

    if (argc == 1) {
        print_usage();
        return U_SUCCESS;
    }
    else if (argc == 2) {
        UString arg = argv[1];
        if (arg == UString("-h") || arg == UString("--help")) {
            print_usage();
            return U_SUCCESS;
        }
        else if (arg == UString("-v") || arg == UString("--version")) {
            std::cout << PROGRAM_VERSION << std::endl;
            return U_SUCCESS;
        }
    }
    else if (argc == 5) {
        UString inputArg = argv[1];
        UString modeArg = argv[2];
        UString subModeArg = argv[3];
        UString patternArg = argv[4];

        // Get search mode
        UINT8 mode;
        bool deep;
        if (!searchMode(modeArg, mode, deep))
            return fail(U_INVALID_PARAMETER, usprintf("unknown search mode \"%s\"", modeArg.toLocal8Bit()));

        // Get result type
        bool count = false, sections = false;
        if (subModeArg == UString("count"))
            count = true;
        else if (subModeArg == UString("sections"))
            sections = true;
        else if (subModeArg != UString("list"))
            return fail(U_INVALID_PARAMETER, usprintf("unknown result type \"%s\"", subModeArg.toLocal8Bit()));

        // Parse input file
        result = w.init(inputArg, deep);
        if (result)
            return failToParse(result, inputArg);

        // Go find the supplied pattern
        UString found;
        result = w.find(mode, count, patternArg, found, sections);
        if (result)
            return fail(result,
                        usprintf("cannot search for \"%s\": %s", patternArg.toLocal8Bit(),
                                 errorCodeToUString(result).toLocal8Bit()));

        // Nothing is found
        if (found.isEmpty())
            return U_ITEM_NOT_FOUND;

        // Print result
        std::cout << found.toLocal8Bit();
        return U_SUCCESS;
    }
    else if (argc == 4) {
        UString inputArg = argv[1];
        UString modeArg = argv[2];
        UString patternArg = argv[3];

        // Get search mode
        if (modeArg != UString("file"))
            return fail(U_INVALID_PARAMETER, usprintf("unknown search mode \"%s\"", modeArg.toLocal8Bit()));

        // Open patterns file
        std::ifstream patternsFile(patternArg.toLocal8Bit());
        if (!isExistOnFs(patternArg) || !patternsFile)
            return fail(U_FILE_OPEN, usprintf("cannot read \"%s\"", patternArg.toLocal8Bit()));

        // Parse input file
        result = w.init(inputArg);
        if (result)
            return failToParse(result, inputArg);

        // Perform searches. The first line with the word deep parses the image again for a tree of its own
        UEFIFind deepTree;
        bool deepTreeParsed = false;
        bool somethingFound = false;
        while (!patternsFile.eof()) {
            std::string line;
            std::getline(patternsFile, line);
            // Use sharp symbol as commentary
            if (line.size() == 0 || line[0] == '#')
                continue;

            // Split the read line
            std::vector<UString> list;
            std::string::size_type prev = 0, curr = 0;
            while ((curr = line.find(' ', curr)) != std::string::npos) {
                std::string substring(line.substr(prev, curr - prev));
                list.push_back(UString(substring.c_str()));
                prev = ++curr;
            }
            list.push_back(UString(line.substr(prev, curr - prev).c_str()));

            if (list.size() < 3) {
                std::cout << line << std::endl << "skipped, too few arguments" << std::endl << std::endl;
                continue;
            }
            // Get search mode
            UINT8 mode;
            bool deep;
            if (!searchMode(list.at(0), mode, deep)) {
                std::cout << line << std::endl << "skipped, invalid search mode" << std::endl << std::endl;
                continue;
            }

            // Get result type
            bool count = false, sections = false;
            if (list.at(1) == UString("count"))
                count = true;
            else if (list.at(1) == UString("sections"))
                sections = true;
            else if (list.at(1) != UString("list")) {
                std::cout << line << std::endl << "skipped, invalid result type" << std::endl << std::endl;
                continue;
            }

            if (deep && !deepTreeParsed) {
                result = deepTree.init(inputArg, true);
                if (result)
                    return failToParse(result, inputArg);
                deepTreeParsed = true;
            }

            // A text can have spaces, so it goes up to the end of the line
            UString pattern = list.at(2);
            const std::string::size_type text = line.find(" " UEFIFIND_TEXT_PREFIX);
            if (text != std::string::npos)
                pattern = UString(line.substr(text + 1).c_str());

            // Go find the supplied pattern
            UString found;
            UEFIFind* finder = &w;
            if (deep)
                finder = &deepTree;
            result = finder->find(mode, count, pattern, found, sections);
            if (result) {
                std::cout
                    << line
                    << std::endl
                    << "skipped, find failed: "
                    << errorCodeToUString(result).toLocal8Bit()
                    << std::endl
                    << std::endl;
                continue;
            }

            if (found.isEmpty()) {
                // Nothing is found
                std::cout << line << std::endl << "nothing found" << std::endl << std::endl;
            }
            else {
                // Print result
                std::cout << line << std::endl << found.toLocal8Bit() << std::endl;
                somethingFound = true;
            }
        }

        // Nothing is found
        if (!somethingFound)
            return U_ITEM_NOT_FOUND;

        return U_SUCCESS;
    }

    print_usage();
    return U_INVALID_PARAMETER;
}
