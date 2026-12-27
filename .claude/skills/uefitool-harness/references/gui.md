# GUI changes

Read this before changing `UEFITool/`.

- **Launch:** `harness.py gui IMAGE...` starts the root build's GUI detached, with its output in a log. An
  agent's sandbox blocks `open` and gives the binary no window server, so run it outside the sandbox. Don't
  pipe its output into `head`: SIGPIPE ends the app. With `UEFITOOL_BUILDS` set to a folder of `copy-programs`, it
  starts the copy, and you can go on building.
- **Show it before committing** a GUI task, and let the user try it.
- **Look at it yourself first:** `harness.py build --only root`, then `harness.py gui-probe IMAGE...`. It opens the
  images in the window without a screen, the first as one of the command line, and prints the tabs, the gray docks,
  cut ("too narrow") and empty columns and shared shortcuts.
  - `--do ACTION` triggers an action by its object name (`actionHashes`), with a picture of the dialog it opens.
    `--menus` lists the entries of the Item menu and of the right-click menu for an item of each type: compare the
    output before and after a change of the menus.
  - It saves pictures in the folder it names. Look at each one, as empty boxes and cut texts in lists show only
    there. The next run overwrites them: give `--out` when you compare two.
  - Open an image, another one, and the first again: much of the window is made once and filled many times.
  - It draws in the look of no system. `--native` draws in the look of this one, and `--style NAME`
    in another style that Qt has here. Look at a change of a layout in both: texts and margins lie elsewhere. The
    standard keys of the system are known only with `--native`, so shared shortcuts need it too.
  - With `--native` windows blink on the user's screen, so use it for single pictures and never for many in a row.
    Like `gui`, it needs the window server, so run it outside the sandbox.
  - `--screen 1366x768` gives it a screen of that size, for a window that is too large for somebody's.
  - `--keep-settings` starts with the settings of the last run, such as a layout an older version saved. Without it
    the window is the one of a new user, which nobody with saved settings ever sees.
  - For a question it doesn't ask, change `scripts/gui_probe.cpp`. It is linked from the objects of the root build.
    A copy of the sources with a build folder of its own can mix old and new objects, whose crashes and cut texts
    are no faults of the program: prove such a fault in a clean build (`harness.py build --only root --clean`)
    before you fix it.
- **Scenarios:** `harness.py gui-check` drives the window through the scenarios of `scripts/guicheck.py`, as a user
  would, also in its dialogs, and compares what it shows with what it has to show. A change of what the window does
  begins with a scenario that fails.
  - A scenario is text: a step on each line, and below it the lines it has to print, after a `>`, with `*` for any
    text. `scripts/gui_steps.h` lists the steps. The files it needs are made in Python.
  - A step that can't be done, another line, a crash, a dialog left open and a window that hangs are findings.
    `gui-check "NAME"` runs one scenario; its folder has the output, the pictures and all files it wrote.
  - It ends with a `tell` of what has to be there at last, and it clicks where a user does, in other columns too.
    Docks are locked at first: `do actionLockDocks` before one is closed. A view takes a double click only after a
    press, and a dialog that a step opens keeps that step from coming back.
  - A window that is as wide as its text is checked with several sizes of the font (`font SIZE`, `tell hex width`):
    with one size it fits by chance.
  - The color of a pixel is told in lower case (`#ff8000`).
  - A new option of a check is tried once with something that has to look different with it.
- **Every action:** `gui-check` without names also fails when an action of the window is used by no scenario, so a
  new action needs one. The scenarios "all actions while ..." and "all keys while ..." take everything that isn't
  gray in one state of the window, and tell the gray ones: a new action goes into those lists.
- **Every change, question and refusal:** it fails as well when the engine takes a change for a type of item that
  no scenario saves, and for a question (`RiskKinds`) or a refusal (`RefusalKinds`) that no scenario shows.
  - What the window saves is proven with `same-as-list`: UEFIBuild has to make the same image, byte for byte, of
    the list of changes that the window saved. The step comes before the new image is opened, as that ends the
    list. `saved()` in `scripts/guicheck.py` has the steps around a change.
  - An exported tree is proven with `same-as-extract`: UEFIExtract has to print the same lines, but for the name of
    the program, and write the same data file.
  - A question needs each answer: `asked()` says no in the window, lets UEFIBuild ask the same, and says yes.
    `refused()` has the steps for a refusal. `refused-as-list` compares the words of the Builder tab with
    UEFIBuild's.
  - Name what a scenario saves unlike its other files. The question before a file is overwritten stays open
    otherwise, and all later steps fail.
- **Every kind of item:** `harness.py gui-gallery --out DIR` picks few images that hold all kinds of items the
  baselines have, goes to one item of each in the window, without a screen, and writes a page with the tree, the
  info and the menu of each. Run it after a change of names, types, the info panel or the item menu.
  - It checks by itself that the item is the one of the baseline, that what is extracted has its bytes, that the
    hex views show the same, that the menu offers what the item has, and that a message leads back to its item.
  - The page puts findings first, then what looks different from the last page in the same folder. Look at these
    before you show it: the user marks cards, and marks stay while a card looks the same.
  - Kinds that are only a number get three cards as examples, but are all checked.
  - The pictures show texts of real images, such as serial numbers. The page never leaves this computer.
- **Next to the older parts:** a new part of the window is compared with the one that does the same already, with
  pictures of both side by side: layout, wording, shortcuts, and what an input means. The same field in a tab and
  in a window of its own looks and works alike.
- **What has to line up lies in one layout** (a grid), labels and texts included. Two bars with a layout each can't
  line up on every system. A `tell` step can say whether it does (`tell hex` in `scripts/gui_steps.h`), but
  `gui-check` draws in the look of no system: the proof is a picture of `gui-probe --native`, measured in pixels.
- **While the user has the window open,** build in a second builds folder (`UEFITOOL_BUILDS`), and open a copy of
  the image: a build replaces the running program.
- **Checklist:**
  - The Parser tab is in front after an image is opened, whatever the others hold. Only an action the user started,
    such as a search or a change of an item, brings its own tab to the front. A closed tab isn't raised, as Qt
    then keeps it behind the others when it opens again.
  - One kind of content per tab: a table and a text don't share one. A tab without content is gray, not hidden.
  - No column that is empty for a whole image. Count over the baselines how often a column or an entry has
    something to show before you add it or take it out.
  - Code that goes to an item calls `selectItem`: `selectionModel()->select()` leaves the current item as it was,
    and the actions work on that one. Compare what an action gives with the item that is highlighted.
  - Something run on the opened image is an entry of the Action menu with a free shortcut, not a View toggle or a
    setting. It joins the group it belongs to: a separator divides groups, and no single entry is one.
  - Results go in a table with the tree's columns and where each item was found, never as lines of prose,
    where a copy of an item reads like a duplicate.
  - Every table and list has Copy and Copy all.
  - After an operation that adds items, the tree goes to them (each expanded, the first selected).
  - A single click navigates in a table that only navigates.
  - Docks of one tab group overlap: context menus check `isVisible()`.
  - A new dock raises the `saveState`/`restoreState` version, or a saved layout leaves it untabbed.
  - `init()` runs for every image opened: connects of widgets that outlive it go in the constructor.
  - An action that parses again keeps the bytes it parsed: `currentPath` is set only after a successful parse.
  - The window without an image, after one was open: a proxy model without a source still has to give its number of
    columns, or the header forgets the widths.
  - After a failed parse: which docks are enabled, which helper objects exist, and what each context-menu
    action dereferences. Keep a small image that fails the normal parse (an FFS run with no volume) at hand.
  - Text search looks for text; header bytes are found in the Hex and GUID tabs.
- **A new Qt class:** the static Qt of the release builds is made without many of them, such as `QTreeWidget` and
  `QTextBrowser`, and the Qt of this computer has them all. Before the commit, run
  `harness.py platforms --tree --only JOB` for `build_release_macos` and the release jobs of Windows, whose Qt is
  static too.
- **Recipes:**
  - `QMessageBox::about` doesn't wait on macOS, so `gui-probe` doesn't see it. It sees a `QDialog`.
  - A `QTableWidget` filled while shown keeps its last column narrow after `resizeColumnsToContents`; toggle
    `setStretchLastSection(false)` and back after sizing.
  - Header-click sorting with a row that stays first: a `QTableWidgetItem` subclass whose `operator<` reads
    the header's sort order, as Qt sorts descending by swapping the operands.
  - Characters are wider on the offscreen platform than on a desktop. A column that `gui-probe` calls cut is cut
    everywhere, as it compares widths and texts in one font. Widths given in pixels are judged with
    `gui-probe --native`, which leaves the focus alone, but whose windows can blink on the screen.
  - A `QTreeView` on a `TreeModel`, linked against the qt build's `libuefitool_common.a` with `-DQT_CORE_LIB`,
    checks selection; that library has no `QT_GUI_LIB`, so ask `model.coverage()` for what hashes cover.
  - A change of `uefitool.ui` or a new source needs `harness.py build --only root` before `lint`, which reports
    members that don't exist otherwise.
  - The tests of the text search (`UEFITool/ffsfinder.*`) are in the Qt builds: `harness.py unit --only qt`.

## The builder's part of the window

`imagechanger.*` has the session of the opened image, and tries changes in a thread while the window goes on. The
view shows `changedtreemodel.*`: the engine's tree, which stays as it is, with marks and with lines for new items.
So code of the window asks `currentItem()` for the selected item, and never the view. `builderpanel.*` is the
Builder tab, and `uefitool_changes.cpp` has the actions, the questions and the saving. The engine's side is in
`builder.md`.

## Another version of Qt

- **Compare the pictures:** link `scripts/gui_probe.cpp` against each build and compare its pictures byte by byte.
  A static Qt needs a source with `Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)` and `libqoffscreen.a`, and crashes
  offscreen when it has no Fusion style.
- **Pictures of the real platform without a window:** an event filter that sets `Qt::WA_DontShowOnScreen` on every
  window at `QEvent::Polish`. It has to run outside of an agent's sandbox. The same tool runs on Windows over ssh,
  with `QT_SCALE_FACTOR=2` for sharp pictures.
- Some things are only settled once the main loop runs, such as a tab bar that Qt retires: take a picture from a
  timer inside `exec()`.
- Look at the start of the released program too, on Windows 11 as well. A style that is set after the widgets exist
  can leave traces of the one before.

## Icons and screenshots

- A picture comes with its original (SVG), and the files of the program are drawn from that one. Look at an icon at
  16 pixels on a light, a dark and a selected row before you build anything.
- A macOS screenshot holds the display's color profile and a comment with metadata. Keep the pixels and drop every
  chunk but IHDR, IDAT and IEND: a conversion of the colors shifts them.

## Actions

- **GUI actions:** exports use a save dialog per item (`QFileDialog::getSaveFileName`), not a folder picker. A
  new action is disabled in `UEFITool::init()`, which runs before every parse, and enabled only when there is
  something to act on. Menu texts built from data double their ampersands.
- **Keys of the menus:** every entry has a letter of its own in its menu (the one after `&`), also in the menu of
  an item, which the code puts together from several menus, and a shortcut of its own. The shortcut joins the
  family of its group (Ctrl+Shift for the variants of an action), and is none that a system keeps for itself. lint
  reports what is missing or shared, and `sweep keys` in a scenario presses each key and tells what it triggers.

## More rules

- A menu entry ends in "..." only if it opens a window.
- A shortcut must not be one of the system's, such as Ctrl+H, which hides a program on macOS. Both menus that show
  an action come from one list.
- What an action computes is a function in `common/` with a test. The window only shows it.
- A dialog without buttons ends its text with `| ` in `tell dialog`, so the expected line of a scenario needs
  `| *`.
- An open window keeps the build it was started from: start it again after a build.
