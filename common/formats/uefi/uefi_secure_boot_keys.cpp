/* uefi_secure_boot_keys.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The parser of Secure Boot's keys, called for raw sections and for variables.
 */

#include "uefi_secure_boot_keys.h"

#include <cstring>
#include <string>
#include <vector>

#include "../../bytereader.h"
#include "../../certificates.h"
#include "../../iteminfo.h"
#include "../../parsercontext.h"
#include "../../records.h"
#include "../../types.h"
#include "../../utility.h"
#include "uefi_pkcs7.h"

struct SignatureKind {
    char type[sizeof(EFI_GUID) + 1];
    const char* name;
};

static const SignatureKind SIGNATURE_KINDS[] = {
    // C1C41626-504C-4092-ACA9-41F936934328
    { "\x26\x16\xC4\xC1\x4C\x50\x92\x40\xAC\xA9\x41\xF9\x36\x93\x43\x28", "SHA-256 hashes" },
    // A5C059A1-94E4-4AA7-87B5-AB155C2BF072
    { "\xA1\x59\xC0\xA5\xE4\x94\xA7\x4A\x87\xB5\xAB\x15\x5C\x2B\xF0\x72", "X.509 certificate" },
    // 826CA512-CF10-4AC9-B187-BE01496631BD
    { "\x12\xA5\x6C\x82\x10\xCF\xC9\x4A\xB1\x87\xBE\x01\x49\x66\x31\xBD", "SHA-1 hashes" },
    // 0B6E5233-A65C-44C9-9407-D9AB83BFC8BD
    { "\x33\x52\x6E\x0B\x5C\xA6\xC9\x44\x94\x07\xD9\xAB\x83\xBF\xC8\xBD", "SHA-224 hashes" },
    // FF3E5307-9FD0-48C9-85F1-8AD56C701E01
    { "\x07\x53\x3E\xFF\xD0\x9F\xC9\x48\x85\xF1\x8A\xD5\x6C\x70\x1E\x01", "SHA-384 hashes" },
    // 093E0FAE-A6C4-4F50-9F1B-D41E2B89C19A
    { "\xAE\x0F\x3E\x09\xC4\xA6\x50\x4F\x9F\x1B\xD4\x1E\x2B\x89\xC1\x9A", "SHA-512 hashes" },
    // 3C5766E8-269C-4E34-AA14-ED776E85B3B6
    { "\xE8\x66\x57\x3C\x9C\x26\x34\x4E\xAA\x14\xED\x77\x6E\x85\xB3\xB6", "RSA-2048 keys" },
    // E2B36190-879B-4A3D-AD8D-F2E7BBA32784
    { "\x90\x61\xB3\xE2\x9B\x87\x3D\x4A\xAD\x8D\xF2\xE7\xBB\xA3\x27\x84",
      "RSA-2048 signatures of SHA-256 hashes" },
    // 67F8444F-8743-48F1-A328-1EAAB8736080
    { "\x4F\x44\xF8\x67\x43\x87\xF1\x48\xA3\x28\x1E\xAA\xB8\x73\x60\x80", "RSA-2048 signatures of SHA-1 hashes" },
    // 3BD2A492-96C0-4079-B420-FCF98EF103ED
    { "\x92\xA4\xD2\x3B\xC0\x96\x79\x40\xB4\x20\xFC\xF9\x8E\xF1\x03\xED", "SHA-256 hashes of certificates" },
    // 7076876E-80C2-4EE6-AAD2-28B349A6865B
    { "\x6E\x87\x76\x70\xC2\x80\xE6\x4E\xAA\xD2\x28\xB3\x49\xA6\x86\x5B", "SHA-384 hashes of certificates" },
    // 446DBF63-2502-4CDA-BCFA-2465D2B0FE9D
    { "\x63\xBF\x6D\x44\x02\x25\xDA\x4C\xBC\xFA\x24\x65\xD2\xB0\xFE\x9D", "SHA-512 hashes of certificates" },
};
static const char* const CERTIFICATE_NAME = "X.509 certificate";

// 8BE4DF61-93CA-11D2-AA0D-00E098032B8C
#define GLOBAL_VARIABLE_GUID "\x61\xDF\xE4\x8B\xCA\x93\xD2\x11\xAA\x0D\x00\xE0\x98\x03\x2B\x8C"
// D719B2CB-3D3A-4596-A3BC-DAD00E67656F
#define SECURITY_DATABASE_GUID "\xCB\xB2\x19\xD7\x3A\x3D\x96\x45\xA3\xBC\xDA\xD0\x0E\x67\x65\x6F"

struct KeyFile {
    char fileGuid[sizeof(EFI_GUID) + 1];
    const char* variable;
    char vendorGuid[sizeof(EFI_GUID) + 1];
};

static const KeyFile KEY_FILES[] = {
    // CC0F8A3F-3DEA-4376-9679-5426BA0A907E
    { "\x3F\x8A\x0F\xCC\xEA\x3D\x76\x43\x96\x79\x54\x26\xBA\x0A\x90\x7E", "PK", GLOBAL_VARIABLE_GUID },
    // 9FE7DE69-0AEA-470A-B50A-139813649189
    { "\x69\xDE\xE7\x9F\xEA\x0A\x0A\x47\xB5\x0A\x13\x98\x13\x64\x91\x89", "KEK", GLOBAL_VARIABLE_GUID },
    // FBF95065-427F-47B3-8077-D13C60710998
    { "\x65\x50\xF9\xFB\x7F\x42\xB3\x47\x80\x77\xD1\x3C\x60\x71\x09\x98", "db", SECURITY_DATABASE_GUID },
    // 9D7A05E9-F740-44C3-858B-75586A8F9C8E
    { "\xE9\x05\x7A\x9D\x40\xF7\xC3\x44\x85\x8B\x75\x58\x6A\x8F\x9C\x8E", "dbx", SECURITY_DATABASE_GUID },
};

// The variables with keys, and those with their default values
static const char* const KEY_VARIABLES[] = { "PK",        "KEK",        "db",         "dbx",
                                             "dbt",       "dbr",        "PKDefault",  "KEKDefault",
                                             "dbDefault", "dbxDefault", "dbtDefault", "dbrDefault" };

// The attributes that a signature covers: kept in flash, for boot services and the operating system, written with
// a time. Some signatures are made to append to the value
#define KEY_VARIABLE_ATTRIBUTES        0x27
#define KEY_VARIABLE_APPEND_ATTRIBUTES 0x67

struct SignatureList {
    EFI_SIGNATURE_LIST header;
    UINT32 offset;
    UINT32 count;
};

// Reads the lists that have to fill the data from the offset on
static bool readSignatureLists(const UByteArray & data, UINT32 offset, std::vector<SignatureList> & lists)
{
    const ByteReader reader(data);
    lists.clear();
    while (offset < (UINT32)data.size()) {
        SignatureList list = { };
        list.offset = offset;
        if (lists.size() == MAX_SIGNATURE_LISTS || !reader.read(offset, list.header))
            return false;
        const UINT64 headerSize = (UINT64)sizeof(list.header) + list.header.SignatureHeaderSize;
        const UINT32 size = list.header.SignatureListSize;
        if (size < headerSize || !reader.fits(offset, size) || list.header.SignatureSize <= sizeof(EFI_GUID))
            return false;
        const UINT32 signaturesSize = size - (UINT32)headerSize;
        if (signaturesSize % list.header.SignatureSize != 0)
            return false;
        list.count = signaturesSize / list.header.SignatureSize;
        lists.push_back(list);
        offset += size;
    }
    return true;
}

static UString signatureKindName(const EFI_GUID & type)
{
    for (size_t i = 0; i < sizeof(SIGNATURE_KINDS) / sizeof(SIGNATURE_KINDS[0]); i++) {
        if (std::memcmp(SIGNATURE_KINDS[i].type, &type, sizeof(type)) == 0)
            return UString(SIGNATURE_KINDS[i].name);
    }
    return UString("Signatures of an unknown type");
}

// 200102030405Z or 20200102030405Z, of which the day is enough. Two digits of a year from 50 on are in the last
// century
static UString derDate(const UByteArray & der, const DerElement & time)
{
    static const size_t YEAR_DIGITS = 4;
    static const size_t MONTH_DIGITS = 2;
    static const size_t DATE_DIGITS = 8;
    const UByteArray value = derValueOf(der, time);
    std::string date(value.constData(), (size_t)value.size());
    if (time.tag == DER_TAG_UTC_TIME) {
        const char* century = "20";
        if (!date.empty() && date[0] >= '5')
            century = "19";
        date.insert(0, century);
    }
    date.resize(DATE_DIGITS, ' ');
    if (date.find_first_not_of("0123456789") != std::string::npos)
        return UString("unknown");
    date.insert(YEAR_DIGITS + MONTH_DIGITS, "-");
    date.insert(YEAR_DIGITS, "-");
    return UString(date.c_str());
}

static UString publicKeyKind(const UByteArray & der, const DerElement & keyInfo)
{
    RsaKey key;
    if (readRsaKey(der, keyInfo, key) != NULL)
        return UString("not an RSA key");
    return usprintf("RSA, %u bits", (UINT32)key.modulus.size() * 8);
}

// The certificate has to start the data. Returns where it ends, or 0
static UINT32 readCertificate(const UByteArray & der, UString & name, ItemInfo & info)
{
    DerElement certificate;
    CertificateFields fields;
    if (!readDerElement(der, 0, (UINT32)der.size(), certificate)
        || certificate.tag != DER_TAG_SEQUENCE
        || !readCertificateFields(der, certificate, fields))
        return 0;
    name = certificateNameOf(der, fields.subject);
    info.text("Name", name);
    info.text("Issuer", certificateNameOf(der, fields.issuer));
    DerChildren validity = derChildrenOf(der, fields.validity);
    DerElement first;
    DerElement last;
    if (readNextDer(validity, first) && readNextDer(validity, last)) {
        info.text("Valid from", derDate(der, first));
        info.text("Valid until", derDate(der, last));
    }
    info.text("Public key", publicKeyKind(der, fields.key));
    return certificate.end;
}

// A list with one certificate, as all known ones are, has the certificate as its body
static void addSignatureList(ParserContext & context, const UByteArray & data, const SignatureList & list,
                             const UINT32 localOffset, const UModelIndex & parent)
{
    UINT32 headerSize = (UINT32)sizeof(list.header) + list.header.SignatureHeaderSize;
    const UINT32 bodySize = list.header.SignatureListSize - headerSize;
    const UString name = signatureKindName(list.header.SignatureType);
    UString text;
    ItemInfo info;
    info.text("Signature type", guidToUString(list.header.SignatureType, false));
    info.number("Signatures", list.count);
    EFI_GUID owner;
    if (list.count == 1 && ByteReader(data).read(list.offset + headerSize, owner))
        info.text("Owner", guidToUString(owner));
    if (list.count == 1 && name == UString(CERTIFICATE_NAME)) {
        headerSize += sizeof(owner);
        (void)readCertificate(data.mid(list.offset + headerSize, bodySize - sizeof(owner)), text, info);
    }
    const UByteArray header = data.mid(list.offset, headerSize);
    const UByteArray body = data.mid(list.offset + headerSize, list.header.SignatureListSize - headerSize);
    context.model->addItem(localOffset + list.offset, Types::SignatureList, 0, name, text, info.lines(), header,
                           body, UByteArray(), parent);
}

static void addSignatureLists(ParserContext & context, const UByteArray & data,
                              const std::vector<SignatureList> & lists, const UINT32 localOffset,
                              const UModelIndex & parent)
{
    for (size_t i = 0; i < lists.size(); i++)
        addSignatureList(context, data, lists[i], localOffset, parent);
}

static const KeyFile* keyFileOf(const UByteArray & fileGuid)
{
    for (size_t i = 0; i < sizeof(KEY_FILES) / sizeof(KEY_FILES[0]); i++) {
        if (fileGuid == UByteArray(KEY_FILES[i].fileGuid, sizeof(EFI_GUID)))
            return &KEY_FILES[i];
    }
    return NULL;
}

bool isSecureBootKeyFile(const UByteArray & fileGuid)
{
    return keyFileOf(fileGuid) != NULL;
}

// What the signature of a new value covers: the name of the variable without a zero at its end, its GUID, its
// attributes, the time and the value
static UByteArray signedVariable(const KeyFile & file, const UINT8 attributes, const UByteArray & time,
                                 const UByteArray & value)
{
    UByteArray data;
    for (const char* letter = file.variable; *letter != '\0'; letter++) {
        data += *letter;
        data += '\0';
    }
    const char attributeBytes[sizeof(UINT32)] = { (char)attributes, 0, 0, 0 };
    data += UByteArray(file.vendorGuid, sizeof(EFI_GUID));
    data += UByteArray(attributeBytes, sizeof(attributeBytes));
    return data + time + value;
}

// Some signatures hold what they cover, and others only its hash. One that holds something else can be right for
// that, but isn't one of the variable
static Pkcs7Signature verifyVariable(ParserContext & context, const UByteArray & signature,
                                     const UByteArray & written, const UByteArray & appended)
{
    const UByteArray content = pkcs7Content(signature);
    if (!content.isEmpty()) {
        Pkcs7Signature result = verifyPkcs7SignatureOfContent(context, signature);
        if (result.notVerified == NULL && content != written && content != appended)
            result.result = IntegrityResults::Invalid;
        return result;
    }
    const Pkcs7Signature result = verifyPkcs7Signature(context, signature, written);
    if (result.result == IntegrityResults::Valid)
        return result;
    return verifyPkcs7Signature(context, signature, appended);
}

static void addVariableSignature(ParserContext & context, ItemInfo & info, const KeyFile & file,
                                 const UByteArray & signature, const UByteArray & time, const UByteArray & value)
{
    if (signature.isEmpty()) {
        info.text("Signature", UString("none"));
        return;
    }
    const Pkcs7Signature result =
        verifyVariable(context, signature, signedVariable(file, KEY_VARIABLE_ATTRIBUTES, time, value),
                       signedVariable(file, KEY_VARIABLE_APPEND_ATTRIBUTES, time, value));
    if (result.notVerified != NULL)
        info.notVerified("Signature", result.notVerified);
    else
        info.result("Signature", result.result == IntegrityResults::Valid);
    addPkcs7Signer(info, result);
}

static bool isPkcs7Certificate(const WIN_CERTIFICATE_UEFI_GUID & certificate)
{
    const UByteArray type(reinterpret_cast<const char*>(&certificate.CertType), sizeof(EFI_GUID));
    return certificate.Header.Revision == WIN_CERT_REVISION_2
        && certificate.Header.CertificateType == WIN_CERT_TYPE_EFI_GUID
        && type == EFI_CERT_TYPE_PKCS7_GUID;
}

USTATUS parseSecureBootKeyFile(ParserContext & context, const UByteArray & fileGuid, const UModelIndex & index)
{
    const KeyFile* const file = keyFileOf(fileGuid);
    const UByteArray data = context.model->body(index);
    EFI_VARIABLE_AUTHENTICATION_2 header;
    if (file == NULL || !ByteReader(data).read(0, header))
        return U_INVALID_PARAMETER;
    const UINT64 headerSize = (UINT64)sizeof(header.TimeStamp) + header.AuthInfo.Header.Length;
    if (!isPkcs7Certificate(header.AuthInfo) || headerSize < sizeof(header) || headerSize > (UINT64)data.size())
        return U_INVALID_PARAMETER;
    std::vector<SignatureList> lists;
    if (!readSignatureLists(data, (UINT32)headerSize, lists))
        return U_INVALID_PARAMETER;

    const UByteArray value = data.mid((int)headerSize);
    ItemInfo info;
    info.text("Variable", UString(file->variable));
    info.text("Time", efiTimeToUString(header.TimeStamp));
    info.number("Signature lists", lists.size());
    addVariableSignature(context, info, *file, data.mid(sizeof(header), (int)(headerSize - sizeof(header))),
                         data.left(sizeof(header.TimeStamp)), value);
    const UModelIndex keysIndex = context.model->addItem(context.model->headerSize(index), Types::SecureBootKeys,
                                                         0, UString("Secure Boot keys"), UString(), info.lines(),
                                                         data.left((int)headerSize), value, UByteArray(), index);
    addSignatureLists(context, data, lists, 0, keysIndex);
    return U_SUCCESS;
}

static bool isKeyVariable(const UString & name)
{
    for (size_t i = 0; i < sizeof(KEY_VARIABLES) / sizeof(KEY_VARIABLES[0]); i++) {
        if (name == UString(KEY_VARIABLES[i]))
            return true;
    }
    return false;
}

void parseSecureBootKeyVariable(ParserContext & context, const UString & name, const UModelIndex & index)
{
    if (!isKeyVariable(name))
        return;
    const UByteArray data = context.model->body(index);
    const UINT32 headerSize = context.model->headerSize(index);
    std::vector<SignatureList> lists;
    if (readSignatureLists(data, 0, lists)) {
        addSignatureLists(context, data, lists, headerSize, index);
        return;
    }
    // Some old stores keep an empty time in front of the lists
    const UByteArray time = data.left(sizeof(EFI_TIME));
    if (time != UByteArray(sizeof(EFI_TIME), '\0')
        || !readSignatureLists(data, sizeof(EFI_TIME), lists)
        || lists.empty())
        return;
    addPadding(context.model, headerSize, time, index);
    addSignatureLists(context, data, lists, headerSize, index);
}

USTATUS parseCertificateBody(ParserContext & context, const UModelIndex & index)
{
    const UByteArray data = context.model->body(index);
    UString name;
    ItemInfo info;
    if (data.isEmpty() || readCertificate(data, name, info) != (UINT32)data.size())
        return U_INVALID_PARAMETER;
    context.model->addItem(context.model->headerSize(index), Types::Certificate, 0, UString(CERTIFICATE_NAME),
                           name, info.lines(), UByteArray(), data, UByteArray(), index);
    return U_SUCCESS;
}
