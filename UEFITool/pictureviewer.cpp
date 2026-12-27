/* pictureviewer.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 The window that shows a picture.
 */

#include "pictureviewer.h"

#include <QBuffer>
#include <QGuiApplication>
#include <QImageReader>
#include <QLabel>
#include <QMessageBox>
#include <QScreen>
#include <QScrollArea>
#include <QVBoxLayout>

#include "../common/formats/misc/pictures.h"
#include "../common/types.h"
#include "gifreader.h"
#include "jpegreader.h"
#include "pcxreader.h"
#include "tgareader.h"
#include "webpreader.h"

PictureViewer::PictureViewer(QWidget* parent)
    : QDialog(parent, Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint),
      picture(new QLabel())
{
    QScrollArea* const area = new QScrollArea(this);
    picture->setObjectName("picture");
    area->setWidget(picture);
    area->setAlignment(Qt::AlignCenter);
    area->setBackgroundRole(QPalette::Dark); // Pictures with transparent parts are for screens of any color
    QVBoxLayout* const layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(area);
}

// Some boards have a picture in place of the code of a section
bool PictureViewer::holdsPicture(const UModelIndex & index)
{
    const TreeModel* const model = static_cast<const TreeModel*>(index.model());
    UString name;
    ItemInfo info;
    if (model->type(index) == Types::Picture)
        return true;
    return model->type(index) == Types::Section && isPicture(model->body(index), name, info);
}

typedef USTATUS (*PixelReader)(const UByteArray & data, PicturePixels & pixels);

static USTATUS readPixels(const PixelReader read, const QByteArray & data, QImage & image)
{
    PicturePixels pixels;
    const USTATUS status = read(data, pixels);
    if (status != U_SUCCESS)
        return status;
    const int width = (int)pixels.width;
    const int height = (int)pixels.height;
    const int bytesPerLine = width * PICTURE_BYTES_PER_PIXEL;
    const QImage colors(pixels.colors.data(), width, height, bytesPerLine, QImage::Format_RGBA8888);
    image = colors.copy(); // Until here it only points to the pixels
    return U_SUCCESS;
}

// The kinds that Qt can't read in all builds
static PixelReader pixelReaderOf(const QByteArray & data)
{
    if (data.startsWith("GIF8"))
        return readGifPixels;
    if (data.startsWith("RIFF"))
        return readWebpPixels;
    if (data.startsWith("\x0A\x05\x01"))
        return readPcxPixels;
    return data.startsWith("\xFF\xD8") ? readJpegPixels : readTgaPixels; // TGA has nothing to know it by
}

// The formats are known from the parser, so Qt tries no other one of those it can read
static USTATUS readPicture(QByteArray data, QImage & image)
{
    const bool isPng = data.startsWith("\x89PNG");
    if (!isPng && !data.startsWith("BM"))
        return readPixels(pixelReaderOf(data), data, image);
    if (!isPng)
        data = simplifiedBmp(data);
    QBuffer buffer(&data);
    const QByteArray format = isPng ? "png" : "bmp";
    QImageReader reader(&buffer, format);
    reader.setAutoDetectImageFormat(false);
    const QSize size = reader.size();
    if ((qint64)size.width() * size.height() > PICTURE_MAX_PIXELS)
        return U_OUT_OF_MEMORY;
    return reader.read(&image) ? U_SUCCESS : U_INVALID_IMAGE;
}

void PictureViewer::showPicture(const UModelIndex & index)
{
    const TreeModel* const model = static_cast<const TreeModel*>(index.model());
    QImage image;
    const USTATUS status = readPicture(model->body(index), image);
    if (status != U_SUCCESS) {
        QString reason = tr("Its data are damaged, or of a kind that UEFITool doesn't know");
        if (status == U_OUT_OF_MEMORY)
            reason = tr("It has more pixels than UEFITool reads");
        else if (status == U_NOT_IMPLEMENTED)
            reason = tr("It is an animation, or of another kind that UEFITool doesn't show");
        QMessageBox::critical(parentWidget(), tr("Viewing the picture failed"),
                              tr("The picture can't be shown") + "\n" + reason, QMessageBox::Ok);
        return;
    }
    static const QSize MARGIN(4, 4); // Leaves room for the frame, so a small picture has no scroll bars
    static const QSize SMALLEST(320, 240);
    static const double PART_OF_SCREEN = 0.9;
    const QString text = model->text(index);
    const QString name = model->name(index);
    const QString title = text.isEmpty() ? name : name + " | " + text;
    setWindowTitle(tr("Picture: %1").arg(title));
    picture->setPixmap(QPixmap::fromImage(image));
    picture->adjustSize();
    const QSize largest = QGuiApplication::primaryScreen()->availableSize() * PART_OF_SCREEN;
    resize((image.size() + MARGIN).expandedTo(SMALLEST).boundedTo(largest));
    exec();
    picture->clear();
}
