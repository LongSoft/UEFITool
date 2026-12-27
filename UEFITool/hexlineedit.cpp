/* hexlineedit.cpp

 Copyright (c) 2014, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "hexlineedit.h"

#if QT_VERSION_MAJOR >= 6
#include <QRegularExpression>
#else
#include <QRegExp>
#endif

HexLineEdit::HexLineEdit(QWidget* parent) : QLineEdit(parent)
{
    m_editAsGuid = false;
}

HexLineEdit::HexLineEdit(const QString & contents, QWidget* parent) : QLineEdit(contents, parent)
{
    m_editAsGuid = false;
}

HexLineEdit::~HexLineEdit() { }

void HexLineEdit::keyPressEvent(QKeyEvent* event)
{
    const bool isBackspace = event->key() == Qt::Key_Backspace;
    if (m_editAsGuid && (event == QKeySequence::Delete || isBackspace)) {
        eraseDigits(isBackspace);
        return;
    }
    if (event == QKeySequence::Paste) {
        insert(patternOf(QApplication::clipboard()->text()));
        return;
    }

    // Call original event handler
    QLineEdit::keyPressEvent(event);
}

// A GUID keeps its length, so an erased digit becomes a dot, which stands for any digit
void HexLineEdit::eraseDigits(const bool isBackspace)
{
    int first = selectionStart();
    int count = selectedText().length();
    if (count == 0) {
        if (isBackspace && cursorPosition() == 0)
            return;
        if (isBackspace)
            cursorBackward(false);
        first = cursorPosition();
        count = 1;
    }

    QString digits = text();
    const int end = qMin(first + count, (int)digits.length());
    for (int i = first; i < end; i++) {
        if (digits[i] != QChar('-'))
            digits[i] = QChar('.');
    }
    setCursorPosition(0);
    insert(digits);
    setCursorPosition(first);
}

// The digits of a text such as "0x12, 0x34", with the dots that stand for any digit
QString HexLineEdit::patternOf(QString text)
{
    text.remove(QString("0x"), Qt::CaseInsensitive);
#if QT_VERSION_MAJOR >= 6
    return text.remove(QRegularExpression("[^a-fA-F\\d.]+"));
#else
    return text.remove(QRegExp("[^a-fA-F\\d.]+"));
#endif
}
