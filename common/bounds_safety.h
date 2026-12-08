/* bounds_safety.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef BOUNDS_SAFETY_H
#define BOUNDS_SAFETY_H

// Bounds annotations of -fbounds-safety, checked at run time in C that Apple clang compiles with that flag, as
// the test builds do for the decompressors and digests. They keep a pointer's ABI, so checked C and unchecked
// C++ share structs and calls; the wide pointers that change it are left out. Elsewhere the macros are empty,
// and the names are ours because some systems define __counted_by as an attribute only struct fields may carry.
#if defined(__has_feature)
#if __has_feature(bounds_attributes)
#include <ptrcheck.h>
#define U_COUNTED_BY(N) __counted_by(N)
#define U_SIZED_BY(N) __sized_by(N)
#endif
#endif

#ifndef U_COUNTED_BY
#define U_COUNTED_BY(N)
#define U_SIZED_BY(N)
#endif

#endif // BOUNDS_SAFETY_H
