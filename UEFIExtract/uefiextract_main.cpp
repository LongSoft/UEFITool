/* uefiextract_main.cpp
Copyright (c) 2018, LongSoft. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php
THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.
*/

#include <iostream>
#include <cstring>
#include <cstdlib>

#include "../version.h"
#include "../common/basetypes.h"
#include "../common/console.h"
#include "../common/ustring.h"
#include "../common/filesystem.h"
#include "../common/ffsparser.h"
#include "../common/ffsreport.h"
#include "../common/databases.h"
#include "../common/utility.h"
#include "ffsdumper.h"
#include "findcommand.h"
#include "searchpattern.h"
#include "utefcommand.h"

enum ReadType { READ_INPUT, READ_OUTPUT, READ_MODE, READ_SECTION, READ_PATTERN };

// clang-format off
void print_usage()
{
    std::cout << "UEFIExtract " PROGRAM_VERSION << std::endl
        << "Usage: UEFIExtract {-h | --help | -v | --version} - show help and/or version information." << std::endl
        << "       UEFIExtract imagefile        - generate report and GUID database, then dump only leaf tree items into .dump folder." << std::endl
        << "       UEFIExtract imagefile all    - generate report and GUID database, then dump all tree items into .dump folder." << std::endl
        << "       UEFIExtract imagefile unpack - generate report, then dump all tree items into a single .dump folder (legacy UEFIDump compatibility mode)." << std::endl
        << "       UEFIExtract imagefile dump   - only generate dump, no report or GUID database needed." << std::endl
        << "       UEFIExtract imagefile report - only generate report, no dump or GUID database needed." << std::endl
        << "       UEFIExtract imagefile guids  - only generate GUID database, no dump or report needed." << std::endl
        << "         --brute-force after imagefile also searches the data no parser explained," << std::endl
        << "         in every mode, and the report lists the items it found." << std::endl
        << "         Dumping the tree also saves its Boot Guard public keys into the .dump folder as PEM files,"
        << std::endl
        << "         except with unpack." << std::endl
        << "       UEFIExtract imagefile ITEM_1 ... [ -o FILE_1 ... ] [ -m MODE_1 ... ] [ -t TYPE_1 ... ]"
        << std::endl
        << "                             [ -p PATTERN_1 ... ]" << std::endl
        << "         Dump only the given items, without report or GUID database. A GUID selects the FFS files"
        << std::endl
        << "         and volumes with it, any other text the items with that name or text, such as ME partitions."
        << std::endl
        << "         Every item selected is dumped with everything inside it. Without -o, one item goes into"
        << std::endl
        << "         the .dump folder, and each of several into a numbered folder of its own there." << std::endl
        << "         Type is section type or FF to ignore. Mode is one of: all, body, unc_data, header, info, file." << std::endl
        << "         Modes body, unc_data and header skip items with children, except sections of the given type,"
        << std::endl
        << "         and in unc_data mode items with uncompressed data. Mode file writes the file that the item is"
        << std::endl
        << "         or lies in, and for the GUID of a volume each file of the volume under its name." << std::endl
        << "         With a pattern an item is dumped only when it holds it in its header or body, or in anything"
        << std::endl
        << "         inside it, decompressed data included." << std::endl
        << "         One -m, -t or -p value counts for all items, more of them for one item each, as -o does."
        << std::endl
        << "         Return value is 0 if every item was dumped, else the error code of the last one that failed."
        << std::endl
        << "       UEFIExtract imagefile find {header | body | all} PATTERN [ --count | --sections ] [ --dump ]"
        << std::endl
        << "         List the GUIDs of the files that hold the pattern, also in decompressed data, nothing else."
        << std::endl
        << "         header searches the headers of volumes, files and sections, body all other data, all both."
        << std::endl
        << "         Behind the file GUID comes that of the freeform section with the pattern, if it is in one."
        << std::endl
        << "         A line of zeros stands for all items that are in no file." << std::endl
        << "         --count prints only the number of lines. --sections puts the type of the innermost section"
        << std::endl
        << "         with the pattern behind each file GUID, as -t takes it, or FF if there is none." << std::endl
        << "         --dump also dumps what the lines name, with everything inside it, into the .dump folder: the"
        << std::endl
        << "         section, or the file if a line names no section, or the items in no file." << std::endl
        << "         Return value is 0 if anything was found. An item named \"find\" is dumped with -i find."
        << std::endl
        << "       UEFIExtract imagefile find file PATTERNSFILE" << std::endl
        << "         Do the search of each line of a file, such as: body list text:Setup. The second word is list,"
        << std::endl
        << "         count or sections, and lines that begin with # are skipped." << std::endl
        << "       A pattern is hex digits, with . for any digit, or text:words for a text in ASCII or UTF-16,"
        << std::endl
        << "       in small or capital letters." << std::endl
        << "       UEFIExtract imagefile utef [ --data FILE ] [ --info ]" << std::endl
        << "         Print the tree and messages for other programs, one JSON object per line, in" << std::endl
        << "         the UEFITool Exchange Format. --data writes the image and all unpacked data" << std::endl
        << "         to a file, and the tree says where in it each item is. --info adds the" << std::endl
        << "         information about each item." << std::endl;
}
// clang-format on

// Says on stderr why the tool stops and returns the error code, so a failure is never only an exit code to
// look up
static int fail(const USTATUS status, const UString & message)
{
    std::cerr << "UEFIExtract: " << message.toLocal8Bit() << std::endl;
    return (int)status;
}

// The same for a program that reads the standard output too. What it reads names no folders, so that the same
// image always gives the same text
static int failUtef(const USTATUS status, const UString & problem, const UByteArray* image)
{
    UtefCommand::printProblem(status, problem, image);
    return fail(status, problem);
}

// Dumps the tree, then the Boot Guard public keys into the same folder
static int dumpTree(FfsDumper & dumper, const FfsParser & parser, const UModelIndex & root, const UString & path,
                    const FfsDumper::DumpMode mode)
{
    if (dumper.dump(root, path, mode) != U_SUCCESS)
        return 1;
    return dumper.dumpPublicKeys(parser.getPublicKeys(), path) != U_SUCCESS;
}

// Where an item goes without -o: into the .dump folder, or as one of several into a folder of its own there
static UString dumpFolder(const UString & path, const std::vector<UString> & items, const size_t number)
{
    const UString folder = path + UString(".dump");
    if (items.size() == 1)
        return folder;
    UString name = usprintf("%u %s", (UINT32)number + 1, items[number].toLocal8Bit());
    fixFileName(name, false);
    return folder + UString("/") + name;
}

// Whether an option has no value, one for all items, or one for each of them
template <typename T> static bool fitsItems(const std::vector<T> & values, const size_t itemCount)
{
    return values.size() <= 1 || values.size() == itemCount;
}

// The value of an option for an item, from the values that fitsItems allows
template <typename T> static T valueFor(const std::vector<T> & values, const size_t item, const T fallback)
{
    if (values.empty())
        return fallback;
    return values.size() == 1 ? values[0] : values[item];
}

// A section type is one or two hex digits, with or without 0x in front of them
static bool readSectionType(const char* const text, UINT8 & sectionType)
{
    const bool hasPrefix = !std::strncmp(text, "0x", 2) || !std::strncmp(text, "0X", 2);
    const char* const digits = hasPrefix ? text + 2 : text;
    const size_t count = std::strlen(digits);
    if (count < 1 || count > 2 || std::strspn(digits, "0123456789ABCDEFabcdef") != count)
        return false;
    sectionType = (UINT8)std::strtoul(digits, NULL, 16);
    return true;
}

static int run(int argc, const char* const* argv)
{
    initGuidDatabase("guids.csv");
    initKeyDatabase("leakedkeys.pem");

    if (argc <= 1) {
        print_usage();
        return 1;
    }

    // The option can come anywhere after the image path, and is taken out before the other arguments are read
    bool bruteForce = false;
    std::vector<const char*> args;
    for (int i = 0; i < argc; i++) {
        if (i >= 2 && !std::strcmp(argv[i], "--brute-force"))
            bruteForce = true;
        else
            args.push_back(argv[i]);
    }
    argc = (int)args.size();
    argv = args.data();

    // Help and version
    if (argc == 2) {
        UString arg = UString(argv[1]);
        if (arg == UString("-h") || arg == UString("--help")) {
            print_usage();
            return 0;
        }
        else if (arg == UString("-v") || arg == UString("--version")) {
            std::cout << PROGRAM_VERSION << std::endl;
            return 0;
        }
    }

    USTATUS result;

    // These commands have arguments of their own
    const int searchArguments = 3;
    const bool isSearch = argc >= searchArguments && !std::strcmp(argv[searchArguments - 1], "find");
    const bool isUtef = argc >= searchArguments && !std::strcmp(argv[searchArguments - 1], "utef");
    FindCommand search;
    UtefCommand utef;
    if (isUtef) {
        UString problem;
        result = utef.readArguments(std::vector<UString>(argv + searchArguments, argv + argc), problem);
        if (result)
            return failUtef(result, problem, NULL);
    }
    if (isSearch) {
        UString problem;
        result = search.readArguments(std::vector<UString>(argv + searchArguments, argv + argc), problem);
        if (result)
            return fail(result, problem);
    }

    // Check that input file exists
    UByteArray buffer;
    UString path = getAbsPath(argv[1]);
    if (false == readFileIntoBuffer(path, buffer)) {
        if (isUtef)
            return failUtef(U_FILE_OPEN, UString("cannot read the image"), NULL);
        return fail(U_FILE_OPEN, usprintf("cannot read \"%s\"", path.toLocal8Bit()));
    }

    if (buffer.isEmpty()) {
        if (isUtef)
            return failUtef(U_INVALID_IMAGE, UString("the image is empty"), NULL);
        return fail(U_INVALID_PARAMETER, usprintf("\"%s\" is empty", path.toLocal8Bit()));
    }

    // Hack to support legacy UEFIDump mode
    if (argc == 3 && !std::strcmp(argv[2], "unpack")) {
        UEFIDumper uefidumper;
        uefidumper.setBruteForce(bruteForce);
        UString problem;
        result = uefidumper.dump(buffer, UString(argv[1]), problem);
        return result ? fail(result, problem) : 0;
    }

    // Create model and ffsParser
    TreeModel model;
    FfsParser ffsParser(&model);
    ffsParser.setBruteForce(bruteForce);
    // Parse input buffer
    result = ffsParser.parse(buffer);
    if (result) {
        const UString reason = errorCodeToUString(result);
        if (isUtef)
            return failUtef(result, UString("cannot parse the image: ") + reason, &buffer);
        return fail(result, usprintf("cannot parse \"%s\": %s", path.toLocal8Bit(), reason.toLocal8Bit()));
    }

    if (isSearch) {
        UString problem;
        result = search.run(&model, path, problem);
        return result ? fail(result, problem) : 0;
    }

    if (isUtef) {
        const std::vector<Message> messages = ffsParser.getMessages();
        const ParsedImage image = { buffer, model, messages };
        UString problem;
        result = utef.run(image, path, problem);
        return result ? failUtef(result, problem, &buffer) : 0;
    }

    ffsParser.outputInfo();

    // Create ffsDumper
    FfsDumper ffsDumper(&model);

    // Dump only leaf elements, no report or GUID database
    if (argc == 3 && !std::strcmp(argv[2], "dump")) {
        return dumpTree(ffsDumper, ffsParser, model.index(0, 0), path + UString(".dump"), FfsDumper::DUMP_CURRENT);
    }
    // Dump named GUIDs found in the image, no dump or report
    else if (argc == 3 && !std::strcmp(argv[2], "guids")) {
        GuidDatabase db = guidDatabaseFromTreeRecursive(&model, model.index(0, 0));
        if (!db.empty()) {
            result = guidDatabaseExportToFile(path + UString(".guids.csv"), db);
            if (result)
                return fail(result, usprintf("cannot write \"%s.guids.csv\"", path.toLocal8Bit()));
        }
        return 0;
    }
    // Generate report, no dump or GUID database
    else if (argc == 3 && !std::strcmp(argv[2], "report")) {
        FfsReport ffsReport(&model);
        std::vector<UString> report = ffsReport.generate(ffsParser.getBruteForceFinds());
        if (report.size()) {
            if (writeReport(path, report))
                return fail(U_FILE_WRITE, usprintf("cannot write \"%s.report.txt\"", path.toLocal8Bit()));
            return 0;
        }
        return 1;
    }
    // Either default or all mode
    else if (argc == 2 || (argc == 3 && !std::strcmp(argv[2], "all"))) {
        // Generate report
        FfsReport ffsReport(&model);
        std::vector<UString> report = ffsReport.generate(ffsParser.getBruteForceFinds());
        if (report.size() && writeReport(path, report))
            return fail(U_FILE_WRITE, usprintf("cannot write \"%s.report.txt\"", path.toLocal8Bit()));

        // Create GUID database
        GuidDatabase db = guidDatabaseFromTreeRecursive(&model, model.index(0, 0));
        if (!db.empty() && guidDatabaseExportToFile(path + UString(".guids.csv"), db))
            return fail(U_FILE_WRITE, usprintf("cannot write \"%s.guids.csv\"", path.toLocal8Bit()));

        // Dump only leaf elements, with report and GUID database, default
        if (argc == 2) {
            return dumpTree(ffsDumper, ffsParser, model.index(0, 0), path + UString(".dump"),
                            FfsDumper::DUMP_CURRENT);
        }
        else if (argc == 3 && !std::strcmp(argv[2], "all")) { // Dump every element with report and GUID database
            return dumpTree(ffsDumper, ffsParser, model.index(0, 0), path + UString(".dump"), FfsDumper::DUMP_ALL);
        }
    }
    // Dump specific files, without report or GUID database
    else {
        std::vector<UString> inputs, outputs;
        std::vector<FfsDumper::DumpMode> modes;
        std::vector<UINT8> sectionTypes;
        std::vector<UString> patternTexts;
        std::vector<SearchPattern> patterns;
        ReadType readType = READ_INPUT;
        for (int i = 2; i < argc; i++) {
            const char* arg = argv[i];
            if (!std::strcmp(arg, "-i")) {
                readType = READ_INPUT;
                continue;
            }
            else if (!std::strcmp(arg, "-o")) {
                readType = READ_OUTPUT;
                continue;
            }
            else if (!std::strcmp(arg, "-m")) {
                readType = READ_MODE;
                continue;
            }
            else if (!std::strcmp(arg, "-t")) {
                readType = READ_SECTION;
                continue;
            }
            else if (!std::strcmp(arg, "-p")) {
                readType = READ_PATTERN;
                continue;
            }

            if (readType == READ_INPUT) {
                inputs.push_back(arg);
            }
            else if (readType == READ_OUTPUT) {
                outputs.push_back(getAbsPath(arg));
            }
            else if (readType == READ_MODE) {
                if (!std::strcmp(arg, "all"))
                    modes.push_back(FfsDumper::DUMP_ALL);
                else if (!std::strcmp(arg, "body"))
                    modes.push_back(FfsDumper::DUMP_BODY);
                else if (!std::strcmp(arg, "unc_data"))
                    modes.push_back(FfsDumper::DUMP_UNC_DATA);
                else if (!std::strcmp(arg, "header"))
                    modes.push_back(FfsDumper::DUMP_HEADER);
                else if (!std::strcmp(arg, "info"))
                    modes.push_back(FfsDumper::DUMP_INFO);
                else if (!std::strcmp(arg, "file"))
                    modes.push_back(FfsDumper::DUMP_FILE);
                else
                    return fail(U_INVALID_PARAMETER, usprintf("unknown mode \"%s\"", arg));
            }
            else if (readType == READ_SECTION) {
                UINT8 sectionType = 0;
                if (!readSectionType(arg, sectionType))
                    return fail(U_INVALID_PARAMETER, usprintf("invalid section type \"%s\"", arg));
                sectionTypes.push_back(sectionType);
            }
            else if (readType == READ_PATTERN) {
                SearchPattern pattern;
                if (!pattern.read(arg))
                    return fail(U_INVALID_PARAMETER, usprintf("invalid pattern \"%s\"", arg));
                patternTexts.push_back(arg);
                patterns.push_back(pattern);
            }
        }
        if (inputs.empty() || (!outputs.empty() && inputs.size() != outputs.size()))
            return fail(U_INVALID_PARAMETER, UString("give an item for every -o value"));
        if (!fitsItems(modes, inputs.size())
            || !fitsItems(sectionTypes, inputs.size())
            || !fitsItems(patterns, inputs.size()))
            return fail(U_INVALID_PARAMETER, UString("give one -m, -t and -p value, or one for every item"));

        const UString sharedFolder = path + UString(".dump");
        const bool isShared = outputs.empty() && inputs.size() > 1;
        if (isShared) {
            if (isExistOnFs(sharedFolder))
                return fail(U_DIR_ALREADY_EXIST, usprintf("\"%s\" already exists", sharedFolder.toLocal8Bit()));
            if (!makeDirectory(sharedFolder))
                return fail(U_DIR_CREATE, usprintf("cannot create \"%s\"", sharedFolder.toLocal8Bit()));
        }

        USTATUS lastError = U_SUCCESS;
        for (size_t i = 0; i < inputs.size(); i++) {
            const UString outPath = outputs.empty() ? dumpFolder(path, inputs, i) : outputs[i];
            const FfsDumper::DumpMode mode = valueFor(modes, i, FfsDumper::DUMP_ALL);
            const UINT8 type = valueFor(sectionTypes, i, FfsDumper::IgnoreSectionType);
            result = ffsDumper.dump(model.index(0, 0), outPath, mode, type, inputs[i],
                                    valueFor(patterns, i, SearchPattern()));
            if (result) {
                UString item = inputs[i];
                if (!patterns.empty())
                    item += UString(" with pattern ") + valueFor(patternTexts, i, UString());
                fail(result,
                     usprintf("item %s: %s", item.toLocal8Bit(), errorCodeToUString(result).toLocal8Bit()));
                lastError = result;
            }
        }
        // Stays when anything was dumped into it
        if (isShared)
            (void)removeDirectory(sharedFolder);

        return (int)lastError;
    }

    // If parameters are different, show version and usage information
    print_usage();
    return 1;
}

int main(int argc, char* argv[])
{
    const ConsoleStreams streams;
    const std::vector<std::string> words = systemArguments(argc, argv);
    std::vector<const char*> arguments(1, "UEFIExtract");
    for (size_t i = 0; i < words.size(); i++)
        arguments.push_back(words[i].c_str());
    return run((int)arguments.size(), arguments.data());
}
