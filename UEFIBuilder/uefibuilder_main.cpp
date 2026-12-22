/* uefibuilder_main.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <iostream>

#include "../common/databases.h"
#include "files.h"
#include "uefibuilder.h"

int main(int argc, char* argv[])
{
    initGuidDatabase("guids.csv");
    return runBuilder(systemArguments(argc, argv), std::cout, std::cerr);
}
