/* sounds.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Sounds that boards play at startup.
 */

#ifndef SOUNDS_H
#define SOUNDS_H

#include "../../basetypes.h"
#include "../../treemodel.h"
#include "../../ubytearray.h"

struct ParserContext;
struct RawAreaSearch;

// Make sure we use right packing rules
#pragma pack(push, 1)

#define RIFF_SIGNATURE 0x46464952UL // RIFF
#define RIFF_FORM_WAVE 0x45564157UL // WAVE

// A WAVE sound is this header and a row of chunks, each of which ends at an even offset
typedef struct RIFF_HEADER_ {
    LE_UINT32 Signature;
    LE_UINT32 Size; // Of what follows this field
    LE_UINT32 Form;
} RIFF_HEADER;

typedef struct RIFF_CHUNK_ {
    LE_UINT32 Name;
    LE_UINT32 Size; // Of the data that follow
} RIFF_CHUNK;

#define RIFF_CHUNK_FORMAT 0x20746D66UL // "fmt "
#define RIFF_CHUNK_DATA   0x61746164UL // data
#define RIFF_MAX_CHUNKS   32           // Real sounds have 6 at most

// The data of the format chunk start with it
typedef struct WAVE_FORMAT_ {
    LE_UINT16 Encoding;
    LE_UINT16 Channels;
    LE_UINT32 SampleRate;
    LE_UINT32 BytesPerSecond;
    LE_UINT16 FrameSize; // A sample of each channel
    LE_UINT16 BitsPerSample;
} WAVE_FORMAT;

#define WAVE_ENCODING_PCM 1

// Restore previous packing rules
#pragma pack(pop)

// The size of the sound at the offset, or 0 if there is none
UINT32 waveSoundSize(RawAreaSearch & search, const UINT32 offset);
USTATUS parseWaveSound(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent);

#endif // SOUNDS_H
