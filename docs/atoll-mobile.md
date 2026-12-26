# Files on a phone

What Atoll changes in GNOME Files 51 for a phone, and why. Measured at 360x780 logical pixels in German, with invented
files; the pictures are on the `media` branch. "Narrow" is upstream's own breakpoint, at which the sidebar folds away.
A wide window stays as it is.

## What gets in the way

Sorted by how much it matters:

| On a phone I want to | Files 51.0.1 |
| --- | --- |
| select several files | impossible by touch; opening one needs a double tap |
| read the names in the list | the name column shows only "…" |
| answer "Replace file?" | the dialog is wider than the screen, Skip is cut off next to Replace |
| copy, move or share a file | a popover with rows of 32 px, no way to share |
| choose a file for another app | the title is missing, a folder needs a double tap, one file only |
| undo a deletion | works, but the message cuts the text: "IMG_2026…" |
| go back | a small button; a swipe from the edge selects files |
| rename a file | a popover at the file, where the keyboard may cover it |
| find what I had open before | in the sidebar, whose button is at the top |

## What changes in a narrow window

| Change | Second way |
| --- | --- |
| A tap opens a file or folder | Enter; a mouse still clicks twice |
| A long press selects a file and starts selection mode. Dragging on selects a range and scrolls at the edges; a tap adds or removes a file | "Select Items" in the menu |
| The header shows the number of files, with Cancel and Select All | Escape, Ctrl+A |
| A bar at the bottom has Share, Copy, Move, Trash and More; in the trash Restore, Delete and More | the shortcuts |
| Every menu is a sheet at the bottom with rows of 50 px: of a file, of the folder ("⋮" and its background), of a folder in the path, of a place in the sidebar, the main menu and the view options | - |
| The main menu leaves out Undo and Redo while there is nothing to undo, and Keyboard Shortcuts | Ctrl+?; the message with Undo |
| The buttons at the top and at the bottom, those of the dialogs and the folders in the path are 44 px to touch and paint what they did before; the places in the sidebar are 44 px high | - |
| The path begins with a whole name instead of in the middle of one. Its start, such as the home folder, is an icon there; the current folder is its name | swipe the path to see the folders before |
| A finger on an empty place scrolls. Before, it drew a rectangle to select files | a long press; a mouse still draws it |
| More is the menu of the file, without what the bar has | right click, menu key |
| The view options have a button of their own; before, it was the 20 px wide half of another | - |
| A swipe from the edge goes back, or ends selection mode. An arrow shows from where on lifting the finger does it. Without anything to go back to, the swipe opens the sidebar | the buttons |
| Recent files have a button in the bottom bar | the sidebar |
| Renaming is a sheet at the bottom, for a bookmark a dialog | - |
| Messages are above the bottom bar, so that it stays usable, and short enough to read next to their button: "Moved to Trash", "Now in “Holiday”" | screen readers hear the whole message |
| The list has one column with size and date below the name | - |
| The dialog about a file that exists has its buttons below each other at the bottom | - |

In the file chooser, which other apps open too:

| Change | Second way |
| --- | --- |
| A bar at the top says what the app wants, and has Cancel | Escape |
| A tap opens a folder. If the app wants one file, a tap on it is the answer; the Select button only shows when a file is selected another way | Enter |
| If the app wants several files, a tap adds or removes one, a long press and dragging selects a range. Folders are never part of it and still open. The button counts: "Open (3)" | Ctrl and Shift with a keyboard |
| When saving, a tap on a file only takes over its name | - |
| Copy, Move and Extract to… ask for the folder here, and end with "Copy", "Move" or "Extract". Before, GTK showed its own dialog, which is wider than a phone | - |
| When a folder is asked for, files are dimmed and a tap on them does nothing | - |

The menus in the chooser are the same sheets. The chooser is a window of its own, so there is never a sheet on a sheet.

Only Files itself got GTK's dialog there. It is what the desktop portal opens to choose a file, so it turns the portal
off for itself (`gxdp_init_gtk`). Other apps with GTK 4 use the portal without any setting and get the chooser above,
also outside of a sandbox.

Copy and Move ask for a folder, as "Copy to…" and "Move to…" did before; the clipboard is in More. Trash can be undone,
and deleting from the trash asks first: nothing deletes files faster than before.

The gesture belongs to the file that was touched, not to its place on the screen. If files change while the finger is
down, the range stays with the files it had, and a tap on a place where another file is by now does nothing.

## The menus and Priel

The sheet is `PrielMenuSheet` of [Priel](https://github.com/atoll-os/priel). Only `src/nautilus-menu-sheet.c` knows
about it, and `src/nautilus-ui-utilities.c` about the class `priel-touch` for the header bars. The search button is in
the title and the path is a widget of Files, which that class doesn't reach, so `style.css` has them. The meson option `priel` is a feature and `auto` by default; without Priel all menus are
popovers, also in a narrow window, and everything else stays.

The width decides, not the pointer: also a right click or the menu key opens a sheet in a narrow window. The
sheet doesn't show shortcuts; they work as before and are listed in "Keyboard Shortcuts". While it is open the
selection stays, and the action runs when it has closed, with the focus back in the view.

## Left out

- **A share sheet with apps.** There is no portal for it. Share offers e-mail (if there is a mail app), another app and
  the clipboard.
- **Dragging files by touch.** In a narrow window there is hardly a place to drop them, and dragging selects.

## Known limits

- Held sideways, a phone gets the layout for wide windows, with its double tap.
- At 150 % text size a long word in the bar gets smaller, down to 70 %, so that it still fits.
- "Open With…" is still GTK's list of apps, with small rows.
- Holding the back button shows the history as a popover.
- A long press no longer opens the context menu of a file in a narrow window; it is in More.
- At 150 % text size a long name in the path is shortened in the middle.
