/* qualcomm_images.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 ELF files with the segments of Qualcomm's boot images, for the tests.
 */

#include "qualcomm_images.h"

#include <algorithm>

#include "../../common/formats/qualcomm/qualcomm_hash_segment.h"
#include "../../common/formats/qualcomm/qualcomm_image.h"
#include "../../common/utility.h"
#include "certificate_chains.h"
#include "image_helpers.h"
#include "parsed_image.h"

static const size_t SEGMENT_STEP = 0x10;
static const UINT32 LOADED_SEGMENT = 1;
static const UINT64 ENTRY_POINT = 0x80001000;

size_t TestElfFile::count() const
{
    return hasHeadersSegment ? segments.size() + 1 : segments.size();
}

size_t TestElfFile::headersSize() const
{
    if (is64)
        return sizeof(ELF64_HEADER) + count() * sizeof(ELF64_SEGMENT);
    return sizeof(ELF32_HEADER) + count() * sizeof(ELF32_SEGMENT);
}

std::vector<size_t> TestElfFile::places() const
{
    std::vector<size_t> result;
    size_t free = headersSize();
    for (size_t i = 0; i < segments.size(); i++) {
        const TestSegment & segment = segments[i];
        size_t place = (free + SEGMENT_STEP - 1) / SEGMENT_STEP * SEGMENT_STEP;
        if (segment.place != ELF_AT_NEXT_PLACE)
            place = (size_t)segment.place;
        result.push_back(place);
        if (!segment.data.empty())
            free = std::max(free, place + segment.data.size());
    }
    return result;
}

static std::string elfHeader(const bool is64, const size_t count)
{
    const size_t size = is64 ? sizeof(ELF64_HEADER) : sizeof(ELF32_HEADER);
    std::string header(size, '\0');
    put(header, offsetof(ELF_IDENTIFIER, Signature), ELF_SIGNATURE, 4);
    const UINT8 elfClass = is64 ? ELF_CLASS_64 : ELF_CLASS_32;
    header[offsetof(ELF_IDENTIFIER, Class)] = (char)elfClass;
    header[offsetof(ELF_IDENTIFIER, Encoding)] = ELF_LITTLE_ENDIAN;
    header[offsetof(ELF_IDENTIFIER, Version)] = ELF_VERSION;
    if (is64) {
        put(header, offsetof(ELF64_HEADER, Machine), ELF_MACHINE_AARCH64, 2);
        put(header, offsetof(ELF64_HEADER, EntryPoint), ENTRY_POINT, 8);
        put(header, offsetof(ELF64_HEADER, SegmentsOffset), sizeof(ELF64_HEADER), 8);
        put(header, offsetof(ELF64_HEADER, SegmentSize), sizeof(ELF64_SEGMENT), 2);
        put(header, offsetof(ELF64_HEADER, SegmentCount), count, 2);
        return header;
    }
    put(header, offsetof(ELF32_HEADER, Machine), ELF_MACHINE_ARM, 2);
    put(header, offsetof(ELF32_HEADER, EntryPoint), ENTRY_POINT, 4);
    put(header, offsetof(ELF32_HEADER, SegmentsOffset), sizeof(ELF32_HEADER), 4);
    put(header, offsetof(ELF32_HEADER, SegmentSize), sizeof(ELF32_SEGMENT), 2);
    put(header, offsetof(ELF32_HEADER, SegmentCount), count, 2);
    return header;
}

static std::string segmentEntry(const bool is64, const TestSegment & segment, const UINT64 place)
{
    const UINT64 size = segment.data.size();
    const UINT64 memorySize = std::max(size, segment.memorySize);
    const UINT32 flags = segment.kind << QUALCOMM_SEGMENT_KIND_SHIFT;
    const size_t entrySize = is64 ? sizeof(ELF64_SEGMENT) : sizeof(ELF32_SEGMENT);
    std::string entry(entrySize, '\0');
    if (is64) {
        put(entry, offsetof(ELF64_SEGMENT, Type), LOADED_SEGMENT, 4);
        put(entry, offsetof(ELF64_SEGMENT, Flags), flags, 4);
        put(entry, offsetof(ELF64_SEGMENT, Offset), place, 8);
        put(entry, offsetof(ELF64_SEGMENT, PhysicalAddress), segment.address, 8);
        put(entry, offsetof(ELF64_SEGMENT, FileSize), size, 8);
        put(entry, offsetof(ELF64_SEGMENT, MemorySize), memorySize, 8);
        return entry;
    }
    put(entry, offsetof(ELF32_SEGMENT, Type), LOADED_SEGMENT, 4);
    put(entry, offsetof(ELF32_SEGMENT, Flags), flags, 4);
    put(entry, offsetof(ELF32_SEGMENT, Offset), place, 4);
    put(entry, offsetof(ELF32_SEGMENT, PhysicalAddress), segment.address, 4);
    put(entry, offsetof(ELF32_SEGMENT, FileSize), size, 4);
    put(entry, offsetof(ELF32_SEGMENT, MemorySize), memorySize, 4);
    return entry;
}

std::string TestElfFile::make() const
{
    const std::vector<size_t> offsets = places();
    std::string file = elfHeader(is64, count());
    if (hasHeadersSegment) {
        const TestSegment headers(QualcommSegments::Headers, std::string(headersSize(), '\0'));
        file += segmentEntry(is64, headers, 0);
    }
    for (size_t i = 0; i < segments.size(); i++)
        file += segmentEntry(is64, segments[i], offsets[i]);
    for (size_t i = 0; i < segments.size(); i++) {
        const std::string & data = segments[i].data;
        if (data.empty())
            continue;
        if (file.size() < offsets[i] + data.size())
            file.resize(offsets[i] + data.size(), '\0');
        file.replace(offsets[i], data.size(), data);
    }
    return file;
}

TestElfFile elfFileWith(const std::string & data, const UINT64 address, const bool large)
{
    static const size_t hashSegmentSize = 0x80;
    TestElfFile file(large);
    file.add(TestSegment(QualcommSegments::Hashes, std::string(hashSegmentSize, '\0')));
    file.add(TestSegment(QualcommSegments::Data, data, address));
    return file;
}

static void putField(std::string & header, const size_t offset, const size_t value)
{
    put(header, offset, value, sizeof(UINT32));
}

static std::string oldHashHeader(const TestHashSegment & segment)
{
    const bool hasMetadata = segment.version == QUALCOMM_HASH_VERSION_6;
    const size_t size = hasMetadata ? sizeof(QUALCOMM_HASH_HEADER_6) : sizeof(QUALCOMM_HASH_HEADER_5);
    std::string header(size, '\0');
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, QualcommSignatureSize), segment.qualcommSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, QualcommCertificatesSize),
             segment.qualcommCertificates.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, TableSize), segment.table.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, SignatureSize), segment.vendorSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, CertificatesSize), segment.vendorCertificates.size());
    if (hasMetadata) {
        putField(header, offsetof(QUALCOMM_HASH_HEADER_6, QualcommMetadataSize), segment.qualcommMetadata.size());
        putField(header, offsetof(QUALCOMM_HASH_HEADER_6, MetadataSize), segment.vendorMetadata.size());
    }
    return header;
}

static std::string newHashHeader(const TestHashSegment & segment)
{
    const bool hasOther = segment.version == QUALCOMM_HASH_VERSION_8;
    const size_t size = hasOther ? sizeof(QUALCOMM_HASH_HEADER_8) : sizeof(QUALCOMM_HASH_HEADER_7);
    std::string header(size, '\0');
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, CommonMetadataSize), segment.commonMetadata.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, QualcommMetadataSize), segment.qualcommMetadata.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, MetadataSize), segment.vendorMetadata.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, TableSize), segment.table.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, QualcommSignatureSize), segment.qualcommSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_7, QualcommCertificatesSize),
             segment.qualcommCertificates.size());
    if (!hasOther) {
        putField(header, offsetof(QUALCOMM_HASH_HEADER_7, SignatureSize), segment.vendorSignature.size());
        putField(header, offsetof(QUALCOMM_HASH_HEADER_7, CertificatesSize), segment.vendorCertificates.size());
        return header;
    }
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, OtherSignatureSize), segment.otherSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, OtherCertificatesSize), segment.otherCertificates.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, SignatureSize), segment.vendorSignature.size());
    putField(header, offsetof(QUALCOMM_HASH_HEADER_8, CertificatesSize), segment.vendorCertificates.size());
    return header;
}

std::string TestHashSegment::make() const
{
    std::string header = version < QUALCOMM_HASH_VERSION_7 ? oldHashHeader(*this) : newHashHeader(*this);
    putField(header, offsetof(QUALCOMM_HASH_HEADER_5, Version), version);
    return header
        + commonMetadata
        + qualcommMetadata
        + vendorMetadata
        + table
        + qualcommSignature
        + qualcommCertificates
        + otherSignature
        + otherCertificates
        + vendorSignature
        + vendorCertificates;
}

static const char VENDORS_SIGNATURE_3[] =
    "3970F00215AE928FA6B0EADB4232CF0B3BC807C3C63E11ED53EAAFE3C008E7E149EF06C9D95E2E3EA9B5141C0D8D536C1DA06025"
    "2831074393E4B25124538CB65EA25DC4356C7EA90A17E090F915A1565E325B21E1129549E53CBB5C7AD8861D3A40629EB569432F"
    "354F866CD2374E7A6797D7B3A9F7E08FF5DABCB04EADCB2A017C8D83CF26917F8ECBB8A72F4433B5EEE577DCEEA8BC49DA7583D4"
    "030BF85CA9BE18288CAD096202FCB6C00D98B4F0949F90F218674A7A91F45FAEB8EEE8F6725687C3251E0AFF2DC07730CADFD5B4"
    "DDFF7F73392EA9C5BEBC2C21F1210D0FC633DEECA55EB9C1688052C81F53D5128F988F752A54C05BC2BE247911F4920C";

static const char QUALCOMMS_SIGNATURE_5[] =
    "B125803F32B3D88502EC5DD00E764CAA4CDAC9B495EB1F97B389012435A9B0297445E2CB5B0886B4B7A6241FD6C8E100E6595475"
    "BEA8CF5BD16127FCD40CB8481D841A1016B37A154B8A479837AC93228055B60500591697DAABB94497FCCF8A5C1D93D64FC5F4C0"
    "D1D80E8DDC47A0827DFCF2D7CC4B475BD2B2BD781B56516A156C368278B7246B05403F4833C6C6960EEF5BFD649CE3FDE83BD5BD"
    "B6E37418419953B4C9FC9F4558A4AD1C1E7745D00F167E158CC2531A95DCBE925646417170CFC12AC64E021382F3612F2A6160CC"
    "49F490905540B79322695AAD3878CC33C1D771AB6B0666E278EE423A2D2CA721C945FC5BF99890F7691497BCA8F44B5A";

static const char VENDORS_SIGNATURE_5[] =
    "7F6BB794CF817B7006FEE016B82F7B43DE407043E4B64E898A39A3C3320185E036831356531D0C493DB645B992B15AED8D69E24F"
    "5CAFB6D569018B30AF5890D9DB5229605A83BC2379B6C44A3D1C62794E92EA5717BD24F1BCAFDE1FE928A839BB7371207D65F67B"
    "9BC2AFA0C73CBFE546E2CB15BA734F8FAA9609DEEA090C3EAD45780EE7EEEB1C970A7BCC9072B41E26EE97E2CE651CB481BE6740"
    "3317E8B14D6D8105601A2B39B9A1877BFA45BBBBB53C6C002E11A60F7025AC2AAAC954F9945FCD44DAC0A4B83084C9766868B038"
    "EC05F5FEAF02866AACD4A2E799C90E680128C00CE33E6FB423AEA8145933D2F5A4EFD89C27F392D1F46D4AA6C64C5ED3";

static const char QUALCOMMS_SIGNATURE_6[] =
    "3066023100C2DBDAC213F355D698A4CAEBBA0266BFFC34178E1A67914D2D97DA05FACC4B48DA2BEB7E22464297DE869EBC9983C2"
    "98023100A3674144C2C19B98E9B9F110AD476C316658B3E0A9860DDE6139F15EF1B7C92B8ABD73F46D56234793A8056647A24AA4";

static const char VENDORS_SIGNATURE_6[] =
    "3065023100A72B29229A5A2A2146E2C941FBC5C48571B2A8E29AB6587C5C1D1411682F562EB6C33023BE0AC5921F2A2757FF3A08"
    "5E02303B2B9D6C1DAAC88DA7146458AA2D6F145E26148D7FFCA18DCDB0583396E6F9EC81C83D75B9C4307F1608DFE7DF8A89CE";

static const char VENDORS_SIGNATURE_7[] =
    "306402307B5A8D15D953E000A5D6BF6E57B5CB3BD0390F1A040CEF53832258AE9E44D5675DA12F62255AA186F7A7F84194A2464E"
    "023038C06D480697A7D2310C7F26AF587BE6C016FDDC3EA34AB544539CF4084AF340E911F1087D1B3E2204B2CB2A4480FF8C";

static const char QUALCOMMS_SIGNATURE_8[] =
    "3065023100DE09FA0EA55022236109430A903D4B417B57398F7662D161EA3681776957A4B8F4B6C88DEDAA9B3BE7F1FA8C63A1C5"
    "DB02300BA64DD8030A659C4C19D2FDD6518DBCF313B0FDC2DD0E8BD3D77BF81977EB76D1566C017F7472726E3E3EE6950ECD35";

static const char VENDORS_SIGNATURE_8[] =
    "3066023100F4C960D9551354E0B4242950F0E959DA29F20AFC1BC6D80941842A9EE4D2847138A53DA4FC6536151B0885A8C6A76B"
    "08023100DF7B0EA53AE1669CA19F28B8B0734652296AC6AEF7E804CBC9A43DA23E2B0D0F9313579402C995A6FF4E84944DCFECBE";

static const char* vendorsSignature(const UINT32 version)
{
    switch (version) {
        case QUALCOMM_HASH_VERSION_3: return VENDORS_SIGNATURE_3;
        case QUALCOMM_HASH_VERSION_5: return VENDORS_SIGNATURE_5;
        case QUALCOMM_HASH_VERSION_6: return VENDORS_SIGNATURE_6;
        case QUALCOMM_HASH_VERSION_7: return VENDORS_SIGNATURE_7;
        case QUALCOMM_HASH_VERSION_8: return VENDORS_SIGNATURE_8;
        default:                      return "";
    }
}

static const char* qualcommsSignature(const UINT32 version)
{
    switch (version) {
        case QUALCOMM_HASH_VERSION_5: return QUALCOMMS_SIGNATURE_5;
        case QUALCOMM_HASH_VERSION_6: return QUALCOMMS_SIGNATURE_6;
        case QUALCOMM_HASH_VERSION_8: return QUALCOMMS_SIGNATURE_8;
        default:                      return "";
    }
}

static size_t hashSegmentOf(const TestElfFile & file)
{
    size_t own = 0;
    while (file.segments[own].kind != QualcommSegments::Hashes)
        own++;
    return own;
}

static std::string withHashSegment(TestElfFile file, const TestHashSegment & hashes)
{
    file.segments[hashSegmentOf(file)].data = hashes.make();
    return file.make();
}

void fillHashTable(TestElfFile file, TestHashSegment & hashes, const bool isShort)
{
    const size_t own = hashSegmentOf(file);
    const size_t hashSize = isShort ? SHA256_HASH_SIZE : SHA384_HASH_SIZE;
    const std::string none(hashSize, '\0');
    hashes.table = std::string(file.count() * hashSize, '\0');
    file.segments[own].data = hashes.make();
    const std::string image = file.make();
    hashes.table.clear();
    if (file.hasHeadersSegment)
        hashes.table += sha2(image.substr(0, file.headersSize()), !isShort);
    const std::vector<size_t> places = file.places();
    for (size_t i = 0; i < file.segments.size(); i++) {
        const size_t size = file.segments[i].data.size();
        const bool isHashed = i != own && size != 0;
        hashes.table += isHashed ? sha2(image.substr(places[i], size), !isShort) : none;
    }
}

std::string hashedElfFile(TestElfFile file, TestHashSegment hashes, const bool isShort)
{
    fillHashTable(file, hashes, isShort);
    return withHashSegment(file, hashes);
}

// A curve's signature has the same room in every file, with zeros behind a shorter one
static const size_t CURVE_SIGNATURE_SIZE = 0x68;
static const size_t RSA_SIGNATURE_SIZE = 0x100;
static const size_t COMMON_METADATA_SIZE = 0x18;

static std::string signatureOf(const char* const digits, const size_t size)
{
    std::string signature = bytesOfHex(digits);
    signature.resize(size);
    return signature;
}

TestSignedImage::TestSignedImage(const UINT32 version) : file(elfFileWith("signed image")), hashes(version)
{
    static const UINT32 UEFI = 9;
    const bool isCurve = version >= QUALCOMM_HASH_VERSION_6;
    const TestChain vendors = isCurve ? ecdsaVendorChain() : rsaPssChain();
    hashes.vendorCertificates = vendors.certificates;
    if (version == QUALCOMM_HASH_VERSION_3)
        hashes.vendorCertificates = rsaIdsChain().certificates;
    if (version == QUALCOMM_HASH_VERSION_5)
        hashes.qualcommCertificates = rsaPssChain().certificates;
    else if (version == QUALCOMM_HASH_VERSION_6 || version == QUALCOMM_HASH_VERSION_8)
        hashes.qualcommCertificates = ecdsaChipChain().certificates;
    if (version == QUALCOMM_HASH_VERSION_6) {
        hashes.qualcommMetadata = std::string(sizeof(QUALCOMM_METADATA_6), 'q');
        hashes.vendorMetadata = std::string(sizeof(QUALCOMM_METADATA_6), '\0');
        putField(hashes.vendorMetadata, offsetof(QUALCOMM_METADATA, SoftwareId), UEFI);
    }
    else if (isCurve) {
        hashes.commonMetadata = std::string(COMMON_METADATA_SIZE, '\0');
        putField(hashes.commonMetadata, offsetof(QUALCOMM_METADATA, SoftwareId), UEFI);
        hashes.vendorMetadata = std::string(sizeof(QUALCOMM_METADATA_7), 'v');
    }
    if (version == QUALCOMM_HASH_VERSION_8)
        hashes.qualcommMetadata = std::string(sizeof(QUALCOMM_METADATA_7), 'q');
    const size_t size = isCurve ? CURVE_SIGNATURE_SIZE : RSA_SIGNATURE_SIZE;
    hashes.vendorSignature = signatureOf(vendorsSignature(version), size);
    if (!hashes.qualcommCertificates.empty())
        hashes.qualcommSignature = signatureOf(qualcommsSignature(version), size);
    fillHashTable(file, hashes, !isCurve);
}

std::string TestSignedImage::make() const
{
    return withHashSegment(file, hashes);
}

static const char VOLUME_SIGNER_CERTIFICATE[] =
    "308201883082010DA003020102020101300A06082A8648CE3D040303301D311B301906035504030C125465737420566F6C756D65"
    "205369676E6572301E170D3030303130313030303030305A170D3439313233313233353935395A301D311B301906035504030C12"
    "5465737420566F6C756D65205369676E65723076301006072A8648CE3D020106052B81040022036200049C8E5491FB5ACDCE9DDA"
    "4AD7B63DCD83A51D716E8315C8B6EFADB3C9D59AA5DFF9A7F87620554C861E946B7649FF697FED5CAE8B52274A3FE6A974264445"
    "4D994CAD4106412472E1AFBA9B99ADBE89987D9192F0A4A894F26575A2A9AAE3A917A321301F301D0603551D0E041604142F5512"
    "68AD9A104AC29254AFF3C033758564A562300A06082A8648CE3D0403030369003066023100ADB3218B93A66C891DEE31909F3A1F"
    "9E8AB379E85F8C828E49F24CD5BF9A341E6D4B83466546AE35F7F865F650D4A1B40231009CAE8F27E694DA8988E8B8D755AEED4A"
    "83D4384DE25EA5CFBBB2B9B74B42522B4AE659A7FE64D53840FE9541ED30BBB8";
static const char VOLUME_SIGNATURE[] =
    "3065023100DA9D45EE0DDD90242A55CF8D0FD97FDD8D22D215FCBF9DC4387164F420820101455378247786C8B7D20F1F0AB3A024"
    "7B023025407C0CCCC715F0D28C5989EB9EA74DF376DA910FC852027F1CB7023F53455DC8C73CA68738CFDC68E4FF7E2944EC9C";

std::string signedElfWithFiles()
{
    static const UINT32 UEFI = 9;
    static const size_t VOLUME_SIZE = 0x1000;
    std::vector<std::string> files;
    files.push_back(fileWith('A', 0x100));
    files.push_back(fileWith('B', 0x100));
    TestHashSegment hashes(QUALCOMM_HASH_VERSION_7);
    hashes.commonMetadata = std::string(COMMON_METADATA_SIZE, '\0');
    putField(hashes.commonMetadata, offsetof(QUALCOMM_METADATA, SoftwareId), UEFI);
    hashes.vendorSignature = signatureOf(VOLUME_SIGNATURE, CURVE_SIGNATURE_SIZE);
    hashes.vendorCertificates = bytesOfHex(VOLUME_SIGNER_CERTIFICATE);
    return hashedElfFile(elfFileWith(ffsVolume(files, VOLUME_SIZE)), hashes);
}
