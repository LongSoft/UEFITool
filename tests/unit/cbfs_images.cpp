/* cbfs_images.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of CBFS.
 */

#include "cbfs_images.h"

#include <algorithm>

#include "../../common/crypto/sha2.h"
#include "image_helpers.h"

std::string number(const UINT32 value)
{
    std::string bytes(sizeof(value), '\0');
    put(bytes, 0, value, sizeof(value));
    std::reverse(bytes.begin(), bytes.end());
    return bytes;
}

std::string attribute(const UINT32 tag, const std::string & data)
{
    return number(tag) + number((UINT32)(sizeof(CBFS_ATTRIBUTE) + data.size())) + data;
}

std::string sha256Of(const std::string & data)
{
    std::string hash(32, '\0');
    sha256(data.data(), (unsigned long)data.size(), &hash[0]);
    return hash;
}

std::string hashAttribute(const std::string & data)
{
    return attribute(CBFS_ATTRIBUTE_HASH, number(CBFS_HASH_SHA256) + sha256Of(data));
}

std::string cbfsFile(const UINT32 type, const std::string & name, const std::string & data,
                     const std::string & attributes)
{
    std::string paddedName = name;
    paddedName.resize(16, '\0');
    const UINT32 nameEnd = (UINT32)(sizeof(CBFS_FILE_HEADER) + paddedName.size());
    const UINT32 attributesOffset = attributes.empty() ? 0 : nameEnd;
    return "LARCHIVE"
        + number((UINT32)data.size())
        + number(type)
        + number(attributesOffset)
        + number(nameEnd + (UINT32)attributes.size())
        + paddedName
        + attributes
        + data;
}

std::string aligned(std::string data, const char fill)
{
    data.resize((data.size() + CBFS_FILE_ALIGNMENT - 1) / CBFS_FILE_ALIGNMENT * CBFS_FILE_ALIGNMENT, fill);
    return data;
}

std::string headersHash(const std::string & headers, const UINT32 algorithm)
{
    return std::string(CBFS_HEADERS_HASH_SIGNATURE) + number(algorithm) + sha256Of(headers);
}

std::string headerOf(const std::string & file, const size_t dataSize)
{
    return file.substr(0, file.size() - dataSize);
}
