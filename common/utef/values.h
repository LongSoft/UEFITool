/* values.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef VALUES_H
#define VALUES_H

#include <string>

#include "../basetypes.h"
#include "../ubytearray.h"

// The forms of texts in UTEF that stand for something else. A reader refuses a field that has another one

// Whole bytes in hex digits. In a pattern, a "." stands for a digit that can be any or stays as it is
bool isUtefBytes(const std::string & text);
bool isUtefPattern(const std::string & text);
UByteArray utefBytes(const std::string & digits);

bool readUtefHash(const std::string & text, UByteArray & hash);
bool readUtefGuid(const std::string & text, EFI_GUID & guid);

// An address or a value of the processor, such as "0x906ea"
bool readUtefHex(const std::string & text, UINT64 & number);

// Rows from the root on, such as "0.2.5"
bool isUtefPath(const std::string & text);

// One of several items, such as "2/3" for the second one of three
bool readUtefWhich(const std::string & text, UINT64 & which, UINT64 & count);

// What is wrong with the name of a file in a list, or nothing. It has to lead to one below the folder of the list
// on every system
std::string payloadNameProblem(const std::string & name);

// Whether a list that is written can have the name, so that every reader takes it
bool canNamePayload(const std::string & name);

#endif // VALUES_H
