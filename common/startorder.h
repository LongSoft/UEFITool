/* startorder.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef STARTORDER_H
#define STARTORDER_H

#include <string>
#include <vector>

#include "treemodel.h"

// The protocols by which drivers deal with the CPU, the timer and interrupts
extern const UByteArray EFI_CPU_ARCH_PROTOCOL_GUID;         // 26BACCB1-6F42-11D4-BCE7-0080C73C8881
extern const UByteArray EFI_TIMER_ARCH_PROTOCOL_GUID;       // 26BACCB3-6F42-11D4-BCE7-0080C73C8881
extern const UByteArray HARDWARE_INTERRUPT_PROTOCOL_GUID;   // 2890B3EA-053D-1643-AD0C-D64808DA3FF1
extern const UByteArray HARDWARE_INTERRUPT_2_PROTOCOL_GUID; // 32898322-2DA1-474A-BAAA-F3F7CF569470
extern const UByteArray EFI_LEGACY_8259_PROTOCOL_GUID;      // 38321DBA-4FE0-4E17-8AEC-413055EAEDC1

// Whether firmware starts a file, or looks into it, when its turn comes in the volume: PEI modules, drivers, MM
// modules, their cores and volume images
bool isStartedType(const UINT8 type);
bool isStartedFile(const TreeModel & model, const UModelIndex & file);

// Whether a file can lie anywhere in a volume of drivers: a driver, an MM module, an application, or data that
// is found by its GUID. An a priori file can't, as it goes first. Nor can a driver that names a protocol above
// and doesn't state that it needs it: once the timer runs, firmware crashes at the first interrupt that nothing
// handles yet, and only the order of the volume says which driver has to start first.
// Of a file that isn't in the tree nobody knows what its packed sections hold, so one with such sections can't
bool isMovableDriver(const UByteArray & file);
bool isMovableDriver(const TreeModel & model, const UModelIndex & file);

// Whether a volume is one of drivers that can get another order: it holds a DXE or MM core, a driver or an MM
// module, and no SEC or PEI core, next to which nothing is known of what counts on the order
bool holdsDriversOnly(const TreeModel & model, const UModelIndex & volume);

// The GUIDs, of 16 bytes each, that the a priori files of a volume list, each once. Firmware starts these files
// first and in the order of the list, wherever they are and whatever they depend on
std::vector<std::string> aprioriGuids(const TreeModel & model, const UModelIndex & volume);

// How many of some files have to change places at least for the order that they have now. The numbers are the old
// places of the files, in their new order
size_t changedPlaces(const std::vector<size_t> & places);

#endif // STARTORDER_H
