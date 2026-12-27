/* uefibuild.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "uefibuild.h"

#include <algorithm>

#include "../common/buildreport.h"
#include "../common/buildsession.h"
#include "../common/changelist.h"
#include "../common/ffsparser.h"
#include "../common/files.h"
#include "../common/listfiles.h"
#include "../common/listresolver.h"
#include "../common/utility.h"
#include "../version.h"
#include "arguments.h"

static const char PROGRAM_NAME[] = "UEFIBuild";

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
    ListFiles files;
    std::vector<ListRemark> skipped; // What is said about lines that did nothing, for the log

    std::string logName() const { return arguments.output + ".log"; }
    UINT8 stop(const UINT8 code, const std::string & why);
    std::vector<UString> remarkLines(const ListRemark & remark, const TreeModel & model) const;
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

UINT8 BuilderRun::stop(const UINT8 code, const std::string & why)
{
    out.flush();
    err << PROGRAM_NAME << ": " << why << std::endl;
    return code;
}

// What is said about a line, which has no number if it is the only one
std::vector<UString> BuilderRun::remarkLines(const ListRemark & remark, const TreeModel & model) const
{
    return remarkToText(model, remark, arguments.command.empty());
}

std::string BuilderRun::remarkText(const ListRemark & remark) const
{
    ListRemark alone = remark;
    alone.matches.clear();
    return uToUtf8(remarkLines(alone, TreeModel())[0]);
}

void BuilderRun::showProblems(const std::vector<ListRemark> & problems, const TreeModel & model)
{
    for (size_t i = 0; i < problems.size(); i++) {
        const std::vector<UString> lines = remarkLines(problems[i], model);
        stop(ExitCodes::WrongList, uToUtf8(lines[0]));
        for (size_t k = 1; k < lines.size(); k++)
            err << uToUtf8(lines[k]) << std::endl;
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
    const std::string command = "image " + sha256Text(image) + "\n" + arguments.command;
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
    files = readListFiles(arguments.list, list);
    for (size_t i = 0; i < files.unreadable.size(); i++)
        stop(ExitCodes::WrongFile, remarkText(files.unreadable[i]));
    return files.unreadable.empty() ? ExitCodes::Done : ExitCodes::WrongFile;
}

// What can't be written is found out here, so that nobody waits for a build that can't be saved, and a plan says
// so too
UINT8 BuilderRun::checkOutput(const std::string & name)
{
    std::vector<std::string> used = files.names;
    used.push_back(arguments.list);
    const std::string problem = outputProblem(name, arguments.image, used);
    if (problem.empty())
        return ExitCodes::Done;
    return stop(ExitCodes::WrongFile, problem);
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
    const ResolvedList resolved = resolveChangeList(parsed, list, files.bytes);
    showSkipped(resolved.notes);
    showProblems(resolved.problems, parsed.model);
    if (resolved.changesNothing)
        return ExitCodes::NothingToChange;
    if (!resolved.problems.empty())
        return ExitCodes::WrongList;

    const BuildOutcome outcome = tryChanges(parsed, resolved.changes);
    out << changesPart(parsed.model, resolved.changes, true) << effectsPart(outcome, arguments.allowed);
    if (arguments.showsLog)
        out << donePart(parsed.model, outcome.log);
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
    const std::string log = logFileText(std::string(PROGRAM_NAME) + " " PROGRAM_VERSION, parsed, resolved.changes,
                                        outcome, arguments.allowed, skippedInOrder());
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
        "Usage: UEFIBuild IMAGE LIST -o NEW_IMAGE [options]\n"
        "       UEFIBuild IMAGE CHANGE -o NEW_IMAGE [options]\n"
        "       UEFIBuild {-h | --help | -v | --version}\n"
        "\n"
        "LIST is a text file with one change in each line, or one in the UEFITool Exchange Format. A single\n"
        "CHANGE is one of\n"
        "  replace ITEM FILE          the whole item, with its header\n"
        "  replace ITEM body FILE     only what is behind the header\n"
        "  insert before ITEM FILE    a new file, section or microcode, also \"after\" or \"into\" an item\n"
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
        "                             moved-target, wrong-checksum, own-file, start-order, volume-version\n"
        "                             or larger-window. For several, give the option several times\n"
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
