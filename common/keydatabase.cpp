/* keydatabase.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "keydatabase.h"

#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "iteminfo.h"

#ifdef QT_CORE_LIB
#include <QFile>
#include <QTextStream>
#endif

static const char pemHeader[] = "-----BEGIN PUBLIC KEY-----";
static const char pemFooter[] = "-----END PUBLIC KEY-----";

// The leaked keys by the Base64 text of their SubjectPublicKeyInfo, which DER makes the same for the same key
static std::map<std::string, UString> gLeakedKeys;

#ifdef QT_CORE_LIB
// Qt reads the copy built into the GUI's resources as well as files
static std::string readKeyDatabase(const UString & path)
{
    QFile file(path);
    if (file.open(QFile::ReadOnly | QFile::Text))
        return QTextStream(&file).readAll().toStdString();
    return std::string();
}
#else
static std::string readKeyDatabase(const UString & path)
{
    std::ifstream file(path.toLocal8Bit());
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}
#endif

// A line without its line break and the spaces around it
static std::string trimmed(const std::string & line)
{
    const std::string::size_type first = line.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return std::string();
    return line.substr(first, line.find_last_not_of(" \t\r\n") - first + 1);
}

void initKeyDatabase(const UString & path, UINT32* numEntries)
{
    gLeakedKeys.clear();
    std::stringstream file(readKeyDatabase(path));
    std::string line, description, base64;
    bool inKey = false;
    while (std::getline(file, line)) {
        line = trimmed(line);
        if (line == pemHeader) {
            inKey = true;
            base64.clear();
        }
        else if (line == pemFooter) {
            if (inKey && !base64.empty() && !description.empty())
                gLeakedKeys[base64] = UString(description.c_str());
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
    if (numEntries)
        *numEntries = (UINT32)gLeakedKeys.size();
}

UString leakedKeyInfo(const char* label, const UString & leakedKey)
{
    ItemInfo info;
    info.phrases(label, leakedKey);
    return info.below();
}

UString leakedKeyLookup(const UByteArray & pem)
{
    if (gLeakedKeys.empty() || pem.isEmpty())
        return UString();
    std::stringstream text(std::string(pem.constData(), (size_t)pem.size()));
    std::string line, base64;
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
