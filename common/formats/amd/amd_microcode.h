#ifndef AMD_MICROCODE_H
#define AMD_MICROCODE_H

#include "../../basetypes.h"
#include "../../bytereader.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;

// Some firmware has this tag right in front of each microcode
#define AMD_MICROCODE_TAG      "$UCODEVS"
#define AMD_MICROCODE_TAG_SIZE 8

// Make sure we use right packing rules
#pragma pack(push, 1)

typedef struct AMD_MICROCODE_HEADER_ {
    UINT16 DateYear;
    UINT8 DateDay;
    UINT8 DateMonth;
    UINT32 UpdateRevision;
    UINT16 LoaderID;
    UINT8 DataSize;
    UINT8 InitializationFlag;
    UINT32 DataChecksum;
    UINT16 NorthBridgeVEN_ID;
    UINT16 NorthBridgeDEV_ID;
    UINT16 SouthBridgeVEN_ID;
    UINT16 SouthBridgeDEV_ID;
    UINT16 ProcessorSignature;
    UINT8 NorthBridgeREV_ID;
    UINT8 SouthBridgeREV_ID;
    UINT8 BiosApiRevision;
    UINT8 LoadControl;
    UINT8 Reserved_1E;
    UINT8 Reserved_1F;
} AMD_MICROCODE_HEADER;

UINT32 amdMicrocodeGetDataSize(const AMD_MICROCODE_HEADER* ucodeHeader);
UINT32 amdMicrocodeGetSize(const AMD_MICROCODE_HEADER* ucodeHeader);
UINT32 amdMicrocodeGetCpuId(const AMD_MICROCODE_HEADER* ucodeHeader);
UINT16 amdMicrocodeGetYear(const AMD_MICROCODE_HEADER* ucodeHeader);
UINT8 amdMicrocodeGetMonth(const AMD_MICROCODE_HEADER* ucodeHeader);
UINT8 amdMicrocodeGetDay(const AMD_MICROCODE_HEADER* ucodeHeader);
// The size of the tag at the offset, 0 if there is none
UINT32 amdMicrocodeTagSize(const ByteReader & reader, const UINT64 offset);

#pragma pack(pop)

// Whether the header has the values of a microcode update
bool amdMicrocodeHeaderValid(const AMD_MICROCODE_HEADER* ucodeHeader);
// Adds the updates in the body of an image section of the AMD microcode file
USTATUS searchForAmdMicrocode(ParserContext & context, const UModelIndex & index);
// Adds a microcode update, with the tag in front of it if it has one
USTATUS parseAmdMicrocodeHeader(ParserContext & context, const UByteArray & microcode, const UINT32 localOffset,
                                const UModelIndex & parent, UModelIndex & index);

#endif // AMD_MICROCODE_H
