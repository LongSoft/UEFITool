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
#include "../common/formats/uefi/uefi_file.h"
#include "../common/formats/uefi/uefi_section.h"

#include "builderpanel.h"
#include "changedtreemodel.h"
#include "imagechanger.h"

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
}

void UEFITool::showReport()
{
    const std::vector<NumberedChange> changes = changer->list();
    if (changes.empty()) {
        builderPanel->setReport(QString(), std::vector<ReportLine>());
        enableDock(ui->builderMessagesDock, false);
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

void UEFITool::showProblem(const QString & text)
{
    QMessageBox::critical(this, tr("The change can't be made"), text, QMessageBox::Ok);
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
        showProblem(tr("%1 can't be read").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    change.source = path;
    extractDir = QFileInfo(path).absolutePath();
    return true;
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
    UString problem;
    if (!changer->add(std::vector<ImageChange>(1, change), problem))
        showProblem(problem);
    updateChangeActions(); // A click has changed the check mark, also if the item can't be kept
}
