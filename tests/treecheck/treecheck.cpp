/* treecheck.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Parses one image and checks the tree against the #469 pre- and post-conditions.
 Usage: uefitool_treecheck [-o output.txt] image
 */

#include "treechecker.h"

int main(int argc, char* argv[])
{
    std::string imagePath, outPath;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            outPath = argv[++i];
        else if (argv[i][0] != '-' && imagePath.empty())
            imagePath = argv[i];
        else {
            imagePath.clear();
            break;
        }
    }
    if (imagePath.empty()) {
        std::cerr << "Usage: uefitool_treecheck [-o output.txt] image" << std::endl;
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
    const USTATUS result = parser.parse(image);
    TreeChecker checker(model);
    checker.check(image);

    std::ostringstream out;
    out << "# uefitool_treecheck v1\n# parse=" << result << " violations=" << checker.violations.size() << '\n';
    for (std::map<std::string, int>::const_iterator i = checker.counts.begin(); i != checker.counts.end(); ++i)
        out << "# " << i->first << '=' << i->second << '\n';
    for (size_t i = 0; i < checker.violations.size(); i++)
        out << checker.violations[i] << '\n';

    if (outPath.empty()) {
        std::cout << out.str();
        return 0;
    }
    std::ofstream f(outPath.c_str(), std::ios::binary | std::ios::trunc);
    f << out.str();
    if (!f) {
        std::cerr << "Can't write " << outPath << std::endl;
        return 2;
    }
    return 0;
}
