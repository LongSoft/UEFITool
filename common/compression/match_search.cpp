/* match_search.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Finding the repetitions in data, for each packer of ours.
 */

#include "match_search.h"

#include <cstdlib>

static void* allocateForSearch(ISzAllocPtr, size_t size)
{
    return malloc(size);
}

static void freeForSearch(ISzAllocPtr, void* bytes)
{
    free(bytes);
}

static const ISzAlloc searchAllocator = { &allocateForSearch, &freeForSearch };

MatchSearch::MatchSearch(const UByteArray & data, const MatchSearchSettings & settings)
    : ready(false),
      found(2 * settings.longestMatch + 2)
{
    MatchFinder_Construct(&finder);
    finder.btMode = 1;
    finder.numHashBytes = settings.hashBytes;
    finder.cutValue = settings.depth;
    finder.expectedDataSize = (UINT64)data.size();
    MatchFinder_SET_DIRECT_INPUT_BUF(&finder, reinterpret_cast<const Byte*>(data.constData()),
                                     (size_t)data.size());
    if (!MatchFinder_Create(&finder, settings.farthestMatch, 0, settings.longestMatch, 0, &searchAllocator))
        return;
    MatchFinder_CreateVTable(&finder, &functions);
    functions.Init(&finder);
    ready = true;
}

MatchSearch::~MatchSearch()
{
    MatchFinder_Free(&finder, &searchAllocator);
}
