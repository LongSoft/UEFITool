/* modeltest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Checks the TreeModel of one parsed image with QAbstractItemModelTester and the model's signals during the
 parse (modelchecks.h), the consistency Qt views rely on.
 Usage: uefitool_modeltest [--brute-force] [-o output.txt] image
 */

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "../../common/ffsparser.h"
#include "../../common/treemodel.h"
#include "modelchecks.h"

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
        fprintf(stderr, "Usage: uefitool_modeltest [--brute-force] [-o output.txt] image\n");
        return 2;
    }
    std::ifstream in(imagePath.c_str(), std::ios::binary);
    if (!in) {
        fprintf(stderr, "Can't open %s\n", imagePath.c_str());
        return 2;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const QByteArray image(bytes.data(), (uint64_t)bytes.size());

    TreeModel model;
    ModelChecks checks(model);
    FfsParser parser(&model);
    parser.setBruteForce(bruteForce);
    (void)parser.parse(image);
    const std::string out = checks.result();
    if (outPath.empty()) {
        fputs(out.c_str(), stdout);
        return 0;
    }
    std::ofstream f(outPath.c_str(), std::ios::binary | std::ios::trunc);
    f << out;
    f.close(); // Writes the rest of the buffer, which can fail as well
    if (!f) {
        fprintf(stderr, "Can't write %s\n", outPath.c_str());
        return 2;
    }
    return 0;
}
