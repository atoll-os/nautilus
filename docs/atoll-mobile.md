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
| undo a deletion | works, but the message cuts the text |
| go back | a small button; no swipe from the edge |

## What changes in a narrow window

| Change | Second way |
| --- | --- |
| A tap opens a file or folder | Enter; a mouse still clicks twice |
| A long press selects a file and starts selection mode. Dragging on selects a range and scrolls at the edges; a tap adds or removes a file | "Select Items" in the menu |
| The header shows the number of files, with Cancel and Select All | Escape, Ctrl+A |
| A bar at the bottom has Share, Copy, Move, Trash and More; in the trash Restore, Delete and More | the shortcuts |
| More is the context menu as a sheet with high rows, without what the bar has | right click, menu key |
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

Copy and Move ask for a folder, as "Copy to…" and "Move to…" did before; the clipboard is in More. Trash can be undone,
and deleting from the trash asks first: nothing deletes files faster than before.

The gesture belongs to the file that was touched, not to its place on the screen. If files change while the finger is
down, the range stays with the files it had, and a tap on a place where another file is by now does nothing.

## Left out

- **A share sheet with apps.** There is no portal for it. Share offers e-mail (if there is a mail app), another app and
  the clipboard.
- **Dragging files by touch.** In a narrow window there is hardly a place to drop them, and dragging selects.

## Known limits

- Held sideways, a phone gets the layout for wide windows, with its double tap.
- At 150 % text size a long word in the bar gets smaller, down to 70 %, so that it still fits.
- A long press no longer opens the context menu of a file in a narrow window; it is in More.
- The header's buttons are 34 px, as everywhere in Files.
- The menu "⋮" is still a popover.
