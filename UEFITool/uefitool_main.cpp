/* uefitool_main.cpp

 Copyright (c) 2022, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include <QApplication>
#include <QString>
#if defined Q_OS_WIN
#include <qt_windows.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>

#include "uefitool.h"

// Without memory the window can't show anything of its own, and the thread that asked for it can be another one
static void stopWithoutMemory()
{
#if defined Q_OS_WIN
    MessageBoxW(NULL,
                L"UEFITool has to close, most likely as there isn't enough memory. "
                L"Changes that weren't saved are lost.",
                L"UEFITool", MB_OK | MB_ICONERROR | MB_TASKMODAL);
#else
    std::fputs("UEFITool has to close, most likely as there isn't enough memory\n", stderr);
#endif
    std::_Exit(EXIT_FAILURE);
}

class UEFIToolApplication : public QApplication {
    UEFITool* tool;

public:
    UEFIToolApplication(int & argc, char** argv) : QApplication(argc, argv)
    {
        setOrganizationName("CodeRush");
        setOrganizationDomain("coderush.me");
        setApplicationName("UEFITool");
#if QT_VERSION >= QT_VERSION_CHECK(5, 7, 0)
        setDesktopFileName("uefitool");
#endif
        tool = new UEFITool();
    }

    virtual ~UEFIToolApplication() { delete tool; }

    virtual bool event(QEvent* event)
    {
        if (event->type() == QEvent::FileOpen) {
            QFileOpenEvent* openEvent = static_cast<QFileOpenEvent*>(event);
            tool->openImageFile(openEvent->file());
        }

        return QApplication::event(event);
    }

    int startup()
    {
        QApplication::processEvents();
        tool->setProgramPath(arguments().at(0));
        if (arguments().length() > 1)
            tool->openImageFile(arguments().at(1));

        // A workaround for several Qt bugs that either prevent the window geometry from restoring (macOS)
        // or crash the app on startup (Void Linux)
#if defined Q_OS_MACOS
        // Reverse the usual order of calls here to ensure that the window geometry is properly restored in macOS
        tool->show();
        tool->readWindowSettings();
#else
        // Windows, Linux and everything else should work fine with the usual order
        tool->readWindowSettings();
        tool->show();
#endif

        return exec();
    }
};

int main(int argc, char* argv[])
{
    // Qt throws an exception when its own data finds no room, and nothing here catches one
    std::set_new_handler(stopWithoutMemory);
    std::set_terminate(stopWithoutMemory);
#if defined Q_OS_WIN && QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    // The style has to be set before the window is created: Qt 6.7 and later start with another one on Windows 11, and
    // lists created with that one stay gray when the style changes
    QApplication::setStyle("Fusion");
#endif
    UEFIToolApplication a(argc, argv);
    return a.startup();
}
