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

#include <set>
#include <string>
#include <vector>

#include "treemodel.h"

// Whether firmware starts a file, or looks into it, when its turn comes in the volume: PEI modules, drivers, MM
// modules, their cores and volume images
bool isStartedType(const UINT8 type);
bool isStartedFile(const TreeModel & model, const UModelIndex & file);

// Whether a file can lie anywhere in a volume of drivers: a driver, an MM module, an application, or data that
// is found by its GUID. An a priori file can't, as it goes first
bool isMovableDriver(const UByteArray & file);
bool isMovableDriver(const TreeModel & model, const UModelIndex & file);

// Whether a volume is one of drivers that can get another order: it holds a DXE or MM core, a driver or an MM
// module, and no SEC or PEI core, next to which nothing is known of what counts on the order
bool holdsDriversOnly(const TreeModel & model, const UModelIndex & volume);

// The GUIDs, of 16 bytes each, that the a priori files of a volume list. Firmware starts these files first and in
// the order of the list, wherever they are
std::set<std::string> aprioriGuids(const TreeModel & model, const UModelIndex & volume);

// How many of some files have to change places at least for the order that they have now. The numbers are the old
// places of the files, in their new order
size_t changedPlaces(const std::vector<size_t> & places);

#endif // STARTORDER_H
