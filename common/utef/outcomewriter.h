/* outcomewriter.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef OUTCOMEWRITER_H
#define OUTCOMEWRITER_H

#include <vector>

#include "../basetypes.h"
#include "../buildoutcome.h"
#include "../changelist.h"
#include "../ffsbuilder.h"
#include "../listresolver.h"
#include "../treemodel.h"
#include "lines.h"

// What changes lead to, in lines of UTEF, whose format is in utef.md. The items are those of the image as it was.
// Of long lists of items a line has only the first ones

// The names that the schema has for BuildResults, RefusalKinds and ReplaceErrors, NULL for any other number
const char* utefResultName(const UINT8 result);
const char* utefReasonName(const UINT8 kind);
const char* utefErrorName(const UINT8 error);

// What is said about lines of a list: a mistake, or that a line did nothing
void writeUtefRemarks(UtefLines & lines, const TreeModel & model, const std::vector<ListRemark> & remarks,
                      const bool areMistakes);

// The items that the lines of a list mean
void writeUtefResolved(UtefLines & lines, const TreeModel & model, const std::vector<ResolvedLine> & resolved);

// The first refusal, the questions with whether they are allowed, and the notes. Beside a refusal, open questions
// and all further refusals are notes
void writeUtefOutcome(UtefLines & lines, const TreeModel & model, const BuildOutcome & outcome,
                      const std::vector<UINT8> & allowed);

// The places in the new image are there only if it was saved
void writeUtefLog(UtefLines & lines, const TreeModel & model, const std::vector<BuildLogEntry> & log,
                  const bool isSaved);

#endif // OUTCOMEWRITER_H
