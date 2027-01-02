/* findcommand.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef FINDCOMMAND_H
#define FINDCOMMAND_H

#include <string>
#include <vector>

#include "../common/basetypes.h"
#include "../common/treemodel.h"
#include "../common/ustring.h"
#include "patternfinder.h"
#include "searchpattern.h"

// The command find of UEFIExtract. Scripts read what it prints, so that is the results and nothing else
class FindCommand {
public:
    FindCommand() : scope(PatternFinder::All), output(List), withDump(false) { }

    // Reads the arguments behind the word find. With any result but success the problem says what is wrong
    USTATUS readArguments(const std::vector<UString> & arguments, UString & problem);
    // Searches the tree of the image at the path, prints the results, and dumps what they name if asked for that
    USTATUS run(TreeModel* model, const UString & path, UString & problem) const;

private:
    enum Output { List, Count, Sections };

    static bool readScope(const UString & word, PatternFinder::Scope & scope);
    static UString resultsOf(const PatternFinder & finder, const Output output);
    static USTATUS searchLine(PatternFinder & finder, const std::string & line, UString & printed);
    USTATUS runPatternsFile(PatternFinder & finder, UString & problem) const;

    PatternFinder::Scope scope;
    Output output;
    bool withDump;
    UString patternText;
    SearchPattern pattern;
    UString patternsPath; // Of a file of patterns, which takes the place of the pattern
    UByteArray patterns;  // What is in it
};

#endif // FINDCOMMAND_H
