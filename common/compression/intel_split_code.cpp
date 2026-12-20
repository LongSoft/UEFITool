/* intel_split_code.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "intel_split_code.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <vector>

#include "../bytereader.h"

namespace {

// What an entry of the opcode table says about an instruction
const UINT16 OPCODE_UNDEFINED = 0x0001; // It ends with its opcode, whatever else the entry says
const UINT16 OPCODE_HAS_MODRM = 0x0002;
const UINT16 OPCODE_IS_GROUP = 0x0004;   // The ModRM byte tells its instructions apart
const UINT16 OPCODE_HAS_MEMORY = 0x0008; // The ModRM byte can ask for a SIB byte and a displacement
const UINT16 OPCODE_HAS_VALUE = 0x0010;
const UINT16 OPCODE_HAS_DISTANCE = 0x0020;
const UINT16 OPCODE_HAS_ADDRESS = 0x0040;
const UINT16 OPCODE_HAS_FAR_POINTER = 0x0080;

// The upper byte is the number of the group, or the sizes of the value and the distance: 1 for 8 bits, 2 for 16,
// and 3 for the size that the prefixes ask for
const UINT16 OPCODE_GROUP_SHIFT = 8;
const UINT16 OPCODE_VALUE_SIZE_SHIFT = 12;
const UINT16 OPCODE_DISTANCE_SIZE_SHIFT = 14;
const UINT16 OPCODE_SIZE_MASK = 0x03;
const UINT16 OPCODE_FLAGS_MASK = 0x00FF;
const UINT16 OPCODE_GROUP_MASK = 0x000F;
const UINT16 OPCODE_SIZE_8 = 1;
const UINT16 OPCODE_SIZE_16 = 2;
const UINT16 OPCODE_SIZE_BY_PREFIX = 3;

// The table has the opcodes of one byte, then those behind 0Fh, and then the instructions of the groups
const size_t TWO_BYTE_OPCODES = 0x100;
const size_t OPCODE_GROUPS = 0x200;
const size_t GROUP_SIZE = 8;
const size_t MAX_OPCODES = OPCODE_GROUPS + (OPCODE_GROUP_MASK + 1) * GROUP_SIZE;

// The firmware knows these two opcodes by themselves, as the table has no size for their values
const UINT8 OPCODE_ENTER = 0xC8;    // A value of 16 bits and one of 8
const UINT8 OPCODE_REGISTER = 0xB8; // The lowest bits are the register, whose whole size the value has
const UINT8 OPCODE_REGISTER_MASK = 0xF8;
const UINT32 ENTER_VALUE_SIZE = sizeof(UINT16) + sizeof(UINT8);

const UINT8 TWO_BYTE_PREFIX = 0x0F;
const UINT8 OPERAND_SIZE_PREFIX = 0x66;
const UINT8 ADDRESS_SIZE_PREFIX = 0x67;
const char PREFIXES[] = "\x26\x2E\x36\x3E\x64\x65\x66\x67\xF0\xF2\xF3";
const UINT32 MAX_PREFIXES = 5;
const UINT8 REX_PREFIX = 0x40;
const UINT8 REX_PREFIX_MASK = 0xF0;
const UINT8 REX_W = 0x08;

// The fields of a ModRM byte that tell what is behind it. A SIB byte has the base register in its lowest bits
const UINT8 MOD_SHIFT = 6;
const UINT8 EXTENSION_SHIFT = 3;
const UINT8 MOD_DISPLACEMENT8 = 1;
const UINT8 MOD_DISPLACEMENT = 2; // 32 bits, or 16 with 16-bit addressing
const UINT8 MOD_REGISTER = 3;
const UINT8 REGISTER_MASK = 0x07;
const UINT8 RM_SIB = 4;
const UINT8 BASE_NONE = 5;   // With mod 0: only a displacement
const UINT8 BASE16_NONE = 6; // The same with 16-bit addressing

// What goes into the stream of operands has a size that is a multiple of this one
const UINT32 OPERAND_SIZE = sizeof(UINT32);
const UINT32 FAR_POINTER_SIZE = sizeof(UINT32) + sizeof(UINT16);

struct Prefixes {
    bool hasOperandSize;
    bool hasAddressSize;
    bool hasRexW;
};

struct Opcode {
    UINT8 byte;
    bool isTwoByte;
    UINT16 entry; // Of the table
};

UINT16 sizeField(const UINT16 entry, const UINT16 shift)
{
    return (entry >> shift) & OPCODE_SIZE_MASK;
}

UINT32 valueSize(const Opcode & opcode, const Prefixes & prefixes)
{
    const UINT16 field = sizeField(opcode.entry, OPCODE_VALUE_SIZE_SHIFT);
    if (!opcode.isTwoByte && opcode.byte == OPCODE_ENTER)
        return ENTER_VALUE_SIZE;
    if (field == OPCODE_SIZE_8)
        return sizeof(UINT8);
    if (field == OPCODE_SIZE_16)
        return sizeof(UINT16);
    if (field != OPCODE_SIZE_BY_PREFIX)
        return 0;
    if (prefixes.hasRexW) {
        const bool isRegister = !opcode.isTwoByte && (opcode.byte & OPCODE_REGISTER_MASK) == OPCODE_REGISTER;
        return isRegister ? sizeof(UINT64) : sizeof(UINT32);
    }
    return prefixes.hasOperandSize ? sizeof(UINT16) : sizeof(UINT32);
}

UINT32 distanceSize(const Opcode & opcode, const Prefixes & prefixes)
{
    const UINT16 field = sizeField(opcode.entry, OPCODE_DISTANCE_SIZE_SHIFT);
    if (field == OPCODE_SIZE_8)
        return sizeof(UINT8);
    if (field != OPCODE_SIZE_BY_PREFIX)
        return 0;
    return prefixes.hasOperandSize ? sizeof(UINT16) : sizeof(UINT32);
}

// Reads code as instructions from its first byte to its last one, with all data between them, and copies it. What
// derives from it says where the bytes of the code and the operands are, and where they go
class CodeCopier {
public:
    CodeCopier(const std::vector<UINT16> & opcodeTable, const bool is64BitCode)
        : opcodes(opcodeTable),
          is64Bit(is64BitCode)
    { }
    virtual ~CodeCopier() { }
    bool copyInstruction();

protected:
    virtual bool peekByte(UINT8 & byte) const = 0;
    virtual bool copyByte(UINT8 & byte) = 0;
    virtual bool copyOperand() = 0;
    virtual bool copyRelativeOperand() = 0;

private:
    UINT32 addressSize(const Prefixes & prefixes) const
    {
        if (prefixes.hasAddressSize)
            return sizeof(UINT16);
        return is64Bit ? sizeof(UINT64) : sizeof(UINT32);
    }

    bool copyCode(UINT32 size);
    bool copyValue(UINT32 size);
    bool copyDistance(UINT32 size);
    bool copyPrefixes(Prefixes & prefixes);
    bool copyModRm(const Opcode & opcode, const Prefixes & prefixes);
    bool findEntry(Opcode & opcode) const;

    const std::vector<UINT16> & opcodes;
    const bool is64Bit;
};

// Puts the operands back into the code
class CodeJoiner : public CodeCopier {
public:
    CodeJoiner(const UByteArray & codeStream, const UByteArray & operandStream,
               const std::vector<UINT16> & opcodeTable, const bool is64BitCode)
        : CodeCopier(opcodeTable, is64BitCode),
          code(codeStream),
          operands(operandStream),
          codeOffset(0),
          operandsOffset(0)
    {
        joined.reserve((size_t)codeStream.size() + (size_t)operandStream.size());
    }

    bool join()
    {
        while (codeOffset < code.size()) {
            if (!copyInstruction())
                return false;
        }
        return operandsOffset == operands.size();
    }

    UByteArray result() const { return UByteArray(joined.data(), (int)joined.size()); }

private:
    bool peekByte(UINT8 & byte) const { return code.read(codeOffset, byte); }
    bool copyByte(UINT8 & byte);
    bool copyOperand();
    bool copyRelativeOperand();

    const ByteReader code;
    const ByteReader operands;
    UINT32 codeOffset;
    UINT32 operandsOffset;
    std::vector<char> joined;
};

// Takes the operands out of the code
class CodeSplitter : public CodeCopier {
public:
    CodeSplitter(const UByteArray & joinedCode, const std::vector<UINT16> & opcodeTable, const bool is64BitCode)
        : CodeCopier(opcodeTable, is64BitCode),
          joined(joinedCode),
          offset(0)
    { }

    // Returns false when the last instruction goes on behind the end
    bool split()
    {
        while (offset < joined.size()) {
            if (!copyInstruction())
                return false;
        }
        return true;
    }

    UByteArray codeStream() const { return UByteArray(code.data(), (int)code.size()); }
    UByteArray operandStream() const { return UByteArray(operands.data(), (int)operands.size()); }

private:
    bool peekByte(UINT8 & byte) const { return joined.read(offset, byte); }
    bool copyByte(UINT8 & byte);
    bool copyOperand();
    bool copyRelativeOperand();

    const ByteReader joined;
    UINT32 offset;
    std::vector<char> code;
    std::vector<char> operands;
};

bool CodeCopier::copyCode(const UINT32 size)
{
    UINT8 byte;
    for (UINT32 i = 0; i < size; i++) {
        if (!copyByte(byte))
            return false;
    }
    return true;
}

bool CodeJoiner::copyByte(UINT8 & byte)
{
    if (!code.read(codeOffset, byte))
        return false;
    joined.push_back((char)byte);
    codeOffset++;
    return true;
}

bool CodeJoiner::copyOperand()
{
    char bytes[OPERAND_SIZE];
    if (!operands.read(operandsOffset, bytes))
        return false;
    joined.insert(joined.end(), bytes, bytes + OPERAND_SIZE);
    operandsOffset += OPERAND_SIZE;
    return true;
}

// The stored address becomes the distance from the end of the operand again, even if a value follows behind it
bool CodeJoiner::copyRelativeOperand()
{
    UINT32 address;
    if (!operands.read(operandsOffset, address))
        return false;
    const UINT32 end = (UINT32)joined.size() + OPERAND_SIZE;
    const LE_UINT32 distance = address - SPLIT_CODE_BASE_ADDRESS - end;
    const char* bytes = reinterpret_cast<const char*>(&distance);
    joined.insert(joined.end(), bytes, bytes + OPERAND_SIZE);
    operandsOffset += OPERAND_SIZE;
    return true;
}

bool CodeSplitter::copyByte(UINT8 & byte)
{
    if (!joined.read(offset, byte))
        return false;
    code.push_back((char)byte);
    offset++;
    return true;
}

bool CodeSplitter::copyOperand()
{
    char bytes[OPERAND_SIZE];
    if (!joined.read(offset, bytes))
        return false;
    operands.insert(operands.end(), bytes, bytes + OPERAND_SIZE);
    offset += OPERAND_SIZE;
    return true;
}

// The distance from the end of the operand becomes the address it leads to
bool CodeSplitter::copyRelativeOperand()
{
    UINT32 distance;
    if (!joined.read(offset, distance))
        return false;
    offset += OPERAND_SIZE;
    const LE_UINT32 address = SPLIT_CODE_BASE_ADDRESS + offset + distance;
    const char* bytes = reinterpret_cast<const char*>(&address);
    operands.insert(operands.end(), bytes, bytes + OPERAND_SIZE);
    return true;
}

// All of a value that fills whole operands is in their stream, and what is left of it in the code
bool CodeCopier::copyValue(const UINT32 size)
{
    for (UINT32 i = 0; i < size / OPERAND_SIZE; i++) {
        if (!copyOperand())
            return false;
    }
    return copyCode(size % OPERAND_SIZE);
}

bool CodeCopier::copyDistance(const UINT32 size)
{
    if (size == OPERAND_SIZE)
        return copyRelativeOperand();
    return copyCode(size);
}

// Copies the prefixes in front of an opcode. A REX prefix is always the last one, and only 64-bit code has it
bool CodeCopier::copyPrefixes(Prefixes & prefixes)
{
    prefixes = Prefixes();
    UINT8 byte;
    for (UINT32 i = 0; i < MAX_PREFIXES; i++) {
        if (!peekByte(byte) || memchr(PREFIXES, byte, sizeof(PREFIXES) - 1) == NULL)
            break;
        prefixes.hasOperandSize |= byte == OPERAND_SIZE_PREFIX;
        prefixes.hasAddressSize |= byte == ADDRESS_SIZE_PREFIX;
        if (!copyByte(byte))
            return false;
    }
    if (!peekByte(byte))
        return false;
    if (!is64Bit || (byte & REX_PREFIX_MASK) != REX_PREFIX)
        return true;
    prefixes.hasRexW = (byte & REX_W) != 0;
    return copyByte(byte);
}

// Copies a ModRM byte with its SIB byte and displacement
bool CodeCopier::copyModRm(const Opcode & opcode, const Prefixes & prefixes)
{
    UINT8 modRm;
    if (!copyByte(modRm))
        return false;
    const UINT8 mod = modRm >> MOD_SHIFT;
    if (mod == MOD_REGISTER || (opcode.entry & OPCODE_HAS_MEMORY) == 0)
        return true;

    UINT8 base = modRm & REGISTER_MASK;
    if (prefixes.hasAddressSize) {
        if (mod == MOD_DISPLACEMENT8)
            return copyCode(sizeof(UINT8));
        const bool hasDisplacement = mod == MOD_DISPLACEMENT || base == BASE16_NONE;
        return !hasDisplacement || copyCode(sizeof(UINT16));
    }

    if (base == RM_SIB) {
        UINT8 sib;
        if (!copyByte(sib))
            return false;
        base = sib & REGISTER_MASK;
    }
    if (mod == MOD_DISPLACEMENT8)
        return copyCode(sizeof(UINT8));
    if (mod == MOD_DISPLACEMENT)
        return copyOperand();
    if (base != BASE_NONE)
        return true;
    return is64Bit ? copyRelativeOperand() : copyOperand();
}

// Looks the opcode up, and in its group the instruction that the ModRM byte behind it means
bool CodeCopier::findEntry(Opcode & opcode) const
{
    const size_t index = opcode.isTwoByte ? TWO_BYTE_OPCODES + opcode.byte : opcode.byte;
    opcode.entry = opcodes[index];
    if ((opcode.entry & OPCODE_IS_GROUP) == 0)
        return true;

    UINT8 modRm;
    if (!peekByte(modRm))
        return false;
    const size_t group = (opcode.entry >> OPCODE_GROUP_SHIFT) & OPCODE_GROUP_MASK;
    const size_t position = OPCODE_GROUPS + group * GROUP_SIZE + ((modRm >> EXTENSION_SHIFT) & REGISTER_MASK);
    if (position >= opcodes.size())
        return false;
    opcode.entry = (opcode.entry & OPCODE_FLAGS_MASK) | opcodes[position];
    return true;
}

bool CodeCopier::copyInstruction()
{
    Prefixes prefixes;
    Opcode opcode;
    if (!copyPrefixes(prefixes) || !copyByte(opcode.byte))
        return false;
    opcode.isTwoByte = opcode.byte == TWO_BYTE_PREFIX;
    if (opcode.isTwoByte) {
        // A byte that is no opcode behind 0Fh begins the next instruction
        UINT8 second;
        if (!peekByte(second))
            return false;
        if ((opcodes[TWO_BYTE_OPCODES + second] & OPCODE_UNDEFINED) != 0)
            return true;
        if (!copyByte(opcode.byte))
            return false;
    }
    if (!findEntry(opcode))
        return false;

    const UINT16 entry = opcode.entry;
    if ((entry & OPCODE_UNDEFINED) != 0)
        return true;
    if ((entry & OPCODE_HAS_MODRM) != 0 && !copyModRm(opcode, prefixes))
        return false;
    if ((entry & OPCODE_HAS_DISTANCE) != 0 && !copyDistance(distanceSize(opcode, prefixes)))
        return false;
    if ((entry & OPCODE_HAS_ADDRESS) != 0 && !copyValue(addressSize(prefixes)))
        return false;
    const UINT32 farPointerSize = prefixes.hasOperandSize ? sizeof(UINT32) : FAR_POINTER_SIZE;
    if ((entry & OPCODE_HAS_FAR_POINTER) != 0 && !copyValue(farPointerSize))
        return false;
    return (entry & OPCODE_HAS_VALUE) == 0 || copyValue(valueSize(opcode, prefixes));
}

// Where the streams are, and what the joined data is made of
struct SplitCode {
    SPLIT_CODE_HEADER header;
    std::vector<SPLIT_CODE_PIECE> pieces; // Without the end, each with its kind
    std::vector<UINT16> opcodes;
    bool is64Bit;
    UINT32 codeOffset;
    UINT32 operandsOffset;
    UINT32 joinedCodeSize;
};

// Finds the code. A container with code of both kinds isn't known
bool readCodeTable(const ByteReader & reader, SplitCode & split)
{
    const SPLIT_CODE_HEADER & header = split.header;
    split.is64Bit = header.CodeTableOffset != 0;
    if (!split.is64Bit) {
        split.codeOffset = header.Code32Offset;
        split.operandsOffset = header.Operands32Offset;
        split.joinedCodeSize = header.JoinedCode32Size;
        return true;
    }
    SPLIT_CODE_TABLE table;
    if (!reader.read(header.CodeTableOffset, table)
        || header.JoinedCode32Size != 0
        || header.Operands32Offset != header.Code32Offset)
        return false;
    split.codeOffset = table.CodeOffset;
    split.operandsOffset = table.OperandsOffset;
    split.joinedCodeSize = table.JoinedCodeSize;
    return true;
}

// Reads the pieces up to their end, and gives those without a kind the one of their place
bool readPieces(const ByteReader & reader, SplitCode & split)
{
    const UINT32 headerSize = sizeof(split.header);
    const UINT32 end = split.is64Bit ? split.header.CodeTableOffset : split.header.DataOffset;
    if (end < headerSize + sizeof(SPLIT_CODE_PIECE)
        || !reader.readArray(headerSize, (end - headerSize) / sizeof(SPLIT_CODE_PIECE), split.pieces)
        || split.pieces.back().Kind != SPLIT_CODE_PIECE_END)
        return false;
    split.pieces.pop_back();
    if (split.is64Bit)
        return true;

    const UINT8 kinds[] = { SPLIT_CODE_PIECE_DATA, SPLIT_CODE_PIECE_CODE, SPLIT_CODE_PIECE_DATA,
                            SPLIT_CODE_PIECE_RELOCATIONS };
    for (size_t i = 0; i < split.pieces.size(); i++) {
        if (split.pieces[i].Kind != SPLIT_CODE_PIECE_BY_PLACE)
            return false;
        split.pieces[i].Kind = kinds[i % sizeof(kinds)];
    }
    return true;
}

bool readSplitCode(const ByteReader & reader, SplitCode & split)
{
    const SPLIT_CODE_HEADER & header = split.header;
    if (!reader.read(0, split.header)
        || header.TotalSize != reader.size()
        || !readCodeTable(reader, split)
        || !readPieces(reader, split))
        return false;

    const UINT64 opcodesOffset = header.OpcodeTableOffset;
    const UINT64 opcodesSize = std::min<UINT64>(
        header.TotalSize - std::min<UINT64>(opcodesOffset, header.TotalSize), MAX_OPCODES * sizeof(UINT16));
    return reader.readArray(opcodesOffset, opcodesSize / sizeof(UINT16), split.opcodes)
        && split.opcodes.size() >= OPCODE_GROUPS;
}

struct StreamSizes {
    UINT64 data;
    UINT64 code;
    UINT64 relocations;
};

// Adds up the pieces of each kind. Their number fits in 16 bits and their sizes in 24, so the sums do in 64
bool sumPieces(const SplitCode & split, StreamSizes & sizes)
{
    sizes = StreamSizes();
    for (size_t i = 0; i < split.pieces.size(); i++) {
        const UINT32 size = split.pieces[i].Size;
        switch (split.pieces[i].Kind) {
            case SPLIT_CODE_PIECE_DATA:        sizes.data += size; break;
            case SPLIT_CODE_PIECE_CODE:        sizes.code += size; break;
            case SPLIT_CODE_PIECE_RELOCATIONS: sizes.relocations += size; break;
            default:                           return false;
        }
    }
    return true;
}

// The streams follow each other without gaps and hold exactly what the pieces take, so every offset follows from
// the sizes. Only the code can have some bytes left at its end
bool isSplitCodeValid(const SplitCode & split)
{
    const SPLIT_CODE_HEADER & header = split.header;
    StreamSizes sizes;
    if (!sumPieces(split, sizes)
        || header.JoinedSize != sizes.data + sizes.code + sizes.relocations
        || sizes.code > split.joinedCodeSize)
        return false;

    UINT64 dataOffset = sizeof(header) + (split.pieces.size() + 1) * sizeof(SPLIT_CODE_PIECE);
    if (split.is64Bit)
        dataOffset += sizeof(SPLIT_CODE_TABLE);
    const UINT64 codeOffset = dataOffset + sizes.data;
    const UINT64 relocationsOffset = codeOffset + split.joinedCodeSize;
    if (header.DataOffset != dataOffset || header.Code32Offset != codeOffset || split.codeOffset != codeOffset)
        return false;
    if (split.operandsOffset < codeOffset
        || split.operandsOffset > relocationsOffset
        || header.RelocationsOffset != relocationsOffset)
        return false;
    return header.OpcodeTableOffset == relocationsOffset + sizes.relocations;
}

// The code of all pieces, with its operands
bool joinCode(const UByteArray & container, const SplitCode & split, UByteArray & code)
{
    const UINT32 relocationsOffset = split.header.RelocationsOffset;
    const UByteArray codeStream =
        container.mid((int)split.codeOffset, (int)(split.operandsOffset - split.codeOffset));
    const UByteArray operandStream =
        container.mid((int)split.operandsOffset, (int)(relocationsOffset - split.operandsOffset));
    CodeJoiner joiner(codeStream, operandStream, split.opcodes, split.is64Bit);
    if (!joiner.join())
        return false;
    code = joiner.result();
    return true;
}

} // namespace

bool joinSplitCode(const UByteArray & container, UByteArray & joined)
{
    const ByteReader reader(container);
    SplitCode split;
    UByteArray code;
    if (!readSplitCode(reader, split) || !isSplitCodeValid(split) || !joinCode(container, split, code))
        return false;

    // The code was split as a whole, so its pieces can end inside of an instruction
    UINT32 dataOffset = split.header.DataOffset;
    UINT32 codeOffset = 0;
    UINT32 relocationsOffset = split.header.RelocationsOffset;
    UByteArray result;
    for (size_t i = 0; i < split.pieces.size(); i++) {
        const UINT32 size = split.pieces[i].Size;
        switch (split.pieces[i].Kind) {
            case SPLIT_CODE_PIECE_DATA:
                result += container.mid((int)dataOffset, (int)size);
                dataOffset += size;
                break;
            case SPLIT_CODE_PIECE_CODE:
                result += code.mid((int)codeOffset, (int)size);
                codeOffset += size;
                break;
            default:
                result += container.mid((int)relocationsOffset, (int)size);
                relocationsOffset += size;
                break;
        }
    }
    joined = result;
    return true;
}

bool splitJoinedCode(const UByteArray & joined, const UByteArray & oldContainer, UByteArray & container)
{
    SplitCode split;
    UByteArray oldCode;
    if (!readSplitCode(ByteReader(oldContainer), split)
        || !isSplitCodeValid(split)
        || split.header.JoinedSize != (UINT32)joined.size()
        || !joinCode(oldContainer, split, oldCode))
        return false;

    UByteArray data;
    UByteArray code;
    UByteArray relocations;
    UINT32 offset = 0;
    for (size_t i = 0; i < split.pieces.size(); i++) {
        const UByteArray piece = joined.mid((int)offset, (int)split.pieces[i].Size);
        offset += (UINT32)piece.size();
        switch (split.pieces[i].Kind) {
            case SPLIT_CODE_PIECE_DATA: data += piece; break;
            case SPLIT_CODE_PIECE_CODE: code += piece; break;
            default:                    relocations += piece; break;
        }
    }
    // No piece takes what is left at the end of the code
    code += oldCode.mid(code.size());
    CodeSplitter splitter(code, split.opcodes, split.is64Bit);
    if (!splitter.split())
        return false;

    // The code and its operands have the size they had together, so only the place between them moves
    UByteArray result = oldContainer.left((int)(UINT32)split.header.DataOffset)
        + data
        + splitter.codeStream()
        + splitter.operandStream()
        + relocations
        + oldContainer.mid((int)(UINT32)split.header.OpcodeTableOffset);
    const LE_UINT32 operandsOffset = split.codeOffset + (UINT32)splitter.codeStream().size();
    UINT32 place = (UINT32)offsetof(SPLIT_CODE_HEADER, Operands32Offset);
    if (split.is64Bit)
        place = split.header.CodeTableOffset + (UINT32)offsetof(SPLIT_CODE_TABLE, OperandsOffset);
    const char* const bytes = reinterpret_cast<const char*>(&operandsOffset);
    std::copy(bytes, bytes + sizeof(operandsOffset), result.data() + place);
    container = result;
    return true;
}
