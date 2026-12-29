/* layoutlog.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Builds that change the sizes and the number of the items, and what goes wrong in them.
 */

#ifndef LAYOUTLOG_H
#define LAYOUTLOG_H

#include <cstddef>
#include <ostream>

#include "../../common/buildeffects.h"
#include "snapshottext.h"

// Grows, shrinks, removes and doubles files and sections, in volumes of the image and in packed ones, each in a
// build of its own. Compares what the parser makes of the result with the tree before it, item by item, and writes
// all that is neither the change nor follows from it. An image gets as many of the builds as asked for, and which
// ones depends on its size
void dumpLayouts(std::ostream & out, const ParsedImage & image, const bool bruteForce, const size_t count);

#endif // LAYOUTLOG_H
