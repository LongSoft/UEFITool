/* builderpanel.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

What changes to the image lead to, for the Builder tab.
*/

#ifndef BUILDERPANEL_H
#define BUILDERPANEL_H

#include <QLabel>
#include <QPushButton>
#include <QStandardItemModel>
#include <QTreeView>
#include <QWidget>

#include <vector>

#include "../common/buildreport.h"

// The contents of the Builder tab: whether the changes can be saved, what they are, and what they lead to
class BuilderPanel : public QWidget {
    Q_OBJECT

public:
    explicit BuilderPanel(QWidget* parent = NULL);
    // The items of the lines have to stay until the next report
    void setReport(const QString & topLine, const std::vector<ReportLine> & reportLines);
    void enableButtons(const bool canSave, const bool hasLog);

signals:
    void saveAsked();
    void logAsked();
    // An item of the engine's tree, and the number of the change the line is about, or 0
    void itemAsked(const QModelIndex & index, const UINT32 change);
    void takeBackAsked(const UINT32 change);

private slots:
    void showMenu(const QPoint & place);
    void askForItem(const QModelIndex & line);

private:
    QLabel* verdict;
    QPushButton* saveButton;
    QPushButton* logButton;
    QTreeView* view;
    QStandardItemModel* model;
    std::vector<ReportLine> lines; // Every line of the view knows its place in them

    const ReportLine & reportLineOf(const QModelIndex & line) const;
    QString allText() const;
};

#endif // BUILDERPANEL_H
