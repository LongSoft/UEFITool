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
#include "../../crypto/lms.h"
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

// About what checking an LMS signature hashes in its longest chains, whatever the size of the data
#define LMS_CHAINS_SIZE 0x80000

// An RSA key, with the highest byte of the modulus first, or an LMS key of RFC 8554
struct PspKey {
    std::string id;
    std::string modulus;
    std::string lms; // Its public key, or empty
    std::vector<size_t> sources; // The files that hold it, by their numbers
};
typedef std::map<std::string, std::vector<PspKey>> PspKeys; // By their ID

// What a signature covers and where it and the covered bytes lie in the file
struct PspSignedData {
    UByteArray data;
    UByteArray signature;
    ItemRange covered;
    ItemRange own;
    UINT64 unsignedSize; // Of the unpacked data that the signature leaves out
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

static const UINT8* lmsKeyOf(const PspKey & key)
{
    return reinterpret_cast<const UINT8*>(key.lms.data());
}

static UINT32 signatureSizeOf(const PspKey & key)
{
    return key.lms.empty() ? (UINT32)key.modulus.size() : lms_signature_size(lmsKeyOf(key));
}

// How much checking a signature of the key hashes
static UINT64 hashedSize(const PspKey & key, const UByteArray & data)
{
    if (key.lms.empty())
        return (UINT64)data.size();
    return (UINT64)data.size() + LMS_CHAINS_SIZE;
}

// Reads the key for hash-based signatures at an offset of the data. Returns its size without the signature, or 0
static UINT32 readLmsKey(const UByteArray & data, const UINT64 offset, AMD_PSP_KEY_HEADER & header, PspKey & key)
{
    const UINT64 keyOffset = offset + offsetof(AMD_PSP_KEY_HEADER, ExponentBits);
    const ByteReader reader(data);
    if (!reader.read(offset, header)
        || !reader.fits(keyOffset, LMS_PUBLIC_KEY_SIZE)
        || (header.Version != AMD_PSP_KEY_VERSION && header.Version != AMD_PSP_KEY_VERSION_LMS))
        return 0;
    key.id = keyIdOf(header.KeyId);
    key.modulus.clear();
    key.lms = byteString(data.mid((int)keyOffset, LMS_PUBLIC_KEY_SIZE));
    if (signatureSizeOf(key) == 0)
        return 0;
    return (UINT32)offsetof(AMD_PSP_KEY_HEADER, ExponentBits) + LMS_PUBLIC_KEY_SIZE;
}

// Reads the key at an offset of the data. Returns its size without the signature, or 0 when there is no key
static UINT32 readPspKey(const UByteArray & data, const UINT64 offset, AMD_PSP_KEY_HEADER & header, PspKey & key)
{
    const ByteReader reader(data);
    const UINT32 lmsSize = readLmsKey(data, offset, header, key);
    if (lmsSize != 0)
        return lmsSize;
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
    key.lms.clear();
    return size;
}

bool isPspKey(const UByteArray & file)
{
    AMD_PSP_KEY_HEADER header;
    PspKey key;
    return readPspKey(file, 0, header, key) != 0;
}

static void addKey(PspKeys & keys, const PspKey & key, const size_t source)
{
    if (keys.count(key.id) == 0 && keys.size() >= MAX_PSP_KEY_IDS)
        return;
    std::vector<PspKey> & sameId = keys[key.id];
    for (size_t i = 0; i < sameId.size(); i++) {
        if (sameId[i].modulus == key.modulus && sameId[i].lms == key.lms) {
            if (sameId[i].sources.back() != source)
                sameId[i].sources.push_back(source);
            return;
        }
    }
    if (sameId.size() < MAX_PSP_KEYS_PER_ID) {
        sameId.push_back(key);
        sameId.back().sources.assign(1, source);
    }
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

// The root key of newer processors has the root keys for hash-based signatures behind it
static std::vector<std::pair<AMD_PSP_KEY_HEADER, PspKey>> lmsRootKeys(const UByteArray & file)
{
    std::vector<std::pair<AMD_PSP_KEY_HEADER, PspKey>> keys;
    AMD_PSP_KEY_HEADER header;
    PspKey key;
    UINT64 offset = readPspKey(file, 0, header, key);
    if (offset == 0 || !key.lms.empty())
        return keys;
    for (UINT32 size = readLmsKey(file, offset, header, key); size != 0;
         size = readLmsKey(file, offset, header, key)) {
        keys.push_back(std::make_pair(header, key));
        offset += size;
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
    for (size_t i = 0; i < listed.size(); i++) {
        if (!hasPspFiles(context.model, listed[i]))
            files.push_back(listed[i]);
    }
    return files;
}

// Some files, such as the PSP's boot loader, have keys inside of them. They are found by the two sizes in the
// header of a key, which are the same, and whose lowest byte is 0
static void addKeysInside(const UByteArray & data, const UINT32 keyBits, const size_t source, PspKeys & keys)
{
    const LE_UINT32 sizes[] = { keyBits, keyBits };
    const UByteArray wanted(reinterpret_cast<const char*>(sizes) + 1, (int)sizeof(sizes) - 1);
    const int sizesOffset = (int)offsetof(AMD_PSP_KEY_HEADER, ExponentBits) + 1;
    AMD_PSP_KEY_HEADER header;
    PspKey key;
    for (int found = data.indexOf(wanted); found >= 0; found = data.indexOf(wanted, found + 1)) {
        if (found >= sizesOffset && readPspKey(data, (UINT64)(found - sizesOffset), header, key) != 0)
            addKey(keys, key, source);
    }
}

static PspKeys keysOfImage(ParserContext & context, const std::vector<UModelIndex> & files)
{
    PspKeys keys;
    for (size_t i = 0; i < files.size(); i++) {
        const UByteArray data = context.model->body(files[i]);
        const std::vector<std::pair<AMD_PSP_STORED_KEY_HEADER, PspKey>> stored = storedKeys(data);
        for (size_t j = 0; j < stored.size(); j++)
            addKey(keys, stored[j].second, i);
        const std::vector<std::pair<AMD_PSP_KEY_HEADER, PspKey>> roots = lmsRootKeys(data);
        for (size_t j = 0; j < roots.size(); j++)
            addKey(keys, roots[j].second, i);
        if (!context.takeHashingBudget((UINT64)data.size())) {
            context.imageState.amd.keysNotSearched = true;
            continue;
        }
        addKeysInside(data, RSA_2048_BITS, i, keys);
        addKeysInside(data, RSA_4096_BITS, i, keys);
    }
    return keys;
}

// The hash of the signatures of a size. LMS signatures have other sizes than RSA ones, and use SHA-256
static UINT16 hashAlgorithmOf(const size_t signatureSize)
{
    if (signatureSize == RSA_4096_BITS / 8)
        return TCG_HASH_ALGORITHM_ID_SHA384;
    return TCG_HASH_ALGORITHM_ID_SHA256;
}

static bool isValidInOrder(const PspKey & key, const std::string & signature, const UByteArray & data)
{
    const UINT8* bytes = reinterpret_cast<const UINT8*>(signature.data());
    const UINT8* message = reinterpret_cast<const UINT8*>(data.constData());
    const UINT32 size = (UINT32)signature.size();
    if (!key.lms.empty())
        return lms_check_signature(lmsKeyOf(key), bytes, size, message, (UINT32)data.size())
            == HSS_SIGNATURE_VALID;
    const UINT8* modulus = reinterpret_cast<const UINT8*>(key.modulus.data());
    return rsa_check_signature(modulus, (UINT32)key.modulus.size(), RSA_EXPONENT, bytes, size,
                               TCG_SIGNATURE_SCHEME_ID_RSAPSS, hashAlgorithmOf(size), message, (UINT32)data.size())
        == RSA_SIGNATURE_VALID;
}

// Files have the highest byte of the signature first, while keys and the files of older processors have the lowest
// one there. LMS signatures of keys are as the RFC writes them, and those of the BIOS reversed. The wrong order
// can't fit by chance
static bool isValidSignature(const PspKey & key, const PspSignedData & part)
{
    const std::string stored = byteString(part.signature);
    return isValidInOrder(key, stored, part.data) || isValidInOrder(key, reversed(stored), part.data);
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
                                 { (UINT32)signatureOffset, signatureSize },
                                 0 };
    parts.push_back(part);
}

// What verifying a file or key found, with the reason when it couldn't be verified
struct PspResult {
    UINT8 result;
    const char* reason; // Why a signature isn't verified. Without a signature there is none
    PspSignedData part;
    bool isDamaged;    // The data can't be unpacked
    const PspKey* key; // That a valid signature was made with
};

static PspResult notVerifiedResult(const char* reason, const bool isDamaged = false)
{
    const PspResult result = { IntegrityResults::NotVerified, reason, PspSignedData(), isDamaged, NULL };
    return result;
}

// A key can be in a file that wasn't searched for keys
static PspResult missingKeyResult(const ParserContext & context)
{
    if (context.imageState.amd.keysNotSearched)
        return notVerifiedResult("there is too much to hash");
    return notVerifiedResult("its key isn't in the image");
}

static bool unpackPspData(ParserContext & context, const UByteArray & compressed, UByteArray & data,
                          PspResult & failure)
{
    const USTATUS result = zlibDecompress(compressed, data);
    if (!context.takeHashingBudget((UINT64)data.size())) {
        failure = notVerifiedResult("there is too much to hash");
        return false;
    }
    if (result != U_SUCCESS)
        failure = notVerifiedResult("the file can't be unpacked", true);
    return result == U_SUCCESS;
}

// What the signature of a file can cover, or why that isn't known. Files of some older processors were compressed
// after they were signed, so the signature covers the unpacked data, or is in it. Others were compressed before
static std::vector<PspSignedData> signedDataOf(ParserContext & context, const UByteArray & file,
                                               const AMD_PSP_FILE_HEADER & header, const UINT32 signatureSize,
                                               PspResult & failure)
{
    failure = notVerifiedResult("the end of the file is missing");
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
            || !unpackPspData(context, file.mid((int)headerSize, (int)header.SignedSize), unpacked, failure)
            || !readPspFileHeader(unpacked, inner))
            return parts;
        const UINT64 innerEnd = headerSize + inner.SignedSize;
        addSignedData(parts, unpacked, unpacked.left((int)std::min(innerEnd, (UINT64)unpacked.size())),
                      (UINT32)end, innerEnd, signatureSize);
        if (!parts.empty()) {
            parts.back().own = ItemRange(); // In the compressed data, which is covered
            parts.back().unsignedSize = (UINT64)unpacked.size() - innerEnd - signatureSize;
        }
        return parts;
    }
    const bool isSignedUnpacked =
        isCompressed && header.SignedSize != header.CompressedSize && header.SignedSize != paddedSize;
    if (isSignedUnpacked) {
        const UINT64 end = headerSize + paddedSize;
        if (end > (UINT64)file.size())
            return parts;
        const UByteArray stream = file.mid((int)headerSize, (int)header.CompressedSize);
        const bool isUnpacked = unpackPspData(context, stream, unpacked, failure);
        if (!isUnpacked && !failure.isDamaged)
            return parts;
        if (isUnpacked && header.SignedSize <= (UINT64)unpacked.size()) {
            const UByteArray data = file.left((int)headerSize) + unpacked.left((int)header.SignedSize);
            addSignedData(parts, file, data, (UINT32)end, end, signatureSize);
            // Some streams are padded further, and the signature ends with the file
            if (header.SizeInFlash > end + signatureSize && header.SizeInFlash <= (UINT64)file.size())
                addSignedData(parts, file, data, (UINT32)end, (UINT64)header.SizeInFlash - signatureSize,
                              signatureSize);
            for (size_t i = 0; i < parts.size(); i++)
                parts[i].unsignedSize = (UINT64)unpacked.size() - header.SignedSize;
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

static PspResult verifyPspFile(ParserContext & context, const UByteArray & file,
                               const AMD_PSP_FILE_HEADER & header, const PspKeys & keys)
{
    const PspKeys::const_iterator signers = keys.find(keyIdOf(header.KeyId));
    if (signers == keys.end())
        return missingKeyResult(context);
    PspResult result = notVerifiedResult(NULL);
    for (size_t i = 0; i < signers->second.size(); i++) {
        const PspKey & key = signers->second[i];
        PspResult failure;
        const std::vector<PspSignedData> parts =
            signedDataOf(context, file, header, signatureSizeOf(key), failure);
        // A signature of the unpacked data can't be checked in a damaged file, so another that fails says nothing
        const bool isKnown = !parts.empty() && !failure.isDamaged;
        if (!isKnown && result.result == IntegrityResults::NotVerified)
            result = failure;
        for (size_t j = 0; j < parts.size(); j++) {
            if (!context.takeHashingBudget(hashedSize(key, parts[j].data)))
                return notVerifiedResult("there is too much to hash");
            const bool isValid = isValidSignature(key, parts[j]);
            if (isValid || (isKnown && result.result == IntegrityResults::NotVerified)) {
                const PspResult found = { integrityResultOf(isValid), NULL, parts[j], false, &key };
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

static UString lmsKeyType(const PspKey & key)
{
    return usprintf("LMS with SHA-256, height %u", lms_tree_height(lmsKeyOf(key)));
}

static bool hasNoCertifier(const AMD_PSP_KEY_HEADER & header)
{
    return keyIdOf(header.CertifyingKeyId) == std::string(PSP_KEY_ID_SIZE, '\0');
}

static bool isRootKey(const AMD_PSP_KEY_HEADER & header)
{
    return hasNoCertifier(header) || keyIdOf(header.CertifyingKeyId) == keyIdOf(header.KeyId);
}

static void addCertifier(ItemInfo & info, const AMD_PSP_KEY_HEADER & header)
{
    if (hasNoCertifier(header))
        info.text("Certified by", UString("none, a root key"));
    else if (isRootKey(header))
        info.text("Certified by", UString("itself, a root key"));
    else
        info.text("Certified by", keyIdText(keyIdOf(header.CertifyingKeyId)));
}

static void addResult(ItemInfo & info, const PspResult & result)
{
    const bool isValid = result.result == IntegrityResults::Valid;
    if (result.result == IntegrityResults::NotVerified)
        info.notVerified("Signature", result.reason);
    else
        info.result("Signature", isValid);
    const UINT32 unsignedSize = (UINT32)result.part.unsignedSize;
    if (isValid && unsignedSize != 0)
        info.text("Not signed", usprintf("the last %Xh (%u) unpacked bytes", unsignedSize, unsignedSize));
}

// A signature that wasn't verified has the size that the file states or has room for
static void recordResult(ParserContext & context, const UModelIndex & index, const UINT8 mechanism,
                         const PspResult & result, const size_t statedSize)
{
    size_t signatureSize = result.part.signature.size();
    if (signatureSize == 0)
        signatureSize = statedSize;
    const ItemProtection protection = { mechanism, hashAlgorithmOf(signatureSize), result.result,
                                        result.part.covered, result.part.own };
    context.addOwnProtection(index, protection);
}

// A key with the signature of the key that certifies it, which a root key doesn't have
static PspResult verifyPspKey(ParserContext & context, const UModelIndex & index, const PspKeys & keys)
{
    const UByteArray data = context.model->body(index);
    AMD_PSP_KEY_HEADER header;
    PspKey key;
    const UINT32 size = readPspKey(data, 0, header, key);
    ItemInfo info;
    info.text("Key ID", keyIdText(keyIdOf(header.KeyId)));
    addKeyUsage(info, header.Usage);
    if (key.lms.empty())
        info.text("Key size", usprintf("%u bits", (UINT32)header.ModulusBits));
    else
        info.text("Key type", lmsKeyType(key));
    addCertifier(info, header);
    PspResult result = missingKeyResult(context);
    if (isRootKey(header)) {
        result = notVerifiedResult("the hash of the key is in the processor");
        addResult(info, result);
        context.model->addInfoLine(index, info.lines());
        result.part.covered.size = (UINT32)data.size();
        recordResult(context, index, IntegrityMechanisms::PspKeySignature, result, header.ModulusBits / 8);
        // Nothing in the image says more about it, so what it signs is as good as it gets
        result.result = IntegrityResults::Valid;
        return result;
    }

    const PspKeys::const_iterator signers = keys.find(keyIdOf(header.CertifyingKeyId));
    for (size_t i = 0; signers != keys.end() && i < signers->second.size(); i++) {
        std::vector<PspSignedData> parts;
        addSignedData(parts, data, data.left((int)size), size, size, signatureSizeOf(signers->second[i]));
        if (parts.empty() || result.result == IntegrityResults::Valid)
            continue;
        if (!context.takeHashingBudget(hashedSize(signers->second[i], parts[0].data))) {
            result = notVerifiedResult("there is too much to hash");
            break;
        }
        const PspKey & signer = signers->second[i];
        const PspResult found = { integrityResultOf(isValidSignature(signer, parts[0])), NULL, parts[0], false,
                                  &signer };
        result = found;
    }
    addResult(info, result);
    context.model->addInfoLine(index, info.lines());
    if (result.result == IntegrityResults::NotVerified)
        result.part.covered.size = (UINT32)data.size();
    recordResult(context, index, IntegrityMechanisms::PspKeySignature, result, (size_t)data.size() - size);
    if (result.result == IntegrityResults::Invalid)
        context.msgError(PspMessages::KeySignatureInvalid, UString("Signature of the PSP key is invalid"), index);
    return result;
}

static PspResult verifySignedPspFile(ParserContext & context, const UModelIndex & index, const UByteArray & data,
                                     const AMD_PSP_FILE_HEADER & header, const PspKeys & keys)
{
    ItemInfo info;
    if (header.Signed == 0) {
        info.text("Signature", UString("not set"));
        context.model->addInfoLine(index, info.lines());
        return notVerifiedResult(NULL);
    }
    info.text("Signing key ID", keyIdText(keyIdOf(header.KeyId)));
    PspResult result = verifyPspFile(context, data, header, keys);
    addResult(info, result);
    context.model->addInfoLine(index, info.lines());
    if (result.result == IntegrityResults::NotVerified)
        result.part.covered.size = (UINT32)data.size();
    size_t statedSize = AMD_PSP_SIGNATURE_SIZE_RSA2048;
    if (header.SignatureType == AMD_PSP_SIGNATURE_TYPE_RSA4096)
        statedSize = AMD_PSP_SIGNATURE_SIZE_RSA4096;
    recordResult(context, index, IntegrityMechanisms::PspSignature, result, statedSize);
    if (result.isDamaged)
        context.msgError(PspMessages::SignedFileUnpackFailed, UString("Signed PSP file can't be unpacked"), index);
    if (result.result == IntegrityResults::Invalid)
        context.msgError(PspMessages::FileSignatureInvalid, UString("Signature of the PSP file is invalid"),
                         index);
    return result;
}

// A valid signature is worth as much as its key, and any file can hold one. A key in a signed file is as good as a
// root key, even if the image lacks the key of that signature: the processor verifies both, the image can't tell
static void addKeySource(ParserContext & context, const UModelIndex & index, const PspKey & key,
                         const std::vector<PspResult> & results)
{
    bool isInvalid = true;
    for (size_t i = 0; i < key.sources.size(); i++) {
        const PspResult & source = results[key.sources[i]];
        const bool isUnsigned = source.result == IntegrityResults::NotVerified && source.reason == NULL;
        if (source.result != IntegrityResults::Invalid && !isUnsigned)
            return;
        isInvalid = isInvalid && !isUnsigned;
    }
    ItemInfo info;
    const char* const source = isInvalid ? "an item whose signature is invalid" : "an item without a signature";
    info.text("Source of its key", UString(source));
    context.model->addInfoLine(index, info.lines());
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
        text = info.toString();
        if (key.lms.empty())
            text += UString("RSA public key:") + hexBytes(key.modulus, true) + UString("\n");
        else
            text += UString("LMS public key:") + hexBytes(key.lms, true) + UString("\n");
    }
    const std::vector<std::pair<AMD_PSP_KEY_HEADER, PspKey>> roots = lmsRootKeys(data);
    for (size_t i = 0; i < roots.size(); i++)
        text += UString("Key ")
            + keyIdText(roots[i].second.id)
            + UString(", ")
            + lmsKeyType(roots[i].second)
            + usprintf(", usage %Xh\n", (UINT32)roots[i].first.Usage);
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
    const int size = (int)signatureSizeOf(key);
    const PspSignedData stored = { UByteArray(), context.openedImage.mid((int)signedBios.signature, size),
                                   ItemRange(), ItemRange(), 0 };
    ItemInfo info;
    const ByteReader reader(stored.signature);
    if (isFilledWith(reader, 0, (UINT32)size, 0) || isFilledWith(reader, 0, (UINT32)size, ERASED_BYTE)) {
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

// A signature that several directories name can have its result already
static void leaveBiosUnverified(ParserContext & context, const AMD_SIGNED_BIOS & signedBios)
{
    const UModelIndex index = context.model->findByBase(signedBios.signature);
    const bool isShown = context.model->info(index).contains(UString("Signature: "));
    if (context.model->base(index) == signedBios.signature && !isShown)
        context.leaveUnverified(std::vector<UModelIndex>(1, index), 0, "Signature", "signed BIOS binaries",
                                IntegrityMechanisms::PspBiosSignature);
}

void verifyPspSignatures(ParserContext & context)
{
    const std::vector<AMD_SIGNED_BIOS> & signedBioses = context.imageState.amd.signedBioses;
    for (size_t i = 0; i < signedBioses.size() && i < MAX_VERIFIED_BIOSES; i++)
        verifyBiosSignature(context, signedBioses[i]);
    for (size_t i = MAX_VERIFIED_BIOSES; i < signedBioses.size(); i++)
        leaveBiosUnverified(context, signedBioses[i]);

    std::vector<UModelIndex> files = filesToVerify(context, context.itemsToVerify[ItemLists::PspFiles]);
    if (files.empty())
        return;
    context.leaveUnverified(files, MAX_VERIFIED_PSP_FILES, "Signature", "PSP files");
    if (files.size() > MAX_VERIFIED_PSP_FILES)
        files.resize(MAX_VERIFIED_PSP_FILES);
    const PspKeys keys = keysOfImage(context, files);
    std::set<std::string> shown;
    std::vector<PspResult> results(files.size(), notVerifiedResult(NULL));
    for (size_t i = 0; i < files.size(); i++) {
        const UByteArray data = context.model->body(files[i]);
        addSecurityInfo(context, files[i], data, shown);
        AMD_PSP_KEY_HEADER keyHeader;
        PspKey key;
        if (readPspKey(data, 0, keyHeader, key) != 0) {
            results[i] = verifyPspKey(context, files[i], keys);
            continue;
        }
        // Some signed files have another signature in their header, so a key the image has must prove it
        AMD_PSP_FILE_HEADER header;
        if (!readPspFileHeader(data, header))
            continue;
        const bool isProven = header.Signed == 1 && keys.count(keyIdOf(header.KeyId)) > 0;
        if (header.Signature == AMD_PSP_FILE_HEADER_SIGNATURE || isProven)
            results[i] = verifySignedPspFile(context, files[i], data, header, keys);
    }
    for (size_t i = 0; i < files.size(); i++) {
        if (results[i].result == IntegrityResults::Valid && results[i].key != NULL)
            addKeySource(context, files[i], *results[i].key, results);
    }
}
