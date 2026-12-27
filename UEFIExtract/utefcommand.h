/* utefcommand.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef UTEFCOMMAND_H
#define UTEFCOMMAND_H

#include <vector>

#include "../common/basetypes.h"
#include "../common/buildeffects.h"
#include "../common/ustring.h"

// The command utef of UEFIExtract, which prints the tree for other programs. The format is in common/utef/utef.md,
// and nothing else goes to the standard output, not even if the command fails
class UtefCommand {
public:
    UtefCommand() : hasInfo(false) { }

    // Reads the arguments behind the word utef. With any result but success the problem says what is wrong
    USTATUS readArguments(const std::vector<UString> & arguments, UString & problem);
    // Prints the tree, and writes the data file first if one was asked for
    USTATUS run(const ParsedImage & image, const UString & imagePath, UString & problem) const;
    // Prints a stream that says why there is no tree. The image is NULL if it can't be read
    static void printProblem(const USTATUS status, const UString & problem, const UByteArray* image);

private:
    bool hasInfo;
    UString dataPath;
};

#endif // UTEFCOMMAND_H
