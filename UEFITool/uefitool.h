/* uefitool.h

  Copyright (c) 2014, Nikolaj Schlej. All rights reserved.
  This program and the accompanying materials
  are licensed and made available under the terms and conditions of the BSD License
  which accompanies this distribution.  The full text of the license may be found at
  http://opensource.org/licenses/bsd-license.php

  THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
  WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

  */

#ifndef UEFITOOL_H
#define UEFITOOL_H

#include <QMainWindow>
#include <QByteArray>
#include <QClipboard>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPalette>
#include <QPlainTextEdit>
#include <QProcess>
#include <QScopedPointer>
#include <QSettings>
#include <QSplitter>
#include <QStyleFactory>
#include <QString>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeView>
#include <QUrl>

#include <vector>

#include "../common/basetypes.h"
#include "../common/utility.h"
#include "../common/ffsparser.h"
#include "../common/buildsession.h"
#include "../common/ffsreport.h"
#include "../common/databases.h"
#include "../common/resolver.h"

#include "searchdialog.h"
#include "gotobasedialog.h"
#include "gotoaddressdialog.h"
#include "hashesdialog.h"
#include "hexviewdialog.h"
#include "ffsfinder.h"


class BruteForceFindsDelegate;
class BuilderPanel;
class ChangedTreeModel;
class ImageChanger;

namespace Ui {
class UEFITool;
}

class UEFITool : public QMainWindow {
    Q_OBJECT

public:
    explicit UEFITool(QWidget* parent = 0);
    ~UEFITool();

    void openImageFile(QString path);
    void setProgramPath(QString path) { currentProgramPath = path; }

    void readSettings();
    void readWindowSettings();

private slots:
    void init();
    void populateUi(const QItemSelection & selected);
    void populateUi(const QModelIndex & current);
    void scrollTreeView(QListWidgetItem* item);  // For messages
    void scrollTreeView(QTableWidgetItem* item); // For the finds of the brute-force mode and the checks

    void openImageFile();
    void openImageFileInNewWindow();
    void openRecentImageFile();

    void clearRecentlyOpenedFilesList();

    void search();
    void showHashes();
    void goToBase();
    void goToAddress();

    void hexView();
    void bodyHexView();
    void uncompressedHexView();
    void selectReferencedItem();
    void goBack();
    void goForward();

    void extract(const UINT8 mode);
    void extractAsIs();
    void extractBody();
    void extractUncompressed();
    void openContents();

    void copyMessage();
    void copyAllMessages();
    void clearMessages();

    void copyItemName();
    void expandItemRecursively();
    void collapseItemRecursively();

    void bruteForceSearch();
    void onDockStateChange();
    void enableDock(QDockWidget* const dock, const bool enable);
    void resetDocks();
    void lockDocks(const bool locked);
    void updateDock(QDockWidget* const dock);
    void checkAndUpdateDocks();

    void about();
    void aboutQt();

    void exit();
    void writeSettings();

    void loadGuidDatabase();
    void unloadGuidDatabase();
    void loadDefaultGuidDatabase();
    void exportDiscoveredGuids();

    void loadKeyDatabase();
    void unloadKeyDatabase();
    void loadDefaultKeyDatabase();
    void exportDiscoveredKeys();

    void generateReport();
    void exportTree();

#if QT_VERSION_MAJOR >= 6 && QT_VERSION_MINOR >= 5
    void updateUiForNewColorScheme(Qt::ColorScheme scheme);
#endif

private:
    Ui::UEFITool* ui;
    TreeModel* model;
    FfsParser* ffsParser;
    FfsFinder* ffsFinder;
    FfsReport* ffsReport;
    FfsOperations* ffsOps;
    SearchDialog* searchDialog;
    HexViewDialog* hexViewDialog;
    HashesDialog* hashesDialog;
    GoToBaseDialog* goToBaseDialog;
    GoToAddressDialog* goToAddressDialog;
    QMenu* referencedItemsMenu;
    QList<QPersistentModelIndex> itemsBack; // That a jump to another item left, the last one at the end
    QList<QPersistentModelIndex> itemsForward;
    QClipboard* clipboard;
    QAbstractItemView* messagesView; // The list or table of messages that was used last
    QStringList recentFiles;
    QList<QAction*> recentFileActions;
    QTimer dockTimer;
    QHexView selectedHexView;
    QString currentDir;
    QString currentPath;
    QByteArray parsedImage;
    QString currentProgramPath;
    QString openImageDir;
    QString openGuidDatabaseDir;
    QString openKeyDatabaseDir;
    QString extractDir;
    QScopedPointer<QTemporaryDir> openedContents; // The copies that other programs were told to open
    int openedContentsCount;
    QFont currentFont;
    const QString version;
    bool darkMode;
    bool bruteForceRequested;
    bool parsing;
    QElapsedTimer progressTimer;
    BruteForceFindsDelegate* findsDelegate;
    ChangedTreeModel* changedModel; // What the view shows. All other indexes are those of the engine's tree
    ImageChanger* changer;
    BuilderPanel* builderPanel;
    QString whyNoChanges; // Shown in the Builder tab for an image that can't be changed
    // A list that was loaded, with the numbers its changes got
    struct LoadedList {
        std::string path;
        UINT32 firstChange;
        UINT32 lastChange;
        std::vector<UString> skipped; // What is said about the lines that did nothing, for the log
    };
    std::vector<LoadedList> loadedLists; // Those with changes that are still there

    static bool parseProgress(void* context, const UINT8 phase, const UINT64 done, const UINT64 total);
    void parseImage(const QByteArray & buffer, const QString & path);
    void placeCoverageColumn();

    bool eventFilter(QObject* obj, QEvent* event);
    void closeEvent(QCloseEvent* event);
    void dragEnterEvent(QDragEnterEvent* event);
    void dropEvent(QDropEvent* event);
    void contextMenuEvent(QContextMenuEvent* event);
    void fillReferencedItems(const QModelIndex & current);
    void showItem(const QModelIndex & index);
    void selectItem(const QModelIndex & index);
    void rememberItem(const QModelIndex & index);
    void showLine(const QModelIndex & shown);
    void goToChange(const QModelIndex & index, const UINT32 number);
    void goToVisitedItem(QList<QPersistentModelIndex> & from, QList<QPersistentModelIndex> & to);
    void updateVisitedItemActions();
    void updateRecentFilesMenu(const QString & fileName = QString());
    bool checkDock(QDockWidget* const dock);
    void showParserMessages();
    void showFinderMessages();
    void showBruteForceFinds();
    void showSecurityInfo();
    void showVerification();

    void recursivelyUpdateItemExpandedState(QModelIndex root, bool state);

    // Changes to the image, in uefitool_changes.cpp
    struct ChangeAction;
    std::vector<ChangeAction> changeActions() const;
    void prepareForChanges();
    void forgetChanges();
    QModelIndex currentItem() const; // In the engine's tree. Invalid for none and for an inserted one
    UINT32 numberOfKeep(const QModelIndex & index) const;
    void updateChangeActions();
    void showReport();
    void showChanges();
    void showOutcome();
    void showMessage(const QMessageBox::Icon icon, const QString & title, const QString & text);
    bool chooseData(ImageChange & change);
    bool chooseCopies(const ImageChange & change, std::vector<ImageChange> & changes);
    void changeItem(const UINT8 kind);
    void loadChanges();
    void saveChanges();
    void forgetLists(const std::vector<NumberedChange> & changes);
    std::string problemWithOutput(const QString & path, const bool isList) const;
    std::vector<QAbstractItemView*> messageViews() const;
    void useMessages(QAbstractItemView* view);
    void showNewChange();
    void showRefusal();
    bool waitForCheck();
    bool askQuestions(const BuildOutcome & outcome);
    bool saveImage(QString & path);
    void saveImageFile();
    void showLog();
    void saveLog(const QString & text);
    bool mayLoseChanges();
    void tellExportFailed(const QString & path);
    QString writeTree(const QString & path, const QString & dataPath) const;
    void refuseChanges(const QString & reason);
    bool isDatabase(const UINT32 entryCount, const QString & problem);
    bool prepareForDatabase();
    void offerDatabase(const QString & title, const QString & question);
    void showNoItem();
};

#endif // UEFITOOL_H
