# Atoll's patches to GNOME Files

`atoll-51` is upstream's [nautilus](https://gitlab.gnome.org/GNOME/nautilus) tag `51.0.1` (the version in Debian sid)
plus the commits below, rebased onto every upstream tag. Every commit is written so that it could go upstream; offering
one there is done by hand, not by an agent.

| Commit | From | State |
| --- | --- | --- |
| file-conflict-dialog: Fit in a narrow window | Atoll | carried |
| list-base: Fit lists to narrow windows and touch | Atoll | carried |
| menu-sheet: Show a menu as a bottom sheet | Atoll | carried |
| window: Add a selection mode for narrow windows | Atoll | carried |
| window-slot: Don't drop the mount lookup twice | Atoll | carried, a bug of upstream's |
| tests: Wait for the bookmarks to be saved | Atoll | carried, a bug of upstream's |
| application: Expect other windows than our own | Atoll | carried |
| file-chooser: Fit in a narrow window and touch | Atoll | carried |
| files-view: Ask for a folder in our own chooser | Atoll | carried |
| menu-sheet: Leave out what the bar has | Atoll | carried |
| window: Shrink long labels in the selection bar | Atoll | carried |
| view-cell: Dim files when choosing a folder | Atoll | carried |
| window: Shorten the messages in narrow windows | Atoll | carried |
| files-view: Rename in a sheet in narrow windows | Atoll | carried |
| window: Swipe back from the edge | Atoll | carried |
| window: Add recent files to the bottom bar | Atoll | carried |
| Update German translation | Atoll | carried |
| docs: Describe Atoll's changes | Atoll | stays here |

What they change and why is in [docs/atoll-mobile.md](docs/atoll-mobile.md).

`meson test` covers the selection by touch, also when files come and go under the finger, the columns of a narrow list,
taps in the file chooser, the folder for "Move to…", the swipe back and renaming (`test-files-view`, `/view/touch`)
and the sheet (`test-menu-sheet`).

## No Priel

[Priel](https://github.com/atoll-os/priel) 0.0.3 has a selection gesture, but not for `GtkColumnView` and `GtkGridView`,
which are the two views of Files, and its selection does not yet survive changes of the model. So the gesture here is
written on GTK alone, and there is no build option for Priel.
