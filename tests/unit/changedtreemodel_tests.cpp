/* changedtreemodel_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the tree of the window shows of changes. The window needs Qt, so only the Qt builds have it.
 */

#include <string>
#include <vector>

#include "../../UEFITool/changedtreemodel.h"
#include "../../common/buildreport.h"
#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "../../common/formats/uefi/uefi_file.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

#if defined(UNIT_TESTS_QTTEST)
#include <QAbstractItemModelTester>
#endif

namespace {

TEST_SUITE_BEGIN("changed tree");

static std::vector<std::string> testerFailures;

// Without the GUI module Qt also warns that it knows no pictures, which says nothing about a model
static void collectTesterFailures(QtMsgType, const QMessageLogContext &, const QString & text)
{
    if (text.startsWith("FAIL!"))
        testerFailures.push_back(text.toStdString());
}

// The tree as a window shows it. Qt checks it on every signal
struct Shown {
    explicit Shown(TreeModel & model)
        : tree(&model)
#if defined(UNIT_TESTS_QTTEST)
          ,
          tester(&view, QAbstractItemModelTester::FailureReportingMode::Warning)
#endif
    {
        testerFailures.clear();
        older = qInstallMessageHandler(collectTesterFailures);
        view.setImage(tree);
    }
    ~Shown()
    {
        qInstallMessageHandler(older);
        CHECK(testerFailures.empty());
        for (size_t i = 0; i < testerFailures.size() && i < 3; i++)
            MESSAGE(testerFailures[i]);
    }
    QModelIndex at(const QModelIndex & index) const { return view.mapFromSource(index); }
    std::string textAt(const QModelIndex & index, const int column, const int role = Qt::DisplayRole) const
    {
        return view.data(index.sibling(index.row(), column), role).toString().toStdString();
    }
    // The items below one of the tree: files by their letters, with small ones for those of the image, "-" for
    // paddings and "_" for free space
    std::string below(const QModelIndex & index) const
    {
        const QModelIndex parent = at(index);
        std::string letters;
        for (int row = 0; row < view.rowCount(parent); row++) {
            const QModelIndex line = view.index(row, 0, parent);
            const QModelIndex item = view.mapToSource(line);
            if (view.isInserted(line))
                letters += textAt(line, TreeColumns::Name).substr(0, 1);
            else if (tree->type(item) == Types::FreeSpace)
                letters += '_';
            else if (tree->subtype(item) == EFI_FV_FILETYPE_PAD)
                letters += '-';
            else
                letters += (char)(tree->header(item).at(0) + 'a' - 'A');
        }
        return letters;
    }
    TreeModel* tree;
    ChangedTreeModel view;
#if defined(UNIT_TESTS_QTTEST)
    QAbstractItemModelTester tester;
#endif
    QtMessageHandler older;
};

static NumberedChange numbered(const UINT32 number, const UINT8 kind, const UModelIndex & index,
                               const char* const letter = NULL)
{
    NumberedChange change = { number, { kind, index, UByteArray(), UString() } };
    if (letter) {
        change.change.bytes = toBytes(fileWith(letter[0], 0x20));
        change.change.source = UString("some/folder/") + UString(letter) + UString(".ffs");
    }
    return change;
}

// Every item has a line of its own in every column that leads back to it. Returns how many there are
static int checkBothWays(const Shown & shown, const QModelIndex & parent)
{
    int count = 0;
    for (int row = 0; row < shown.tree->rowCount(parent); row++) {
        for (int column = 0; column < shown.tree->columnCount(parent); column++) {
            const QModelIndex item = shown.tree->index(row, column, parent);
            const QModelIndex line = shown.at(item);
            CHECK(line.model() == &shown.view);
            CHECK(line.column() == column);
            CHECK(line.parent() == shown.at(parent));
            CHECK(shown.view.mapToSource(line) == item);
            CHECK_FALSE(shown.view.isInserted(line));
        }
        count += 1 + checkBothWays(shown, shown.tree->index(row, 0, parent));
    }
    return count;
}

// The files in the volume of a built image, by small letters for those that were there before
static std::string filesOf(const std::string & image, const std::string & older)
{
    const Parsed parsed(image);
    const UModelIndex volume = parsed.model.index(0, 0, parsed.model.index(0, 0));
    std::string letters;
    for (int row = 0; row < parsed.model.rowCount(volume); row++) {
        const UModelIndex item = parsed.model.index(row, 0, volume);
        if (parsed.model.type(item) != Types::File || parsed.model.subtype(item) == EFI_FV_FILETYPE_PAD)
            continue;
        const char letter = parsed.model.header(item).at(0);
        letters += older.find(letter) == std::string::npos ? letter : (char)(letter + 'a' - 'A');
    }
    return letters;
}

static std::string withoutRoom(const std::string & letters)
{
    std::string files;
    for (size_t i = 0; i < letters.size(); i++) {
        if (letters[i] != '-' && letters[i] != '_')
            files += letters[i];
    }
    return files;
}

static const size_t headerSize = 0x48; // Of the volumes the helpers make

// A volume without free space
static std::string fullVolume(const std::vector<std::string> & files)
{
    size_t size = headerSize;
    for (size_t i = 0; i < files.size(); i++)
        size += (files[i].size() + 7) / 8 * 8;
    return ffsVolume(files, size);
}

static std::vector<ImageChange> plain(const std::vector<NumberedChange> & changes)
{
    std::vector<ImageChange> all;
    for (size_t i = 0; i < changes.size(); i++)
        all.push_back(changes[i].change);
    return all;
}

TEST_CASE("Without changes every item has its line, which looks like the item")
{
    Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x100)));
    Shown shown(image.model);
    CHECK(checkBothWays(shown, QModelIndex()) >= 6);
    const QModelIndex line = shown.at(image.file('A'));
    for (int column = 0; column < image.model.columnCount(); column++)
        CHECK(shown.view.data(line.sibling(line.row(), column), Qt::DisplayRole)
              == image.model.data(image.model.index(image.file('A').row(), column, image.file('A').parent()),
                                  Qt::DisplayRole));
    CHECK(shown.view.headerData(TreeColumns::Name, Qt::Horizontal, Qt::DisplayRole).toString() == "Name");
    // Text, not bytes in the encoding of the system, which the view would take for UTF-8
    CHECK(shown.view.data(shown.view.index(0, 0), Qt::DisplayRole).userType() == QMetaType::QString);
    CHECK(shown.view.changesAt(line).empty());
    CHECK(shown.view.changesAt(QModelIndex()).empty());
    CHECK_FALSE(shown.view.isInserted(QModelIndex()));
}

TEST_CASE("Inserted files have lines where the builder puts them")
{
    Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x800)));
    const UModelIndex volume = image.file('A').parent();
    std::vector<NumberedChange> changes;
    changes.push_back(numbered(1, ChangeKinds::InsertBehind, image.file('A'), "P"));
    changes.push_back(numbered(2, ChangeKinds::InsertBefore, image.file('A'), "Q"));
    changes.push_back(numbered(4, ChangeKinds::InsertBefore, image.file('B'), "S"));
    changes.push_back(numbered(5, ChangeKinds::InsertBehind, image.file('A'), "R"));
    changes.push_back(numbered(6, ChangeKinds::InsertBefore, image.file('A'), "T"));
    Shown shown(image.model);
    shown.view.setChanges(changes);
    CHECK(shown.below(volume) == "QTaPRSb-_");
    CHECK(checkBothWays(shown, QModelIndex()) >= 6);
    const BuildOutcome outcome = tryChanges(image.image(), plain(changes));
    REQUIRE(outcome.canBeSaved());
    CHECK(filesOf(textOf(outcome.image), "AB") == "QTaPRSb");

    const QModelIndex line = shown.view.index(1, 0, shown.at(volume));
    CHECK(shown.view.isInserted(line));
    CHECK(shown.view.changesAt(line) == std::vector<UINT32>(1, 6));
    CHECK(shown.textAt(line, TreeColumns::Name) == "T.ffs");
    CHECK(shown.textAt(line, TreeColumns::Action) == "Insert");
    CHECK(shown.textAt(line, TreeColumns::Type) == "File");
    CHECK(shown.textAt(line, TreeColumns::Name, Qt::ToolTipRole).find("Insert some/folder/T.ffs before ") == 0);
    CHECK(line.parent() == shown.at(volume));
    CHECK(shown.view.rowCount(line) == 0);
    CHECK_FALSE(shown.view.hasChildren(line));
    for (int column = 0; column < shown.view.columnCount(); column++) {
        const QModelIndex cell = line.sibling(line.row(), column);
        CHECK(cell.isValid());
        CHECK(shown.view.isInserted(cell));
        CHECK_FALSE(shown.view.mapToSource(cell).isValid());
        CHECK(shown.view.flags(cell) == (Qt::ItemIsEnabled | Qt::ItemIsSelectable));
    }
}

TEST_CASE("What goes into a volume has its line where the volume has room")
{
    const std::string a = fileWith('A', 0x20);
    const std::string b = fileWith('B', 0x20);
    const struct {
        std::string image;
        const char* shown;
    } cases[] = {
        { volumeOf(a, padFile(0x200), b), "a-bXY_" },
        { fullVolume({ a, padFile(0x200), b, padFile(0x100) }), "a-XYb-" },
        { fullVolume({ a, padFile(0x100), b, padFile(0x200) }), "a-b-XY" },
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
        CAPTURE(i);
        Parsed image(cases[i].image);
        const UModelIndex volume = image.file('A').parent();
        std::vector<NumberedChange> changes;
        changes.push_back(numbered(1, ChangeKinds::InsertInto, volume, "X"));
        changes.push_back(numbered(2, ChangeKinds::InsertInto, volume, "Y"));
        Shown shown(image.model);
        shown.view.setChanges(changes);
        CHECK(shown.below(volume) == cases[i].shown);
        const BuildOutcome outcome = tryChanges(image.image(), plain(changes));
        REQUIRE(outcome.canBeSaved());
        CHECK(filesOf(textOf(outcome.image), "AB") == withoutRoom(cases[i].shown));
    }
}

TEST_CASE("What goes into a file or a section is behind all that is in it, also when it was empty")
{
    Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    Shown shown(image.model);
    std::vector<NumberedChange> changes;
    changes.push_back(numbered(1, ChangeKinds::InsertInto, image.file('A'), "S"));
    changes.push_back(numbered(2, ChangeKinds::InsertInto, image.raw('B'), "S")); // Has nothing in it
    CHECK_FALSE(shown.view.hasChildren(shown.at(image.raw('B'))));
    shown.view.setChanges(changes);
    const QModelIndex file = shown.at(image.file('A'));
    REQUIRE(shown.view.rowCount(file) == 2);
    CHECK(shown.view.isInserted(shown.view.index(1, 0, file)));
    CHECK(shown.textAt(shown.view.index(1, 0, file), TreeColumns::Type) == "Section");
    const QModelIndex section = shown.at(image.raw('B'));
    CHECK(shown.view.hasChildren(section));
    CHECK(shown.view.rowCount(section) == 1);
    CHECK(shown.view.index(0, 0, section).parent() == section);
}

TEST_CASE("The action of an item names each kind of change once, in words of the report")
{
    Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x100)));
    const UModelIndex a = image.file('A');
    const UModelIndex b = image.file('B');
    Shown shown(image.model);
    std::vector<NumberedChange> changes;
    changes.push_back(numbered(1, ChangeKinds::Replace, a, "A"));
    changes.push_back(numbered(2, ChangeKinds::Keep, a));
    changes.push_back(numbered(3, ChangeKinds::Remove, b));
    changes.push_back(numbered(7, ChangeKinds::InsertBehind, b, "C"));
    changes.push_back(numbered(8, ChangeKinds::ReplaceBody, image.raw('A'), "A"));
    shown.view.setChanges(changes);
    CHECK(shown.textAt(shown.at(a), TreeColumns::Action) == "Replace, Keep");
    CHECK(shown.textAt(shown.at(b), TreeColumns::Action) == "Remove");
    CHECK(shown.textAt(shown.at(image.raw('A')), TreeColumns::Action) == "Replace");
    CHECK(shown.textAt(shown.at(image.raw('B')), TreeColumns::Action).empty());
    const std::vector<UINT32> numbers = shown.view.changesAt(shown.at(a));
    REQUIRE(numbers.size() == 2);
    CHECK(numbers[0] == 1);
    CHECK(numbers[1] == 2);
    const std::string words = shown.textAt(shown.at(a), TreeColumns::Action, Qt::ToolTipRole);
    CHECK(words
          == str(changeToText(image.model, changes[0].change))
              + "\n"
              + str(changeToText(image.model, changes[1].change)));
    // The engine's tree has none of this
    CHECK(image.model.action(a) == Actions::NoAction);
    CHECK(image.model.rowCount(a.parent()) == 4);

    int told = 0;
    QObject::connect(&shown.view, &QAbstractItemModel::dataChanged,
                     [&](const QModelIndex & first, const QModelIndex & last) {
                         CHECK(first.row() == last.row());
                         CHECK(shown.view.mapToSource(first.sibling(first.row(), 0)) == b);
                         told++;
                     });
    changes.erase(changes.begin() + 2);
    shown.view.setChanges(changes);
    CHECK(told == 1);
    CHECK(shown.textAt(shown.at(b), TreeColumns::Action).empty());
    CHECK(shown.textAt(shown.at(a), TreeColumns::Action) == "Replace, Keep");
}

TEST_CASE("A line stays with its item while others come and go before it")
{
    Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x100)));
    const UModelIndex volume = image.file('A').parent();
    Shown shown(image.model);
    const QPersistentModelIndex raw = shown.at(image.raw('B'));
    const QPersistentModelIndex b = shown.at(image.file('B'));
    std::vector<NumberedChange> changes;
    changes.push_back(numbered(1, ChangeKinds::InsertBefore, image.file('A'), "P"));
    changes.push_back(numbered(2, ChangeKinds::InsertBefore, image.file('B'), "Q"));
    shown.view.setChanges(changes);
    CHECK(shown.below(volume) == "PaQb-_");
    CHECK(b.row() == 3);
    CHECK(shown.view.mapToSource(b) == image.file('B'));
    CHECK(shown.view.mapToSource(raw) == image.raw('B'));
    const QPersistentModelIndex q = shown.view.index(2, 0, shown.at(volume));

    changes.erase(changes.begin());
    changes.push_back(numbered(3, ChangeKinds::InsertBefore, image.file('B'), "R"));
    shown.view.setChanges(changes);
    CHECK(shown.below(volume) == "aQRb-_");
    CHECK(q.row() == 1);
    CHECK(shown.view.changesAt(q) == std::vector<UINT32>(1, 2));
    CHECK(b.row() == 3);

    shown.view.setChanges(std::vector<NumberedChange>());
    CHECK(shown.below(volume) == "ab-_");
    CHECK_FALSE(q.isValid());
    CHECK(shown.view.mapToSource(b) == image.file('B'));
    CHECK(shown.view.mapToSource(raw) == image.raw('B'));
}

TEST_CASE("The line of a new item is found by the number of its change")
{
    Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    Shown shown(image.model);
    std::vector<NumberedChange> changes;
    const UINT8 kinds[] = { ChangeKinds::InsertBehind, ChangeKinds::InsertBefore, ChangeKinds::Remove };
    for (size_t i = 0; i < sizeof(kinds); i++) {
        const ImageChange inserted = { kinds[i], image.file('B'), toBytes(fileWith('C', 0x20)), UString("c.ffs") };
        const NumberedChange numbered = { (UINT32)i + 5, inserted };
        changes.push_back(numbered);
    }
    shown.view.setChanges(changes);
    CHECK(shown.view.lineOfNew(5) == shown.at(image.file('B')).sibling(3, 0));
    CHECK(shown.view.lineOfNew(6) == shown.at(image.file('B')).sibling(1, 0));
    CHECK_FALSE(shown.view.lineOfNew(7).isValid());
    CHECK_FALSE(shown.view.lineOfNew(0).isValid());
}

TEST_CASE("The columns are there without an image, so that a view keeps their widths")
{
    const ChangedTreeModel view;
    CHECK(view.columnCount() == TreeColumns::Count);
    CHECK(view.headerData(TreeColumns::Type, Qt::Horizontal, Qt::DisplayRole).toString() == "Type");
    CHECK(view.rowCount() == 0);
    CHECK_FALSE(view.index(0, 0).isValid());
}

TEST_CASE("Another image, or none, forgets the changes")
{
    Parsed first(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20)));
    Parsed second(volumeOf(fileWith('C', 0x20), fileWith('D', 0x20)));
    Shown shown(first.model);
    shown.view.setChanges(
        std::vector<NumberedChange>(1, numbered(1, ChangeKinds::InsertBefore, first.file('A'), "P")));
    shown.tree = &second.model;
    shown.view.setImage(&second.model);
    CHECK(shown.below(second.file('C').parent()) == "cd_");
    CHECK(checkBothWays(shown, QModelIndex()) >= 6);

    shown.view.setChanges(
        std::vector<NumberedChange>(1, numbered(1, ChangeKinds::InsertBefore, second.file('C'), "P")));
    shown.view.setImage(NULL);
    CHECK(shown.view.rowCount() == 0);
    CHECK_FALSE(shown.view.index(0, 0).isValid());
    CHECK_FALSE(shown.view.hasChildren());
    CHECK(shown.view.data(QModelIndex(), Qt::DisplayRole).isNull());
    shown.view.setChanges(std::vector<NumberedChange>());
    CHECK(shown.view.rowCount() == 0);
}

TEST_SUITE_END();

}
