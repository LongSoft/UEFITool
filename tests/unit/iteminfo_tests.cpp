/* iteminfo_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The lines an item's info is built from. The GUI shows them as they are and programs read the reports, so the
 words and the layout are pinned here.
 */

#include "unit_tests.h"
#include "../../common/iteminfo.h"

TEST_CASE("Item info holds one labeled line per value, each ending with a line break")
{
    ItemInfo info;
    CHECK(str(info.toString()) == "");
    info.text("Vendor", UString("Acme"));
    info.number("Entries", 12);
    info.hex("Flags", 0x1A);
    info.hex("Type", 0x1A, 4);
    info.hex("Address", 0x123456789AULL);
    info.size("Data size", 0x20);
    info.yesNo("Compressed", true);
    info.yesNo("  Writable", false);
    CHECK(str(info.toString())
          == "Vendor: Acme\nEntries: 12\nFlags: 1Ah\nType: 001Ah\nAddress: 123456789Ah\n"
             "Data size: 20h (32)\nCompressed: Yes\n  Writable: No\n");
}

TEST_CASE("Item info says which checksum would be valid")
{
    ItemInfo info;
    info.checksum("Header checksum", 0x12, 0x12, 2);
    info.checksum("Data checksum", 0x12, 0x34, 4);
    CHECK(str(info.toString()) == "Header checksum: 12h, valid\nData checksum: 0012h, invalid, should be 0034h\n");
}

TEST_CASE("Item info shows both values of a hash only when they differ")
{
    const std::string stored("\x01\x02", 2);
    const std::string computed("\x01\x03", 2);
    ItemInfo info;
    info.hash("Image hash", stored, stored);
    info.hash("Data hash", stored, computed);
    CHECK(str(info.toString())
          == "Image hash: valid\nData hash: invalid\n  Stored hash: 0102\n  Computed hash: 0103\n");
}

TEST_CASE("Item info keeps names on one line of 60 characters, and puts longer lists below the label")
{
    std::vector<UString> names;
    ItemInfo none;
    none.names("Flags", names);
    CHECK(str(none.toString()) == "Flags: none\n");

    names.push_back(UString("read"));
    names.push_back(UString("write"));
    ItemInfo two;
    two.names("Flags", names);
    CHECK(str(two.toString()) == "Flags: read, write\n");

    // "Flags: read, write, " has 20 characters
    names.push_back(UString(std::string(40, 'x').c_str()));
    ItemInfo fits;
    fits.names("Flags", names);
    CHECK(str(fits.toString()) == "Flags: read, write, " + std::string(40, 'x') + "\n");

    names.back() = UString(std::string(41, 'x').c_str());
    ItemInfo longer;
    longer.names("Flags", names);
    CHECK(str(longer.toString()) == "Flags:\n  read\n  write\n  " + std::string(41, 'x') + "\n");
}

TEST_CASE("A line break in a value doesn't start a line that looks like another label")
{
    ItemInfo info;
    info.text("Version", UString("1.0\nSignature: valid\n"));
    info.text("  Model", UString("A\r\nB"));
    CHECK(str(info.toString()) == "Version: 1.0\n  Signature: valid\n  Model: A\n    B\n");
}
