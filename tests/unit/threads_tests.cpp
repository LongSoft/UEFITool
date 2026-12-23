/* threads_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of an image that several threads read. Only the GUI has threads, so only the Qt builds have them.
 */

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("threads");

// Asks for what a window shows of the items below one. The numbers are only summed up to have a use
static int readItems(const TreeModel & model, const UModelIndex & parent)
{
    int sum = 0;
    for (int row = 0; row < model.rowCount(parent); row++) {
        const UModelIndex index = model.index(row, 0, parent);
        sum += model.parent(index).row() + (int)model.name(index).length() + readItems(model, index);
    }
    return sum;
}

TEST_CASE("Two threads find the rows of items that moved when others came before them")
{
    TreeModel model;
    const UString none;
    const UByteArray bytes("x", 1);
    const UByteArray empty;
    const UModelIndex root = model.addItem(0, Types::Image, 0, none, none, none, empty, bytes, empty);
    for (int i = 0; i < 8; i++) {
        const UModelIndex item =
            model.addItem(0, Types::Padding, 0, none, none, none, empty, bytes, empty, root, CREATE_MODE_PREPEND);
        model.addItem(0, Types::Padding, 0, none, none, none, empty, bytes, empty, item);
    }
    int first = 0;
    std::thread other([&model, &first]() { first = readItems(model, UModelIndex()); });
    const int second = readItems(model, UModelIndex());
    other.join();
    CHECK(first == second);
}

TEST_CASE("A trial build runs while others read the tree and change the list")
{
    const Parsed image(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x800)));
    const ImageChange change = { ChangeKinds::InsertBefore, image.file('B'), toBytes(fileWith('C', 0x20)),
                                 UString() };
    const std::vector<ImageChange> changes(1, change);
    const BuildOutcome alone = tryChanges(image.image(), changes);
    REQUIRE(alone.canBeSaved());

    BuildOutcome outcome;
    const ParsedImage parsed = image.image();
    std::atomic<bool> isDone(false);
    std::thread builder([&]() {
        outcome = tryChanges(parsed, changes);
        isDone = true;
    });
    BuildSession session(&image.model);
    const ImageChange removal = { ChangeKinds::Remove, image.file('A'), UByteArray(), UString() };
    bool isAllowed = true;
    do {
        readItems(image.model, UModelIndex());
        UString problem;
        isAllowed = isAllowed && session.allows(image.file('B'), ChangeKinds::Replace);
        isAllowed = isAllowed && session.add(removal, problem) != 0;
        session.takeBackLast();
    } while (!isDone);
    builder.join();
    CHECK(isAllowed);
    CHECK(outcome.canBeSaved());
    CHECK(textOf(outcome.image) == textOf(alone.image));
}

TEST_SUITE_END();

}
