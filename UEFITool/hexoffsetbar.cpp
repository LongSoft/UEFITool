/* hexoffsetbar.cpp

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#include "hexoffsetbar.h"

#include <QHBoxLayout>
#include <QHexView/qhexview.h>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>

#include "../common/basetypes.h"

static const int shownDigits = 8; // Of the offset, as the offsets of the hex view have
static const int hexBase = 16;

// Reads an offset in hex, also with a 0x in front or an h behind it. One with a sign counts from the cursor
static bool parseOffset(const QString & text, const qint64 cursorOffset, qint64 & result)
{
    QString digits = text.trimmed();
    const bool isForward = digits.startsWith(QChar('+'));
    const bool isBackward = digits.startsWith(QChar('-'));
    if (isForward || isBackward)
        digits = digits.mid(1).trimmed();
    if (digits.endsWith(QChar('h'), Qt::CaseInsensitive))
        digits.chop(1);
    bool isNumber = false;
    result = (qint64)digits.toUInt(&isNumber, hexBase);
    if (isBackward)
        result = cursorOffset - result;
    else if (isForward)
        result = cursorOffset + result;
    return isNumber;
}

HexOffsetBar::HexOffsetBar(QHexView* view, QWidget* parent)
    : QWidget(parent),
      hexView(view),
      offset(new QLineEdit(this)),
      problem(new QLabel(this))
{
    QLabel* label = new QLabel(tr("Go to:"), this);
    offset->setPlaceholderText(tr("Offset"));
    offset->setToolTip(tr("Offset in hex, +10 and -10 count from the cursor (Enter)"));
    offset->setMinimumWidth((shownDigits + 2) * fontMetrics().averageCharWidth());
    label->setBuddy(offset);

    QHBoxLayout* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 2, 0, 2);
    layout->setSpacing(4);
    layout->addWidget(label);
    layout->addWidget(offset, 1);
    layout->addWidget(problem);

    connect(offset, SIGNAL(textChanged(QString)), this, SLOT(clearProblem()));
    offset->installEventFilter(this);
    connect(hexView->hexDocument(), SIGNAL(reset()), this, SLOT(clearProblem())); // Other data
    hexView->installEventFilter(this);
    clearProblem();
}

void HexOffsetBar::activate()
{
    offset->setFocus(Qt::ShortcutFocusReason);
    offset->selectAll();
}

void HexOffsetBar::clearProblem()
{
    showProblem(QString());
}

// Takes no room in a narrow window while there is nothing to say
void HexOffsetBar::showProblem(const QString & text)
{
    problem->setText(text);
    problem->setVisible(!text.isEmpty());
}

void HexOffsetBar::goToOffset()
{
    if (offset->text().trimmed().isEmpty())
        return;
    const qint64 length = hexView->hexDocument()->length();
    qint64 target = 0;
    if (!parseOffset(offset->text(), hexView->hexCursor()->offset(), target)) {
        showProblem(tr("Not a hex offset"));
        return;
    }
    if (target >= 0 && target < length) {
        hexView->hexCursor()->move(target);
        clearProblem();
        return;
    }
    if (length > 0)
        showProblem(tr("Last offset is %1h").arg(QString::number(length - 1, hexBase).toUpper()));
    else
        showProblem(tr("No data"));
}

// Takes the keys of its field, and the shortcut for an offset while the hex view has the focus, which else selects
// the item at a base
bool HexOffsetBar::eventFilter(QObject* watched, QEvent* event)
{
    const bool isKey = event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride;
    if (!isKey)
        return QWidget::eventFilter(watched, event);

    QKeyEvent* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_G && key->modifiers() == Qt::ControlModifier) {
        if (event->type() == QEvent::KeyPress)
            activate();
        event->accept();
        return true;
    }
    if (watched != offset || event->type() != QEvent::KeyPress)
        return QWidget::eventFilter(watched, event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        goToOffset();
        return true;
    }
    if (key->key() == Qt::Key_Escape) {
        hexView->setFocus();
        return true;
    }
    return QWidget::eventFilter(watched, event);
}
