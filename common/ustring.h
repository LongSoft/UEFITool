/* ustring.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef USTRING_H
#define USTRING_H

#if defined(QT_CORE_LIB)
// Use Qt class, if Qt is available
#include <QString>
#define UString     QString
#define findreplace replace
#else
// Use Bstrlib
#define BSTRLIB_DOESNT_THROW_EXCEPTIONS
#include "bstrlib/bstrwrap.h"
#define UString CBString
#endif // QT_CORE_LIB

#if defined(__clang__) || defined(__GNUC__)
#define ATTRIBUTE_FORMAT_(t, f, a) __attribute__((format(t, f, a)))
#else
#define ATTRIBUTE_FORMAT_(t, f, a)
#endif

UString usprintf(const char* fmt, ...) ATTRIBUTE_FORMAT_(printf, 1, 2);
UString urepeated(char c, int len);
// Decodes UCS-2 LE from at most max_len bytes, UCS-2 strings in images aren't always NUL-terminated
UString uFromUcs2(const char* str, size_t max_len);
// Decodes an 8-bit string from an image as Latin-1, up to a NUL character or max_len bytes
UString uFromLatin1(const char* str, size_t max_len);

#endif // USTRING_H
