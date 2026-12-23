/* imagechanger.h

Copyright (c) 2015, Nikolaj Schlej. All rights reserved.
This program and the accompanying materials
are licensed and made available under the terms and conditions of the BSD License
which accompanies this distribution.  The full text of the license may be found at
http://opensource.org/licenses/bsd-license.php

THE PROGRAM IS DISTRIBUTED UNDER THE BSD LICENSE ON AN "AS IS" BASIS,
WITHOUT WARRANTIES OR REPRESENTATIONS OF ANY KIND, EITHER EXPRESS OR IMPLIED.

The changes to the opened image, tried in a thread while the window goes on.
*/

#ifndef IMAGECHANGER_H
#define IMAGECHANGER_H

#include <QObject>

#include <vector>

#include "../common/basetypes.h"
#include "../common/buildoutcome.h"
#include "../common/buildsession.h"
#include "../common/treemodel.h"
#include "../common/ubytearray.h"
#include "../common/ustring.h"

class TrialBuild;

// The changes to the opened image: their list, the trial build of the newest one, and whether they are saved
class ImageChanger : public QObject {
    Q_OBJECT

public:
    explicit ImageChanger(QObject* parent = NULL);
    ~ImageChanger();

    // Keeps the bytes and the messages. The tree has to stay as it is until clear() or the next image
    void setImage(const UByteArray & bytes, const TreeModel* model, const std::vector<Message> & messages);
    void clear(); // Waits for a trial build that runs, and tells nobody
    bool takesChanges() const { return tree != NULL; }

    bool allows(const UModelIndex & index, const UINT8 kind) const;
    // Adds changes that belong together, all or none, and says why not
    bool add(const std::vector<ImageChange> & changes, UString & problem);
    void takeBack(const UINT32 number);
    void takeBackLast();
    std::vector<NumberedChange> list() const { return session.list(); }
    ParsedImage image() const; // Only while it takes changes

    // While a list is checked its outcome is an empty one, so that nobody takes that of an older list for it
    bool isChecking() const { return !isChecked && !session.list().empty(); }
    const BuildOutcome & outcome() const { return newestOutcome; }

    // Whether changes would be lost: there are some, and no file has the list as it is
    bool hasUnsaved() const;
    void setSaved() { savedNumbers = numbers(); }

signals:
    void listChanged();
    void checked(); // The outcome is that of the list

private:
    const TreeModel* tree;
    UByteArray imageBytes;
    std::vector<Message> imageMessages;
    BuildSession session;
    std::vector<UINT32> savedNumbers;

    TrialBuild* running; // NULL for none. It reads the image and the tree
    UINT32 lastTrial;
    bool isOutdated; // The list changed since the running one was started
    bool isChecked;
    BuildOutcome newestOutcome;

    std::vector<UINT32> numbers() const;
    void noteListChanged();
    void startTrial();
    void endTrial(const UINT32 number);
};

#endif // IMAGECHANGER_H
