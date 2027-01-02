/* findcommand.cpp

Copyright (c) 2018, LongSoft. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/
#include "findcommand.h"
#include "../common/filesystem.h"
#include "../common/utility.h"
#include "ffsdumper.h"

#include <cstring>
#include <iostream>
#include <sstream>
#include <string>

// Of UTF-8
static const char* const BYTE_ORDER_MARK = "\xEF\xBB\xBF";

bool FindCommand::readScope(const UString & word, PatternFinder::Scope & scope)
{
    if (word == UString("header"))
        scope = PatternFinder::Header;
    else if (word == UString("body"))
        scope = PatternFinder::Body;
    else if (word == UString("all"))
        scope = PatternFinder::All;
    else
        return false;
    return true;
}

USTATUS FindCommand::readArguments(const std::vector<UString> & arguments, UString & problem)
{
    std::vector<UString> words;
    bool withCount = false;
    bool withSections = false;
    for (size_t i = 0; i < arguments.size(); i++) {
        const std::string argument = arguments[i].toLocal8Bit();
        if (argument == "--count")
            withCount = true;
        else if (argument == "--sections")
            withSections = true;
        else if (argument == "--dump")
            withDump = true;
        else if (argument.compare(0, 2, "--") == 0) {
            problem = usprintf("unknown option \"%s\"", argument.c_str());
            return U_INVALID_PARAMETER;
        }
        else
            words.push_back(arguments[i]);
    }

    if (words.size() < 2) {
        problem = UString("find needs header, body or all and a pattern, or the word file and a file of patterns");
        return U_INVALID_PARAMETER;
    }
    // Most likely a text with spaces and without quotes
    if (words.size() > 2) {
        problem = usprintf("find takes one pattern, but there is \"%s\" behind it", words[2].toLocal8Bit());
        return U_INVALID_PARAMETER;
    }
    if (words[0] == UString("file")) {
        if (withCount || withSections || withDump) {
            problem = UString("a file of patterns takes no options, as each line says what to print");
            return U_INVALID_PARAMETER;
        }
        patternsPath = words[1];
        if (!readFileIntoBuffer(patternsPath, patterns)) {
            problem = usprintf("cannot read \"%s\"", patternsPath.toLocal8Bit());
            return U_FILE_OPEN;
        }
        return U_SUCCESS;
    }

    if (!readScope(words[0], scope)) {
        problem = usprintf("unknown search scope \"%s\"", words[0].toLocal8Bit());
        return U_INVALID_PARAMETER;
    }
    if (withCount && withSections) {
        problem = UString("give either --count or --sections");
        return U_INVALID_PARAMETER;
    }
    if (withCount)
        output = Count;
    else if (withSections)
        output = Sections;
    patternText = words[1];
    if (!pattern.read(patternText)) {
        problem = usprintf("invalid pattern \"%s\"", patternText.toLocal8Bit());
        return U_INVALID_PARAMETER;
    }
    return U_SUCCESS;
}

UString FindCommand::resultsOf(const PatternFinder & finder, const Output output)
{
    if (output == Count)
        return usprintf("%u\n", (UINT32)finder.results().size());
    return finder.lines();
}

// A list that breaks off, as on a full disk, must not look like a whole one
static bool isOutputWhole(UString & problem)
{
    if (std::cout.good())
        return true;
    problem = UString("cannot write all results");
    return false;
}

USTATUS FindCommand::run(TreeModel* model, const UString & path, UString & problem) const
{
    PatternFinder finder(model);
    if (!patternsPath.isEmpty())
        return runPatternsFile(finder, problem);

    const UString folder = path + UString(".dump");
    if (withDump && isExistOnFs(folder)) {
        problem = usprintf("\"%s\" already exists", folder.toLocal8Bit());
        return U_DIR_ALREADY_EXIST;
    }
    finder.find(pattern, scope, output == Sections);
    if (finder.results().empty()) {
        problem = usprintf("pattern %s: %s", patternText.toLocal8Bit(),
                           errorCodeToUString(U_ITEM_NOT_FOUND).toLocal8Bit());
        return U_ITEM_NOT_FOUND;
    }
    std::cout << resultsOf(finder, output).toLocal8Bit() << std::flush;
    if (!isOutputWhole(problem))
        return U_FILE_WRITE;
    if (!withDump)
        return U_SUCCESS;
    const USTATUS result = FfsDumper(model).dumpItems(model->index(0, 0), folder, finder.namedItems());
    if (result)
        problem = usprintf("cannot dump into \"%s\": %s", folder.toLocal8Bit(),
                           errorCodeToUString(result).toLocal8Bit());
    return result;
}

// Searches for a line of a file of patterns: a scope, a kind of result and a pattern, separated by spaces. Gives
// what to print for it. A line that can't be read is an invalid parameter
USTATUS FindCommand::searchLine(PatternFinder & finder, const std::string & line, UString & printed)
{
    const std::string::size_type scopeEnd = line.find(' ');
    const std::string::size_type outputEnd =
        scopeEnd == std::string::npos ? scopeEnd : line.find(' ', scopeEnd + 1);
    if (outputEnd == std::string::npos) {
        printed = UString("skipped, too few arguments\n");
        return U_INVALID_PARAMETER;
    }

    PatternFinder::Scope scope;
    if (!readScope(UString(line.substr(0, scopeEnd).c_str()), scope)) {
        printed = UString("skipped, invalid search mode\n");
        return U_INVALID_PARAMETER;
    }

    const std::string word = line.substr(scopeEnd + 1, outputEnd - scopeEnd - 1);
    Output output;
    if (word == "list")
        output = List;
    else if (word == "count")
        output = Count;
    else if (word == "sections")
        output = Sections;
    else {
        printed = UString("skipped, invalid result type\n");
        return U_INVALID_PARAMETER;
    }

    // A text can have spaces, so it goes up to the end of the line. Behind hex digits there can be a remark
    std::string text = line.substr(outputEnd + 1);
    if (text.compare(0, std::string(TEXT_PATTERN_PREFIX).size(), TEXT_PATTERN_PREFIX) != 0)
        text = text.substr(0, text.find(' '));
    SearchPattern pattern;
    // A text ends at a zero byte, so the pattern would be searched for without what follows
    const bool hasZero = text.find('\0') != std::string::npos;
    if (hasZero || !pattern.read(UString(text.c_str()))) {
        printed = UString("skipped, invalid pattern\n");
        return U_INVALID_PARAMETER;
    }

    finder.find(pattern, scope, output == Sections);
    if (finder.results().empty())
        return U_ITEM_NOT_FOUND;
    printed = resultsOf(finder, output);
    return U_SUCCESS;
}

USTATUS FindCommand::runPatternsFile(PatternFinder & finder, UString & problem) const
{
    std::istringstream file(std::string(patterns.constData(), (size_t)patterns.size()));
    std::string line;
    bool isAnyFound = false;
    UINT32 skipped = 0;
    bool isFirstLine = true;
    while (std::getline(file, line)) {
        // Some editors put this mark in front of a text in UTF-8
        if (isFirstLine && line.compare(0, strlen(BYTE_ORDER_MARK), BYTE_ORDER_MARK) == 0)
            line.erase(0, strlen(BYTE_ORDER_MARK));
        isFirstLine = false;
        // A file from Windows keeps this part of its line ends on other systems
        if (!line.empty() && line[line.size() - 1] == '\r')
            line.erase(line.size() - 1);
        if (line.empty() || line[0] == '#')
            continue;
        UString printed("nothing found\n");
        const USTATUS result = searchLine(finder, line, printed);
        isAnyFound |= result == U_SUCCESS;
        skipped += result == U_INVALID_PARAMETER;
        std::cout << line << std::endl << printed.toLocal8Bit() << std::endl;
    }
    if (!isOutputWhole(problem))
        return U_FILE_WRITE;
    // Who reads the exit code alone has to learn that not all was searched for
    if (skipped > 0) {
        problem = usprintf("patterns of \"%s\": lines skipped: %u", patternsPath.toLocal8Bit(), skipped);
        return U_INVALID_PARAMETER;
    }
    if (isAnyFound)
        return U_SUCCESS;
    problem = usprintf("patterns of \"%s\": %s", patternsPath.toLocal8Bit(),
                       errorCodeToUString(U_ITEM_NOT_FOUND).toLocal8Bit());
    return U_ITEM_NOT_FOUND;
}
