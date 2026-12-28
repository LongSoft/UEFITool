/* microsoft_slic.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of the keys and markers of the software licensing table.
 */

#include "microsoft_slic.h"

#include <algorithm>
#include <cstddef>
#include <cstring>

#include "../../bytereader.h"
#include "../../crypto/rsa.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "../formats.h"

UINT32 slicPubkeySize(RawAreaSearch & search, const UINT32 offset)
{
    SLIC_PUBKEY key;
    if (!search.reader.read(offset, key)
        || key.Type != SLIC_PUBKEY_TYPE
        || key.Size != sizeof(key)
        || key.Magic != SLIC_PUBKEY_MAGIC)
        return 0;
    return sizeof(key);
}

UINT32 slicMarkerSize(RawAreaSearch & search, const UINT32 offset)
{
    SLIC_MARKER marker;
    if (!search.reader.read(offset, marker) || marker.Type != SLIC_MARKER_TYPE || marker.Size != sizeof(marker))
        return 0;
    if (marker.WindowsFlag != SLIC_MARKER_WINDOWS_FLAG
        || !isFilledWith(search.reader, (UINT64)offset + offsetof(SLIC_MARKER, Reserved), sizeof(marker.Reserved),
                         0))
        return 0;
    return sizeof(marker);
}

static USTATUS addSlicItem(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                           const UModelIndex & parent, const UINT8 subtype, const ItemInfo & info)
{
    const char* name = subtype == Subtypes::PubkeySlicData ? "SLIC pubkey" : "SLIC marker";
    const UINT8 list = subtype == Subtypes::PubkeySlicData ? ItemLists::SlicPubkeys : ItemLists::SlicMarkers;
    const UModelIndex index =
        context.model->addItem(localOffset, Types::SlicData, subtype, UString(name), UString(), info.lines(), data,
                               UByteArray(), UByteArray(), parent);
    context.verifyLater(list, index);
    return U_SUCCESS;
}

// The product of two odd primes is odd, and the modulus has its lowest byte first. Firmware whose vendor didn't
// set a key has other data there
static bool isKeySet(const SLIC_PUBKEY & key)
{
    return (key.Modulus[0] & 1) != 0;
}

USTATUS parseSlicPubkey(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    SLIC_PUBKEY key;
    if (!ByteReader(data).read(0, key))
        return U_INVALID_STORE;

    ItemInfo info;
    info.hex("Type", key.Type);
    info.hex("Key type", key.KeyType, 2);
    info.hex("Version", key.Version, 2);
    info.hex("Algorithm", key.Algorithm, 8);
    info.text("Magic", UString("RSA1"));
    info.hex("Bit length", key.BitLength, 8);
    info.hex("Exponent", key.Exponent, 8);
    if (!isKeySet(key))
        info.text("Modulus", UString("not set"));
    return addSlicItem(context, data, localOffset, parent, Subtypes::PubkeySlicData, info);
}

USTATUS parseSlicMarker(ParserContext & context, const UByteArray & data, const UINT32 localOffset,
                        const UModelIndex & parent)
{
    SLIC_MARKER marker;
    if (!ByteReader(data).read(0, marker))
        return U_INVALID_STORE;

    ItemInfo info;
    info.hex("Type", marker.Type);
    info.hex("Version", marker.Version, 8);
    info.text("OEM ID", uFromLatin1(marker.OemId, sizeof(marker.OemId)));
    info.text("OEM table ID", uFromLatin1(marker.OemTableId, sizeof(marker.OemTableId)));
    info.text("Windows flag", UString("WINDOWS "));
    info.hex("SLIC version", marker.SlicVersion, 8);
    return addSlicItem(context, data, localOffset, parent, Subtypes::MarkerSlicData, info);
}

// The marker holds an RSASSA-PKCS1-v1_5 signature with SHA-256 of its fields from the version to the end of
// the zeros. The key keeps its modulus least significant byte first, as Windows stores keys, while the signature
// is used as it is
static rsa_signature_check slicSignatureCheck(const UByteArray & keyBytes, const UByteArray & markerBytes)
{
    SLIC_PUBKEY key;
    SLIC_MARKER marker;
    if (!ByteReader(keyBytes).read(0, key) || !ByteReader(markerBytes).read(0, marker))
        return RSA_SIGNATURE_NOT_SUPPORTED;
    UINT8 modulus[sizeof(key.Modulus)];
    std::reverse_copy(key.Modulus, key.Modulus + sizeof(key.Modulus), modulus);
    const UINT32 signedOffset = offsetof(SLIC_MARKER, Version);
    const UByteArray signedData = markerBytes.mid(signedOffset, offsetof(SLIC_MARKER, Signature) - signedOffset);
    return rsa_check_signature(modulus, sizeof(modulus), key.Exponent, marker.Signature, sizeof(marker.Signature),
                               TCG_SIGNATURE_SCHEME_ID_RSASSA, TCG_HASH_ALGORITHM_ID_SHA256,
                               reinterpret_cast<const UINT8*>(signedData.constData()), (UINT32)signedData.size());
}

// The signature leaves out the type and the size of the marker
static void recordSlicSignature(ParserContext & context, const UModelIndex & marker, const UINT8 result)
{
    const UINT32 signedOffset = offsetof(SLIC_MARKER, Version);
    const UINT32 signatureOffset = offsetof(SLIC_MARKER, Signature);
    const ItemProtection protection = { IntegrityMechanisms::SlicSignature,
                                        TCG_HASH_ALGORITHM_ID_SHA256,
                                        result,
                                        { signedOffset, signatureOffset - signedOffset },
                                        { signatureOffset, (UINT32)sizeof(SLIC_MARKER) - signatureOffset } };
    context.addOwnProtection(marker, protection);
}

// A signature is a number with its highest byte first, and never that small
static const int ZEROS_OF_UNSET_SIGNATURE = 16;

// Finds the keys of the image that are set, and tells whether the marker's signature is. Where they aren't, both
// have the same data, or the signature has bytes of one value or begins with zeros
static bool findSlicKeys(ParserContext & context, const UByteArray & signature, std::vector<UModelIndex> & keys)
{
    const std::vector<UModelIndex> & all = context.itemsToVerify[ItemLists::SlicPubkeys];
    bool isSignatureSet = !isUniformByte(signature, (UINT8)signature.at(0))
        && !isUniformByte(signature.left(ZEROS_OF_UNSET_SIGNATURE), 0);
    for (size_t i = 0; i < all.size() && i < MAX_VERIFIED_ITEMS; i++) {
        const UByteArray keyBytes = context.model->header(all[i]);
        const ByteReader reader(keyBytes);
        SLIC_PUBKEY key;
        if (!reader.read(0, key))
            continue;
        if (isKeySet(key))
            keys.push_back(all[i]);
        else if (memcmp(key.Modulus, signature.constData(), sizeof(key.Modulus)) == 0)
            isSignatureSet = false;
    }
    return isSignatureSet;
}

// Where a key is. In packed data it has no address, but the file that holds it has a name
static UString slicKeyPlace(const TreeModel* model, const UModelIndex & key)
{
    FILE_RECORD fileRecord = { };
    if (model->compressed(key) && model->record(model->findParentOfType(key, Types::File), fileRecord))
        return UString("in file ") + guidToUString(fileRecord.guid, false);
    return usprintf("SLIC pubkey at base %Xh", model->base(key));
}

// A marker is valid when one of the image's keys verifies it. Real images hold one key, or a few
static void verifySlicMarker(ParserContext & context, const UModelIndex & marker)
{
    const TreeModel* model = context.model;
    ItemInfo info;
    std::vector<UModelIndex> keys;
    if (!findSlicKeys(context, model->header(marker).mid(offsetof(SLIC_MARKER, Signature)), keys)) {
        info.text("Signature", UString("not set"));
        context.model->addInfoLine(marker, info.toString());
        return;
    }
    bool supported = false;
    for (size_t i = 0; i < keys.size(); i++) {
        const rsa_signature_check check = slicSignatureCheck(model->header(keys[i]), model->header(marker));
        if (check == RSA_SIGNATURE_VALID) {
            info.result("Signature", true);
            info.text("Signing key", slicKeyPlace(model, keys[i]));
            context.model->addInfoLine(marker, info.toString());
            recordSlicSignature(context, marker, IntegrityResults::Valid);
            return;
        }
        if (check == RSA_SIGNATURE_INVALID)
            supported = true;
    }

    if (keys.empty())
        info.notVerified("Signature", "the image doesn't hold the key");
    else if (!supported)
        info.notVerified("Signature", "the key isn't supported");
    else
        info.result("Signature", false);
    context.model->addInfoLine(marker, info.toString());
    UINT8 result = IntegrityResults::NotVerified;
    if (supported)
        result = IntegrityResults::Invalid;
    recordSlicSignature(context, marker, result);
    // A marker in packed data has no place in the image, and only the message tells that a change broke it
    if (result == IntegrityResults::Invalid)
        context.msgError(SlicMessages::MarkerSignatureInvalid, UString("Signature of the SLIC marker is invalid"),
                         marker);
}

void verifySlicMarkers(ParserContext & context)
{
    const std::vector<UModelIndex> & markers = context.itemsToVerify[ItemLists::SlicMarkers];
    for (size_t i = 0; i < markers.size() && i < MAX_VERIFIED_ITEMS; i++)
        verifySlicMarker(context, markers[i]);
    context.leaveUnverified(markers, MAX_VERIFIED_ITEMS, "Signature", "SLIC markers",
                            IntegrityMechanisms::SlicSignature, TCG_HASH_ALGORITHM_ID_SHA256);
}
