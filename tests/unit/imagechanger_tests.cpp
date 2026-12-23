/* imagechanger_tests.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 What the window learns from trial builds in a thread. It needs Qt, so only the Qt builds have it.
 */

#include <memory>
#include <string>
#include <vector>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>

#include "../../UEFITool/imagechanger.h"
#include "../../common/buildsession.h"
#include "../../common/ffsbuilder.h"
#include "image_helpers.h"
#include "parsed_image.h"
#include "unit_tests.h"

namespace {

TEST_SUITE_BEGIN("image changer");

static const int longestWait = 60000; // In milliseconds, for hosts that emulate another processor
static const int shortWait = 50;
static const unsigned long longTrial = 1000; // Enough for a trial of a small image, also with a sanitizer
static char programName[] = "tests";

// The changes to an image in a program with an event loop, and what they tell a window
struct Changing {
    Changing()
        : argument(programName),
          argumentCount(1),
          application(argumentCount, &argument),
          image(new Parsed(volumeOf(fileWith('A', 0x20), fileWith('B', 0x20), padFile(0x400)))),
          changer(new ImageChanger()),
          listChanges(0),
          checks(0)
    {
        QObject::connect(changer.get(), &ImageChanger::listChanged, [this]() { listChanges++; });
        QObject::connect(changer.get(), &ImageChanger::checked, [this]() {
            checks++;
            CHECK_FALSE(changer->isChecking());
        });
        changer->setImage(image->bytes, &image->model, image->parserMessages);
    }
    ImageChange dataOf(const char letter, const char filled) const
    {
        const ImageChange change = { ChangeKinds::ReplaceBody, image->raw(letter),
                                     toBytes(std::string(0x20, filled)), UString("data.bin") };
        return change;
    }
    // Adds a change and returns its number
    UINT32 add(const ImageChange & change)
    {
        UString problem;
        REQUIRE(changer->add(std::vector<ImageChange>(1, change), problem));
        CHECK(problem.isEmpty());
        return changer->list().back().number;
    }
    void waitForCheck()
    {
        QElapsedTimer timer;
        timer.start();
        while (changer->isChecking() && timer.elapsed() < longestWait)
            QCoreApplication::processEvents(QEventLoop::WaitForMoreEvents, shortWait);
        CHECK_FALSE(changer->isChecking());
        letEventsCome();
    }
    // Whatever is still on its way comes now
    static void letEventsCome()
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < shortWait)
            QCoreApplication::processEvents(QEventLoop::AllEvents, shortWait);
    }
    std::string expected() const
    {
        std::vector<ImageChange> changes;
        const std::vector<NumberedChange> list = changer->list();
        for (size_t i = 0; i < list.size(); i++)
            changes.push_back(list[i].change);
        return textOf(tryChanges(image->image(), changes).image);
    }
    char* argument;
    int argumentCount;
    QCoreApplication application;
    std::unique_ptr<Parsed> image;
    std::unique_ptr<ImageChanger> changer;
    int listChanges;
    int checks;
};

TEST_CASE("A change is tried by itself, and its outcome is that of the builder")
{
    Changing changing;
    CHECK(changing.changer->takesChanges());
    CHECK(changing.changer->allows(changing.image->file('A'), ChangeKinds::Remove));
    CHECK_FALSE(changing.changer->allows(changing.image->model.index(0, 0), ChangeKinds::Remove));
    CHECK_FALSE(changing.changer->isChecking());
    changing.add(changing.dataOf('A', 'X'));
    CHECK(changing.listChanges == 1);
    CHECK(changing.changer->isChecking());
    CHECK(changing.changer->outcome().image.isEmpty());
    changing.waitForCheck();
    CHECK(changing.checks == 1);
    CHECK(changing.changer->outcome().canBeSaved());
    CHECK(textOf(changing.changer->outcome().image) == changing.expected());
}

TEST_CASE("Only the outcome of the newest list is ever there")
{
    Changing changing;
    changing.add(changing.dataOf('A', 'X'));
    const UINT32 second = changing.add(changing.dataOf('B', 'Y'));
    changing.changer->takeBack(second);
    changing.add(changing.dataOf('B', 'Z'));
    CHECK(changing.listChanges == 4);
    CHECK(changing.changer->outcome().image.isEmpty());
    changing.waitForCheck();
    CHECK(changing.checks == 1);
    const std::string image = textOf(changing.changer->outcome().image);
    CHECK(image == changing.expected());
    CHECK(image.find("ZZZZ") != std::string::npos);
    CHECK(image.find("YYYY") == std::string::npos);

    // An outcome goes as soon as the list isn't its own any more
    changing.changer->takeBackLast();
    CHECK(changing.changer->isChecking());
    CHECK(changing.changer->outcome().image.isEmpty());
    changing.waitForCheck();
    CHECK(changing.checks == 2);
    CHECK(textOf(changing.changer->outcome().image) == changing.expected());
}

// The thread is gone by then, so nothing waits for it any more
TEST_CASE("A trial can end long before its outcome is taken, or before the image goes")
{
    Changing changing;
    changing.add(changing.dataOf('A', 'X'));
    QThread::msleep(longTrial);
    CHECK(changing.changer->isChecking());
    changing.waitForCheck();
    CHECK(changing.checks == 1);
    CHECK(textOf(changing.changer->outcome().image) == changing.expected());

    changing.add(changing.dataOf('B', 'Y'));
    QThread::msleep(longTrial);
    changing.changer->clear();
    CHECK_FALSE(changing.changer->takesChanges());
    CHECK(changing.changer->outcome().image.isEmpty());
}

TEST_CASE("Without changes there is nothing to check, also when the last one goes during a trial")
{
    Changing changing;
    changing.add(changing.dataOf('A', 'X'));
    changing.changer->takeBackLast();
    CHECK_FALSE(changing.changer->isChecking());
    CHECK(changing.changer->outcome().image.isEmpty());
    // The trial of the older list may still run, and its end has to start the one of the new list
    changing.add(changing.dataOf('B', 'Y'));
    CHECK(changing.changer->isChecking());
    changing.waitForCheck();
    CHECK(changing.checks == 1);
    CHECK(textOf(changing.changer->outcome().image) == changing.expected());

    changing.changer->takeBackLast();
    Changing::letEventsCome();
    CHECK(changing.checks == 1);
    CHECK_FALSE(changing.changer->isChecking());
    CHECK(changing.changer->outcome().image.isEmpty());
    const int changesSoFar = changing.listChanges;
    changing.changer->takeBackLast(); // There is none
    changing.changer->takeBack(1);
    CHECK(changing.listChanges == changesSoFar);
}

TEST_CASE("The image can go during a trial, and nothing is told about it later")
{
    Changing changing;
    changing.add(changing.dataOf('A', 'X'));
    changing.changer->clear();
    changing.image.reset();
    CHECK_FALSE(changing.changer->takesChanges());
    CHECK_FALSE(changing.changer->isChecking());
    CHECK_FALSE(changing.changer->hasUnsaved());
    CHECK(changing.changer->list().empty());
    Changing::letEventsCome();
    CHECK(changing.checks == 0);

    // The next image starts with an empty list, and what was tried for the last one doesn't come up
    changing.image.reset(new Parsed(volumeOf(fileWith('A', 0x40), fileWith('B', 0x20))));
    changing.changer->setImage(changing.image->bytes, &changing.image->model, changing.image->parserMessages);
    changing.add(changing.dataOf('B', 'Y'));
    changing.waitForCheck();
    CHECK(changing.checks == 1);
    CHECK(textOf(changing.changer->outcome().image) == changing.expected());

    changing.add(changing.dataOf('A', 'Z'));
    changing.changer.reset();
    changing.image.reset();
    Changing::letEventsCome();
    CHECK(changing.checks == 1);
}

TEST_CASE("A change that doesn't fit leaves the list and its outcome as they are")
{
    Changing changing;
    const ImageChange removal = { ChangeKinds::Remove, changing.image->file('A'), UByteArray(), UString() };
    changing.add(removal);
    changing.waitForCheck();
    UString problem;
    CHECK_FALSE(changing.changer->add(std::vector<ImageChange>(1, changing.dataOf('A', 'X')), problem));
    CHECK_FALSE(problem.isEmpty());
    CHECK(changing.listChanges == 1);
    CHECK_FALSE(changing.changer->isChecking());
    CHECK_FALSE(changing.changer->outcome().image.isEmpty());
}

TEST_CASE("Changes are unsaved until their list is, and again once it differs")
{
    Changing changing;
    CHECK_FALSE(changing.changer->hasUnsaved());
    changing.add(changing.dataOf('A', 'X'));
    CHECK(changing.changer->hasUnsaved());
    changing.changer->setSaved();
    CHECK_FALSE(changing.changer->hasUnsaved());
    changing.add(changing.dataOf('B', 'Y'));
    CHECK(changing.changer->hasUnsaved());
    changing.changer->takeBackLast();
    CHECK_FALSE(changing.changer->hasUnsaved());
    changing.changer->takeBackLast();
    CHECK_FALSE(changing.changer->hasUnsaved()); // An empty list is no loss
    changing.add(changing.dataOf('A', 'X'));
    CHECK(changing.changer->hasUnsaved()); // The same again is another change
}

TEST_SUITE_END();

}
