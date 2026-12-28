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

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../utility.h"
#include "../intel/intel_string_packs.h"

// BEFORE and AFTER name the driver the section's one runs right before or after, and only END follows them
struct DriverOrderOpcode {
    const char* name;
    UINT32 wrongSizeMessage;
    UINT32 withoutEndMessage;
};

static bool readDriverOrder(ParserContext & context, const ByteReader & reader, const UINT32 size,
                            const DriverOrderOpcode & opcode, const UModelIndex & index,
                            std::vector<UString> & parsed)
{
    if (size != 2 * EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
        context.msgError(opcode.wrongSizeMessage,
                         UString("DEPEX section that starts with ")
                             + UString(opcode.name)
                             + UString(" opcode has a wrong size"),
                         index);
        return false;
    }
    EFI_GUID guid = { };
    (void)reader.read(EFI_DEP_OPCODE_SIZE, guid);
    UINT8 next = 0;
    if (!reader.read(EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID), next) || next != EFI_DEP_END) {
        context.msgError(opcode.withoutEndMessage, UString("DEPEX section ends with non-END opcode"), index);
        return false;
    }
    parsed.push_back(UString(opcode.name) + UString(" ") + guidToUString(guid));
    return true;
}

// The opcodes that stand alone, without a GUID behind them or a place they must be at
static const char* plainOpcodeName(const UINT8 opcode)
{
    switch (opcode) {
        case EFI_DEP_AND:   return "AND";
        case EFI_DEP_OR:    return "OR";
        case EFI_DEP_NOT:   return "NOT";
        case EFI_DEP_TRUE:  return "TRUE";
        case EFI_DEP_FALSE: return "FALSE";
        default:            return NULL;
    }
}

// The stack an expression is worked out on: how many values it holds, and whether an operator found too few
struct DepexStack {
    DepexStack() : values(0), valuesMissing(false) { }
    UINT32 values;
    bool valuesMissing;
};

// Every opcode but END leaves one value. AND and OR take two for it, and NOT takes one
static void applyToStack(const UINT8 opcode, DepexStack & stack)
{
    UINT32 taken = 0;
    if (opcode == EFI_DEP_AND || opcode == EFI_DEP_OR)
        taken = 2;
    else if (opcode == EFI_DEP_NOT)
        taken = 1;
    if (stack.values < taken) {
        stack.valuesMissing = true;
        return;
    }
    stack.values = stack.values - taken + 1;
}

// The last value is the result of the expression. One without END or with an operator that has too few values is
// false, whatever is installed
static void reportDepexResult(ParserContext & context, const DepexStack & stack, const bool hasEnd,
                              const UModelIndex & index)
{
    if (!hasEnd)
        context.msgError(DepexMessages::WithoutEnd, UString("DEPEX section without END opcode"), index);
    if (stack.valuesMissing)
        context.msgError(DepexMessages::ValuesMissing,
                         UString("DEPEX expression has an operator without its values, so it is always false"),
                         index);
    else if (stack.values > 1)
        context.msgWarning(DepexMessages::ValuesLeft,
                           usprintf("DEPEX expression leaves %u values, only the last one counts", stack.values),
                           index);
}

USTATUS parseDepexSectionBody(ParserContext & context, const UModelIndex & index)
{
    TreeModel* model = context.model;
    if (!index.isValid())
        return U_INVALID_PARAMETER;

    const UByteArray body = model->body(index);
    // The shortest expression is TRUE and END
    if ((UINT64)body.size() < 2 * EFI_DEP_OPCODE_SIZE) {
        context.msgError(DepexMessages::TooShort, UString("DEPEX section too short"), index);
        return U_DEPEX_PARSE_FAILED;
    }

    const ByteReader reader(body);
    const UINT32 size = (UINT32)body.size();
    UINT32 offset = 0;
    UINT8 opcode = 0;
    bool hasEnd = false;
    DepexStack stack;
    std::vector<UString> parsed;

    // BEFORE, AFTER and SOR can only be the first opcode
    (void)reader.read(0, opcode);
    if (opcode == EFI_DEP_BEFORE || opcode == EFI_DEP_AFTER) {
        DriverOrderOpcode order = { "BEFORE", DepexMessages::BeforeSizeInvalid, DepexMessages::BeforeWithoutEnd };
        if (opcode == EFI_DEP_AFTER) {
            const DriverOrderOpcode after = { "AFTER", DepexMessages::AfterSizeInvalid,
                                              DepexMessages::AfterWithoutEnd };
            order = after;
        }
        if (!readDriverOrder(context, reader, size, order, index, parsed))
            return U_SUCCESS;
        offset = EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
    }
    else if (opcode == EFI_DEP_SOR) {
        if (size <= 2 * EFI_DEP_OPCODE_SIZE) {
            context.msgError(DepexMessages::SorTooShort,
                             UString("DEPEX section too short for a section starting with SOR opcode"), index);
            return U_SUCCESS;
        }
        parsed.push_back(UString("SOR"));
        offset = EFI_DEP_OPCODE_SIZE;
    }

    RowLimit rows(context.rowBudget);
    while (reader.read(offset, opcode)) {
        const char* plain = plainOpcodeName(opcode);
        if (plain) {
            if (rows.take())
                parsed.push_back(UString(plain));
            applyToStack(opcode, stack);
            offset += EFI_DEP_OPCODE_SIZE;
            continue;
        }
        switch (opcode) {
            case EFI_DEP_BEFORE:
                context.msgError(DepexMessages::BeforeMisplaced,
                                 UString("DEPEX section with a misplaced BEFORE opcode"), index);
                return U_SUCCESS;
            case EFI_DEP_AFTER:
                context.msgError(DepexMessages::AfterMisplaced,
                                 UString("DEPEX section with a misplaced AFTER opcode"), index);
                return U_SUCCESS;
            case EFI_DEP_SOR:
                context.msgError(DepexMessages::SorMisplaced, UString("DEPEX section with a misplaced SOR opcode"),
                                 index);
                return U_SUCCESS;
            case EFI_DEP_PUSH: {
                // The GUID of the PPI or protocol follows, and at least one more opcode after it
                if (size - offset <= EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID)) {
                    context.msgError(DepexMessages::PushTooShort,
                                     UString("The rest of DEPEX section too short for PUSH opcode"), index);
                    return U_SUCCESS;
                }
                EFI_GUID guid = { };
                (void)reader.read(offset + EFI_DEP_OPCODE_SIZE, guid);
                if (rows.take())
                    parsed.push_back(UString("PUSH ") + guidToUString(guid));
                applyToStack(opcode, stack);
                offset += EFI_DEP_OPCODE_SIZE + sizeof(EFI_GUID);
                break;
            }
            case EFI_DEP_END:
                parsed.push_back(UString("END"));
                hasEnd = true;
                offset += EFI_DEP_OPCODE_SIZE;
                if (offset < size) {
                    context.msgError(DepexMessages::OpcodesAfterEnd,
                                     UString("DEPEX section has opcodes after END opcode"), index);
                    return U_SUCCESS;
                }
                break;
            default:
                context.msgWarning(DepexMessages::OpcodeUnknown,
                                   usprintf("DEPEX section with unknown opcode %02Xh", opcode), index);
                return U_SUCCESS;
        }
    }

    reportDepexResult(context, stack, hasEnd, index);
    if (!rows.rest().isEmpty())
        parsed.push_back(rows.rest());
    ItemInfo info;
    info.rows("Parsed expression", parsed);
    model->addInfo(index, info.below());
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
