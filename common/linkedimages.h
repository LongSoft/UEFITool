/* linkedimages.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef LINKEDIMAGES_H
#define LINKEDIMAGES_H

#include <map>
#include <vector>

#include "basetypes.h"
#include "treemodel.h"

// What the addresses in a PE32 or TE image follow when items move
namespace LinkScopes {
enum : UINT8 {
    Nothing = 0, // Firmware relocates it wherever it loads it
    Volume = 1,  // Its place in its volume, which is copied or unpacked to an address the tree doesn't tell
    Image = 2    // Its place in the image
};
}

// Finds the code that is linked for where it lies, and the items that have to stay for that or another reason. The
// parser pins such code only where it knows the addresses. In all other volumes the images give it away: their
// link addresses lie as far from each other as they do
class LinkedImages {
public:
    explicit LinkedImages(const TreeModel* treeModel) : model(treeModel) { }

    UINT8 scopeOf(const UModelIndex & index);

    // Whether an item is code that runs in place, and all its addresses are known
    bool canBeLinked(const UModelIndex & index);

    // Whether an item has to stay where it is, for itself or for one in it
    bool hasToStay(const UModelIndex & index);

    void clear() { volumes.clear(); }

private:
    // How many images of a volume are linked at each distance from their place
    typedef std::map<UINT32, UINT32> ImageCounts;

    const TreeModel* model;
    std::map<const void*, ImageCounts> volumes;

    std::vector<UINT32> distancesOf(const UModelIndex & index) const;
    void countImages(const UModelIndex & index, ImageCounts & counts) const;
    bool isLinkedInVolume(const UModelIndex & index);
    bool holdsLinkedCode(const UModelIndex & index);
};

// Whether the items in an item come out of packed data
bool isPacked(const TreeModel* model, const UModelIndex & index);

#endif // LINKEDIMAGES_H
