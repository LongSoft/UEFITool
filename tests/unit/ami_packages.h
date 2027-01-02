/* ami_packages.h

 Copyright (c) 2027, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Made-up update packages of AMI's BIOS Guard firmware, for the tests.
 */

#ifndef AMI_PACKAGES_H
#define AMI_PACKAGES_H

#include <string>
#include <vector>

#include "../../common/basetypes.h"

// A part with the data of its blocks, which follow each other from the address on
struct TestPart {
    std::string name;
    UINT32 flags;
    UINT32 address;
    std::vector<std::string> blocks;
};

// A BIOS Guard block whose script sets a place in its data and one in the flash, as real ones do. The key of a
// signed one is weakTestKey
std::string amiPackageBlock(const UINT32 address, const std::string & data, const bool isSigned = false);
// The header with the list. The index stands behind the title, as in "II00010000"
std::string amiPackageHeader(const std::vector<TestPart> & parts, const std::string & index = std::string());
// The header, the blocks of all parts, and what follows them
std::string amiPackage(const std::vector<TestPart> & parts, const std::string & behind = std::string());
// The same with signed blocks, and with a signature of the whole file at its end
std::string signedAmiPackage(const std::vector<TestPart> & parts, const std::string & behind = std::string());
// Writes the checksum that the bytes of the header add up to
void sumAmiPackageHeader(std::string & package, const size_t headerSize);

#endif // AMI_PACKAGES_H
