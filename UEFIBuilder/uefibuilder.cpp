/* uefibuilder.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "uefibuilder.h"

#include <algorithm>

#include "../common/buildreport.h"
#include "../common/buildsession.h"
#include "../common/changelist.h"
#include "../common/ffsparser.h"
#include "../common/files.h"
#include "../common/formats/uefi/uefi_image_descriptor.h"
#include "../common/listresolver.h"
#include "../common/utility.h"
#include "../version.h"
#include "arguments.h"

static const char PROGRAM_NAME[] = "UEFIBuilder";
static const char LOG_HEADING[] = "What was done";

namespace {

class BuilderRun {
public:
    BuilderRun(const Arguments & runArguments, std::ostream & outStream, std::ostream & errStream)
        : arguments(runArguments),
          out(outStream),
          err(errStream)
    { }
    UINT8 run();

private:
    const Arguments & arguments;
    std::ostream & out;
    std::ostream & err;
    UByteArray image;
    ChangeList list;
    std::vector<std::string> fileNames; // One for each line, empty for a line without a file
    std::vector<UByteArray> files;
    std::vector<ListRemark> skipped; // What is said about lines that did nothing, for the log

    std::string logName() const { return arguments.output + ".log"; }
    UINT8 stop(const UINT8 code, const std::string & why);
    std::string remarkText(const ListRemark & remark) const;
    void showProblems(const std::vector<ListRemark> & problems, const TreeModel & model);
    void showSkipped(const std::vector<ListRemark> & notes);
    std::vector<UString> skippedInOrder() const;
    UINT8 readList();
    UINT8 readFiles();
    UINT8 checkOutput(const std::string & name);
    UINT8 change(const ParsedImage & parsed);
    std::string withoutQuestions(const BuildOutcome & outcome) const;
    UINT8 save(const BuildOutcome & outcome, const std::string & log);
};

} // namespace

static std::string indented(const std::string & heading, const std::vector<UString> & lines)
{
    if (lines.empty())
        return std::string();
    std::string text = heading + "\n";
    for (size_t i = 0; i < lines.size(); i++)
        text += "  " + uToUtf8(lines[i]) + "\n";
    return text;
}

static std::vector<UString> changesToText(const TreeModel & model, const std::vector<ImageChange> & changes,
                                          const bool hasFolders)
{
    std::vector<UString> lines;
    for (size_t i = 0; i < changes.size(); i++) {
        ImageChange change = changes[i];
        if (!hasFolders)
            change.source = uFromUtf8(nameAlone(uToUtf8(change.source)));
        lines.push_back(changeToText(model, change));
    }
    return lines;
}

static std::string hashText(const UByteArray & bytes)
{
    const UByteArray digits = hashOf(TCG_HASH_ALGORITHM_ID_SHA256, bytes).toHex();
    return std::string(digits.constData(), (size_t)digits.size());
}

UINT8 BuilderRun::stop(const UINT8 code, const std::string & why)
{
    out.flush();
    err << PROGRAM_NAME << ": " << why << std::endl;
    return code;
}

// What is said about a line, which has no number if it is the only one
std::string BuilderRun::remarkText(const ListRemark & remark) const
{
    std::string text = uToUtf8(inOneLine(remark.text));
    if (remark.line != 0 && arguments.command.empty())
        text = "Line " + std::to_string(remark.line) + ": " + text;
    return text;
}

void BuilderRun::showProblems(const std::vector<ListRemark> & problems, const TreeModel & model)
{
    for (size_t i = 0; i < problems.size(); i++) {
        stop(ExitCodes::WrongList, remarkText(problems[i]));
        const std::vector<UModelIndex> & matches = problems[i].matches;
        for (size_t k = 0; k < matches.size(); k++)
            err
                << "  "
                << k + 1
                << "/"
                << matches.size()
                << "  "
                << uToUtf8(inOneLine(nameOf(model, matches[k])))
                << " ("
                << uToUtf8(positionOf(model, matches[k]))
                << ")"
                << std::endl;
    }
}

void BuilderRun::showSkipped(const std::vector<ListRemark> & notes)
{
    for (size_t i = 0; i < notes.size(); i++)
        out << remarkText(notes[i]) << std::endl;
    skipped.insert(skipped.end(), notes.begin(), notes.end());
}

static bool isEarlier(const ListRemark & first, const ListRemark & second)
{
    return first.line < second.line;
}

// Some are found when the list is read, and others only in the image
std::vector<UString> BuilderRun::skippedInOrder() const
{
    std::vector<ListRemark> remarks = skipped;
    std::stable_sort(remarks.begin(), remarks.end(), isEarlier);
    std::vector<UString> lines;
    for (size_t i = 0; i < remarks.size(); i++)
        lines.push_back(uFromUtf8(remarkText(remarks[i])));
    return lines;
}

UINT8 BuilderRun::readList()
{
    // A place in the image needs a list that names the image, and a single change is always for the one next to it
    const std::string command = "image " + hashText(image) + "\n" + arguments.command;
    UByteArray text(command.data(), (int)command.size());
    if (!arguments.list.empty() && !readFile(arguments.list, text))
        return stop(ExitCodes::WrongFile, arguments.list + " can't be read");
    std::vector<ListRemark> problems;
    std::vector<ListRemark> notes;
    const bool isRight = readChangeList(text, list, problems, notes);
    showSkipped(notes);
    showProblems(problems, TreeModel());
    return isRight ? ExitCodes::Done : ExitCodes::WrongList;
}

UINT8 BuilderRun::readFiles()
{
    UINT8 code = ExitCodes::Done;
    FilesByName filesByName;
    for (size_t i = 0; i < list.lines.size(); i++) {
        const std::string given = uToUtf8(list.lines[i].file);
        const std::string name = besideFile(arguments.list, given);
        UByteArray bytes;
        if (!name.empty() && !filesByName.read(name, bytes)) {
            const ListRemark remark = { list.lines[i].line, uFromUtf8(given + " can't be read"),
                                        std::vector<UModelIndex>() };
            code = stop(ExitCodes::WrongFile, remarkText(remark));
        }
        fileNames.push_back(name);
        files.push_back(bytes);
    }
    return code;
}

// Nothing that the run reads is written over, whatever name leads to it. What can't be written is found out here,
// so that nobody waits for a build that can't be saved, and a plan says so too
UINT8 BuilderRun::checkOutput(const std::string & name)
{
    const std::string folder = folderOf(name);
    if (!isThere(folder))
        return stop(ExitCodes::WrongFile, "The folder for " + name + " isn't there");
    if (isNoFile(name))
        return stop(ExitCodes::WrongFile, name + " isn't a file that can be replaced");
    if (isSameFile(name, arguments.image))
        return stop(ExitCodes::WrongFile, name + " is the image the changes are for, which stays as it is");
    std::vector<std::string> used = fileNames;
    used.push_back(arguments.list);
    for (size_t i = 0; i < used.size(); i++) {
        if (isSameFile(name, used[i]))
            return stop(ExitCodes::WrongFile,
                        name + " is a file that the changes come from, which stays as it is");
    }
    if (!takesNewFiles(folder))
        return stop(ExitCodes::WrongFile, "No new file can be made in the folder for " + name);
    if (isProtected(name))
        return stop(ExitCodes::WrongFile, name + " is write-protected, so it stays as it is");
    return ExitCodes::Done;
}

UINT8 BuilderRun::save(const BuildOutcome & outcome, const std::string & log)
{
    const NewFile newImage = { arguments.output, outcome.image };
    const NewFile newLog = { logName(), UByteArray(log.data(), (int)log.size()) };
    // An older image has to be there until the new one takes its name, so that one is the last
    std::vector<NewFile> newFiles;
    newFiles.push_back(newLog);
    newFiles.push_back(newImage);
    if (!writeFiles(newFiles))
        return stop(ExitCodes::WrongFile,
                    arguments.output
                        + " and its log can't be written, and older ones stay as they were."
                          " The disk may be full, or another program may have one of them open");
    out << "Saved as " << arguments.output << std::endl;
    return ExitCodes::Done;
}

// The options that answer the open questions, or nothing without any
std::string BuilderRun::withoutQuestions(const BuildOutcome & outcome) const
{
    std::string options;
    for (size_t i = 0; i < outcome.questions.size(); i++) {
        const UINT8 risk = outcome.questions[i].risk;
        if (std::find(arguments.allowed.begin(), arguments.allowed.end(), risk) == arguments.allowed.end())
            options += " --allow " + uToUtf8(riskName(risk));
    }
    return options;
}

UINT8 BuilderRun::change(const ParsedImage & parsed)
{
    const ResolvedList resolved = resolveChangeList(parsed, list, files);
    showSkipped(resolved.notes);
    showProblems(resolved.problems, parsed.model);
    if (resolved.changesNothing)
        return ExitCodes::NothingToChange;
    if (!resolved.problems.empty())
        return ExitCodes::WrongList;

    const BuildOutcome outcome = tryChanges(parsed, resolved.changes);
    const std::string effects = indented("What they lead to", outcomeToText(outcome, arguments.allowed));
    const std::string done = indented(LOG_HEADING, buildLogToText(parsed.model, outcome.log));
    out << indented("Changes", changesToText(parsed.model, resolved.changes, true)) << effects;
    if (arguments.showsLog)
        out << done;
    out.flush();

    const std::string options = withoutQuestions(outcome);
    if (!outcome.refusals.empty())
        return stop(ExitCodes::Refused, "There is no new image, as something is refused");
    if (!outcome.isChanged)
        return stop(ExitCodes::NothingToChange, "There is no new image, as the changes leave this one as it was");
    if (!options.empty())
        return stop(ExitCodes::OpenQuestions, "There is no new image without" + options);
    if (arguments.isPlan) {
        out << "The new image can be saved" << std::endl;
        return ExitCodes::Done;
    }
    const std::string log = std::string(PROGRAM_NAME)
        + " " PROGRAM_VERSION "\nImage SHA-256: "
        + hashText(image)
        + "\nNew image SHA-256: "
        + hashText(outcome.image)
        + "\n\n"
        + indented("Not applied", skippedInOrder())
        + indented("Changes", changesToText(parsed.model, resolved.changes, false))
        + effects
        + done;
    return save(outcome, log);
}

UINT8 BuilderRun::run()
{
    if (!readFile(arguments.image, image))
        return stop(ExitCodes::WrongFile, arguments.image + " can't be read");
    UINT8 code = readList();
    if (code == ExitCodes::Done)
        code = readFiles();
    if (code == ExitCodes::Done && !arguments.output.empty())
        code = checkOutput(arguments.output);
    if (code == ExitCodes::Done && !arguments.output.empty())
        code = checkOutput(logName());
    if (code != ExitCodes::Done)
        return code;

    TreeModel model;
    FfsParser parser(&model);
    const USTATUS result = parser.parse(image);
    if (result == U_STORES_NOT_FOUND) // The last thing it looks for
        return stop(ExitCodes::WrongFile, arguments.image + " isn't an image, or holds nothing that is known");
    if (result != U_SUCCESS)
        return stop(ExitCodes::WrongFile,
                    arguments.image + " can't be read as an image: " + uToUtf8(errorCodeToUString(result)));
    const std::vector<Message> messages = parser.getMessages();
    const ParsedImage parsed = { image, model, messages };
    return change(parsed);
}

// clang-format off
static void showUsage(std::ostream & out)
{
    out << PROGRAM_NAME << " " PROGRAM_VERSION "\n"
        "Changes an image, says what that leads to, and saves the new image unless something stands against it.\n"
        "\n"
        "Usage: UEFIBuilder IMAGE LIST -o NEW_IMAGE [options]\n"
        "       UEFIBuilder IMAGE CHANGE -o NEW_IMAGE [options]\n"
        "       UEFIBuilder {-h | --help | -v | --version}\n"
        "\n"
        "LIST is a text file with one change in each line. A single CHANGE is one of\n"
        "  replace ITEM FILE          the whole item, with its header\n"
        "  replace ITEM body FILE     only what is behind the header\n"
        "  insert before ITEM FILE    a new file or section, also \"after\" or \"into\" an item\n"
        "  remove ITEM\n"
        "  GUID TYPE P:FIND:WRITE     bytes in the sections of a file, also at an offset with O:OFFSET:WRITE\n"
        "An ITEM is one of\n"
        "  GUID [file]                a file\n"
        "  GUID TYPE                  a section of it, by its type in two hex digits, such as 10 for PE32\n"
        "  volume GUID, region NAME, microcode CPUID, at ADDRESS, item PATH\n"
        "If several items fit, 2/3 behind the item means the second one of three, and \"all\" every one.\n"
        "\n"
        "Options:\n"
        "  -o, --output NEW_IMAGE     what was done goes to NEW_IMAGE.log\n"
        "  --plan                     only say what the changes lead to, and write nothing\n"
        "  --log                      show the log too\n"
        "  --allow RISK               answer a question with yes: broken-hash, unverified-hash, recovery,\n"
        "                             moved-target, wrong-checksum or own-file. For several, give the option\n"
        "                             several times\n"
        "  --                         the end of the options, for names that begin with \"-\"\n"
        "\n"
        "Exit codes: 0 done, 1 wrong arguments, 2 a list with a mistake or for another image, 3 refused,\n"
        "4 questions are open, 5 nothing to change, 6 a file can't be read or written, 7 not enough memory. With\n"
        "any code but 0 there is no new image, and older files stay as they were\n";
    out.flush();
}
// clang-format on

UINT8 runBuilder(const std::vector<std::string> & words, std::ostream & out, std::ostream & err)
{
    Arguments arguments;
    std::string problem;
    if (!readArguments(words, arguments, problem)) {
        err << PROGRAM_NAME << ": " << problem << "\nTry " << PROGRAM_NAME << " --help" << std::endl;
        return ExitCodes::WrongArguments;
    }
    if (arguments.asksForHelp) {
        showUsage(out);
        return ExitCodes::Done;
    }
    if (arguments.asksForVersion) {
        out << PROGRAM_NAME << " " PROGRAM_VERSION << std::endl;
        return ExitCodes::Done;
    }
    return BuilderRun(arguments, out, err).run();
}
