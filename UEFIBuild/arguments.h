/* arguments.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef ARGUMENTS_H
#define ARGUMENTS_H

#include <string>
#include <vector>

#include "../common/basetypes.h"

// What a user asks for. Names of files are UTF-8
struct Arguments {
    bool asksForHelp;
    bool asksForVersion;
    bool isPlan; // Nothing is written
    bool showsLog;
    bool isUtef; // For other programs. It is known even if the other words are wrong
    std::string image;
    std::string list;    // The name of a list of changes, or empty
    std::string command; // A line of such a list instead, or empty
    std::vector<std::string> listWords; // All words for it, without those that only name the image and the new one
    std::string output;
    std::vector<UINT8> allowed; // RiskKinds

    Arguments() : asksForHelp(false), asksForVersion(false), isPlan(false), showsLog(false), isUtef(false) { }
};

// Reads the words behind the name of the program. Returns false, and says why, if they can't be meant that way
bool readArguments(const std::vector<std::string> & words, Arguments & arguments, std::string & problem);

#endif // ARGUMENTS_H
