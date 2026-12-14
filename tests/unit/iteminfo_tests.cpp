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

TEST_CASE("Item info shows the first and the last address of a range with all their digits")
{
    ItemInfo info;
    info.range("Flash range", 0x1000, 0x1FFFF);
    CHECK(str(info.toString()) == "Flash range: 00001000h-0001FFFFh\n");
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

TEST_CASE("Item info has one wording for every result")
{
    ItemInfo info;
    info.result("Signature", true);
    info.result("Header signature", false);
    info.notVerified("Hash", "the range is empty");
    CHECK(str(info.toString())
          == "Signature: valid\nHeader signature: invalid\nHash: not verified, the range is empty\n");
}

TEST_CASE("Item info shows the meaning of a value behind it")
{
    ItemInfo info;
    info.named("Kind", 0x81, UString("raw data"));
    info.named("Method", 1, UString("RSA"), 2);
    CHECK(str(info.toString()) == "Kind: 81h (raw data)\nMethod: 01h (RSA)\n");
}

TEST_CASE("Item info names the bits of a value, and shows the ones without a name as a number")
{
    ItemInfo info;
    info.bits("Protection", 0x03, { "read", "write" }, 2);
    info.bits("Protection", 0x00, { "read", "write" }, 2);
    info.bits("Protection", 0x15, { "read", "write" });
    info.bits("Protection", 0x07, { "read", NULL, "write" });
    CHECK(str(info.toString())
          == "Protection: 03h (read, write)\nProtection: 00h (none)\nProtection: 15h (read, unknown 14h)\n"
             "Protection: 7h (read, write, unknown 2h)\n");
}

TEST_CASE("Item info puts the names of bits below the value when they don't fit on its line")
{
    // "Flags: 7h (a, b, " and ")" have 18 characters
    const std::string fits(42, 'c');
    const std::string tooLong(43, 'c');
    ItemInfo info;
    info.bits("Flags", 7, { "a", "b", fits.c_str() });
    info.bits("Flags", 7, { "a", "b", tooLong.c_str() });
    CHECK(str(info.toString()) == "Flags: 7h (a, b, " + fits + ")\nFlags: 7h\n  a\n  b\n  " + tooLong + "\n");
}

TEST_CASE("Item info takes over the lines of another one")
{
    ItemInfo device;
    device.text("Vendor", UString("Acme"));
    ItemInfo info;
    info.number("Bus", 1);
    info.add(device);
    info.add(ItemInfo());
    CHECK(str(info.toString()) == "Bus: 1\nVendor: Acme\n");
}
