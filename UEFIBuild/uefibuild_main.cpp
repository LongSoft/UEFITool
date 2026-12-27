/* uefibuild_main.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <cstdio>
#include <cstdlib>
#include <new>

#include "../common/databases.h"
#include "../common/console.h"
#include "uefibuild.h"

// Without this the program would be aborted, which some systems report with the code for a refused change
static void stopWithoutMemory()
{
    std::fputs("UEFIBuild: There isn't enough memory\n", stderr);
    std::_Exit(ExitCodes::NoMemory);
}

int main(int argc, char* argv[])
{
    std::set_new_handler(stopWithoutMemory);
    initGuidDatabase("guids.csv");
    return runBuilder(systemArguments(argc, argv), systemOutput(), systemErrors());
}
