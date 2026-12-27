/* utefcommand.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "utefcommand.h"

#include <iostream>
#include <string>

#include "../common/console.h"
#include "../common/files.h"
#include "../common/filesystem.h"
#include "../common/utef/lines.h"
#include "../common/utef/treewriter.h"
#include "../version.h"

static const char programName[] = "UEFIExtract";

USTATUS UtefCommand::readArguments(const std::vector<UString> & arguments, UString & problem)
{
    for (size_t i = 0; i < arguments.size(); i++) {
        const UString & word = arguments[i];
        if (word == UString("--info") && !hasInfo) {
            hasInfo = true;
        }
        else if (word == UString("--data")
                 && dataPath.isEmpty()
                 && i + 1 < arguments.size()
                 && !arguments[i + 1].isEmpty()) {
            i++;
            dataPath = getAbsPath(arguments[i]);
        }
        else if (word == UString("--data")) {
            problem = UString("--data needs the name of one file");
            return U_INVALID_PARAMETER;
        }
        else {
            problem = usprintf("unknown argument \"%s\" of utef", word.toLocal8Bit());
            return U_INVALID_PARAMETER;
        }
    }
    return U_SUCCESS;
}

USTATUS UtefCommand::run(const ParsedImage & image, const UString & imagePath, UString & problem) const
{
    if (!dataPath.isEmpty() && isSameFile(uToUtf8(dataPath), uToUtf8(imagePath))) {
        problem = usprintf("\"%s\" is the image itself, which stays as it is", dataPath.toLocal8Bit());
        return U_INVALID_PARAMETER;
    }
    const UtefTreeWriter writer(image, programName, utefVersion(PROGRAM_VERSION));
    UByteArray data;
    const UByteArray* writtenData = NULL;
    if (!dataPath.isEmpty()) {
        data = writer.data();
        if (data.isEmpty()) {
            problem = UString("the unpacked data are too much for one file");
            return U_OUT_OF_RESOURCES;
        }
        if (writeBufferIntoFile(dataPath, data, false)) {
            problem = UString("cannot write the data file");
            return U_FILE_WRITE;
        }
        writtenData = &data;
    }
    keepLineFeeds();
    writer.write(std::cout, writtenData, hasInfo);
    std::cout.flush();
    if (!std::cout) {
        problem = UString("cannot write the whole tree");
        return U_FILE_WRITE;
    }
    return U_SUCCESS;
}

void UtefCommand::printProblem(const USTATUS status, const UString & problem, const UByteArray* image)
{
    // Fixed names of the schema
    const char* exit = "wrong-file";
    if (status == U_INVALID_PARAMETER)
        exit = "wrong-arguments";
    else if (status == U_OUT_OF_RESOURCES)
        exit = "no-memory";
    keepLineFeeds();
    JsonObject start = utefStart("tree", programName, utefVersion(PROGRAM_VERSION));
    if (image)
        start.object("image", utefFile(*image));
    std::cout << start.str() << "\n" << utefProblem(std::string(problem.toLocal8Bit())).str() << "\n";
    std::cout << utefEnd(exit, status).str() << "\n";
    std::cout.flush();
}
