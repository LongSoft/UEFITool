/* unit_tests.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Helpers shared by the unit tests, which build against either the Qt or the non-Qt common code.
 */

#ifndef UNIT_TESTS_H
#define UNIT_TESTS_H

#include <string>

#include "../third_party/doctest/doctest.h"
#include "../../common/ubytearray.h"
#include "../../common/ustring.h"

// A byte array from a NUL-terminated string, without the terminator
inline UByteArray ba(const char* s)
{
    return UByteArray(s, -1);
}

inline std::string str(const UString & s)
{
#if defined(QT_CORE_LIB)
    return s.toStdString();
#else
    return std::string(static_cast<const char*>(s), (size_t)s.length());
#endif
}

#endif // UNIT_TESTS_H
