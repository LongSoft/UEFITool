/* imagechanger.cpp

 Copyright (c) 2026, Nikolaj Schlej. All rights reserved.
 This program and the accompanying materials
 are licensed and made available under the terms and conditions of the BSD License
 which accompanies this distribution.  The full text of the license may be found at
 http://opensource.org/licenses/bsd-license.php

 THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
 WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

 */

#include "imagechanger.h"

#include <QThread>

#include <atomic>

// Threads get a small stack on some systems, and the parser calls itself for every level of the tree
static const uint trialStackSize = 8 * 1024 * 1024;

// Builds an image with a list of changes and looks at the result, in a thread of its own
class TrialBuild : public QThread {
public:
    TrialBuild(const ParsedImage & parsedImage, const std::vector<ImageChange> & listedChanges)
        : image(parsedImage),
          changes(listedChanges),
          isDone(false)
    {
        setStackSize(trialStackSize);
    }
    // Waits for the end. Qt orders what both threads do with a lock inside its library, where ThreadSanitizer
    // doesn't see it, so the value read here does the same in sight
    const BuildOutcome & waitForOutcome()
    {
        wait();
        (void)isDone.load(std::memory_order_acquire);
        return outcome;
    }

protected:
    void run()
    {
        outcome = tryChanges(image, changes);
        isDone.store(true, std::memory_order_release);
    }

private:
    const ParsedImage image;
    const std::vector<ImageChange> changes;
    BuildOutcome outcome;
    std::atomic<bool> isDone;
};

ImageChanger::ImageChanger(QObject* parent)
    : QObject(parent),
      tree(NULL),
      session(NULL),
      running(NULL),
      lastTrial(0),
      isOutdated(false),
      isChecked(false)
{ }

ImageChanger::~ImageChanger()
{
    clear();
}

void ImageChanger::setImage(const UByteArray & bytes, const TreeModel* model,
                            const std::vector<Message> & messages)
{
    clear();
    tree = model;
    imageBytes = bytes;
    imageMessages = messages;
    session = BuildSession(model);
}

void ImageChanger::clear()
{
    if (running) {
        (void)running->waitForOutcome();
        delete running;
        running = NULL;
    }
    tree = NULL;
    imageBytes = UByteArray();
    imageMessages.clear();
    session = BuildSession(NULL);
    savedNumbers.clear();
    isOutdated = false;
    isChecked = false;
    newestOutcome = BuildOutcome();
}

bool ImageChanger::allows(const UModelIndex & index, const UINT8 kind) const
{
    return tree && session.allows(index, kind);
}

bool ImageChanger::add(const std::vector<ImageChange> & changes, UString & problem)
{
    if (!tree || session.addAll(changes, problem) == 0)
        return false;
    noteListChanged();
    return true;
}

void ImageChanger::takeBack(const UINT32 number)
{
    if (session.takeBack(number))
        noteListChanged();
}

void ImageChanger::takeBackLast()
{
    if (session.takeBackLast())
        noteListChanged();
}

ParsedImage ImageChanger::image() const
{
    const ParsedImage parsed = { imageBytes, *tree, imageMessages };
    return parsed;
}

std::vector<UINT32> ImageChanger::numbers() const
{
    const std::vector<NumberedChange> changes = session.list();
    std::vector<UINT32> all;
    for (size_t i = 0; i < changes.size(); i++)
        all.push_back(changes[i].number);
    return all;
}

bool ImageChanger::hasUnsaved() const
{
    const std::vector<UINT32> listed = numbers();
    return !listed.empty() && listed != savedNumbers;
}

void ImageChanger::noteListChanged()
{
    isChecked = false;
    newestOutcome = BuildOutcome();
    if (running)
        isOutdated = true;
    else
        startTrial();
    emit listChanged();
}

// The builder can't be stopped, so a trial of an older list runs to its end before the next one starts
void ImageChanger::startTrial()
{
    if (session.list().empty())
        return;
    isOutdated = false;
    lastTrial++;
    const UINT32 number = lastTrial;
    running = new TrialBuild(image(), session.changes());
    // The end of a trial can still be on its way when it was waited for, so each one has a number
    connect(running, &QThread::finished, this, [this, number]() { endTrial(number); });
    running->start();
}

void ImageChanger::endTrial(const UINT32 number)
{
    if (!running || number != lastTrial)
        return;
    const BuildOutcome outcome = running->waitForOutcome();
    delete running;
    running = NULL;
    if (isOutdated) {
        startTrial();
        return;
    }
    newestOutcome = outcome;
    isChecked = true;
    emit checked();
}
