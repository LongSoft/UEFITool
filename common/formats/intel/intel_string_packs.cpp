/* intel_string_packs.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of string packs of the Framework's HII.
 */

#include "intel_string_packs.h"

#include <vector>

#include "../../bytereader.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../utility.h"

// Language codes have 3 letters, such as "eng". A text longer than this is no language code
static const UINT32 MAX_LANGUAGE_CHARACTERS = 8;

// The language code at the offset in the pack: printable characters that end in the pack
static bool readLanguage(const UByteArray & pack, const UINT32 offset, UString & language)
{
    const ByteReader reader(pack);
    for (UINT32 i = 0; i <= MAX_LANGUAGE_CHARACTERS; i++) {
        UINT16 character = 0;
        if (!reader.read((UINT64)offset + i * sizeof(character), character))
            return false;
        if (character == 0)
            return !language.isEmpty();
        const bool isPrintable = character > ' ' && character <= '~';
        if (!isPrintable)
            return false;
        language += usprintf("%c", (char)character);
    }
    return false;
}

bool addStringPacks(ParserContext & context, const UModelIndex & index)
{
    const UByteArray data = context.model->body(index);
    const ByteReader reader(data);
    std::vector<UString> languages;
    UINT64 offset = 0;
    // Every pack is longer than its header, so the list ends at the end of the data at the latest
    while (true) {
        FRAMEWORK_STRING_PACK pack;
        if (!reader.read(offset, pack) || pack.Type != FRAMEWORK_HII_STRING_PACK)
            return false;
        if (pack.Length == 0)
            break;
        const bool fits = pack.Length > sizeof(pack) && offset + pack.Length <= (UINT64)data.size();
        if (!fits)
            return false;
        const bool namesInPack = pack.LanguageOffset >= sizeof(pack)
            && pack.LanguageOffset < pack.Length
            && pack.PrintableLanguageOffset >= sizeof(pack)
            && pack.PrintableLanguageOffset < pack.Length;
        if (!namesInPack)
            return false;
        UString language;
        if (!readLanguage(data.mid((int)offset, (int)pack.Length), pack.LanguageOffset, language))
            return false;
        languages.push_back(language);
        offset += pack.Length;
    }

    // Images that keep only the languages a board uses fill the rest of the section with zeros
    const UINT64 end = offset + sizeof(FRAMEWORK_STRING_PACK);
    if (languages.empty() || end > (UINT64)data.size())
        return false;
    const UINT32 zeros = (UINT32)((UINT64)data.size() - end);
    if (!isFilledWith(reader, end, zeros, 0))
        return false;

    context.model->setName(index, UString("HII strings section"));
    ItemInfo info;
    info.text("Contents", UString("HII string packs"));
    info.names("Languages", languages);
    if (zeros != 0)
        info.size("Zeros behind the list", zeros);
    context.model->addInfoLine(index, info.lines());
    return true;
}
