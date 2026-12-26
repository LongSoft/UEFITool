/* hashed_images.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Images with vendor hashes that no signature covers, for the tests of builds with changes under them.
 */

#ifndef HASHED_IMAGES_H
#define HASHED_IMAGES_H

#include <string>
#include <utility>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ffsbuilder.h"
#include "parsed_image.h"

const UINT32 HASHED_VOLUME_SIZE = 0x10000;
const UINT32 HASHED_IMAGE_SIZE = 2 * HASHED_VOLUME_SIZE;
// The hash file is the first one of the second volume. Its section begins here, and the files behind it there
const UINT32 HASH_SECTION = HASHED_VOLUME_SIZE + 0x48 + 0x18;
const UINT32 HASHED_LAST_FILES = HASHED_VOLUME_SIZE + 0x48 + 0x70;

// One of AMI's files with hashes, in a section
std::string amiHashFileOf(const std::string & body, const UByteArray & guid);
// The same file with a checksum over its data
std::string withDataChecksum(std::string file);

// A volume with some files, and one up to 4 GB, whose first file has the hashes of the first volume and of a range
// in the second one
struct HashedImage {
    std::vector<std::string> first;
    std::vector<std::string> last;   // Behind the hash file
    UINT32 hashedStart;              // What the hash covers of the first volume
    UINT32 hashedSize;
    std::pair<UINT32, UINT32> range; // An offset in the image and a size
    bool isSummed;                   // The hash file has a checksum over its data
    size_t blocks;                   // How often the second volume is there, one behind the other

    HashedImage()
        : hashedStart(0),
          hashedSize(HASHED_VOLUME_SIZE),
          range(HASHED_LAST_FILES, 0x100),
          isSummed(false),
          blocks(1)
    { }
    std::string make() const;
};

// One with the files A, B and C of 100h bytes, the third one alone in the second range
HashedImage imageWithThreeFiles();

// The vendors' ways to store the hash of a volume, which the images below have in front of others at 4 GB
enum : size_t {
    HASHED_BY_PHOENIX,
    HASHED_BY_INSYDE,
    HASHED_BY_AMI_V3,
    HASHED_BY_AMI_V2,
    HASHED_BY_DELL,
    HASHED_BY_LENOVO,
    HASH_FORMATS
};
// The volume with the hashes is the boot block, which an image can have several times
std::string imageHashedBy(const size_t format, const std::vector<std::string> & files, const size_t blocks = 1);
// How many hashes the images have over the volume, as Dell stores four of them
size_t hashesOfFormat(const size_t format);

// Some volumes and one up to 4 GB with the hashes of the first one, which stand for each volume with the same
// bytes. Dell's are in a table, which an image can have several times
std::string dellImage(const std::vector<std::string> & volumes, const size_t tables = 1);
std::string lenovoImage(const std::vector<std::string> & volumes);
// An image with the volume twice. AMI has a hash for each, and Lenovo's digest stands for both
std::string imageHashedTwice(const std::string & first, const std::string & second);

// A flash descriptor of the 16 KB layout with its hash, and a byte of it that no structure uses
std::string hashedDescriptor(const char unused);
// An image with a descriptor and the backup copy behind it
std::string imageWithDescriptor(const std::string & descriptor, const std::string & backup);

// How many hashes are stored in an image as they should be, by the records of where they are
size_t countRightHashes(const Parsed & parsed);
// Builds the image with changes under hashes that nobody signed. All that were right have to be right in the new
// image too, which gets no other messages
std::string builtWithNewHashes(const Parsed & before, const ItemChanges & changes,
                               std::vector<BuildLogEntry>* log = NULL);
// The entries of a log about one kind of result
std::vector<BuildLogEntry> entriesOf(const std::vector<BuildLogEntry> & log, const UINT8 result);

#endif // HASHED_IMAGES_H
