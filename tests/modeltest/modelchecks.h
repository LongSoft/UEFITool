/* modelchecks.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Checks of a TreeModel for the consistency Qt views rely on, shared by uefitool_modeltest and the Qt build of
 uefitool_snapshot, which runs them on the parse it dumps. QAbstractItemModelTester rechecks the whole tree on
 every model signal, which is quadratic while the parser adds items one by one, so it walks the finished tree,
 and the signals sent during parsing get lighter checks here.
 */

#ifndef MODELCHECKS_H
#define MODELCHECKS_H

#include <cstring>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include <QAbstractItemModelTester>

#include "../../common/treemodel.h"

// Made before the parse, so it sees the signals the parser sends; result() then walks the finished tree. The
// model must outlive it
class ModelChecks {
public:
    explicit ModelChecks(TreeModel & treeModel)
        : model(treeModel),
          layoutChanges(0),
          rowsBefore(-1),
          itemBefore(nullptr),
          itemAfter(nullptr)
    {
        failures().clear();
        QObject::connect(&model, &QAbstractItemModel::dataChanged,
                         [](const QModelIndex & tl, const QModelIndex & br) {
                             if (!tl.isValid() || !br.isValid())
                                 failures().push_back("dataChanged() with an invalid index");
                             else if (tl.parent() != br.parent())
                                 failures().push_back("dataChanged() range corners have different parents");
                             else if (tl.row() > br.row() || tl.column() > br.column())
                                 failures().push_back("dataChanged() range is inverted");
                         });
        QObject::connect(&model, &QAbstractItemModel::layoutAboutToBeChanged, [this]() { layoutChanges++; });
        QObject::connect(&model, &QAbstractItemModel::layoutChanged, [this]() {
            if (--layoutChanges < 0)
                failures().push_back("layoutChanged() without layoutAboutToBeChanged()");
        });
        // Every insertion adds exactly the announced rows between the items that were around them,
        // the way Qt's tester checks it
        QObject::connect(&model, &QAbstractItemModel::rowsAboutToBeInserted,
                         [this](const QModelIndex & parent, int first, int) {
                             rowsBefore = model.rowCount(parent);
                             itemBefore =
                                 first > 0 ? model.index(first - 1, 0, parent).internalPointer() : nullptr;
                             itemAfter =
                                 first < rowsBefore ? model.index(first, 0, parent).internalPointer() : nullptr;
                         });
        QObject::connect(
            &model, &QAbstractItemModel::rowsInserted, [this](const QModelIndex & parent, int first, int last) {
                const int rows = model.rowCount(parent);
                if (rowsBefore < 0 || rows != rowsBefore + last - first + 1)
                    failures().push_back("rowsInserted() doesn't match the change in the row count");
                else if ((first > 0 && model.index(first - 1, 0, parent).internalPointer() != itemBefore)
                         || (last + 1 < rows && model.index(last + 1, 0, parent).internalPointer() != itemAfter))
                    failures().push_back("rowsInserted() rows aren't where they were announced");
                rowsBefore = -1;
            });
    }

    // The failures, distinct messages only, as a broken model tends to repeat the same failure for every item
    std::string result()
    {
        if (layoutChanges > 0)
            failures().push_back("layoutAboutToBeChanged() without layoutChanged()");
        qInstallMessageHandler(collectFailures);
        const QAbstractItemModelTester walker(&model, QAbstractItemModelTester::FailureReportingMode::Warning);
        qInstallMessageHandler(nullptr);

        std::ostringstream out;
        out << "# uefitool_modeltest v1\n# failures=" << failures().size() << '\n';
        std::set<std::string> shown;
        for (size_t i = 0; i < failures().size(); i++) {
            if (shown.insert(failures()[i]).second)
                out << failures()[i] << '\n';
        }
        return out.str();
    }

private:
    // One list, as the tester reports through a message handler, which can't carry an object
    static std::vector<std::string> & failures()
    {
        static std::vector<std::string> list;
        return list;
    }

    // In warning mode the tester reports every failed check as a warning in its own logging category
    static void collectFailures(QtMsgType type, const QMessageLogContext & context, const QString & message)
    {
        if (type != QtDebugMsg
            && type != QtInfoMsg
            && context.category
            && !strcmp(context.category, "qt.modeltest"))
            failures().push_back(message.toStdString());
    }

    TreeModel & model;
    int layoutChanges;
    int rowsBefore;
    void* itemBefore;
    void* itemAfter;
};

#endif // MODELCHECKS_H
