/* knownprocessors.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The processors that UEFITool knows, by the microcode updates for them.
 */

#ifndef KNOWNPROCESSORS_H
#define KNOWNPROCESSORS_H

#include "basetypes.h"

// Whether a processor is in the list, whatever its stepping
bool isKnownIntelProcessor(const UINT32 cpuId);
// By the processor ID of a microcode update, which is shorter than the CPUID
bool isKnownAmdProcessor(const UINT16 processorId);
bool isXeon6(const UINT32 cpuId);

#endif // KNOWNPROCESSORS_H
