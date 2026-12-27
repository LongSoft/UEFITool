// What UEFITool's window shows for some items of an image, for gui_probe.cpp. gallery.py picks the items, and
// makes a page of what this tells.
//
// Each line of the file of stops is NUMBER PATH, and a tab with the text of a message of the item if it has one. A
// first line "brute" asks for a brute-force search. Each stop prints a line "card " with JSON, and leaves
// NUMBER-tree.png and NUMBER-info.png, and a file for each way to extract the item.
#ifndef GUI_GALLERY_H
#define GUI_GALLERY_H

#include <QtWidgets>
#include <functional>
#include "gui_steps.h"

static const int DIALOG_MS = 10;
static const int TREE_HEIGHT = 660; // Some 40 lines, with the item in the middle

class Gallery {
public:
    Gallery(UEFITool & toolWindow, const QString & outFolder) : window(toolWindow), folder(outFolder)
    {
        for (int column = 0; column < TreeColumns::Text; column++)
            startWidths << tree()->columnWidth(column);
        // The line under the pointer is drawn lighter, and where the pointer is differs from run to run
        tree()->viewport()->setAttribute(Qt::WA_Hover, false);
    }

    bool goTo(const QString & stopsFile)
    {
        QFile file(stopsFile);
        if (!file.open(QFile::ReadOnly | QFile::Text))
            return false;
        QStringList stops = QString::fromUtf8(file.readAll()).split('\n');
        if (stops.first() == "brute") {
            stops.removeFirst();
            action("actionBruteForce")->trigger();
            wait(SETTLE_MS);
        }
        for (const QString & stop : stops) {
            if (!stop.isEmpty())
                tellCard(stop.section('\t', 0, 0).section(' ', 0, 0), stop.section('\t', 0, 0).section(' ', 1),
                         stop.section('\t', 1));
        }
        return true;
    }

private:
    UEFITool & window;
    const QString folder;
    QList<int> startWidths;

    QAction* action(const char* name) const { return window.findChild<QAction*>(name); }
    QTreeView* tree() const { return window.findChild<QTreeView*>("structureTreeView"); }

    QModelIndex itemAt(const QString & path) const
    {
        QModelIndex index;
        for (const QString & row : path.split('.')) {
            index = tree()->model()->index(row.toInt(), 0, index);
            if (!index.isValid())
                break;
        }
        return index;
    }

    void tellCard(const QString & number, const QString & path, const QString & message) const
    {
        // A picture shows nothing of the items visited before
        for (int column = 0; column < startWidths.size(); column++)
            tree()->setColumnWidth(column, startWidths[column]);
        tree()->collapseAll();
        QJsonObject card;
        card["number"] = number.toInt();
        card["path"] = path;
        const QModelIndex index = itemAt(path);
        if (index.isValid()) {
            Steps::bringToView(tree(), index);
            tree()->scrollTo(index, QAbstractItemView::PositionAtCenter);
            wait(MENU_MS);
            card["name"] = textIn(index, TreeColumns::Name);
            card["type"] = textIn(index, TreeColumns::Type);
            card["subtype"] = textIn(index, TreeColumns::Subtype);
            card["text"] = textIn(index, TreeColumns::Text);
            card["cut"] = cutColumns(index);
            card["info"] = window.findChild<QPlainTextEdit*>("infoEdit")->toPlainText();
            QJsonArray cutPictures;
            saveTree(folder + "/" + number + "-tree", cutPictures);
            saveInfo(folder + "/" + number + "-info", cutPictures);
            card["cutPictures"] = cutPictures;
            card["menu"] = menuEntries(index);
            tellBytes(card, folder + "/" + number);
            QJsonObject elsewhere;
            if (!message.isEmpty() && !leadsBack(message, path, elsewhere))
                card["messageElsewhere"] = elsewhere;
        }
        say("card " + QString::fromUtf8(QJsonDocument(card).toJson(QJsonDocument::Compact)));
    }

    static QString textIn(const QModelIndex & index, const int column)
    {
        return index.sibling(index.row(), column).data().toString();
    }

    // The columns of the item whose text doesn't fit into the width that the tree starts with. The last one has
    // long texts, and takes what is left
    QJsonArray cutColumns(const QModelIndex & index) const
    {
        QJsonArray cut;
        for (int column = 0; column < TreeColumns::Text; column++) {
            const QModelIndex cell = index.sibling(index.row(), column);
            if (!tree()->isColumnHidden(column)
                && tree()->sizeHintForIndex(cell).width() > tree()->visualRect(cell).width())
                cut << tree()->model()->headerData(column, Qt::Horizontal).toString();
        }
        return cut;
    }

    // The lines around the item, as wide as all columns need, so that no text is cut
    void saveTree(const QString & name, QJsonArray & cutPictures) const
    {
        QTreeView* const view = tree();
        QHeaderView* const header = view->header();
        const QSize oldSize = view->size();
        header->setStretchLastSection(false);
        // The width of a column follows the lines in view, so these come first
        view->resize(oldSize.width(), TREE_HEIGHT);
        QApplication::processEvents();
        view->scrollTo(view->currentIndex(), QAbstractItemView::PositionAtCenter);
        for (int column = 0; column <= TreeColumns::Text; column++)
            view->resizeColumnToContents(column);
        view->resize(header->length() + 2 * view->frameWidth() + view->verticalScrollBar()->sizeHint().width(),
                     TREE_HEIGHT);
        QApplication::processEvents();
        view->scrollTo(view->currentIndex(), QAbstractItemView::PositionAtCenter);
        if (view->horizontalScrollBar()->maximum() > 0)
            cutPictures << "tree";
        save(view, name);
        header->setStretchLastSection(true);
        view->resize(oldSize);
        QApplication::processEvents();
        // The menu opens at the line, which has to be in view for that
        view->scrollTo(view->currentIndex(), QAbstractItemView::PositionAtCenter);
    }

    // The panel scrolls, so a copy of it shows the text at its whole size
    void saveInfo(const QString & name, QJsonArray & cutPictures) const
    {
        const QPlainTextEdit* const info = window.findChild<QPlainTextEdit*>("infoEdit");
        QPlainTextEdit whole;
        whole.setAttribute(Qt::WA_DontShowOnScreen);
        whole.setFont(info->font());
        whole.setPalette(info->palette());
        whole.setLineWrapMode(QPlainTextEdit::NoWrap);
        // They would take the room that is just enough for the text
        whole.setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        whole.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        whole.setPlainText(info->toPlainText());
        const QFontMetricsF metrics(whole.font());
        double width = 0;
        for (const QString & line : info->toPlainText().split('\n'))
            width = qMax(width, metrics.horizontalAdvance(line));
        // One character more than the text has, as the widget rounds in its own way
        const double around = 2 * (whole.frameWidth() + whole.document()->documentMargin());
        int height = qCeil(whole.blockCount() * metrics.lineSpacing() + around);
        const int wholeWidth = qCeil(width + metrics.averageCharWidth() + around);
        whole.resize(wholeWidth, height);
        whole.show();
        wait(DIALOG_MS);
        for (int i = 0; i < whole.blockCount() && whole.verticalScrollBar()->maximum() > 0; i++) {
            height += qCeil(metrics.lineSpacing());
            whole.resize(wholeWidth, height);
            QApplication::processEvents();
        }
        if (whole.verticalScrollBar()->maximum() > 0 || whole.horizontalScrollBar()->maximum() > 0)
            cutPictures << "information";
        save(&whole, name);
    }

    QJsonArray menuEntries(const QModelIndex & index) const
    {
        QJsonArray entries;
        // The menu waits for the user, so a timer reads and closes it as soon as it is open
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&entries, &timer]() {
            QMenu* const menu = openedMenu();
            if (!menu)
                return;
            timer.stop();
            for (const QAction* entry : Steps::enabledIn(menu->actions()))
                entries << Steps::entryText(entry);
            menu->close();
        });
        timer.start(DIALOG_MS);
        const QPoint place = Steps::placeOf(tree(), index);
        QContextMenuEvent event(QContextMenuEvent::Mouse, place, tree()->viewport()->mapToGlobal(place));
        QApplication::sendEvent(tree()->viewport(), &event);
        wait(2 * DIALOG_MS);
        return entries;
    }

    // Triggers an action, and does something with the dialog it opens, which has to close it
    static void withDialog(QAction* const opener, const std::function<void(QWidget*)> & use)
    {
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&timer, &use]() {
            QWidget* const dialog = QApplication::activeModalWidget();
            if (!dialog)
                return;
            timer.stop();
            use(dialog);
        });
        timer.start(DIALOG_MS);
        opener->trigger();
    }

    // Extracts the item as a user would, and looks whether the hex view shows the bytes that were extracted
    void tellBytes(QJsonObject & card, const QString & name) const
    {
        const struct {
            const char* part;
            const char* extract;
            const char* view;
        } parts[] = {
            { "as is", "actionExtract", "actionHexView" },
            { "body", "actionExtractBody", "actionBodyHexView" },
            { "uncompressed", "actionExtractUncompressed", "actionUncompressedHexView" },
        };
        QJsonObject files;
        QJsonObject views;
        for (const auto & part : parts) {
            const QString file = name + "-" + QString(part.part).remove(' ') + ".bin";
            QFile::remove(file);
            if (action(part.extract)->isEnabled()) {
                withDialog(action(part.extract), [&file](QWidget* dialog) { saveInto(dialog, file); });
                files[part.part] = file;
            }
            if (action(part.view)->isEnabled()) {
                QByteArray shown;
                withDialog(action(part.view), [&shown](QWidget* dialog) {
                    const QHexView* const view = dialog->findChild<QHexView*>();
                    if (view)
                        shown = view->hexDocument()->read(0, (int)view->hexDocument()->length());
                    dialog->close();
                });
                QFile extracted(file);
                views[part.part] = extracted.open(QFile::ReadOnly) && extracted.readAll() == shown;
            }
        }
        card["extracted"] = files;
        card["hex"] = views;
    }

    // Anything but a dialog for files tells why the item can't be extracted, and leaves no file
    static void saveInto(QWidget* const dialog, const QString & file)
    {
        QFileDialog* const files = qobject_cast<QFileDialog*>(dialog);
        QLineEdit* const name = files ? files->findChild<QLineEdit*>("fileNameEdit") : nullptr;
        if (!name) {
            dialog->close();
            return;
        }
        name->setText(QFileInfo(file).absoluteFilePath());
        static_cast<QDialog*>(files)->accept();
    }

    // Several items can have a message with the same text
    bool leadsBack(const QString & message, const QString & path, QJsonObject & elsewhere) const
    {
        elsewhere["message"] = message;
        const QListWidget* const list = window.findChild<QListWidget*>("parserMessagesListWidget");
        for (QListWidgetItem* line : list->findItems(message, Qt::MatchExactly)) {
            Steps::bringToView(tree(), tree()->model()->index(0, 0));
            emit const_cast<QListWidget*>(list)->itemDoubleClicked(line);
            const QModelIndex selected = tree()->currentIndex();
            if (Steps::pathOf(selected) == path)
                return true;
            elsewhere["name"] = textIn(selected, TreeColumns::Name);
            elsewhere["path"] = Steps::pathOf(selected);
        }
        return false;
    }
};

#endif // GUI_GALLERY_H
