/* qualcomm_images.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 ELF files with the segments of Qualcomm's boot images, for the tests.
 */

#ifndef QUALCOMM_IMAGES_H
#define QUALCOMM_IMAGES_H

#include <cstddef>
#include <string>
#include <vector>

#include "../../common/basetypes.h"

const UINT64 ELF_AT_NEXT_PLACE = UINT64_MAX;

struct TestSegment {
    UINT32 kind; // One of QualcommSegments
    std::string data;
    UINT64 address;
    UINT64 place;      // In the file. The next free one starts at 10h bytes
    UINT64 memorySize; // That of its data, unless it is larger

    TestSegment(const UINT32 segmentKind, const std::string & bytes, const UINT64 loadAddress = 0)
        : kind(segmentKind),
          data(bytes),
          address(loadAddress),
          place(ELF_AT_NEXT_PLACE),
          memorySize(0)
    { }
};

// An ELF file whose first segment is its own headers, or one of another vendor without that
struct TestElfFile {
    bool is64;
    bool hasHeadersSegment;
    std::vector<TestSegment> segments;

    explicit TestElfFile(const bool large = true) : is64(large), hasHeadersSegment(true) { }
    void add(const TestSegment & segment) { segments.push_back(segment); }
    size_t count() const; // Of all segments
    // Where the segments begin in the file, without the one of the headers
    std::vector<size_t> places() const;
    size_t headersSize() const;
    std::string make() const;
};

// One with a hash segment that says nothing, and a segment with the data
TestElfFile elfFileWith(const std::string & data, const UINT64 address = 0x80000000, const bool large = true);

// A hash segment, whose parts lie behind its header in this order. Those its version doesn't have stay empty
struct TestHashSegment {
    UINT32 version;
    std::string commonMetadata;
    std::string qualcommMetadata;
    std::string vendorMetadata;
    std::string table;
    std::string qualcommSignature;
    std::string qualcommCertificates;
    std::string otherSignature;
    std::string otherCertificates;
    std::string vendorSignature;
    std::string vendorCertificates;

    explicit TestHashSegment(const UINT32 number) : version(number) { }
    std::string make() const;
};

// Fills in the hashes of all other segments with data: SHA-384 ones, or SHA-256 ones if they are short
void fillHashTable(TestElfFile file, TestHashSegment & hashes, const bool isShort = false);

// A small UEFI image with right hashes, and right signatures of test keys: in version 3 with IDs, in version 5
// with RSASSA-PSS, later with ECDSA. In versions 5, 6 and 8 Qualcomm signed it too, and not only the vendor
struct TestSignedImage {
    TestElfFile file;
    TestHashSegment hashes;

    explicit TestSignedImage(const UINT32 version);
    std::string make() const; // With the hash segment as it is now, right or not
};

// The file with this hash segment in the place of its own one, which gets right hashes of all other segments with
// data: SHA-384 ones, or SHA-256 ones if they are short
std::string hashedElfFile(TestElfFile file, TestHashSegment hashes, const bool isShort = false);

// A UEFI image whose segment is a volume with the files A and B, signed by its vendor
std::string signedElfWithFiles();

#endif // QUALCOMM_IMAGES_H
