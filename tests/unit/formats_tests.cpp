/* formats_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The table of the formats the raw area search finds.
 */

#include "unit_tests.h"
#include "../../common/formats/formats.h"

// The search takes the first format with a value, and the parser the first one with an item type, so a second
// format with either would never be reached
TEST_CASE("Every format of the raw area search is found by its value and its item type")
{
    for (size_t i = 0; i < rawAreaFormatCount; i++) {
        const RawAreaFormat & format = rawAreaFormats[i];
        CAPTURE(i);
        CHECK((rawAreaFormatByValue(format.value) == &format));
        CHECK((rawAreaFormatByType(format.itemType) == &format));
        CHECK((format.size != NULL));
        CHECK((format.parse != NULL));
    }
    CHECK((rawAreaFormatByValue(0) == NULL));
    CHECK((rawAreaFormatByValue(0xFFFFFFFF) == NULL));
}
