/* meparser.h

Copyright (c) 2016, Nikolaj Schlej. All rights reserved.

This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php.

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef MEPARSER_H
#define MEPARSER_H

#include <vector>

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"
#include "treemodel.h"
#include "ffsparser.h"
#include "me.h"

#include "digest/sha2.h"

#ifdef U_ENABLE_ME_PARSING_SUPPORT
class MeParser {
public:
    // Default constructor and destructor
    MeParser(TreeModel* treeModel, FfsParser* parser) : model(treeModel), ffsParser(parser) { }
    ~MeParser() { }

    // Returns messages
    std::vector<std::pair<UString, UModelIndex>> getMessages() const { return messagesVector; }
    // Clears messages
    void clearMessages() { messagesVector.clear(); }

    // ME parsing
    USTATUS parseMeRegionBody(const UModelIndex & index);
    USTATUS parseOsseRegionBody(const UModelIndex & index);
    // An ME 6 or 7 update image, whose code partitions follow each other without a partition table. Adds
    // nothing and returns an error when the data isn't one
    USTATUS parseMeUpdateImage(const UByteArray & image, const UINT32 localOffset, const UModelIndex & parent,
                               UModelIndex & index);
    // An FPT and its partitions at localOffset of parent, laid out as in an ME region. checksumValid tells
    // whether the header has a checksum the parser knows how to check, and it matches
    USTATUS parseFptStore(const UByteArray & store, const UINT32 localOffset, const UModelIndex & parent,
                          UModelIndex & index, bool & checksumValid)
    {
        UString meVersion;
        return parseFptRegion(store, parent, index, meVersion, localOffset, &checksumValid);
    }

private:
    TreeModel* model;
    FfsParser* ffsParser;
    std::vector<std::pair<UString, UModelIndex>> messagesVector;

    void msg(const UString message, const UModelIndex index = UModelIndex())
    {
        messagesVector.push_back(std::pair<UString, UModelIndex>(message, index));
    }

    USTATUS parseFptRegion(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                           UString & meVersion, const UINT32 localOffset = 0, bool* checksumValid = NULL,
                           const bool hasBackup = false);
    UModelIndex addFptStore(const UByteArray & region, const UINT32 romBypassVectorSize, const UINT32 localOffset,
                            const UModelIndex & parent, const UByteArray* mainTable, bool* checksumValid);
    UModelIndex addFptEntry(const FPT_HEADER_ENTRY & entry, const UINT32 offset, const UModelIndex & table);
    void addFptBackup(const UByteArray & backup, const UByteArray & mainTable, const UINT32 localOffset,
                      const UModelIndex & parent);
    UModelIndex addFptPartition(const UByteArray & region, const FPT_HEADER_ENTRY & entry, const UINT32 ownSize,
                                const UINT32 offset, const UModelIndex & parent, UString & meVersion,
                                const bool unlisted = false);
    void parseMeCodePartition(const UByteArray & partition, const UModelIndex & index);
    bool parseMeManifestExtensions(const UByteArray & partition, const UINT32 start, const UINT32 manifestSize,
                                   const UModelIndex & manifest);
    bool addMeModule(const UByteArray & module, const UINT32 offset, const ME_MODULE_ENTRY & entry,
                     const bool isTxe, const UModelIndex & parent);
    USTATUS parseIfwi16Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                              UString & meVersion);
    USTATUS parseIfwi17Region(const UByteArray & region, const UModelIndex & parent, UModelIndex & index,
                              UString & meVersion);
};
#else
class MeParser {
public:
    // Default constructor and destructor
    MeParser(TreeModel* treeModel, FfsParser* parser)
    {
        U_UNUSED_PARAMETER(treeModel);
        U_UNUSED_PARAMETER(parser);
    }
    ~MeParser() { }

    // Returns messages
    std::vector<std::pair<UString, UModelIndex>> getMessages() const
    {
        return std::vector<std::pair<UString, UModelIndex>>();
    }
    // Clears messages
    void clearMessages() { }

    // ME parsing
    USTATUS parseMeRegionBody(const UModelIndex & index)
    {
        U_UNUSED_PARAMETER(index);
        return U_SUCCESS;
    }
    USTATUS parseOsseRegionBody(const UModelIndex & index)
    {
        U_UNUSED_PARAMETER(index);
        return U_SUCCESS;
    }
    USTATUS parseMeUpdateImage(const UByteArray & image, const UINT32 localOffset, const UModelIndex & parent,
                               UModelIndex & index)
    {
        U_UNUSED_PARAMETER(image);
        U_UNUSED_PARAMETER(localOffset);
        U_UNUSED_PARAMETER(parent);
        U_UNUSED_PARAMETER(index);
        return U_INVALID_ME_PARTITION_TABLE;
    }
    USTATUS parseFptStore(const UByteArray & store, const UINT32 localOffset, const UModelIndex & parent,
                          UModelIndex & index, bool & checksumValid)
    {
        U_UNUSED_PARAMETER(store);
        U_UNUSED_PARAMETER(localOffset);
        U_UNUSED_PARAMETER(parent);
        U_UNUSED_PARAMETER(index);
        checksumValid = false;
        return U_NOT_IMPLEMENTED;
    }
};
#endif // U_ENABLE_ME_PARSING_SUPPORT
#endif // MEPARSER_H
