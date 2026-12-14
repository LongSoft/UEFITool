/* fitparser.h

Copyright (c) 2022, Nikolaj Schlej. All rights reserved.

This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php.

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FITPARSER_H
#define FITPARSER_H

#include <vector>

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"
#include "messages.h"
#include "treemodel.h"
#include "intel_fit.h"
#include "intel_microcode.h"
#include "iteminfo.h"
#include "ffsparser.h"

class FfsParser;

class FitParser {
public:
    // Default constructor and destructor
    FitParser(TreeModel* treeModel, FfsParser* parser)
        : model(treeModel),
          ffsParser(parser),
          bgAcmFound(false),
          bgKeyManifestFound(false),
          bgBootPolicyFound(false),
          checkedManifest(false),
          bgKmHashAlgorithm(0)
    { }
    ~FitParser() { }

    // The Boot Guard public keys as PEM texts, each with its kind: ACM, Key Manifest or Boot Policy
    std::vector<std::pair<UString, UByteArray>> getPublicKeys() const { return publicKeys; }

    // FIT parsing
    USTATUS parseFit(const UModelIndex & index);

private:
    TreeModel* model;
    FfsParser* ffsParser;

    // The FIT the processor reads: the item it is in, its offset there, and the entries with the header in front.
    // The checks of Boot Guard run on the manifests of the two entries numbered here, or on none for 0
    struct FitTable {
        UModelIndex image;
        UModelIndex item;
        UINT32 offset;
        std::vector<INTEL_FIT_ENTRY> entries;
        UINT32 checkedKeyManifest;
        UINT32 checkedBootPolicy;
    };

    // What an entry leads to: the item there, its name if it tells more than the entry's type, its size and main
    // fields, and the key hash in it if it is a Platform Boot Policy
    struct FitComponent {
        UModelIndex item;
        UString name;
        bool namedByContents;
        UINT32 size;
        ItemInfo info;
        UByteArray keyHash;
    };

    UModelIndex acmIndex;
    UModelIndex kmIndex;
    UModelIndex checkedKmIndex;
    UModelIndex checkedBpIndex;
    bool bgAcmFound;
    bool bgKeyManifestFound;
    bool bgBootPolicyFound;
    // Whether the manifest being parsed is the one the checks run on; the others add no ranges or hashes
    bool checkedManifest;
    // The hash of the Boot Policy's key the checked Key Manifest holds, and that key as the checked Boot Policy
    // holds it: the modulus, or both coordinates of an ECC key
    UByteArray bgKmHash;
    UINT16 bgKmHashAlgorithm;
    UByteArray bgBpKey;
    // The SHA-384 hash of the checked Key Manifest's public key, modulus then exponent
    UByteArray bgKmKeyHashSha384;
    std::vector<std::pair<UString, UByteArray>> publicKeys;
    // A region the checked Boot Policy's PMDA lists, whose tag names the OEM FIT entries that point at it
    struct PmdaRegion {
        UINT32 address;
        UINT32 size;
        UString tag;
    };
    std::vector<PmdaRegion> pmdaRegions;

    void findFitRecursive(const UModelIndex & index, UModelIndex & found, UINT32 & fitOffset);
    bool showSecondBootBlockPointer(const UModelIndex & index, const UINT32 fitAddress);
    void verifyFitChecksum(const FitTable & table);
    void findCheckedManifests(FitTable & table);
    UModelIndex fitEntryItem(const FitTable & table, const UINT32 number) const;
    FitComponent findFitComponent(const FitTable & table, const UINT32 number);
    void parseFitComponent(const FitTable & table, const UINT32 number, const UINT32 localOffset,
                           FitComponent & component);
    void parseFitOemComponent(const UByteArray & item, const UINT32 localOffset, FitComponent & component);
    void verifyPolicyKeyHashes(std::vector<FitComponent> & components);
    void namePmdaRegions(const FitTable & table, std::vector<FitComponent> & components);
    void showFitComponents(const FitTable & table, const std::vector<FitComponent> & components);
    void verifyBootGuardChain();
    USTATUS parseFitEntryMicrocode(const UByteArray & microcode, const UINT32 localOffset, ItemInfo & info,
                                   UINT32 & realSize);
    bool isEmptyFitArea(const char* kind, const UByteArray & item, const UINT32 localOffset,
                        const UINT32 entrySize, const UModelIndex & parent, ItemInfo & info);
    USTATUS parseFitEntryAcm(const UByteArray & acm, const UINT32 localOffset, const UModelIndex & parent,
                             ItemInfo & info, UINT32 & realSize);
    USTATUS parseFitEntryBootGuardKeyManifest(const UByteArray & keyManifest, const UINT32 localOffset,
                                              const UModelIndex & parent, ItemInfo & info, UINT32 & realSize);
    USTATUS parseFitEntryPlatformBootPolicy(const UByteArray & policy, const UINT32 localOffset,
                                            const UModelIndex & parent, ItemInfo & info, UByteArray & keyHash);
    USTATUS parseFitEntryFasrManifests(const UByteArray & item, const UINT32 localOffset,
                                       const UModelIndex & parent, ItemInfo & info);
    bool parseFasrManifest(const UByteArray & manifest, const UINT32 base, const UModelIndex & parent);
    USTATUS parseFitEntryBootGuardBootPolicy(const UByteArray & bootPolicy, const UINT32 localOffset,
                                             const UModelIndex & parent, ItemInfo & info, UINT32 & realSize);
    void checkManifestSignature(const UString & manifest, const UINT8 mechanism, const UINT32 localOffset,
                                const UByteArray & signedData, const UINT16 scheme, const UINT16 hashAlgorithm,
                                const std::string & modulus, const UINT32 exponent, const std::string & signature,
                                const UModelIndex & index, UString & info);
    void addEccKeySignature(const UString & manifest, const std::string & qx, const std::string & qy,
                            const UINT16 scheme, const UINT16 hashAlgorithm, const std::string & r,
                            const std::string & s, const UModelIndex & index, UString & info);
    void checkBootPolicyKeyHash(const UModelIndex & keyManifest, const UModelIndex & bootPolicy);
    void addComponentInfo(const UModelIndex & index, const UString & line);
    void addPublicKey(const UString & kind, const UByteArray & pem, const UModelIndex & index, UString & info);
};
#endif // FITPARSER_H
