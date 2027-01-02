/* ami_packages.cpp

 Copyright (c) 2027, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Made-up update packages of AMI's BIOS Guard firmware, for the tests.
 */

#include <cstddef>

#include "../../common/formats/intel/intel_bios_guard.h"
#include "../../common/utility.h"
#include "ami_packages.h"
#include "image_helpers.h"

static std::string instruction(const UINT8 number, const UINT32 value = 0)
{
    std::string bytes(sizeof(BIOS_GUARD_INSTRUCTION), '\0');
    bytes[offsetof(BIOS_GUARD_INSTRUCTION, Number)] = (char)number;
    put(bytes, offsetof(BIOS_GUARD_INSTRUCTION, Third), value, 4);
    return bytes;
}

static std::string signatureOf(const std::string & bytes)
{
    const std::string hash = byteString(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, toBytes(bytes)));
    return weakKeySignature(TCG_HASH_ALGORITHM_ID_SHA256, hash);
}

// The type of a key and signature of 2048 bits, the modulus with its lowest byte first, the exponent 65537
static std::string certificateOf(const std::string & bytes)
{
    const std::string modulus = weakTestKey();
    std::string types(sizeof(BIOS_GUARD_CERTIFICATE_HEADER), '\0');
    put(types, offsetof(BIOS_GUARD_CERTIFICATE_HEADER, KeyType), 1, 4);
    put(types, offsetof(BIOS_GUARD_CERTIFICATE_HEADER, SignatureType), 1, 4);
    const UINT32 usualExponent = 0x10001;
    std::string exponent(4, '\0');
    put(exponent, 0, usualExponent, 4);
    return types + std::string(modulus.rbegin(), modulus.rend()) + exponent + signatureOf(bytes);
}

std::string amiPackageBlock(const UINT32 address, const std::string & data, const bool isSigned)
{
    const size_t pageSize = 0x1000;
    const std::string platform = "AlderLake";
    const UINT32 biosSvn = 3;
    const UINT32 lastPage = data.size() > pageSize ? (UINT32)(data.size() - pageSize) : 0;
    const std::string script = instruction(0x01)
        + instruction(0x53, lastPage)
        + instruction(0x55, address + lastPage)
        + instruction(0xFF);
    std::string header(sizeof(BIOS_GUARD_HEADER), '\0');
    header[offsetof(BIOS_GUARD_HEADER, VersionMajor)] = 2;
    header.replace(offsetof(BIOS_GUARD_HEADER, Platform), platform.size(), platform);
    header[offsetof(BIOS_GUARD_HEADER, ScriptVersionMajor)] = 2;
    put(header, offsetof(BIOS_GUARD_HEADER, ScriptSize), script.size(), 4);
    put(header, offsetof(BIOS_GUARD_HEADER, DataSize), data.size(), 4);
    put(header, offsetof(BIOS_GUARD_HEADER, BiosSvn), biosSvn, 4);
    put(header, offsetof(BIOS_GUARD_HEADER, EcSvn), UINT32_MAX, 4);
    if (!isSigned)
        return header + script + data;
    put(header, offsetof(BIOS_GUARD_HEADER, Attributes), BIOS_GUARD_ATTRIBUTE_SIGNED, 4);
    return header + script + data + certificateOf(header + script + data);
}

void sumAmiPackageHeader(std::string & package, const size_t headerSize)
{
    const UINT32 checksumOfNothing = 0x1F31;
    UINT32 sum = checksumOfNothing;
    for (size_t i = 8; i < headerSize; i++)
        sum += (UINT8)package[i];
    put(package, 4, sum, 4);
}

std::string amiPackageHeader(const std::vector<TestPart> & parts, const std::string & index)
{
    std::string header = std::string(8, '\0') + "_AMIPFAT" + "c";
    header += "AMI_BIOS_GUARD_FLASH_CONFIGURATIONS" + index + "\r\n";
    for (size_t i = 0; i < parts.size(); i++) {
        header += std::to_string(parts[i].flags) + " /OPT" + std::to_string(i) + " ";
        header += std::to_string(parts[i].blocks.size()) + " ;" + parts[i].name + "\r\n";
    }
    put(header, 0, header.size(), 4);
    sumAmiPackageHeader(header, header.size());
    return header;
}

static std::string packageOf(const std::vector<TestPart> & parts, const bool isSigned)
{
    std::string package = amiPackageHeader(parts);
    for (size_t i = 0; i < parts.size(); i++) {
        UINT32 address = parts[i].address;
        for (size_t j = 0; j < parts[i].blocks.size(); j++) {
            package += amiPackageBlock(address, parts[i].blocks[j], isSigned);
            address += (UINT32)parts[i].blocks[j].size();
        }
    }
    return package;
}

std::string amiPackage(const std::vector<TestPart> & parts, const std::string & behind)
{
    return packageOf(parts, false) + behind;
}

std::string signedAmiPackage(const std::vector<TestPart> & parts, const std::string & behind)
{
    const std::string package = packageOf(parts, true) + behind;
    return package + signatureOf(package);
}
