# GUI changes

Read this before changing `UEFITool/`.

- **Launch:** `harness.py gui IMAGE...` starts the root build's GUI detached, with its output in a log. An
  agent's sandbox blocks `open` and gives the binary no window server, so run it outside the sandbox. Don't
  pipe its output into `head`: SIGPIPE ends the app.
- **Show it before committing** a GUI task, and let the user try it.
- **Checklist:**
  - Something run on the opened image is an Action menu item with a separator and a free hotkey, not a View
    toggle or a setting.
  - Results go in a table with the tree's columns and where each item was found, never as lines of prose,
    where a copy of an item reads like a duplicate.
  - Every table and list has Copy and Copy all.
  - After an operation that adds items, the tree goes to them (each expanded, the first selected).
  - A single click navigates in a table that only navigates.
  - Docks of one tab group overlap: context menus check `isVisible()`.
  - A new dock raises the `saveState`/`restoreState` version, or a saved layout leaves it untabbed.
  - `init()` runs for every image opened: connects of widgets that outlive it go in the constructor.
  - An action that parses again keeps the bytes it parsed: `currentPath` is set only after a successful parse.
  - After a failed parse: which docks are enabled, which helper objects exist, and what each context-menu
    action dereferences. Keep a small image that fails the normal parse (an FFS run with no volume) at hand.
  - Text search looks for text; header bytes are found in the Hex and GUID tabs.
- **Recipes:**
  - A `QTableWidget` filled while shown keeps its last column narrow after `resizeColumnsToContents`; toggle
    `setStretchLastSection(false)` and back after sizing.
  - Header-click sorting with a row that stays first: a `QTableWidgetItem` subclass whose `operator<` reads
    the header's sort order, as Qt sorts descending by swapping the operands.
  - Offscreen probing settles such questions in minutes: `QT_QPA_PLATFORM=offscreen` (also for `harness.py
    gui`) with a timeout, a temporary probe block driven by `QTimer::singleShot` steps, and a clean copy of the
    file kept outside the tree to restore. A `QTreeView` on a `TreeModel`, linked against the qt build's
    `libuefitool_common.a` with `-DQT_CORE_LIB`, checks selection; that library has no `QT_GUI_LIB`, so ask
    `model.coverage()` for what hashes cover.

## Actions

- **GUI actions:** exports use a save dialog per item (`QFileDialog::getSaveFileName`), not a folder picker. A
  new action is disabled in `UEFITool::init()`, which runs before every parse, and enabled only when there is
  something to act on. Menu texts built from data double their ampersands. A shortcut joins the family of its
  group (Ctrl+Shift for the variants of an action); lint reports shared access keys and shortcuts. See GUI
  changes for the rest.

## More rules

- A menu entry ends in "..." only if it opens a window.
- A shortcut must not be one of the system's. Both menus that show an action come from one list.
- What an action computes is a function in `common/` with a test. The window only shows it.
- An open window keeps the build it was started from: start it again after a build.
