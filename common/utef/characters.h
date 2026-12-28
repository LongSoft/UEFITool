/* characters.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef CHARACTERS_H
#define CHARACTERS_H

#include <string>
#include <vector>

#include "../basetypes.h"

// Texts in UTF-8, character by character

// The size of the character at the offset, or 0 if there is none. Then badSize is how many bytes of one are there
size_t characterSizeAt(const std::string & text, const size_t offset, size_t & badSize);

std::string utf8Of(const UINT32 character);

// The same text with U+FFFD in place of all that is no character
std::string wholeCharacters(const std::string & text);

// How many characters a text in UTF-8 has
size_t characterCount(const std::string & text);

// The beginning of a text that has more characters than allowed, with "..." as the last three
std::string shortened(const std::string & text, const size_t mostCharacters);

// All characters of a text, with U+FFFD in place of what is none
std::vector<UINT32> charactersOf(const std::string & text);

// Those that control a terminal or a printer, such as the escape character
bool isControlCharacter(const UINT32 character);

// Those that nobody sees, such as the ones that turn the direction of a text
bool isFormatCharacter(const UINT32 character);

// Whether a text surely is in the normal form C of Unicode. False also for rare characters that nobody has to use
// in a name, as telling them apart takes tables of thousands of them
bool isComposed(const std::string & text);

// A text from another program as a part of a message: in one line, without such characters, and not too long
std::string printable(const std::string & text);

#endif // CHARACTERS_H
