/* console.cpp

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#include "console.h"

#include <iostream>

#if defined(_WIN32)
#include <windows.h>

#include <shellapi.h>

#include <streambuf>
#endif

#if defined(_WIN32)

namespace {

// Hands text on to a console by whole lines, so that no letter of several bytes is cut
class ConsoleBuffer : public std::streambuf {
public:
    explicit ConsoleBuffer(const HANDLE console) : console(console) { }

protected:
    int_type overflow(const int_type letter)
    {
        if (traits_type::eq_int_type(letter, traits_type::eof()))
            return traits_type::not_eof(letter);
        line += traits_type::to_char_type(letter);
        if (letter == '\n' && sync() != 0)
            return traits_type::eof();
        return letter;
    }

    int sync()
    {
        // Older systems take only so much at once
        static const size_t MAX_LETTERS = 0x2000;
        const std::wstring wide = toWide(line);
        line.clear();
        DWORD written = 0;
        for (size_t start = 0; start < wide.size(); start += written) {
            const std::wstring part = wide.substr(start, MAX_LETTERS);
            if (!WriteConsoleW(console, part.data(), (DWORD)part.size(), &written, NULL) || written == 0)
                return -1;
        }
        return 0;
    }

private:
    HANDLE console;
    std::string line;
};

} // namespace

// Whether a handle is a console and not a file or a pipe
static bool isConsole(const HANDLE handle)
{
    DWORD mode = 0;
    return GetConsoleMode(handle, &mode) != 0;
}

std::ostream & systemOutput()
{
    static ConsoleBuffer buffer(GetStdHandle(STD_OUTPUT_HANDLE));
    static std::ostream stream(&buffer);
    return isConsole(GetStdHandle(STD_OUTPUT_HANDLE)) ? stream : std::cout;
}

std::ostream & systemErrors()
{
    static ConsoleBuffer buffer(GetStdHandle(STD_ERROR_HANDLE));
    static std::ostream stream(&buffer);
    return isConsole(GetStdHandle(STD_ERROR_HANDLE)) ? stream : std::cerr;
}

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

std::vector<std::string> wordsOf(const wchar_t* const commandLine)
{
    std::vector<std::string> words;
    int count = 0;
    wchar_t** const wide = CommandLineToArgvW(commandLine, &count);
    if (!wide)
        return words;
    for (int i = 1; i < count; i++)
        words.push_back(fromWide(wide[i]));
    LocalFree(wide);
    return words;
}

// The words the program gets lack the letters that the system's code page doesn't have, so these are the system's
std::vector<std::string> systemArguments(int argc, char* argv[])
{
    (void)argc;
    (void)argv;
    return wordsOf(GetCommandLineW());
}

#else

std::vector<std::string> systemArguments(int argc, char* argv[])
{
    std::vector<std::string> words;
    for (int i = 1; i < argc; i++)
        words.push_back(argv[i]);
    return words;
}

std::ostream & systemOutput()
{
    return std::cout;
}

std::ostream & systemErrors()
{
    return std::cerr;
}

#endif
