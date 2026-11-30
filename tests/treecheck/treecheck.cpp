/* treecheck.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Parses one image and checks the tree against the #469 pre- and post-conditions.
 Usage: uefitool_treecheck [-o output.txt] image
 */

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "../../common/basetypes.h"
#include "../../common/ustring.h"
#include "../../common/ubytearray.h"
#include "../../common/treemodel.h"
#include "../../common/treeitem.h"
#include "../../common/ffsparser.h"
#include "../../common/types.h"
#include "../../common/utility.h"

static std::string str(const UString & s)
{
#if defined(QT_CORE_LIB)
    return s.toUtf8().toStdString();
#else
    return std::string((const char*)s, (size_t)s.length());
#endif
}

static std::string hex(UINT64 v)
{
    char buf[32];
    snprintf(buf, sizeof(buf), "%" PRIX64 "h", v);
    return buf;
}

static std::string path(const UModelIndex & index)
{
    std::vector<int> rows;
    for (UModelIndex i = index; i.isValid(); i = i.parent())
        rows.push_back(i.row());
    std::string out;
    for (size_t k = rows.size(); k > 0; k--)
        out += (out.empty() ? "" : ".") + std::to_string(rows[k - 1]);
    return out.empty() ? "-" : out;
}

class TreeChecker
{
public:
    TreeChecker(const TreeModel & m) : model(m) {}

    void check(const UByteArray & image)
    {
        checkRoot(image);
        for (int i = 0; i < model.rowCount(); i++)
            checkItem(model.index(i, 0));
    }

    std::vector<std::string> violations;
    std::map<std::string, int> counts;

private:
    const TreeModel & model;
    std::map<std::pair<UINT32, UINT32>, std::string> ranges; // (base, size) -> path, for R4

    const TreeItem* item(const UModelIndex & index) const
    {
        return static_cast<const TreeItem*>(index.internalPointer());
    }

    std::string describe(const UModelIndex & index) const
    {
        const UINT8 type = model.type(index);
        return "[" + path(index) + "] " + str(itemTypeToUString(type)) + " / "
            + str(itemSubtypeToUString(type, model.subtype(index))) + " | " + str(model.name(index));
    }

    void report(const std::string & rule, const UModelIndex & index, const std::string & text)
    {
        violations.push_back(rule + " " + describe(index) + ": " + text);
        counts[rule]++;
    }

    // Do len bytes of part equal data at pos?
    static bool same(const UByteArray & part, const UByteArray & data, UINT64 pos)
    {
        if (pos + (UINT64)part.size() > (UINT64)data.size())
            return false;
        return part.isEmpty() || !memcmp(part.constData(), data.constData() + pos, (size_t)part.size());
    }

    void checkRoot(const UByteArray & image)
    {
        if (model.rowCount() != 1) {
            violations.push_back("R1-roots " + std::to_string(model.rowCount()) + " top-level items, expected 1");
            counts["R1-roots"]++;
            if (model.rowCount() == 0)
                return;
        }
        const UModelIndex root = model.index(0, 0);
        if (model.offset(root) != 0)
            report("R1-offset", root, "offset is " + hex(model.offset(root)) + ", expected 0");
        if ((UINT64)model.fullSize(root) != (UINT64)image.size()) {
            report("R1-size", root, "size is " + hex(model.fullSize(root)) + ", image is " + hex(image.size()));
            return;
        }
        const TreeItem* r = item(root);
        if (!same(r->header(), image, 0) || !same(r->body(), image, r->headerSize())
            || !same(r->tail(), image, (UINT64)r->headerSize() + r->bodySize()))
            report("R1-data", root, "bytes differ from the input image");
    }

    void checkItem(const UModelIndex & index)
    {
        const TreeItem* it = item(index);
        const UModelIndex parent = index.parent();
        const bool compressed = model.compressed(index);
        const bool parentCompressed = parent.isValid() && model.compressed(parent);

        // R3: compressed flag propagates down, and a compression boundary carries the decompressed data
        if (parentCompressed && !compressed)
            report("R3-flag", index, "child of a compressed item is not marked compressed");
        if (compressed && !parentCompressed && it->hasEmptyUncompressedData())
            report("R3-boundary", index, "compressed with an uncompressed parent, but has no uncompressed data");

        // R4: every physically present range appears once, unless one item contains the other
        if (!compressed || !parentCompressed) {
            const std::pair<UINT32, UINT32> key(model.base(index), it->fullSize());
            std::map<std::pair<UINT32, UINT32>, std::string>::const_iterator found = ranges.find(key);
            const std::string p = path(index);
            if (found == ranges.end())
                ranges[key] = p;
            else if (p.compare(0, found->second.size() + 1, found->second + ".") != 0)
                report("R4-duplicate", index, "range " + hex(key.first) + "+" + hex(key.second)
                    + " is also item [" + found->second + "]");
        }

        if (model.rowCount(index) > 0)
            checkChildren(index);
        for (int i = 0; i < model.rowCount(index); i++)
            checkItem(model.index(i, 0, index));
    }

    // R2: children tile the parent's data (body, or uncompressed data at a compression boundary)
    void checkChildren(const UModelIndex & index)
    {
        const TreeItem* it = item(index);
        const bool boundary = model.compressed(index) && !it->hasEmptyUncompressedData();
        const UByteArray data = boundary ? it->uncompressedData() : it->body();
        const UINT64 start = it->headerSize();
        const UINT64 end = start + (UINT64)data.size();
        const std::string where = boundary ? "uncompressed data" : "body";

        std::vector<std::pair<UINT64, int> > order;
        for (int i = 0; i < model.rowCount(index); i++)
            order.push_back(std::make_pair((UINT64)model.offset(model.index(i, 0, index)), i));
        if (!std::is_sorted(order.begin(), order.end()))
            report("R2-order", index, "children are not in offset order");
        std::stable_sort(order.begin(), order.end());

        UINT64 expected = start;
        for (size_t k = 0; k < order.size(); k++) {
            const UModelIndex child = model.index(order[k].second, 0, index);
            const TreeItem* c = item(child);
            const UINT64 offset = order[k].first;
            const UINT64 size = c->fullSize();
            const UINT64 align = c->hasEmptyAlignmentBytes() ? 0 : (UINT64)c->alignmentBytes().size();
            if (offset > expected)
                report("R2-gap", index, where + " bytes " + hex(expected) + ".." + hex(offset - 1)
                    + " are not covered, next child is [" + path(child) + "]");
            else if (offset < expected)
                report("R2-overlap", child, "starts at " + hex(offset) + ", previous child ends at "
                    + hex(expected));
            if (offset < start || offset + size + align > end) {
                report("R2-bounds", child, "range " + hex(offset) + ".." + hex(offset + size + align - 1)
                    + " is outside parent " + where + " " + hex(start) + ".." + hex(end - 1));
            }
            else {
                const UINT64 pos = offset - start;
                if (!same(c->header(), data, pos) || !same(c->body(), data, pos + c->headerSize())
                    || !same(c->tail(), data, pos + c->headerSize() + c->bodySize()))
                    report("R2-data", child, "bytes differ from parent " + where + " at " + hex(offset));
                else if (align && !same(c->alignmentBytes(), data, pos + size))
                    report("R2-data", child, "alignment bytes differ from parent " + where);
            }
            expected = std::max(expected, offset + size + align);
        }
        if (expected < end)
            report("R2-gap", index, where + " bytes " + hex(expected) + ".." + hex(end - 1)
                + " after the last child are not covered");
    }
};

int main(int argc, char* argv[])
{
    std::string imagePath, outPath;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            outPath = argv[++i];
        else if (argv[i][0] != '-' && imagePath.empty())
            imagePath = argv[i];
        else {
            imagePath.clear();
            break;
        }
    }
    if (imagePath.empty()) {
        std::cerr << "Usage: uefitool_treecheck [-o output.txt] image" << std::endl;
        return 2;
    }
    std::ifstream in(imagePath.c_str(), std::ios::binary);
    if (!in) {
        std::cerr << "Can't open " << imagePath << std::endl;
        return 2;
    }
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() > (size_t)INT32_MAX) {
        std::cerr << "Image too large: " << imagePath << std::endl;
        return 2;
    }
    const UByteArray image(bytes.data(), (int32_t)bytes.size());

    TreeModel model;
    FfsParser parser(&model);
    const USTATUS result = parser.parse(image);
    TreeChecker checker(model);
    checker.check(image);

    std::ostringstream out;
    out << "# uefitool_treecheck v1\n# parse=" << result << " violations=" << checker.violations.size() << '\n';
    for (std::map<std::string, int>::const_iterator i = checker.counts.begin(); i != checker.counts.end(); ++i)
        out << "# " << i->first << '=' << i->second << '\n';
    for (size_t i = 0; i < checker.violations.size(); i++)
        out << checker.violations[i] << '\n';

    if (outPath.empty()) {
        std::cout << out.str();
        return 0;
    }
    std::ofstream f(outPath.c_str(), std::ios::binary | std::ios::trunc);
    f << out.str();
    if (!f) {
        std::cerr << "Can't write " << outPath << std::endl;
        return 2;
    }
    return 0;
}
