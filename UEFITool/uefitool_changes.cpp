/* uefitool_changes.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "uefitool.h"
#include "ui_uefitool.h"

#include "../common/buildreport.h"
#include "../common/files.h"
#include "../common/itemcopies.h"
#include "../common/listfiles.h"
#include "../common/listresolver.h"
#include "../common/utef/lines.h"
#include "../version.h"
#include "../common/formats/uefi/uefi_file.h"
#include "../common/formats/uefi/uefi_section.h"

#include "builderpanel.h"
#include "changedtreemodel.h"
#include "imagechanger.h"

#include <QDialogButtonBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

// The changes to the image: the actions that make them, their marks in the tree, and the Builder tab

struct UEFITool::ChangeAction {
    QAction* action;
    UINT8 kind;
};

std::vector<UEFITool::ChangeAction> UEFITool::changeActions() const
{
    return {
        { ui->actionInsertInto, ChangeKinds::InsertInto },
        { ui->actionInsertBefore, ChangeKinds::InsertBefore },
        { ui->actionInsertAfter, ChangeKinds::InsertBehind },
        { ui->actionReplace, ChangeKinds::Replace },
        { ui->actionReplaceBody, ChangeKinds::ReplaceBody },
        { ui->actionRemove, ChangeKinds::Remove },
        { ui->actionKeepInPlace, ChangeKinds::Keep },
    };
}

void UEFITool::prepareForChanges()
{
    changedModel = new ChangedTreeModel(this);
    ui->structureTreeView->setModel(changedModel);
    changer = new ImageChanger(this);
    builderPanel = new BuilderPanel(this);
    ui->builderMessagesWidgetContents->layout()->addWidget(builderPanel);

    for (const ChangeAction & changeAction : changeActions()) {
        const UINT8 kind = changeAction.kind;
        connect(changeAction.action, &QAction::triggered, this, [this, kind]() { changeItem(kind); });
    }
    connect(ui->actionTakeBack, &QAction::triggered, this, [this]() {
        const std::vector<UINT32> numbers = changedModel->changesAt(ui->structureTreeView->currentIndex());
        if (!numbers.empty())
            changer->takeBack(numbers.back());
    });
    connect(ui->actionTakeBackLast, &QAction::triggered, changer, &ImageChanger::takeBackLast);
    addAction(ui->actionTakeBackLast); // Its shortcut works while the menu with it is gray, as with free space
    connect(ui->actionLoadChanges, &QAction::triggered, this, &UEFITool::loadChanges);
    connect(ui->actionSaveChanges, &QAction::triggered, this, &UEFITool::saveChanges);
    connect(changer, &ImageChanger::listChanged, this, &UEFITool::showChanges);
    connect(changer, &ImageChanger::checked, this, &UEFITool::showOutcome);
    connect(ui->actionSaveImageFile, &QAction::triggered, this, &UEFITool::saveImageFile);
    connect(builderPanel, &BuilderPanel::saveAsked, this, &UEFITool::saveImageFile);
    connect(builderPanel, &BuilderPanel::logAsked, this, &UEFITool::showLog);
    connect(builderPanel, &BuilderPanel::itemAsked, this, &UEFITool::goToChange);
    connect(builderPanel, &BuilderPanel::takeBackAsked, changer, &ImageChanger::takeBack);
}

// The tree goes, and with it all that has indexes of it
void UEFITool::forgetChanges()
{
    changer->clear();
    changedModel->setImage(NULL);
    whyNoChanges.clear();
    showReport();
    updateChangeActions();
}

// The image takes no more changes until it is opened again
void UEFITool::refuseChanges(const QString & reason)
{
    changer->clear();
    changedModel->setChanges(std::vector<NumberedChange>());
    whyNoChanges = reason;
    showReport();
    updateChangeActions();
}

// An item is its line. The cell that was clicked has a column, and indexes of other columns aren't equal
QModelIndex UEFITool::currentItem() const
{
    const QModelIndex cell = ui->structureTreeView->currentIndex();
    return changedModel->mapToSource(cell.sibling(cell.row(), TreeColumns::Name));
}

// Jumps to what a line of the Builder tab is about. A new item has a line of its own in the tree
void UEFITool::goToChange(const QModelIndex & index, const UINT32 number)
{
    const QModelIndex added = changedModel->lineOfNew(number);
    if (!added.isValid()) {
        selectItem(index);
        return;
    }
    rememberItem(currentItem());
    showLine(added);
}

// The number of the change that keeps an item in place, or 0
UINT32 UEFITool::numberOfKeep(const QModelIndex & index) const
{
    const std::vector<NumberedChange> changes = changer->list();
    for (size_t i = 0; i < changes.size(); i++) {
        if (changes[i].change.kind == ChangeKinds::Keep && changes[i].change.index == index)
            return changes[i].number;
    }
    return 0;
}

void UEFITool::updateChangeActions()
{
    const QModelIndex shown = ui->structureTreeView->currentIndex();
    const QModelIndex current = currentItem();
    for (const ChangeAction & changeAction : changeActions())
        changeAction.action->setEnabled(changer->allows(current, changeAction.kind));
    ui->actionKeepInPlace->setChecked(current.isValid() && numberOfKeep(current) != 0);
    ui->actionTakeBack->setEnabled(!changedModel->changesAt(shown).empty());
    ui->actionTakeBackLast->setEnabled(!changer->list().empty());
    ui->actionLoadChanges->setEnabled(changer->takesChanges());
    ui->actionSaveChanges->setEnabled(!changer->list().empty());
    ui->actionSaveImageFile->setEnabled(!changer->list().empty());
}

// A list is of no interest any more when the last of its changes is gone
void UEFITool::forgetLists(const std::vector<NumberedChange> & changes)
{
    std::vector<LoadedList> used;
    for (size_t i = 0; i < loadedLists.size(); i++) {
        const LoadedList & list = loadedLists[i];
        bool isUsed = false;
        for (size_t k = 0; k < changes.size() && !isUsed; k++)
            isUsed = changes[k].number >= list.firstChange && changes[k].number <= list.lastChange;
        if (isUsed)
            used.push_back(list);
    }
    loadedLists = used;
}

void UEFITool::showReport()
{
    const std::vector<NumberedChange> changes = changer->list();
    forgetLists(changes);
    if (changes.empty()) {
        builderPanel->setReport(whyNoChanges, std::vector<ReportLine>());
        builderPanel->enableButtons(false, false);
        enableDock(ui->builderMessagesDock, !whyNoChanges.isEmpty());
        return;
    }
    // An image can be asked for before the changes are checked, and is saved after that
    const BuildOutcome & outcome = changer->outcome();
    const bool isChecked = !changer->isChecking();
    const QString topLine = isChecked ? verdictOf(outcome) : tr("Checking...");
    builderPanel->setReport(topLine, reportOf(*model, changes, outcome));
    builderPanel->enableButtons(!isChecked || outcome.canBeSaved(), isChecked);
    enableDock(ui->builderMessagesDock, true);
}

void UEFITool::showChanges()
{
    changedModel->setChanges(changer->list());
    showReport();
    updateChangeActions();
}

// The Builder tab says what a new change leads to. If it was closed it stays so, and Qt would keep it behind the
// others later if it were raised now
void UEFITool::showNewChange()
{
    if (!ui->builderMessagesDock->isHidden())
        ui->builderMessagesDock->raise();
}

// Says what is in the way of the changes, also if the tab was closed
void UEFITool::showRefusal()
{
    ui->builderMessagesDock->show();
    ui->builderMessagesDock->raise();
}

void UEFITool::showOutcome()
{
    showReport();
    if (!changer->outcome().refusals.empty())
        showRefusal();
}

namespace {

struct FileDialogTexts {
    QString title;
    QString filter;
};

} // namespace

static FileDialogTexts dialogForNewItem(const UINT8 typeAround)
{
    if (typeAround == Types::Volume)
        return { UEFITool::tr("Select FFS file to insert"), UEFITool::tr("FFS files (*.ffs *.bin)") };
    return { UEFITool::tr("Select section file to insert"), UEFITool::tr("Section files (*.sct *.bin)") };
}

static FileDialogTexts dialogForItem(const UINT8 type)
{
    switch (type) {
        case Types::Region:
            return { UEFITool::tr("Select region file to replace selected object"),
                     UEFITool::tr("Region files (*.rgn *.bin)") };
        case Types::Padding:
            return { UEFITool::tr("Select padding file to replace selected object"),
                     UEFITool::tr("Padding files (*.pad *.bin)") };
        case Types::Volume:
            return { UEFITool::tr("Select volume file to replace selected object"),
                     UEFITool::tr("Volume files (*.vol *.bin)") };
        case Types::File:
            return { UEFITool::tr("Select FFS file to replace selected object"),
                     UEFITool::tr("FFS files (*.ffs *.bin)") };
        case Types::Section:
            return { UEFITool::tr("Select section file to replace selected object"),
                     UEFITool::tr("Section files (*.sct *.bin)") };
    }
    return { UEFITool::tr("Select file to replace selected object"), UEFITool::tr("Binary files (*.bin)") };
}

static FileDialogTexts dialogForSectionBody(const UINT8 subtype)
{
    switch (subtype) {
        // Sections that can be packed get the bytes as they are, so any file can be right for them
        case EFI_SECTION_DISPOSABLE:
            return { UEFITool::tr("Select FFS file body file to replace body"),
                     UEFITool::tr("FFS file body files (*.fbd *.bin)") };
        case EFI_SECTION_FIRMWARE_VOLUME_IMAGE:
            return { UEFITool::tr("Select volume file to replace body"),
                     UEFITool::tr("Volume files (*.vol *.bin)") };
        case EFI_SECTION_RAW:
            return { UEFITool::tr("Select raw file to replace body"), UEFITool::tr("Raw files (*.raw *.bin)") };
        case EFI_SECTION_PE32:
        case EFI_SECTION_TE:
        case EFI_SECTION_PIC:
            return { UEFITool::tr("Select EFI executable file to replace body"),
                     UEFITool::tr("EFI executable files (*.efi *.dxe *.pei *.bin)") };
    }
    return { UEFITool::tr("Select file to replace body"), UEFITool::tr("Binary files (*.bin)") };
}

static FileDialogTexts dialogForBody(const UINT8 type, const UINT8 subtype)
{
    if (type == Types::Section)
        return dialogForSectionBody(subtype);
    if (type == Types::Volume)
        return { UEFITool::tr("Select volume body file to replace body"),
                 UEFITool::tr("Volume body files (*.vbd *.bin)") };
    if (subtype == EFI_FV_FILETYPE_ALL || subtype == EFI_FV_FILETYPE_RAW)
        return { UEFITool::tr("Select raw file to replace body"), UEFITool::tr("Raw files (*.raw *.bin)") };
    return { UEFITool::tr("Select FFS file body to replace body"),
             UEFITool::tr("FFS file body files (*.fbd *.bin)") };
}

static FileDialogTexts dialogFor(const TreeModel & model, const ImageChange & change)
{
    const UINT8 type = model.type(change.index);
    const bool isBesideItem = change.kind == ChangeKinds::InsertBefore || change.kind == ChangeKinds::InsertBehind;
    if (isBesideItem && type == Types::IntelMicrocode)
        return { UEFITool::tr("Select microcode update to insert"), UEFITool::tr("Microcode updates (*.bin)") };
    if (isBesideItem)
        return dialogForNewItem(model.type(change.index.parent()));
    switch (change.kind) {
        case ChangeKinds::InsertInto:   return dialogForNewItem(type);
        case ChangeKinds::ReplaceBody:  return dialogForBody(type, model.subtype(change.index));
    }
    return dialogForItem(type);
}

// A text can hold names from the image, which must not be taken for rich text
void UEFITool::showMessage(const QMessageBox::Icon icon, const QString & title, const QString & text)
{
    QMessageBox box(icon, title, text, QMessageBox::Ok, this);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

static QString changeFailed()
{
    return UEFITool::tr("The change can't be made");
}

static QString cantBeRead(const QString & path)
{
    return UEFITool::tr("%1 can't be read").arg(QDir::toNativeSeparators(path));
}

// Asks for the file with the new data of a change. It starts in the folder where data was extracted to, as that is
// what most changes begin with
bool UEFITool::chooseData(ImageChange & change)
{
    const FileDialogTexts texts = dialogFor(*model, change);
    const QString path =
        QFileDialog::getOpenFileName(this, texts.title, extractDir, texts.filter + tr(";;All files (*)"));
    if (path.trimmed().isEmpty())
        return false;
    if (!readFile(uToUtf8(path), change.bytes)) {
        showMessage(QMessageBox::Critical, changeFailed(), cantBeRead(path));
        return false;
    }
    change.source = path;
    extractDir = QFileInfo(path).absolutePath();
    return true;
}

static const double logWindowShare = 0.8; // Of the size of the window

// The lines of a message. More of them wouldn't fit on a screen
static const size_t maxMessageLines = 20;

static QString asMessage(const std::vector<UString> & lines)
{
    const std::vector<UString> first = firstLines(lines, maxMessageLines);
    QStringList texts;
    for (size_t i = 0; i < first.size(); i++)
        texts << first[i];
    return texts.join("\n");
}

// A change to an item that has copies is mostly meant for all of them. False if the user wants none of it
bool UEFITool::chooseCopies(const ImageChange & change, std::vector<ImageChange> & changes)
{
    changes.assign(1, change);
    if (change.kind == ChangeKinds::Keep)
        return true;
    const ItemCopies copies = copiesOf(*model, change.index);
    const std::vector<UModelIndex> & same = copies.same;
    if (same.empty())
        return true;

    const QString text = asMessage(copiesToText(*model, change.index, copies));
    QMessageBox box(QMessageBox::Question, tr("The item has copies"), text, QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    QString forAll = tr("Both of them");
    if (same.size() > 1)
        forAll = tr("All %1 of them").arg(same.size() + 1);
    const QAbstractButton* const all = box.addButton(forAll, QMessageBox::AcceptRole);
    QPushButton* const one = box.addButton(tr("Only this one"), QMessageBox::AcceptRole);
    box.setDefaultButton(one);
    box.exec();
    for (size_t i = 0; i < same.size() && box.clickedButton() == all; i++) {
        changes.push_back(change);
        changes.back().index = same[i];
    }
    return box.clickedButton() == all || box.clickedButton() == one;
}

void UEFITool::changeItem(const UINT8 kind)
{
    ImageChange change = { kind, currentItem(), UByteArray(), UString() };
    if (!change.index.isValid())
        return;
    // An item that is kept already is let go
    const UINT32 keep = kind == ChangeKinds::Keep ? numberOfKeep(change.index) : 0;
    if (keep != 0) {
        changer->takeBack(keep);
        return;
    }
    const bool hasData = kind != ChangeKinds::Remove && kind != ChangeKinds::Keep;
    if (hasData && !chooseData(change))
        return;
    std::vector<ImageChange> changes;
    if (!chooseCopies(change, changes))
        return;
    UString problem;
    if (changer->add(changes, problem))
        showNewChange();
    else
        showMessage(QMessageBox::Critical, changeFailed(), problem);
    updateChangeActions(); // A click has changed the check mark, also if the item can't be kept
}

static QString filterOfLists()
{
    return UEFITool::tr("Lists of changes (*.txt *.utef);;All files (*)");
}

// The name decides about the format
static QString filterOfNewLists()
{
    return UEFITool::tr("Lists of changes (*.txt);;UEFITool Exchange Format (*.utef);;All files (*)");
}

static bool isEarlier(const ListRemark & first, const ListRemark & second)
{
    return first.line < second.line;
}

// The lines of a list that something is said about, in their order
static std::vector<UString> remarksToText(const TreeModel & model, std::vector<ListRemark> remarks)
{
    std::stable_sort(remarks.begin(), remarks.end(), isEarlier);
    std::vector<UString> lines;
    for (size_t i = 0; i < remarks.size(); i++) {
        const std::vector<UString> remark = remarkToText(model, remarks[i], true);
        lines.insert(lines.end(), remark.begin(), remark.end());
    }
    return lines;
}

// Adds the changes of a list to those there are: all of them, or none if anything is wrong in it
void UEFITool::loadChanges()
{
    const QString path =
        QFileDialog::getOpenFileName(this, tr("Load list of changes"), currentDir, filterOfLists());
    if (path.trimmed().isEmpty())
        return;
    const QString title = tr("The list can't be loaded");
    const QString wrong = tr("%1 changes nothing, as something in it is wrong:").arg(QFileInfo(path).fileName());
    const std::string listName = uToUtf8(path);
    UByteArray text;
    if (!readFile(listName, text)) {
        showMessage(QMessageBox::Critical, title, cantBeRead(path));
        return;
    }

    ChangeList list;
    ListFiles files;
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    if (readChangeList(text, list, problems, notes)) {
        files = readListFiles(listName, list);
        problems = files.unreadable;
    }
    ResolvedList resolved;
    if (problems.empty()) {
        // The names in a list are relative to its folder, and another list can be in another one
        for (size_t i = 0; i < files.names.size(); i++)
            list.lines[i].file = uFromUtf8(files.names[i]);
        resolved = resolveChangeList(changer->image(), list, files.bytes);
        problems = resolved.problems;
    }
    notes.insert(notes.end(), resolved.notes.begin(), resolved.notes.end());
    const std::vector<UString> skipped = remarksToText(*model, notes);
    if (resolved.changesNothing) {
        QString nothing = tr("%1 changes nothing in this image").arg(QFileInfo(path).fileName());
        if (!skipped.empty())
            nothing += ":\n" + asMessage(skipped);
        showMessage(QMessageBox::Critical, title, nothing);
        return;
    }
    if (!problems.empty()) {
        showMessage(QMessageBox::Critical, title, wrong + "\n" + asMessage(remarksToText(*model, problems)));
        return;
    }

    const size_t countBefore = changer->list().size();
    UString conflict;
    if (!changer->add(resolved.changes, conflict)) {
        showMessage(QMessageBox::Critical, title, conflict);
        return;
    }
    showNewChange();
    if (countBefore == 0)
        changer->setSaved(); // The file has all changes there are
    const std::vector<NumberedChange> changes = changer->list();
    const LoadedList loaded = { listName, changes[countBefore].number, changes.back().number, skipped };
    loadedLists.push_back(loaded);
    if (!skipped.empty()) {
        const QString nothing = tr("These lines of %1 did nothing:").arg(QFileInfo(path).fileName());
        showMessage(QMessageBox::Information, tr("The list is loaded"), nothing + "\n" + asMessage(skipped));
    }
}

static std::vector<ImageChange> withoutNumbers(const std::vector<NumberedChange> & changes)
{
    std::vector<ImageChange> all;
    for (size_t i = 0; i < changes.size(); i++)
        all.push_back(changes[i].change);
    return all;
}

static QString cantBeWritten(const QString & path)
{
    return UEFITool::tr("%1 can't be written").arg(QDir::toNativeSeparators(path));
}

// Why a file can't be saved under a name, or nothing. The image and the files of the changes stay as they are. The
// lists they were loaded from do, too, but a list can be saved again
std::string UEFITool::problemWithOutput(const QString & path, const bool isList) const
{
    const std::vector<NumberedChange> changes = changer->list();
    std::vector<std::string> used;
    for (size_t i = 0; i < changes.size(); i++)
        used.push_back(uToUtf8(changes[i].change.source));
    for (size_t i = 0; i < loadedLists.size() && !isList; i++)
        used.push_back(loadedLists[i].path);
    return outputProblem(uToUtf8(path), uToUtf8(currentPath), used);
}

void UEFITool::saveChanges()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Save list of changes"),
                                                      currentPath + ".changes.txt", filterOfNewLists());
    if (path.trimmed().isEmpty())
        return;
    const std::vector<ImageChange> changes = withoutNumbers(changer->list());
    QString problem = uFromUtf8(problemWithOutput(path, true));
    const std::string listVersion = utefVersion(PROGRAM_VERSION);
    if (problem.isEmpty() && !writeFiles(listToFiles(changer->image(), changes, uToUtf8(path), listVersion)))
        problem = cantBeWritten(path);
    if (!problem.isEmpty()) {
        showMessage(QMessageBox::Critical, tr("The list can't be saved"), problem);
        return;
    }
    changer->setSaved();
    ui->statusBar->showMessage(tr("Saved: %1").arg(QFileInfo(path).fileName()));
}

// Only an image that was looked at is saved. False if the user doesn't want to wait for that
bool UEFITool::waitForCheck()
{
    if (!changer->isChecking())
        return true;
    QMessageBox box(QMessageBox::NoIcon, tr("Save image"), tr("Checking the changes..."), QMessageBox::Cancel,
                    this);
    connect(changer, &ImageChanger::checked, &box, &QDialog::accept);
    box.exec();
    return !changer->isChecking();
}

// Asks about each risk that only the user can take. A single no is enough
bool UEFITool::askQuestions(const BuildOutcome & outcome)
{
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        const BuildQuestion & question = outcome.questions[i];
        std::vector<UString> lines(1, question.text);
        for (size_t k = 0; k < question.items.size(); k++)
            lines.push_back(UString("  ") + inOneLine(question.items[k].text));
        QString text = asMessage(lines);
        if (lines.size() > maxMessageLines)
            text += "\n" + tr("The Builder tab shows them all.");
        text += "\n" + tr("Save the image anyway?");
        QMessageBox box(QMessageBox::Warning, tr("Save image"), text, QMessageBox::Yes | QMessageBox::No, this);
        box.setTextFormat(Qt::PlainText);
        box.setDefaultButton(QMessageBox::No);
        if (box.exec() != QMessageBox::Yes)
            return false;
    }
    return true;
}

// The file gets the bytes that were looked at, and nothing is built again for it. Returns false if there is none
bool UEFITool::saveImage(QString & path)
{
    if (!waitForCheck())
        return false;
    const BuildOutcome outcome = changer->outcome();
    if (!outcome.canBeSaved()) {
        showRefusal();
        return false;
    }
    if (!askQuestions(outcome))
        return false;

    const QFileInfo opened(currentPath);
    path = opened.absolutePath() + "/" + opened.completeBaseName() + "-changed";
    if (!opened.suffix().isEmpty())
        path += "." + opened.suffix();
    bool isSaved = false;
    while (!isSaved) {
        path = QFileDialog::getSaveFileName(
            this, tr("Save BIOS image file"), path,
            tr("BIOS image files (*.rom *.bin *.cap *.scap *.bio *.fd *.wph *.dec);;All files (*)"));
        if (path.trimmed().isEmpty())
            return false;
        QString problem = uFromUtf8(problemWithOutput(path, false));
        isSaved = problem.isEmpty() && writeFile(uToUtf8(path), outcome.image);
        if (problem.isEmpty())
            problem = cantBeWritten(path);
        if (!isSaved)
            showMessage(QMessageBox::Critical, tr("The image can't be saved"), problem);
    }
    changer->setSaved();
    ui->statusBar->showMessage(tr("Saved: %1").arg(QFileInfo(path).fileName()));
    return true;
}

void UEFITool::saveImageFile()
{
    QString path;
    if (!saveImage(path))
        return;
    const QMessageBox::StandardButton answer =
        QMessageBox::question(this, tr("Save image"), tr("Image saved. Open the modified image?"),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (answer == QMessageBox::Yes)
        openImageFile(path);
}

void UEFITool::showLog()
{
    std::vector<UString> notApplied;
    for (size_t i = 0; i < loadedLists.size(); i++) {
        const std::vector<UString> & skipped = loadedLists[i].skipped;
        if (!skipped.empty())
            notApplied.push_back(QFileInfo(uFromUtf8(loadedLists[i].path)).fileName());
        for (size_t k = 0; k < skipped.size(); k++)
            notApplied.push_back(UString("  ") + skipped[k]);
    }
    const std::string program = "UEFITool " PROGRAM_VERSION;
    const QString text = uFromUtf8(logFileText(program, changer->image(), withoutNumbers(changer->list()),
                                               changer->outcome(), std::vector<UINT8>(), notApplied));
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Builder log"));
    QPlainTextEdit* const view = new QPlainTextEdit(text);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    QDialogButtonBox* const buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    const QPushButton* const copy = buttons->addButton(tr("Copy"), QDialogButtonBox::ActionRole);
    const QPushButton* const save = buttons->addButton(tr("Save..."), QDialogButtonBox::ActionRole);
    QVBoxLayout* const rows = new QVBoxLayout(&dialog);
    rows->addWidget(view);
    rows->addWidget(buttons);
    connect(copy, &QPushButton::clicked, this, [this, text]() { clipboard->setText(text); });
    connect(save, &QPushButton::clicked, this, [this, text]() { saveLog(text); });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.resize(size() * logWindowShare);
    dialog.exec();
}

void UEFITool::saveLog(const QString & text)
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Save builder log"), currentPath + ".log.txt",
                                                      tr("Text files (*.txt);;All files (*)"));
    if (path.trimmed().isEmpty())
        return;
    QString problem = uFromUtf8(problemWithOutput(path, false));
    if (problem.isEmpty() && !writeFile(uToUtf8(path), text.toUtf8()))
        problem = cantBeWritten(path);
    if (!problem.isEmpty())
        showMessage(QMessageBox::Critical, tr("The log can't be saved"), problem);
}

// Asks before changes are lost that no file has
bool UEFITool::mayLoseChanges()
{
    if (!changer->hasUnsaved())
        return true;
    const QString text = tr("The changes to %1 aren't saved.").arg(QFileInfo(currentPath).fileName());
    QMessageBox box(QMessageBox::Warning, tr("Unsaved changes"), text, QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    const QAbstractButton* const save = box.addButton(tr("Save image..."), QMessageBox::AcceptRole);
    const QAbstractButton* const discard = box.addButton(tr("Discard changes"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    QString path;
    return box.clickedButton() == discard || (box.clickedButton() == save && saveImage(path));
}

// The names of items and what is known about keys come from the databases, so with others a new image would differ
// from the opened one in more than its changes. A trial build that runs reads them, too. False to leave them
bool UEFITool::prepareForDatabase()
{
    if (!mayLoseChanges())
        return false;
    if (changer->takesChanges())
        refuseChanges(tr("Another database was loaded. Open the image again to change it."));
    return true;
}

void UEFITool::offerDatabase(const QString & title, const QString & question)
{
    if (currentPath.isEmpty())
        return;
    const QString text = question + "\n" + tr("The tree position will be lost.");
    if (QMessageBox::Yes == QMessageBox::information(this, title, text, QMessageBox::Yes, QMessageBox::No))
        openImageFile(currentPath);
}
