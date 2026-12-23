/* hexsearchbar.cpp

  Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#include "hexsearchbar.h"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHexView/qhexview.h>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QStyleOptionComboBox>
#include <QToolButton>

#include "../common/basetypes.h"
#include "hexbars.h"

// In the order of the list, which starts with the first one
enum SearchKinds { SearchHex, SearchText };

static const uchar wholeByte = 0xFF;
static const uchar halfByte = 0x0F;      // What one hex digit tells
static const int minimumCharacters = 12; // Of the pattern that can be seen in a narrow window
static const int textMargin = 1;         // Of the text of a list in its field, as QCommonStyle draws it
static const uchar anyCase = 0xDF;       // The bit that tells small letters from capital ones is left out

// A text as an image holds it, in one or in two bytes for each character
static HexSearchPattern textPattern(const QString & text, const bool isUnicode, const bool isCaseSensitive)
{
    HexSearchPattern result;
    for (int i = 0; i < text.length(); i++) {
        const ushort character = text.at(i).unicode();
        const uchar low = (uchar)character;
        const uchar high = (uchar)(character >> 8);
        if (!isUnicode && high != 0)
            return HexSearchPattern();
        const uchar capital = low & anyCase;
        const bool isLetter = high == 0 && capital >= 'A' && capital <= 'Z';
        HexSearchByte byte = { low, wholeByte };
        if (isLetter && !isCaseSensitive) {
            byte.value = capital;
            byte.mask = anyCase;
        }
        result.append(byte);
        if (isUnicode) {
            const HexSearchByte highByte = { high, wholeByte };
            result.append(highByte);
        }
    }
    return result;
}

// Hex digits with a point for any one, as in the search of the tree, and spaces between them. Empty when there is
// half a byte or something else
static HexSearchPattern hexPattern(const QString & text)
{
    HexSearchPattern result;
    bool isHalf = false;
    for (int i = 0; i < text.length(); i++) {
        const QChar character = text.at(i);
        if (character.isSpace())
            continue;
        bool isDigit = false;
        uchar value = (uchar)QString(character).toUInt(&isDigit, 16);
        uchar mask = halfByte;
        if (character == QChar('.')) {
            value = 0;
            mask = 0;
        }
        else if (!isDigit) {
            return HexSearchPattern();
        }
        if (isHalf) {
            result.last().value |= value;
            result.last().mask |= mask;
        }
        else {
            const HexSearchByte byte = { (uchar)(value << 4), (uchar)(mask << 4) };
            result.append(byte);
        }
        isHalf = !isHalf;
    }
    return isHalf ? HexSearchPattern() : result;
}

static bool isMatch(const QByteArray & data, const qint64 offset, const HexSearchPattern & pattern)
{
    const char* bytes = data.constData() + offset;
    for (int i = 0; i < pattern.size(); i++) {
        if (((uchar)bytes[i] & pattern[i].mask) != pattern[i].value)
            return false;
    }
    return true;
}

// The first match from the offset on, or the last one up to it. Goes on at the other end of the data
static qint64 findPattern(const QByteArray & data, const HexSearchPattern & pattern, const qint64 from,
                          const bool backward)
{
    const qint64 count = (qint64)data.size() - pattern.size() + 1;
    if (pattern.isEmpty() || count <= 0)
        return -1;
    qint64 offset = qBound((qint64)0, from, count - 1);
    if (!backward && from >= count)
        offset = 0;
    else if (backward && from < 0)
        offset = count - 1;
    for (qint64 i = 0; i < count; i++) {
        if (isMatch(data, offset, pattern))
            return offset;
        offset += backward ? -1 : 1;
        if (offset < 0)
            offset = count - 1;
        else if (offset == count)
            offset = 0;
    }
    return -1;
}

HexSearchBar::HexSearchBar(QHexView* view, QGridLayout* rows, const int row)
    : QObject(rows->parentWidget()),
      hexView(view),
      pattern(new QLineEdit(rows->parentWidget())),
      kind(new QComboBox(rows->parentWidget())),
      matchCase(new QToolButton(rows->parentWidget())),
      problem(new QLabel(rows->parentWidget())),
      foundOffset(-1)
{
    kind->addItem(tr("Hex"));
    kind->addItem(tr("Text"));
    pattern->setObjectName("hexPattern");
    problem->setObjectName("hexPatternProblem");
    pattern->setClearButtonEnabled(true);
    pattern->setMinimumWidth(minimumCharacters * pattern->fontMetrics().averageCharWidth());
    matchCase->setText("Aa");
    matchCase->setCheckable(true);
    matchCase->setToolTip(tr("Match case"));
    QToolButton* previous = new QToolButton(rows->parentWidget());
    previous->setObjectName("hexPrevious");
    previous->setArrowType(Qt::UpArrow);
    previous->setToolTip(tr("Previous match (Shift+Enter)"));
    QToolButton* next = new QToolButton(rows->parentWidget());
    next->setObjectName("hexNext");
    next->setArrowType(Qt::DownArrow);
    next->setToolTip(tr("Next match (Enter)"));

    QHBoxLayout* buttons = new QHBoxLayout();
    buttons->setSpacing(rows->horizontalSpacing());
    buttons->addWidget(previous);
    buttons->addWidget(next);
    // The button keeps its place when another row needs more room there
    QHBoxLayout* rest = new QHBoxLayout();
    rest->setSpacing(rows->horizontalSpacing());
    rest->addWidget(matchCase);
    rest->addWidget(problem);
    rest->addStretch(1);
    rows->addWidget(kind, row, HexBarKind);
    rows->addWidget(pattern, row, HexBarField);
    rows->addLayout(buttons, row, HexBarButtons);
    rows->addLayout(rest, row, HexBarRest);

    connect(previous, SIGNAL(clicked()), this, SLOT(findPrevious()));
    connect(next, SIGNAL(clicked()), this, SLOT(findNext()));
    connect(pattern, SIGNAL(textChanged(QString)), this, SLOT(updateState()));
    connect(kind, SIGNAL(currentIndexChanged(int)), this, SLOT(updateState()));
    connect(hexView->hexDocument(), SIGNAL(reset()), this, SLOT(updateState())); // Other data
    pattern->installEventFilter(this);
    hexView->installEventFilter(this);
    updateState();
}

// How far the text of the list is from the left side of its cell, for the texts of the rows below. Styles draw the
// text a little inside its field, and some let the list stick out of its cell
int HexSearchBar::textIndent() const
{
    QStyleOptionComboBox option;
    option.initFrom(kind);
    option.rect = QRect(QPoint(), kind->sizeHint());
    option.subControls = QStyle::SC_All;
    const QStyle* style = kind->style();
    const QRect field = style->subControlRect(QStyle::CC_ComboBox, &option, QStyle::SC_ComboBoxEditField, kind);
    const QRect cell = style->subElementRect(QStyle::SE_ComboBoxLayoutItem, &option, kind);
    return qMax(0, field.left() + textMargin - cell.left());
}

void HexSearchBar::activate()
{
    pattern->setFocus(Qt::ShortcutFocusReason);
    pattern->selectAll();
}

void HexSearchBar::findNext()
{
    find(false);
}

void HexSearchBar::findPrevious()
{
    find(true);
}

void HexSearchBar::updateState()
{
    const bool isHex = kind->currentIndex() == SearchHex;
    matchCase->setDisabled(isHex);
    const QString hint = isHex ? tr("Find bytes, .. is any byte") : tr("Find text, ASCII or Unicode");
    pattern->setPlaceholderText(hint);
    showProblem(QString());
    foundOffset = -1;
}

// Takes no room in a narrow window while there is nothing to say
void HexSearchBar::showProblem(const QString & text)
{
    problem->setText(text);
    problem->setVisible(!text.isEmpty());
}

QVector<HexSearchPattern> HexSearchBar::patterns() const
{
    QVector<HexSearchPattern> result;
    if (kind->currentIndex() == SearchHex) {
        result.append(hexPattern(pattern->text()));
        return result;
    }
    result.append(textPattern(pattern->text(), false, matchCase->isChecked()));
    result.append(textPattern(pattern->text(), true, matchCase->isChecked()));
    return result;
}

// The nearest match of any pattern in the direction of the search, from behind the last match. Another pattern can
// match at the same place again, as one does that goes on where the last one ended
void HexSearchBar::find(const bool backward)
{
    if (pattern->text().isEmpty())
        return;
    const QByteArray data = hexView->hexDocument()->read(0, (int)hexView->hexDocument()->length());
    QHexCursor* cursor = hexView->hexCursor();
    const qint64 start = cursor->hasSelection() ? cursor->selectionStartOffset() : cursor->offset();
    qint64 from = start;
    if (backward)
        from = start - 1;
    else if (start == foundOffset)
        from = start + 1;

    const QVector<HexSearchPattern> wanted = patterns();
    bool isUsable = false;
    qint64 found = -1;
    qint64 foundDistance = 0;
    int foundSize = 0;
    for (int i = 0; i < wanted.size(); i++) {
        isUsable = isUsable || !wanted[i].isEmpty();
        const qint64 offset = findPattern(data, wanted[i], from, backward);
        if (offset < 0)
            continue;
        qint64 distance = backward ? from - offset : offset - from;
        if (distance < 0)
            distance += data.size(); // Found behind the end of the data
        if (found >= 0 && distance >= foundDistance)
            continue;
        found = offset;
        foundDistance = distance;
        foundSize = wanted[i].size();
    }
    if (!isUsable) {
        showProblem(tr("Not whole hex bytes"));
        return;
    }
    foundOffset = found;
    if (found < 0) {
        showProblem(tr("Not found"));
        return;
    }
    cursor->move(found);
    cursor->selectSize(foundSize);
    showProblem(QString());
}

// Takes the keys of the search in its field, and the search shortcut while the hex view has the focus, which else
// opens the search in the tree
bool HexSearchBar::eventFilter(QObject* watched, QEvent* event)
{
    const bool isKey = event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride;
    if (!isKey)
        return QObject::eventFilter(watched, event);

    QKeyEvent* key = static_cast<QKeyEvent*>(event);
    if (key->matches(QKeySequence::Find)) {
        if (event->type() == QEvent::KeyPress)
            activate();
        event->accept();
        return true;
    }
    if (watched != pattern || event->type() != QEvent::KeyPress)
        return QObject::eventFilter(watched, event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
        find((key->modifiers() & Qt::ShiftModifier) != 0);
        return true;
    }
    if (key->key() == Qt::Key_Escape) {
        hexView->setFocus();
        return true;
    }
    return QObject::eventFilter(watched, event);
}
