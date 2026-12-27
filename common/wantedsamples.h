/* wantedsamples.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Asks the user for images that would help UEFITool to learn something new.
 */

#ifndef WANTEDSAMPLES_H
#define WANTEDSAMPLES_H

#include <vector>

#include "basetypes.h"
#include "treemodel.h"

struct ParserContext;

// Remember what processors a valid microcode update is for
void noteIntelProcessors(ParserContext & context, const std::vector<UINT32> & cpuIds,
                         const UModelIndex & microcode);
void noteAmdProcessor(ParserContext & context, const UINT16 processorId, const UINT32 cpuId,
                      const UModelIndex & microcode);

// Adds at most one message for an image, once all of its microcode and variables are in the tree. It is only text:
// nothing is sent anywhere
void askForSample(ParserContext & context);

#endif // WANTEDSAMPLES_H
