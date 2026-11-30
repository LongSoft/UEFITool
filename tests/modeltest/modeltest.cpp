/* modeltest.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Checks the TreeModel of one parsed image with QAbstractItemModelTester, the consistency Qt views rely on.
 The tester rechecks the whole tree on every model signal, which is quadratic while the parser adds items
 one by one, so it walks the finished tree, and the signals sent during parsing get lighter checks here.
 Usage: uefitool_modeltest [-o output.txt] image
 */

#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <QAbstractItemModelTester>

#include "../../common/ffsparser.h"
#include "../../common/treemodel.h"

static std::vector<std::string> failures;

// In warning mode the tester reports every failed check as a warning in its own logging category
static void collectFailures(QtMsgType type, const QMessageLogContext & context, const QString & message)
{
    if (type != QtDebugMsg && type != QtInfoMsg && context.category && !strcmp(context.category, "qt.modeltest"))
        failures.push_back(message.toStdString());
}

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
        fprintf(stderr, "Usage: uefitool_modeltest [-o output.txt] image\n");
        return 2;
    }
    std::ifstream in(imagePath.c_str(), std::ios::binary);
    if (!in) {
        fprintf(stderr, "Can't open %s\n", imagePath.c_str());
        return 2;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const QByteArray image(bytes.data(), (qsizetype)bytes.size());

    TreeModel model;
    QObject::connect(&model, &QAbstractItemModel::dataChanged, [](const QModelIndex & tl, const QModelIndex & br) {
        if (!tl.isValid() || !br.isValid())
            failures.push_back("dataChanged() with an invalid index");
        else if (tl.parent() != br.parent())
            failures.push_back("dataChanged() range corners have different parents");
        else if (tl.row() > br.row() || tl.column() > br.column())
            failures.push_back("dataChanged() range is inverted");
    });
    int layoutChanges = 0;
    QObject::connect(&model, &QAbstractItemModel::layoutAboutToBeChanged, [&layoutChanges]() { layoutChanges++; });
    QObject::connect(&model, &QAbstractItemModel::layoutChanged, [&layoutChanges]() {
        if (--layoutChanges < 0)
            failures.push_back("layoutChanged() without layoutAboutToBeChanged()");
    });
    FfsParser parser(&model);
    (void)parser.parse(image);
    if (layoutChanges > 0)
        failures.push_back("layoutAboutToBeChanged() without layoutChanged()");

    qInstallMessageHandler(collectFailures);
    const QAbstractItemModelTester walker(&model, QAbstractItemModelTester::FailureReportingMode::Warning);
    qInstallMessageHandler(nullptr);

    // Distinct messages only, a broken model tends to repeat the same failure for every item
    std::ostringstream out;
    out << "# uefitool_modeltest v1\n# failures=" << failures.size() << '\n';
    std::set<std::string> shown;
    for (size_t i = 0; i < failures.size(); i++) {
        if (shown.insert(failures[i]).second)
            out << failures[i] << '\n';
    }
    if (outPath.empty()) {
        fputs(out.str().c_str(), stdout);
        return 0;
    }
    std::ofstream f(outPath.c_str(), std::ios::binary | std::ios::trunc);
    f << out.str();
    if (!f) {
        fprintf(stderr, "Can't write %s\n", outPath.c_str());
        return 2;
    }
    return 0;
}
