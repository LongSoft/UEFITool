/* uefitool.cpp

 Copyright (c) 2022, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "../version.h"
#include "uefitool.h"
#include "changedtreemodel.h"
#include "coveragedelegate.h"
#include "imagechanger.h"
#include "ui_uefitool.h"

#include "../common/integritychecks.h"
#include "../common/files.h"
#include "../common/resolver.h"
#include "../common/utef/lines.h"
#include "../common/utef/treewriter.h"
#include "../common/formats/uefi/uefi_section.h"

#include <sstream>

#if QT_VERSION_MAJOR >= 6
#include <QStyleHints>
#endif
#include <QProxyStyle>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStyledItemDelegate>
#include <QtMath>

static const int MAX_VISITED_ITEMS = 100;  // To go back to
static const int STARTING_WIDTH = 1200;    // Of the window, until the user gives it another size. Next to a hex
static const int STARTING_HEIGHT = 800;    // view, a narrower one has too little room left for the tree
static const double TREE_PART = 0.75;      // Of the width of the window
static const int DOCKS_LAYOUT_VERSION = 5; // Raised with each dock that comes or goes, as an older layout lacks it

class DockProxyStyle : public QProxyStyle {
public:
    using QProxyStyle::QProxyStyle;
    void drawPrimitive(PrimitiveElement element, const QStyleOption* option, QPainter* painter,
                       const QWidget* widget) const override
    {
        if (widget
            && (element == QStyle::PE_IndicatorDockWidgetResizeHandle || element == QStyle::PE_FrameDockWidget)) {
            // "drawing" invisible elements
            return;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};

// Shows the items a brute-force search found, and the items inside them, in italics, so they stand apart in the
// tree from the items of the normal parse
class BruteForceFindsDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QSet<const void*> finds;

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex & index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        // The view shows the tree through a model that adds lines for new items
        const QAbstractProxyModel* const shown = static_cast<const QAbstractProxyModel*>(index.model());
        for (QModelIndex current = shown->mapToSource(index.sibling(index.row(), 0)); current.isValid();
             current = current.parent()) {
            if (finds.contains(current.internalPointer())) {
                option->font.setItalic(true);
                return;
            }
        }
    }
};

// Columns take the width of their contents, but the last one fills the rest of the table. The header stretches it
// again only when the table is resized, which a table filled while shown isn't, so the stretch is set anew
static void resizeTableColumns(QTableWidget* table)
{
    table->resizeColumnsToContents();
    table->resizeRowsToContents();
    table->horizontalHeader()->setStretchLastSection(false);
    table->horizontalHeader()->setStretchLastSection(true);
}

// A click on a column's header sorts the rows by it, and a second click the other way. The view's own sorting
// isn't used, as it sorts the rows when it is turned on, so a table filled anew keeps the order of its source
static void sortOnHeaderClick(QTableWidget* table)
{
    QHeaderView* header = table->horizontalHeader();
    header->setSectionsClickable(true);
    header->setSortIndicatorShown(true);
    header->setSortIndicator(-1, Qt::AscendingOrder);
    QObject::connect(header, &QHeaderView::sortIndicatorChanged, table, [table](int column, Qt::SortOrder order) {
        if (column >= 0)
            table->sortItems(column, order);
    });
}

UEFITool::UEFITool(QWidget* parent)
    : QMainWindow(parent),
      ui(new Ui::UEFITool),
      openedContentsCount(0),
      version(tr(PROGRAM_VERSION)),
      darkMode(false),
      bruteForceRequested(false),
      parsing(false)
{
    clipboard = QApplication::clipboard();

    // Create UI
    ui->setupUi(this);
    resize(QSize(STARTING_WIDTH, STARTING_HEIGHT).boundedTo(QGuiApplication::primaryScreen()->availableSize()));
    setStyle(new DockProxyStyle(style()));
    setTabPosition(Qt::AllDockWidgetAreas, QTabWidget::North);
    ui->hexViewWidgetContents->layout()->addWidget(new HexBars(&selectedHexView, this));
    ui->hexViewWidgetContents->layout()->addWidget(&selectedHexView);
    dockTimer.setSingleShot(true);
    searchDialog = new SearchDialog(this);
    hexViewDialog = new HexViewDialog(this);
    hashesDialog = new HashesDialog(this);
    goToAddressDialog = new GoToAddressDialog(this);
    referencedItemsMenu = new QMenu(ui->actionSelectReferencedItem->text(), this);
    goToBaseDialog = new GoToBaseDialog(this);
    prepareForChanges();
    findsDelegate = new BruteForceFindsDelegate(this);
    ui->structureTreeView->setItemDelegate(findsDelegate);
    ui->structureTreeView->setItemDelegateForColumn(TreeColumns::Coverage, new CoverageDelegate(this));
    ui->structureTreeView->setHeader(new CoverageHeader(*ui->structureTreeView->header(), ui->structureTreeView));
    sortOnHeaderClick(ui->bruteForceTableWidget);
    sortOnHeaderClick(ui->verificationTableWidget);
    model = NULL;
    ffsParser = NULL;
    ffsFinder = NULL;
    ffsOps = NULL;
    ffsReport = NULL;

    // Connect signals to slots
    connect(ui->actionOpenImageFile, SIGNAL(triggered()), this, SLOT(openImageFile()));
    connect(ui->actionOpenImageFileInNewWindow, SIGNAL(triggered()), this, SLOT(openImageFileInNewWindow()));
    connect(ui->actionSearch, SIGNAL(triggered()), this, SLOT(search()));
    connect(ui->actionHexView, SIGNAL(triggered()), this, SLOT(hexView()));
    connect(ui->actionBodyHexView, SIGNAL(triggered()), this, SLOT(bodyHexView()));
    connect(ui->actionUncompressedHexView, SIGNAL(triggered()), this, SLOT(uncompressedHexView()));
    connect(ui->actionHashes, SIGNAL(triggered()), this, SLOT(showHashes()));
    connect(ui->actionExtract, SIGNAL(triggered()), this, SLOT(extractAsIs()));
    connect(ui->actionExtractBody, SIGNAL(triggered()), this, SLOT(extractBody()));
    connect(ui->actionExtractUncompressed, SIGNAL(triggered()), this, SLOT(extractUncompressed()));
    connect(ui->actionViewPicture, SIGNAL(triggered()), this, SLOT(openContents()));
    connect(ui->actionPlaySound, SIGNAL(triggered()), this, SLOT(openContents()));
    connect(ui->actionMessagesCopy, SIGNAL(triggered()), this, SLOT(copyMessage()));
    connect(ui->actionMessagesCopyAll, SIGNAL(triggered()), this, SLOT(copyAllMessages()));
    connect(ui->actionMessagesClear, SIGNAL(triggered()), this, SLOT(clearMessages()));
    connect(ui->actionAbout, SIGNAL(triggered()), this, SLOT(about()));
    connect(ui->actionAboutQt, SIGNAL(triggered()), this, SLOT(aboutQt()));
    connect(ui->actionQuit, SIGNAL(triggered()), this, SLOT(exit()));
    connect(ui->actionSelectReferencedItem, SIGNAL(triggered()), this, SLOT(selectReferencedItem()));
    connect(ui->actionGoBack, SIGNAL(triggered()), this, SLOT(goBack()));
    connect(ui->actionGoForward, SIGNAL(triggered()), this, SLOT(goForward()));
#if defined Q_OS_MACOS
    // The standard keys there are Ctrl+[ and Ctrl+], which already expand and collapse items. Two actions with the
    // same keys would both do nothing
    ui->actionGoBack->setShortcut(QKeySequence("Ctrl+Meta+Left"));
    ui->actionGoForward->setShortcut(QKeySequence("Ctrl+Meta+Right"));
#else
    ui->actionGoBack->setShortcuts(QKeySequence::Back);
    ui->actionGoForward->setShortcuts(QKeySequence::Forward);
#endif
    connect(ui->actionGoToBase, SIGNAL(triggered()), this, SLOT(goToBase()));
    connect(ui->actionGoToAddress, SIGNAL(triggered()), this, SLOT(goToAddress()));
    connect(ui->actionLoadGuidDatabase, SIGNAL(triggered()), this, SLOT(loadGuidDatabase()));
    connect(ui->actionUnloadGuidDatabase, SIGNAL(triggered()), this, SLOT(unloadGuidDatabase()));
    connect(ui->actionLoadDefaultGuidDatabase, SIGNAL(triggered()), this, SLOT(loadDefaultGuidDatabase()));
    connect(ui->actionExportDiscoveredGuids, SIGNAL(triggered()), this, SLOT(exportDiscoveredGuids()));
    connect(ui->actionLoadKeyDatabase, SIGNAL(triggered()), this, SLOT(loadKeyDatabase()));
    connect(ui->actionUnloadKeyDatabase, SIGNAL(triggered()), this, SLOT(unloadKeyDatabase()));
    connect(ui->actionLoadDefaultKeyDatabase, SIGNAL(triggered()), this, SLOT(loadDefaultKeyDatabase()));
    connect(ui->actionExportDiscoveredKeys, SIGNAL(triggered()), this, SLOT(exportDiscoveredKeys()));
    connect(ui->actionGenerateReport, SIGNAL(triggered()), this, SLOT(generateReport()));
    connect(ui->actionExportTree, SIGNAL(triggered()), this, SLOT(exportTree()));
    connect(ui->actionBruteForce, SIGNAL(triggered()), this, SLOT(bruteForceSearch()));
    connect(ui->actionCopyItemName, SIGNAL(triggered()), this, SLOT(copyItemName()));
    connect(ui->actionExpandItemRecursively, SIGNAL(triggered()), this, SLOT(expandItemRecursively()));
    connect(ui->actionCollapseItemRecursively, SIGNAL(triggered()), this, SLOT(collapseItemRecursively()));
    connect(ui->actionClearRecentlyOpenedFilesList, SIGNAL(triggered()), this,
            SLOT(clearRecentlyOpenedFilesList()));
    connect(ui->actionResetDocks, SIGNAL(triggered()), this, SLOT(resetDocks()));
    connect(ui->actionLockDocks, SIGNAL(toggled(bool)), this, SLOT(lockDocks(bool)));
    for (auto dock : findChildren<QDockWidget*>()) {
        connect(dock, SIGNAL(topLevelChanged(bool)), this, SLOT(onDockStateChange()));
        connect(dock, SIGNAL(visibilityChanged(bool)), this, SLOT(onDockStateChange()));
    }
    connect(&dockTimer, SIGNAL(timeout()), this, SLOT(checkAndUpdateDocks()));
    // The model of the view, the message lists and the tables stay for the life of the window, so they are
    // connected here once. init() runs for every image opened
    connect(ui->structureTreeView->selectionModel(),
            SIGNAL(currentChanged(const QModelIndex &, const QModelIndex &)), this,
            SLOT(populateUi(const QModelIndex &)));
    connect(ui->structureTreeView->selectionModel(),
            SIGNAL(selectionChanged(const QItemSelection &, const QItemSelection &)), this,
            SLOT(populateUi(const QItemSelection &)));
    connect(ui->parserMessagesListWidget, SIGNAL(itemDoubleClicked(QListWidgetItem*)), this,
            SLOT(scrollTreeView(QListWidgetItem*)));
    connect(ui->finderMessagesListWidget, SIGNAL(itemDoubleClicked(QListWidgetItem*)), this,
            SLOT(scrollTreeView(QListWidgetItem*)));
    connect(ui->verificationTableWidget, SIGNAL(itemDoubleClicked(QTableWidgetItem*)), this,
            SLOT(scrollTreeView(QTableWidgetItem*)));
    for (QAbstractItemView* view : messageViews()) {
        connect(view, &QAbstractItemView::entered, this, [this, view]() { useMessages(view); });
        connect(view->selectionModel(), &QItemSelectionModel::currentChanged, this,
                [this, view]() { useMessages(view); });
    }
    // The brute-force table is there to find items, so a click or a move to another row selects the item
    connect(ui->bruteForceTableWidget, SIGNAL(itemClicked(QTableWidgetItem*)), this,
            SLOT(scrollTreeView(QTableWidgetItem*)));
    connect(ui->bruteForceTableWidget, SIGNAL(currentItemChanged(QTableWidgetItem*, QTableWidgetItem*)), this,
            SLOT(scrollTreeView(QTableWidgetItem*)));
#if QT_VERSION_MAJOR >= 6 && QT_VERSION_MINOR >= 5
    connect(QGuiApplication::styleHints(), SIGNAL(colorSchemeChanged(Qt::ColorScheme)), this,
            SLOT(updateUiForNewColorScheme(Qt::ColorScheme)));
#endif
    connect(QCoreApplication::instance(), SIGNAL(aboutToQuit()), this, SLOT(writeSettings()));

    // Enable Drag-and-Drop actions
    setAcceptDrops(true);

    // Set current directory
    currentDir = ".";

    // Load built-in GUID and leaked key databases
    initGuidDatabase(":/guids.csv");
    initKeyDatabase(":/leakedkeys.pem");

    // Initialize non-persistent data
    init();
    placeCoverageColumn();

    // Read stored settings
    readSettings();
}

UEFITool::~UEFITool()
{
    changer->clear();
    changedModel->setImage(NULL);
    delete ffsOps;
    delete ffsFinder;
    delete ffsParser;
    delete ffsReport;
    delete model;
    delete hexViewDialog;
    delete searchDialog;
    delete goToAddressDialog;
    delete goToBaseDialog;
    setStatusBar(
        nullptr); // workaround for a bug related to the use of addDockWidget() in GUI application (or in Qt internally)
    ui->statusBar
        ->deleteLater(); // with QDockWidget on macOS, causing exception EXC_BAD_ACCESS right after (or somewhere in) QMainWindow destructor
    delete ui;
}

// The icons stand next to the names. The column comes last in the model, and the view keeps its place when an
// image is opened
void UEFITool::placeCoverageColumn()
{
    QHeaderView* header = ui->structureTreeView->header();
    header->setMinimumSectionSize(std::min(header->minimumSectionSize(), CoverageDelegate::columnWidth()));
    header->moveSection(header->visualIndex(TreeColumns::Coverage), 1);
    header->setSectionResizeMode(TreeColumns::Coverage, QHeaderView::Fixed);
    header->resizeSection(TreeColumns::Coverage, CoverageDelegate::columnWidth());
}

void UEFITool::init()
{
    // Clear components
    ui->parserMessagesListWidget->clear();
    ui->finderMessagesListWidget->clear();
    ui->bruteForceTableWidget->clear();
    ui->bruteForceTableWidget->setRowCount(0);
    ui->bruteForceTableWidget->setColumnCount(0);
    ui->bruteForceDock->setWindowTitle(tr("Brute-force"));
    findsDelegate->finds.clear();
    ui->bruteForceTableWidget->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    ui->infoEdit->clear();
    ui->securityEdit->clear();
    ui->verificationTableWidget->clear();
    ui->verificationTableWidget->setRowCount(0);
    ui->verificationTableWidget->setColumnCount(0);
    ui->verificationTableWidget->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    useMessages(nullptr);
    bool wayland = QGuiApplication::platformName().contains("wayland", Qt::CaseInsensitive);
    for (auto dock : findChildren<QDockWidget*>()) {
        enableDock(dock, false);
        // floating QDockWidgets are defective in Wayland
        if (wayland)
            dock->setFeatures(dock->features() & ~QDockWidget::DockWidgetFloatable);
    }

    // Set window title
    setWindowTitle(tr("UEFITool %1").arg(version));

    // Disable menus
    ui->actionSearch->setEnabled(false);
    ui->actionBruteForce->setEnabled(false);
    ui->actionGoToBase->setEnabled(false);
    ui->actionGoToAddress->setEnabled(false);
    itemsBack.clear();
    itemsForward.clear();
    updateVisitedItemActions();
    ui->actionGenerateReport->setEnabled(false);
    ui->actionExportDiscoveredGuids->setEnabled(false);
    ui->actionExportDiscoveredKeys->setEnabled(false);
    ui->actionExportTree->setEnabled(false);
    ui->menuItemActions->setEnabled(false);
    fillReferencedItems(QModelIndex());
    ui->actionHashes->setEnabled(false);

    // Create new model, which the view gets once the image is parsed ...
    forgetChanges();
    delete model;
    model = new TreeModel();
    // ... and ffsParser
    delete ffsParser;
    ffsParser = new FfsParser(model);
    ffsParser->setBruteForce(bruteForceRequested);
    ffsParser->setProgressCallback(parseProgress, this);
    // ... and what works on its items, as the tree of an image whose parse failed is shown too
    delete ffsFinder;
    ffsFinder = new FfsFinder(model);
    delete ffsOps;
    ffsOps = new FfsOperations(model);
    delete ffsReport;
    ffsReport = new FfsReport(model);

    // Allow enter/return pressing to scroll tree view
    ui->parserMessagesListWidget->installEventFilter(this);
    ui->finderMessagesListWidget->installEventFilter(this);

    // Detect and set UI light or dark mode
#if QT_VERSION_MAJOR >= 6
#if QT_VERSION_MINOR < 5
#if defined Q_OS_WIN
    QSettings settings("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                       QSettings::NativeFormat);
    if (settings.value("AppsUseLightTheme", 1).toInt() == 0) {
        darkMode = true;
        QApplication::setStyle(QStyleFactory::create("Fusion"));
        QApplication::setPalette(QApplication::style()->standardPalette());
    }
#else
    const QPalette palette = QApplication::palette();
    const QColor & color = palette.color(QPalette::Active, QPalette::Base);
    if (color.lightness() < 127) { // TreeView has dark background
        darkMode = true;
    }
#endif // defined Q_OS_WIN
#else  // QT_VERSION_MINOR >= 5
    // Qt 6.5.0 added proper support for dark UI mode, including detection and notification on mode change
    // It also supposed to work in all OSes, but still requires the Fusion style on Windows, which main() sets
    auto styleHints = QGuiApplication::styleHints();
    darkMode = styleHints->colorScheme() == Qt::ColorScheme::Dark;

#if defined Q_OS_WIN
    QApplication::setPalette(QApplication::style()->standardPalette());
#endif
#endif // QT_VERSION_MINOR
#endif // QT_VERSION_MAJOR
}

#if QT_VERSION_MAJOR >= 6 && QT_VERSION_MINOR >= 5
void UEFITool::updateUiForNewColorScheme(Qt::ColorScheme scheme)
{
    darkMode = scheme == Qt::ColorScheme::Dark;
    QApplication::setPalette(QApplication::style()->standardPalette());

    QModelIndex current = currentItem();
    const Qt::GlobalColor headerColor = darkMode ? Qt::darkGreen : Qt::green;
    selectedHexView.setBackground(0, model->headerSize(current), headerColor);
}
#endif

void UEFITool::updateRecentFilesMenu(const QString & fileName)
{
    // Update list
    if (!fileName.isEmpty()) {
        recentFiles.removeAll(fileName);
        recentFiles.removeAll(QDir::toNativeSeparators(fileName));
        recentFiles.prepend(fileName);
        while (recentFiles.size() > 21) {
            recentFiles.removeLast();
        }
    }

    // Delete old actions
    for (QAction* action : recentFileActions) {
        ui->menuFile->removeAction(action);
        delete action;
    }
    recentFileActions.clear();

    if (!recentFiles.isEmpty()) {
        int key = 0;

        // Enable "Clear recently opened files list" action
        ui->actionClearRecentlyOpenedFilesList->setEnabled(true);

        // Insert new actions before "Clear recently opened files list"
        for (const QString & path : recentFiles) {
            // A menu shows a single & as the underlined access key that follows it, so a path shows its & doubled
            QString text = QDir::toNativeSeparators(path);
            QAction* action = new QAction(text.replace(QChar('&'), QString("&&")), this);
            if (++key < 10)
                action->setShortcut(QKeySequence(Qt::ALT | (Qt::Key_0 + key)));
            else if (key == 10)
                action->setShortcut(QKeySequence(Qt::ALT | Qt::Key_0));

            connect(action, SIGNAL(triggered()), this, SLOT(openRecentImageFile()));
            action->setData(path);
            ui->menuFile->insertAction(ui->actionClearRecentlyOpenedFilesList, action);
            recentFileActions.append(action);
        }
        // Finally, insert a separator after the list and before "Clear recently opened files list" action
        recentFileActions.append(ui->menuFile->insertSeparator(ui->actionClearRecentlyOpenedFilesList));
    }
    else {
        // Disable "Clear recently opened files list" action
        ui->actionClearRecentlyOpenedFilesList->setEnabled(false);
    }
}

void UEFITool::populateUi(const QItemSelection & selected)
{
    if (selected.isEmpty()) {
        return;
    }

    populateUi(selected.indexes().at(0));
}

// An inserted item isn't in the tree, so there is nothing to see or to do but to take it back
void UEFITool::showNoItem()
{
    ui->infoEdit->clear();
    enableDock(ui->infoDock, false);
    selectedHexView.clearMetadata();
    selectedHexView.setData(QByteArray());
    enableDock(ui->hexViewDock, false);
    for (QAction* action :
         { ui->actionHashes, ui->actionHexView, ui->actionBodyHexView, ui->actionUncompressedHexView,
           ui->actionExtract, ui->actionExtractBody, ui->actionExtractUncompressed, ui->actionViewPicture,
           ui->actionPlaySound, ui->actionCopyItemName, ui->actionExpandItemRecursively,
           ui->actionCollapseItemRecursively })
        action->setEnabled(false);
    fillReferencedItems(QModelIndex());
    ui->menuItemActions->setEnabled(true);
    ui->menuMessageActions->setEnabled(false);
}

void UEFITool::populateUi(const QModelIndex & shown)
{
    // Check sanity
    if (!shown.isValid()) {
        return;
    }
    updateChangeActions();
    const QModelIndex current = changedModel->mapToSource(shown);
    if (!current.isValid()) {
        showNoItem();
        return;
    }

    UINT8 type = model->type(current);

    // Set info text
    ui->infoEdit->setPlainText(model->info(current));
    enableDock(ui->infoDock, true);

    // Set Hex view
    selectedHexView.clearMetadata();
    const Qt::GlobalColor headerColor = darkMode ? Qt::darkGreen : Qt::green;
    selectedHexView.setBackground(0, model->headerSize(current), headerColor);
    selectedHexView.setData(model->full(current));
    enableDock(ui->hexViewDock, true);

    // The item menu is the same for all types, and entries for what an item doesn't have are gray. With free space
    // there is nothing to do
    ui->menuItemActions->setEnabled(type != Types::FreeSpace);

    bool empty = model->hasEmptyHeader(current) && model->hasEmptyBody(current) && model->hasEmptyTail(current);
    ui->actionHashes->setDisabled(empty);

    // Enable actions
    ui->actionHexView->setDisabled(empty);
    ui->actionBodyHexView->setDisabled(model->hasEmptyBody(current));
    ui->actionUncompressedHexView->setDisabled(model->hasEmptyUncompressedData(current));
    ui->actionExtract->setDisabled(empty);
    fillReferencedItems(current);
    ui->actionCopyItemName->setDisabled(model->name(current).isEmpty());
    ui->actionExpandItemRecursively->setEnabled(model->rowCount(current) > 0);
    ui->actionCollapseItemRecursively->setEnabled(model->rowCount(current) > 0);

    ui->actionExtractBody->setDisabled(model->hasEmptyBody(current));
    ui->actionExtractUncompressed->setDisabled(model->hasEmptyUncompressedData(current));
    const bool isOpenable = !itemFileExtension(type, model->subtype(current)).isEmpty();
    ui->actionViewPicture->setEnabled(isOpenable && type == Types::Picture);
    ui->actionPlaySound->setEnabled(isOpenable && type == Types::Sound);

    ui->menuMessageActions->setEnabled(false);
}

void UEFITool::search()
{
    QSettings settings(this);
    searchDialog->restoreGeometry(settings.value("searchDialog/geometry").toByteArray());
    searchDialog->ui->tabWidget->setCurrentIndex(settings.value("searchDialog/currentScopeMode").toInt());
    UINT8 mode = settings.value("searchDialog/hexScopeMode", SEARCH_MODE_ALL).toUInt();
    searchDialog->ui->hexScopeHeaderRadioButton->setChecked(mode <= SEARCH_MODE_HEADER);
    searchDialog->ui->hexScopeBodyRadioButton->setChecked(mode == SEARCH_MODE_BODY);
    searchDialog->ui->hexScopeFullRadioButton->setChecked(mode >= SEARCH_MODE_ALL);
    mode = settings.value("searchDialog/guidScopeMode", SEARCH_MODE_HEADER).toUInt();
    searchDialog->ui->guidScopeHeaderRadioButton->setChecked(mode <= SEARCH_MODE_HEADER);
    searchDialog->ui->guidScopeBodyRadioButton->setChecked(mode == SEARCH_MODE_BODY);
    searchDialog->ui->guidScopeFullRadioButton->setChecked(mode >= SEARCH_MODE_ALL);
    mode = settings.value("searchDialog/textScopeMode", SEARCH_MODE_ALL).toUInt();
    searchDialog->ui->textScopeHeaderRadioButton->setChecked(mode == SEARCH_MODE_HEADER);
    searchDialog->ui->textScopeBodyRadioButton->setChecked(mode == SEARCH_MODE_BODY);
    searchDialog->ui->textScopeFullRadioButton->setChecked(mode == SEARCH_MODE_ALL);
    searchDialog->ui->textScopeInfoRadioButton->setChecked(mode == SEARCH_MODE_INFO);
    searchDialog->ui->textUnicodeCheckBox->setChecked(settings.value("searchDialog/textUnicode", true).toBool());
    searchDialog->ui->textCaseSensitiveCheckBox->setChecked(
        settings.value("searchDialog/textCaseSensitive", false).toBool());

    if (searchDialog->exec() != QDialog::Accepted)
        return;

    settings.setValue("searchDialog/geometry", searchDialog->saveGeometry());
    settings.setValue("searchDialog/currentScopeMode", searchDialog->ui->tabWidget->currentIndex());
    if (searchDialog->ui->hexScopeHeaderRadioButton->isChecked())
        mode = SEARCH_MODE_HEADER;
    else if (searchDialog->ui->hexScopeBodyRadioButton->isChecked())
        mode = SEARCH_MODE_BODY;
    else
        mode = SEARCH_MODE_ALL;
    settings.setValue("searchDialog/hexScopeMode", mode);
    if (searchDialog->ui->guidScopeHeaderRadioButton->isChecked())
        mode = SEARCH_MODE_HEADER;
    else if (searchDialog->ui->guidScopeBodyRadioButton->isChecked())
        mode = SEARCH_MODE_BODY;
    else
        mode = SEARCH_MODE_ALL;
    settings.setValue("searchDialog/guidScopeMode", mode);
    if (searchDialog->ui->textScopeHeaderRadioButton->isChecked())
        mode = SEARCH_MODE_HEADER;
    else if (searchDialog->ui->textScopeBodyRadioButton->isChecked())
        mode = SEARCH_MODE_BODY;
    else if (searchDialog->ui->textScopeInfoRadioButton->isChecked())
        mode = SEARCH_MODE_INFO;
    else
        mode = SEARCH_MODE_ALL;
    settings.setValue("searchDialog/textScopeMode", mode);
    settings.setValue("searchDialog/textUnicode", searchDialog->ui->textUnicodeCheckBox->isChecked());
    settings.setValue("searchDialog/textCaseSensitive", searchDialog->ui->textCaseSensitiveCheckBox->isChecked());

    int index = searchDialog->ui->tabWidget->currentIndex();
    if (index == 0) { // Hex pattern
        searchDialog->ui->hexEdit->setFocus();
        QByteArray pattern = searchDialog->ui->hexEdit->text().toLatin1().replace(" ", "");
        if (pattern.isEmpty())
            return;
        UINT8 mode;
        if (searchDialog->ui->hexScopeHeaderRadioButton->isChecked())
            mode = SEARCH_MODE_HEADER;
        else if (searchDialog->ui->hexScopeBodyRadioButton->isChecked())
            mode = SEARCH_MODE_BODY;
        else
            mode = SEARCH_MODE_ALL;
        ffsFinder->findHexPattern(pattern, mode);
        showFinderMessages();
    }
    else if (index == 1) { // GUID
        searchDialog->ui->guidEdit->setFocus();
        searchDialog->ui->guidEdit->setCursorPosition(0);
        QByteArray pattern = searchDialog->ui->guidEdit->text().toLatin1();
        if (pattern.isEmpty())
            return;
        UINT8 mode;
        if (searchDialog->ui->guidScopeHeaderRadioButton->isChecked())
            mode = SEARCH_MODE_HEADER;
        else if (searchDialog->ui->guidScopeBodyRadioButton->isChecked())
            mode = SEARCH_MODE_BODY;
        else
            mode = SEARCH_MODE_ALL;
        ffsFinder->findGuidPattern(pattern, mode);
        showFinderMessages();
    }
    else if (index == 2) { // Text string
        searchDialog->ui->textEdit->setFocus();
        QString pattern = searchDialog->ui->textEdit->text();
        if (pattern.isEmpty())
            return;
        UINT8 mode;
        if (searchDialog->ui->textScopeHeaderRadioButton->isChecked())
            mode = SEARCH_MODE_HEADER;
        else if (searchDialog->ui->textScopeBodyRadioButton->isChecked())
            mode = SEARCH_MODE_BODY;
        else if (searchDialog->ui->textScopeInfoRadioButton->isChecked())
            mode = SEARCH_MODE_INFO;
        else
            mode = SEARCH_MODE_ALL;
        ffsFinder->findTextPattern(pattern, mode, searchDialog->ui->textUnicodeCheckBox->isChecked(),
                                   (Qt::CaseSensitivity)searchDialog->ui->textCaseSensitiveCheckBox->isChecked());
        showFinderMessages();
    }
}

void UEFITool::hexView()
{
    QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    hexViewDialog->setItem(index, HexViewDialog::HexViewType::fullHexView);
    hexViewDialog->exec();
}

void UEFITool::bodyHexView()
{
    QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    hexViewDialog->setItem(index, HexViewDialog::HexViewType::bodyHexView);
    hexViewDialog->exec();
}

void UEFITool::uncompressedHexView()
{
    QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    hexViewDialog->setItem(index, HexViewDialog::HexViewType::uncompressedHexView);
    hexViewDialog->exec();
}

void UEFITool::showHashes()
{
    const QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    hashesDialog->setItem(index);
    hashesDialog->exec();
}

void UEFITool::goToBase()
{
    goToBaseDialog->ui->hexSpinBox->setFocus();
    goToBaseDialog->ui->hexSpinBox->selectAll();
    if (goToBaseDialog->exec() != QDialog::Accepted)
        return;

    UINT32 offset = (UINT32)goToBaseDialog->ui->hexSpinBox->value();
    QModelIndex index = model->findByBase(offset);
    if (index.isValid())
        selectItem(index);
    else
        ui->statusBar->showMessage(tr("No item at base %1h").arg(QString::number(offset, 16).toUpper()));
}

void UEFITool::goToAddress()
{
    goToAddressDialog->ui->hexSpinBox->setFocus();
    goToAddressDialog->ui->hexSpinBox->selectAll();
    goToAddressDialog->ui->bankComboBox->clear();

    UINT32 address;
    QModelIndex index;
    auto indexesAddressDiffs = ffsParser->getIndexesAddressDiffs();
    // Without a mapping of the whole image, only the IBB loader partitions hold addresses
    const bool partitionsOnly = ffsParser->getAddressDiff() > 0xFFFFFFFFUL;
    ReferenceTarget target;
    if (indexesAddressDiffs.size() < 2) {
        goToAddressDialog->ui->bankLabel->setVisible(false);
        goToAddressDialog->ui->bankComboBox->setVisible(false);
        if (goToAddressDialog->exec() != QDialog::Accepted)
            return;

        address = (UINT32)goToAddressDialog->ui->hexSpinBox->value();
        if (!partitionsOnly)
            index = model->findByBase(address - (UINT32)ffsParser->getAddressDiff());
        else if (!indexesAddressDiffs.empty()
                 && resolvePhysicalAddress(model, indexesAddressDiffs.at(0).first, address, target))
            index = target.item;
    }
    else {
        for (size_t i = 0; i < indexesAddressDiffs.size(); i++) {
            index = indexesAddressDiffs.at(i).first;
            QString bank = model->name(model->parent(index)) + " / " + model->name(index);
            // Boot partitions and their loaders have the same names
            if (partitionsOnly)
                bank += tr(" at base %1h").arg(QString::number(model->base(index), 16).toUpper());
            goToAddressDialog->ui->bankComboBox->addItem(bank);
        }
        goToAddressDialog->ui->bankLabel->setVisible(true);
        goToAddressDialog->ui->bankComboBox->setVisible(true);
        if (goToAddressDialog->exec() != QDialog::Accepted)
            return;

        int selected = goToAddressDialog->ui->bankComboBox->currentIndex();
        address = (UINT32)goToAddressDialog->ui->hexSpinBox->value();
        index = indexesAddressDiffs.at(selected).first;
        if (partitionsOnly)
            index = resolvePhysicalAddress(model, index, address, target) ? target.item : QModelIndex();
        else
            index = model->findByBase((UINT32)(address - indexesAddressDiffs.at(selected).second), index);
    }

    if (index.isValid())
        selectItem(index);
    else
        ui->statusBar->showMessage(tr("No item at address %1h").arg(QString::number(address, 16).toUpper()));
}

// Selecting another item fills the list anew, so an entry does that once the menu is done with it. The action
// never gets the list as its submenu, as Qt on macOS leaves an old entry in the menu when an action loses one
void UEFITool::fillReferencedItems(const QModelIndex & current)
{
    const std::vector<ReferencedItem> items = referencedItems(model, current);
    referencedItemsMenu->clear();
    for (size_t i = 0; i < items.size(); i++) {
        const QModelIndex item = items[i].item;
        QAction* action = referencedItemsMenu->addAction(QString(items[i].text).replace("&", "&&"));
        connect(action, &QAction::triggered, this, [this, item]() { selectItem(item); }, Qt::QueuedConnection);
    }
    ui->actionSelectReferencedItem->setEnabled(!items.empty());
}

void UEFITool::selectReferencedItem()
{
    const QList<QAction*> actions = referencedItemsMenu->actions();
    if (actions.size() == 1) {
        actions[0]->trigger();
    }
    else if (!actions.isEmpty()) {
        // The list opens next to the item
        const QModelIndexList selected = ui->structureTreeView->selectionModel()->selectedRows();
        const QRect rect = selected.isEmpty() ? QRect() : ui->structureTreeView->visualRect(selected[0]);
        referencedItemsMenu->popup(ui->structureTreeView->viewport()->mapToGlobal(rect.bottomLeft()));
    }
}

// Goes to an item as a click on it does. The actions work on the current item, so it has to be the selected one
void UEFITool::showItem(const QModelIndex & index)
{
    showLine(changedModel->mapFromSource(index));
}

void UEFITool::showLine(const QModelIndex & shown)
{
    ui->structureTreeView->scrollTo(shown, QAbstractItemView::PositionAtCenter);
    ui->structureTreeView->selectionModel()->setCurrentIndex(
        shown, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

// Jumps to an item from anywhere but the tree, and remembers the item it leaves
void UEFITool::selectItem(const QModelIndex & index)
{
    const QPersistentModelIndex left(currentItem());
    showItem(index);
    if (left != index)
        rememberItem(left);
}

void UEFITool::rememberItem(const QModelIndex & index)
{
    if (!index.isValid())
        return;
    itemsBack.append(index);
    if (itemsBack.size() > MAX_VISITED_ITEMS)
        itemsBack.removeFirst();
    itemsForward.clear();
    updateVisitedItemActions();
}

void UEFITool::goToVisitedItem(QList<QPersistentModelIndex> & from, QList<QPersistentModelIndex> & to)
{
    const QPersistentModelIndex left(currentItem());
    QModelIndex index;
    while (!from.isEmpty() && (!index.isValid() || left == index))
        index = from.takeLast();
    if (index.isValid() && left != index) {
        if (left.isValid())
            to.append(left);
        showItem(index);
    }
    updateVisitedItemActions();
}

void UEFITool::goBack()
{
    goToVisitedItem(itemsBack, itemsForward);
}

void UEFITool::goForward()
{
    goToVisitedItem(itemsForward, itemsBack);
}

void UEFITool::updateVisitedItemActions()
{
    ui->actionGoBack->setEnabled(!itemsBack.isEmpty());
    ui->actionGoForward->setEnabled(!itemsForward.isEmpty());
}

void UEFITool::extractAsIs()
{
    extract(EXTRACT_MODE_AS_IS);
}

void UEFITool::extractBody()
{
    extract(EXTRACT_MODE_BODY);
}

void UEFITool::extractUncompressed()
{
    extract(EXTRACT_MODE_UNCOMPRESSED);
}

// The path to save a file of a common kind to, which gets the extension that other programs know it by
static QString savedContentsPath(QWidget* const parent, const QString & name, const UINT8 type,
                                 const QString & extension)
{
    const QString kind = itemTypeToUString(type);
    return QFileDialog::getSaveFileName(parent, UEFITool::tr("Save %1 to file").arg(kind.toLower()),
                                        name + extension,
                                        UEFITool::tr("%1 files (*%2);;All files (*)").arg(kind, extension));
}

void UEFITool::extract(const UINT8 mode)
{
    QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    QByteArray extracted;
    QString name;
    USTATUS result = ffsOps->extract(index, name, extracted, mode);
    if (result) {
        QMessageBox::critical(this, tr("Extraction failed"), errorCodeToUString(result), QMessageBox::Ok);
        return;
    }

    name = QDir::toNativeSeparators(extractDir + QDir::separator() + name);

    //ui->statusBar->showMessage(name);

    UINT8 type = model->type(index);
    UINT8 subtype = model->subtype(index);
    QString path;
    const QString extension = itemFileExtension(type, subtype);
    // With a header in front of them, no program knows the contents
    const bool isBodyAlone = mode == EXTRACT_MODE_BODY || model->headerSize(index) == 0;
    if (!extension.isEmpty() && isBodyAlone)
        path = savedContentsPath(this, name, type, extension);
    else if (mode == EXTRACT_MODE_AS_IS) {
        switch (type) {
            case Types::Capsule:
                path = QFileDialog::getSaveFileName(this, tr("Save capsule to file"), name + ".cap",
                                                    tr("Capsule files (*.cap *.bin);;All files (*)"));
                break;
            case Types::Image:
                path = QFileDialog::getSaveFileName(this, tr("Save image to file"), name + ".rom",
                                                    tr("Image files (*.rom *.bin);;All files (*)"));
                break;
            case Types::Region:
            case Types::DirectoryRegion:
                path = QFileDialog::getSaveFileName(this, tr("Save region to file"), name + ".rgn",
                                                    tr("Region files (*.rgn *.bin);;All files (*)"));
                break;
            case Types::Padding:
                path = QFileDialog::getSaveFileName(this, tr("Save padding to file"), name + ".pad",
                                                    tr("Padding files (*.pad *.bin);;All files (*)"));
                break;
            case Types::Volume:
                path = QFileDialog::getSaveFileName(this, tr("Save volume to file"), name + ".vol",
                                                    tr("Volume files (*.vol *.bin);;All files (*)"));
                break;
            case Types::File:
                path = QFileDialog::getSaveFileName(this, tr("Save FFS file to file"), name + ".ffs",
                                                    tr("FFS files (*.ffs *.bin);;All files (*)"));
                break;
            case Types::Section:
                path = QFileDialog::getSaveFileName(this, tr("Save section to file"), name + ".sct",
                                                    tr("Section files (*.sct *.bin);;All files (*)"));
                break;
            case Types::AcpiTable:
                path = QFileDialog::getSaveFileName(this, tr("Save ACPI table to file"),
                                                    name + (subtype == Subtypes::AmlAcpiTable ? ".aml" : ".dat"),
                                                    tr("ACPI table files (*.aml *.dat *.bin);;All files (*)"));
                break;
            case Types::ExecutableImage:
                path =
                    QFileDialog::getSaveFileName(this, tr("Save executable image to file"),
                                                 name + (subtype == Subtypes::TeExecutableImage ? ".te" : ".efi"),
                                                 tr("Executable image files (*.efi *.te *.bin);;All files (*)"));
                break;
            default:
                path = QFileDialog::getSaveFileName(this, tr("Save object to file"), name + ".bin",
                                                    tr("Binary files (*.bin);;All files (*)"));
        }
    }
    else if (mode == EXTRACT_MODE_BODY) {
        switch (type) {
            case Types::Capsule:
                path = QFileDialog::getSaveFileName(this, tr("Save capsule body to image file"), name + ".rom",
                                                    tr("Image files (*.rom *.bin);;All files (*)"));
                break;
            case Types::Volume:
                path = QFileDialog::getSaveFileName(this, tr("Save volume body to file"), name + ".vbd",
                                                    tr("Volume body files (*.vbd *.bin);;All files (*)"));
                break;
            case Types::File:
                path = QFileDialog::getSaveFileName(this, tr("Save FFS file body to file"), name + ".fbd",
                                                    tr("FFS file body files (*.fbd *.bin);;All files (*)"));
                break;
            case Types::Section:
                if (subtype == EFI_SECTION_FIRMWARE_VOLUME_IMAGE) {
                    path =
                        QFileDialog::getSaveFileName(this, tr("Save section body to volume file"), name + ".vol",
                                                     tr("Volume files (*.vol *.bin);;All files (*)"));
                    break;
                }
                if (subtype == EFI_SECTION_PE32
                    || subtype == EFI_SECTION_TE
                    || subtype == EFI_SECTION_PIC
                    || subtype == PHOENIX_SECTION_PE32) {
                    path = QFileDialog::getSaveFileName(this, tr("Save section body to EFI executable file"),
                                                        name + ".efi",
                                                        tr("EFI executable files (*.efi *.bin);;All files (*)"));
                    break;
                }
                // Falls through - any other section is saved like an item of any other type
            default:
                path = QFileDialog::getSaveFileName(this, tr("Save object body to file"), name + ".bin",
                                                    tr("Binary files (*.bin);;All files (*)"));
        }
    }
    else
        path = QFileDialog::getSaveFileName(this, tr("Save object to file"), name + ".bin",
                                            tr("Binary files (*.bin);;All files (*)"));

    if (path.trimmed().isEmpty())
        return;

    QString problem = uFromUtf8(problemWithOutput(path, false));
    if (problem.isEmpty() && !writeFile(uToUtf8(path), extracted))
        problem = tr("Can't write %1").arg(path);
    if (!problem.isEmpty()) {
        QMessageBox::critical(this, tr("Extraction failed"), problem, QMessageBox::Ok);
        return;
    }

    extractDir = QFileInfo(path).absolutePath();
}

// Opens a copy of a picture or a sound in the program that the system has for such files. Its name and extension
// come from the kind that the parser found, never from a name in the image, as an extension can make it a program
void UEFITool::openContents()
{
    const QModelIndex index = currentItem();
    if (!index.isValid())
        return;
    const UINT8 type = model->type(index);
    const QString extension = itemFileExtension(type, model->subtype(index));
    if (extension.isEmpty())
        return;

    if (!openedContents)
        openedContents.reset(new QTemporaryDir());
    openedContentsCount++;
    const QString name = QString("%1 %2").arg(itemTypeToUString(type)).arg(openedContentsCount) + extension;
    const QString path = QDir(openedContents->path()).filePath(name);
    QString problem;
    if (!openedContents->isValid() || !writeFile(uToUtf8(path), model->body(index))) {
        problem = tr("Can't write %1").arg(path);
    }
    else {
        // What is changed in the copy doesn't come back into the image, so nobody should be able to save it there
        QFile::setPermissions(path, QFile::ReadOwner | QFile::ReadUser);
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            problem = tr("The system has no program that opens %1 files").arg(extension);
    }
    if (!problem.isEmpty())
        QMessageBox::critical(this, tr("Opening failed"), problem, QMessageBox::Ok);
}

// A message box is so narrow that this text would need a window higher than some screens. Here the lines with the
// names of the vendors fit, and what a small screen doesn't hold can be scrolled to
static void showAboutText(QWidget* parent, const QString & title, const QString & html)
{
    static const int WIDTH_IN_CHARACTERS = 110;
    static const int PERCENT_OF_SCREEN = 80;
    static const int ICON_SIZE = 64;
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    QLabel* text = new QLabel(html);
    text->setTextFormat(Qt::RichText);
    text->setTextInteractionFlags(Qt::TextBrowserInteraction);
    text->setOpenExternalLinks(true);
    text->setWordWrap(true);
    text->setAlignment(Qt::AlignTop);
    QScrollArea* area = new QScrollArea(&dialog);
    area->setFrameShape(QFrame::NoFrame);
    area->setWidgetResizable(true);
    area->setWidget(text);

    const int width = text->fontMetrics().averageCharWidth() * WIDTH_IN_CHARACTERS;
    const QSize whole(width, text->heightForWidth(width));
    const QSize screen = QGuiApplication::primaryScreen()->availableSize() * PERCENT_OF_SCREEN / 100;
    area->setMinimumSize(whole.boundedTo(screen));

    QLabel* icon = new QLabel(&dialog);
    icon->setPixmap(QIcon(":/uefitool.png").pixmap(ICON_SIZE, ICON_SIZE));
    QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
    QObject::connect(buttons, SIGNAL(accepted()), &dialog, SLOT(accept()));
    QGridLayout* layout = new QGridLayout(&dialog);
    layout->addWidget(icon, 0, 0, Qt::AlignTop);
    layout->addWidget(area, 0, 1);
    layout->addWidget(buttons, 1, 0, 1, 2);
    buttons->button(QDialogButtonBox::Ok)->setFocus();
    dialog.exec();
}

void UEFITool::about()
{
    showAboutText(
        this, tr("About UEFITool"),
        tr("<b>UEFITool %1.</b><br><br>"
           "Copyright (c) 2013-2026, Nikolaj (<b>CodeRush</b>) Schlej, Vitaly (<b>vit9696</b>) Cheptsov, <a href=https://github.com/LongSoft/UEFITool/graphs/contributors>et al</a>.<br><br>"
           "Program icon made by <a href=https://www.behance.net/alzhidkov>Alexander Zhidkov</a>.<br><br>"
           "GUI uses Qt made by <a href=https://www.qt.io>The Qt Company</a>.<br>"
           "GUI uses QHexView made by <a href=https://github.com/Dax89>Antonio Davide</a>.<br>"
           "GUI uses libwebp decoding code made by <a href=https://github.com/webmproject/libwebp>Google</a>.<br>"
           "Engine uses Tiano compression code made by <a href=https://github.com/tianocore>TianoCore developers</a>.<br>"
           "Engine uses LZMA compression code made by <a href=https://www.7-zip.org/sdk.html>Igor Pavlov</a>.<br>"
           "Engine uses XZ Embedded decompression code made by "
           "<a href=https://tukaani.org/xz/embedded.html>Lasse Collin</a> and Igor Pavlov.<br>"
           "Engine uses zlib compression code made by <a href=http://gailly.net>Jean-loup Gailly</a> and "
           "<a href=https://github.com/madler>Mark Adler</a>.<br>"
           "Engine uses Brotli compression code made by <a href=https://github.com/google/brotli>Google</a>.<br>"
           "Engine uses Zstandard compression code made by <a href=https://github.com/facebook/zstd>Meta</a>.<br>"
           "Engine uses LibTomCrypt hashing code made by <a href=https://github.com/libtom>LibTom developers</a>.<br>"
           "Engine uses SM3 hashing code made by <a href=https://github.com/Huawei>Huawei</a>.<br>"
           "Engine uses Intel ME Huffman tables made by "
           "<a href=https://github.com/ptresearch>Positive Technologies</a> and "
           "<a href=https://github.com/platomav>Plato Mavropoulos</a>, "
           "and those of older versions made by <b>bla</b>.<br>"
           "Engine uses names of AMD APCB settings made by "
           "<a href=https://github.com/oxidecomputer>Oxide Computer</a>.<br>"
           "Command line tools for Linux use musl made by "
           "<a href=https://musl.libc.org>Rich Felker, et al</a>.<br>"
           "GUID database is built with help of "
           "<a href=https://fwupd.org>Linux Vendor Firmware Service</a>.<br><br>"
           "The program is dedicated to <b>RevoGirl</b>. Rest in peace, young genius.<br><br>"
           "The program and the accompanying materials are licensed and made available under the terms and conditions of the BSD-2-Clause License.<br>"
           "The full text of the license may be found at <a href=https://opensource.org/licenses/BSD-2-Clause>OpenSource.org</a>.<br><br>"
           "<b>THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN \"AS IS\" BASIS, "
           "WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, "
           "EITHER EXPRESS OR IMPLIED.</b>"
           "")
            .arg(version));
}

void UEFITool::aboutQt()
{
    QMessageBox::aboutQt(this, tr("About Qt"));
}

// The program ends with its window, which asks about changes that aren't saved
void UEFITool::exit()
{
    close();
}

// Qt takes a window that is about to close for a closed one. So a second "Quit", such as one of the Dock, would
// end the program while the question about the changes is still open, and is ignored until that is answered
void UEFITool::closeEvent(QCloseEvent* event)
{
    QCoreApplication::instance()->installEventFilter(this);
    event->setAccepted(mayLoseChanges());
    QCoreApplication::instance()->removeEventFilter(this);
}

void UEFITool::onDockStateChange()
{
    QDockWidget* dock = qobject_cast<QDockWidget*>(sender());
    if (dock)
        updateDock(dock);
}

void UEFITool::updateDock(QDockWidget* const dock)
{
    if (!dock || dock->isHidden())
        return;
    if (!dock->widget() || !dock->widget()->layout())
        return;

    QWidget* widget = dock->titleBarWidget();
    QMargins margins = dock->widget()->layout()->contentsMargins();
    int ref = margins.left();
    margins.setTop(ref);

    if (widget) {
        dock->setTitleBarWidget(nullptr);
        delete widget;
    }

    // Floating? Using built-in title
    if (dock->isFloating()) {
        dock->widget()->layout()->setContentsMargins(margins);
        return;
    }

    widget = new QWidget();
    auto layout = new QHBoxLayout(widget);
    dock->setTitleBarWidget(widget);
    QString titleText = dock->windowTitle();

    // Tabified? Using blank title
    if (!tabifiedDockWidgets(dock).isEmpty()) {
        for (auto tabBar : findChildren<QTabBar*>()) {
            for (int i = tabBar->count() - 1; i >= 0; i--) {
                // Hope all docks have different titles
                if (titleText == tabBar->tabText(i)) {
                    layout->setContentsMargins(0, ref, 0, 0);
                    dock->widget()->layout()->setContentsMargins(ref, 0, ref, ref);
                    QPalette palette = QApplication::palette();
                    tabBar->setTabTextColor(
                        i,
                        !dock->isEnabled()      ? palette.color(QPalette::Disabled, QPalette::WindowText)
                            : dock->isVisible() ? palette.color(QPalette::Active, QPalette::WindowText)
                                                : palette.color(QPalette::Inactive, QPalette::WindowText));
                    return;
                }
            }
        }
    }

    // Docked? Setup own title with text
    layout->setContentsMargins(ref, ref / 2, ref, 0);
    auto titleLabel = new QLabel(titleText);
    layout->addWidget(titleLabel);
    dock->widget()->layout()->setContentsMargins(ref, ref / 2, ref, ref);
}

bool UEFITool::checkDock(QDockWidget* const dock)
{
    if (!dock || dock->isHidden())
        return true;
    if (!dock->widget() || !dock->widget()->layout())
        return true;

    QWidget* widget = dock->titleBarWidget();
    // floating dock - no title widget
    if (dock->isFloating())
        return widget ? false : true;
    // tabified dock - title widget with blank layout
    if (!widget || !widget->layout())
        return false;
    if (!tabifiedDockWidgets(dock).isEmpty())
        return true;
    // sticked dock - title widget with layout with text widget(s)
    return widget->layout()->findChildren<QLabel*>().isEmpty() ? false : true;
}

void UEFITool::enableDock(QDockWidget* const dock, const bool enable)
{
    if (!dock)
        return;

    dock->setEnabled(enable);
    updateDock(dock);
}

void UEFITool::checkAndUpdateDocks()
{
    for (auto dock : findChildren<QDockWidget*>()) {
        if (!checkDock(dock))
            updateDock(dock);
    }
}

// A locked dock can't be moved, floated or closed by an accidental drag, while Reset docks layout still
// arranges them. A floating dock is docked first, as it couldn't be docked again by hand once locked
void UEFITool::lockDocks(const bool locked)
{
    QDockWidget::DockWidgetFeatures unlocked = QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable;
    // floating QDockWidgets are defective in Wayland
    if (!QGuiApplication::platformName().contains("wayland", Qt::CaseInsensitive))
        unlocked |= QDockWidget::DockWidgetFloatable;
    for (auto dock : findChildren<QDockWidget*>()) {
        if (locked && dock->isFloating())
            dock->setFloating(false);
        dock->setFeatures(locked ? QDockWidget::NoDockWidgetFeatures : unlocked);
    }
}

void UEFITool::resetDocks()
{
    selectedHexView.setReadOnly(true);

    // A dock that is put next to another one keeps its old place as well, unless it is taken out first. That hides
    // it
    const QList<QDockWidget*> docks = findChildren<QDockWidget*>();
    for (auto dock : docks)
        removeDockWidget(dock);

    addDockWidget(Qt::LeftDockWidgetArea, ui->structureTreeDock);
    addDockWidget(Qt::RightDockWidgetArea, ui->infoDock);
    addDockWidget(Qt::BottomDockWidgetArea, ui->parserMessagesDock);
    tabifyDockWidget(ui->parserMessagesDock, ui->securityDock);
    tabifyDockWidget(ui->securityDock, ui->verificationDock);
    tabifyDockWidget(ui->verificationDock, ui->finderMessagesDock);
    tabifyDockWidget(ui->finderMessagesDock, ui->bruteForceDock);
    tabifyDockWidget(ui->bruteForceDock, ui->builderMessagesDock);
    tabifyDockWidget(ui->infoDock, ui->hexViewDock);
    for (auto dock : docks)
        dock->setHidden(false);
    ui->parserMessagesDock->raise();
    ui->infoDock->raise();

    QSize mainSize = size();
    int totalWidth = mainSize.width();
    const int leftWidth = static_cast<int>(totalWidth * TREE_PART);
    resizeDocks({ ui->structureTreeDock, ui->infoDock }, { leftWidth, totalWidth - leftWidth }, Qt::Horizontal);

    int totalHeight = mainSize.height();
    int topHeight = totalHeight * 4 / 5;
    resizeDocks({ ui->structureTreeDock, ui->parserMessagesDock }, { topHeight, totalHeight - topHeight },
                Qt::Vertical);

    QMargins margins = ui->structureTreeWidgetContents->layout()->contentsMargins();

    for (auto dock : docks) {
        dock->setContentsMargins(0, 0, 0, 0);
        dock->layout()->setContentsMargins(0, 0, 0, 0);
        dock->widget()->setContentsMargins(0, 0, 0, 0);
        dock->widget()->layout()->setContentsMargins(margins);
        dock->setWindowFlags(dock->windowFlags() | Qt::WindowTitleHint);
        dock->setHidden(false); // New flags hide it again
        updateDock(dock);
    }
}

void UEFITool::openImageFile()
{
    QString path = QFileDialog::getOpenFileName(
        this, tr("Open BIOS image file"), openImageDir,
        tr("BIOS image files (*.rom *.bin *.cap *.scap *.bio *.fd *.wph *.dec);;All files (*)"));
    openImageFile(path);
}

void UEFITool::openImageFileInNewWindow()
{
    QString path = QFileDialog::getOpenFileName(
        this, tr("Open BIOS image file in new window"), openImageDir,
        tr("BIOS image files (*.rom *.bin *.cap *.scap *.bio *.fd *.wph *.dec);;All files (*)"));
    if (path.trimmed().isEmpty())
        return;
    // An update can have moved the program away while it runs
    if (!QProcess::startDetached(currentProgramPath, QStringList(path))) {
        const QString text = tr("Can't start %1").arg(QDir::toNativeSeparators(currentProgramPath));
        QMessageBox::critical(this, tr("Opening in new window failed"), text, QMessageBox::Ok);
    }
}

void UEFITool::openRecentImageFile()
{
    QAction* action = qobject_cast<QAction*>(sender());
    if (action) {
        QString fileName = action->data().toString();
        if (!fileName.isEmpty()) {
            openImageFile(fileName);
        }
    }
}

void UEFITool::openImageFile(QString path)
{
    // The window takes no input while it parses, or behind a dialog, but the system could still hand it a file.
    // That would take the image away under what goes on
    if (parsing || QApplication::activeModalWidget() || path.trimmed().isEmpty())
        return;

    QFileInfo fileInfo = QFileInfo(path);

    if (!fileInfo.exists()) {
        ui->statusBar->showMessage(tr("Please select existing file"));
        return;
    }

    // A file that can't be read asks nothing. The question about the changes can save the new image under this
    // very name, so the file is read after it
    QFile inputFile(path);
    QString problem;
    if (!inputFile.open(QFile::ReadOnly))
        problem = tr("Can't open input file for reading");
    else if (inputFile.size() > INT32_MAX)
        problem = tr("The file is too large for an image");
    else if (inputFile.size() == 0)
        problem = tr("The file is empty");
    inputFile.close();
    if (problem.isEmpty() && !mayLoseChanges())
        return;
    // A read can break off, and the part that came isn't the image
    QByteArray buffer;
    if (problem.isEmpty() && !readFile(uToUtf8(path), buffer))
        problem = tr("Can't read the whole input file");
    if (!problem.isEmpty()) {
        QMessageBox::critical(this, tr("Image parsing failed"), problem, QMessageBox::Ok);
        return;
    }
    parseImage(buffer, path);
}

// The bytes and path of the image parsed last are kept, also when its parse fails, so a brute-force search runs
// on the same bytes, whatever the file holds by then, and nothing goes on with the image before
void UEFITool::parseImage(const QByteArray & buffer, const QString & path)
{
    const QFileInfo fileInfo = QFileInfo(path);
    parsedImage = buffer;
    currentPath = path;
    currentDir = fileInfo.absolutePath();
    openImageDir = currentDir;

    init();
    setWindowTitle(tr("UEFITool %1 - %2").arg(version).arg(fileInfo.fileName()));

    // Parse the image
    parsing = true;
    progressTimer.start();
    USTATUS result = ffsParser->parse(buffer);
    parsing = false;
    changedModel->setImage(model);
    ui->statusBar->clearMessage();
    showParserMessages();
    showBruteForceFinds();
    if (result) {
        // The tree shows what the parse got to, and the search can find more in an image the parse fails on
        const bool anyItem = model->rowCount(QModelIndex()) > 0;
        enableDock(ui->structureTreeDock, anyItem);
        ui->actionBruteForce->setEnabled(!ffsParser->getBruteForce() && anyItem);
        QMessageBox::critical(this, tr("Image parsing failed"), errorCodeToUString(result), QMessageBox::Ok);
        return;
    }
    else {
        ui->statusBar->showMessage(tr("Opened: %1").arg(fileInfo.fileName()));
    }
    // The items a brute-force search adds aren't in the image a second time, so they can't be changed
    if (ffsParser->getBruteForce())
        refuseChanges(tr("Changes need the image without the items of the brute-force search. Open it again to "
                         "change it."));
    else
        changer->setImage(buffer, model, ffsParser->getMessages());
    ffsParser->outputInfo();
    enableDock(ui->structureTreeDock, true);

    // Enable or disable the Security and Verification tabs
    showVerification();
    showSecurityInfo();

    // Enable search
    ui->actionSearch->setEnabled(true);
    // The brute-force search runs once for an opened image
    ui->actionBruteForce->setEnabled(!ffsParser->getBruteForce());

    // Enable goToBase and goToAddress
    ui->actionGoToBase->setEnabled(true);
    if (ffsParser->getAddressDiff() <= UINT32_MAX || !ffsParser->getIndexesAddressDiffs().empty())
        ui->actionGoToAddress->setEnabled(true);

    // Enable generateReport and exportTree
    ui->actionGenerateReport->setEnabled(true);
    ui->actionExportTree->setEnabled(true);

    // Enable exporting the Boot Guard public keys the image has
    ui->actionExportDiscoveredKeys->setEnabled(!ffsParser->getPublicKeys().empty());

    // Enable saving GUIDs
    ui->actionExportDiscoveredGuids->setEnabled(!guidDatabaseFromTreeRecursive(model, model->index(0, 0)).empty());

    // Update menu
    updateRecentFilesMenu(currentPath);

    showItem(model->index(0, 0, QModelIndex()));

    // The Parser tab is the one in front, whatever the others have. Only after a brute-force search it is the tab
    // of the search, the tree shows the first item it found, and the status bar how many, as its last message does
    if (ffsParser->getBruteForce()) {
        ui->bruteForceDock->raise();
        if (ui->bruteForceTableWidget->rowCount() > 0)
            ui->bruteForceTableWidget->setCurrentCell(0, 0);
        const UINT32 found = ffsParser->getBruteForceItemCount();
        ui->statusBar->showMessage(found == 0 ? tr("Brute-force search found nothing new")
                                              : tr("Brute-force search found %1 new items").arg(found));
    }
}

// The menu "Messages" is for the list or table of messages that was used last, by the mouse or the keys
void UEFITool::useMessages(QAbstractItemView* const view)
{
    messagesView = view;
    const bool hasLines = view && view->model()->rowCount() > 0;
    ui->menuMessageActions->setEnabled(hasLines);
    ui->actionMessagesCopy->setEnabled(hasLines && view->currentIndex().isValid());
    ui->actionMessagesCopyAll->setEnabled(hasLines);
    ui->actionMessagesClear->setEnabled(hasLines && qobject_cast<QListWidget*>(view));
}

// The tabs with lines that can be copied
std::vector<QAbstractItemView*> UEFITool::messageViews() const
{
    return { ui->parserMessagesListWidget, ui->finderMessagesListWidget, ui->bruteForceTableWidget,
             ui->verificationTableWidget };
}

// A table row as text, with its cells separated by tabs, or the table's header for row -1
static QString tableRowText(const QTableWidget* table, const int row)
{
    QStringList cells;
    for (int column = 0; column < table->columnCount(); column++) {
        const QTableWidgetItem* item = row < 0 ? table->horizontalHeaderItem(column) : table->item(row, column);
        cells << (item ? item->text() : QString());
    }
    return cells.join("\t");
}

void UEFITool::copyMessage()
{
    if (!messagesView || !messagesView->currentIndex().isValid())
        return;
    const int row = messagesView->currentIndex().row();
    if (QListWidget* list = qobject_cast<QListWidget*>(messagesView)) // Tabs with messages
        clipboard->setText(list->item(row)->text());
    else if (QTableWidget* table = qobject_cast<QTableWidget*>(messagesView)) // The other tabs
        clipboard->setText(tableRowText(table, row));
}

void UEFITool::copyAllMessages()
{
    if (!messagesView || messagesView->model()->rowCount() == 0)
        return;
    QString text;
    if (QListWidget* list = qobject_cast<QListWidget*>(messagesView)) { // Tabs with messages
        for (int i = 0; i < list->count(); i++)
            text.append(list->item(i)->text()).append("\n");
    }
    else if (QTableWidget* table = qobject_cast<QTableWidget*>(messagesView)) { // The other tabs
        for (int row = -1; row < table->rowCount(); row++)
            text.append(tableRowText(table, row)).append("\n");
    }
    clipboard->setText(text);
}

void UEFITool::clearMessages()
{
    // The parser's messages are shown once, right after parsing, so clearing their list is enough. The next
    // search shows the messages of the earlier ones again
    if (QListWidget* list = qobject_cast<QListWidget*>(messagesView))
        list->clear();
    if (messagesView == ui->finderMessagesListWidget && ffsFinder) // Search tab
        ffsFinder->clearMessages();
    useMessages(messagesView);
}

// The search runs as part of a parse, so the image parsed last is parsed again with it, and the next image opened
// is parsed without it
void UEFITool::bruteForceSearch()
{
    if (parsing || currentPath.isEmpty() || !mayLoseChanges())
        return;
    const QByteArray buffer = parsedImage;
    const QString path = currentPath;
    bruteForceRequested = true;
    parseImage(buffer, path);
    bruteForceRequested = false;
}

// The parse runs in the GUI thread, so the callback updates the status bar and lets the window repaint, at most
// every 100 ms. User input waits until the parse is done, as the tree is still being built
bool UEFITool::parseProgress(void* context, const UINT8 phase, const UINT64 done, const UINT64 total)
{
    UEFITool* window = static_cast<UEFITool*>(context);
    if (window->progressTimer.elapsed() < 100)
        return true;
    window->progressTimer.restart();

    QString name;
    switch (phase) {
        case FfsParser::ParsePhaseFirstPass:  name = tr("Parsing"); break;
        case FfsParser::ParsePhaseSecondPass: name = tr("Checking FIT and Boot Guard"); break;
        case FfsParser::ParsePhaseBruteForce: name = tr("Brute-force search"); break;
        case FfsParser::ParsePhaseTreeCheck:  name = tr("Checking the tree"); break;
        default:                              name = tr("Parsing"); break;
    }
    // Phases that report only their start and end have no percentage worth showing
    if (total > 1)
        window->ui->statusBar->showMessage(tr("%1: %2%").arg(name).arg((int)(done * 100 / total)));
    else
        window->ui->statusBar->showMessage(name);
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    return true;
}

// Emit double click signal of QListWidget on enter/return key pressed
bool UEFITool::eventFilter(QObject* obj, QEvent* event)
{
    if (event->type() == QEvent::Quit) { // Only while the window is about to close
        event->ignore();
        return true;
    }
    if (event->type() == QEvent::KeyPress) {
        QKeyEvent* key = static_cast<QKeyEvent*>(event);

        if (key->key() == Qt::Key_Enter || key->key() == Qt::Key_Return) {
            QListWidget* list = qobject_cast<QListWidget*>(obj);

            if (list != NULL && list->currentItem() != NULL)
                emit list->itemDoubleClicked(list->currentItem());
        }
    }

    return QObject::eventFilter(obj, event);
}

void UEFITool::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasFormat("text/uri-list"))
        event->acceptProposedAction();
}

void UEFITool::dropEvent(QDropEvent* event)
{
    // What is dragged can say that it is a list of files and have none
    const QList<QUrl> files = event->mimeData()->urls();
    if (parsing || files.isEmpty())
        return;
    openImageFile(files.first().toLocalFile());
}

// What a message in a list is about: an item, and for a search result the place of the match in the item's data
enum MessageRoles { IndexRole = Qt::UserRole, OffsetRole, SizeRole };

// Adds a message to a list. A double click on it opens the item it is about
static QListWidgetItem* addMessage(QListWidget* list, const QString & text, const QModelIndex & index)
{
    QListWidgetItem* item = new QListWidgetItem(text, NULL, 0);
    item->setData(IndexRole, QByteArray(reinterpret_cast<const char*>(&index), sizeof(index)));
    list->addItem(item);
    return item;
}

// Errors stand first, then warnings, then facts. Messages of one level keep the order they were added in
void UEFITool::showParserMessages()
{
    ui->parserMessagesListWidget->clear();
    if (!ffsParser)
        return;

    const std::vector<Message> messages = ffsParser->getMessages();
    const UINT8 levels[] = { MessageLevels::Error, MessageLevels::Warning, MessageLevels::Info };
    for (const UINT8 level : levels) {
        for (const auto & msg : messages) {
            if (msg.level != level)
                continue;

            const QString number =
                messageLevelToUString(level) + QString(" ") + messageNumberToUString(msg.number);
            addMessage(ui->parserMessagesListWidget, number + QString(": ") + msg.text, msg.index);
        }
    }

    enableDock(ui->parserMessagesDock, true);
    ui->parserMessagesDock->raise();
    ui->parserMessagesListWidget->scrollToTop();
}

void UEFITool::showFinderMessages()
{
    ui->finderMessagesListWidget->clear();
    if (!ffsParser)
        return;

    const std::vector<FinderMessage> messages = ffsFinder->getMessages();

    for (const auto & msg : messages) {
        QListWidgetItem* item = addMessage(ui->finderMessagesListWidget, msg.text, msg.index);
        item->setData(OffsetRole, msg.offset);
        item->setData(SizeRole, msg.size);
    }

    enableDock(ui->finderMessagesDock, true);
    ui->finderMessagesDock->raise();
    ui->finderMessagesListWidget->scrollToBottom();
}

// Lists the items the brute-force search found in a table with the tree's columns and the item each was found
// in, as a find can be a copy of an item the tree already had elsewhere. The tree is opened down to each find
void UEFITool::showBruteForceFinds()
{
    if (!ffsParser || !ffsParser->getBruteForce())
        return;

    // The tab is shown before the table is filled, so the last column stretches to the width of the shown table
    const std::vector<QModelIndex> finds = ffsParser->getBruteForceFinds();
    enableDock(ui->bruteForceDock, true);
    ui->bruteForceDock->setWindowTitle(tr("Brute-force (%1)").arg(finds.size()));
    ui->bruteForceTableWidget->clear();
    ui->bruteForceTableWidget->setRowCount((int)finds.size());
    ui->bruteForceTableWidget->setColumnCount(7);
    ui->bruteForceTableWidget->setHorizontalHeaderLabels(QStringList()
                                                         << tr("Found in")
                                                         << tr("Offset")
                                                         << tr("Size")
                                                         << tr("Type")
                                                         << tr("Subtype")
                                                         << tr("Name")
                                                         << tr("Text"));
    ui->bruteForceTableWidget->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->bruteForceTableWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->bruteForceTableWidget->setSelectionMode(QAbstractItemView::SingleSelection);
    ui->bruteForceTableWidget->horizontalHeader()->setStretchLastSection(true);

    for (size_t i = 0; i < finds.size(); i++) {
        const QModelIndex index = finds[i];
        // Items in decompressed data have no offset in the image
        const QModelIndex parent = index.parent();
        const bool hasBase = !model->compressed(index) || (parent.isValid() && !model->compressed(parent));
        QString foundIn = model->name(parent);
        if (!model->text(parent).isEmpty())
            foundIn += QString(" ") + model->text(parent);
        const QStringList columns = QStringList()
            << foundIn
            << (hasBase ? usprintf("%08Xh", model->base(index)) : tr("decompressed"))
            << usprintf("%08Xh", model->fullSize(index))
            << itemTypeToUString(model->type(index))
            << itemSubtypeToUString(model->type(index), model->subtype(index))
            << model->name(index)
            << model->text(index);
        for (int j = 0; j < columns.size(); j++) {
            QTableWidgetItem* item = new QTableWidgetItem(columns[j]);
            item->setData(Qt::UserRole, QByteArray(reinterpret_cast<const char*>(&index), sizeof(index)));
            ui->bruteForceTableWidget->setItem((int)i, j, item);
        }
        findsDelegate->finds.insert(index.internalPointer());
        for (QModelIndex ancestor = parent; ancestor.isValid(); ancestor = ancestor.parent())
            ui->structureTreeView->expand(changedModel->mapFromSource(ancestor));
    }

    resizeTableColumns(ui->bruteForceTableWidget);
}

void UEFITool::scrollTreeView(QListWidgetItem* item)
{
    if (!item)
        return;

    QByteArray second = item->data(IndexRole).toByteArray();
    QModelIndex index = second.isEmpty()
        ? QModelIndex()
        : model->updatedIndex(reinterpret_cast<const QModelIndex*>(second.constData()));
    if (!index.isValid())
        return;
    selectItem(index);

    // The hex view goes to the match of a search result, and to the start of the item for any other message. Its
    // tab isn't raised, so who reads the information of each item found can go on
    QHexCursor* cursor = selectedHexView.hexCursor();
    cursor->move(item->data(OffsetRole).toLongLong());
    cursor->selectSize(item->data(SizeRole).toLongLong());
}

void UEFITool::scrollTreeView(QTableWidgetItem* item)
{
    if (!item)
        return;

    QByteArray second = item->data(Qt::UserRole).toByteArray();
    QModelIndex index = second.isEmpty()
        ? QModelIndex()
        : model->updatedIndex(reinterpret_cast<const QModelIndex*>(second.constData()));
    if (index.isValid()) {
        selectItem(index);
    }
}

void UEFITool::contextMenuEvent(QContextMenuEvent* event)
{
    if (!event)
        return;

    QPoint gp = event->globalPos();
    for (QAbstractItemView* view : messageViews()) {
        // The checks involving underMouse do not work well enough on macOS, and result in right-click sometimes
        // not showing any context menu at all. Most likely it is a bug in Qt, which does not affect other systems.
        // For this reason we reimplement this manually. The docks of a tab group lie on top of each other, so
        // only the view in front takes the click
        if (!view->isVisible() || !view->rect().contains(view->mapFromGlobal(gp)))
            continue;
        // A right click makes its line the current one
        const QModelIndex line = view->indexAt(view->viewport()->mapFromGlobal(gp));
        if (line.isValid())
            view->setCurrentIndex(line);
        useMessages(view);
        ui->menuMessageActions->exec(gp);
        return;
    }

    QPoint pt = event->pos();
    if (!ui->structureTreeView->rect().contains(ui->structureTreeView->mapFromGlobal(gp))) {
        QWidget* widget = childAt(pt);
        while (widget) {
            if (qobject_cast<QDockWidget*>(widget))
                return;
            widget = widget->parentWidget();
        }
        QMenu* menu = this->createPopupMenu();
        if (menu) {
            menu->exec(gp);
            menu->deleteLater();
        }
    }

    const QModelIndex shown = ui->structureTreeView->indexAt(ui->structureTreeView->viewport()->mapFrom(this, pt));
    if (!shown.isValid()) {
        return;
    }

    // There is nothing to do with free space, but an inserted item can be taken back
    const QModelIndex index = changedModel->mapToSource(shown);
    if (!index.isValid() || model->type(index) != Types::FreeSpace) {
        // Several referenced items are listed right there
        QList<QAction*> actions = ui->menuItemActions->actions();
        if (ui->actionSelectReferencedItem->isEnabled() && referencedItemsMenu->actions().size() > 1)
            actions.replace(actions.indexOf(ui->actionSelectReferencedItem), referencedItemsMenu->menuAction());
        QMenu::exec(actions, gp);
    }
}

// Restoring the dock layout a second time can make Qt use freed layout items it kept from the first one,
// so the window geometry and state are restored only once, from startup(), and not with the other settings
void UEFITool::readWindowSettings()
{
    QSettings settings(this);
    restoreGeometry(settings.value("mainWindow/geometry").toByteArray());
    if (false == restoreState(settings.value("mainWindow/windowState").toByteArray(), DOCKS_LAYOUT_VERSION)) {
        // We need to reset the UI for state version transition here to prevent a possible crash
        resetDocks();
    }
}

// The columns from the name to the subtype keep the widths the user gives them, and the text takes the rest. Until
// then they have room for this many characters, which fits the GUID of a file in a volume, the names of nearly all
// types and those of the common subtypes, with one character for the margins
static const int startingCharacters[] = { 46, 9, 21, 16 };
static const int savedColumns = sizeof(startingCharacters) / sizeof(startingCharacters[0]);
static const int widthStep = 5; // Starting widths are rounded up to a multiple of this many pixels

static QString columnWidthKey(const int column)
{
    return QString("tree/columnWidth%1").arg(column);
}

void UEFITool::readSettings()
{
    QSettings settings(this);
    // Docks are locked unless the user unlocked them, so a stray drag can't take one apart from the others
    ui->actionLockDocks->setChecked(settings.value("mainWindow/docksLocked", true).toBool());
    openImageDir = settings.value("paths/openImageDir", ".").toString();
    openGuidDatabaseDir = settings.value("paths/openGuidDatabaseDir", ".").toString();
    openKeyDatabaseDir = settings.value("paths/openKeyDatabaseDir", ".").toString();
    extractDir = settings.value("paths/extractDir", ".").toString();
    recentFiles = settings.value("paths/recentFiles").toStringList();

    // Set monospace font
    QString fontName;
    int fontSize;
#if defined Q_OS_MACOS
    fontName = settings.value("mainWindow/fontName", QString("Menlo")).toString();
    fontSize = settings.value("mainWindow/fontSize", 10).toInt();
#elif defined Q_OS_WIN
    fontName = settings.value("mainWindow/fontName", QString("Consolas")).toString();
    fontSize = settings.value("mainWindow/fontSize", 9).toInt();
#else
    fontName = settings.value("mainWindow/fontName", QString("Courier New")).toString();
    fontSize = settings.value("mainWindow/fontSize", 10).toInt();
#endif
    currentFont = QFont(fontName, fontSize);
    currentFont.setStyleHint(QFont::Monospace);
    QApplication::setFont(currentFont);
    QFont hexFont = currentFont;
    hexFont.setStretch(QFont::SemiCondensed);
    selectedHexView.setFont(hexFont);

    // In whole pixels, as Windows draws the characters at its usual scale. The exact average is less there
    const int characterWidth = QFontMetrics(currentFont).averageCharWidth();
    for (int i = 0; i < savedColumns; i++) {
        const int steps = qCeil(static_cast<double>(startingCharacters[i] * characterWidth) / widthStep);
        const int startingWidth = steps * widthStep;
        ui->structureTreeView->setColumnWidth(i, settings.value(columnWidthKey(i), startingWidth).toInt());
    }

    // Update recent files list in menu
    updateRecentFilesMenu();
}

void UEFITool::writeSettings()
{
    QSettings settings(this);
    settings.setValue("mainWindow/geometry", saveGeometry());
    settings.setValue("mainWindow/windowState", saveState(DOCKS_LAYOUT_VERSION));
    for (int i = 0; i < savedColumns; i++)
        settings.setValue(columnWidthKey(i), ui->structureTreeView->columnWidth(i));
    settings.setValue("mainWindow/docksLocked", ui->actionLockDocks->isChecked());
    settings.setValue("mainWindow/fontName", currentFont.family());
    settings.setValue("mainWindow/fontSize", currentFont.pointSize());
    settings.setValue("paths/openImageDir", openImageDir);
    settings.setValue("paths/openGuidDatabaseDir", openGuidDatabaseDir);
    settings.setValue("paths/openKeyDatabaseDir", openKeyDatabaseDir);
    settings.setValue("paths/extractDir", extractDir);
    settings.setValue("paths/recentFiles", recentFiles);
}

void UEFITool::showSecurityInfo()
{
    // Get security info
    UString secInfo = ffsParser->getSecurityInfo();
    if (secInfo.isEmpty()) {
        enableDock(ui->securityDock, false);
        return;
    }

    enableDock(ui->securityDock, true);
    ui->securityEdit->setPlainText(secInfo);
}

// What a check covers, for its column
static QString coveredText(const IntegrityCheck & check)
{
    if (check.rangeCount == 0)
        return QString();
    if (check.rangeCount == 1)
        return usprintf("%Xh bytes at base %Xh", (UINT32)check.size, check.offset);
    return usprintf("%Xh bytes in %u ranges, the first at base %Xh", (UINT32)check.size, check.rangeCount,
                    check.offset);
}

// The table has a row for each hash and signature that was checked
void UEFITool::showVerification()
{
    QTableWidget* const table = ui->verificationTableWidget;
    const std::vector<IntegrityCheck> checks = integrityChecks(model);
    if (checks.empty()) {
        enableDock(ui->verificationDock, false);
        return;
    }
    // The items with checks have a text in some images only, and an empty column would tell nothing
    bool hasTexts = false;
    for (size_t i = 0; i < checks.size() && !hasTexts; i++)
        hasTexts = !model->text(checks[i].item).isEmpty();
    QStringList columns = QStringList() << tr("Check") << tr("Result") << tr("Algorithm") << tr("Item");
    if (hasTexts)
        columns << tr("Text");
    columns << tr("Covers");
    table->setRowCount((int)checks.size());
    table->setColumnCount((int)columns.size());
    table->setHorizontalHeaderLabels(columns);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->horizontalHeader()->setStretchLastSection(true);
    for (size_t i = 0; i < checks.size(); i++) {
        const QModelIndex index = checks[i].item;
        QStringList texts = QStringList()
            << integrityMechanismToUString(checks[i].mechanism)
            << integrityResultToUString(checks[i].result)
            << hashTypeToUString(checks[i].algorithm)
            << model->name(index);
        if (hasTexts)
            texts << model->text(index);
        texts << coveredText(checks[i]);
        for (int j = 0; j < texts.size(); j++) {
            QTableWidgetItem* const item = new QTableWidgetItem(texts[j]);
            item->setData(Qt::UserRole, QByteArray(reinterpret_cast<const char*>(&index), sizeof(index)));
            table->setItem((int)i, j, item);
        }
    }
    enableDock(ui->verificationDock, true);
    resizeTableColumns(table);
}

// A file without entries would only take the loaded ones away
bool UEFITool::isDatabase(const UINT32 entryCount, const QString & problem)
{
    if (entryCount == 0)
        QMessageBox::critical(this, tr("Database not loaded"),
                              problem + "\n" + tr("The database stays as it was."), QMessageBox::Ok);
    return entryCount != 0;
}

void UEFITool::loadGuidDatabase()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Select GUID database file to load"), openGuidDatabaseDir,
                                                tr("Comma-separated values files (*.csv);;All files (*)"));
    if (!path.isEmpty()
        && isDatabase(guidsInFile(path), tr("No named GUIDs found in %1").arg(path))
        && prepareForDatabase()) {
        initGuidDatabase(path);
        offerDatabase(tr("New GUID database loaded"), tr("Apply new GUID database on the opened file?"));
        openGuidDatabaseDir = QFileInfo(path).absolutePath();
    }
}

void UEFITool::unloadGuidDatabase()
{
    if (!prepareForDatabase())
        return;
    initGuidDatabase();
    offerDatabase(tr("GUID database unloaded"), tr("Show the opened file without its names?"));
}

void UEFITool::loadDefaultGuidDatabase()
{
    if (!prepareForDatabase())
        return;
    initGuidDatabase(":/guids.csv");
    offerDatabase(tr("Default GUID database loaded"), tr("Apply default GUID database on the opened file?"));
}

void UEFITool::exportDiscoveredGuids()
{
    GuidDatabase db = guidDatabaseFromTreeRecursive(model, model->index(0, 0));
    if (!db.empty()) {
        QString path =
            QFileDialog::getSaveFileName(this, tr("Save parsed GUIDs to database"), currentPath + ".guids.csv",
                                         tr("Comma-separated values files (*.csv);;All files (*)"));
        if (!path.isEmpty() && guidDatabaseExportToFile(path, db) != U_SUCCESS)
            tellExportFailed(path);
    }
}

void UEFITool::loadKeyDatabase()
{
    QString path = QFileDialog::getOpenFileName(this, tr("Select leaked key database file to load"),
                                                openKeyDatabaseDir, tr("PEM files (*.pem);;All files (*)"));
    if (!path.isEmpty()
        && isDatabase(leakedKeysInFile(path), tr("No leaked keys found in %1").arg(path))
        && prepareForDatabase()) {
        initKeyDatabase(path);
        offerDatabase(tr("New leaked key database loaded"),
                      tr("Apply new leaked key database on the opened file?"));
        openKeyDatabaseDir = QFileInfo(path).absolutePath();
    }
}

void UEFITool::unloadKeyDatabase()
{
    if (!prepareForDatabase())
        return;
    initKeyDatabase(QString());
    offerDatabase(tr("Leaked key database unloaded"), tr("Check the opened file without its keys?"));
}

void UEFITool::loadDefaultKeyDatabase()
{
    if (!prepareForDatabase())
        return;
    initKeyDatabase(":/leakedkeys.pem");
    offerDatabase(tr("Default leaked key database loaded"),
                  tr("Apply default leaked key database on the opened file?"));
}

// Each key gets a line naming it and the image it came from, which the user can edit before loading the list
void UEFITool::exportDiscoveredKeys()
{
    std::vector<std::pair<QString, QByteArray>> keys = ffsParser->getPublicKeys();
    if (keys.empty())
        return;
    const QString fileName = QFileInfo(currentPath).fileName();
    for (size_t i = 0; i < keys.size(); i++)
        keys[i].first = tr("%1 key from %2").arg(keys[i].first, fileName);
    QString path = QFileDialog::getSaveFileName(this, tr("Save discovered public keys"), currentPath + ".keys.pem",
                                                tr("PEM files (*.pem);;All files (*)"));
    if (!path.isEmpty() && keyDatabaseExportToFile(path, keys) != U_SUCCESS)
        tellExportFailed(path);
}

void UEFITool::tellExportFailed(const QString & path)
{
    QMessageBox::critical(this, tr("Export failed"), tr("Can't write %1").arg(path), QMessageBox::Ok);
}

void UEFITool::generateReport()
{
    QString path = QFileDialog::getSaveFileName(this, tr("Save report to text file"), currentPath + ".report.txt",
                                                tr("Text files (*.txt);;All files (*)"));
    if (path.isEmpty())
        return;
    QByteArray text;
    for (const QString & line : ffsReport->generate(ffsParser->getBruteForceFinds()))
        text += line.toUtf8() + '\n';
    QFile file(path);
    if (!file.open(QFile::Text | QFile::WriteOnly) || file.write(text) != text.size() || !file.flush())
        tellExportFailed(path);
}

// Writes the tree for other programs, and beside it the image with all unpacked data, which the tree points into
void UEFITool::exportTree()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Export tree"), currentPath + ".utef",
                                                      tr("UEFITool Exchange Format (*.utef);;All files (*)"));
    if (path.trimmed().isEmpty())
        return;
    const QString dataPath = path + ".data";
    QString problem;
    for (const QString & name : { path, dataPath }) {
        if (isSameFile(uToUtf8(name), uToUtf8(currentPath)))
            problem = tr("%1 is the opened image, which stays as it is").arg(name);
        if (problem.isEmpty())
            problem = uFromUtf8(problemWithOutput(name, false));
    }
    // The dialog has asked about the file that it named, but not about the one beside it
    if (problem.isEmpty() && isThere(uToUtf8(dataPath))) {
        const QMessageBox::StandardButton answer =
            QMessageBox::question(this, tr("Export tree"), tr("%1 is already there. Replace it?").arg(dataPath),
                                  QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (answer != QMessageBox::Yes)
            return;
    }
    if (problem.isEmpty()) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        problem = writeTree(path, dataPath);
        QApplication::restoreOverrideCursor();
    }
    if (!problem.isEmpty())
        QMessageBox::critical(this, tr("Export failed"), problem, QMessageBox::Ok);
}

// Returns why it can't be written, or nothing
QString UEFITool::writeTree(const QString & path, const QString & dataPath) const
{
    const std::vector<Message> messages = ffsParser->getMessages();
    const ParsedImage image = { parsedImage, *model, messages };
    const UtefTreeWriter writer(image, "UEFITool", utefVersion(PROGRAM_VERSION));
    const UByteArray data = writer.data();
    if (data.isEmpty())
        return tr("The unpacked data are too much for one file");
    std::ostringstream stream;
    writer.write(stream, &data);
    const std::string text = stream.str();
    std::vector<NewFile> files;
    files.push_back({ uToUtf8(dataPath), data, false });
    files.push_back({ uToUtf8(path), UByteArray(text.data(), (int)text.size()), false });
    if (!writeFiles(files))
        return tr("Can't write %1").arg(path);
    return QString();
}

void UEFITool::clearRecentlyOpenedFilesList()
{
    recentFiles.clear();
    updateRecentFilesMenu();
}

void UEFITool::copyItemName()
{
    QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    clipboard->clear();
    clipboard->setText(model->name(index));
}

void UEFITool::expandItemRecursively()
{
    QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    // Expand the whole section
    recursivelyUpdateItemExpandedState(index, true);
}

void UEFITool::collapseItemRecursively()
{
    QModelIndex index = currentItem();
    if (!index.isValid())
        return;

    // Collapse the whole section
    ui->structureTreeView->collapse(changedModel->mapFromSource(index));
    recursivelyUpdateItemExpandedState(index, false);
}

void UEFITool::recursivelyUpdateItemExpandedState(QModelIndex index, bool state)
{
    if (!index.isValid())
        return;

    ui->structureTreeView->setExpanded(changedModel->mapFromSource(index), state);

    for (int i = 0; i < model->rowCount(index); i++) {
        UModelIndex current = model->index(i, 0, index);
        recursivelyUpdateItemExpandedState(current, state);
    }
}
