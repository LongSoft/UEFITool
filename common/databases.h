/* databases.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#ifndef DATABASES_H
#define DATABASES_H

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "basetypes.h"
#include "ffsparser.h"
#include "ubytearray.h"
#include "ustring.h"
#include "utility.h"

// The GUID database names GUIDs, from guids.csv

struct OperatorLessForGuids {
    bool operator()(const EFI_GUID & lhs, const EFI_GUID & rhs) const
    {
        return (memcmp(&lhs, &rhs, sizeof(EFI_GUID)) < 0);
    }
};

typedef std::map<EFI_GUID, UString, OperatorLessForGuids> GuidDatabase;

UString guidDatabaseLookup(const EFI_GUID guid);
void initGuidDatabase(const UString & path = "", UINT32* numEntries = NULL);
GuidDatabase guidDatabaseFromTreeRecursive(TreeModel* model, const UModelIndex index);
USTATUS guidDatabaseExportToFile(const UString & outPath, GuidDatabase & db);

// The leaked keys file holds public keys whose private keys are known to anyone, as PEM blocks of
// SubjectPublicKeyInfo, each after a line that says what the key is. Firmware signed with such a key can be
// replaced by anyone, so the parsers warn when they find one
void initKeyDatabase(const UString & path, UINT32* numEntries = NULL);

// What a leaked key is, or an empty string for a key not in the database; the key is a PEM text as
// rsaPublicKeyPem and eccPublicKeyPem make it
UString leakedKeyLookup(const UByteArray & pem);

// What the leaked keys are whose RSA modulus has its SHA-256 somewhere in the data, as EDK2 keeps the keys a
// module accepts for RSA2048/SHA256 signatures. The modulus is hashed big-endian, as the certificate holds it
std::vector<UString> leakedKeyHashesIn(const UByteArray & data);

// What a leaked key is and how it got known, as lines that start with a line break
UString leakedKeyInfo(const char* label, const UString & leakedKey);

// Writes keys with their descriptions in the format of the leaked keys file, so the keys found in an image can
// be edited into a list and loaded
USTATUS keyDatabaseExportToFile(const UString & path, const std::vector<std::pair<UString, UByteArray>> & keys);

#endif // DATABASES_H
