/* console.h

Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

*/

#ifndef CONSOLE_H
#define CONSOLE_H

#include <ostream>
#include <string>
#include <vector>

// What a run gets from the command line and shows there, in UTF-8 on every system

// The words behind the name of the program
std::vector<std::string> systemArguments(int argc, char* argv[]);

// Streams that show all letters in a console. A Windows one takes bytes for letters of its code page, so it gets
// UTF-16. Files and other programs get UTF-8
std::ostream & systemOutput();
std::ostream & systemErrors();

// For streams that other programs read: Windows puts a carriage return in front of every line feed otherwise
void keepLineFeeds();

// While there is one, std::cout and std::cerr write to these streams too, for code that knows only them
class ConsoleStreams {
public:
    ConsoleStreams();
    ~ConsoleStreams();

private:
    ConsoleStreams(const ConsoleStreams &);
    ConsoleStreams & operator=(const ConsoleStreams &);

    std::streambuf* output;
    std::streambuf* errors;
};

#if defined(_WIN32)

// The words of a command line behind the name of the program
std::vector<std::string> wordsOf(const wchar_t* commandLine);

#endif

#endif // CONSOLE_H
