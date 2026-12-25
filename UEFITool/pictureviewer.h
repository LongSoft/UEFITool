/* pictureviewer.h

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The window that shows a picture.
 */

#ifndef PICTUREVIEWER_H
#define PICTUREVIEWER_H

#include <QDialog>

#include "../common/treemodel.h"

class QLabel;

// Shows the picture that an item is or has as its body. Nothing is read of it before that
class PictureViewer : public QDialog {
    Q_OBJECT

public:
    explicit PictureViewer(QWidget* parent = 0);

    static bool holdsPicture(const UModelIndex & index);
    void showPicture(const UModelIndex & index);

private:
    QLabel* picture;
};

#endif // PICTUREVIEWER_H
