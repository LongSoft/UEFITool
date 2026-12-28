/* treecheck.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Parses one image and lists every parser invariant violation (common/parserinvariants.h).
 Usage: uefitool_treecheck [--brute-force] [-o output.txt] image
 */

#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ustring.h"
#include "../../common/ubytearray.h"
#include "../../common/treemodel.h"
#include "../../common/ffsparser.h"
#include "../../common/parserinvariants.h"
#include "../../common/types.h"

static std::string str(const UString & s)
{
#if defined(QT_CORE_LIB)
    return s.toUtf8().toStdString();
#else
    return std::string(s.toLocal8Bit(), (size_t)s.length());
#endif
}

// "rule [path] Type / Subtype | name: text", or "rule text" for violations without an item
static std::string format(const TreeModel & model, const InvariantViolation & v)
{
    if (!v.index.isValid())
        return str(v.rule) + " " + str(v.text);
    const UINT8 type = model.type(v.index);
    return str(v.rule)
        + " ["
        + str(ParserInvariants::itemPath(v.index))
        + "] "
        + str(itemTypeToUString(type))
        + " / "
        + str(itemSubtypeToUString(type, model.subtype(v.index)))
        + " | "
        + str(model.name(v.index))
        + ": "
        + str(v.text);
}

int main(int argc, char* argv[])
{
    std::string imagePath, outPath;
    bool bruteForce = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            outPath = argv[++i];
        else if (!strcmp(argv[i], "--brute-force"))
            bruteForce = true;
        else if (argv[i][0] != '-' && imagePath.empty())
            imagePath = argv[i];
        else {
            imagePath.clear();
            break;
        }
    }
    if (imagePath.empty()) {
        std::cerr << "Usage: uefitool_treecheck [--brute-force] [-o output.txt] image" << std::endl;
        return 2;
    }
    std::ifstream in(imagePath.c_str(), std::ios::binary);
    if (!in) {
        std::cerr << "Can't open " << imagePath << std::endl;
        return 2;
    }
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() > (size_t)INT32_MAX) {
        std::cerr << "Image too large: " << imagePath << std::endl;
        return 2;
    }
    const UByteArray image(bytes.data(), (int32_t)bytes.size());

    TreeModel model;
    FfsParser parser(&model);
    parser.setBruteForce(bruteForce);
    const USTATUS result = parser.parse(image);
    ParserInvariants invariants(&model);
    const std::vector<InvariantViolation> violations = invariants.verify(image);

    std::map<std::string, int> counts;
    for (size_t i = 0; i < violations.size(); i++)
        counts[str(violations[i].rule)]++;
    std::ostringstream out;
    out << "# uefitool_treecheck v1\n# parse=" << result << " violations=" << violations.size() << '\n';
    for (std::map<std::string, int>::const_iterator i = counts.begin(); i != counts.end(); ++i)
        out << "# " << i->first << '=' << i->second << '\n';
    for (size_t i = 0; i < violations.size(); i++)
        out << format(model, violations[i]) << '\n';

    if (outPath.empty()) {
        std::cout << out.str();
        return 0;
    }
    std::ofstream f(outPath.c_str(), std::ios::binary | std::ios::trunc);
    f << out.str();
    f.close(); // Writes the rest of the buffer, which can fail as well
    if (!f) {
        std::cerr << "Can't write " << outPath << std::endl;
        return 2;
    }
    return 0;
}
