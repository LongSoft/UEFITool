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

namespace {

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
    const char latin[] = { (char)0xC0, 0, 'M', 0 }; // U+00C0
    CHECK(str(uFromUcs2(latin, sizeof(latin))) == "\xC3\x80M");
    const char zeroLow[] = { 0, 1, 'A', 0 }; // U+0100 has a zero low byte
    CHECK(str(uFromUcs2(zeroLow, sizeof(zeroLow)))
          == "\xC4\x80"
             "A");
    const char cjk[] = { 0x2D, 0x4E }; // U+4E2D
    CHECK(str(uFromUcs2(cjk, sizeof(cjk))) == "\xE4\xB8\xAD");
    // UCS-2 has no surrogate pairs, so a UTF-16 pair is two invalid characters
    const char pair[] = { 0x3D, (char)0xD8, 0x00, (char)0xDE, 'A', 0 };
    CHECK(str(uFromUcs2(pair, sizeof(pair)))
          == "\xEF\xBF\xBD\xEF\xBF\xBD"
             "A");
}

TEST_CASE("uFromLatin1 maps every byte to one character, up to a NUL or the field size")
{
    const char name[] = { 'E', 'R', 'T', (char)0xC0, (char)0xFF, 0, 'X' };
    CHECK(str(uFromLatin1(name, sizeof(name))) == "ERT\xC3\x80\xC3\xBF");
    CHECK(str(uFromLatin1(name, 3)) == "ERT");
    CHECK(str(uFromLatin1(name, 0)) == "");
}

TEST_CASE("UString is empty when it is made from nothing")
{
    CHECK(UString().isEmpty());
    CHECK(UString("").isEmpty());
    CHECK(UString().length() == 0);
    CHECK(str(UString()) == "");
    CHECK(UString() == UString(""));
    CHECK(UString() != UString("a"));
}

TEST_CASE("UString parts are the same on both backends at and past the ends")
{
    const UString s("abcdef");
    CHECK(str(s.left(2)) == "ab");
    CHECK(str(s.left(0)) == "");
    CHECK(str(s.left(6)) == "abcdef");
    CHECK(str(s.left(7)) == "abcdef");
    CHECK(str(s.left(-1)) == "abcdef");

    CHECK(str(s.mid(2)) == "cdef");
    CHECK(str(s.mid(2, 3)) == "cde");
    CHECK(str(s.mid(2, 9)) == "cdef");
    CHECK(str(s.mid(2, 0)) == "");
    CHECK(str(s.mid(6)) == "");
    CHECK(str(s.mid(9, 2)) == "");
    CHECK(str(s.mid(-2, 3)) == "a");
    CHECK(str(s.mid(-2, 2)) == "");
    CHECK(str(s.mid(-2)) == "abcdef");

    UString t("abcdef");
    t.chop(2);
    CHECK(str(t) == "abcd");
    t.chop(0);
    CHECK(str(t) == "abcd");
    t.chop(-3);
    CHECK(str(t) == "abcd");
    t.chop(9);
    CHECK(str(t) == "");
}

TEST_CASE("UString finds its parts the same on both backends")
{
    const UString s("abcabc");
    CHECK(s.startsWith(UString("ab")));
    CHECK(s.startsWith(UString("")));
    CHECK_FALSE(s.startsWith(UString("bc")));
    CHECK_FALSE(s.startsWith(UString("abcabcd")));
    CHECK(s.endsWith(UString("bc")));
    CHECK(s.endsWith(UString("")));
    CHECK_FALSE(s.endsWith(UString("ab")));
    CHECK_FALSE(s.endsWith(UString("xabcabc")));
    CHECK(s.contains(UString("ca")));
    CHECK(s.contains(UString("")));
    CHECK_FALSE(s.contains(UString("cc")));
    CHECK_FALSE(UString().contains(UString("a")));
}

TEST_CASE("UString replaces every occurrence once, from the first to the last")
{
    CHECK(str(UString("a, b, c").replace(UString(", "), UString("\n"))) == "a\nb\nc");
    CHECK(str(UString("aaa").replace(UString("aa"), UString("a"))) == "aa");
    CHECK(str(UString("aaa").replace(UString("a"), UString("aa"))) == "aaaaaa");
    CHECK(str(UString("abc").replace(UString("x"), UString("y"))) == "abc");
    CHECK(str(UString("abc").replace(UString("abc"), UString(""))) == "");
}

TEST_CASE("UString grows, also by itself")
{
    UString s("ab");
    s += UString("c");
    s += "d";
    s += UString();
    CHECK(str(s) == "abcd");
    s += s;
    CHECK(str(s) == "abcdabcd");
    CHECK(str(UString("a") + UString("b") + "c") == "abc");
    CHECK(str(UString() + UString()) == "");
    CHECK(str(UString("ab").leftJustified(4)) == "ab  ");
    CHECK(str(UString("ab").leftJustified(1)) == "ab");
    CHECK(str(UString().leftJustified(2)) == "  ");
    s.clear();
    CHECK(s.isEmpty());
}

TEST_CASE("usprintf has room for texts of every length")
{
    CHECK(str(usprintf("%Xh (%u)", 0x1Fu, 31u)) == "1Fh (31)");
    CHECK(str(usprintf("%s", "")) == "");
    const std::string text(5000, 'x');
    CHECK(str(usprintf("%s!", text.c_str())) == text + "!");
    CHECK(str(urepeated('-', 3)) == "---");
    CHECK(str(urepeated('-', 0)) == "");
}

TEST_CASE("Texts of users are UTF-8 both ways, with all of their bytes")
{
    const std::string text = "a \xD0\x91\xE2\x82\xAC";
    CHECK(uToUtf8(uFromUtf8(text)) == text);
    CHECK(uFromUtf8("\xC3\xA9") == uFromLatin1("\xE9", 1));
    CHECK(uToUtf8(uFromLatin1("\xE9", 1)) == "\xC3\xA9");
    CHECK(uToUtf8(UString()).empty());
}

TEST_CASE("UStrings are ordered by their characters, a beginning before the whole")
{
    CHECK(UString("a") < UString("b"));
    CHECK(UString("a") < UString("ab"));
    CHECK(UString() < UString("a"));
    CHECK_FALSE(UString("ab") < UString("a"));
    CHECK_FALSE(UString("a") < UString("a"));
    CHECK(UString("z") < uFromLatin1("\xE9", 1));
}

}
