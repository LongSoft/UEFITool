/* insyde_stored_file_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The tests of the parser of Insyde's stored files.
 */

#include <string>
#include <vector>

#include "../../../tests/unit/image_helpers.h"
#include "../../../tests/unit/unit_tests.h"
#include "../../crypto/sha2.h"
#include "../../ffsparser.h"
#include "../../parsercontext.h"
#include "../../parserinvariants.h"
#include "../../treemodel.h"
#include "../../types.h"
#include "../uefi/uefi_file.h"
#include "insyde_stored_file.h"

namespace {

TEST_SUITE_BEGIN("insyde_stored_file");

// A file of Insyde's store in the flash: a header with the sizes, the name in UTF-16, and the data
static std::string insydeStoredFile(const std::string & name, const std::string & data)
{
    std::string file("FDRS\0\0\0\0\0\0\0\0\x3F\xFF\xFF\xFF", 16);
    for (size_t i = 0; i < name.size(); i++)
        file += std::string(1, name[i]) + '\0';
    file += std::string(2, '\0');
    put(file, 4, data.size(), 4);
    put(file, 8, 2 * name.size() + 2, 4);
    return file + data;
}

TEST_CASE("The files of Insyde's store are items, and the hash of the recovery capsule is checked")
{
    const std::string capsule(0x123, 'c');
    std::string hash(32, '\0');
    sha256(capsule.data(), capsule.size(), &hash[0]);
    const std::string backup = ffsVolume(std::vector<std::string>(1, ffsFile(0x51, EFI_FV_FILETYPE_RAW, "abc")));
    struct Case {
        int offset; // Within the file with the hash, of a byte that changes
        int files;
        const char* check;
    };
    const Case cases[] = {
        { -1, 3, "Capsule hash: valid" },
        { 0x30, 3, "Capsule hash: invalid" },
        { 0x08, 2, NULL }, // The size of the name, odd
        { 0x24, 2, NULL }, // The zero that ends the name
        { 0x12, 2, NULL }, // A letter of the name, not printable
        { 0x07, 2, NULL }, // The size of the data, larger than the image
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        std::string hashFile = insydeStoredFile("MeHash.bin", hash);
        if (cases[i].offset >= 0)
            hashFile[cases[i].offset] ^= cases[i].offset == 0x12 ? 0x60 : 0x41;
        TreeModel model;
        FfsParser parser(&model);
        const UByteArray image = toBytes(ffsVolume(std::vector<std::string>())
                                         + std::string(0x20, '\x11')
                                         + hashFile
                                         + std::string(0x40, '\xFF')
                                         + insydeStoredFile("MeRecov.Cap", capsule)
                                         + std::string(0x40, '\xFF')
                                         + insydeStoredFile("BackupSbb.bin", backup)
                                         + std::string(0x40, '\xFF'));
        REQUIRE(parser.parse(image) == U_SUCCESS);
        CHECK(ParserInvariants(&model).verify(image).empty());
        CHECK(countItems(model, Types::InsydeStoredFile) == cases[i].files);
        CHECK(hasMessage(parser, "Hash of the ME recovery capsule is invalid") == (i == 1));
        // The backup of the BIOS region is searched
        CHECK(countItems(model, Types::File) == 1);
        if (!cases[i].check)
            continue;
        const UModelIndex item = firstItem(model, Types::InsydeStoredFile);
        CHECK(str(model.name(item)) == "Insyde stored file");
        CHECK(str(model.text(item)) == "MeHash.bin");
        CHECK(model.headerSize(item) == 0x26);
        CHECK(str(model.info(item)).find("File name: MeHash.bin\nState: FFFFFF3Fh") != std::string::npos);
        CHECK(str(model.info(item)).find(cases[i].check) != std::string::npos);
        const std::vector<INTEGRITY_RECORD> covered = integrityOf(model, item);
        REQUIRE(covered.size() == 1);
        CHECK(covered[0].result == integrityResultOf(i == 0));
        CHECK(covered[0].size == capsule.size());
        CHECK(image.mid((int)covered[0].offset, (int)covered[0].size) == toBytes(capsule));
        const UModelIndex last = model.index(model.rowCount(model.parent(item)) - 2, 0, model.parent(item));
        CHECK(str(model.text(last)) == "BackupSbb.bin");
        CHECK(model.type(model.index(0, 0, last)) == Types::Volume);
        CHECK(infoWithoutHashing(model, image, ItemLists::InsydeStoredHashes, item, verifyInsydeStoredFiles)
              == "\nCapsule hash: not verified, there is too much to hash\n");
    }
}


TEST_SUITE_END();

}
