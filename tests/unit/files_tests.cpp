/* files_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 Tests of the files that the programs read and write.
 */

#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

#if !defined(_WIN32)
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "../../common/files.h"
#include "../../common/filesystem.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "test_folder.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("files");

static const char FOLDER[] = "files_tests";

TEST_CASE("A file is read as it was written, an empty one too")
{
    TestFolder folder(FOLDER);
    const std::string all("\x00\r\n\x1A\xFF text", 10);
    CHECK(contentOf(folder.file("a.bin", all)) == all);
    CHECK(contentOf(folder.file("empty.bin", "")).empty());
    const std::string large(0x50001, 'x');
    CHECK(contentOf(folder.file("large.bin", large)) == large);
}

TEST_CASE("A name with other letters than English ones works")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("f\xC3\xBCr \xD0\x91.bin", "abc");
    CHECK(isThere(name));
    CHECK(contentOf(name) == "abc");
}

TEST_CASE("A file that several lines name is read once, so all of them get the same bytes")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("new.bin", "first");
    FilesByName files;
    UByteArray first;
    REQUIRE(files.read(name, first));
    REQUIRE(folder.file("new.bin", "second") == name);
    UByteArray again;
    REQUIRE(files.read(name, again));
    CHECK((again == toBytes("first")));
    const UByteArray & sharedFirst = first;
    const UByteArray & sharedAgain = again;
    CHECK(static_cast<const void*>(sharedFirst.constData()) == static_cast<const void*>(sharedAgain.constData()));
    UByteArray other;
    CHECK_FALSE(files.read(name + ".other", other));
}

TEST_CASE("What isn't there or is a folder can't be read")
{
    TestFolder folder(FOLDER);
    const std::string missing = folder.file("missing.bin");
    CHECK_FALSE(isThere(missing));
    CHECK_FALSE(isNoFile(missing));
    CHECK(contentOf(missing) == "can't be read");
    CHECK(isThere(FOLDER));
    CHECK(isNoFile(FOLDER));
    CHECK(contentOf(FOLDER) == "can't be read");
    CHECK_FALSE(isNoFile(folder.file("a.bin", "abc")));
    CHECK(takesNewFiles(FOLDER));
    CHECK(takesNewFiles("."));
    CHECK_FALSE(takesNewFiles(missing));
}

TEST_CASE("A file replaces an older one with its name")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("a.bin", "a longer text");
    REQUIRE(writeFile(name, toBytes("new")));
    CHECK(contentOf(name) == "new");
}

TEST_CASE("Nothing is left of a file that can't be written")
{
    TestFolder folder(FOLDER);
    CHECK_FALSE(writeFile(std::string(FOLDER) + "/missing/a.bin", toBytes("abc")));
    CHECK_FALSE(writeFile(FOLDER, toBytes("abc")));
    CHECK(isNoFile(FOLDER));
    CHECK_FALSE(isThere(std::string(FOLDER) + ".tmp"));
}

TEST_CASE("A file that has the other name already stays as it was")
{
    TestFolder folder(FOLDER);
    const std::string first = folder.file("a.bin.tmp", "first");
    const std::string second = folder.file("a.bin.tmp1", "second");
    const std::string name = folder.file("a.bin", "abc");
    CHECK(contentOf(name) == "abc");
    CHECK(contentOf(first) == "first");
    CHECK(contentOf(second) == "second");
}

TEST_CASE("Files that belong together are written both or not at all")
{
    TestFolder folder(FOLDER);
    const NewFile first = { folder.file("a.bin", "old"), toBytes("new"), false };
    const NewFile second = { folder.file("b.bin"), toBytes("more"), false };
    const NewFile wrong = { FOLDER, toBytes("abc"), false };
    std::vector<NewFile> files;
    CHECK(writeFiles(files));
    files.push_back(first);
    files.push_back(wrong);
    CHECK_FALSE(writeFiles(files));
    CHECK(contentOf(first.name) == "old");
    files[1] = second;
    CHECK(writeFiles(files));
    CHECK(contentOf(first.name) == "new");
    CHECK(contentOf(second.name) == "more");
}

TEST_CASE("A new file under a name that the program made up never replaces another one")
{
    TestFolder folder(FOLDER);
    const std::string taken = folder.file("a.1.bin", "from somebody else");
    const NewFile list = { folder.file("a", "old list"), toBytes("new list"), false };
    const NewFile onTaken = { taken, toBytes("data"), true };
    const NewFile onFree = { folder.file("a.2.bin"), toBytes("data"), true };
    CHECK_FALSE(writeFiles({ onTaken, list }));
    CHECK_FALSE(writeFiles({ onFree, onTaken, list }));
    CHECK(contentOf(taken) == "from somebody else");
    CHECK(contentOf(list.name) == "old list");
    CHECK_FALSE(isThere(onFree.name));
    CHECK(writeFiles({ onFree, list }));
    CHECK(contentOf(onFree.name) == "data");
    CHECK(contentOf(list.name) == "new list");
    // One that can't get its own bytes leaves no empty file either
    const FileRename withoutFile = { folder.file("missing.bin"), folder.file("a.3.bin"), true };
    CHECK_FALSE(renameFiles(std::vector<FileRename>(1, withoutFile)));
    CHECK_FALSE(isThere(withoutFile.to));
}

TEST_CASE("A file below a folder is read only if nothing on the way is a link")
{
    TestFolder folder(FOLDER);
    folder.file("a.bin", "abc");
    folder.file("empty.bin", "");
    UByteArray bytes;
    std::string problem;
    CHECK(readFileBelow(FOLDER, "a.bin", bytes, problem));
    CHECK(textOf(bytes) == "abc");
    CHECK(readFileBelow(std::string(FOLDER) + "/", "a.bin", bytes, problem));
    CHECK(readFileBelow(".", std::string(FOLDER) + "/a.bin", bytes, problem));
    CHECK(textOf(bytes) == "abc");
    CHECK(readFileBelow(FOLDER, "empty.bin", bytes, problem));
    CHECK(bytes.isEmpty());
    CHECK(problem == "");
    for (const char* const wrong : { "missing.bin", "missing/a.bin", "a.bin/b" }) {
        CAPTURE(wrong);
        CHECK_FALSE(readFileBelow(FOLDER, wrong, bytes, problem));
        CHECK(problem == " can't be read");
    }
    CHECK_FALSE(readFileBelow(".", FOLDER, bytes, problem)); // A folder has no bytes
    CHECK(problem == " can't be read");
    CHECK_FALSE(readFileBelow(std::string(FOLDER) + "/missing", "a.bin", bytes, problem));
}

// WebAssembly has no pipes
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)

TEST_CASE("A link in the name of a file below a folder is refused, and one in front of the folder isn't")
{
    TestFolder folder(FOLDER);
    const std::string file = folder.file("a.bin", "abc");
    const std::string toFile = folder.file("link.bin");
    const std::string toFolder = folder.file("folder");
    const std::string pipe = folder.file("pipe");
    REQUIRE(symlink("a.bin", toFile.c_str()) == 0);
    REQUIRE(symlink(".", toFolder.c_str()) == 0);
    REQUIRE(mkfifo(pipe.c_str(), S_IRUSR | S_IWUSR) == 0);
    UByteArray bytes;
    std::string problem;
    for (const char* const wrong : { "link.bin", "folder/a.bin" }) {
        CAPTURE(wrong);
        CHECK_FALSE(readFileBelow(FOLDER, wrong, bytes, problem));
        CHECK(problem == " is behind a link, which could lead out of the folder of the list");
    }
    CHECK(readFileBelow(toFolder, "a.bin", bytes, problem));
    // It would wait for somebody who writes to the pipe
    CHECK_FALSE(readFileBelow(FOLDER, "pipe", bytes, problem));
    CHECK(problem == " can't be read");
    for (const std::string & name : { toFile, toFolder, pipe })
        CHECK(removeFile(name));
}

#endif

TEST_CASE("If the last file can't get its name, those in front of it give theirs back")
{
    TestFolder folder(FOLDER);
    const FileRename replacing = { folder.file("a.new", "new"), folder.file("a.bin", "old"), false };
    const FileRename adding = { folder.file("b.new", "more"), folder.file("b.bin"), false };
    const FileRename onFolder = { folder.file("c.new", "last"), FOLDER, false };
    const FileRename withoutFile = { folder.file("missing.bin"), folder.file("d.bin", "older"), false };
    const FileRename wrong[] = { onFolder, withoutFile };
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        CAPTURE(wrong[i].from);
        std::vector<FileRename> renames;
        renames.push_back(replacing);
        renames.push_back(adding);
        renames.push_back(wrong[i]);
        CHECK_FALSE(renameFiles(renames));
        CHECK(contentOf(replacing.to) == "old");
        CHECK(contentOf(replacing.from) == "new");
        CHECK_FALSE(isThere(adding.to));
        CHECK(contentOf(adding.from) == "more");
    }
    CHECK(contentOf(onFolder.from) == "last");
    CHECK(contentOf(withoutFile.to) == "older");
}

TEST_CASE("A file in the middle that can't get its name leaves the older one there")
{
    TestFolder folder(FOLDER);
    const FileRename withoutFile = { folder.file("missing.bin"), folder.file("a.bin", "old"), false };
    const FileRename onFolder = { folder.file("b.new", "new"), FOLDER, false };
    const FileRename last = { folder.file("c.new", "last"), folder.file("c.bin", "older"), false };
    const FileRename wrong[] = { withoutFile, onFolder };
    for (size_t i = 0; i < sizeof(wrong) / sizeof(wrong[0]); i++) {
        CAPTURE(wrong[i].from);
        std::vector<FileRename> renames;
        renames.push_back(wrong[i]);
        renames.push_back(last);
        CHECK_FALSE(renameFiles(renames));
        CHECK(contentOf(last.to) == "older");
        CHECK(contentOf(last.from) == "last");
    }
    CHECK(contentOf(withoutFile.to) == "old");
    CHECK(isNoFile(FOLDER));
}

TEST_CASE("Two names of one file are the same file, and two files with the same bytes aren't")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("a.bin", "abc");
    const std::string other = folder.file("b.bin", "abc");
    CHECK(isSameFile(name, name));
    CHECK(isSameFile(name, std::string("./") + FOLDER + "/../" + FOLDER + "/a.bin"));
    CHECK_FALSE(isSameFile(name, other));
    CHECK_FALSE(isSameFile(name, folder.file("missing.bin")));
    CHECK_FALSE(isSameFile(folder.file("missing.bin"), folder.file("missing.bin")));
}

#if !defined(_WIN32)
TEST_CASE("Writing to a link writes the file it leads to")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("a.bin", "abc");
    const std::string soft = folder.file("soft.bin");
    const std::string hard = folder.file("hard.bin");
    REQUIRE(symlink("a.bin", soft.c_str()) == 0);
    REQUIRE(link(name.c_str(), hard.c_str()) == 0);
    CHECK(isSameFile(name, soft));
    CHECK(isSameFile(name, hard));
    REQUIRE(writeFile(soft, toBytes("new")));
    CHECK(contentOf(name) == "new");
    char target[0x10];
    CHECK(readlink(soft.c_str(), target, sizeof(target)) == 5);
    // Another name of the same file keeps the old bytes, as the new ones are in a file of their own
    CHECK(contentOf(hard) == "abc");

    // A link that leads nowhere is replaced
    const std::string broken = folder.file("broken.bin");
    REQUIRE(symlink("missing.bin", broken.c_str()) == 0);
    REQUIRE(writeFile(broken, toBytes("new")));
    CHECK(contentOf(broken) == "new");
    CHECK_FALSE(isThere(folder.file("missing.bin")));
}

TEST_CASE("A file that replaces another one gets its rights")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("a.bin", "abc");
    const mode_t modes[] = { 0600, 0755, 0644 };
    for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
        CAPTURE(i);
        REQUIRE(chmod(name.c_str(), modes[i]) == 0);
        REQUIRE(writeFile(name, toBytes("new")));
        struct stat info;
        REQUIRE(stat(name.c_str(), &info) == 0);
        CHECK((info.st_mode & 0777) == modes[i]);
    }
}

#endif

TEST_CASE("A file that is protected isn't replaced")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("a.bin", "abc");
    CHECK_FALSE(isProtected(name));
    CHECK_FALSE(isProtected(folder.file("missing.bin")));
    setProtected(name, true);
    if (!isRoot()) {
        CHECK(isProtected(name));
        CHECK_FALSE(writeFile(name, toBytes("new")));
        CHECK(contentOf(name) == "abc");
    }
    setProtected(name, false);
    CHECK(writeFile(name, toBytes("new")));
}

TEST_CASE("A name alone has no folders")
{
    CHECK(nameAlone("a.ffs") == "a.ffs");
    CHECK(nameAlone("../files/a b.ffs") == "a b.ffs");
    CHECK(nameAlone("/a.ffs") == "a.ffs");
#if defined(_WIN32)
    CHECK(nameAlone("C:\\files\\a.ffs") == "a.ffs");
    CHECK(nameAlone("C:a.ffs") == "a.ffs");
#endif
}

TEST_CASE("The folder of a name can be asked about")
{
    CHECK(folderOf("a.ffs") == ".");
    CHECK(folderOf("files/a.ffs") == "files/");
    CHECK(folderOf("/a.ffs") == "/");
#if defined(_WIN32)
    CHECK(folderOf("C:a.ffs") == "C:.");
    CHECK(folderOf("C:\\a.ffs") == "C:\\");
    CHECK(folderOf("files\\a.ffs") == "files\\");
#endif
}

#if defined(_WIN32)

// The system takes names that begin like this as they are, so that they can be longer than others
TEST_CASE("A name that the system takes as it is works")
{
    TestFolder folder(FOLDER);
    const char* const here = _getcwd(NULL, 0);
    REQUIRE(here);
    const std::string path = std::string("\\\\?\\") + here + "\\" + FOLDER + "\\";
    folder.file("a.bin");
    folder.file("b.bin");
    CHECK(isThere(folderOf(path + "a.bin")));
    CHECK(takesNewFiles(folderOf(path + "a.bin")));
    CHECK(writeFile(path + "a.bin", toBytes("abc")));
    CHECK(contentOf(folder.path + "/a.bin") == "abc");

    const std::string list = std::string("\\\\?\\") + here + "\\list.txt";
    const std::string beside = besideFile(list, std::string(FOLDER) + "/a.bin");
    CHECK(contentOf(beside) == "abc");
    CHECK(isSameFile(beside, folder.path + "/a.bin"));
    CHECK(writeFile(besideFile(list, std::string(FOLDER) + "/b.bin"), toBytes("def")));
}

TEST_CASE("A file that can't be written leaves nothing behind")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("a.bin", "old");
    std::vector<FILE*> streams;
    for (FILE* stream = fopen("NUL", "rb"); stream; stream = fopen("NUL", "rb"))
        streams.push_back(stream);
    const bool isWritten = writeFile(name, toBytes("new"));
    for (size_t i = 0; i < streams.size(); i++)
        fclose(streams[i]);
    CHECK_FALSE(isWritten);
    CHECK_FALSE(isThere(name + ".tmp"));
    CHECK(contentOf(name) == "old");
}

#endif

// Windows takes no more than 260 letters, unless a name begins in a way that says that it is longer
TEST_CASE("Names of many letters work")
{
    TestFolder folder(FOLDER);
    std::vector<UString> folders;
    std::string path = folder.path;
    for (int i = 0; i < 4; i++) {
        path += "/" + std::string(100, 'a');
        folders.push_back(UString(path.c_str()));
        CHECK(makeDirectory(folders.back()));
        CHECK(isExistOnFs(folders.back()));
    }
    const std::string name = path + "/a.bin";
    CHECK(takesNewFiles(path));
    CHECK(writeFile(name, toBytes("abc")));
    CHECK(contentOf(name) == "abc");
    CHECK(isSameFile(name, name));

    const UString full = getAbsPath(UString(name.c_str()));
    CHECK(full.length() > (int)name.size());
    CHECK(writeBufferIntoFile(full, toBytes("def"), false) == U_SUCCESS);
    UByteArray bytes;
    CHECK(readFileIntoBuffer(full, bytes));
    CHECK(bytes == toBytes("def"));
    CHECK_FALSE(readFileIntoBuffer(folders.back(), bytes));
    CHECK(writeBufferIntoFile(folders.back(), bytes, false) == U_FILE_OPEN);

    CHECK(removeFile(name));
    for (size_t i = folders.size(); i > 0; i--)
        CHECK(removeDirectory(folders[i - 1]));
}

// WebAssembly can't limit the size of files
#if !defined(_WIN32) && !defined(__EMSCRIPTEN__)

// Lets no file grow above a size while it lives, as on a full disk
struct FileSizeLimit {
    explicit FileSizeLimit(const rlim_t size)
    {
        signal(SIGXFSZ, SIG_IGN);
        getrlimit(RLIMIT_FSIZE, &old);
        struct rlimit limit = old;
        limit.rlim_cur = size;
        REQUIRE(setrlimit(RLIMIT_FSIZE, &limit) == 0);
    }
    ~FileSizeLimit()
    {
        setrlimit(RLIMIT_FSIZE, &old);
        signal(SIGXFSZ, SIG_DFL);
    }
    struct rlimit old;
};

TEST_CASE("An output that doesn't fit on the disk leaves an older one as it was, and no part of a new one")
{
    const rlim_t limitedSize = 0x100000;
    TestFolder folder(FOLDER);
    const std::string old = folder.file("old.txt", "old");
    const std::string fresh = folder.file("new.txt");
    const UByteArray bytes((int)limitedSize * 2, 'a');
    {
        const FileSizeLimit limit(limitedSize);
        CHECK(writeBufferIntoFile(UString(old.c_str()), bytes, true) == U_FILE_WRITE);
        CHECK(writeBufferIntoFile(UString(fresh.c_str()), bytes, true) == U_FILE_WRITE);
    }
    CHECK(contentOf(old) == "old");
    CHECK_FALSE(isThere(old + ".tmp"));
    CHECK_FALSE(isThere(fresh));
    CHECK(writeBufferIntoFile(UString(old.c_str()), bytes, true) == U_SUCCESS);
    CHECK(contentOf(old).size() == (size_t)bytes.size());
}

#endif

#if !defined(_WIN32)

TEST_CASE("An output can go to a device")
{
    CHECK(writeBufferIntoFile(UString("/dev/null"), toBytes("abc"), false) == U_SUCCESS);
    CHECK(isThere("/dev/null"));
}

#endif

TEST_CASE("An output that replaces an older one has the line ends of the system")
{
    TestFolder folder(FOLDER);
    const std::string name = folder.file("a.txt", "a longer old one\n");
#if defined(_WIN32)
    const std::string lines = "a\r\nb\r\n";
#else
    const std::string lines = "a\nb\n";
#endif
    CHECK(writeBufferIntoFile(UString(name.c_str()), toBytes("a\nb\n"), true) == U_SUCCESS);
    CHECK(contentOf(name) == lines);
    CHECK(writeBufferIntoFile(UString(name.c_str()), toBytes("a\nb\n"), false) == U_SUCCESS);
    CHECK(contentOf(name) == "a\nb\n");
}

TEST_CASE("The names in a list are relative to its folder")
{
    CHECK(besideFile("list.txt", "a.ffs") == "a.ffs");
    CHECK(besideFile("lists/list.txt", "a.ffs") == "lists/a.ffs");
    CHECK(besideFile("../lists/list.txt", "b/a.ffs") == "../lists/b/a.ffs");
    CHECK(besideFile("/list.txt", "a.ffs") == "/a.ffs");
    CHECK(besideFile("lists/list.txt", "/files/a.ffs") == "/files/a.ffs");
#if defined(_WIN32)
    CHECK(besideFile("lists\\list.txt", "a.ffs") == "lists\\a.ffs");
    CHECK(besideFile("C:list.txt", "a.ffs") == "C:a.ffs");
    CHECK(besideFile("lists/list.txt", "\\files\\a.ffs") == "\\files\\a.ffs");
    CHECK(besideFile("lists/list.txt", "D:\\a.ffs") == "D:\\a.ffs");
#else
    CHECK(besideFile("a\\list.txt", "C:a.ffs") == "C:a.ffs");
#endif
}

TEST_SUITE_END();

}
