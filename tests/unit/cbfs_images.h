/* cbfs_images.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of CBFS.
 */

#ifndef CBFS_IMAGES_H
#define CBFS_IMAGES_H

#include <string>

#include "../../common/basetypes.h"
#include "../../common/formats/coreboot/coreboot_cbfs.h"

// The parts of made-up file systems of coreboot. All their numbers have the highest byte first
std::string number(const UINT32 value);

std::string attribute(const UINT32 tag, const std::string & data);

std::string sha256Of(const std::string & data);

// With the hash of the data
std::string hashAttribute(const std::string & data);

// The name is padded with zeros to 16 bytes, and has none behind it when it fills them
std::string cbfsFile(const UINT32 type, const std::string & name, const std::string & data,
                     const std::string & attributes = std::string());

// Up to the boundary where the next file starts
std::string aligned(std::string data, const char fill = '\xFF');

const size_t HEADERS_HASH_SIZE = sizeof(CBFS_HEADERS_HASH) + 32;

// What a program that starts first holds to check these headers, one behind the other
std::string headersHash(const std::string & headers, const UINT32 algorithm = CBFS_HASH_SHA256);

// The header, name and attributes of a file with so much data
std::string headerOf(const std::string & file, const size_t dataSize);

#endif // CBFS_IMAGES_H
