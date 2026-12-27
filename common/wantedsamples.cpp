/* wantedsamples.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Asks the user for images that would help UEFITool to learn something new.
 */

#include "wantedsamples.h"

#include "knownprocessors.h"
#include "messages.h"
#include "parsercontext.h"
#include "types.h"

static void noteUnknownProcessor(ParserContext & context, const UINT32 cpuId, const UModelIndex & microcode)
{
    if (context.imageState.unknownProcessor.isValid())
        return;
    context.imageState.unknownProcessor = microcode;
    context.imageState.unknownProcessorId = cpuId;
}

// Some updates have an ID of 0, which is no processor
void noteIntelProcessors(ParserContext & context, const std::vector<UINT32> & cpuIds,
                         const UModelIndex & microcode)
{
    for (size_t i = 0; i < cpuIds.size(); i++) {
        if (cpuIds[i] != 0 && !isKnownIntelProcessor(cpuIds[i]))
            noteUnknownProcessor(context, cpuIds[i], microcode);
        if (isXeon6(cpuIds[i]))
            context.imageState.xeon6Microcode = microcode;
    }
}

void noteAmdProcessor(ParserContext & context, const UINT16 processorId, const UINT32 cpuId,
                      const UModelIndex & microcode)
{
    if (processorId != 0 && !isKnownAmdProcessor(processorId))
        noteUnknownProcessor(context, cpuId, microcode);
}

// Whether a name is that of a boot option: Boot and four hexadecimal digits
static bool isBootOptionName(const UString & name)
{
    static const std::string prefix = "Boot";
    static const size_t digits = 4;
    const std::string text = uToUtf8(name);
    return text.size() == prefix.size() + digits
        && text.compare(0, prefix.size(), prefix) == 0
        && text.find_first_not_of("0123456789ABCDEFabcdef", prefix.size()) == std::string::npos;
}

static bool isVariable(const UINT8 type)
{
    return type == Types::NvarEntry
        || type == Types::VssEntry
        || type == Types::EvsaEntry
        || type == Types::DellDvarEntry;
}

// Firmware that has started once keeps its boot options in variables, and the vendor's file of it has none
static bool holdsBootOption(const TreeModel* model, const UModelIndex & index)
{
    if (isVariable(model->type(index)) && isBootOptionName(model->text(index)))
        return true;
    for (int i = 0; i < model->rowCount(index); i++) {
        if (holdsBootOption(model, model->index(i, 0, index)))
            return true;
    }
    return false;
}

void askForSample(ParserContext & context)
{
    const ImageState & state = context.imageState;
    UString reason;
    UModelIndex item;
    if (state.unknownProcessor.isValid()) {
        item = state.unknownProcessor;
        reason = usprintf("This image has microcode for a processor that UEFITool doesn't know yet (CPUID %Xh). ",
                          state.unknownProcessorId);
    }
    else if (state.xeon6Microcode.isValid() && holdsBootOption(context.model, context.model->index(0, 0))) {
        item = state.xeon6Microcode;
        reason = UString("This looks like a dump of a Xeon 6 board that has been in use, and UEFITool hasn't "
                         "been tested with one yet. ");
    }
    else {
        return;
    }
    // What a dump can hold has to be known before anyone uploads one. A list of messages can show only the start
    // of a line, so the warning is in front of the request
    context.msgInfo(ImageMessages::SampleWanted,
                    reason
                        + UString("Nothing is wrong with it, but it would help as a sample. A dump of your own "
                                  "machine holds private data, such as serial numbers, network addresses and a "
                                  "Windows product key, and issues are public. If that is fine with you, and no "
                                  "issue has such an image yet, please attach it as a zip file, or a link to the "
                                  "vendor's file: https://github.com/LongSoft/UEFITool/issues"),
                    item);
}
