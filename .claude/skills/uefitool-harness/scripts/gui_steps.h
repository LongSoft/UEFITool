// The steps of a scenario in UEFITool's window, for gui_probe.cpp. guicheck.py has the scenarios.
//
//   open FILE, drop FILE        as a user would, close asks the window to close
//   quit                        asks the program to end, as macOS does
//   select PATH [COLUMN]        selects a line of the tree by its rows, such as 0.0.1, and the cell of a column
//   select-line TEXT            selects the first line of the Builder tab that holds a text
//   double-click-line TEXT      the same with a double click
//   do ACTION                   triggers an action by its object name
//   menu [ENTRY]                opens the right-click menu of the tree, tells its entries, and takes one of them
//   line-menu [ENTRY]           the same in the Builder tab
//   file FILE                   chooses a file in the dialog in front
//   answer BUTTON               presses a button of the dialog in front. "answer close" closes it
//   find PATTERN                searches in the hex view of the dialog in front, or in that of the window
//   go-to OFFSET                goes to an offset there
//   settle                      waits until the changes are checked
//   tell WHAT                   prints the tree, tab, info, dialog, docks, window, action NAME, clipboard or hex,
//                               which is the hint of the search in the hex view, the cursor with what is
//                               selected, the problems, and whether the fields and buttons line up
//   tell room COLUMN TEXT       prints whether a text fits into a column of the tree
//   tell expanded               prints the lines of the tree that are open
//   tell layout                 prints the size of the window, the part of its width that the tree takes, and
//                               the tabs in front
//   tell popup                  prints the entries of the menu that an action opened, and closes it
//   tell status                 prints the text of the status bar
//   tell hashes                 prints the names and the hashes in the window with those of an item
//   tell list NAME              prints the lines of a list or table of messages, by its object name
//   tell recent                 prints the recently opened files of the File menu
//   tell file FILE              prints the lines of a text file
//   list-menu NAME LINE [ENTRY] opens the right-click menu of such a list on a line, counted from 0
//   empty-menu NAME [ENTRY]     the same below its last line
//   hover NAME LINE             moves the mouse over a line of such a list
//   double-click-list NAME LINE clicks twice on a line of such a list
//   page TEXT                   shows a page of the dialog in front
//   type FIELD TEXT             writes into a field of the dialog in front, by its object name
//   key KEYS                    presses keys such as Ctrl+Shift+E in the dialog in front, or in the window
//   copy TEXT                   puts a text into the clipboard
//   await FILE                  waits until another program has written a file
//   tell field FIELD            prints the text of a field of the dialog in front
//   program-extract             makes UEFIExtract the program that opens an image in a new window
//   program FILE                makes another file that program, also one that isn't there
//   tell opened FILE            prints the name of the file that another program was last told to open, and copies
//                               it to FILE. No program is started, the steps take what would open there
//   no-program                  lets the system have no program for files from here on
//   needs-screen WIDTH HEIGHT   ends the scenario here if the screen has less room for a window
//   sweep [keys]                takes every action that isn't gray, from its menu or by its keys, with the same
//                               item selected, and closes what it opens. Prints the gray ones and which keys fail
//   compare FILE FILE           prints whether two files have the same bytes
//   write FILE TEXT             gives a file another content
//   enlarge FILE SIZE           gives a file this many bytes, which take no room on most disks
//   disk-room [BYTES]           lets no file grow above this size, as on a full disk, or ends that. Windows can't,
//                               so it ends the scenario here
//   lock FILE                   makes a file that nobody can read
//   link FILE NEW               gives a file another name
//   damage FILE OFFSET          changes a byte of a file, at an offset in hex digits
//   same-as-list IMAGE LIST SAVED [RISK...]
//                               runs UEFIBuild on an image with a list of changes and these risks allowed, and
//                               prints whether a saved image is the same, or the first offset where it isn't. A
//                               name with spaces is in quotes, here and below
//   same-as-extract IMAGE TREE  runs UEFIExtract on an image, and prints whether an exported tree and its data
//                               file are the same but for the name of the program, or the first line that isn't
//   extracts-as-dump IMAGE      extracts every item of the opened image with each of the three actions for that,
//                               has UEFIExtract dump the image, and prints how many files were compared, and
//                               every one that isn't the same or that only one of the two makes
//   refused-as-list IMAGE LIST [RISK...]
//                               the same where UEFIBuild has to make no image, and prints whether it refuses or
//                               asks, and whether it says the same as the Builder tab
//   press BUTTON                presses a button of the Builder tab
//   raise DOCK                  brings a tab to the front, by its object name
//   hide DOCK                   closes a tab, as the button in its title does
//   picture NAME                saves a picture of the window, or of the dialog in front
//   font SIZE                   gives the window a font of this size
//   dark                        gives the window the colors of a dark desktop
//
// A step that can't be done prints "failed: " and why. Before the first step it prints "has " with the name and
// keys of each action of the window, and "used " with its name whenever one is triggered. The kinds in the
// following lines are the engine's numbers:
//   offers CHANGE | TYPE        the engine takes this change for an item of this type, which the opened image has
//                               or which fills an image alone
//   made CHANGE | TYPE          the change is in an image that UEFIBuild made the same of
//   asked RISK | ANSWER         a question was answered with "no" in the window, was open in UEFIBuild ("not
//                               allowed"), or was answered with "yes" for an image that UEFIBuild made the same of
//   refused REFUSAL             the window and UEFIBuild refused changes with the same words
#ifndef GUI_STEPS_H
#define GUI_STEPS_H

#include <QtWidgets>
#include <csignal>
#include <cstdlib>
#ifndef Q_OS_WIN
#include <sys/resource.h>
#endif
#include "imagechanger.h"
#include "uefitool.h"

// Hands a key to a window as the platform does. Qt exports it for its own tests, and has it in no header
QT_BEGIN_NAMESPACE
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key, Qt::KeyboardModifiers modifiers,
                                    const QString & text, bool isRepeated, ushort count);
QT_END_NAMESPACE

static const int STEP_MS = 30;
static const int CHECK_LIMIT_MS = 60000;
static const int FILE_LIMIT_MS = 5000;
static const char CHECKING[] = "Checking...";
static const QRgb DARK = 0x2D2D2D; // Qt derives the other colors from it
static const char BUILT[] = "built-from-list.bin"; // What UEFIBuild makes
static const char ELSEWHERE[] = "elsewhere";       // The folder it runs in

class Steps {
public:
    Steps(UEFITool & toolWindow, const QString & outFolder, const QStringList & stepLines)
        : window(toolWindow), folder(outFolder), lines(stepLines), next(0), depth(0), isWaiting(false)
    { }
    void start()
    {
        for (const QAction* action : window.findChildren<QAction*>(QRegularExpression("^action"))) {
            const QString name = action->objectName();
            say("has " + name + " | " + action->shortcut().toString(QKeySequence::PortableText));
            QObject::connect(action, &QAction::triggered, &window, [this, name]() {
                used << name;
                say("used " + name);
            });
        }
        QObject::connect(&otherProgram, &QFileDialog::urlSelected, &window,
                         [this](const QUrl & url) { openedFile = url.toLocalFile(); });
        QDesktopServices::setUrlHandler("file", &otherProgram, "urlSelected");
        tellOffersOfTypes();
        goOn();
    }

private:
    friend class Gallery;

    // Takes the files that other programs are to open, and is never shown. Qt gives them only to a class with a
    // slot or signal for them, and of those the static Qt of the releases has this one
    QFileDialog otherProgram;
    QString openedFile;

    UEFITool & window;
    const QString folder;
    const QStringList lines;
    int next;
    int depth; // How many steps are not back yet. One that opened a dialog comes back when it is closed
    QStringList used; // The actions triggered so far
    QByteArray offeredFor; // The image that all changes were told for
    bool isWaiting;

    void goOn() { QTimer::singleShot(STEP_MS, &window, [this]() { tick(); }); }

    // The next step is planned before a step is done, as it goes on in the dialog that one may open. Without a
    // dialog in front a step that isn't back is still at work, such as on parsing an image
    void tick()
    {
        if (isWaiting || (depth > 0 && !QApplication::activeModalWidget())) {
            goOn();
            return;
        }
        if (next >= lines.size()) {
            finish();
            return;
        }
        tellOffersOfNewImage();
        const QString line = lines[next];
        next++;
        say("step " + QString::number(next));
        goOn();
        depth++;
        const QString problem = take(line.section(' ', 0, 0), line.section(' ', 1));
        depth--;
        if (!problem.isEmpty())
            say("failed: " + problem);
    }

    // Lets the window go on, but not the steps
    void pause()
    {
        const bool wasWaiting = isWaiting;
        isWaiting = true;
        wait(2 * STEP_MS);
        isWaiting = wasWaiting;
    }

    // A dialog that is still open keeps the steps below it from coming back, so the program can't end by itself
    void finish()
    {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog) {
            QCoreApplication::exit(0); // Quitting would close the window, which can ask about its changes
            return;
        }
        say("left open: " + dialog->windowTitle());
        say("done");
        std::_Exit(0);
    }

    QTreeView* tree() const { return window.findChild<QTreeView*>("structureTreeView"); }
    QDockWidget* tab() const { return window.findChild<QDockWidget*>("builderMessagesDock"); }
    QAbstractItemView* tabView() const { return tab() ? tab()->findChild<QAbstractItemView*>() : nullptr; }

    const ImageChanger & changer() const { return *window.findChild<ImageChanger*>(); }

    // Every change that the engine takes for any item of a tree, once for each type
    static void tellOffers(const TreeModel & model)
    {
        const BuildSession session(&model);
        QStringList offers;
        for (const QModelIndex & index : below(&model, QModelIndex())) {
            for (int kind = 0; kind <= 0xFF; kind++) {
                const QString offer = QString("offers %1 | ").arg(kind) + itemTypeToUString(model.type(index));
                if (!offers.contains(offer) && session.allows(index, (UINT8)kind))
                    offers << offer;
            }
        }
        for (const QString & offer : offers)
            say(offer);
    }

    void tellOffersOfNewImage()
    {
        if (!changer().takesChanges() || changer().image().bytes == offeredFor)
            return;
        offeredFor = changer().image().bytes;
        tellOffers(changer().image().model);
    }

    // What the engine takes for an item of each type that fills an image. So a type that no scenario has an image
    // with is told as well
    static void tellOffersOfTypes()
    {
        const QByteArray header(8, 'h');
        const QByteArray body(0x38, 'b');
        for (int type = 0; type <= 0xFF; type++) {
            TreeModel model;
            const QModelIndex root = model.addItem(0, Types::Image, Subtypes::UefiImage, QString(), QString(),
                                                   QString(), QByteArray(), header + body, QByteArray());
            model.addItem(0, (UINT8)type, 0, QString(), QString(), QString(), header, body, QByteArray(), root);
            tellOffers(model);
        }
    }

    static QString withoutKey(QString text) { return text.remove('&'); }

    static QString pathOf(const QModelIndex & index)
    {
        QStringList rows;
        for (QModelIndex item = index; item.isValid(); item = item.parent())
            rows.prepend(QString::number(item.row()));
        return rows.join(".");
    }

    // The texts of all columns of a line
    static QString lineText(const QModelIndex & index)
    {
        QStringList texts;
        for (int column = 0; column < index.model()->columnCount(index.parent()); column++)
            texts << index.sibling(index.row(), column).data().toString();
        while (texts.size() > 1 && texts.last().isEmpty())
            texts.removeLast();
        return texts.join(" | ").trimmed();
    }

    static QList<QModelIndex> below(const QAbstractItemModel* model, const QModelIndex & parent)
    {
        QList<QModelIndex> all;
        for (int row = 0; row < model->rowCount(parent); row++) {
            all << model->index(row, 0, parent);
            all << below(model, model->index(row, 0, parent));
        }
        return all;
    }

    static void bringToView(QAbstractItemView* view, const QModelIndex & index)
    {
        view->setCurrentIndex(index);
        view->scrollTo(index);
        QApplication::processEvents();
    }

    static QPoint placeOf(QAbstractItemView* view, const QModelIndex & index)
    {
        return view->visualRect(index).center();
    }

    QString take(const QString & step, const QString & rest)
    {
        if (step == "open")
            window.openImageFile(QFileInfo(rest).absoluteFilePath());
        else if (step == "drop")
            drop(rest);
        else if (step == "close")
            window.close();
        else if (step == "quit")
            quit();
        else if (step == "select")
            return select(rest.section(' ', 0, 0), rest.section(' ', 1).toInt());
        else if (step == "select-line" || step == "double-click-line")
            return selectLine(rest, step != "select-line");
        else if (step == "do")
            return trigger(rest);
        else if (step == "menu")
            return openMenu(tree(), "menu", rest);
        else if (step == "line-menu")
            return openMenu(tabView(), "line-menu", rest);
        else if (step == "list-menu")
            return openListMenu(rest.section(' ', 0, 0), rest.section(' ', 1, 1).toInt(), rest.section(' ', 2));
        else if (step == "empty-menu")
            return openEmptyMenu(rest.section(' ', 0, 0), rest.section(' ', 1));
        else if (step == "hover")
            return hover(rest.section(' ', 0, 0), rest.section(' ', 1).toInt());
        else if (step == "double-click-list")
            return doubleClickList(rest.section(' ', 0, 0), rest.section(' ', 1).toInt());
        else if (step == "page")
            return showPage(rest);
        else if (step == "type")
            return type(rest.section(' ', 0, 0), rest.section(' ', 1));
        else if (step == "key")
            pressKeys(rest);
        else if (step == "sweep")
            sweep(rest == "keys");
        else if (step == "copy")
            QApplication::clipboard()->setText(rest);
        else if (step == "await")
            return await(rest);
        else if (step == "program-extract")
            window.setProgramPath(QString::fromLocal8Bit(qgetenv("UEFIEXTRACT")));
        else if (step == "program")
            window.setProgramPath(QDir::current().absoluteFilePath(rest));
        else if (step == "no-program")
            QDesktopServices::setUrlHandler("file", &otherProgram, "noSuchSlot");
        else if (step == "needs-screen")
            endWithoutRoom(rest.section(' ', 0, 0).toInt(), rest.section(' ', 1).toInt());
        else if (step == "file")
            return chooseFile(rest);
        else if (step == "answer")
            return answer(rest);
        else if (step == "find")
            return enterInHexArea("hexPattern", rest);
        else if (step == "go-to")
            return enterInHexArea("hexOffset", rest);
        else if (step == "settle")
            return settle();
        else if (step == "tell")
            return tell(rest.section(' ', 0, 0), rest.section(' ', 1));
        else if (step == "compare")
            say("compare: " + comparison(rest.section(' ', 0, 0), rest.section(' ', 1)));
        else if (step == "disk-room")
            return limitFiles(rest);
        else if (step == "lock")
            lock(rest);
        else if (step == "link")
            link(QFileInfo(rest.section(' ', 0, 0)).absoluteFilePath(), rest.section(' ', 1));
        else if (step == "damage")
            return damage(rest.section(' ', 0, 0), rest.section(' ', 1).toLongLong(nullptr, 16));
        else if (step == "same-as-list")
            return sameAsList(wordsOf(rest));
        else if (step == "same-as-extract")
            return sameAsExtract(wordsOf(rest));
        else if (step == "extracts-as-dump")
            return extractsAsDump(rest);
        else if (step == "refused-as-list")
            return refusedAsList(wordsOf(rest));
        else if (step == "press")
            return press(tab(), rest);
        else if (step == "raise")
            return raise(rest);
        else if (step == "hide")
            return hide(rest);
        else if (step == "font")
            QApplication::setFont(QFont(QApplication::font().family(), rest.toInt()));
        else if (step == "dark")
            QApplication::setPalette(QPalette(QColor(DARK), QColor(DARK)));
        else if (step == "write")
            return write(rest.section(' ', 0, 0), rest.section(' ', 1));
        else if (step == "enlarge")
            return enlarge(rest.section(' ', 0, 0), rest.section(' ', 1).toLongLong());
        else if (step == "picture")
            savePicture(rest);
        else
            return "there is no such step";
        return QString();
    }

    void drop(const QString & file)
    {
        QMimeData data;
        data.setUrls(QList<QUrl>() << QUrl::fromLocalFile(QFileInfo(file).absoluteFilePath()));
        QDragEnterEvent drag(QPoint(1, 1), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &drag);
        QDropEvent event(QPointF(1, 1), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &event);
    }

    void savePicture(const QString & name)
    {
        QWidget* const dialog = QApplication::activeModalWidget();
        save(dialog ? dialog : &window, folder + "/" + name); // Which adds .png
    }

    static void quit()
    {
        QEvent event(QEvent::Quit);
        QApplication::sendEvent(QCoreApplication::instance(), &event);
    }

    QString select(const QString & path, const int column)
    {
        const QAbstractItemModel* model = tree()->model();
        QModelIndex index;
        for (const QString & row : path.split('.')) {
            index = model ? model->index(row.toInt(), 0, index) : QModelIndex();
            if (!index.isValid())
                return "the tree has no such line";
        }
        bringToView(tree(), index.sibling(index.row(), column));
        return QString();
    }

    QString selectLine(const QString & text, const bool isDoubleClick)
    {
        QAbstractItemView* view = tabView();
        if (!view || !view->model())
            return "the Builder tab has no lines";
        for (const QModelIndex & index : below(view->model(), QModelIndex())) {
            if (!lineText(index).contains(text))
                continue;
            tab()->raise();
            bringToView(view, index);
            if (isDoubleClick)
                doubleClick(view->viewport(), placeOf(view, index));
            return QString();
        }
        return "the Builder tab has no such line";
    }

    // A view takes a double click only behind a first one at the same place
    static void doubleClick(QWidget* widget, const QPoint & place)
    {
        for (const QEvent::Type type :
             { QEvent::MouseButtonPress, QEvent::MouseButtonRelease, QEvent::MouseButtonDblClick,
               QEvent::MouseButtonRelease }) {
            const bool isDown = type != QEvent::MouseButtonRelease;
            QMouseEvent event(type, QPointF(place), QPointF(widget->mapToGlobal(place)), Qt::LeftButton,
                              isDown ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(widget, &event);
        }
    }

    QString trigger(const QString & name)
    {
        QAction* action = window.findChild<QAction*>(name);
        if (!action)
            return "there is no such action";
        if (!action->isEnabled())
            return "it is gray";
        action->trigger();
        return QString();
    }

    static QList<QAction*> enabledIn(const QList<QAction*> & actions)
    {
        QList<QAction*> all;
        for (QAction* action : actions) {
            if (action->isSeparator() || !action->isEnabled())
                continue;
            if (action->menu())
                all << enabledIn(action->menu()->actions());
            else
                all << action;
        }
        return all;
    }

    static QString entryText(const QAction* action)
    {
        return withoutKey(action->text()) + (action->isChecked() ? " [x]" : "");
    }

    QString openMenu(QAbstractItemView* view, const QString & name, const QString & entry)
    {
        if (!view || !view->currentIndex().isValid())
            return "no line is selected";
        return openMenuAt(view, placeOf(view, view->currentIndex()), name, entry);
    }

    QString openMenuAt(QAbstractItemView* view, const QPoint & place, const QString & name,
                       const QString & entry)
    {
        QString problem = "no menu opens";
        QTimer::singleShot(STEP_MS, &window, [&]() {
            QMenu* menu = openedMenu();
            if (!menu)
                return;
            QStringList texts;
            QPointer<QAction> chosen;
            for (QAction* action : enabledIn(menu->actions())) {
                texts << entryText(action);
                if (!entry.isEmpty() && withoutKey(action->text()) == entry)
                    chosen = action;
            }
            say(name + ": " + texts.join(", "));
            problem = entry.isEmpty() || chosen ? "" : "the menu has no such entry";
            menu->close();
            if (chosen)
                chosen->trigger();
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, place, view->viewport()->mapToGlobal(place));
        QApplication::sendEvent(view->viewport(), &event);
        pause();
        return problem;
    }

    static void raiseDockOf(QWidget* widget)
    {
        for (QWidget* above = widget; above; above = above->parentWidget()) {
            if (QDockWidget* dock = qobject_cast<QDockWidget*>(above))
                dock->raise();
        }
    }

    // A line of a list or table of messages
    QModelIndex lineOf(QAbstractItemView* view, const int line)
    {
        if (!view || !view->model())
            return QModelIndex();
        raiseDockOf(view);
        const QModelIndex index = view->model()->index(line, 0);
        if (index.isValid())
            bringToView(view, index);
        return index;
    }

    QString openListMenu(const QString & name, const int line, const QString & entry)
    {
        QAbstractItemView* view = window.findChild<QAbstractItemView*>(name);
        if (!lineOf(view, line).isValid())
            return "there is no such line";
        return openMenu(view, "list-menu", entry);
    }

    QString openEmptyMenu(const QString & name, const QString & entry)
    {
        QAbstractItemView* view = window.findChild<QAbstractItemView*>(name);
        raiseDockOf(view);
        const QPoint place = view ? view->viewport()->rect().bottomLeft() + QPoint(2, -2) : QPoint();
        if (!view || view->indexAt(place).isValid())
            return "there is no empty place";
        return openMenuAt(view, place, "empty-menu", entry);
    }

    QString hover(const QString & name, const int line)
    {
        QAbstractItemView* view = window.findChild<QAbstractItemView*>(name);
        raiseDockOf(view);
        const QModelIndex index = view ? view->model()->index(line, 0) : QModelIndex();
        if (!index.isValid())
            return "there is no such line";
        const QPoint place = placeOf(view, index);
        QMouseEvent move(QEvent::MouseMove, place, view->viewport()->mapToGlobal(place), Qt::NoButton,
                         Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(view->viewport(), &move);
        return QString();
    }

    QString doubleClickList(const QString & name, const int line)
    {
        QAbstractItemView* view = window.findChild<QAbstractItemView*>(name);
        const QModelIndex index = lineOf(view, line);
        if (!index.isValid())
            return "there is no such line";
        doubleClick(view->viewport(), placeOf(view, index));
        return QString();
    }

    static QString showPage(const QString & text)
    {
        QWidget* dialog = QApplication::activeModalWidget();
        QTabWidget* pages = dialog ? dialog->findChild<QTabWidget*>() : nullptr;
        for (int i = 0; pages && i < pages->count(); i++) {
            if (withoutKey(pages->tabText(i)) != text)
                continue;
            pages->setCurrentIndex(i);
            return QString();
        }
        return "there is no such page";
    }

    static QWidget* fieldOf(const QString & name)
    {
        QWidget* dialog = QApplication::activeModalWidget();
        QWidget* field = dialog ? dialog->findChild<QWidget*>(name) : nullptr;
        return field && field->isVisible() ? field : nullptr;
    }

    static QString tellField(const QString & name)
    {
        const QWidget* field = fieldOf(name);
        if (!field)
            return "there is no such field";
        say("field: " + field->property(field->inherits("QComboBox") ? "currentText" : "text").toString());
        return QString();
    }

    // As with a keyboard, so what a field refuses doesn't get into it
    static QString type(const QString & name, const QString & text)
    {
        QWidget* field = fieldOf(name);
        if (!field)
            return "there is no such field";
        if (QComboBox* list = qobject_cast<QComboBox*>(field)) {
            const int entry = list->findText(text);
            list->setCurrentIndex(entry);
            return entry < 0 ? "the list has no such entry" : "";
        }
        QLineEdit* line = qobject_cast<QLineEdit*>(field);
        if (!line)
            line = field->findChild<QLineEdit*>();
        if (!line)
            return "it takes no text";
        line->selectAll();
        QKeyEvent clear(QEvent::KeyPress, Qt::Key_Delete, Qt::NoModifier);
        QApplication::sendEvent(line, &clear);
        for (const QChar & character : text) {
            QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(character));
            QApplication::sendEvent(line, &press);
        }
        return QString();
    }

    // Shortcuts are looked up first, and then the widget with the focus gets the keys
    void pressKeys(const QString & text)
    {
        QWidget* const dialog = front();
        QWidget* const receiver = dialog ? dialog : &window;
        receiver->activateWindow();
        pause();
        QWindow* const target = receiver->windowHandle();
        const QKeySequence sequence(text, QKeySequence::PortableText);
#if QT_VERSION_MAJOR >= 6
        const int keys = sequence[0].toCombined();
#else
        const int keys = sequence[0];
#endif
        const int mask = (int)Qt::KeyboardModifierMask;
        for (const QEvent::Type type : { QEvent::KeyPress, QEvent::KeyRelease })
            qt_handleKeyEvent(target, type, keys & ~mask, Qt::KeyboardModifiers(keys & mask), QString(), false, 1);
        pause();
    }

    void sweep(const bool isByKeys)
    {
        QStringList gray, names;
        for (const QAction* action : window.findChildren<QAction*>(QRegularExpression("^action"))) {
            const QString name = action->objectName();
            if (!action->isEnabled())
                gray << QString(name).remove("action");
            else if (name != "actionQuit" && name != "actionBruteForce")
                names << name;
        }
        const int inLine = 4;
        for (int i = 0; i < gray.size(); i += inLine)
            say("gray: " + QStringList(gray.mid(i, inLine)).join(", "));
        if (!gray.contains("BruteForce"))
            names << "actionBruteForce"; // The last one, as no change can be made after it

        QTimer closer;
        QObject::connect(&closer, &QTimer::timeout, [this]() {
            if (QWidget* dialog = front())
                dialog->close();
            else if (QWidget* menu = QApplication::activePopupWidget())
                menu->close();
        });
        isWaiting = true;
        closer.start(STEP_MS);
        const QString path = pathOf(tree()->currentIndex());
        for (const QString & name : names) {
            if (!path.isEmpty())
                select(path, 0);
            sweepOne(window.findChild<QAction*>(name), isByKeys);
        }
        wait(2 * STEP_MS);
        isWaiting = false;
    }

    void sweepOne(QAction* action, const bool isByKeys)
    {
        const QString name = action->objectName();
        const QString keys = action->shortcut().toString(QKeySequence::PortableText);
        if (!action->isEnabled())
            say("sweep: " + name + " became gray");
        else if (!isByKeys)
            action->trigger();
        else if (keys.isEmpty())
            say("sweep: " + name + " has no shortcut");
        else {
            used.clear();
            pressKeys(keys);
            if (used != QStringList(name))
                say("sweep: " + keys + " is " + name + ", and triggers "
                    + (used.isEmpty() ? QString("nothing") : used.join(", ")));
        }
    }

    QString chooseFile(const QString & file)
    {
        QFileDialog* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        QLineEdit* name = dialog ? dialog->findChild<QLineEdit*>("fileNameEdit") : nullptr;
        if (!name)
            return "no dialog for files is open";
        name->setText(QFileInfo(file).absoluteFilePath());
        static_cast<QDialog*>(dialog)->accept();
        return QString();
    }

    QString answer(const QString & text)
    {
        QWidget* dialog = front();
        if (!dialog)
            return "no dialog is open";
        if (text == "close") {
            dialog->close();
            return QString();
        }
        const QMessageBox* const box = qobject_cast<QMessageBox*>(dialog);
        if (box && text == "No")
            tellAsked("no", box->text());
        return press(dialog, text);
    }

    static QString press(const QWidget* widget, const QString & text)
    {
        QList<QAbstractButton*> buttons;
        if (widget)
            buttons = widget->findChildren<QAbstractButton*>();
        for (QAbstractButton* button : buttons) {
            if (button->isVisible() && button->isEnabled() && withoutKey(button->text()) == text) {
                button->click();
                return QString();
            }
        }
        return "there is no such button, or it is gray";
    }

    QString raise(const QString & name)
    {
        QDockWidget* dock = window.findChild<QDockWidget*>(name);
        if (!dock)
            return "there is no such tab";
        dock->raise();
        pause();
        return QString();
    }

    QString hide(const QString & name)
    {
        QDockWidget* dock = window.findChild<QDockWidget*>(name);
        if (!dock)
            return "there is no such tab";
        dock->close();
        pause();
        return QString();
    }

    // The words of a line. One in quotes can hold spaces
    static QStringList wordsOf(const QString & line)
    {
        QStringList words;
        QRegularExpressionMatchIterator found = QRegularExpression("\"([^\"]*)\"|(\\S+)").globalMatch(line);
        while (found.hasNext()) {
            const QRegularExpressionMatch word = found.next();
            words << word.captured(1) + word.captured(2);
        }
        return words;
    }

    struct BuilderRun {
        int code;
        QString output;
        QString errors;
    };

    // A console program runs in another folder, and reads the names of GUIDs from there. It gets the window's
    static void useNamesOfWindow(QProcess & process)
    {
        QDir().mkpath(ELSEWHERE);
        QFile::copy(":/guids.csv", QString(ELSEWHERE) + "/guids.csv");
        process.setWorkingDirectory(ELSEWHERE);
    }

    // Runs UEFIBuild on an image with a list, and allows risks. The files of a list are relative to its own
    // folder, wherever the program runs
    static QString limitFiles(const QString & size)
    {
#ifdef Q_OS_WIN
        Q_UNUSED(size)
        endUnchecked("Windows can't limit the size of files");
        return "";
#else
        signal(SIGXFSZ, SIG_IGN); // Writing fails then, as on a full disk, and doesn't end the program
        struct rlimit limit;
        getrlimit(RLIMIT_FSIZE, &limit);
        limit.rlim_cur = size.isEmpty() ? limit.rlim_max : (rlim_t)size.toULongLong();
        return setrlimit(RLIMIT_FSIZE, &limit) == 0 ? "" : "the limit can't be set";
#endif
    }

    static void endWithoutRoom(const int width, const int height)
    {
        const QSize room = QGuiApplication::primaryScreen()->availableSize();
        if (room.width() >= width && room.height() >= height)
            return;
        endUnchecked(QString("the screen has %1 x %2").arg(room.width()).arg(room.height()));
    }

    // Ends the scenario without a finding, but the check says that the rest of it wasn't run
    static void endUnchecked(const QString & reason)
    {
        say("no room: " + reason);
        say("done");
        std::_Exit(0);
    }

    // Nobody can read the file afterwards. Qt only sets the write protection on Windows, so the system's own
    // program takes the right to read. The file can still be deleted
    static void lock(const QString & file)
    {
#ifdef Q_OS_WIN
        QFile::setPermissions(file, QFile::ReadOwner);
        QProcess::execute("icacls", { QDir::toNativeSeparators(file), "/deny",
                                      qEnvironmentVariable("USERNAME") + ":(RD)" });
#else
        QFile::setPermissions(file, QFile::Permissions());
#endif
    }

    // Qt makes a shortcut on Windows, which is a file of its own
    static void link(const QString & file, const QString & name)
    {
#ifdef Q_OS_WIN
        QProcess::execute("cmd", { "/c", "mklink", QDir::toNativeSeparators(name),
                                  QDir::toNativeSeparators(file) });
#else
        QFile::link(file, name);
#endif
    }

    // What a program printed, with the same line ends on every system
    static QString linesOf(const QByteArray & printed)
    {
        return QString::fromUtf8(printed).replace("\r\n", "\n");
    }

    static BuilderRun buildFromList(const QString & image, const QString & list, const QStringList & risks)
    {
        QFile::remove(BUILT);
        QStringList arguments = { QFileInfo(image).absoluteFilePath(), QFileInfo(list).absoluteFilePath(), "-o",
                                  QFileInfo(BUILT).absoluteFilePath() };
        for (const QString & risk : risks)
            arguments << "--allow" << risk;
        QProcess process;
        useNamesOfWindow(process);
        process.start(QString::fromLocal8Bit(qgetenv("UEFIBUILD")), arguments);
        if (!process.waitForFinished(CHECK_LIMIT_MS))
            return { -1, QString(), "it doesn't run" };
        return { process.exitCode(), linesOf(process.readAllStandardOutput()),
                 linesOf(process.readAllStandardError()).trimmed() };
    }

    // Where two files begin to differ, or -1
    static qint64 firstDifference(const QByteArray & first, const QByteArray & second)
    {
        if (first == second)
            return -1;
        const qint64 size = std::min(first.size(), second.size());
        const char* const end = first.constData() + size;
        return std::mismatch(first.constData(), end, second.constData()).first - first.constData();
    }

    QString sameAsList(const QStringList & words)
    {
        if (words.size() < 3)
            return "it needs an image, a list and a saved image";
        if (!QFile::exists(words[2]))
            return words[2] + " isn't there";
        const BuilderRun run = buildFromList(words[0], words[1], words.mid(3));
        if (run.code != 0)
            return QString("UEFIBuild ended with %1: ").arg(run.code) + run.errors;
        const QByteArray built = bytesOf(BUILT);
        const qint64 offset = firstDifference(built, bytesOf(words[2]));
        QString result("same");
        if (offset >= 0)
            result = QString("differs at %1h").arg(QString::number(offset, 16).toUpper());
        say("same-as-list: " + result);
        if (offset < 0 && built == changer().outcome().image)
            tellMade();
        return QString();
    }

    QString sameAsExtract(const QStringList & words)
    {
        if (words.size() != 2)
            return "it needs an image and an exported tree";
        const QString data = words[1] + ".extracted";
        QProcess process;
        useNamesOfWindow(process);
        process.start(QString::fromLocal8Bit(qgetenv("UEFIEXTRACT")),
                      { QFileInfo(words[0]).absoluteFilePath(), "utef", "--data",
                        QFileInfo(data).absoluteFilePath() });
        if (!process.waitForFinished(CHECK_LIMIT_MS) || process.exitCode() != 0)
            return "UEFIExtract doesn't write the tree";
        const QByteArray printed = process.readAllStandardOutput().replace("\"UEFIExtract\"", "\"UEFITool\"");
        const QList<QByteArray> wanted = printed.split('\n');
        const QList<QByteArray> found = bytesOf(words[1]).split('\n');
        int line = 0;
        while (line < std::min(wanted.size(), found.size()) && wanted[line] == found[line])
            line++;
        QString result("same");
        if (wanted != found)
            result = QString("differs in line %1").arg(line + 1);
        else if (bytesOf(data) != bytesOf(words[1] + ".data"))
            result = "another data file";
        say("same-as-extract: " + result);
        return QString();
    }

    // What an action saves of the selected item, or nothing if it is gray
    QByteArray extracted(const QString & action)
    {
        const QString file("extracted-item.bin");
        QFile::remove(file);
        const bool wasWaiting = isWaiting;
        isWaiting = true; // The next step must not come into the dialog
        QTimer::singleShot(0, &window, [this, file]() { chooseFile(file); });
        trigger(action);
        QApplication::processEvents();
        isWaiting = wasWaiting;
        return bytesOf(file);
    }

    // UEFIExtract puts the parts of an item into files of one folder, and those of the items in it into folders
    // that begin with their rows. Only the end of a file behind its body has no file of its own there
    void compareWithDump(const TreeModel & model, const QModelIndex & index, const QString & folder, int & count)
    {
        select(pathOf(index), 0); // The view has another model, with the same rows
        const QByteArray body = bytesOf(folder + "/body.bin");
        const QList<QPair<QString, QByteArray>> wanted = {
            { "actionExtract", bytesOf(folder + "/header.bin") + body + model.tail(index) },
            { "actionExtractBody", body },
            { "actionExtractUncompressed", bytesOf(folder + "/unc_data.bin") }
        };
        for (const QPair<QString, QByteArray> & file : wanted) {
            const QByteArray found = extracted(file.first);
            count += found.isEmpty() ? 0 : 1;
            if (found != file.second)
                say(QString("extracts-as-dump: %1 of %2 has %3 bytes, the dump %4")
                        .arg(file.first, pathOf(index)).arg(found.size()).arg(file.second.size()));
        }
        for (int row = 0; row < model.rowCount(index); row++) {
            const QStringList names = QDir(folder).entryList({ QString("%1 *").arg(row) }, QDir::Dirs);
            compareWithDump(model, model.index(row, 0, index),
                            folder + "/" + (names.isEmpty() ? "no folder" : names.first()), count);
        }
    }

    QString extractsAsDump(const QString & image)
    {
        QProcess process;
        useNamesOfWindow(process);
        process.start(QString::fromLocal8Bit(qgetenv("UEFIEXTRACT")),
                      { QFileInfo(image).absoluteFilePath(), "all" });
        if (!process.waitForFinished(CHECK_LIMIT_MS) || process.exitCode() != 0)
            return "UEFIExtract doesn't dump the image";
        const TreeModel & model = changer().image().model;
        int count = 0;
        compareWithDump(model, model.index(0, 0), image + ".dump", count);
        say(QString("extracts-as-dump: %1 files compared").arg(count));
        return QString();
    }

    void tellMade() const
    {
        const TreeModel & model = changer().image().model;
        for (const NumberedChange & numbered : changer().list())
            say(QString("made %1 | ").arg(numbered.change.kind)
                + itemTypeToUString(model.type(numbered.change.index)));
        tellAsked("yes", QString());
    }

    // Tells the questions of the changes, or only the one that a dialog begins with
    void tellAsked(const QString & answer, const QString & dialogText) const
    {
        for (const BuildQuestion & question : changer().outcome().questions) {
            if (dialogText.isEmpty() || dialogText.startsWith(question.text))
                say(QString("asked %1 | ").arg(question.risk) + answer);
        }
    }

    bool canSave() const
    {
        for (const QAbstractButton* button : tab()->findChildren<QAbstractButton*>()) {
            if (withoutKey(button->text()) == "Save image...")
                return button->isEnabled();
        }
        return false;
    }

    // What the Builder tab says of the outcome, without the list of changes: a text for each line
    QStringList outcomeInTab() const
    {
        QStringList texts;
        const QAbstractItemModel* const model = tabView()->model();
        for (int part = 0; part < model->rowCount(); part++) {
            const QModelIndex heading = model->index(part, 0);
            if (heading.data().toString() == "Changes")
                continue;
            for (const QModelIndex & line : below(model, heading))
                texts << line.sibling(line.row(), 1).data().toString();
        }
        return texts;
    }

    QString refusedAsList(const QStringList & words)
    {
        if (words.size() < 2)
            return "it needs an image and a list";
        const BuilderRun run = buildFromList(words[0], words[1], words.mid(2));
        const bool isRefused = run.code == 3;
        if (!isRefused && run.code != 4)
            return QString("UEFIBuild ended with %1: ").arg(run.code) + run.errors;
        if (QFile::exists(BUILT))
            return "UEFIBuild left an image";
        if (isRefused == canSave())
            return "the window doesn't say the same with its button to save";
        const QStringList texts = outcomeInTab();
        const QStringList told = run.output.section("What they lead to\n", 1).trimmed().split('\n');
        QString result("the same words");
        for (int i = 0; i < std::max(texts.size(), told.size()); i++) {
            // The console has a word in front of most lines, which the tab shows in another column
            if (told.value(i).trimmed() == texts.value(i) || told.value(i).endsWith(": " + texts.value(i)))
                continue;
            result = "\"" + told.value(i).trimmed() + "\" instead of \"" + texts.value(i) + "\"";
            break;
        }
        say(QString("refused-as-list: ") + (isRefused ? "refused" : "asked") + ", " + result);
        if (result != "the same words")
            return QString();
        for (const BuildRefusal & refusal : changer().outcome().refusals)
            say(QString("refused %1").arg(refusal.kind));
        if (!isRefused)
            tellAsked("not allowed", QString());
        return QString();
    }

    QString topLine() const
    {
        const QLabel* label = tab() ? tab()->findChild<QLabel*>() : nullptr;
        return label ? label->text() : QString();
    }

    // The entries of a menu that an action opened, and closes it
    QString tellPopup()
    {
        QMenu* const menu = openedMenu();
        if (!menu)
            return "no menu is open";
        QStringList texts;
        for (const QAction* action : enabledIn(menu->actions()))
            texts << entryText(action);
        say("popup: " + texts.join(", "));
        menu->close();
        return QString();
    }

    void tellLayout()
    {
        pause(); // Qt lays the tabs out later
        QStringList front;
        for (const QDockWidget* dock : window.findChildren<QDockWidget*>()) {
            if (!dock->visibleRegion().isEmpty())
                front << dock->windowTitle().remove('&');
        }
        front.sort();
        const int treeWidth = window.findChild<QDockWidget*>("structureTreeDock")->width();
        say(QString("layout: window %1 x %2, tree %3 %, in front: %4").arg(window.width()).arg(window.height())
                .arg(qRound(100.0 * treeWidth / window.width())).arg(front.join(", ")));
    }

    QString settle()
    {
        QElapsedTimer timer;
        timer.start();
        pause();
        while (topLine() == CHECKING && timer.elapsed() < CHECK_LIMIT_MS)
            pause();
        return topLine() == CHECKING ? "the changes are still being checked" : "";
    }

    QString tell(const QString & what, const QString & rest)
    {
        if (what == "tree")
            tellTree();
        else if (what == "tab")
            tellTab();
        else if (what == "info")
            tellInfo();
        else if (what == "dialog")
            say("dialog: " + dialogText());
        else if (what == "docks")
            say("docks: gray " + grayDocks(window) + ", " + tabs(window));
        else if (what == "layout")
            tellLayout();
        else if (what == "popup")
            return tellPopup();
        else if (what == "window")
            say(QString("window: ") + (window.isVisible() ? "open" : "closed"));
        else if (what == "action")
            return tellAction(rest);
        else if (what == "hex")
            return rest == "width" ? tellHexWidth() : tellHex();
        else if (what == "room")
            return tellRoom(rest.section(' ', 0, 0), rest.section(' ', 1));
        else if (what == "field")
            return tellField(rest);
        else if (what == "status")
            say("status: " + window.statusBar()->currentMessage());
        else if (what == "expanded")
            tellExpanded();
        else if (what == "list")
            return tellList(rest);
        else if (what == "recent")
            tellRecent();
        else if (what == "hashes")
            return tellHashes();
        else if (what == "file")
            tellFile(rest);
        else if (what == "opened")
            return tellOpened(rest);
        else if (what == "clipboard")
            say("clipboard: " + QApplication::clipboard()->text().replace("\n", " / "));
        else
            return "nothing is known about that";
        return QString();
    }

    // The current line, and every one with an action
    void tellTree()
    {
        const QModelIndex current = tree()->currentIndex();
        if (current.isValid())
            say("tree: current " + pathOf(current) + " | " + current.sibling(current.row(), 0).data().toString()
                + " | " + current.sibling(current.row(), TreeColumns::Type).data().toString());
        else
            say("tree: current none");
        if (!tree()->model())
            return;
        for (const QModelIndex & index : below(tree()->model(), QModelIndex())) {
            const QString action = index.sibling(index.row(), TreeColumns::Action).data().toString();
            if (action.isEmpty())
                continue;
            say("tree: " + pathOf(index) + " | " + index.data().toString() + " | " + action + " | "
                + index.sibling(index.row(), TreeColumns::Type).data().toString());
        }
    }

    void tellExpanded()
    {
        QStringList paths;
        for (const QModelIndex & index : below(tree()->model(), QModelIndex())) {
            if (tree()->isExpanded(index) && tree()->model()->hasChildren(index))
                paths << pathOf(index);
        }
        say("expanded: " + (paths.isEmpty() ? QString("none") : paths.join(", ")));
    }

    QString tellList(const QString & name)
    {
        const QAbstractItemView* view = window.findChild<QAbstractItemView*>(name);
        if (!view || !view->model())
            return "there is no such list";
        const int lineCount = view->model()->rowCount();
        for (int line = 0; line < lineCount; line++)
            say("list: " + lineText(view->model()->index(line, 0)));
        if (lineCount == 0)
            say("list: empty");
        return QString();
    }

    static QString tellHashes()
    {
        const QWidget* dialog = QApplication::activeModalWidget();
        const QTableWidget* table = dialog ? dialog->findChild<QTableWidget*>("hashes") : nullptr;
        if (!table)
            return "there is no table of hashes";
        for (int i = 0; i < table->rowCount(); i++)
            say("hash: " + table->item(i, 0)->text() + " " + table->item(i, 1)->text());
        return QString();
    }

    void tellRecent()
    {
        QStringList files;
        for (const QAction* action : window.findChild<QMenu*>("menuFile")->actions()) {
            if (action->data().isValid())
                files << QFileInfo(action->data().toString()).fileName() + " " + action->shortcut().toString();
        }
        say("recent: " + (files.isEmpty() ? QString("none") : files.join(", ")));
    }

    static QString await(const QString & name)
    {
        QElapsedTimer timer;
        timer.start();
        while (!QFile::exists(name) && timer.elapsed() < FILE_LIMIT_MS)
            QThread::msleep(STEP_MS);
        return QFile::exists(name) ? "" : "the file doesn't come";
    }

    QString tellOpened(const QString & name) const
    {
        const QFileInfo file(openedFile);
        if (!file.isFile() || !QFile::copy(file.filePath(), name))
            return "no other program has got a file, or there is one with the name of the copy";
        const bool isReadOnly = !(file.permissions() & QFile::WriteOwner);
        say("opened: " + file.fileName() + (isReadOnly ? " | read-only" : ""));
        return "";
    }

    static void tellFile(const QString & name)
    {
        QFile file(name);
        if (!file.open(QFile::ReadOnly | QFile::Text)) {
            say(QString("file: ") + (file.exists() ? "can't be read" : "isn't there"));
            return;
        }
        const QStringList texts = QString::fromUtf8(file.readAll()).split('\n');
        for (int i = 0; i < texts.size(); i++) {
            if (i + 1 < texts.size() || !texts[i].isEmpty() || texts.size() == 1)
                say("file: " + texts[i]);
        }
    }

    // Whether a text fits into a column of the tree as wide as it is
    QString tellRoom(const QString & column, const QString & text)
    {
        const QHeaderView* const header = tree()->header();
        for (int i = 0; i < header->count(); i++) {
            if (header->model()->headerData(i, Qt::Horizontal).toString() != column)
                continue;
            const int margin = tree()->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, tree()) + 1;
            const int needed = tree()->fontMetrics().boundingRect(text).width() + 2 * margin;
            say("room: " + text + (needed <= header->sectionSize(i) ? " fits" : " is cut"));
            return QString();
        }
        return "the tree has no such column";
    }

    void tellTab()
    {
        if (!tab() || !tab()->isEnabled()) {
            say("tab: gray");
            return;
        }
        QStringList buttons;
        for (QAbstractButton* button : tab()->findChildren<QAbstractButton*>()) {
            if (button->isVisibleTo(tab()) && !button->text().isEmpty())
                buttons << "[" + withoutKey(button->text()) + "]" + (button->isEnabled() ? "" : " gray");
        }
        const bool isInFront = !tab()->visibleRegion().isEmpty();
        const QString place = isInFront ? "in front" : "behind";
        say("tab: " + place + " | " + topLine() + " | " + buttons.join(" "));
        if (!tabView() || !tabView()->model())
            return;
        for (const QModelIndex & index : below(tabView()->model(), QModelIndex())) {
            int level = 0;
            for (QModelIndex above = index.parent(); above.isValid(); above = above.parent())
                level++;
            say("tab: " + QString("- ").repeated(level) + lineText(index));
        }
    }

    void tellInfo()
    {
        const QPlainTextEdit* info = window.findChild<QPlainTextEdit*>("infoEdit");
        const QString text = info ? info->toPlainText() : QString();
        say("info: " + (text.isEmpty() ? QString("empty") : text.section('\n', 0, 0)));
    }

    // The hex view of a dialog hides the one of the window
    QWidget* hexArea() const
    {
        QWidget* const dialog = QApplication::activeModalWidget();
        return dialog ? dialog : window.findChild<QDockWidget*>("hexViewDock");
    }

    template <typename T> T* inHexArea(const char* const name) const
    {
        return hexArea() ? hexArea()->findChild<T*>(name) : nullptr;
    }

    static QString shownText(const QLabel* label) { return label->isHidden() ? QString() : label->text(); }

    // Writes into a field above the hex view and presses Enter
    QString enterInHexArea(const char* const name, const QString & text)
    {
        QLineEdit* const field = inHexArea<QLineEdit>(name);
        if (!field)
            return "there is no such field";
        field->setText(text);
        QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QApplication::sendEvent(field, &enter);
        pause();
        return QString();
    }

    QString tellHex()
    {
        const QHexView* view = hexArea() ? hexArea()->findChild<QHexView*>() : nullptr;
        const QLineEdit* pattern = inHexArea<QLineEdit>("hexPattern");
        const QLineEdit* offset = inHexArea<QLineEdit>("hexOffset");
        if (!view || !pattern || !offset)
            return "there is no hex view";
        QString place = QString("at %1h").arg(QString::number(view->hexCursor()->offset(), 16).toUpper());
        if (view->hasSelection())
            place += " " + QString::fromLatin1(view->selectedBytes().toHex(' ').toUpper());
        const QStringList problems = { shownText(inHexArea<QLabel>("hexPatternProblem")),
                                       shownText(inHexArea<QLabel>("hexOffsetProblem")) };
        say(QString("hex: " + pattern->placeholderText() + " | " + place + " | " + problems.join(" ")).trimmed());
        say(QString("hex fields: ") + (isBelow(pattern, pattern, offset) ? "aligned" : "not aligned"));
        say(QString("hex buttons: ") + (areButtonsAligned() ? "aligned" : "not aligned"));
        return QString();
    }

    QString tellHexWidth()
    {
        const QHexView* view = hexArea() ? hexArea()->findChild<QHexView*>() : nullptr;
        if (!view)
            return "there is no hex view";
        say("hex width: " + widthOfLines(view));
        return QString();
    }

    // Whether a window is as wide as the lines of its hex view, with the scroll bar beside them: 8 digits of the
    // offset, two characters and a space for each of 16 bytes, one for each in the text, and the room between them
    static QString widthOfLines(const QHexView* view)
    {
        const int characters = 8 + 16 * 3 + 16 + 6;
        const int lines = view->fontMetrics().size(Qt::TextSingleLine, QString(characters, ' ')).width();
        const int spare = view->width() - view->verticalScrollBar()->sizeHint().width() - lines;
        const int character = lines / characters;
        if (view->horizontalScrollBar()->maximum() > 0)
            return "too narrow";
        return spare <= 2 * character ? QString("fits") : QString("%1 characters too wide").arg(spare / character);
    }

    // The buttons of the search have one size, and the one of the offset is as high and lies below all of them
    bool areButtonsAligned() const
    {
        const QWidget* first = inHexArea<QWidget>("hexPrevious");
        const QWidget* middle = inHexArea<QWidget>("hexNext");
        const QWidget* last = inHexArea<QWidget>("hexMatchCase");
        const QWidget* go = inHexArea<QWidget>("hexGo");
        if (!first || !middle || !last || !go || !isBelow(first, last, go))
            return false;
        return middle->size() == first->size() && last->size() == first->size() && go->height() == first->height();
    }

    // Whether a widget is under two others and as wide as both of them
    bool isBelow(const QWidget* left, const QWidget* right, const QWidget* lower) const
    {
        const int start = left->mapTo(hexArea(), QPoint()).x();
        const QPoint end = right->mapTo(hexArea(), QPoint(right->width(), right->height()));
        const QPoint place = lower->mapTo(hexArea(), QPoint());
        return place.x() == start && place.x() + lower->width() == end.x() && place.y() >= end.y();
    }

    QString tellAction(const QString & name)
    {
        const QAction* action = window.findChild<QAction*>(name);
        if (!action)
            return "there is no such action";
        say("action: " + entryText(action) + (action->isEnabled() ? "" : " gray"));
        return QString();
    }

    // The dialog in front. A few leave the window usable, such as the one about Qt on macOS
    static QWidget* front()
    {
        if (QWidget* const dialog = QApplication::activeModalWidget())
            return dialog;
        for (QWidget* widget : QApplication::topLevelWidgets()) {
            if (widget->isVisible() && qobject_cast<QDialog*>(widget))
                return widget;
        }
        return nullptr;
    }

    static QString dialogText()
    {
        QWidget* dialog = front();
        if (!dialog)
            return "none";
        if (const QFileDialog* files = qobject_cast<QFileDialog*>(dialog))
            return files->windowTitle() + " | " + files->nameFilters().join(";;");
        QStringList parts, buttons;
        const QMessageBox* box = qobject_cast<QMessageBox*>(dialog);
        // macOS leaves the title of a message out of its window, so there is none on any system
        parts << (box ? QString("message") : dialog->windowTitle());
        if (box) {
            QString text = box->text();
            if (!box->informativeText().isEmpty())
                text += "\n" + box->informativeText();
            parts << text.replace("\n", " / ");
        }
        for (QAbstractButton* button : dialog->findChildren<QAbstractButton*>()) {
            const bool isDefault = box && box->defaultButton() == button;
            if (button->isVisible() && !button->text().isEmpty())
                buttons << withoutKey(button->text()) + (isDefault ? "*" : "");
        }
        buttons.sort();
        parts << buttons.join(", ");
        return parts.join(" | ");
    }

    static QByteArray bytesOf(const QString & name)
    {
        QFile file(name);
        return file.open(QFile::ReadOnly) ? file.readAll() : QByteArray();
    }

    static QString comparison(const QString & first, const QString & second)
    {
        for (const QString & name : { first, second }) {
            if (!QFileInfo(name).isReadable())
                return name + " isn't there";
        }
        return bytesOf(first) == bytesOf(second) ? "same" : "different";
    }

    static QString damage(const QString & name, const qint64 offset)
    {
        QByteArray bytes = bytesOf(name);
        if (offset < 0 || offset >= bytes.size())
            return "the file has no such byte";
        bytes[(int)offset] = (char)~bytes.at((int)offset);
        QFile file(name);
        if (!file.open(QFile::WriteOnly))
            return "it can't be written";
        file.write(bytes);
        return QString();
    }

    static QString write(const QString & name, const QString & text)
    {
        QFile file(name);
        if (!file.open(QFile::WriteOnly))
            return "it can't be written";
        file.write(text.toUtf8());
        return QString();
    }

    static QString enlarge(const QString & name, const qint64 size)
    {
        return QFile::resize(name, size) ? QString() : QString("it can't get this size");
    }
};

#endif // GUI_STEPS_H
