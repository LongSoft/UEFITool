# GUI changes

Read this before changing `UEFITool/`.

- **Show it before committing** a GUI task, and let the user try it. `harness.py gui IMAGE...` starts the root
  build's GUI detached, with its output in a log. Run it outside an agent's sandbox, which gives a program no
  window server.
- **While the user has the window open,** build in a second builds folder, or start the window from a copy
  (`UEFITOOL_BUILDS` set to a folder of `copy-programs`), and open a copy of the image: a build replaces the
  running program. An open window keeps the build it was started from.
- **Next to the older parts:** compare a new part of the window with the one that does the same already: layout,
  wording, shortcuts, and what an input means.

## Looking at it: gui-probe

`harness.py build --only root`, then `harness.py gui-probe IMAGE...` opens the images in the window without a
screen, the first as one of the command line. It prints the tabs, the gray docks, cut ("too narrow") and empty
columns and shared shortcuts, and saves pictures in the folder it names. Look at each picture: empty boxes and cut
texts in lists show only there. The next run overwrites them, so give `--out` when you compare two.
- `--do ACTION` triggers an action by its object name (`actionHashes`), with a picture of the dialog it opens.
  `--menus` lists the menus for an item of each type.
- Open an image, another one, and the first again: much of the window is made once and filled many times.
- It draws in the look of no system, `--native` in the look of this one, and `--style NAME` in another style. Look
  at a change of a layout in both. The standard keys of the system are known only with `--native`. Its windows can
  blink on the user's screen, so use it for single pictures only. It needs the window server too.
- `--screen 1366x768` gives it a screen of that size. Without it, Qt's screen has 800x800 pixels: anything bound to
  the size of the screen is judged wrongly there. In a small window, the hex view limits the share of the tree
  (`tell layout` in a scenario). `gui-check` always has a screen of 1920x1080.
- `--keep-settings` starts with the settings of the last run, such as a layout an older version saved. Without it
  the window is the one of a new user.
- For a question it doesn't ask, change `scripts/gui_probe.cpp`, which is linked from the objects of the root
  build. A crash or cut text can come from mixed old and new objects: prove it with
  `harness.py build --only root --clean` before you fix it.
- **A picture for the user** shows all columns whole.

## Scenarios: gui-check

`harness.py gui-check` drives the window through the scenarios of `scripts/guicheck.py`, as a user would, and
compares what it shows with what it has to show. A change of what the window does begins with a scenario that
fails.
- A scenario is text: a step on each line, and below it the lines it has to print, after a `>`, with `*` for any
  text. `scripts/gui_steps.h` lists the steps. `gui-check "NAME"` runs one scenario; its folder has all it left.
- It ends with a `tell` of what has to be there at last, and it clicks where a user does, in other columns too.
- Docks are locked at first: `do actionLockDocks` before one is closed. A step that shows a dock also gets a
  scenario with that dock closed.
- A view takes a double click only after a press, and a dialog that a step opens keeps that step from coming back.
  A dialog without buttons ends its text with `| ` in `tell dialog`, so the expected line needs `| *`.
- A window as wide as its text is checked with several sizes of the font (`font SIZE`).
- Name what a scenario saves unlike its other files, or the question before a file is overwritten stays open and
  all later steps fail.
- **Every action, change, question and refusal:** without names, `gui-check` also fails when no scenario uses an
  action of the window, saves a change that the engine takes for a type of item, or shows a question (`RiskKinds`)
  or a refusal (`RefusalKinds`). A new action also goes into the lists of "all actions while ..." and "all keys
  while ...", which tell the gray ones.
  - What the window saves is proven with `same-as-list`: UEFIBuild has to make the same image of the list of
    changes that the window saved. It comes before the new image is opened, which ends the list. `saved()`
    in `scripts/guicheck.py` has the steps around a change. An exported tree is proven with `same-as-extract`.
  - A question needs each answer: `asked()` says no in the window, lets UEFIBuild ask the same, and says yes.
    `refused()` has the steps for a refusal, and `refused-as-list` compares the words with UEFIBuild's.
- **Other systems:** cut columns and question marks in names can show on Windows only. `harness.py` doesn't start
  there: call `guicheck.check` from a script. A scenario must not expect a slash in a path, or the order in which
  Qt's `findChildren` gives widgets, which differs between Qt versions.
- After a change of what the probe or a step prints, run all scenarios: others can rely on the old output.

## Every kind of item: gui-gallery

`harness.py gui-gallery --out DIR` goes to one item of each kind that the baselines have, and writes a page with
the tree, the info and the menu of each. Run it after a change of names, types, the info panel or the item menu.
- It compares the item, extracted files, hex views, menus and messages with the baseline by itself. The page puts
  findings first, then what looks different from the last page in the same folder. Look at these before you show
  it.
- The pictures show texts of real images, such as serial numbers. The page never leaves this computer.

## Rules for the window

- The Parser tab is in front after an image is opened. Only an action the user started, such as a search or a
  change of an item, brings its own tab to the front. A closed tab isn't raised, as Qt then keeps it behind the
  others when it opens again.
- One kind of content per tab: a table and a text don't share one. A tab without content is gray, not hidden.
- No column that is empty for a whole image. Count over the baselines how often it has something to show.
- What has to line up lies in one layout (a grid), labels and texts included: two bars with a layout each can't
  line up on every system. The proof is a picture of `gui-probe --native`, measured in pixels.
- Widths are measured on the system they are for, at 100 % and at larger scales: Windows draws characters in whole
  pixels, so a calculated average is wrong there.
- Code that goes to an item calls `selectItem`: `selectionModel()->select()` leaves the current item as it was,
  and the actions work on that one.
- Results go in a table with the tree's columns and where each item was found, never as lines of prose.
- Every table and list has Copy and Copy all. A single click navigates in a table that only navigates.
- After an operation that adds items, the tree goes to them (each expanded, the first selected).
- Docks of one tab group overlap: context menus check `isVisible()`.
- A new dock raises the `saveState`/`restoreState` version, or a saved layout leaves it untabbed.
- `init()` runs for every image opened: connects of widgets that outlive it go in the constructor.
- An action that parses again keeps the bytes it parsed: `currentPath` is set only after a successful parse.
- Try the window without an image after one was open, and after a failed parse (an FFS run with no volume fails): a
  proxy model without a source still has to give its number of columns, or the header forgets the widths, and no
  menu action may use an object that doesn't exist then.
- What an action computes is a function in `common/` with a test. The window only shows it.

## Actions and menus

- Something run on the opened image is an entry of the Action menu, not a View toggle or a setting. It joins the
  group it belongs to: a separator divides groups, and no single entry is one.
- A new action is disabled in `UEFITool::init()`, which runs before every parse, and enabled only when there is
  something to act on. An entry ends in "..." only if it opens a window. Both menus that show an action come from
  one list. Menu texts built from data double their ampersands.
- Every entry has a letter of its own in its menu (the one after `&`), and a shortcut of its own. The shortcut
  joins the family of its group (Ctrl+Shift for the variants of an action), and is none that a system keeps for
  itself, such as Ctrl+H on macOS. lint reports what is missing or shared, and `sweep keys` in a scenario tries
  each key.
- An action in a menu that can be gray loses its shortcut with it. Add it to the window as well, with a scenario
  that presses the key while the menu is gray.
- No run without a screen shows what Qt does to the native menus of macOS, such as an entry that comes several
  times. After a change of how menus are built, count the entries of `QMenu::toNSMenu()` in a native run.
- Exports use a save dialog per item (`QFileDialog::getSaveFileName`), not a folder picker.

## Recipes

- **A new Qt class:** the static Qt of the release builds is made without many of them, such as `QTreeWidget` and
  `QTextBrowser`, and the Qt of this computer has them all. Before the commit, run
  `harness.py platforms --tree --only JOB` for `build_release_macos` and the release jobs of Windows.
- `QMessageBox::about` doesn't wait on macOS, so `gui-probe` doesn't see it. It sees a `QDialog`.
- A `QTableWidget` filled while shown keeps its last column narrow after `resizeColumnsToContents`; toggle
  `setStretchLastSection(false)` and back after sizing.
- A change of `uefitool.ui` or a new source needs `harness.py build --only root` before `lint`, which reports
  members that don't exist otherwise.
- The tests of the text search (`UEFITool/ffsfinder.*`) are in the Qt builds: `harness.py unit --only qt`.

## The builder's part of the window

`imagechanger.*` has the session of the opened image, and tries changes in a thread while the window goes on. The
view shows `changedtreemodel.*`: the engine's tree with marks and with lines for new items. So code of the window
asks `currentItem()` for the selected item, and never the view. `builderpanel.*` is the Builder tab, and
`uefitool_changes.cpp` has the actions, the questions and the saving. The engine's side is in `builder.md`.

## Another version of Qt

- Link `scripts/gui_probe.cpp` against each build and compare its pictures byte by byte. A static Qt needs a source
  with `Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)` and `libqoffscreen.a`, and crashes offscreen when it has no
  Fusion style.
- Look at the start of the released program too, on Windows 11 as well. A style that is set after the widgets exist
  can leave traces of the one before.

## Icons and screenshots

- A picture comes with its original (SVG), and the files of the program are drawn from that one. Look at an icon at
  16 pixels on a light, a dark and a selected row.
- A macOS screenshot holds the display's color profile and a comment with metadata. Keep the pixels and drop every
  chunk but IHDR, IDAT and IEND: a conversion of the colors shifts them.
