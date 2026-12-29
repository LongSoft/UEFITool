/* ffsreport.cpp

 Copyright (c) 2016, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "ffsreport.h"

#include <algorithm>

#include "records.h"
#include "utility.h"

// The first two columns are this wide unless a longer name is in the report, so that most reports look alike
static const int USUAL_TYPE_WIDTH = 20;
static const int USUAL_SUBTYPE_WIDTH = 22;

std::vector<UString> FfsReport::generate(const std::vector<UModelIndex> & bruteForceFinds)
{
    std::vector<UString> report;

    // Check model pointer
    if (!model) {
        report.push_back(UString("Invalid model pointer provided"));
        return report;
    }

    // Check root index to be valid
    UModelIndex root = model->index(0, 0);
    if (!root.isValid()) {
        report.push_back(UString("Model root index is invalid"));
        return report;
    }

    // Generate report recursive
    typeWidth = USUAL_TYPE_WIDTH;
    subtypeWidth = USUAL_SUBTYPE_WIDTH;
    widenColumns(root);
    const UString header = headerLine();
    report.push_back(header);
    USTATUS result = generateRecursive(report, root);
    if (result) {
        report.push_back(UString("The report is incomplete: ") + errorCodeToUString(result));
    }

    // Finds are listed apart with the item each was found in, as a find can be a copy of an item the tree has
    // elsewhere
    if (!bruteForceFinds.empty()) {
        report.push_back(UString());
        report.push_back(UString("Items found by brute-force search:"));
        report.push_back(header);
        for (size_t i = 0; i < bruteForceFinds.size(); i++) {
            const UModelIndex index = bruteForceFinds[i];
            const UModelIndex parent = index.parent();
            UString line = itemColumns(index) + nameAndText(index, " | ");
            line += UString(" | found in ") + nameAndText(parent, " ");
            report.push_back(line);
        }
    }

    return report;
}

// Makes the first two columns as wide as the names of the types and subtypes in a part of the tree need
void FfsReport::widenColumns(const UModelIndex & index)
{
    const UINT8 type = model->type(index);
    typeWidth = std::max(typeWidth, (int)itemTypeToUString(type).length());
    subtypeWidth = std::max(subtypeWidth, (int)itemSubtypeToUString(type, model->subtype(index)).length());
    for (int i = 0; i < model->rowCount(index); i++)
        widenColumns(index.model()->index(i, 0, index));
}

static UString centered(const char* title, const int width)
{
    const UString text(title);
    return (urepeated(' ', (width - (int)text.length()) / 2) + text).leftJustified(width);
}

UString FfsReport::headerLine() const
{
    // The lines of items begin with a space
    return centered("Type", typeWidth + 1)
        + UString("|")
        + centered("Subtype", subtypeWidth + 1)
        + UString("|   Base   |   Size   |  CRC32   |           Coverage            |   Name ");
}

static const int coverageWidth = 30; // The longest text and a space

// How much of the item hashes and signatures cover and the worst of their results, short enough for a column
static UString coverageText(const UINT8 coverage, const UINT8 result, const UINT8 kind)
{
    if (coverage == ItemCoverage::None)
        return UString();
    UString text = coverage == ItemCoverage::Full ? "Full, " : "Partial, ";
    text += kind == CoverageKinds::Signature ? "signed, " : "hashed, ";
    if (result == IntegrityResults::Valid)
        return text + UString("valid");
    if (result == IntegrityResults::Invalid)
        return text + UString("invalid");
    return text + UString("not verified");
}

// The columns before an item's name, which the tree and the list of finds share
UString FfsReport::itemColumns(const UModelIndex & index)
{
    // Calculate item CRC32
    UByteArray data = model->full(index);
    UINT32 crc = (UINT32)crc32(0, reinterpret_cast<const UINT8*>(data.constData()), (uInt)data.size());

    UString offset = "|   N/A    ";
    if ((!model->compressed(index)) || (index.parent().isValid() && !model->compressed(index.parent()))) {
        offset = usprintf("| %08X ", model->base(index));
    }

    return UString(" ")
        + itemTypeToUString(model->type(index)).leftJustified(typeWidth)
        + UString("| ")
        + itemSubtypeToUString(model->type(index), model->subtype(index)).leftJustified(subtypeWidth)
        + offset
        + usprintf("| %08X | %08X | ", (UINT32)data.size(), crc)
        + coverageText(model->coverage(index), model->coverageResult(index), model->coverageKind(index))
              .leftJustified(coverageWidth)
        + UString("| ");
}

// Both can come from the image, and a line end in them would let it write lines of the report
UString FfsReport::nameAndText(const UModelIndex & index, const char* separator)
{
    const UString text = model->text(index);
    if (text.isEmpty())
        return inOneLine(model->name(index));
    return inOneLine(model->name(index) + UString(separator) + text);
}

USTATUS FfsReport::generateRecursive(std::vector<UString> & report, const UModelIndex & index, const UINT32 level)
{
    if (!index.isValid())
        return U_SUCCESS; // Nothing to report for invalid index

    // Information on current item
    report.push_back(itemColumns(index) + urepeated('-', level) + UString(" ") + nameAndText(index, " | "));

    // Information on child items
    for (int i = 0; i < model->rowCount(index); i++) {
        generateRecursive(report, index.model()->index(i, 0, index), level + 1);
    }

    return U_SUCCESS;
}
