/* amd_psp_signature.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parsers of the files that the directories of AMD flash images list.
 */

#include "amd_psp_signature.h"

#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../treemodel.h"
#include "../../utility.h"
#include "amd_psp_file.h"

#define RSA_2048_BITS 2048
#define RSA_4096_BITS 4096
#define RSA_EXPONENT  65537

#define PSP_COMPRESSED_DATA_ALIGNMENT 16
#define PSP_KEY_ID_SIZE               16

// Real images have about 400 files with a signature, and up to three keys that share an ID
#define MAX_VERIFIED_PSP_FILES 2048
#define MAX_VERIFIED_BIOSES    64
#define MAX_PSP_KEYS_PER_ID    4
#define MAX_PSP_KEY_IDS        256

// An RSA key, with the highest byte of the modulus first
struct PspKey {
    std::string id;
    std::string modulus;
};
typedef std::map<std::string, std::vector<PspKey>> PspKeys; // By their ID

// What a signature covers and where it and the covered bytes lie in the file
struct PspSignedData {
    UByteArray data;
    UByteArray signature;
    ItemRange covered;
    ItemRange own;
};

static std::string reversed(const std::string & bytes)
{
    return std::string(bytes.rbegin(), bytes.rend());
}

static std::string keyIdOf(const UINT8* id)
{
    return std::string(reinterpret_cast<const char*>(id), PSP_KEY_ID_SIZE);
}

static bool isKnownKeySize(const UINT32 bits)
{
    return bits == RSA_2048_BITS || bits == RSA_4096_BITS;
}

// Reads the key at an offset of the data. Returns its size without the signature, or 0 when there is no key
static UINT32 readPspKey(const UByteArray & data, const UINT64 offset, AMD_PSP_KEY_HEADER & header, PspKey & key)
{
    const ByteReader reader(data);
    if (!reader.read(offset, header)
        || header.Version != AMD_PSP_KEY_VERSION
        || !isKnownKeySize(header.ModulusBits)
        || header.ExponentBits != header.ModulusBits)
        return 0;
    const UINT32 numberSize = header.ModulusBits / 8;
    const UINT32 size = (UINT32)sizeof(header) + 2 * numberSize;
    if (!reader.fits(offset, size))
        return 0;
    const int exponentOffset = (int)(offset + sizeof(header));
    UINT32 exponent = 0;
    (void)reader.read((UINT64)exponentOffset, exponent);
    const UINT32 zeros = numberSize - (UINT32)sizeof(exponent);
    if (exponent != RSA_EXPONENT || !isFilledWith(reader, offset + sizeof(header) + sizeof(exponent), zeros, 0))
        return 0;
    key.id = keyIdOf(header.KeyId);
    key.modulus = reversed(byteString(data.mid(exponentOffset + (int)numberSize, numberSize)));
    return size;
}

bool isPspKey(const UByteArray & file)
{
    AMD_PSP_KEY_HEADER header;
    PspKey key;
    return readPspKey(file, 0, header, key) != 0;
}

static void addKey(PspKeys & keys, const PspKey & key)
{
    if (keys.count(key.id) == 0 && keys.size() >= MAX_PSP_KEY_IDS)
        return;
    std::vector<PspKey> & sameId = keys[key.id];
    for (size_t i = 0; i < sameId.size(); i++) {
        if (sameId[i].modulus == key.modulus)
            return;
    }
    if (sameId.size() < MAX_PSP_KEYS_PER_ID)
        sameId.push_back(key);
}

static bool readPspFileHeader(const UByteArray & data, AMD_PSP_FILE_HEADER & header)
{
    return data.size() >= AMD_PSP_FILE_HEADER_SIZE && ByteReader(data).read(0, header);
}

// The keys of a store in the signed data of a file. Stops at the first one that doesn't fit
static std::vector<std::pair<AMD_PSP_STORED_KEY_HEADER, PspKey>> storedKeys(const UByteArray & file)
{
    std::vector<std::pair<AMD_PSP_STORED_KEY_HEADER, PspKey>> keys;
    const ByteReader reader(file);
    AMD_PSP_KEY_STORE_HEADER store;
    if (!reader.read(AMD_PSP_FILE_HEADER_SIZE, store) || store.Signature != AMD_PSP_KEY_STORE_SIGNATURE)
        return keys;
    const UINT64 end = std::min((UINT64)AMD_PSP_FILE_HEADER_SIZE + store.Size, (UINT64)file.size());
    UINT64 offset = AMD_PSP_FILE_HEADER_SIZE + sizeof(store);
    AMD_PSP_STORED_KEY_HEADER header;
    while (reader.read(offset, header) && header.Size > sizeof(header) && offset + header.Size <= end) {
        const UINT32 modulusSize = header.Size - (UINT32)sizeof(header);
        const bool isRsa = header.KeyType == AMD_PSP_STORED_KEY_TYPE_RSA && header.Exponent == RSA_EXPONENT;
        if (isRsa && isKnownKeySize(header.KeyBits) && modulusSize == header.KeyBits / 8) {
            PspKey key;
            key.id = keyIdOf(header.KeyId);
            key.modulus = reversed(byteString(file.mid((int)(offset + sizeof(header)), (int)modulusSize)));
            keys.push_back(std::make_pair(header, key));
        }
        offset += header.Size;
    }
    return keys;
}

// An item of a file with parts has the bytes of the first one, which is an item of its own
static bool hasPspFiles(const TreeModel* model, const UModelIndex & index)
{
    return model->rowCount(index) > 0 && model->type(model->index(0, 0, index)) == Types::PspFile;
}

static std::vector<UModelIndex> filesToVerify(const ParserContext & context,
                                              const std::vector<UModelIndex> & listed)
{
    std::vector<UModelIndex> files;
    for (size_t i = 0; i < listed.size() && files.size() < MAX_VERIFIED_PSP_FILES; i++) {
        if (!hasPspFiles(context.model, listed[i]))
            files.push_back(listed[i]);
    }
    return files;
}

// Some files, such as the PSP's boot loader, have keys inside of them. They are found by the two sizes in the
// header of a key, which are the same, and whose lowest byte is 0
static void addKeysInside(const UByteArray & data, const UINT32 keyBits, PspKeys & keys)
{
    const LE_UINT32 sizes[] = { keyBits, keyBits };
    const UByteArray wanted(reinterpret_cast<const char*>(sizes) + 1, (int)sizeof(sizes) - 1);
    const int sizesOffset = (int)offsetof(AMD_PSP_KEY_HEADER, ExponentBits) + 1;
    AMD_PSP_KEY_HEADER header;
    PspKey key;
    for (int found = data.indexOf(wanted); found >= 0; found = data.indexOf(wanted, found + 1)) {
        if (found >= sizesOffset && readPspKey(data, (UINT64)(found - sizesOffset), header, key) != 0)
            addKey(keys, key);
    }
}

static PspKeys keysOfImage(ParserContext & context, const std::vector<UModelIndex> & files)
{
    PspKeys keys;
    for (size_t i = 0; i < files.size(); i++) {
        const UByteArray data = context.model->body(files[i]);
        const std::vector<std::pair<AMD_PSP_STORED_KEY_HEADER, PspKey>> stored = storedKeys(data);
        for (size_t j = 0; j < stored.size(); j++)
            addKey(keys, stored[j].second);
        if (!context.takeHashingBudget((UINT64)data.size()))
            continue;
        addKeysInside(data, RSA_2048_BITS, keys);
        addKeysInside(data, RSA_4096_BITS, keys);
    }
    return keys;
}

static UINT16 hashAlgorithmOf(const size_t signatureSize)
{
    if (signatureSize == RSA_4096_BITS / 8)
        return TCG_HASH_ALGORITHM_ID_SHA384;
    return TCG_HASH_ALGORITHM_ID_SHA256;
}

// Files have the highest byte of the signature first, while keys and the files of older processors have the lowest
// one there. The padding of a signature rules out that the wrong order fits
static bool isValidSignature(const PspKey & key, const PspSignedData & part)
{
    const std::string stored = byteString(part.signature);
    const std::string orders[] = { stored, reversed(stored) };
    for (int i = 0; i < 2; i++) {
        const auto result = rsa_check_signature(
            reinterpret_cast<const UINT8*>(key.modulus.data()), (UINT32)key.modulus.size(), RSA_EXPONENT,
            reinterpret_cast<const UINT8*>(orders[i].data()), (UINT32)orders[i].size(),
            TCG_SIGNATURE_SCHEME_ID_RSAPSS, hashAlgorithmOf(stored.size()),
            reinterpret_cast<const UINT8*>(part.data.constData()), (UINT32)part.data.size());
        if (result == RSA_SIGNATURE_VALID)
            return true;
    }
    return false;
}

// Takes the signature of a size at an offset of the file, if it fits
static void addSignedData(std::vector<PspSignedData> & parts, const UByteArray & file, const UByteArray & data,
                          const UINT32 coveredSize, const UINT64 signatureOffset, const UINT32 signatureSize)
{
    if (signatureOffset + signatureSize > (UINT64)file.size())
        return;
    const PspSignedData part = { data,
                                 file.mid((int)signatureOffset, (int)signatureSize),
                                 { 0, coveredSize },
                                 { (UINT32)signatureOffset, signatureSize } };
    parts.push_back(part);
}

static bool unpackPspData(ParserContext & context, const UByteArray & compressed, UByteArray & data)
{
    return zlibDecompress(compressed, data) == U_SUCCESS && context.takeHashingBudget((UINT64)data.size());
}

// What the signature of a file can cover. Files of some older processors were compressed after they were signed,
// so the signature covers the unpacked data, or is in it. Others were compressed before that
static std::vector<PspSignedData> signedDataOf(ParserContext & context, const UByteArray & file,
                                               const AMD_PSP_FILE_HEADER & header, const UINT32 signatureSize)
{
    std::vector<PspSignedData> parts;
    const UINT64 headerSize = AMD_PSP_FILE_HEADER_SIZE;
    const UINT64 paddedSize = ((UINT64)header.CompressedSize + PSP_COMPRESSED_DATA_ALIGNMENT - 1)
        & ~(UINT64)(PSP_COMPRESSED_DATA_ALIGNMENT - 1);
    UByteArray unpacked;
    const bool isCompressed = header.Compressed == 1;
    if (isCompressed && header.CompressedSize == 0) {
        const UINT64 end = headerSize + header.SignedSize;
        AMD_PSP_FILE_HEADER inner;
        if (end > (UINT64)file.size()
            || !unpackPspData(context, file.mid((int)headerSize, (int)header.SignedSize), unpacked)
            || !readPspFileHeader(unpacked, inner))
            return parts;
        const UINT64 innerEnd = headerSize + inner.SignedSize;
        addSignedData(parts, unpacked, unpacked.left((int)std::min(innerEnd, (UINT64)unpacked.size())),
                      (UINT32)end, innerEnd, signatureSize);
        if (!parts.empty())
            parts.back().own = ItemRange(); // In the compressed data, which is covered
        return parts;
    }
    const bool isSignedUnpacked =
        isCompressed && header.SignedSize != header.CompressedSize && header.SignedSize != paddedSize;
    if (isSignedUnpacked) {
        const UINT64 end = headerSize + paddedSize;
        if (end > (UINT64)file.size())
            return parts;
        if (unpackPspData(context, file.mid((int)headerSize, (int)header.CompressedSize), unpacked)
            && header.SignedSize <= (UINT64)unpacked.size()) {
            const UByteArray data = file.left((int)headerSize) + unpacked.left((int)header.SignedSize);
            addSignedData(parts, file, data, (UINT32)end, end, signatureSize);
            // Some streams are padded further, and the signature ends with the file
            if (header.SizeInFlash > end + signatureSize && header.SizeInFlash <= (UINT64)file.size())
                addSignedData(parts, file, data, (UINT32)end, (UINT64)header.SizeInFlash - signatureSize,
                              signatureSize);
        }
        addSignedData(parts, file, file.left((int)end), (UINT32)end, end, signatureSize);
        return parts;
    }
    const UINT64 end = headerSize + header.SignedSize;
    if (end > (UINT64)file.size())
        return parts;
    const UByteArray data = file.left((int)end);
    addSignedData(parts, file, data, (UINT32)end, end, signatureSize);
    // The signature can also be at the end of the file, behind bytes it doesn't cover
    if (header.SizeInFlash > end + signatureSize && header.SizeInFlash <= (UINT64)file.size())
        addSignedData(parts, file, data, (UINT32)end, (UINT64)header.SizeInFlash - signatureSize, signatureSize);
    return parts;
}

// What verifying a file or key found, with the reason when it couldn't be verified
struct PspResult {
    UINT8 result;
    const char* reason;
    PspSignedData part;
};

static PspResult notVerifiedResult(const char* reason)
{
    const PspResult result = { IntegrityResults::NotVerified, reason, PspSignedData() };
    return result;
}

static PspResult verifyPspFile(ParserContext & context, const UByteArray & file,
                               const AMD_PSP_FILE_HEADER & header, const PspKeys & keys)
{
    const PspKeys::const_iterator signers = keys.find(keyIdOf(header.KeyId));
    if (signers == keys.end())
        return notVerifiedResult("its key isn't in the image");
    PspResult result = notVerifiedResult("the end of the file is missing");
    for (size_t i = 0; i < signers->second.size(); i++) {
        const PspKey & key = signers->second[i];
        const std::vector<PspSignedData> parts = signedDataOf(context, file, header, (UINT32)key.modulus.size());
        for (size_t j = 0; j < parts.size(); j++) {
            if (!context.takeHashingBudget((UINT64)parts[j].data.size()))
                return notVerifiedResult("there is too much to hash");
            const bool isValid = isValidSignature(key, parts[j]);
            if (isValid || result.reason != NULL) {
                const PspResult found = { integrityResultOf(isValid), NULL, parts[j] };
                result = found;
            }
            if (isValid)
                return result;
        }
    }
    // The signature of many encrypted files covers their stored bytes. What it covers in the others isn't known
    if (header.Encrypted == AMD_PSP_FILE_ENCRYPTED)
        return notVerifiedResult("the file is encrypted");
    return result;
}

static UString keyIdText(const std::string & id)
{
    return hexBytes(id);
}

static const char* keyUsageName(const UINT32 usage)
{
    switch (usage) {
        case AMD_PSP_KEY_USAGE_AMD:          return "AMD code";
        case AMD_PSP_KEY_USAGE_BIOS:         return "BIOS code";
        case AMD_PSP_KEY_USAGE_AMD_AND_BIOS: return "AMD and BIOS code";
        case AMD_PSP_KEY_USAGE_SECURE_BOOT:  return "platform secure boot";
    }
    return NULL;
}

static void addKeyUsage(ItemInfo & info, const UINT32 usage)
{
    const char* name = keyUsageName(usage);
    if (name != NULL)
        info.named("Key usage", usage, UString(name));
    else
        info.hex("Key usage", usage);
}

static bool isRootKey(const AMD_PSP_KEY_HEADER & header)
{
    return keyIdOf(header.CertifyingKeyId) == keyIdOf(header.KeyId);
}

static void addCertifier(ItemInfo & info, const AMD_PSP_KEY_HEADER & header)
{
    if (isRootKey(header))
        info.text("Certified by", UString("itself, a root key"));
    else
        info.text("Certified by", keyIdText(keyIdOf(header.CertifyingKeyId)));
}

static void addResult(ItemInfo & info, const PspResult & result)
{
    if (result.result == IntegrityResults::NotVerified)
        info.notVerified("Signature", result.reason);
    else
        info.result("Signature", result.result == IntegrityResults::Valid);
}

static void recordResult(ParserContext & context, const UModelIndex & index, const UINT8 mechanism,
                         const PspResult & result)
{
    const ItemProtection protection = { mechanism, hashAlgorithmOf(result.part.signature.size()), result.result,
                                        result.part.covered, result.part.own };
    context.addOwnProtection(index, protection);
}

// A key with the signature of the key that certifies it, which a root key doesn't have
static void verifyPspKey(ParserContext & context, const UModelIndex & index, const AMD_PSP_KEY_HEADER & header,
                         const UINT32 size, const PspKeys & keys)
{
    ItemInfo info;
    info.text("Key ID", keyIdText(keyIdOf(header.KeyId)));
    addKeyUsage(info, header.Usage);
    info.text("Key size", usprintf("%u bits", (UINT32)header.ModulusBits));
    addCertifier(info, header);
    if (isRootKey(header)) {
        context.model->addInfoLine(index, info.lines());
        return;
    }

    const UByteArray data = context.model->body(index);
    PspResult result = notVerifiedResult("its key isn't in the image");
    const PspKeys::const_iterator signers = keys.find(keyIdOf(header.CertifyingKeyId));
    for (size_t i = 0; signers != keys.end() && i < signers->second.size(); i++) {
        std::vector<PspSignedData> parts;
        addSignedData(parts, data, data.left((int)size), size, size, (UINT32)signers->second[i].modulus.size());
        if (parts.empty() || result.result == IntegrityResults::Valid)
            continue;
        const PspResult found = { integrityResultOf(isValidSignature(signers->second[i], parts[0])), NULL,
                                  parts[0] };
        result = found;
    }
    addResult(info, result);
    context.model->addInfoLine(index, info.lines());
    if (result.result == IntegrityResults::NotVerified)
        result.part.covered.size = (UINT32)data.size();
    recordResult(context, index, IntegrityMechanisms::PspKeySignature, result);
    if (result.result == IntegrityResults::Invalid)
        context.msgError(PspMessages::KeySignatureInvalid, UString("Signature of the PSP key is invalid"), index);
}

static void verifySignedPspFile(ParserContext & context, const UModelIndex & index, const UByteArray & data,
                                const AMD_PSP_FILE_HEADER & header, const PspKeys & keys)
{
    ItemInfo info;
    if (header.Signed == 0) {
        info.text("Signature", UString("not set"));
        context.model->addInfoLine(index, info.lines());
        return;
    }
    info.text("Signing key ID", keyIdText(keyIdOf(header.KeyId)));
    PspResult result = verifyPspFile(context, data, header, keys);
    addResult(info, result);
    context.model->addInfoLine(index, info.lines());
    if (result.result == IntegrityResults::NotVerified)
        result.part.covered.size = (UINT32)data.size();
    recordResult(context, index, IntegrityMechanisms::PspSignature, result);
    if (result.result == IntegrityResults::Invalid)
        context.msgError(PspMessages::FileSignatureInvalid, UString("Signature of the PSP file is invalid"),
                         index);
}

// The key, or the keys of a store, once for each that the image has copies of
static void addSecurityInfo(ParserContext & context, const UModelIndex & index, const UByteArray & data,
                            std::set<std::string> & shown)
{
    AMD_PSP_KEY_HEADER header;
    PspKey key;
    ItemInfo info;
    UString text;
    if (readPspKey(data, 0, header, key) != 0) {
        info.text("Key ID", keyIdText(key.id));
        addKeyUsage(info, header.Usage);
        addCertifier(info, header);
        text = info.toString() + UString("RSA public key:") + hexBytes(key.modulus, true) + UString("\n");
    }
    const std::vector<std::pair<AMD_PSP_STORED_KEY_HEADER, PspKey>> stored = storedKeys(data);
    for (size_t i = 0; i < stored.size(); i++) {
        const UString usage =
            usprintf(", %u bits, usage %Xh\n", (UINT32)stored[i].first.KeyBits, (UINT32)stored[i].first.Usage);
        text += UString("Key ") + keyIdText(stored[i].second.id) + usage;
    }
    if (text.isEmpty() || !shown.insert(byteString(data)).second)
        return;
    context.securityInfo += context.model->name(index)
        + usprintf(" found at base %Xh\n", context.model->base(index))
        + text
        + UString("\n");
}

// The BIOS binary, unpacked if it is compressed, and the tables of the directories that lead to it
static const char* readSignedBios(ParserContext & context, const AMD_SIGNED_BIOS & signedBios, UByteArray & data)
{
    const UByteArray & image = context.openedImage;
    if ((UINT64)signedBios.bios + signedBios.biosSize > (UINT64)image.size())
        return "the end of the BIOS is missing";
    data = image.mid((int)signedBios.bios, (int)signedBios.biosSize);
    if (signedBios.biosCompressed) {
        UByteArray unpacked;
        if (decompressBios(data, unpacked) != U_SUCCESS)
            return "the BIOS can't be unpacked";
        data = unpacked;
    }
    for (size_t i = 0; i < signedBios.tables.size(); i++)
        data += context.model->header(signedBios.tables[i]) + context.model->body(signedBios.tables[i]);
    if (!context.takeHashingBudget((UINT64)data.size()))
        return "there is too much to hash";
    return NULL;
}

static void recordSignedBios(ParserContext & context, const UModelIndex & index,
                             const AMD_SIGNED_BIOS & signedBios, const UINT8 result, const size_t signatureSize)
{
    const UINT8 mechanism = IntegrityMechanisms::PspBiosSignature;
    const UINT16 algorithm = hashAlgorithmOf(signatureSize);
    context.integrityGroups++;
    context.addIntegrity(index, mechanism, algorithm, result, context.integrityGroups, signedBios.bios,
                         signedBios.biosSize);
    for (size_t i = 0; i < signedBios.tables.size(); i++)
        context.addIntegrity(index, mechanism, algorithm, result, context.integrityGroups,
                             context.model->base(signedBios.tables[i]),
                             (UINT32)context.model->fullSize(signedBios.tables[i]));
}

// The signature of the BIOS is a file of its own. The level 2 directory, or the only one, names it
static void verifyBiosSignature(ParserContext & context, const AMD_SIGNED_BIOS & signedBios)
{
    // The signature isn't an item when its entry leads into another one
    const UModelIndex index = context.model->findByBase(signedBios.signature);
    AMD_PSP_KEY_HEADER keyHeader;
    PspKey key;
    if (context.model->base(index) != signedBios.signature
        || readPspKey(context.openedImage, signedBios.key, keyHeader, key) == 0)
        return;
    const int size = (int)key.modulus.size();
    const PspSignedData stored = { UByteArray(), context.openedImage.mid((int)signedBios.signature, size),
                                   ItemRange(), ItemRange() };
    ItemInfo info;
    const ByteReader reader(stored.signature);
    if (isFilledWith(reader, 0, (UINT64)size, 0) || isFilledWith(reader, 0, (UINT64)size, ERASED_BYTE)) {
        info.text("Signature", UString("not set"));
        context.model->addInfoLine(index, info.lines());
        return;
    }
    info.text("Signing key ID", keyIdText(key.id));
    PspResult result = notVerifiedResult(NULL);
    result.part = stored;
    result.reason = readSignedBios(context, signedBios, result.part.data);
    if (result.reason == NULL)
        result.result = integrityResultOf(isValidSignature(key, result.part));
    addResult(info, result);
    // Copies of a directory can name the same signature. Each of them is covered, but the result is told once
    const bool isRepeated = context.model->info(index).contains(info.lines());
    if (!isRepeated)
        context.model->addInfoLine(index, info.lines());
    // What can't be unpacked isn't the BIOS, so its bytes have no signature
    if (result.reason != NULL)
        return;
    recordSignedBios(context, index, signedBios, result.result, (size_t)size);
    if (result.result == IntegrityResults::Invalid && !isRepeated)
        context.msgError(PspMessages::BiosSignatureInvalid, UString("Signature of the BIOS is invalid"), index);
}

void verifyPspSignatures(ParserContext & context)
{
    // UEFIFind's default mode only looks for volumes in such an image, and the many files take long to verify
    if (!context.nonPiParsing)
        return;
    const std::vector<AMD_SIGNED_BIOS> & signedBioses = context.imageState.amd.signedBioses;
    for (size_t i = 0; i < signedBioses.size() && i < MAX_VERIFIED_BIOSES; i++)
        verifyBiosSignature(context, signedBioses[i]);

    const std::vector<UModelIndex> files = filesToVerify(context, context.itemsToVerify[ItemLists::PspFiles]);
    if (files.empty())
        return;
    const PspKeys keys = keysOfImage(context, files);
    std::set<std::string> shown;
    for (size_t i = 0; i < files.size(); i++) {
        const UByteArray data = context.model->body(files[i]);
        addSecurityInfo(context, files[i], data, shown);
        AMD_PSP_KEY_HEADER keyHeader;
        PspKey key;
        const UINT32 keySize = readPspKey(data, 0, keyHeader, key);
        if (keySize != 0) {
            verifyPspKey(context, files[i], keyHeader, keySize, keys);
            continue;
        }
        // Some signed files have another signature in their header, so a key the image has must prove it
        AMD_PSP_FILE_HEADER header;
        if (!readPspFileHeader(data, header))
            continue;
        const bool isProven = header.Signed == 1 && keys.count(keyIdOf(header.KeyId)) > 0;
        if (header.Signature == AMD_PSP_FILE_HEADER_SIGNATURE || isProven)
            verifySignedPspFile(context, files[i], data, header, keys);
    }
}
