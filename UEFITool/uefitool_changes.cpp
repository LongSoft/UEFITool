/* uefitool_changes.cpp

 Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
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
#include "../common/formats/uefi/uefi_file.h"
#include "../common/formats/uefi/uefi_section.h"

#include "builderpanel.h"
#include "changedtreemodel.h"
#include "imagechanger.h"

#include <QPushButton>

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
    connect(ui->actionLoadChanges, &QAction::triggered, this, &UEFITool::loadChanges);
    connect(ui->actionSaveChanges, &QAction::triggered, this, &UEFITool::saveChanges);
    connect(changer, &ImageChanger::listChanged, this, &UEFITool::showChanges);
    connect(changer, &ImageChanger::checked, this, &UEFITool::showOutcome);
    connect(builderPanel, &BuilderPanel::itemAsked, this, &UEFITool::selectItem);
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

QModelIndex UEFITool::currentItem() const
{
    return changedModel->mapToSource(ui->structureTreeView->currentIndex());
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
}

void UEFITool::showReport()
{
    const std::vector<NumberedChange> changes = changer->list();
    if (changes.empty()) {
        builderPanel->setReport(whyNoChanges, std::vector<ReportLine>());
        enableDock(ui->builderMessagesDock, !whyNoChanges.isEmpty());
        return;
    }
    const QString topLine = changer->isChecking() ? tr("Checking...") : verdictOf(changer->outcome());
    builderPanel->setReport(topLine, reportOf(*model, changes, changer->outcome()));
    enableDock(ui->builderMessagesDock, true);
}

void UEFITool::showChanges()
{
    changedModel->setChanges(changer->list());
    showReport();
    updateChangeActions();
}

// The tab comes to the front by itself only when something is in the way of the changes
void UEFITool::showOutcome()
{
    showReport();
    if (!changer->outcome().refusals.empty())
        ui->builderMessagesDock->raise();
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
        case EFI_SECTION_COMPRESSION:
        case EFI_SECTION_GUID_DEFINED:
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
    switch (change.kind) {
        case ChangeKinds::InsertBefore:
        case ChangeKinds::InsertBehind: return dialogForNewItem(model.type(change.index.parent()));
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
    if (!changer->add(changes, problem))
        showMessage(QMessageBox::Critical, changeFailed(), problem);
    updateChangeActions(); // A click has changed the check mark, also if the item can't be kept
}

static QString filterOfLists()
{
    return UEFITool::tr("Lists of changes (*.txt);;All files (*)");
}

static bool isEarlier(const ListRemark & first, const ListRemark & second)
{
    return first.line < second.line;
}

// A heading and the lines of a list it is about, in their order
static QString remarksText(const QString & heading, const TreeModel & model, std::vector<ListRemark> remarks)
{
    std::stable_sort(remarks.begin(), remarks.end(), isEarlier);
    std::vector<UString> lines(1, heading);
    for (size_t i = 0; i < remarks.size(); i++) {
        const std::vector<UString> remark = remarkToText(model, remarks[i], true);
        lines.insert(lines.end(), remark.begin(), remark.end());
    }
    return asMessage(lines);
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
    if (!problems.empty()) {
        showMessage(QMessageBox::Critical, title, remarksText(wrong, *model, problems));
        return;
    }

    const bool isWholeList = changer->list().empty();
    UString conflict;
    if (!changer->add(resolved.changes, conflict)) {
        showMessage(QMessageBox::Critical, title, conflict);
        return;
    }
    if (isWholeList)
        changer->setSaved(); // The file has all changes there are
    notes.insert(notes.end(), resolved.notes.begin(), resolved.notes.end());
    if (!notes.empty()) {
        const QString nothing = tr("These lines of %1 did nothing:").arg(QFileInfo(path).fileName());
        showMessage(QMessageBox::Information, tr("The list is loaded"), remarksText(nothing, *model, notes));
    }
}

void UEFITool::saveChanges()
{
    const QString path = QFileDialog::getSaveFileName(this, tr("Save list of changes"),
                                                      currentPath + ".changes.txt", filterOfLists());
    if (path.trimmed().isEmpty())
        return;
    std::vector<ImageChange> changes;
    std::vector<std::string> used;
    for (const NumberedChange & numbered : changer->list()) {
        changes.push_back(numbered.change);
        used.push_back(uToUtf8(numbered.change.source));
    }
    const std::string listName = uToUtf8(path);
    QString problem = uFromUtf8(outputProblem(listName, uToUtf8(currentPath), used));
    if (problem.isEmpty() && !writeFiles(listToFiles(changer->image(), changes, listName)))
        problem = tr("%1 can't be written").arg(QDir::toNativeSeparators(path));
    if (!problem.isEmpty()) {
        showMessage(QMessageBox::Critical, tr("The list can't be saved"), problem);
        return;
    }
    changer->setSaved();
    ui->statusBar->showMessage(tr("Saved: %1").arg(QFileInfo(path).fileName()));
}

// Asks before changes are lost that no file has
bool UEFITool::mayLoseChanges()
{
    if (!changer->hasUnsaved())
        return true;
    const QString text = tr("The changes to %1 aren't saved.").arg(QFileInfo(currentPath).fileName());
    QMessageBox box(QMessageBox::Warning, tr("Unsaved changes"), text, QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    const QAbstractButton* const discard = box.addButton(tr("Discard changes"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == discard;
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
