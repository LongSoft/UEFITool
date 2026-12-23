/* builderpanel.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "builderpanel.h"

#include <QApplication>
#include <QClipboard>
#include <QHeaderView>
#include <QMenu>
#include <QShortcut>
#include <QVBoxLayout>

enum PanelColumns { WordColumn, TextColumn };
static const int indentOfCopies = 2; // Characters for each level

BuilderPanel::BuilderPanel(QWidget* parent)
    : QWidget(parent),
      verdict(new QLabel),
      saveButton(new QPushButton(tr("Save image..."))),
      logButton(new QPushButton(tr("Log"))),
      view(new QTreeWidget)
{
    QHBoxLayout* const top = new QHBoxLayout;
    top->addWidget(verdict, 1);
    top->addWidget(saveButton);
    top->addWidget(logButton);
    QVBoxLayout* const rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->addLayout(top);
    rows->addWidget(view);

    connect(saveButton, &QPushButton::clicked, this, &BuilderPanel::saveAsked);
    connect(logButton, &QPushButton::clicked, this, &BuilderPanel::logAsked);
    enableButtons(false, false);
    verdict->setWordWrap(true);
    verdict->setTextFormat(Qt::PlainText); // It can hold names from the image
    view->setHeaderHidden(true);
    view->setColumnCount(TextColumn + 1);
    // Texts are as long as names in images are, so the view scrolls to their ends instead of cutting them
    view->header()->setStretchLastSection(false);
    view->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setRootIsDecorated(false);
    view->setExpandsOnDoubleClick(false); // It goes to an item
    view->setContextMenuPolicy(Qt::CustomContextMenu);

    connect(view, &QTreeWidget::customContextMenuRequested, this, &BuilderPanel::showMenu);
    connect(view, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* line) { askForItem(line); });
    for (const int key : { Qt::Key_Return, Qt::Key_Enter }) {
        QShortcut* const shortcut = new QShortcut(QKeySequence(key), view);
        shortcut->setContext(Qt::WidgetShortcut);
        connect(shortcut, &QShortcut::activated, this, [this]() { askForItem(view->currentItem()); });
    }
}

const ReportLine & BuilderPanel::reportLineOf(const QTreeWidgetItem* line) const
{
    return lines[line->data(WordColumn, Qt::UserRole).toUInt()];
}

// A line for the clipboard, with its cells separated by tabs like the rows of tables
static QString textOf(const ReportLine & line)
{
    return line.text.isEmpty() ? QString(line.word) : line.word + QString("\t") + line.text;
}

QString BuilderPanel::allText() const
{
    QString text = verdict->text() + QString("\n");
    for (size_t i = 0; i < lines.size(); i++)
        text += QString(lines[i].level * indentOfCopies, QChar(' ')) + textOf(lines[i]) + QString("\n");
    return text;
}

void BuilderPanel::setReport(const QString & topLine, const std::vector<ReportLine> & reportLines)
{
    // The report comes anew when the changes are checked, which shouldn't take away the line a user is at
    const QTreeWidgetItem* const current = view->currentItem();
    const QString currentText = current ? textOf(reportLineOf(current)) : QString();

    verdict->setText(topLine);
    view->clear();
    lines = reportLines;
    QList<QTreeWidgetItem*> above; // The newest line of each level
    for (size_t i = 0; i < lines.size(); i++) {
        while (above.size() > lines[i].level)
            above.removeLast();
        QTreeWidgetItem* const line = new QTreeWidgetItem(QStringList() << lines[i].word << lines[i].text);
        line->setData(WordColumn, Qt::UserRole, (uint)i);
        if (above.isEmpty())
            view->addTopLevelItem(line);
        else
            above.last()->addChild(line);
        above.append(line);
        if (lines[i].level == 0) {
            QFont bold = view->font();
            bold.setBold(true);
            line->setFont(WordColumn, bold);
            line->setFirstColumnSpanned(true);
        }
        if (textOf(lines[i]) == currentText)
            view->setCurrentItem(line);
    }
    view->expandAll();
}

void BuilderPanel::enableButtons(const bool canSave, const bool hasLog)
{
    saveButton->setEnabled(canSave);
    logButton->setEnabled(hasLog);
}

// The report can come anew while the menu is open, so nothing is asked from its lines after that
void BuilderPanel::showMenu(const QPoint & place)
{
    const QTreeWidgetItem* const line = view->itemAt(place);
    const QString all = allText();
    QMenu menu;
    if (line) {
        const QString text = textOf(reportLineOf(line));
        const UINT32 change = reportLineOf(line).change;
        if (change != 0) {
            QAction* const takeBack = menu.addAction(tr("&Take back this change"));
            connect(takeBack, &QAction::triggered, this, [this, change]() { emit takeBackAsked(change); });
            menu.addSeparator();
        }
        QAction* const copy = menu.addAction(tr("&Copy"));
        connect(copy, &QAction::triggered, this, [text]() { QApplication::clipboard()->setText(text); });
    }
    QAction* const copyAll = menu.addAction(tr("Copy &all"));
    connect(copyAll, &QAction::triggered, this, [all]() { QApplication::clipboard()->setText(all); });
    menu.exec(view->viewport()->mapToGlobal(place));
}

void BuilderPanel::askForItem(const QTreeWidgetItem* line)
{
    if (line && reportLineOf(line).index.isValid())
        emit itemAsked(reportLineOf(line).index, reportLineOf(line).change);
}
