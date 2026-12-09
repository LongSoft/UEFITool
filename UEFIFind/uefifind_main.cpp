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
#include "../common/guiddatabase.h"
#include "../common/utility.h"
#include "uefifind.h"

// Says on stderr why the tool stops and returns the error code, so a failure is never only an exit code to
// look up
static int fail(const USTATUS status, const UString & message)
{
    std::cerr << "UEFIFind: " << message.toLocal8Bit() << std::endl;
    return (int)status;
}

// clang-format off
void print_usage()
{
    std::cout << "UEFIFind " PROGRAM_VERSION << std::endl <<
        "Usage: UEFIFind {-h | --help | -v | -version}" << std::endl <<
        "       UEFIFind imagefile {header | body | all} {list | count | sections} pattern" << std::endl <<
        "         sections lists each file GUID with the type of the section the pattern is in, FF if none," <<
        std::endl <<
        "         as UEFIExtract -t takes it." << std::endl <<
        "       UEFIFind imagefile file patternsfile" << std::endl;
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
        if (modeArg == UString("header"))
            mode = SEARCH_MODE_HEADER;
        else if (modeArg == UString("body"))
            mode = SEARCH_MODE_BODY;
        else if (modeArg == UString("all"))
            mode = SEARCH_MODE_ALL;
        else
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
        result = w.init(inputArg);
        if (result)
            return fail(result,
                        usprintf("cannot parse \"%s\": %s", inputArg.toLocal8Bit(),
                                 errorCodeToUString(result).toLocal8Bit()));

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
            return fail(result,
                        usprintf("cannot parse \"%s\": %s", inputArg.toLocal8Bit(),
                                 errorCodeToUString(result).toLocal8Bit()));

        // Perform searches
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
            if (list.at(0) == UString("header"))
                mode = SEARCH_MODE_HEADER;
            else if (list.at(0) == UString("body"))
                mode = SEARCH_MODE_BODY;
            else if (list.at(0) == UString("all"))
                mode = SEARCH_MODE_ALL;
            else {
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

            // Go find the supplied pattern
            UString found;
            result = w.find(mode, count, list.at(2), found, sections);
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
