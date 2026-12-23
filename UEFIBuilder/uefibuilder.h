/* uefibuilder.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef UEFIBUILDER_H
#define UEFIBUILDER_H

#include <ostream>
#include <string>
#include <vector>

#include "../common/basetypes.h"

// How a run ended, for scripts. Only the first one leaves a new image and its log, and with all others every file
// stays as it was. A plan has the same ones
namespace ExitCodes {
enum : UINT8 {
    Done = 0,
    WrongArguments = 1,
    WrongList = 2, // It has a mistake, or doesn't fit the image
    Refused = 3,
    OpenQuestions = 4,
    NothingToChange = 5,
    WrongFile = 6, // One can't be read or written, or isn't an image
    NoMemory = 7   // Ends the program wherever it is
};
}

// Does what the words behind the name of the program ask for. What is found out goes to one stream, and why there
// is no new image to the other
UINT8 runBuilder(const std::vector<std::string> & words, std::ostream & out, std::ostream & err);

#endif // UEFIBUILDER_H
