/* arguments.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "arguments.h"

#include "../common/buildoutcome.h"
#include "../common/changelist.h"
#include "../common/utility.h"

static const char END_OF_OPTIONS[] = "--";
static const char UTEF[] = "--utef";

static bool allow(const std::string & name, std::vector<UINT8> & allowed, std::string & problem)
{
    std::string names;
    for (UINT8 risk = RiskKinds::BrokenHash; risk <= RiskKinds::Last; risk++) {
        const std::string known = uToUtf8(riskName(risk));
        if (name == known) {
            allowed.push_back(risk);
            return true;
        }
        if (risk == RiskKinds::Last)
            names += " or ";
        else if (!names.empty())
            names += ", ";
        names += known;
    }
    problem = "Nothing named " + name + " can be allowed, only " + names;
    return false;
}

static bool isVersion(const std::string & word)
{
    return word == "-v" || word == "--version";
}

// Takes the options, and leaves the other words
static bool readOptions(const std::vector<std::string> & words, Arguments & arguments,
                        std::vector<std::string> & others, std::string & problem)
{
    size_t next = 0;
    while (next < words.size()) {
        const std::string & word = words[next];
        next++;
        if (word == END_OF_OPTIONS) {
            others.insert(others.end(), words.begin() + (std::ptrdiff_t)next, words.end());
            return true;
        }
        if (word[0] != '-') {
            others.push_back(word);
            continue;
        }
        if (word == "--plan" || word == "--log") {
            arguments.isPlan |= word == "--plan";
            arguments.showsLog |= word == "--log";
            continue;
        }
        if (word == UTEF)
            continue;
        if (isVersion(word)) {
            problem = word + " shows the version, and has to stand alone";
            return false;
        }
        if (word != "-o" && word != "--output" && word != "--allow") {
            problem = "There is no option " + word;
            return false;
        }
        // Another option there means that the word was forgotten
        if (next == words.size() || words[next][0] == '-') {
            problem = "The option " + word + " needs a word behind it";
            return false;
        }
        const std::string & value = words[next];
        next++;
        if (word == "--allow") {
            if (!allow(value, arguments.allowed, problem))
                return false;
            continue;
        }
        if (!arguments.output.empty()) {
            problem = "The new image can have only one name";
            return false;
        }
        arguments.output = value;
    }
    return true;
}

// Whether help is asked for, whatever else there is, or the version. That one has to stand alone, as "-v" asks
// other tools to say more, and a script would take the exit code for that of a new image
static bool isQuestion(const std::vector<std::string> & words, Arguments & arguments)
{
    for (size_t i = 0; i < words.size() && words[i] != END_OF_OPTIONS; i++) {
        arguments.asksForHelp |= words[i] == "-h" || words[i] == "--help";
        arguments.isUtef |= words[i] == UTEF;
    }
    arguments.asksForVersion = words.size() == 1 && isVersion(words[0]);
    return arguments.asksForHelp || arguments.asksForVersion;
}

// The words behind the image as a line of a list. The name of a file is the last one of a line that needs one, and
// quotes keep its spaces, and it from being taken for another word
static bool readCommand(const std::vector<std::string> & words, std::string & command, std::string & problem)
{
    static const size_t BEFORE_FILE = 2;
    bool hasFile = words[0] == "replace" && words.size() > BEFORE_FILE;
    hasFile |= words[0] == "insert" && words.size() > BEFORE_FILE + 1;
    for (size_t i = 0; i < words.size(); i++) {
        for (size_t k = 0; k < words[i].size(); k++) {
            if ((UINT8)words[i][k] < ' ') {
                problem = "A change can't have line ends or other control characters in it";
                return false;
            }
        }
        if (i > 0)
            command += " ";
        if (hasFile && i + 1 == words.size())
            command += "\"" + words[i] + "\"";
        else
            command += words[i];
    }
    return true;
}

// The words are known to be right
static std::vector<std::string> listWordsOf(const std::vector<std::string> & words)
{
    std::vector<std::string> kept;
    bool hasImage = false;
    bool hasOptions = true;
    for (size_t i = 0; i < words.size(); i++) {
        const std::string & word = words[i];
        const bool isOption = hasOptions && word[0] == '-';
        if (isOption && (word == "-o" || word == "--output")) {
            i++;
            continue;
        }
        if (!isOption && !hasImage) {
            hasImage = true;
            continue;
        }
        hasOptions = hasOptions && word != END_OF_OPTIONS;
        kept.push_back(word);
        if (isOption && word == "--allow") {
            i++;
            kept.push_back(words[i]);
        }
    }
    return kept;
}

bool readArguments(const std::vector<std::string> & words, Arguments & arguments, std::string & problem)
{
    arguments = Arguments();
    problem.clear();
    if (isQuestion(words, arguments))
        return true;
    for (size_t i = 0; i < words.size(); i++) {
        if (words[i].empty()) {
            problem = "One of the words is empty";
            return false;
        }
    }
    std::vector<std::string> others;
    if (!readOptions(words, arguments, others, problem))
        return false;
    if (others.empty()) {
        problem = "No image is named";
        return false;
    }
    arguments.image = others[0];
    others.erase(others.begin());
    if (others.empty()) {
        problem = "Neither a list of changes nor a change is given";
        return false;
    }
    // All of a change can be one word, in quotes as the option for patches of the older tool had it
    if (beginsChange(others[0].substr(0, others[0].find(' ')))) {
        if (!readCommand(others, arguments.command, problem))
            return false;
        arguments.listWords = listWordsOf(words);
    }
    else if (others.size() > 1) {
        problem = "Only one list of changes can be given, so " + others[1] + " is too much";
        return false;
    }
    else {
        arguments.list = others[0];
    }
    if (arguments.output.empty() && !arguments.isPlan) {
        problem = "Say where the new image goes with -o FILE, or ask only for the --plan";
        return false;
    }
    return true;
}
