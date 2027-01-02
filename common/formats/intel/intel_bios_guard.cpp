/* intel_bios_guard.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of BIOS Guard scripts, called through the table of formats.
 */

#include "intel_bios_guard.h"

#include <algorithm>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

// The name of the platform, or an empty string if the field isn't one
static std::string platformName(const BIOS_GUARD_HEADER & header)
{
    std::string name;
    size_t i = 0;
    for (; i < sizeof(header.Platform) && header.Platform[i] != 0; i++) {
        if (header.Platform[i] < ' ' || header.Platform[i] > '~')
            return std::string();
        name += header.Platform[i];
    }
    for (; i < sizeof(header.Platform); i++) {
        if (header.Platform[i] != 0)
            return std::string();
    }
    return name;
}

struct CertificateType {
    UINT32 keyType;
    UINT32 signatureType;
    UINT32 keySize; // In bytes
    UINT16 hashAlgorithm;
};

static const CertificateType certificateTypes[] = {
    { 1, 1, 0x100, TCG_HASH_ALGORITHM_ID_SHA256 },
    { 2, 3, 0x180, TCG_HASH_ALGORITHM_ID_SHA256 },
    { 3, 5, 0x180, TCG_HASH_ALGORITHM_ID_SHA384 },
};

static const CertificateType* certificateTypeAt(const ByteReader & reader, const UINT64 offset)
{
    BIOS_GUARD_CERTIFICATE_HEADER header;
    if (!reader.read(offset, header))
        return NULL;
    for (size_t i = 0; i < sizeof(certificateTypes) / sizeof(certificateTypes[0]); i++) {
        const CertificateType & type = certificateTypes[i];
        if (header.KeyType == type.keyType && header.SignatureType == type.signatureType)
            return &type;
    }
    return NULL;
}

static UINT32 certificateSize(const CertificateType & type)
{
    return (UINT32)(sizeof(BIOS_GUARD_CERTIFICATE_HEADER) + type.keySize + sizeof(UINT32) + type.keySize);
}

namespace {

// The kinds of the three operands: a register, a buffer, a pointer to the flash, a number, or none
struct InstructionType {
    UINT16 number;
    const char* name;
    const char* operands;
};

const InstructionType instructionTypes[] = {
    { 0x00, "nop", "---" },
    { 0x01, "begin", "---" },
    { 0x10, "write", "FBR" },
    { 0x11, "write", "FBI" },
    { 0x12, "read", "BFR" },
    { 0x13, "read", "BFI" },
    { 0x14, "erase block", "F--" },
    { 0x15, "erase 64K block", "F--" },
    { 0x20, "EC command", "R--" },
    { 0x21, "EC command", "--I" },
    { 0x22, "EC status", "R--" },
    { 0x23, "EC data write", "R--" },
    { 0x24, "EC data write", "--I" },
    { 0x25, "EC data read", "R--" },
    { 0x30, "add", "RR-" },
    { 0x31, "add", "R-I" },
    { 0x32, "add", "BR-" },
    { 0x33, "add", "B-I" },
    { 0x34, "add", "FR-" },
    { 0x35, "add", "F-I" },
    { 0x36, "subtract", "RR-" },
    { 0x37, "subtract", "R-I" },
    { 0x38, "subtract", "BR-" },
    { 0x39, "subtract", "B-I" },
    { 0x3A, "subtract", "FR-" },
    { 0x3B, "subtract", "F-I" },
    { 0x40, "and", "RR-" },
    { 0x41, "and", "R-I" },
    { 0x42, "or", "RR-" },
    { 0x43, "or", "R-I" },
    { 0x44, "shift right", "R-I" },
    { 0x45, "shift left", "R-I" },
    { 0x46, "rotate right", "R-I" },
    { 0x47, "rotate left", "R-I" },
    { 0x50, "set", "RR-" },
    { 0x51, "set", "R-I" },
    { 0x52, "set", "BR-" },
    { 0x53, "set", "B-I" },
    { 0x54, "set", "FR-" },
    { 0x55, "set", "F-I" },
    { 0x60, "load byte", "RB-" },
    { 0x61, "load word", "RB-" },
    { 0x62, "load dword", "RB-" },
    { 0x63, "store byte", "BR-" },
    { 0x64, "store word", "BR-" },
    { 0x65, "store dword", "BR-" },
    { 0x70, "compare", "RR-" },
    { 0x71, "compare", "R-I" },
    { 0x72, "compare", "BR-" },
    { 0x73, "compare", "B-I" },
    { 0x74, "compare", "FR-" },
    { 0x75, "compare", "F-I" },
    { 0x76, "compare", "BBR" },
    { 0x77, "compare", "BBI" },
    { 0x80, "copy", "BBR" },
    { 0x81, "copy", "BBI" },
    { 0x90, "jump", "--I" },
    { 0x91, "jump if equal", "--I" },
    { 0x92, "jump if not equal", "--I" },
    { 0x93, "jump if greater", "--I" },
    { 0x94, "jump if greater or equal", "--I" },
    { 0x95, "jump if less", "--I" },
    { 0x96, "jump if less or equal", "--I" },
    { 0x97, "jump", "R--" },
    { 0xA0, "log", "IR-" },
    { 0xA1, "log", "I-I" },
    { 0xB0, "read status", "R--" },
    { 0xB1, "read key slot", "R--" },
    { 0xB2, "read random", "R--" },
    { 0xC0, "stall", "--I" },
    { 0xC1, "read timer", "R--" },
    { 0xC2, "set timer", "---" },
    { 0xC3, "clear timer", "---" },
    { 0xFF, "end", "---" },
};

const UINT16 BIOS_GUARD_SET_BUFFER = 0x53; // A place in the data of the block
const UINT16 BIOS_GUARD_SET_FLASH = 0x55;
const UINT16 BIOS_GUARD_FIRST_JUMP = 0x90;
const UINT16 BIOS_GUARD_LAST_JUMP = 0x96;
const size_t BIOS_GUARD_OPERANDS = 3;

}

static bool isJump(const UINT16 number)
{
    return number >= BIOS_GUARD_FIRST_JUMP && number <= BIOS_GUARD_LAST_JUMP;
}

static void readOperands(const BIOS_GUARD_INSTRUCTION & instruction, UINT32 (&operands)[BIOS_GUARD_OPERANDS])
{
    operands[0] = instruction.First;
    operands[1] = instruction.Second;
    operands[2] = instruction.Third;
}

// The type of an instruction, or NULL for an unknown one, which has another number or an operand too many
static const InstructionType* instructionTypeOf(const BIOS_GUARD_INSTRUCTION & instruction)
{
    UINT32 operands[BIOS_GUARD_OPERANDS];
    readOperands(instruction, operands);
    for (const InstructionType & type : instructionTypes) {
        if (type.number != instruction.Number)
            continue;
        for (size_t i = 0; i < BIOS_GUARD_OPERANDS; i++) {
            if (type.operands[i] == '-' && operands[i] != 0)
                return NULL;
        }
        return &type;
    }
    return NULL;
}

static UString instructionText(const BIOS_GUARD_INSTRUCTION & instruction)
{
    UINT32 operands[BIOS_GUARD_OPERANDS];
    readOperands(instruction, operands);
    const InstructionType* const type = instructionTypeOf(instruction);
    if (type == NULL)
        return usprintf("unknown %Xh: %Xh, %Xh, %Xh", (UINT32)instruction.Number, operands[0], operands[1],
                        operands[2]);
    if (isJump(instruction.Number))
        return usprintf("%s to %u", type->name, operands[2]);

    UString text(type->name);
    const char* separator = " ";
    for (size_t i = 0; i < BIOS_GUARD_OPERANDS; i++) {
        const char kind = type->operands[i];
        if (kind == '-')
            continue;
        text += UString(separator);
        text += kind == 'I' ? usprintf("%Xh", operands[i]) : usprintf("%c%u", kind, operands[i]);
        separator = ", ";
    }
    return text;
}

static std::vector<BIOS_GUARD_INSTRUCTION> instructionsOf(const ByteReader & reader, const UINT64 offset,
                                                          const UINT32 size)
{
    std::vector<BIOS_GUARD_INSTRUCTION> instructions;
    BIOS_GUARD_INSTRUCTION instruction;
    for (UINT64 i = 0; i < size && reader.read(offset + i, instruction); i += sizeof(instruction))
        instructions.push_back(instruction);
    return instructions;
}

static UString instructionLines(const UByteArray & script)
{
    const std::vector<BIOS_GUARD_INSTRUCTION> instructions =
        instructionsOf(ByteReader(script), 0, (UINT32)script.size());
    std::vector<UString> rows;
    for (size_t i = 0; i < instructions.size(); i++)
        rows.push_back(usprintf("%3u  ", (UINT32)i) + instructionText(instructions[i]));
    ItemInfo info;
    info.rows("Instructions", rows);
    return info.toString();
}

// Whether nothing in a script is unknown, and each jump stays in it
static bool isKnownCode(const std::vector<BIOS_GUARD_INSTRUCTION> & instructions)
{
    for (const BIOS_GUARD_INSTRUCTION & instruction : instructions) {
        if (instructionTypeOf(instruction) == NULL)
            return false;
        if (isJump(instruction.Number) && instruction.Third >= instructions.size())
            return false;
    }
    return true;
}

// The first three instructions behind the one that begins a script set registers to source, size and target
static const UINT32 BIOS_GUARD_COPY_NUMBERS = 3;

const UByteArray BIOS_GUARD_COPY_SCRIPT_HASH("\x5C\xAC\x48\xEE\xCE\x7E\x34\xFB\x31\x4F\xD9\x96\x0F\x77\x91\xAC"
                                             "\x9C\x6E\x28\x9A\x6F\x6B\x83\xB2\xDB\xD4\x9C\x11\xBD\xFB\xF3\xFD",
                                             32);

bool biosGuardScriptHash(const UByteArray & script, UByteArray & hash)
{
    UByteArray blanked = script;
    for (UINT32 i = 1; i <= BIOS_GUARD_COPY_NUMBERS; i++) {
        const UINT32 offset = i * (UINT32)sizeof(BIOS_GUARD_INSTRUCTION);
        if (!ByteReader(script).fits(offset, sizeof(BIOS_GUARD_INSTRUCTION)))
            return false;
        for (UINT32 b = offsetof(BIOS_GUARD_INSTRUCTION, Third); b < sizeof(BIOS_GUARD_INSTRUCTION); b++)
            blanked[(int)(offset + b)] = 0;
    }
    hash = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, blanked);
    return true;
}

bool findBiosGuardCopy(const UByteArray & script, const UByteArray & knownHash, BiosGuardCopy & copy)
{
    UByteArray hash;
    if (!biosGuardScriptHash(script, hash) || hash != knownHash)
        return false;
    const std::vector<BIOS_GUARD_INSTRUCTION> instructions =
        instructionsOf(ByteReader(script), 0, (UINT32)script.size());
    copy.source = instructions[1].Third;
    copy.size = instructions[2].Third;
    copy.target = instructions[BIOS_GUARD_COPY_NUMBERS].Third;
    return true;
}

bool biosGuardCopiedRanges(const BiosGuardCopy & copy, const UINT32 regionBase, const UINT32 regionSize,
                           COPIED_RANGES_RECORD & ranges)
{
    const UINT32 first = std::min(copy.source, copy.target);
    const UINT32 second = std::max(copy.source, copy.target);
    if (copy.size == 0 || second - first < copy.size || (UINT64)second + copy.size > regionSize)
        return false;
    ranges.first = regionBase + first;
    ranges.second = regionBase + second;
    ranges.size = copy.size;
    ranges.certain = TRUE;
    return true;
}

// Reads the header of a script that ends as it should
static bool readScriptHeader(const ByteReader & reader, const UINT64 offset, BIOS_GUARD_HEADER & header)
{
    if (!reader.read(offset, header) || platformName(header).empty())
        return false;
    const UINT32 size = header.ScriptSize;
    if (size == 0 || size > BIOS_GUARD_MAX_SCRIPT_SIZE || size % BIOS_GUARD_INSTRUCTION_SIZE != 0)
        return false;
    const UINT64 last = offset + sizeof(header) + size - BIOS_GUARD_INSTRUCTION_SIZE;
    UINT8 code;
    return reader.read(last, code)
        && code == BIOS_GUARD_END_INSTRUCTION
        && isFilledWith(reader, last + sizeof(code), BIOS_GUARD_INSTRUCTION_SIZE - sizeof(code), 0);
}

static bool readHeader(const ByteReader & reader, const UINT32 offset, BIOS_GUARD_HEADER & header)
{
    if (!readScriptHeader(reader, offset, header))
        return false;
    const UINT64 script = (UINT64)offset + sizeof(header);
    const UINT32 size = header.ScriptSize;
    // Data that are missing prove nothing, so the script has to
    return header.DataSize == 0
        || (!reader.fits(script + size, header.DataSize) && isKnownCode(instructionsOf(reader, script, size)));
}

bool readBiosGuardBlock(const ByteReader & reader, const UINT64 offset, BiosGuardBlock & block)
{
    if (!readScriptHeader(reader, offset, block.header))
        return false;
    block.dataOffset = (UINT32)sizeof(block.header) + block.header.ScriptSize;
    block.certificateSize = 0;
    UINT64 size = (UINT64)block.dataOffset + block.header.DataSize;
    if ((block.header.Attributes & BIOS_GUARD_ATTRIBUTE_SIGNED) != 0) {
        const CertificateType* const type = certificateTypeAt(reader, offset + size);
        if (type == NULL)
            return false;
        block.certificateSize = certificateSize(*type);
        size += block.certificateSize;
    }
    if (size > UINT32_MAX || !reader.fits(offset, size))
        return false;
    block.size = (UINT32)size;
    return true;
}

bool biosGuardBlockAddress(const UByteArray & script, UINT32 & address)
{
    bool hasFlash = false;
    bool hasBuffer = false;
    UINT32 flash = 0;
    UINT32 buffer = 0;
    for (const BIOS_GUARD_INSTRUCTION & instruction :
         instructionsOf(ByteReader(script), 0, (UINT32)script.size())) {
        if (instruction.First != 0)
            continue;
        if (!hasFlash && instruction.Number == BIOS_GUARD_SET_FLASH) {
            hasFlash = true;
            flash = instruction.Third;
        }
        else if (!hasBuffer && instruction.Number == BIOS_GUARD_SET_BUFFER) {
            hasBuffer = true;
            buffer = instruction.Third;
        }
    }
    if (!hasFlash || !hasBuffer || flash < buffer)
        return false;
    address = flash - buffer;
    return true;
}

UINT32 intelBiosGuardScriptSize(RawAreaSearch & search, const UINT32 offset)
{
    const ByteReader & reader = search.reader;
    BIOS_GUARD_HEADER header;
    if (!readHeader(reader, offset, header))
        return 0;
    const UINT32 size = (UINT32)sizeof(header) + header.ScriptSize;
    if ((header.Attributes & BIOS_GUARD_ATTRIBUTE_SIGNED) == 0)
        return size;
    const CertificateType* const type = certificateTypeAt(reader, (UINT64)offset + size);
    if (type == NULL || !reader.fits((UINT64)offset + size, certificateSize(*type)))
        return size;
    return size + certificateSize(*type);
}

static ItemInfo scriptInfo(const BIOS_GUARD_HEADER & header)
{
    ItemInfo info;
    info.text("Version", usprintf("%u.%u", header.VersionMajor, header.VersionMinor));
    info.text("Platform", UString(platformName(header).c_str()));
    const std::vector<const char*> attributes = { "signed" };
    info.bits("Attributes", header.Attributes, attributes, 8);
    info.text("Script version", usprintf("%u.%u", header.ScriptVersionMajor, header.ScriptVersionMinor));
    info.size("Script size", header.ScriptSize);
    if (header.DataSize != 0)
        info.phrases("Data size",
                     usprintf("%Xh (%u), not in the package", (UINT32)header.DataSize, (UINT32)header.DataSize));
    info.hex("BIOS SVN", header.BiosSvn, 8);
    info.hex("EC SVN", header.EcSvn, 8);
    info.hex("Vendor info", header.VendorInfo, 8);
    return info;
}

USTATUS parseIntelBiosGuardScript(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                                  const UModelIndex & parent)
{
    BIOS_GUARD_HEADER header;
    if (!readHeader(ByteReader(data), 0, header))
        return U_INVALID_PARAMETER;
    TreeModel* model = context.model;
    const UINT32 headerSize = sizeof(header);
    const UModelIndex index =
        model->addItem(localOffset, Types::BiosGuardScript, 0, UString("BIOS Guard script"),
                       UString(platformName(header).c_str()), scriptInfo(header).toString(),
                       data.left((int)headerSize), data.mid((int)headerSize, (int)(UINT32)header.ScriptSize),
                       data.mid((int)(headerSize + header.ScriptSize)), parent);
    context.verifyLater(ItemLists::BiosGuardScripts, index);
    return U_SUCCESS;
}

BiosGuardSignature checkBiosGuardSignature(const UByteArray & signedData, const UByteArray & certificate)
{
    BiosGuardSignature check = { IntegrityResults::NotVerified, 0, 0, UByteArray(), 0 };
    const ByteReader reader(certificate);
    const CertificateType* const type = certificateTypeAt(reader, 0);
    if (type == NULL || !reader.fits(0, certificateSize(*type)))
        return check;
    const UINT32 modulusOffset = sizeof(BIOS_GUARD_CERTIFICATE_HEADER);
    const UINT32 signatureOffset = modulusOffset + type->keySize + sizeof(UINT32);
    const std::string stored = byteString(certificate.mid((int)modulusOffset, (int)type->keySize));
    const std::string modulus(stored.rbegin(), stored.rend());
    const std::string signature = byteString(certificate.mid((int)signatureOffset, (int)type->keySize));
    LE_UINT32 exponent = { };
    (void)reader.read(modulusOffset + type->keySize, exponent);
    check.keySize = type->keySize;
    check.hashAlgorithm = type->hashAlgorithm;
    check.modulus = UByteArray(modulus.data(), (int)modulus.size());
    check.exponent = exponent;
    const rsa_signature_check result = rsa_check_signature(
        reinterpret_cast<const UINT8*>(modulus.data()), type->keySize, exponent,
        reinterpret_cast<const UINT8*>(signature.data()), type->keySize, TCG_SIGNATURE_SCHEME_ID_RSASSA,
        type->hashAlgorithm, reinterpret_cast<const UINT8*>(signedData.constData()), (UINT32)signedData.size());
    if (result != RSA_SIGNATURE_NOT_SUPPORTED)
        check.result = integrityResultOf(result == RSA_SIGNATURE_VALID);
    return check;
}

// The signature is one of all in front of the certificate, and of the data that the script writes
static void verifyScript(ParserContext & context, const UModelIndex & script, const bool isWithoutData)
{
    const char* const label = "Signature";
    TreeModel* model = context.model;
    const UByteArray certificate = model->tail(script);
    const UByteArray data = model->header(script) + model->body(script);
    const BiosGuardSignature check = checkBiosGuardSignature(data, certificate);
    ItemInfo info;
    if (check.keySize == 0) {
        info.notVerified(label, "no known certificate follows the script");
        model->addInfoLine(script, info.toString());
        return;
    }

    info.text("Signature scheme",
              usprintf("RSA-%u with ", check.keySize * 8) + hashTypeToUString(check.hashAlgorithm));
    UINT8 result = IntegrityResults::NotVerified;
    if (isWithoutData) {
        info.notVerified(label, "the data aren't in the package");
    }
    else if (check.result == IntegrityResults::NotVerified) {
        info.notVerified(label, "its key isn't supported");
    }
    else {
        result = check.result;
        info.result(label, result == IntegrityResults::Valid);
    }
    const ItemProtection protection = { IntegrityMechanisms::BiosGuardSignature,
                                        check.hashAlgorithm,
                                        result,
                                        { 0, (UINT32)data.size() },
                                        { (UINT32)data.size(), (UINT32)certificate.size() } };
    context.addOwnProtection(script, protection);
    if (result == IntegrityResults::Invalid)
        context.msgError(BiosGuardMessages::SignatureInvalid, UString("BIOS Guard script signature is invalid"),
                         script);
    model->addInfoLine(script, info.toString());

    ItemInfo platform;
    platform.text("Platform", model->text(script));
    context.securityInfo += UString("BIOS Guard script found");
    if (model->inImage(script))
        context.securityInfo += usprintf(" at base %Xh", model->base(script));
    context.securityInfo += UString("\n") + platform.toString() + info.toString();
    context.securityInfo += UString("RSA public key:") + hexBytes(byteString(check.modulus), true) + UString("\n");
    context.securityInfo += UString("\n");
}

// Whether offsets in the BIOS region count from the start of an item, which is the image when that has no regions
static bool isBiosRegion(const TreeModel & model, const UModelIndex & index)
{
    if (model.type(index) == Types::Region)
        return model.subtype(index) == Subtypes::BiosRegion;
    return model.type(index) == Types::Image && model.subtype(index) == Subtypes::UefiImage;
}

static UString copyLines(ParserContext & context, const UModelIndex & index, const UByteArray & script)
{
    BiosGuardCopy copy = { };
    ItemInfo info;
    if (findBiosGuardCopy(script, BIOS_GUARD_COPY_SCRIPT_HASH, copy)) {
        info.size("Copy size", copy.size);
        info.text("Copy source", usprintf("%Xh of the BIOS region", copy.source));
        info.text("Copy target", usprintf("%Xh of the BIOS region", copy.target));
        const TreeModel & model = *context.model;
        UModelIndex region = model.parent(index);
        while (region.isValid() && !isBiosRegion(model, region))
            region = model.parent(region);
        COPIED_RANGES_RECORD ranges = { };
        if (region.isValid()
            && model.inImage(region)
            && biosGuardCopiedRanges(copy, model.base(region), model.fullSize(region), ranges))
            (void)context.addRecord(index, ranges);
    }
    return info.toString();
}

// The list of the instructions is long, so it goes behind the result of the signature
void verifyIntelBiosGuardScripts(ParserContext & context)
{
    TreeModel* model = context.model;
    const std::vector<UModelIndex> & scripts = context.itemsToVerify[ItemLists::BiosGuardScripts];
    std::vector<UModelIndex> signedScripts;
    for (size_t i = 0; i < scripts.size(); i++) {
        const UByteArray headerBytes = model->header(scripts[i]);
        BIOS_GUARD_HEADER header = { };
        (void)ByteReader(headerBytes).read(0, header);
        if ((header.Attributes & BIOS_GUARD_ATTRIBUTE_SIGNED) == 0)
            continue;
        signedScripts.push_back(scripts[i]);
        if (signedScripts.size() <= MAX_VERIFIED_ITEMS)
            verifyScript(context, scripts[i], header.DataSize != 0);
    }
    context.leaveUnverified(signedScripts, MAX_VERIFIED_ITEMS, "Signature", "signed BIOS Guard scripts",
                            IntegrityMechanisms::BiosGuardSignature, TCG_HASH_ALGORITHM_ID_SHA256);
    for (size_t i = 0; i < scripts.size(); i++) {
        const UByteArray script = model->body(scripts[i]);
        model->addInfoLine(scripts[i], copyLines(context, scripts[i], script) + instructionLines(script));
    }
}
