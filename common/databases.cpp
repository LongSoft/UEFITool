/* databases.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "databases.h"

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "certificates.h"
#include "iteminfo.h"
#include "records.h"
#include "ubytearray.h"
#include "utility.h"

#ifdef QT_CORE_LIB
#include <QFile>
#include <QTextStream>

// The text of a database file. Qt reads the copies built into the GUI's resources as well as files
static std::string readDatabaseFile(const UString & path)
{
    QFile file(path);
    if (file.open(QFile::ReadOnly | QFile::Text))
        return QTextStream(&file).readAll().toStdString();
    return std::string();
}
#else
// The text of a database file
static std::string readDatabaseFile(const UString & path)
{
    std::ifstream file(path.toLocal8Bit());
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}
#endif

static GuidDatabase gLocalGuidDatabase;

static GuidDatabase readGuidDatabase(const UString & path)
{
    GuidDatabase db;
    std::stringstream file(readDatabaseFile(path));

    while (!file.eof()) {
        std::string line;
        std::getline(file, line);

        // Use sharp symbol as commentary
        if (line.size() == 0 || line[0] == '#')
            continue;

        // GUID and name are comma-separated
        std::vector<UString> lineParts;
        std::string::size_type prev = 0;
        std::string::size_type comma = line.find(',');
        while (comma != std::string::npos) {
            lineParts.push_back(UString(line.substr(prev, comma - prev).c_str()));
            prev = comma + 1;
            comma = line.find(',', prev);
        }
        lineParts.push_back(UString(line.substr(prev).c_str()));

        if (lineParts.size() < 2)
            continue;

        EFI_GUID guid;
        if (!ustringToGuid(lineParts[0], guid))
            continue;

        db[guid] = lineParts[1];
    }

    return db;
}

UINT32 guidsInFile(const UString & path)
{
    return (UINT32)readGuidDatabase(path).size();
}

void initGuidDatabase(const UString & path, UINT32* numEntries)
{
    gLocalGuidDatabase = readGuidDatabase(path);
    if (numEntries)
        *numEntries = (UINT32)gLocalGuidDatabase.size();
}

UString guidDatabaseLookup(const EFI_GUID guid)
{
    // operator[] would add an empty name for every GUID asked about, and the parser asks about all of them
    const GuidDatabase::const_iterator found = gLocalGuidDatabase.find(guid);
    if (found == gLocalGuidDatabase.end())
        return UString();
    return found->second;
}

GuidDatabase guidDatabaseFromTreeRecursive(TreeModel* model, const UModelIndex index)
{
    GuidDatabase db;

    if (!index.isValid())
        return db;

    for (int i = 0; i < model->rowCount(index); i++) {
        GuidDatabase tmpDb = guidDatabaseFromTreeRecursive(model, index.model()->index(i, index.column(), index));

        db.insert(tmpDb.begin(), tmpDb.end());
    }

    if (model->type(index) == Types::File && !model->text(index).isEmpty()) {
        FILE_RECORD fileRecord = { };
        if (model->record(index, fileRecord))
            db[fileRecord.guid] = model->text(index);
    }

    return db;
}

USTATUS guidDatabaseExportToFile(const UString & outPath, GuidDatabase & db)
{
    std::ofstream outputFile(outPath.toLocal8Bit(), std::ios::out | std::ios::trunc);
    if (!outputFile)
        return U_FILE_OPEN;
    for (GuidDatabase::iterator it = db.begin(); it != db.end(); it++) {
        std::string guid(guidToUString(it->first, false).toLocal8Bit());
        std::string name(it->second.toLocal8Bit());
        outputFile << guid << ',' << name << '\n';
    }

    return U_SUCCESS;
}

static const char pemHeader[] = "-----BEGIN PUBLIC KEY-----";
static const char pemFooter[] = "-----END PUBLIC KEY-----";

// The leaked keys by the Base64 text of their SubjectPublicKeyInfo, which DER makes the same for the same key
static std::map<std::string, UString> gLeakedKeys;
// The SHA-256 of each leaked RSA key's modulus, with what the key is
static std::vector<std::pair<UByteArray, UString>> gLeakedKeyHashes;

// A line without its line break and the spaces around it
static std::string trimmed(const std::string & line)
{
    const std::string::size_type first = line.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return std::string();
    return line.substr(first, line.find_last_not_of(" \t\r\n") - first + 1);
}

#define BASE64_CHARACTER_BITS 6 // Each character of a Base64 text carries 6 bits

UByteArray fromBase64(const std::string & text)
{
    static const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string bytes;
    UINT32 group = 0;
    int bits = 0;
    for (size_t i = 0; i < text.size(); i++) {
        const std::string::size_type value = alphabet.find(text[i]);
        if (value == std::string::npos)
            continue;
        group = (group << BASE64_CHARACTER_BITS) | (UINT32)value;
        bits += BASE64_CHARACTER_BITS;
        if (bits < 8)
            continue;
        bits -= 8;
        bytes += (char)(UINT8)(group >> bits);
    }
    return UByteArray(bytes.data(), (int)bytes.size());
}

static void addLeakedKey(const std::string & base64, const UString & description)
{
    gLeakedKeys[base64] = description;
    const UByteArray modulus = rsaModulusOfKeyInfo(fromBase64(base64));
    if (!modulus.isEmpty())
        gLeakedKeyHashes.push_back(std::make_pair(hashOf(TCG_HASH_ALGORITHM_ID_SHA256, modulus), description));
}

// The keys of a file in its order, as Base64 texts with what each key is
static std::vector<std::pair<std::string, UString>> readKeyDatabase(const UString & path)
{
    std::vector<std::pair<std::string, UString>> keys;
    std::stringstream file(readDatabaseFile(path));
    std::string line;
    std::string description;
    std::string base64;
    bool inKey = false;
    while (std::getline(file, line)) {
        line = trimmed(line);
        if (line == pemHeader) {
            inKey = true;
            base64.clear();
        }
        else if (line == pemFooter) {
            if (inKey && !base64.empty() && !description.empty())
                keys.push_back(std::make_pair(base64, UString(description.c_str())));
            inKey = false;
            description.clear();
        }
        else if (inKey) {
            base64 += line;
        }
        // Lines starting with a sharp symbol are comments, and the last other line names the next key
        else if (!line.empty() && line[0] != '#') {
            description = line;
        }
    }
    return keys;
}

UINT32 leakedKeysInFile(const UString & path)
{
    return (UINT32)readKeyDatabase(path).size();
}

void initKeyDatabase(const UString & path, UINT32* numEntries)
{
    gLeakedKeys.clear();
    gLeakedKeyHashes.clear();
    const std::vector<std::pair<std::string, UString>> keys = readKeyDatabase(path);
    for (size_t i = 0; i < keys.size(); i++)
        addLeakedKey(keys[i].first, keys[i].second);
    if (numEntries)
        *numEntries = (UINT32)gLeakedKeys.size();
}

UString leakedKeyInfo(const char* label, const UString & leakedKey)
{
    ItemInfo info;
    info.phrases(label, leakedKey);
    return info.below();
}

std::vector<UString> leakedKeyHashesIn(const UByteArray & data)
{
    std::vector<UString> found;
    for (size_t i = 0; i < gLeakedKeyHashes.size(); i++) {
        if (data.indexOf(gLeakedKeyHashes[i].first) >= 0)
            found.push_back(gLeakedKeyHashes[i].second);
    }
    return found;
}

UString leakedKeyLookup(const UByteArray & pem)
{
    if (gLeakedKeys.empty() || pem.isEmpty())
        return UString();
    std::stringstream text(std::string(pem.constData(), (size_t)pem.size()));
    std::string line;
    std::string base64;
    bool inKey = false;
    while (std::getline(text, line)) {
        line = trimmed(line);
        if (line == pemHeader)
            inKey = true;
        else if (line == pemFooter)
            break;
        else if (inKey)
            base64 += line;
    }
    std::map<std::string, UString>::const_iterator found = gLeakedKeys.find(base64);
    return found == gLeakedKeys.end() ? UString() : found->second;
}

USTATUS keyDatabaseExportToFile(const UString & path, const std::vector<std::pair<UString, UByteArray>> & keys)
{
    std::ofstream file(path.toLocal8Bit(), std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file)
        return U_FILE_OPEN;
    file << "# Public keys, each as a PEM block after a line that says what the key is\n";
    for (size_t i = 0; i < keys.size(); i++) {
        const std::string description(keys[i].first.toLocal8Bit());
        file << '\n' << description << '\n';
        file.write(keys[i].second.constData(), keys[i].second.size());
    }
    return file ? U_SUCCESS : U_FILE_WRITE;
}
