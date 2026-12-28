/* ffsfinder.cpp

 Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "ffsfinder.h"
#include "../common/utility.h"

#if QT_VERSION_MAJOR >= 6
#include <QRegularExpression>
#else
#include <QRegExp>
#endif

// The name of an item, behind the one of the file it is in
UString FfsFinder::itemPath(const UModelIndex & index) const
{
    const UModelIndex file = model->findParentOfType(index, Types::File);
    if (!file.isValid())
        return model->name(index);
    UString separator("/.../");
    if (model->parent(index) == file)
        separator = UString("/");
    return model->name(file) + separator + model->name(index);
}

// Reports a match in an area of an item. The text gets the offset in the area, the message the one in all of the
// item's data
void FfsFinder::addMatch(const UModelIndex & index, const UString & text, const SearchArea area,
                         const UINT32 offset, const UINT32 size)
{
    FinderMessage found = { UString(), index, offset, size };
    UString areaName("header");
    if (area == BodyArea) {
        areaName = UString("body");
        found.offset += model->headerSize(index);
    }
    else if (area == UncompressedArea) {
        areaName = UString("uncompressed");
        found.offset = 0;
        found.size = 0;
    }
    found.text =
        text + UString(" in ") + itemPath(index) + UString(" at ") + areaName + usprintf("-offset %02Xh", offset);
    messagesVector.push_back(found);
}

// Reports every place in the data of an item that matches the hex digits and starts before the end offset. The
// kind and the pattern are what the user searched for, the area names the data in the message. The data can be a
// part of the area, which begins at an offset in it
bool FfsFinder::matchHexDigits(const UModelIndex & index, const UByteArray & data, const UByteArray & digits,
                               const UString & kind, const UByteArray & pattern, const SearchArea area,
                               const UINT32 end, const UINT32 dataOffset)
{
    const UString hexData = UString(data.toHex());
#if QT_VERSION_MAJOR >= 6
    const QRegularExpression regexp(UString(digits), QRegularExpression::CaseInsensitiveOption);
    INT32 offset = (INT32)hexData.indexOf(regexp);
#else
    QRegExp regexp(UString(digits), Qt::CaseInsensitive);
    INT32 offset = regexp.indexIn(hexData);
#endif
    // The last digit can be the first one of a byte
    const UINT32 size = ((UINT32)digits.length() + 1) / 2;
    bool found = false;
    while (offset >= 0 && (UINT32)offset / 2 < end) {
        if (offset % 2 == 0) {
            const UString text = kind
                + UString(" pattern \"")
                + UString(pattern)
                + UString("\" found as \"")
                + hexData.mid(offset, digits.length()).toUpper()
                + UString("\"");
            addMatch(index, text, area, dataOffset + (UINT32)offset / 2, size);
            found = true;
        }
#if QT_VERSION_MAJOR >= 6
        offset = (INT32)hexData.indexOf(regexp, (qsizetype)offset + 1);
#else
        offset = regexp.indexIn(hexData, offset + 1);
#endif
    }
    return found;
}

// The bytes of a text as an image holds it in UCS-2, the low byte of each character first, as characters
static UString ucs2Bytes(const UString & text)
{
    UString bytes;
    for (int i = 0; i < (int)text.length(); i++) {
        const UINT16 character = text.at(i).unicode();
        const UINT8 low = (UINT8)character;
        const UINT8 high = (UINT8)(character >> 8);
        bytes += QChar((UINT16)low);
        bytes += QChar((UINT16)high);
    }
    return bytes;
}

// Reports every place in the data of an item that holds the text, given as the characters of its bytes
bool FfsFinder::matchText(const UModelIndex & index, const UByteArray & data, const UString & bytes,
                          const UString & pattern, const bool unicode, const Qt::CaseSensitivity caseSensitive,
                          const SearchArea area)
{
    const UString text = UString::fromLatin1(data.constData(), data.length());
    const UString encoding = unicode ? UString("Unicode") : UString("ASCII");
    const UString message = encoding + UString(" text \"") + pattern + UString("\" found");
    bool found = false;
    int offset = -1;
    while ((offset = (int)text.indexOf(bytes, (int)(offset + 1), caseSensitive)) >= 0) {
        addMatch(index, message, area, (UINT32)offset, (UINT32)bytes.length());
        found = true;
    }
    return found;
}

USTATUS FfsFinder::findHexPattern(const UByteArray & hexPattern, const UINT8 mode)
{
    const UModelIndex rootIndex = model->index(0, 0);
    USTATUS ret = findHexPattern(rootIndex, hexPattern, mode);
    if (ret != U_SUCCESS)
        msg(UString("Hex pattern \"") + UString(hexPattern) + UString("\" could not be found"), rootIndex);
    return ret;
}

// Reports the matches in the data of an item's children that are in none of them as a whole
bool FfsFinder::findHexBetweenChildren(const UModelIndex & index, const UByteArray & hexPattern)
{
    const bool isPacked = !model->hasEmptyUncompressedData(index);
    const UByteArray data = isPacked ? model->uncompressedData(index) : model->body(index);
    const SearchArea area = isPacked ? UncompressedArea : BodyArea;
    const UINT32 size = ((UINT32)hexPattern.size() + 1) / 2;
    bool found = false;
    for (const std::pair<UINT32, UINT32> & range :
         rangesBetweenChildren(model, index, (UINT32)data.size(), size)) {
        const UByteArray part = data.mid((int)range.first, (int)(range.second - range.first));
        const UINT32 end = (UINT32)part.size();
        if (matchHexDigits(index, part, hexPattern, UString("Hex"), hexPattern, area, end, range.first))
            found = true;
    }
    return found;
}

USTATUS FfsFinder::findHexPattern(const UModelIndex & index, const UByteArray & hexPattern, const UINT8 mode)
{
    if (!index.isValid())
        return U_SUCCESS;

    if (hexPattern.isEmpty())
        return U_INVALID_PARAMETER;

    // Check for "all substrings" pattern
    if (isUniformByte(hexPattern, '.'))
        return U_SUCCESS;

    USTATUS ret = U_ITEM_NOT_FOUND;
    bool hasChildren = (model->rowCount(index) > 0);
    for (int i = 0; i < model->rowCount(index); i++) {
        if (U_SUCCESS == findHexPattern(index.model()->index(i, index.column(), index), hexPattern, mode))
            ret = U_SUCCESS;
    }

    UByteArray data;
    if (hasChildren) {
        // The children hold what was packed, so the packed bytes themselves are not searched
        if (mode == SEARCH_MODE_HEADER || (mode == SEARCH_MODE_ALL && !model->hasEmptyUncompressedData(index)))
            data = model->header(index);
        else if (mode == SEARCH_MODE_ALL)
            data = model->header(index) + model->body(index);
    }
    else {
        if (mode == SEARCH_MODE_HEADER)
            data = model->header(index);
        else if (mode == SEARCH_MODE_BODY)
            data = model->body(index);
        else
            data = model->header(index) + model->body(index);
    }

    // A pattern may cross from the header into the body, but one entirely in the body of an item with children was
    // found in them already, or is searched between them below. The unpacked data of an item without children is
    // in no other item
    const SearchArea area = mode == SEARCH_MODE_BODY ? BodyArea : HeaderArea;
    const UINT32 end = hasChildren && mode == SEARCH_MODE_ALL ? model->headerSize(index) : (UINT32)data.size();
    if (matchHexDigits(index, data, hexPattern, UString("Hex"), hexPattern, area, end))
        ret = U_SUCCESS;
    if (!hasChildren
        && mode != SEARCH_MODE_HEADER
        && matchHexDigits(index, model->uncompressedData(index), hexPattern, UString("Hex"), hexPattern,
                          UncompressedArea))
        ret = U_SUCCESS;
    if (hasChildren && mode != SEARCH_MODE_HEADER && findHexBetweenChildren(index, hexPattern))
        ret = U_SUCCESS;
    return ret;
}

USTATUS FfsFinder::findGuidPattern(const UByteArray & guidPattern, const UINT8 mode)
{
    const UModelIndex rootIndex = model->index(0, 0);
    USTATUS ret = findGuidPattern(rootIndex, guidPattern, mode);
    if (ret != U_SUCCESS)
        msg(UString("GUID pattern \"") + UString(guidPattern) + UString("\" could not be found"), rootIndex);
    return ret;
}

USTATUS FfsFinder::findGuidPattern(const UModelIndex & index, const UByteArray & guidPattern, const UINT8 mode)
{
    if (guidPattern.isEmpty())
        return U_INVALID_PARAMETER;

    if (!index.isValid())
        return U_SUCCESS;

    USTATUS ret = U_ITEM_NOT_FOUND;
    bool hasChildren = (model->rowCount(index) > 0);
    for (int i = 0; i < model->rowCount(index); i++) {
        if (U_SUCCESS == findGuidPattern(index.model()->index(i, index.column(), index), guidPattern, mode))
            ret = U_SUCCESS;
    }

    UByteArray data;
    if (hasChildren) {
        if (mode != SEARCH_MODE_BODY)
            data = model->header(index);
    }
    else {
        if (mode == SEARCH_MODE_HEADER)
            data.append(model->header(index));
        else if (mode == SEARCH_MODE_BODY)
            data.append(model->body(index));
        else
            data.append(model->header(index)).append(model->body(index));
    }

    QList<UByteArray> list = guidPattern.split('-');
    if (list.count() != 5)
        return U_INVALID_PARAMETER;

    UByteArray hexPattern;
    // Reverse first GUID block
    hexPattern.append(list.at(0).mid(6, 2));
    hexPattern.append(list.at(0).mid(4, 2));
    hexPattern.append(list.at(0).mid(2, 2));
    hexPattern.append(list.at(0).mid(0, 2));
    // Reverse second GUID block
    hexPattern.append(list.at(1).mid(2, 2));
    hexPattern.append(list.at(1).mid(0, 2));
    // Reverse third GUID block
    hexPattern.append(list.at(2).mid(2, 2));
    hexPattern.append(list.at(2).mid(0, 2));
    // Append fourth and fifth GUID blocks as is
    hexPattern.append(list.at(3)).append(list.at(4));

    // Check for "all substrings" pattern
    if (isUniformByte(hexPattern, '.'))
        return U_SUCCESS;

    const SearchArea area = mode == SEARCH_MODE_BODY ? BodyArea : HeaderArea;
    if (matchHexDigits(index, data, hexPattern, UString("GUID"), guidPattern, area))
        ret = U_SUCCESS;
    if (!hasChildren
        && mode != SEARCH_MODE_HEADER
        && matchHexDigits(index, model->uncompressedData(index), hexPattern, UString("GUID"), guidPattern,
                          UncompressedArea))
        ret = U_SUCCESS;
    return ret;
}

USTATUS FfsFinder::findTextPattern(const UString & pattern, const UINT8 mode, const bool unicode,
                                   const Qt::CaseSensitivity caseSensitive)
{
    const UModelIndex rootIndex = model->index(0, 0);
    USTATUS ret = findTextPattern(rootIndex, pattern, mode, unicode, caseSensitive);
    if (ret != U_SUCCESS)
        msg((unicode ? UString("Unicode") : UString("ASCII"))
                + UString(" text \"")
                + UString(pattern)
                + UString("\" could not be found"),
            rootIndex);
    return ret;
}

USTATUS FfsFinder::findTextPattern(const UModelIndex & index, const UString & pattern, const UINT8 mode,
                                   const bool unicode, const Qt::CaseSensitivity caseSensitive)
{
    if (pattern.isEmpty())
        return U_INVALID_PARAMETER;

    if (!index.isValid())
        return U_SUCCESS;

    USTATUS ret = U_ITEM_NOT_FOUND;
    bool hasChildren = (model->rowCount(index) > 0);
    for (int i = 0; i < model->rowCount(index); i++) {
        if (U_SUCCESS
            == findTextPattern(index.model()->index(i, index.column(), index), pattern, mode, unicode,
                               caseSensitive))
            ret = U_SUCCESS;
    }

    // What the tree shows is no data of the image, so it has no encoding. Some names are in the GUID database only
    if (mode == SEARCH_MODE_INFO || mode == SEARCH_MODE_ALL) {
        const UString message = UString("Text \"") + pattern + UString("\" found in the ");
        if (model->name(index).indexOf(pattern, 0, caseSensitive) >= 0) {
            msg(message + UString("name of ") + itemPath(index), index);
            ret = U_SUCCESS;
        }
        if (model->info(index).indexOf(pattern, 0, caseSensitive) >= 0) {
            msg(message + UString("information of ") + itemPath(index), index);
            ret = U_SUCCESS;
        }
        if (mode == SEARCH_MODE_INFO)
            return ret;
    }

    UByteArray body;
    if (hasChildren) {
        if (mode != SEARCH_MODE_BODY)
            body = model->header(index);
    }
    else {
        if (mode == SEARCH_MODE_HEADER)
            body.append(model->header(index));
        else if (mode == SEARCH_MODE_BODY)
            body.append(model->body(index));
        else
            body.append(model->header(index)).append(model->body(index));
    }

    const UString bytes = unicode ? ucs2Bytes(pattern) : pattern;
    const SearchArea area = mode == SEARCH_MODE_BODY ? BodyArea : HeaderArea;
    if (matchText(index, body, bytes, pattern, unicode, caseSensitive, area))
        ret = U_SUCCESS;
    if (!hasChildren
        && mode != SEARCH_MODE_HEADER
        && matchText(index, model->uncompressedData(index), bytes, pattern, unicode, caseSensitive,
                     UncompressedArea))
        ret = U_SUCCESS;
    return ret;
}
