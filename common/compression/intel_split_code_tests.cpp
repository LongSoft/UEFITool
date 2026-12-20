/* intel_split_code_tests.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include <utility>
#include <vector>

#include "../../tests/unit/image_helpers.h"
#include "../../tests/unit/unit_tests.h"
#include "../ffsparser.h"
#include "../formats/uefi/uefi_file.h"
#include "../formats/uefi/uefi_section.h"
#include "../parserinvariants.h"
#include "intel_split_code.h"

namespace {

TEST_SUITE_BEGIN("intel_split_code");

// The kind and the size of a piece of the joined data
typedef std::vector<std::pair<UINT8, UINT32>> PieceList;

struct Streams {
    std::string data;
    std::string code;
    std::string operands;
    std::string relocations;
};

// What the table of opcodes says about an instruction, with a letter for each entry
static UINT16 opcodeEntry(const char letter)
{
    switch (letter) {
        case 'u': return 0x0001; // Undefined
        case 'U': return 0x0003; // Undefined, and it would have a ModRM byte
        case 'm': return 0x000A; // ModRM byte
        case 'a': return 0x101A; // The same with a value of 8 bits
        case 'd': return 0x301A; // The same with one of 32 bits
        case '1': return 0x1010; // A value of 8 bits
        case '2': return 0x2010; // A value of 16 bits
        case '4': return 0x3010; // A value of 32 bits
        case 'A': return 0x0040; // An address
        case 'f': return 0x0080; // A far pointer
        case 's': return 0x4020; // A short distance
        case 'r': return 0xC020; // A distance
        case 't': return 0x0006; // The groups of the opcodes F6h, F7h, FEh and FFh
        case 'T': return 0x0106;
        case 'i': return 0x0206;
        case 'I': return 0x0306;
        default:  return 0;
    }
}

static std::string opcodeTable()
{
    const std::string letters = "mmmm14..mmmm14.u"  // 00h
                                "mmmm14..mmmm14.."  // 10h
                                "mmmm14u.mmmm14u."  // 20h
                                "mmmm14u.mmmm14u."  // 30h
                                "................"  // 40h
                                "................"  // 50h
                                "..mmuuuu4d1a...."  // 60h
                                "ssssssssssssssss"  // 70h
                                "adUammmmmmmmmmmm"  // 80h
                                "..........f....."  // 90h
                                "AAAA....14......"  // A0h
                                "1111111144444444"  // B0h
                                "aa2.mmad1.2..1.."  // C0h
                                "mmmm11u.mmmmmmmm"  // D0h
                                "ssss1111rrfs...."  // E0h
                                "u.uu..tT......iI"  // F0h
                                "mmmmu.....u.uUuU"  // 0F00h
                                "mmmmmmmmmuuuuuuu"  // 0F10h
                                "mmmmmumummmmmmmm"  // 0F20h
                                "......uuuuuuuuuu"  // 0F30h
                                "mmmmmmmmmmmmmmmm"  // 0F40h
                                "mmmmmmmmmmmmmmmm"  // 0F50h
                                "mmmmmmmmmmmmmmmm"  // 0F60h
                                "aaaammm.uuuummmm"  // 0F70h
                                "rrrrrrrrrrrrrrrr"  // 0F80h
                                "mmmmmmmmmmmmmmmm"  // 0F90h
                                "...mamUU...mammm"  // 0FA0h
                                "mmmmmmmmu.ammmmm"  // 0FB0h
                                "mmamaaam........"  // 0FC0h
                                "mmmmmmmmmmmmmmmm"  // 0FD0h
                                "mmmmmmmmmmmmmmmm"  // 0FE0h
                                "mmmmmmmmmmmmmmmu"; // 0FF0h
    std::string table;
    for (size_t i = 0; i < letters.size(); i++) {
        table.append(2, '\0');
        put(table, 2 * i, opcodeEntry(letters[i]), 2);
    }
    // For each group, what the bits 5:3 of the ModRM byte make of the instruction
    return table
        + bytesOfHex("18100100080008000800080008000800"   // F6h
                     "18300100080008000800080008000800"   // F7h
                     "08000800010001000100010001000100"   // FEh
                     "08000800080008000800080008000100"); // FFh
}

enum CodeKind { Code32, Code64 };

static std::string containerOf(const PieceList & pieces, const Streams & streams,
                               const std::string & opcodes = opcodeTable(), const CodeKind kind = Code64)
{
    const bool is64Bit = kind == Code64;
    std::string header(sizeof(SPLIT_CODE_HEADER), '\0');
    size_t joinedSize = 0;
    for (size_t i = 0; i < pieces.size(); i++) {
        joinedSize += pieces[i].second;
        header.append(4, '\0');
        put(header, header.size() - 4, pieces[i].second | (UINT64)pieces[i].first << 24, 4);
    }
    header += std::string("\0\0\0\x01", 4);
    const size_t tableOffset = is64Bit ? header.size() : 0;
    const size_t tableSize = is64Bit ? sizeof(SPLIT_CODE_TABLE) : 0;
    std::string table(tableSize, '\0');
    const size_t dataOffset = header.size() + table.size();
    const size_t codeOffset = dataOffset + streams.data.size();
    const size_t operandsOffset = codeOffset + streams.code.size();
    const size_t relocationsOffset = operandsOffset + streams.operands.size();
    const size_t opcodesOffset = relocationsOffset + streams.relocations.size();
    put(header, 0x00, opcodesOffset + opcodes.size(), 4);
    put(header, 0x04, joinedSize, 4);
    put(header, 0x08, opcodesOffset | 1 << 24, 4);
    put(header, 0x0C, dataOffset, 2);
    put(header, 0x0E, tableOffset, 2);
    put(header, 0x10, codeOffset, 4);
    const size_t operands32Offset = is64Bit ? codeOffset : operandsOffset;
    put(header, 0x14, operands32Offset, 4);
    put(header, 0x18, relocationsOffset, 4);
    const size_t joinedCodeSize = streams.code.size() + streams.operands.size();
    if (is64Bit) {
        put(table, 0x00, 1, 4);
        put(table, 0x08, codeOffset, 4);
        put(table, 0x0C, operandsOffset, 4);
        put(table, 0x10, joinedCodeSize, 4);
    }
    else {
        put(header, 0x1C, joinedCodeSize, 4);
    }
    return header + table + streams.data + streams.code + streams.operands + streams.relocations + opcodes;
}

// The code of a container that holds nothing else, in hex digits, or "none" if it can't be joined. Splitting it
// gives the container back
static std::string joinedCode(const char* code, const char* operands, const CodeKind kind = Code64)
{
    Streams streams;
    streams.code = bytesOfHex(code);
    streams.operands = bytesOfHex(operands);
    const UINT32 size = (UINT32)(streams.code.size() + streams.operands.size());
    PieceList pieces = { { SPLIT_CODE_PIECE_CODE, size } };
    if (kind == Code32)
        pieces = { { SPLIT_CODE_PIECE_BY_PLACE, 0 }, { SPLIT_CODE_PIECE_BY_PLACE, size } };
    UByteArray joined;
    const UByteArray container = toBytes(containerOf(pieces, streams, opcodeTable(), kind));
    if (!joinSplitCode(container, joined))
        return "none";
    UByteArray splitAgain;
    CHECK(splitJoinedCode(joined, container, splitAgain));
    CHECK((splitAgain == container));
    std::string digits;
    for (int i = 0; i < joined.size(); i++)
        digits += str(usprintf("%02X", (UINT8)joined.constData()[i]));
    return digits;
}

// A call with two data pieces around its operand, the relocations and what is left of the code
static Streams smallStreams()
{
    Streams streams;
    streams.data = "datamore";
    streams.code = bytesOfHex("90E8C3CC");
    streams.operands = bytesOfHex("06000010");
    streams.relocations = "relocate";
    return streams;
}

static PieceList smallPieces()
{
    return {
        { SPLIT_CODE_PIECE_DATA, 4 },        { SPLIT_CODE_PIECE_CODE, 3 }, { SPLIT_CODE_PIECE_DATA, 4 },
        { SPLIT_CODE_PIECE_RELOCATIONS, 4 }, { SPLIT_CODE_PIECE_CODE, 4 }, { SPLIT_CODE_PIECE_RELOCATIONS, 4 },
    };
}

// The same pieces as above, with empty ones where a kind is missing
static PieceList smallPieces32()
{
    const UINT32 sizes[] = { 4, 3, 4, 4, 0, 4, 0, 4 };
    PieceList pieces;
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++)
        pieces.push_back(std::make_pair((UINT8)SPLIT_CODE_PIECE_BY_PLACE, sizes[i]));
    return pieces;
}

TEST_CASE("The pieces of split code come from their streams, and an instruction can go on in the next piece")
{
    UByteArray joined;
    REQUIRE(joinSplitCode(toBytes(containerOf(smallPieces(), smallStreams())), joined));
    const std::string expected =
        "data" + bytesOfHex("90E800") + "more" + "relo" + std::string(3, '\0') + bytesOfHex("C3") + "cate";
    CHECK((joined == toBytes(expected)));
}

TEST_CASE("Data that is split like an old container has other streams of the same size together")
{
    // The call becomes two instructions without an operand, and one that has its operand in the next piece
    const std::string changed = "Data" + bytesOfHex("C390B8") + "More" + "Relo" + bytesOfHex("11223344") + "Cate";
    Streams streams;
    streams.data = "DataMore";
    streams.code = bytesOfHex("C390B8CC");
    streams.operands = bytesOfHex("11223344");
    streams.relocations = "ReloCate";
    const CodeKind kinds[] = { Code64, Code32 };
    for (size_t i = 0; i < 2; i++) {
        PieceList pieces = smallPieces();
        if (kinds[i] == Code32)
            pieces = smallPieces32();
        const std::string old = containerOf(pieces, smallStreams(), opcodeTable(), kinds[i]);
        UByteArray container;
        REQUIRE(splitJoinedCode(toBytes(changed), toBytes(old), container));
        CHECK((container == toBytes(containerOf(pieces, streams, opcodeTable(), kinds[i]))));
        UByteArray joined;
        REQUIRE(joinSplitCode(container, joined));
        CHECK((joined == toBytes(changed)));
    }
    // Without any operand the streams have other sizes
    const std::string noOperands = changed.substr(0, 4)
        + bytesOfHex("909090")
        + changed.substr(7, 8)
        + bytesOfHex("90909090")
        + changed.substr(19);
    streams.code = bytesOfHex("90909090909090CC");
    streams.operands.clear();
    UByteArray container;
    REQUIRE(splitJoinedCode(toBytes(noOperands), toBytes(containerOf(smallPieces(), smallStreams())), container));
    CHECK((container == toBytes(containerOf(smallPieces(), streams))));
}

TEST_CASE("Data that can't be split like the old container is left")
{
    const std::string old = containerOf(smallPieces(), smallStreams());
    UByteArray joined;
    REQUIRE(joinSplitCode(toBytes(old), joined));
    UByteArray container = toBytes("as it was");
    CHECK_FALSE(splitJoinedCode(joined.left(joined.size() - 1), toBytes(old), container));
    CHECK_FALSE(splitJoinedCode(joined, toBytes(old.substr(1)), container));
    CHECK_FALSE(splitJoinedCode(joined, joined, container));
    // The operand of the last instruction would begin in the byte that is left over, and end behind it
    UByteArray cut = joined;
    cut[18] = (char)0xB8;
    CHECK_FALSE(splitJoinedCode(cut, toBytes(old), container));
    CHECK((container == toBytes("as it was")));
}

static std::string smallContainer32()
{
    return containerOf(smallPieces32(), smallStreams(), opcodeTable(), Code32);
}

TEST_CASE("The pieces of split 32-bit code are data, code, data and relocations in turn")
{
    UByteArray joined;
    REQUIRE(joinSplitCode(toBytes(smallContainer32()), joined));
    const std::string expected =
        "data" + bytesOfHex("90E800") + "more" + "relo" + std::string(3, '\0') + bytesOfHex("C3") + "cate";
    CHECK((joined == toBytes(expected)));
}

TEST_CASE("A container without code holds only data")
{
    Streams streams;
    streams.data = "only data";
    const PieceList pieces = { { SPLIT_CODE_PIECE_BY_PLACE, 9 } };
    UByteArray joined;
    std::string container = containerOf(pieces, streams, opcodeTable(), Code32);
    REQUIRE(joinSplitCode(toBytes(container), joined));
    CHECK((joined == toBytes("only data")));
    // No instruction needs the table of opcodes here, but it still has to be in its place
    container[0x08]--;
    CHECK_FALSE(joinSplitCode(toBytes(container), joined));
}

TEST_CASE("32-bit code has no REX prefix, no relative displacement and addresses of 32 bits")
{
    const struct {
        const char* code;
        const char* operands;
        const char* joined;
    } cases[] = {
        { "48B8C3", "11223344", "48B811223344C3" },                 // dec eax; mov eax, 44332211h
        { "6648B8C3", "11223344", "6648B811223344C3" },             // dec ax; mov eax, 44332211h
        { "8B05C3", "11223344", "8B0511223344C3" },                 // mov eax, [44332211h]
        { "8B0425C3", "11223344", "8B042511223344C3" },             // mov eax, [44332211h]
        { "C705C3", "1122334455667788", "C7051122334455667788C3" }, // mov dword [44332211h], 88776655h
        { "A1C3", "11223344", "A111223344C3" },                     // mov eax, [44332211h]
        { "67A11122C3", "", "67A11122C3" },                         // mov eax, [2211h]
        { "E8C3", "06000010", "E801000000C3" },                     // call to the byte behind the ret
        { "0F84C3", "07000010", "0F8401000000C3" },                 // je
        { "9A5566C3", "11223344", "9A112233445566C3" },             // call 6655h:44332211h
        { "0F390C0DC3", "11223344", "0F390C0D11223344C3" },         // Undefined; cmp [ecx+44332211h], ecx
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].code);
        CHECK(joinedCode(cases[i].code, cases[i].operands, Code32) == cases[i].joined);
    }
}

TEST_CASE("A container of split 32-bit code has to fit together exactly")
{
    std::string container = smallContainer32();
    const size_t dataOffset = sizeof(SPLIT_CODE_HEADER) + 9 * sizeof(SPLIT_CODE_PIECE);
    UByteArray joined;
    REQUIRE(joinSplitCode(toBytes(container), joined));
    SUBCASE("The data is inside the header")
    {
        put(container, 0x0C, 0x10, 2);
    }
    SUBCASE("The data leaves no room for a piece")
    {
        put(container, 0x0C, sizeof(SPLIT_CODE_HEADER), 2);
    }
    SUBCASE("The data is elsewhere")
    {
        container[0x0C]++;
    }
    SUBCASE("The code is elsewhere")
    {
        container[0x10]++;
    }
    SUBCASE("The operands are in front of the code")
    {
        put(container, 0x14, 0x20, 4);
    }
    SUBCASE("The operands are behind the relocations")
    {
        put(container, 0x14, 0xFFFFFF, 4);
    }
    SUBCASE("The relocations are elsewhere")
    {
        container[0x18]++;
    }
    SUBCASE("The joined code is smaller")
    {
        container[0x1C]--;
    }
    SUBCASE("A piece with a kind")
    {
        container[0x23] = SPLIT_CODE_PIECE_DATA;
    }
    SUBCASE("Nothing ends the pieces")
    {
        container[dataOffset - 1] = SPLIT_CODE_PIECE_BY_PLACE;
    }
    joined = toBytes("untouched");
    CHECK_FALSE(joinSplitCode(toBytes(container), joined));
    CHECK((joined == toBytes("untouched")));
}

TEST_CASE("Every instruction takes its 32-bit operands from their stream")
{
    // The last instruction of each case shows that the ones before it took the right bytes
    const struct {
        const char* code;
        const char* operands;
        const char* joined;
    } cases[] = {
        { "C390", "", "C390" },                                         // ret; nop
        { "89D8B005C3", "", "89D8B005C3" },                             // mov eax, ebx; mov al, 5
        { "8B00C3", "", "8B00C3" },                                     // mov eax, [rax]
        { "8B0424C3", "", "8B0424C3" },                                 // mov eax, [rsp]
        { "8B4508C3", "", "8B4508C3" },                                 // mov eax, [rbp+8]
        { "8B442408C3", "", "8B442408C3" },                             // mov eax, [rsp+8]
        { "B8C3", "11223344", "B811223344C3" },                         // mov eax, 44332211h
        { "05C3", "11223344", "0511223344C3" },                         // add eax, 44332211h
        { "2C05C3", "", "2C05C3" },                                     // sub al, 5
        { "83C0B8C3", "", "83C0B8C3" },                                 // add eax, -48h
        { "8B80C3", "11223344", "8B8011223344C3" },                     // mov eax, [rax+44332211h]
        { "8B8424C3", "11223344", "8B842411223344C3" },                 // mov eax, [rsp+44332211h]
        { "81C0C3", "11223344", "81C011223344C3" },                     // add eax, 44332211h
        { "C78000C3", "1122334455667788", "C780112233445566778800C3" }, // mov [rax+..], ..; add bl, al
        { "83C001C3", "", "83C001C3" },                                 // add eax, 1
        { "8380"
          "01C3",
          "11223344",
          "838011223344"
          "01C3" },                                                     // add dword [rax+44332211h], 1
        { "66B81122C3", "", "66B81122C3" },                             // mov ax, 2211h
        { "6648B8C3", "1122334455667788", "6648B81122334455667788C3" }, // With REX.W, 66h means nothing
        { "48B8C3", "1122334455667788", "48B81122334455667788C3" },     // mov rax, 8877665544332211h
        { "48C7C0C3", "11223344", "48C7C011223344C3" },                 // mov rax, 44332211h
        { "A1C3", "1122334455667788", "A11122334455667788C3" },         // mov eax, [8877665544332211h]
        { "9A5566C3", "11223344", "9A112233445566C3" },                 // call 6655h:44332211h
        { "C81122B8C3", "", "C81122B8C3" },                             // enter 2211h, B8h
        { "C20800C3", "", "C20800C3" },                                 // ret 8
        { "E8C3", "06000010", "E801000000C3" },                         // call to the byte behind the ret
        { "90E9C3", "00000010", "90E9FAFFFFFFC3" },                     // jmp to the start
        { "EB05C3", "", "EB05C3" },                                     // jmp short
        { "7405C3", "", "7405C3" },                                     // je short
        { "0F84C3", "07000010", "0F8401000000C3" },                     // je
        { "0FB6C0C3", "", "0FB6C0C3" },                                 // movzx eax, al
        { "0FBAE007C3", "", "0FBAE007C3" },                             // bt eax, 7
        { "0FA2C3", "", "0FA2C3" },                                     // cpuid
        { "8B05C3", "16000010", "8B0510000000C3" },                     // mov eax, [rip+10h]
        { "8B0425C3", "17000010", "8B042510000000C3" },                 // mov eax, [10h]
        { "C705C3",
          "16000010"
          "11223344",
          "C70510000000"
          "11223344"
          "C3" },                                                       // mov [rip+10h], 44332211h
        { "678B06B811C3", "", "678B06B811C3" },                         // mov eax, [11B8h] with 16-bit addressing
        { "678B87B811C3", "", "678B87B811C3" },                         // mov eax, [bx+11B8h]
        { "678B4408B8", "11223344", "678B4408B811223344" },             // mov eax, [si+8], which has no SIB byte
        { "F6C005C3", "", "F6C005C3" },                                 // test al, 5
        { "F7C0C3", "11223344", "F7C011223344C3" },                     // test eax, 44332211h
        { "F7D8C3", "", "F7D8C3" },                                     // neg eax
        { "F790C3", "11223344", "F79011223344C3" },                     // not dword [rax+44332211h]
        { "F788C3", "", "F788C3" },                                     // Undefined: cmp bl, al.. follows
        { "FE80C3", "11223344", "FE8011223344C3" },                     // inc byte [rax+44332211h]
        { "FE90C3", "", "FE90C3" },                                     // Undefined: nop follows
        { "FF90C3", "11223344", "FF9011223344C3" },                     // call [rax+44332211h]
        { "FFB0C3", "11223344", "FFB011223344C3" },                     // push [rax+44332211h]
        { "FF3DC3", "11223344", "FF3D11223344C3" },                     // Undefined: cmp eax follows
        { "8205C3", "11223344", "820511223344C3" },                     // Undefined: add eax follows
        { "66E91122C3", "", "66E91122C3" },                             // jmp with a distance of 16 bits
        { "67A11122C3", "", "67A11122C3" },                             // mov eax, [2211h]
        { "669AC3", "11223344", "669A11223344C3" },                     // call 4433h:2211h
        { "48A9C3", "11223344", "48A911223344C3" },                     // test rax, 44332211h
        { "0FBFB8C3", "11223344", "0FBFB811223344C3" },                 // movsx edi, word [rax+44332211h]
        { "0F390CC3", "", "0F390CC3" },                                 // Undefined; cmp [rbx+rax*8], ecx
        { "2E2E2E2E2EB8C3", "11223344", "2E2E2E2E2EB811223344C3" },     // Five prefixes
        { "2E2E2E2E2E2EB8C3", "11223344", "2E2E2E2E2E2EB811223344C3" }, // The sixth is an instruction
        { "6666666666"
          "66B8C3",
          "11223344", "666666666666B811223344C3" }, // So this one has no 66h in front
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(cases[i].code);
        CHECK(joinedCode(cases[i].code, cases[i].operands) == cases[i].joined);
    }
}

TEST_CASE("Split code whose streams aren't used up together isn't joined")
{
    CHECK(joinedCode("E8", "") == "none");           // An operand is missing
    CHECK(joinedCode("C3", "11223344") == "none");   // An operand is left
    CHECK(joinedCode("B8", "112233") == "none");     // An operand is cut short
    CHECK(joinedCode("8B", "11223344") == "none");   // The code ends in an instruction
    CHECK(joinedCode("0F", "") == "none");           // The code ends in an opcode
    CHECK(joinedCode("66", "") == "none");           // The code ends in a prefix
    CHECK(joinedCode("8B04", "11223344") == "none"); // The code ends in front of a SIB byte
    CHECK(joinedCode("8145", "11223344") == "none"); // The code ends in front of a displacement
    CHECK(joinedCode("9A55", "11223344") == "none"); // The code ends in a far pointer
}

TEST_CASE("The table in the container tells what an instruction has behind its opcode")
{
    Streams streams;
    streams.code = bytesOfHex("90112233C3");
    streams.operands = bytesOfHex("AABBCCDD");
    const PieceList pieces = { { SPLIT_CODE_PIECE_CODE, 9 } };
    std::string opcodes = opcodeTable();
    const size_t nop = 2 * 0x90;
    std::string expected;
    SUBCASE("A far pointer")
    {
        put(opcodes, nop, 0x0080, 2);
        expected = "90AABBCCDD112233C3"; // Where C3h is an instruction, and 33h has a ModRM byte
    }
    SUBCASE("A ModRM byte and a value")
    {
        put(opcodes, nop, 0x301A, 2);
        expected = "9011AABBCCDD2233C3";
    }
    SUBCASE("A ModRM byte that never has an address behind it")
    {
        streams.code = bytesOfHex("9080112233");
        put(opcodes, nop, 0x0002, 2);
        put(opcodes, 2 * 0x11, 0x3010, 2);
        expected = "908011AABBCCDD2233";
    }
    SUBCASE("A value of 32 bits behind 0Fh, also with REX.W")
    {
        streams.code = bytesOfHex("480FB8C390");
        put(opcodes, 2 * (0x100 + 0xB8), 0x3010, 2);
        expected = "480FB8AABBCCDDC390";
    }
    UByteArray joined;
    REQUIRE(joinSplitCode(toBytes(containerOf(pieces, streams, opcodes)), joined));
    CHECK((joined == toBytes(bytesOfHex(expected.c_str()))));
}

TEST_CASE("Split code needs the opcodes and the groups that its instructions use")
{
    Streams streams;
    streams.code = bytesOfHex("F6D0");
    const PieceList pieces = { { SPLIT_CODE_PIECE_CODE, 2 } };
    const std::string opcodes = opcodeTable();
    UByteArray joined;
    CHECK(joinSplitCode(toBytes(containerOf(pieces, streams, opcodes)), joined));
    CHECK(joinSplitCode(toBytes(containerOf(pieces, streams, opcodes.substr(0, 0x406))), joined));
    CHECK_FALSE(joinSplitCode(toBytes(containerOf(pieces, streams, opcodes.substr(0, 0x404))), joined));
    streams.code = bytesOfHex("C3C3");
    CHECK(joinSplitCode(toBytes(containerOf(pieces, streams, opcodes.substr(0, 0x400))), joined));
    CHECK_FALSE(joinSplitCode(toBytes(containerOf(pieces, streams, opcodes.substr(0, 0x3FE))), joined));
}

TEST_CASE("A container of split code has to fit together exactly")
{
    std::string container = containerOf(smallPieces(), smallStreams());
    const size_t tableOffset = container.size() - opcodeTable().size() - 8 - 4 - 4 - 8 - sizeof(SPLIT_CODE_TABLE);
    UByteArray joined;
    REQUIRE(joinSplitCode(toBytes(container), joined));
    SUBCASE("Shorter than its header")
    {
        container.resize(sizeof(SPLIT_CODE_HEADER) - 1);
    }
    SUBCASE("Cut short")
    {
        container.resize(container.size() - 1);
    }
    SUBCASE("With more data behind it")
    {
        container += 'x';
    }
    SUBCASE("Of another joined size")
    {
        put(container, 0x04, 20, 4);
    }
    SUBCASE("The table of opcodes is elsewhere")
    {
        container[0x08]++;
    }
    SUBCASE("The table of opcodes is outside")
    {
        put(container, 0x08, 0xFFFFFF, 3);
    }
    SUBCASE("The data is elsewhere")
    {
        container[0x0C]++;
    }
    SUBCASE("The code table is inside the header")
    {
        put(container, 0x0E, 0x10, 2);
    }
    SUBCASE("The code table leaves no room for a piece")
    {
        put(container, 0x0E, sizeof(SPLIT_CODE_HEADER), 2);
    }
    SUBCASE("The code table is outside")
    {
        put(container, 0x0E, 0xFFF0, 2);
    }
    SUBCASE("The 32-bit code is elsewhere")
    {
        container[0x10]++;
    }
    SUBCASE("The operands of the 32-bit code are elsewhere")
    {
        container[0x14]++;
    }
    SUBCASE("Both are elsewhere")
    {
        container[0x10]++;
        container[0x14]++;
    }
    SUBCASE("There is 32-bit code")
    {
        container[0x1C]++;
    }
    SUBCASE("The relocations are elsewhere")
    {
        container[0x18]++;
    }
    SUBCASE("A piece of an unknown kind")
    {
        container[0x23] = 0x03;
    }
    SUBCASE("A piece of 32-bit code")
    {
        container[0x23] = 0x05;
    }
    SUBCASE("A piece is larger")
    {
        container[0x20]++;
    }
    SUBCASE("Nothing ends the pieces")
    {
        container[tableOffset - 1] = SPLIT_CODE_PIECE_DATA;
    }
    SUBCASE("The end is in front of the last piece")
    {
        container[tableOffset - 5] = SPLIT_CODE_PIECE_END;
    }
    SUBCASE("The code table has another place for the code")
    {
        container[tableOffset + 0x08]++;
    }
    SUBCASE("The operands are in front of the code")
    {
        put(container, tableOffset + 0x0C, 0x20, 4);
    }
    SUBCASE("The operands are behind the relocations")
    {
        put(container, tableOffset + 0x0C, 0xFFFFFF, 4);
    }
    SUBCASE("The joined code is smaller")
    {
        container[tableOffset + 0x10]--;
    }
    PieceList pieces = smallPieces();
    SUBCASE("An empty piece of an unknown kind")
    {
        pieces.push_back(std::make_pair((UINT8)0x03, 0));
        container = containerOf(pieces, smallStreams());
    }
    SUBCASE("The pieces take more than all code")
    {
        pieces.push_back(std::make_pair((UINT8)SPLIT_CODE_PIECE_CODE, 2));
        container = containerOf(pieces, smallStreams());
    }
    SUBCASE("The relocations go on behind the container")
    {
        pieces.push_back(std::make_pair((UINT8)SPLIT_CODE_PIECE_RELOCATIONS, 0x14));
        container = containerOf(pieces, smallStreams());
        put(container, 0x08, container.size() + 4, 3);
    }
    CAPTURE(container.size());
    joined = UByteArray("old");
    CHECK_FALSE(joinSplitCode(toBytes(container), joined));
    CHECK((joined == UByteArray("old")));
}

// The packed container of a raw section of 1Ch bytes: the data of 12 bytes with the section's header, 12 bytes of
// code with a call and a relative address, and 4 bytes of relocations. Its table has only these two opcodes
static const char* packedSplitSection =
    "5D000001006404000000000000003200FC1815F984E5566AC24EAE2F7F541438175B0363AE9D26D68ECA904F4EE85BF6"
    "1A66B8A3332C5C1206F55EC73DE2C84438A0F6AF329142DA635DF30BE33B6014211D4CCA2189ADDB0E35445FE9CB038C"
    "7A3FFFF595CE00";

TEST_CASE("A compressed section with split code holds the joined data")
{
    std::string header(9, '\0');
    put(header, 0, 0x1C, 4);
    put(header, 4, EFI_CUSTOMIZED_COMPRESSION, 1);
    put(header, 5, 0x1C, 4);
    const std::string section = ffsSection(EFI_SECTION_COMPRESSION, header + bytesOfHex(packedSplitSection));
    const UByteArray image = toBytes(ffsVolume({ ffsFile(0x41, EFI_FV_FILETYPE_FREEFORM, section) }, 0x1000));
    TreeModel model;
    FfsParser parser(&model);
    REQUIRE(parser.parse(image) == U_SUCCESS);
    CHECK(ParserInvariants(&model).verify(image).empty());
    CHECK(parser.getMessages().empty());
    const UModelIndex compressed = firstItem(model, Types::Section);
    const std::string info = str(model.info(compressed));
    CHECK(info.find("\nCompression algorithm: Intel legacy LZMA with split code"
                    "\nLZMA dictionary size: 10000h")
          != std::string::npos);
    REQUIRE(model.rowCount(compressed) == 1);
    const UByteArray expected = toBytes("DATADATA" + bytesOfHex("E8000100008B0510000000C3") + "RELO");
    CHECK((model.body(model.index(0, 0, compressed)) == expected));
}

TEST_SUITE_END();

}
