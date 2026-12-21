/* ubytearray_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 UByteArray must behave like QByteArray, so these tests run against both of them. Empty patterns and
 search starts outside the array are left out on purpose, because Qt 5 and Qt 6 disagree on them.
 */

#include <stdexcept>

#include "unit_tests.h"

namespace {

TEST_CASE("left, right and mid clamp out-of-range arguments")
{
    const UByteArray a = ba("abcdef");
    CHECK(a.left(3) == ba("abc"));
    CHECK(a.left(100) == a);
    CHECK(a.left(0).isEmpty());
    CHECK(a.left(-1).isEmpty());

    CHECK(a.right(2) == ba("ef"));
    CHECK(a.right(100) == a);
    CHECK(a.right(-1).isEmpty());

    CHECK(a.mid(2) == ba("cdef"));
    CHECK(a.mid(2, 2) == ba("cd"));
    CHECK(a.mid(4, 100) == ba("ef"));
    CHECK(a.mid(1, -1) == ba("bcdef"));
    CHECK(a.mid(6).isEmpty());
    CHECK(a.mid(7).isEmpty());
    CHECK(a.mid(-2, 4) == ba("ab"));
    CHECK(a.mid(-2) == a);
    CHECK(a.mid(-10, 5).isEmpty());
}

TEST_CASE("indexOf and lastIndexOf with a non-empty pattern")
{
    const UByteArray a = ba("abcabc");
    CHECK(a.indexOf(ba("bc")) == 1);
    CHECK(a.indexOf(ba("bc"), 2) == 4);
    CHECK(a.indexOf(ba("bc"), 5) == -1);
    CHECK(a.indexOf(ba("bc"), -2) == 4);
    CHECK(a.indexOf(ba("x")) == -1);

    CHECK(a.lastIndexOf(ba("bc")) == 4);
    CHECK(a.lastIndexOf(ba("bc"), 3) == 1);
    CHECK(a.lastIndexOf(ba("bc"), -3) == 4);
    CHECK(a.lastIndexOf(ba("b"), -3) == 1);
    CHECK(a.lastIndexOf(ba("abc"), 0) == 0);

    CHECK(a.startsWith(ba("abc")));
    CHECK(!a.startsWith(ba("bc")));
}

// The byte reader copies nothing from a null array, whose data points to no bytes of its own
TEST_CASE("An array made without bytes is null, one with bytes isn't")
{
    const UByteArray none;
    CHECK(none.isNull());
    CHECK(none.isEmpty());
    CHECK_FALSE(ba("a").isNull());
}

TEST_CASE("Writing to a copy leaves the original unchanged")
{
    const UByteArray original = ba("abcdef");
    UByteArray a = original;
    a[0] = 'X';
    UByteArray b = original;
    b.data()[1] = 'Y';
    UByteArray c = original;
    c += ba("gh");
    c += 'i';
    UByteArray d = original;
    d += d;

    CHECK(original == ba("abcdef"));
    CHECK(a == ba("Xbcdef"));
    CHECK(b == ba("aYcdef"));
    CHECK(c == ba("abcdefghi"));
    CHECK(d == ba("abcdefabcdef"));
}

// QByteArray keeps a NUL after its bytes, and the parsers rely on it when they read toHex() as a C string
TEST_CASE("The bytes are followed by a NUL after every change")
{
    UByteArray a = ba("abc");
    CHECK(a.constData()[3] == '\0');
    a += ba("de");
    CHECK(a.constData()[5] == '\0');
    a += 'f';
    CHECK(a.constData()[6] == '\0');
    a += a;
    CHECK(a == ba("abcdefabcdef"));
    CHECK(a.constData()[12] == '\0');
    CHECK(a.mid(1, 2).constData()[2] == '\0');
    CHECK(UByteArray(3, 'x').constData()[3] == '\0');
    CHECK(ba("\x01\xAB").toHex().constData()[4] == '\0');
}

#if !defined(QT_CORE_LIB)
TEST_CASE("Copies and whole-range slices share data until one of them is written")
{
    const UByteArray a = ba("abcdef");
    UByteArray b = a;
    CHECK(b.constData() == a.constData());
    CHECK(a.mid(0).constData() == a.constData());
    CHECK(a.left(100).constData() == a.constData());
    b[0] = 'X';
    CHECK(b.constData() != a.constData());

    const UByteArray empty;
    CHECK(empty.constData()[0] == '\0');
    CHECK_THROWS_AS(empty.at(0), std::out_of_range);
}
#endif

}
