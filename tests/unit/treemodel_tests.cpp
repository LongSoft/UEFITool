/* treemodel_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
 */

#include "unit_tests.h"
#include "../../common/treemodel.h"
#include "../../common/types.h"

static UModelIndex add(TreeModel & model, const char* name, const UModelIndex & at,
                       UINT8 mode = CREATE_MODE_APPEND)
{
    return model.addItem(0, Types::Padding, 0, UString(name), UString(), UString(),
                         UByteArray(), ba("x"), UByteArray(), Fixed, at, mode);
}

static std::string childNames(const TreeModel & model, const UModelIndex & parent)
{
    std::string names;
    for (int i = 0; i < model.rowCount(parent); i++)
        names += (i ? "," : "") + str(model.name(model.index(i, 0, parent)));
    return names;
}

TEST_CASE("Rows and parents stay consistent when items are inserted before others")
{
    TreeModel model;
    const UModelIndex root = add(model, "root", UModelIndex());
    const UModelIndex b = add(model, "b", root);
    add(model, "d", root);
    add(model, "a", root, CREATE_MODE_PREPEND);
    add(model, "c", b, CREATE_MODE_AFTER);
    // b was appended as row 0 and has moved to row 1 since then
    const UModelIndex g = add(model, "g", b);

    CHECK(childNames(model, root) == "a,b,c,d");
    for (int i = 0; i < model.rowCount(root); i++) {
        const UModelIndex child = model.index(i, 0, root);
        CHECK(child.row() == i);
        CHECK(model.parent(child) == root);
    }
    CHECK(model.parent(g).row() == 1);
    CHECK(str(model.name(model.parent(g))) == "b");
    CHECK(!model.index(model.rowCount(root), 0, root).isValid());
}

TEST_CASE("Size getters return 0 for an invalid index")
{
    const TreeModel model;
    CHECK(model.fullSize(UModelIndex()) == 0);
    CHECK(model.headerSize(UModelIndex()) == 0);
    CHECK(model.bodySize(UModelIndex()) == 0);
    CHECK(model.tailSize(UModelIndex()) == 0);
}
