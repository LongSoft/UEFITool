/* sounds.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of sounds, called through the table of formats.
 */

#include "sounds.h"

#include <algorithm>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

struct WaveSound {
    WaveSound() : format(), dataSize(0), size(0) { }

    WAVE_FORMAT format;
    UINT32 dataSize;
    UINT32 size;
};

// The size in the header of some sounds is 4 bytes too large, so the sound ends with the last chunk that fits
static bool readSound(const ByteReader & reader, const UINT32 start, WaveSound & sound)
{
    RIFF_HEADER header;
    if (!reader.read(start, header) || header.Signature != RIFF_SIGNATURE || header.Form != RIFF_FORM_WAVE)
        return false;
    const UINT64 statedEnd = (UINT64)start + sizeof(header) - sizeof(header.Form) + header.Size;
    const UINT64 end = std::min(statedEnd, (UINT64)reader.size());
    UINT64 offset = (UINT64)start + sizeof(header);
    for (UINT32 i = 0; i < RIFF_MAX_CHUNKS; i++) {
        RIFF_CHUNK chunk;
        const UINT64 dataOffset = offset + sizeof(chunk);
        if (!reader.read(offset, chunk) || dataOffset + chunk.Size > end)
            break;
        if (chunk.Name == RIFF_CHUNK_FORMAT && chunk.Size >= sizeof(WAVE_FORMAT))
            (void)reader.read(dataOffset, sound.format);
        else if (chunk.Name == RIFF_CHUNK_DATA)
            sound.dataSize = chunk.Size;
        offset = std::min(dataOffset + chunk.Size + chunk.Size % 2, end);
    }
    sound.size = (UINT32)(offset - start);
    return sound.format.BytesPerSecond != 0 && sound.dataSize != 0;
}

UINT32 waveSoundSize(RawAreaSearch & search, const UINT32 offset)
{
    WaveSound sound;
    return readSound(search.reader, offset, sound) ? sound.size : 0;
}

USTATUS parseWaveSound(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                       const UModelIndex & parent)
{
    WaveSound sound;
    if (!readSound(ByteReader(data), 0, sound))
        return U_INVALID_PARAMETER;
    const WAVE_FORMAT & format = sound.format;
    const UINT64 tenths = ((UINT64)sound.dataSize * 10 + format.BytesPerSecond / 2) / format.BytesPerSecond;
    const UString duration = usprintf("%u.%u s", (UINT32)(tenths / 10), (UINT32)(tenths % 10));

    ItemInfo info;
    info.text("Duration", duration);
    if (format.Encoding == WAVE_ENCODING_PCM)
        info.text("Encoding", UString("PCM"));
    else
        info.hex("Encoding", format.Encoding);
    info.number("Channels", format.Channels);
    info.text("Sample rate", usprintf("%u Hz", (UINT32)format.SampleRate));
    info.number("Bits per sample", format.BitsPerSample);
    (void)context.model->addItem(localOffset, Types::Sound, 0, UString("WAVE sound"), duration, info.toString(),
                                 UByteArray(), data, UByteArray(), fixedStateInRawArea(context.model, parent),
                                 parent);
    return U_SUCCESS;
}
