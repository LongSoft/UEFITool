/* ustring_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "unit_tests.h"

TEST_CASE("uFromUcs2 stops at a NUL character or at the end of the field")
{
    // No terminator inside the field, so the field size is the only limit
    const char s[] = { 'a', 0, 'b', 0, 'c', 0 };
    CHECK(str(uFromUcs2(s, sizeof(s))) == "abc");
    CHECK(str(uFromUcs2(s, 4)) == "ab");
    CHECK(str(uFromUcs2(s, 5)) == "ab");
    CHECK(str(uFromUcs2(s, 0)) == "");

    const char t[] = { 'a', 0, 0, 0, 'b', 0 };
    CHECK(str(uFromUcs2(t, sizeof(t))) == "a");
}

TEST_CASE("uFromUcs2 decodes UCS-2 characters outside of ASCII the same way on both backends")
{
    const char latin[] = { (char)0xC0, 0, 'M', 0 };                         // U+00C0
    CHECK(str(uFromUcs2(latin, sizeof(latin))) == "\xC3\x80M");
    const char zeroLow[] = { 0, 1, 'A', 0 };                                // U+0100 has a zero low byte
    CHECK(str(uFromUcs2(zeroLow, sizeof(zeroLow))) == "\xC4\x80" "A");
    const char cjk[] = { 0x2D, 0x4E };                                      // U+4E2D
    CHECK(str(uFromUcs2(cjk, sizeof(cjk))) == "\xE4\xB8\xAD");
    // UCS-2 has no surrogate pairs, so a UTF-16 pair is two invalid characters
    const char pair[] = { 0x3D, (char)0xD8, 0x00, (char)0xDE, 'A', 0 };
    CHECK(str(uFromUcs2(pair, sizeof(pair))) == "\xEF\xBF\xBD\xEF\xBF\xBD" "A");
}

TEST_CASE("uFromLatin1 maps every byte to one character, up to a NUL or the field size")
{
    const char name[] = { 'E', 'R', 'T', (char)0xC0, (char)0xFF, 0, 'X' };
    CHECK(str(uFromLatin1(name, sizeof(name))) == "ERT\xC3\x80\xC3\xBF");
    CHECK(str(uFromLatin1(name, 3)) == "ERT");
    CHECK(str(uFromLatin1(name, 0)) == "");
}
