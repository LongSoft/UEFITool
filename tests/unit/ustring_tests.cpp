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
