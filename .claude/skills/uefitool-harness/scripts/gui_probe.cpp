// Opens images in UEFITool's window without a screen, and tells what the window shows. harness.py gui-probe
// builds this file in place of uefitool_main.cpp, with the objects of the root build, and runs it.
// Usage: gui_probe OUTDIR [--menus] [--do ACTION]... IMAGE...
//        gui_probe OUTDIR --steps FILE
//        gui_probe OUTDIR --gallery FILE IMAGE
//
// With steps it does what a user would, one step after the other (gui_steps.h), also in dialogs. For the gallery
// it goes to the items a file lists, and tells what the window shows for each (gui_gallery.h).
//
// The first image is opened as one of the command line, the others in the window that is there. Every line it
// prints starts with PROBE, the last one says "done". The pictures and the settings are in OUTDIR, so the settings
// of the user's own UEFITool stay as they are. A folder that has settings already gives the window of somebody who
// used the program before.
#include <QtWidgets>
#include <cstdio>
#include <functional>
#include <map>
#include "uefitool.h"

static const int SETTLE_MS = 400;
static const int MENU_MS = 80;

static void say(const QString & text)
{
    fprintf(stderr, "PROBE %s\n", text.toUtf8().constData());
}

static void wait(const int ms)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms)
        QApplication::processEvents();
}

static void save(QWidget* widget, const QString & path)
{
    QString name = path;
    widget->grab().save(name.replace(' ', '-') + ".png");
}

// The tabs of each group of docks, the one in front with a star. Versions of Qt find the groups in different
// orders, so they are sorted
static QString tabs(const UEFITool & window)
{
    QStringList groups;
    for (QTabBar* bar : window.findChildren<QTabBar*>()) {
        if (!bar->isVisible())
            continue;
        QStringList names;
        for (int i = 0; i < bar->count(); i++)
            names << (i == bar->currentIndex() ? "*" : "") + bar->tabText(i);
        groups << "[" + names.join(", ") + "]";
    }
    groups.sort();
    return groups.join(" ");
}

// Keeps every window off the screen on a platform that has one, so the pictures can be in the look of the system.
// A window is polished right before it is shown, which is the last moment to say so
class OffTheScreen : public QObject
{
protected:
    bool eventFilter(QObject* object, QEvent* event) override
    {
        QWidget* const widget = qobject_cast<QWidget*>(object);
        if (event->type() == QEvent::Polish && widget && widget->isWindow())
            widget->setAttribute(Qt::WA_DontShowOnScreen);
        return QObject::eventFilter(object, event);
    }
};

// The menu that is open. Qt doesn't count one that is kept off the screen as a popup
static QMenu* openedMenu()
{
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        QMenu* const menu = qobject_cast<QMenu*>(widget);
        if (menu && menu->isVisible())
            return menu;
    }
    return nullptr;
}

static QString grayDocks(const UEFITool & window)
{
    QStringList names;
    for (QDockWidget* dock : window.findChildren<QDockWidget*>()) {
        if (!dock->isEnabled())
            names << dock->windowTitle();
    }
    names.sort(); // Their order in the window changes with the one in front
    return names.isEmpty() ? "none" : names.join(", ");
}

// Columns whose texts are cut off, and columns without any text. The widths are those the window gave them before
// the dock was ever in front, so a table that was filled in the background is judged as the user gets it
static void judgeTables(QWidget* parent, const std::function<void()> & show)
{
    for (QTableWidget* table : parent->findChildren<QTableWidget*>()) {
        if (table->rowCount() == 0)
            continue;
        QList<int> widths;
        for (int c = 0; c < table->columnCount(); c++)
            widths << table->columnWidth(c);
        show();
        table->resizeColumnsToContents();
        QStringList narrow, empty;
        for (int c = 0; c < table->columnCount(); c++) {
            const QTableWidgetItem* header = table->horizontalHeaderItem(c);
            const QString title = header ? header->text() : QString::number(c);
            bool filled = false;
            for (int r = 0; r < table->rowCount() && !filled; r++)
                filled = table->item(r, c) && !table->item(r, c)->text().isEmpty();
            if (!filled)
                empty << title;
            // The last column takes what is left of the table
            if (c + 1 < table->columnCount() && widths[c] < table->columnWidth(c))
                narrow << title;
            table->setColumnWidth(c, widths[c]);
        }
        say(QString("  table %1: %2 rows, too narrow: %3, empty: %4")
                .arg(table->objectName())
                .arg(table->rowCount())
                .arg(narrow.isEmpty() ? "none" : narrow.join(", "))
                .arg(empty.isEmpty() ? "none" : empty.join(", ")));
    }
}

static void lookAtDocks(UEFITool & window, const QString & prefix)
{
    const QList<QDockWidget*> docks = window.findChildren<QDockWidget*>();
    QDockWidget* parser = window.findChild<QDockWidget*>("parserMessagesDock");
    for (QDockWidget* dock : docks) {
        if (!dock->isEnabled())
            continue;
        judgeTables(dock, [dock]() {
            dock->raise();
            wait(SETTLE_MS);
        });
        dock->raise();
        wait(MENU_MS);
        save(dock, prefix + "-" + dock->objectName());
    }
    if (parser)
        parser->raise();
    wait(MENU_MS);
}

static QStringList enabledEntries(const QList<QAction*> & actions)
{
    QStringList names;
    for (QAction* action : actions) {
        if (action->menu())
            names << (action->menu()->isEnabled() ? enabledEntries(action->menu()->actions()) : QStringList());
        else if (!action->isSeparator() && action->isEnabled())
            names << action->objectName();
    }
    names.sort();
    return names;
}

static QAction* itemMenu(const UEFITool & window)
{
    QMenu* menu = window.findChild<QMenu*>("menuItemActions");
    return menu ? menu->menuAction() : nullptr;
}

// The first item of each type of the tree
static std::map<QString, QModelIndex> itemsByType(const QAbstractItemModel* model)
{
    std::map<QString, QModelIndex> found;
    QList<QModelIndex> parents;
    parents << QModelIndex();
    int typeColumn = 0;
    for (int c = 0; c < model->columnCount(); c++) {
        if (model->headerData(c, Qt::Horizontal).toString() == "Type")
            typeColumn = c;
    }
    while (!parents.isEmpty()) {
        const QModelIndex parent = parents.takeFirst();
        for (int row = 0; row < model->rowCount(parent); row++) {
            const QModelIndex item = model->index(row, 0, parent);
            parents << item;
            found.insert(std::make_pair(model->index(row, typeColumn, parent).data().toString(), item));
        }
    }
    return found;
}

// What the Item menu and the right-click menu offer for one item of each type. Compare the output of two
// programs to see what a change of the menus takes away or adds
static void listMenus(UEFITool & window)
{
    QTreeView* tree = window.findChild<QTreeView*>("structureTreeView");
    const QAction* const item = itemMenu(window);
    if (!tree || !item) {
        say("no tree or no Item menu");
        return;
    }
    const std::map<QString, QModelIndex> items = itemsByType(tree->model());
    for (std::map<QString, QModelIndex>::const_iterator it = items.begin(); it != items.end(); ++it) {
        tree->setCurrentIndex(it->second);
        tree->scrollTo(it->second);
        QApplication::processEvents();
        say("menu "
            + it->first
            + " | Item | "
            + (item->isEnabled() ? enabledEntries(item->menu()->actions()) : QStringList()).join(" "));
        QStringList entries;
        QTimer::singleShot(MENU_MS / 2, [&entries]() {
            QMenu* menu = openedMenu();
            if (!menu)
                return;
            entries = enabledEntries(menu->actions());
            menu->close();
        });
        const QPoint place = tree->viewport()->mapToGlobal(tree->visualRect(it->second).center());
        QContextMenuEvent event(QContextMenuEvent::Mouse, window.mapFromGlobal(place), place);
        QApplication::sendEvent(&window, &event);
        wait(MENU_MS);
        say("menu " + it->first + " | right click | " + entries.join(" "));
    }
}

// Triggers an action. A dialog it opens gets a picture and is closed, as it would wait for the user
static void trigger(UEFITool & window, const QString & name, const QString & prefix)
{
    QAction* action = window.findChild<QAction*>(name);
    if (!action) {
        say("action " + name + ": there is none");
        return;
    }
    if (!action->isEnabled()) {
        say("action " + name + ": gray");
        return;
    }
    QString shown = "no dialog";
    QTimer::singleShot(SETTLE_MS, [&shown, &prefix, &name]() {
        QWidget* dialog = QApplication::activeModalWidget();
        if (!dialog)
            return;
        shown = "dialog \"" + dialog->windowTitle() + "\"";
        judgeTables(dialog, []() { });
        save(dialog, prefix + "-" + name);
        dialog->close();
    });
    action->trigger();
    wait(2 * SETTLE_MS);
    say("action " + name + ": " + shown + ", then " + tabs(window));
    save(&window, prefix + "-after-" + name);
}

static void sharedShortcuts(const UEFITool & window)
{
    std::map<QString, QStringList> holders;
    for (QAction* action : window.findChildren<QAction*>()) {
        for (const QKeySequence & keys : action->shortcuts())
            holders[keys.toString()] << action->objectName();
    }
    for (std::map<QString, QStringList>::const_iterator it = holders.begin(); it != holders.end(); ++it) {
        if (it->second.size() > 1)
            say("shortcut " + it->first + " is shared: " + it->second.join(", "));
    }
}

#include "gui_gallery.h"
#include "gui_steps.h"

// Shows the window in the order of uefitool_main.cpp: an image of the command line is opened before that. Without
// the settings the docks aren't in tabs
static void start(UEFITool & window)
{
#if defined Q_OS_MACOS
    window.show();
    window.readWindowSettings();
#else
    window.readWindowSettings();
    window.show();
#endif
}

// Takes the steps in a window that opened no image yet. It is gone before the end is told, as its end can fail too
static int takeSteps(QApplication & application, const QString & folder, const QString & stepsFile)
{
    QFile file(stepsFile);
    if (!file.open(QFile::ReadOnly | QFile::Text)) {
        say("no steps in " + stepsFile);
        return 2;
    }
    const QStringList lines = QString::fromUtf8(file.readAll()).trimmed().split('\n');
    // A closed window doesn't end the steps
    application.setQuitOnLastWindowClosed(false);
    {
        UEFITool window;
        start(window);
        Steps steps(window, folder, lines);
        steps.start();
        application.exec();
    }
    say("done");
    return 0;
}

// Goes to the items of a file of stops in an image, in a window with room for the columns of the tree
static int showGallery(const QString & folder, const QString & stopsFile, const QString & image)
{
    bool isDone;
    {
        UEFITool window;
        start(window);
        window.resize(1500, 800);
        // An image whose parsing fails shows its items behind a message about that
        QTimer closer;
        QObject::connect(&closer, &QTimer::timeout, []() {
            if (QWidget* const dialog = QApplication::activeModalWidget())
                dialog->close();
        });
        closer.start(SETTLE_MS);
        window.openImageFile(image);
        closer.stop();
        wait(SETTLE_MS);
        isDone = Gallery(window, folder).goTo(stopsFile);
    }
    say(isDone ? "done" : "no stops in " + stopsFile);
    return isDone ? 0 : 2;
}

int main(int argc, char* argv[])
{
    // The dialogs of the system can't be driven. Older versions of Qt only let the platform be told, such as with
    // QT_QPA_PLATFORM=windows:dialogs=none
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#endif
    QApplication application(argc, argv);
    OffTheScreen filter;
    // On Windows, dialogs of hidden windows get no keys, and nobody sees the windows of a session over ssh
    const QString platform = QGuiApplication::platformName();
    if (platform != "offscreen" && platform != "windows")
        application.installEventFilter(&filter);
    say("look: style " + QApplication::style()->objectName() + ", platform " + QGuiApplication::platformName());
    QStringList images, actions;
    bool menus = false;
    const QStringList arguments = application.arguments();
    if (arguments.size() < 3) {
        say("usage: gui_probe OUTDIR [--menus] [--do ACTION]... IMAGE...");
        return 2;
    }
    const QString folder = arguments[1];
    for (int i = 2; i < arguments.size(); i++) {
        if (arguments[i] == "--menus")
            menus = true;
        else if (arguments[i] == "--do" && i + 1 < arguments.size())
            actions << arguments[++i];
        else
            images << arguments[i];
    }
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder + "/settings");
    application.setOrganizationName("probe");
    application.setApplicationName("probe");
    if (arguments.size() == 4 && arguments[2] == "--steps")
        return takeSteps(application, folder, arguments[3]);
    if (arguments.size() == 5 && arguments[2] == "--gallery")
        return showGallery(folder, arguments[3], arguments[4]);

    UEFITool window;
    sharedShortcuts(window);
    for (int i = 0; i < images.size(); i++) {
        const QString prefix = folder + "/" + QString::number(i + 1);
        window.openImageFile(images[i]);
        if (i == 0)
            start(window);
        wait(SETTLE_MS);
        say(QString("image %1 %2: ").arg(i + 1).arg(QFileInfo(images[i]).fileName()) + tabs(window));
        say("  gray: " + grayDocks(window));
        save(&window, prefix + "-window");
        lookAtDocks(window, prefix);
        if (menus)
            listMenus(window);
        for (const QString & name : actions)
            trigger(window, name, prefix);
    }
    // The window saves its settings when the program ends, which only a program that runs can do
    QTimer::singleShot(0, &application, []() { QCoreApplication::exit(0); });
    application.exec();
    say("done");
    return 0;
}
