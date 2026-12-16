/* ffsparser.h

Copyright (c) 2017, LongSoft. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHWARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef FFSPARSER_H
#define FFSPARSER_H

#include <map>
#include <set>
#include <string>
#include <vector>

#include "basetypes.h"
#include "ustring.h"
#include "ubytearray.h"
#include "bruteforce.h"
#include "parsercontext.h"
#include "formats/ami/ami_nvar.h"
#include "formats/formats.h"
#include "formats/intel/intel_bpdt.h"
#include "formats/intel/intel_cpd.h"
#include "formats/intel/intel_me_manifest.h"
#include "formats/amd/amd_efs.h"
#include "formats/amd/amd_image.h"
#include "formats/amd/amd_microcode.h"
#include "formats/amd/amd_psp_directory.h"
#include "formats/amd/amd_psp_file.h"
#include "formats/amd/amd_psp_directory.h"
#include "records.h"

// The pad files of a volume share one GUID or a few, while the image decides how many there are, so a volume
// keeps records for the first GUIDs only and leaves room for its other records
#define MAX_PAD_FILE_GUID_RECORDS 256

struct FmpCapsule;
struct VolumeEntries;

// The parsers of the formats get the context it is derived from
class FfsParser : private ParserContext {
public:
    // Constructor
    FfsParser(TreeModel* treeModel);

    // Obtain the messages, which the parsers it calls add to as well
    using ParserContext::getMessages;

    // Parse firmware image
    USTATUS parse(const UByteArray & buffer);

    // In brute-force mode, parse() also searches the data no parser explained for more structures
    void setBruteForce(const bool enabled) { bruteForce = enabled; }
    bool getBruteForce() const { return bruteForce; }

    // Without the parsers of data that isn't UEFI PI, only UEFI PI and what leads to it are parsed: capsules,
    // image layouts and the formats that hold volumes. ME firmware, NVRAM, raw files and the other formats stay
    // whole. UEFIFind turns them off unless a search is deep, as most look for a file, not for a part of it
    void setNonPiParsing(const bool enabled) { nonPiParsing = enabled; }

    // The items the brute-force search found, in the order it found them. Items inside a find are not listed
    // apart, as they open from it
    std::vector<UModelIndex> getBruteForceFinds() const { return bruteForceState.finds; }
    // The items the finds bring, the finds and everything parsed inside them
    UINT32 getBruteForceItemCount() const { return bruteForceState.found; }
    // For each detector, the most work it did in one leaf, in hundredths of the leaf's size: how close the
    // search came to the budget that stops it, which is what a change to a detector or the budget is tuned by
    std::vector<std::pair<UString, UINT32>> getBruteForceWork() const
    {
        return bruteForceWorkByDetector(bruteForceState);
    }

    // Progress of parse(), phase by phase. The callback returns whether to go on, and false stops only the
    // brute-force search, as the tree is whole only once the other phases finish
    enum ParsePhase { ParsePhaseFirstPass = 0, ParsePhaseSecondPass, ParsePhaseBruteForce, ParsePhaseTreeCheck };
    typedef bool (*ParseProgressCallback)(void* context, const UINT8 phase, const UINT64 done, const UINT64 total);
    void setProgressCallback(ParseProgressCallback callback, void* context)
    {
        progressCallback = callback;
        progressContext = context;
    }

    // Obtain Security Info
    UString getSecurityInfo() const;
    // The Boot Guard public keys as PEM texts, each with its kind: ACM, Key Manifest or Boot Policy
    std::vector<std::pair<UString, UByteArray>> getPublicKeys() const;

    // Obtain offset/address difference
    UINT64 getAddressDiff() const { return imageState.addressDiff; }
    std::vector<std::pair<UModelIndex, UINT64>> getIndexesAddressDiffs() const
    {
        return imageState.indexesAddressDiffs;
    }

    // Output some info to stdout
    void outputInfo(void);

private:
    // The state of the brute-force search, which parse() resets
    BruteForceState bruteForceState;
    ParseProgressCallback progressCallback;
    void* progressContext;
    UINT8 progressPhase;
    UINT64 progressDone;
    bool reportProgress(const UINT8 phase, const UINT64 done, const UINT64 total);
    void firstPassReached(const UModelIndex & index);
    static void firstPassProgressHook(void* parser, const UModelIndex & index);
    static bool bruteForceProgressHook(void* parser, const UINT64 done, const UINT64 total);

    // First pass
    USTATUS performFirstPass(const UByteArray & imageFile, UModelIndex & index);

    void verifyParserInvariants(const UByteArray & buffer);

};

#endif // FFSPARSER_H
