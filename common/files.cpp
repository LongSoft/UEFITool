/* files.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "files.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
#if !defined(NOMINMAX)
#define NOMINMAX // Else the header makes macros of min and max
#endif
#include <windows.h>

#include <io.h>
#include <winioctl.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace {

// Names lead to one file if all of this is the same
struct FileIdentity {
    bool isFile; // Not a folder or a device
    uint64_t volume;
    uint64_t number;
};

} // namespace

#if defined(_WIN32)

static const char SEPARATORS[] = "/\\:";
// The system takes a name behind this as it is, without other separators and "." for a folder
static const wchar_t NAME_AS_IT_IS[] = L"\\\\?\\";
// The same for a folder that another computer shares, in place of the two separators in front
static const wchar_t SHARED_AS_IT_IS[] = L"\\\\?\\UNC\\";
static const wchar_t SHARED[] = L"\\\\";
// Names of folders can't be longer without that, as the system wants room for a short name of a file in them
static const size_t LONGEST_NAME = MAX_PATH - sizeof("12345678.123");

std::wstring toWide(const std::string & text)
{
    const int size = (int)text.size();
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, NULL, 0);
    std::wstring wide((size_t)length, L'\0');
    if (length > 0)
        MultiByteToWideChar(CP_UTF8, 0, text.data(), size, &wide[0], length);
    return wide;
}

std::string fromWide(const std::wstring & wide)
{
    const int size = (int)wide.size();
    const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, NULL, 0, NULL, NULL);
    std::string text((size_t)length, '\0');
    if (length > 0)
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), size, &text[0], length, NULL, NULL);
    return text;
}

std::wstring fullName(const std::wstring & name)
{
    const DWORD size = GetFullPathNameW(name.c_str(), 0, NULL, NULL);
    std::wstring full(size, L'\0');
    if (size == 0)
        return full;
    const DWORD length = GetFullPathNameW(name.c_str(), size, &full[0], NULL);
    // It needs more room if the working directory has changed in between
    if (length >= size)
        return std::wstring();
    full.resize(length);
    return full;
}

std::wstring toSystem(const std::string & name)
{
    std::wstring wide = toWide(name);
    if (wide.find(NAME_AS_IT_IS) == 0) {
        std::replace(wide.begin(), wide.end(), L'/', L'\\');
        return wide;
    }
    const std::wstring full = fullName(wide);
    if (full.size() <= LONGEST_NAME)
        return wide;
    if (full.find(SHARED) == 0)
        return SHARED_AS_IT_IS + full.substr(wcslen(SHARED));
    return NAME_AS_IT_IS + full;
}

// Opens a file or a folder that is there to ask about it, or fails if it doesn't give that access
static HANDLE openToAsk(const std::string & name, const DWORD access)
{
    const DWORD anyShare = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    // The flag is for folders, which can't be opened without it
    return CreateFileW(toSystem(name).c_str(), access, anyShare, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS,
                       NULL);
}

static bool identify(const std::string & name, FileIdentity & identity)
{
    const HANDLE handle = openToAsk(name, 0);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION info = { };
    const bool isOnDisk = GetFileType(handle) == FILE_TYPE_DISK && GetFileInformationByHandle(handle, &info);
    CloseHandle(handle);
    identity.isFile = isOnDisk && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
    identity.volume = info.dwVolumeSerialNumber;
    identity.number = ((uint64_t)info.nFileIndexHigh << 32) | info.nFileIndexLow;
    return true;
}

static FILE* fileOf(const HANDLE handle, const char* const mode)
{
    if (handle == INVALID_HANDLE_VALUE)
        return NULL;
    const int number = _open_osfhandle(reinterpret_cast<intptr_t>(handle), 0);
    if (number == -1) {
        CloseHandle(handle);
        return NULL;
    }
    FILE* const file = _fdopen(number, mode);
    if (!file)
        _close(number);
    return file;
}

static FILE* openToRead(const std::string & name)
{
    return fileOf(CreateFileW(toSystem(name).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL),
                  "rb");
}

// Whether a folder or a file is a link to another one. Other things look like links to the system too, such as
// the files of a cloud that aren't here yet
static bool isLink(const HANDLE handle)
{
    BY_HANDLE_FILE_INFORMATION info = { };
    if (!GetFileInformationByHandle(handle, &info))
        return true;
    if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
        return false;
    std::vector<UINT64> data(MAXIMUM_REPARSE_DATA_BUFFER_SIZE / sizeof(UINT64)); // Aligned for the tag
    DWORD size = 0;
    if (!DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, NULL, 0, &data[0], MAXIMUM_REPARSE_DATA_BUFFER_SIZE,
                         &size, NULL))
        return true;
    const DWORD tag = (DWORD)data[0];
    return IsReparseTagNameSurrogate(tag) != 0;
}

// Nothing on the way can be renamed or removed as long as it is open, so the name leads to what was looked at
static FILE* openBelow(const std::string & folder, const std::string & name, bool & leadsAway)
{
    const DWORD noRemoval = FILE_SHARE_READ | FILE_SHARE_WRITE;
    const DWORD asItIs = FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT;
    std::string front = folder;
    if (front[front.size() - 1] != '/' && front[front.size() - 1] != '\\')
        front += "/";
    std::vector<HANDLE> opened;
    bool isRight = true;
    for (size_t start = 0; isRight && start < name.size();) {
        const size_t end = std::min(name.find('/', start), name.size());
        const HANDLE handle = CreateFileW(toSystem(front + name.substr(0, end)).c_str(), GENERIC_READ, noRemoval,
                                          NULL, OPEN_EXISTING, asItIs, NULL);
        isRight = handle != INVALID_HANDLE_VALUE;
        if (isRight) {
            opened.push_back(handle);
            leadsAway = isLink(handle);
            isRight = !leadsAway;
        }
        start = end + 1;
    }
    FILE* file = NULL;
    if (isRight && !isNoFile(front + name))
        file = openToRead(front + name);
    for (const HANDLE handle : opened)
        CloseHandle(handle);
    return file;
}

// Fails if anything has the name already
static FILE* createNew(const std::string & name)
{
    const HANDLE handle =
        CreateFileW(toSystem(name).c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    FILE* const file = fileOf(handle, "wb");
    // It is there then, but nothing can be written to it
    if (!file && handle != INVALID_HANDLE_VALUE)
        removeFile(name);
    return file;
}

bool isProtected(const std::string & name)
{
    const DWORD attributes = GetFileAttributesW(toSystem(name).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0;
}

// Opening the folder asks for the right alone and makes nothing. Its attribute for "read only" means another thing
bool takesNewFiles(const std::string & folder)
{
    const HANDLE handle = openToAsk(folder, FILE_ADD_FILE);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    CloseHandle(handle);
    return true;
}

static bool renameFile(const std::string & from, const std::string & to)
{
    return MoveFileExW(toSystem(from).c_str(), toSystem(to).c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool removeFile(const std::string & name)
{
    return DeleteFileW(toSystem(name).c_str()) != 0;
}

static bool isAbsolute(const std::string & name)
{
    return name[0] == '/' || name[0] == '\\' || (name.size() > 1 && name[1] == ':');
}

// A new file gets the rights that its folder gives, and links are rare enough to be replaced
static void takeRights(FILE* const, const std::string &) { }

static std::string behindLink(const std::string & name)
{
    return name;
}

#else

static const char SEPARATORS[] = "/";

static bool identify(const std::string & name, FileIdentity & identity)
{
    struct stat info;
    if (stat(name.c_str(), &info) != 0)
        return false;
    identity.isFile = S_ISREG(info.st_mode);
    identity.volume = (uint64_t)info.st_dev;
    identity.number = (uint64_t)info.st_ino;
    return true;
}

static FILE* openToRead(const std::string & name)
{
    return fopen(name.c_str(), "rb");
}

// Goes from one folder to the next one by what is open, so nobody can put another one in its place meanwhile
static FILE* openBelow(const std::string & folder, const std::string & name, bool & leadsAway)
{
    int current = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    for (size_t start = 0; current != -1 && start < name.size();) {
        const size_t end = std::min(name.find('/', start), name.size());
        const std::string part = name.substr(start, end - start);
        // Opening a pipe would wait for somebody who writes to it
        int flags = O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
        if (end < name.size())
            flags |= O_DIRECTORY;
        const int next = openat(current, part.c_str(), flags);
        struct stat info;
        if (next == -1 && fstatat(current, part.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0)
            leadsAway = S_ISLNK(info.st_mode);
        close(current);
        current = next;
        start = end + 1;
    }
    if (current == -1)
        return NULL;
    struct stat info;
    FILE* file = NULL;
    if (fstat(current, &info) == 0 && S_ISREG(info.st_mode))
        file = fdopen(current, "rb");
    if (!file)
        close(current);
    return file;
}

// Fails if anything has the name already
static FILE* createNew(const std::string & name)
{
    const mode_t mode = S_IRUSR | S_IWUSR | S_IRGRP | S_IWGRP | S_IROTH | S_IWOTH;
    const int number = open(name.c_str(), O_WRONLY | O_CREAT | O_EXCL, mode);
    if (number == -1)
        return NULL;
    FILE* const file = fdopen(number, "wb");
    // It is there then, but nothing can be written to it
    if (!file) {
        close(number);
        removeFile(name);
    }
    return file;
}

bool isProtected(const std::string & name)
{
    return isThere(name) && access(name.c_str(), W_OK) != 0;
}

bool takesNewFiles(const std::string & folder)
{
    return access(folder.c_str(), W_OK | X_OK) == 0;
}

static bool renameFile(const std::string & from, const std::string & to)
{
    return rename(from.c_str(), to.c_str()) == 0;
}

bool removeFile(const std::string & name)
{
    return unlink(name.c_str()) == 0;
}

static bool isAbsolute(const std::string & name)
{
    return name[0] == '/';
}

// Gives a new file the rights of the one whose place it takes, before anything is written to it
static void takeRights(FILE* const file, const std::string & from)
{
    struct stat info;
    if (stat(from.c_str(), &info) == 0)
        (void)fchmod(fileno(file), info.st_mode & (S_IRWXU | S_IRWXG | S_IRWXO));
}

// The name of the file that a link leads to, or the name itself if it is no link or leads nowhere
static std::string behindLink(const std::string & name)
{
    struct stat info;
    if (lstat(name.c_str(), &info) != 0 || !S_ISLNK(info.st_mode))
        return name;
    char* const target = realpath(name.c_str(), NULL);
    if (!target)
        return name;
    const std::string result(target);
    free(target);
    return result;
}

#endif

// Reads a file to its end and closes it
static bool readAll(FILE* const file, UByteArray & bytes)
{
    std::string content;
    std::vector<char> part(0x10000);
    size_t size = fread(&part[0], 1, part.size(), file);
    while (size > 0 && content.size() + size <= INT_MAX) {
        content.append(&part[0], size);
        size = fread(&part[0], 1, part.size(), file);
    }
    // Something is left if the file is too large
    const bool isRead = size == 0 && ferror(file) == 0;
    fclose(file);
    if (isRead)
        bytes = UByteArray(content.data(), (int)content.size());
    return isRead;
}

bool readFile(const std::string & name, UByteArray & bytes)
{
    FILE* const file = openToRead(name);
    return file && readAll(file, bytes);
}

bool readFileBelow(const std::string & folder, const std::string & name, UByteArray & bytes, std::string & problem)
{
    bool leadsAway = false;
    FILE* const file = openBelow(folder, name, leadsAway);
    if (file && readAll(file, bytes))
        return true;
    problem = " can't be read";
    if (leadsAway)
        problem = " is behind a link, which could lead out of the folder of the list";
    return false;
}

bool FilesByName::read(const std::string & name, UByteArray & bytes)
{
    const std::map<std::string, UByteArray>::const_iterator found = known.find(name);
    if (found == known.end() && !readFile(name, bytes))
        return false;
    if (found == known.end())
        known[name] = bytes;
    else
        bytes = found->second;
    return true;
}

bool isThere(const std::string & name)
{
    FileIdentity identity = { };
    return identify(name, identity);
}

bool isNoFile(const std::string & name)
{
    FileIdentity identity = { };
    return identify(name, identity) && !identity.isFile;
}

bool isSameFile(const std::string & first, const std::string & second)
{
    FileIdentity one = { };
    FileIdentity other = { };
    if (!identify(first, one) || !identify(second, other))
        return false;
    return one.volume == other.volume && one.number == other.number;
}

// Makes a file beside another one, under a name that nothing has yet
static FILE* createBeside(const std::string & name, std::string & otherName)
{
    static const unsigned MAX_NAMES = 100;
    otherName = name + ".tmp";
    FILE* file = createNew(otherName);
    for (unsigned i = 1; !file && i < MAX_NAMES; i++) {
        otherName = name + ".tmp" + std::to_string(i);
        file = createNew(otherName);
    }
    return file;
}

// Writes a file under a name that nothing has yet, and returns that name, or an empty one
static std::string writeUnderOtherName(const NewFile & newFile)
{
    if (isNoFile(newFile.name) || isProtected(newFile.name))
        return std::string();
    std::string otherName;
    FILE* const file = createBeside(newFile.name, otherName);
    if (!file)
        return std::string();
    takeRights(file, newFile.name);
    const size_t size = (size_t)newFile.bytes.size();
    const bool isWritten = size == 0 || fwrite(newFile.bytes.constData(), 1, size, file) == size;
    // What is still in a buffer is written when the file is closed, so that can fail too
    const bool isClosed = fclose(file) == 0;
    if (isWritten && isClosed)
        return otherName;
    removeFile(otherName);
    return std::string();
}

// Gives a file another name, which stays empty if there is no file
static bool setAside(const std::string & name, std::string & otherName)
{
    otherName.clear();
    if (!isThere(name))
        return true;
    FILE* const file = createBeside(name, otherName);
    if (!file)
        return false;
    fclose(file);
    if (renameFile(name, otherName))
        return true;
    removeFile(otherName);
    return false;
}

// Takes a name that nothing may have yet, with an empty file until the right one gets it
static bool takeName(const std::string & name)
{
    FILE* const file = createNew(name);
    if (file)
        fclose(file);
    return file != NULL;
}

bool renameFiles(const std::vector<FileRename> & renames)
{
    std::vector<std::string> older; // Where the files are that had the names before, empty for none
    size_t named = 0;
    for (; named < renames.size(); named++) {
        const bool isLast = named + 1 == renames.size();
        const bool replacesNone = renames[named].replacesNone;
        std::string olderName;
        if (replacesNone && !takeName(renames[named].to))
            break;
        if (!replacesNone && !isLast && !setAside(renames[named].to, olderName))
            break;
        older.push_back(olderName);
        if (renameFile(renames[named].from, renames[named].to))
            continue;
        if (replacesNone)
            removeFile(renames[named].to);
        break;
    }
    if (named < renames.size()) {
        for (size_t i = older.size(); i > 0; i--) {
            if (i <= named)
                renameFile(renames[i - 1].to, renames[i - 1].from);
            if (!older[i - 1].empty())
                renameFile(older[i - 1], renames[i - 1].to);
        }
        return false;
    }
    for (size_t i = 0; i < older.size(); i++) {
        if (!older[i].empty())
            removeFile(older[i]);
    }
    return true;
}

bool writeFiles(const std::vector<NewFile> & files)
{
    std::vector<FileRename> renames;
    bool isWritten = true;
    for (size_t i = 0; isWritten && i < files.size(); i++) {
        NewFile file = files[i];
        if (!file.replacesNone)
            file.name = behindLink(file.name);
        const FileRename rename = { writeUnderOtherName(file), file.name, file.replacesNone };
        isWritten = !rename.from.empty();
        if (isWritten)
            renames.push_back(rename);
    }
    if (isWritten && renameFiles(renames))
        return true;
    for (size_t i = 0; i < renames.size(); i++)
        removeFile(renames[i].from);
    return false;
}

bool writeFile(const std::string & name, const UByteArray & bytes)
{
    const NewFile file = { name, bytes, false };
    return writeFiles(std::vector<NewFile>(1, file));
}

std::string nameAlone(const std::string & name)
{
    const size_t separator = name.find_last_of(SEPARATORS);
    if (separator == std::string::npos)
        return name;
    return name.substr(separator + 1);
}

std::string folderOf(const std::string & name)
{
    const std::string folder = name.substr(0, name.find_last_of(SEPARATORS) + 1);
    // A drive alone is the folder that is open there
    if (folder.empty() || folder[folder.size() - 1] == ':')
        return folder + ".";
    return folder;
}

std::string besideFile(const std::string & file, const std::string & name)
{
    const size_t separator = file.find_last_of(SEPARATORS);
    if (name.empty() || isAbsolute(name) || separator == std::string::npos)
        return name;
    return file.substr(0, separator + 1) + name;
}
