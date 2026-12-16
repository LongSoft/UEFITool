/* uefi_depex.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of dependency expressions.
 */

#include "uefi_depex.h"

#include "../../bytereader.h"
#include "../../ffs.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../utility.h"
#include "../intel/intel_string_packs.h"

USTATUS parseDepexSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    // Sanity check
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    UByteArray body = model->body(index);
    UString parsed;

    // Check data to be present
    if (body.size() < 2) { // 2 is a minimal sane value, i.e TRUE + END
        context.msgError(DepexMessages::TooShort, UString("DEPEX section too short"), index);
        return U_DEPEX_PARSE_FAILED;
    }

    const ByteReader reader(body);
    const UINT32 size = (UINT32)body.size();
    UINT32 offset = 0;
    UINT8 opcode = 0;
    EFI_GUID guid;

    // Special cases of first opcode
    (void)reader.read(0, opcode);
    switch (opcode) {
        case EFI_DEP_BEFORE:
            if (size != 2 * EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
                context.msgError(DepexMessages::BeforeTooLong,
                                 UString("DEPEX section too long for a section starting with BEFORE opcode"),
                                 index);
                return U_SUCCESS;
            }
            (void)reader.read(EFI_DEP_OPCODE_SIZE, guid);
            parsed += UString("\nBEFORE ") + guidToUString(guid);
            offset += EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
            if (!reader.read(offset, opcode) || opcode != EFI_DEP_END) {
                context.msgError(DepexMessages::BeforeWithoutEnd,
                                 UString("DEPEX section ends with non-END opcode"), index);
                return U_SUCCESS;
            }
            break;
        case EFI_DEP_AFTER:
            if (size != 2 * EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
                context.msgError(DepexMessages::AfterTooLong,
                                 UString("DEPEX section too long for a section starting with AFTER opcode"),
                                 index);
                return U_SUCCESS;
            }
            (void)reader.read(EFI_DEP_OPCODE_SIZE, guid);
            parsed += UString("\nAFTER ") + guidToUString(guid);
            offset += EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
            if (!reader.read(offset, opcode) || opcode != EFI_DEP_END) {
                context.msgError(DepexMessages::AfterWithoutEnd, UString("DEPEX section ends with non-END opcode"),
                                 index);
                return U_SUCCESS;
            }
            break;
        case EFI_DEP_SOR:
            if (size <= 2 * EFI_DEP_OPCODE_SIZE) {
                context.msgError(DepexMessages::SorTooShort,
                                 UString("DEPEX section too short for a section starting with SOR opcode"), index);
                return U_SUCCESS;
            }
            parsed += UString("\nSOR");
            offset += EFI_DEP_OPCODE_SIZE;
            break;
    }

    // Parse the rest of depex
    while (reader.read(offset, opcode)) {
        switch (opcode) {
            case EFI_DEP_BEFORE: {
                context.msgError(DepexMessages::BeforeMisplaced,
                                 UString("DEPEX section with a misplaced BEFORE opcode"), index);
                return U_SUCCESS;
            }
            case EFI_DEP_AFTER: {
                context.msgError(DepexMessages::AfterMisplaced,
                                 UString("DEPEX section with a misplaced AFTER opcode"), index);
                return U_SUCCESS;
            }
            case EFI_DEP_SOR: {
                context.msgError(DepexMessages::SorMisplaced, UString("DEPEX section with a misplaced SOR opcode"),
                                 index);
                return U_SUCCESS;
            }
            case EFI_DEP_PUSH:
                // Check that the rest of depex has correct size
                if (size - offset <= EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
                    parsed.clear();
                    context.msgError(DepexMessages::PushTooShort,
                                     UString("The rest of DEPEX section too short for PUSH opcode"), index);
                    return U_SUCCESS;
                }
                (void)reader.read(offset + EFI_DEP_OPCODE_SIZE, guid);
                parsed += UString("\nPUSH ") + guidToUString(guid);
                offset += EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
                break;
            case EFI_DEP_AND:
                parsed += UString("\nAND");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_OR:
                parsed += UString("\nOR");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_NOT:
                parsed += UString("\nNOT");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_TRUE:
                parsed += UString("\nTRUE");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_FALSE:
                parsed += UString("\nFALSE");
                offset += EFI_DEP_OPCODE_SIZE;
                break;
            case EFI_DEP_END:
                parsed += UString("\nEND");
                offset += EFI_DEP_OPCODE_SIZE;
                // Check that END is the last opcode
                if (offset < size) {
                    context.msgError(DepexMessages::OpcodesAfterEnd,
                                     UString("DEPEX section has opcodes after END opcode"), index);
                    return U_SUCCESS;
                }
                break;
            default:
                context.msgWarning(DepexMessages::OpcodeUnknown,
                                   usprintf("DEPEX section with unknown opcode %02Xh", opcode), index);
                // No further parsing required
                return U_SUCCESS;
        }
    }

    // Add info
    model->addInfo(index, UString("\nParsed expression:") + parsed);

    return U_SUCCESS;
}

USTATUS parseMmDepexSectionBody(ParserContext & context, const UModelIndex & index)
{
    // Older drivers of Intel keep the string packs of the Framework's HII in a section of the type that PI gave to
    // MM dependencies later
    if (addStringPacks(context, index))
        return U_SUCCESS;
    return parseDepexSectionBody(context, index);
}
