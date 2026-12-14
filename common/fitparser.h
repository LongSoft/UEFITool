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
#include "treemodel.h"
#include "intel_fit.h"
#include "intel_microcode.h"
#include "ffsparser.h"

class FfsParser;

#ifdef U_ENABLE_FIT_PARSING_SUPPORT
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

    // Returns messages
    std::vector<std::pair<UString, UModelIndex>> getMessages() const { return messagesVector; }
    // Clears messages
    void clearMessages() { messagesVector.clear(); }

    // Obtain parsed FIT table
    std::vector<std::pair<std::vector<UString>, UModelIndex>> getFitTable() const { return fitTable; }

    // Obtain security info
    UString getSecurityInfo() const { return securityInfo; }

    // The Boot Guard public keys as PEM texts, each with its kind: ACM, Key Manifest or Boot Policy
    std::vector<std::pair<UString, UByteArray>> getPublicKeys() const { return publicKeys; }

    // FIT parsing
    USTATUS parseFit(const UModelIndex & index);

private:
    TreeModel* model;
    FfsParser* ffsParser;
    std::vector<std::pair<UString, UModelIndex>> messagesVector;

    std::vector<std::pair<std::vector<UString>, UModelIndex>> fitTable;
    bool bgAcmFound;
    bool bgKeyManifestFound;
    bool bgBootPolicyFound;
    // Whether the manifest being parsed is the one the checks run on; the others add no ranges or digests
    bool checkedManifest;
    // The hash of the Boot Policy's key the checked Key Manifest holds, and that key as the checked Boot Policy
    // holds it: the modulus, or both coordinates of an ECC key
    UByteArray bgKmHash;
    UINT16 bgKmHashAlgorithm;
    UByteArray bgBpKey;
    // The SHA-384 hash of the checked Key Manifest's public key, modulus then exponent
    UByteArray bgKmKeyHashSha384;
    UString securityInfo;
    std::vector<std::pair<UString, UByteArray>> publicKeys;
    // A region the checked Boot Policy's PMDA lists, whose tag names the OEM FIT entries that point at it
    struct PmdaRegion {
        UINT32 address;
        UINT32 size;
        UString tag;
    };
    std::vector<PmdaRegion> pmdaRegions;

    void msg(const UString message, const UModelIndex index = UModelIndex())
    {
        messagesVector.push_back(std::pair<UString, UModelIndex>(message, index));
    }

    void findFitRecursive(const UModelIndex & index, UModelIndex & found, UINT32 & fitOffset);
    USTATUS parseFitEntryMicrocode(const UByteArray & microcode, const UINT32 localOffset,
                                   const UModelIndex & parent, UString & info, UINT32 & realSize);
    bool isEmptyFitArea(const char* function, const char* kind, const UByteArray & item, const UINT32 localOffset,
                        const UINT32 entrySize, const UModelIndex & parent, UString & info);
    USTATUS parseFitEntryAcm(const UByteArray & acm, const UINT32 localOffset, const UModelIndex & parent,
                             UString & info, UINT32 & realSize);
    USTATUS parseFitEntryBootGuardKeyManifest(const UByteArray & keyManifest, const UINT32 localOffset,
                                              const UModelIndex & parent, UString & info, UINT32 & realSize);
    USTATUS parseFitEntryPlatformBootPolicy(const UByteArray & policy, const UINT32 localOffset,
                                            const UModelIndex & parent, UString & info, UByteArray & keyHash);
    USTATUS parseFitEntryFasrManifests(const UByteArray & item, const UINT32 localOffset,
                                       const UModelIndex & parent, UString & info);
    bool parseFasrManifest(const UByteArray & manifest, const UINT32 base, const UModelIndex & parent);
    USTATUS parseFitEntryBootGuardBootPolicy(const UByteArray & bootPolicy, const UINT32 localOffset,
                                             const UModelIndex & parent, UString & info, UINT32 & realSize);
    void checkManifestSignature(const UString & manifest, const UINT8 coverageCheck, const UINT32 localOffset,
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
#else  // U_ENABLE_FIT_PARSING_SUPPORT
class FitParser {
public:
    // Default constructor and destructor
    FitParser(TreeModel* treeModel, FfsParser* parser)
    {
        U_UNUSED_PARAMETER(treeModel);
        U_UNUSED_PARAMETER(parser);
    }
    ~FitParser() { }

    // Returns messages
    std::vector<std::pair<UString, UModelIndex>> getMessages() const
    {
        return std::vector<std::pair<UString, UModelIndex>>();
    }
    // Clears messages
    void clearMessages() { }

    // Obtain parsed FIT table
    std::vector<std::pair<std::vector<UString>, UModelIndex>> getFitTable() const
    {
        return std::vector<std::pair<std::vector<UString>, UModelIndex>>();
    }

    // Obtain security info
    UString getSecurityInfo() const { return UString(); }

    // The Boot Guard public keys as PEM texts, each with its kind: ACM, Key Manifest or Boot Policy
    std::vector<std::pair<UString, UByteArray>> getPublicKeys() const
    {
        return std::vector<std::pair<UString, UByteArray>>();
    }

    // FIT parsing
    USTATUS parseFit(const UModelIndex & index)
    {
        U_UNUSED_PARAMETER(index);
        return U_SUCCESS;
    }
};
#endif // U_ENABLE_FIT_PARSING_SUPPORT
#endif // FITPARSER_H
