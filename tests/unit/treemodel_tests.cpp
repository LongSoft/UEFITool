/* treemodel_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include <cstring>
#include <vector>

#include "unit_tests.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"

#if defined(UNIT_TESTS_QTTEST)
#include <QAbstractItemModelTester>
#endif

static UModelIndex add(TreeModel & model, const char* name, const UModelIndex & at,
                       UINT8 mode = CREATE_MODE_APPEND)
{
    return model.addItem(0, Types::Padding, 0, UString(name), UString(), UString(), UByteArray(), ba("x"),
                         UByteArray(), Fixed, at, mode);
}

static std::string childNames(const TreeModel & model, const UModelIndex & parent)
{
    std::string names;
    for (int i = 0; i < model.rowCount(parent); i++)
        names += (i ? "," : "") + str(model.name(model.index(i, 0, parent)));
    return names;
}

TEST_CASE("Rows and parents stay consistent when items are inserted before others")
{
    TreeModel model;
    const UModelIndex root = add(model, "root", UModelIndex());
    const UModelIndex b = add(model, "b", root);
    add(model, "d", root);
    add(model, "a", root, CREATE_MODE_PREPEND);
    add(model, "c", b, CREATE_MODE_AFTER);
    // b was appended as row 0 and has moved to row 1 since then
    const UModelIndex g = add(model, "g", b);

    CHECK(childNames(model, root) == "a,b,c,d");
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex child = model.index(i, 0, root);
        CHECK(child.row() == i);
        CHECK(model.parent(child) == root);
    }
    CHECK(model.parent(g).row() == 1);
    CHECK(str(model.name(model.parent(g))) == "b");
    CHECK(!model.index(model.rowCount(root), 0, root).isValid());
}

TEST_CASE("Size getters return 0 for an invalid index")
{
    const TreeModel model;
    CHECK(model.fullSize(UModelIndex()) == 0);
    CHECK(model.headerSize(UModelIndex()) == 0);
    CHECK(model.bodySize(UModelIndex()) == 0);
    CHECK(model.tailSize(UModelIndex()) == 0);
}

TEST_CASE("A line added to an info gets one line break before it, never two")
{
    TreeModel model;
    const UModelIndex item = add(model, "item", UModelIndex());
    model.addInfoLine(item, UString("First"));
    CHECK(str(model.info(item)) == "First");
    model.addInfoLine(item, UString("Second"));
    CHECK(str(model.info(item)) == "First\nSecond");
    // An info can end in a line break, as the reset vector lines of a volume top file do
    model.addInfo(item, UString("\n"));
    model.addInfoLine(item, UString("Third"));
    CHECK(str(model.info(item)) == "First\nSecond\nThird");
}

#if defined(UNIT_TESTS_QTTEST)
static std::vector<std::string> testerFailures;

static void collectTesterFailures(QtMsgType type, const QMessageLogContext & context, const QString & message)
{
    if (type != QtDebugMsg && type != QtInfoMsg && context.category && !strcmp(context.category, "qt.modeltest"))
        testerFailures.push_back(message.toStdString());
}

TEST_CASE("Qt's model tester accepts the signals of every insertion mode")
{
    // The tester rechecks the whole model on every signal, which is fine for a model this small
    testerFailures.clear();
    qInstallMessageHandler(collectTesterFailures);
    {
        TreeModel model;
        const QAbstractItemModelTester tester(&model, QAbstractItemModelTester::FailureReportingMode::Warning);
        const UModelIndex root = add(model, "root", UModelIndex());
        const UModelIndex c = add(model, "c", root);
        add(model, "a", root, CREATE_MODE_PREPEND);
        add(model, "b", c, CREATE_MODE_BEFORE);
        add(model, "d", c, CREATE_MODE_AFTER);
        add(model, "e", root);
        CHECK(childNames(model, root) == "a,b,c,d,e");
    }
    qInstallMessageHandler(nullptr);
    CHECK(testerFailures.empty());
    if (!testerFailures.empty())
        MESSAGE(testerFailures[0]);
}
#endif
