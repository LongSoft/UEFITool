/* integritychecks.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the checks of protected ranges share. Such a range is a part of the image whose hash is stored elsewhere in
 it, by firmware that verifies itself. Boot Guard and several vendors have tables of them.
 */

#include "integritychecks.h"

#include <map>
#include <utility>

#include "bytereader.h"
#include "records.h"

// A hash over several ranges has a record for each of them, all with the same group
static void collectChecks(const TreeModel* model, const UModelIndex & index, std::vector<IntegrityCheck> & checks)
{
    const std::vector<ItemRecord> records = model->records(index, RecordKinds::Integrity);
    std::map<UINT32, size_t> positions;
    for (size_t i = 0; i < records.size(); i++) {
        INTEGRITY_RECORD record = { };
        if (!ByteReader(records[i].data).read(0, record))
            continue;
        const std::pair<std::map<UINT32, size_t>::iterator, bool> position =
            positions.insert(std::make_pair((UINT32)record.group, checks.size()));
        if (position.second) {
            const IntegrityCheck check = { index, record.mechanism, record.algorithm, record.result, 0, 0, 0 };
            checks.push_back(check);
        }
        IntegrityCheck & check = checks[position.first->second];
        if (record.size == 0)
            continue;
        if (check.rangeCount == 0)
            check.offset = record.offset;
        check.rangeCount++;
        check.size += record.size;
    }
    for (int i = 0; i < model->rowCount(index); i++)
        collectChecks(model, model->index(i, 0, index), checks);
}

std::vector<IntegrityCheck> integrityChecks(const TreeModel* model)
{
    std::vector<IntegrityCheck> checks;
    for (int i = 0; i < model->rowCount(); i++)
        collectChecks(model, model->index(i, 0), checks);
    return checks;
}
