# Trash

Move files to Trash, restore them, or delete them permanently.

## Move to Trash

Press `Delete` or choose **Move to Trash** to send the selected items to Trash. This also works on search results from different folders: only the selected items move, and the search stays active.

### When a mount refuses Trash

Some mounts may refuse the system Trash service: nested btrfs subvolumes, system-internal mounts, and many NTFS, CIFS, or SMB shares. In those cases, Luciole writes a Trash folder (`.Trash-1000`) directly on that storage, at the mount point or the nearest folder boundary that can reach the item, so nothing is copied. The folder follows the freedesktop Trash layout for per-device Trash (`.Trash-1000` with `files/` and `info/`), with `Path=` recorded relative to that storage boundary. If the storage also rejects that folder, Luciole falls back to copying the item into your personal home Trash: files of 1 GB or less, and folders, are copied as a cancellable job labeled like any move to Trash, and the copy only starts when the home volume has enough free space. Larger files, or a failed copy, ask per item instead: **Keep the Item** leaves that item in place, **Copy to Trash** copies it, and **Delete Permanently** removes it; closing the dialog cancels the whole operation. A source is only removed after its copy completed.

### Network locations

Network locations (`sftp://`, `smb://`, and WebDAV) get the same treatment: the item is renamed into a `.Trash-1000` folder on the server, never downloaded. Browse such a folder, for example `sftp://server/.Trash-1000/files`, and its items offer **Restore** and **Delete Permanently** too. Local and network selections cannot be trashed in one operation; select them separately.

### Seeing staged items

The **Trash** view lists these staged items too: Luciole remembers every `.Trash-1000` folder it writes and merges their contents into the listing. **Restore**, **Delete Permanently**, and **Empty Trash** work on them like on any other trashed item. Trash folders written by other tools are not listed automatically; browse those folders to work on their items.

To find what takes up space before cleaning up, use [Disk Usage](disk-usage.md).

You can also drag files and folders onto **Trash** in Places, including from another Luciole window. Copy-only drags, `Ctrl` copy, `Alt` action choices, and archive extractions are rejected. A failed move never turns into permanent deletion.

> [!NOTE]
> The system Trash view and system Trash handling need the system's Trash service and a session D-Bus connection. Trash folders written on storages are remembered and listed even without them. See [troubleshooting](troubleshooting.md) when Trash does nothing.

## Restore or delete trashed items

In Trash, **Restore** returns the selected items to their original locations and asks about conflicts. **Delete Permanently** removes them for good and follows **Settings → General → Confirm Permanent Deletion**. If a restore would have to cross a boundary that rejects renames, Luciole copies the item and deletes the trashed original only after the copy succeeded; a failed copy asks whether to keep the item in Trash or discard it.

## Empty Trash

**Empty Trash** is a toolbar button whenever Trash is open. It is also in the context menu of the Trash row in Places and of the Trash folder background.

It stays disabled when Trash is empty or unavailable. Hidden contents count. The confirmation shows the measured contents and size, and it always appears.

## Take items out of Trash

To move top-level items to another local folder, drag them onto a folder or a Places destination, or use `Ctrl+X` and `Ctrl+V`. The original folder may be missing.

File Operations reports the move and asks about existing names. For folders you can **Keep Both** or **Skip**; merging and replacing are unavailable. Remote destinations, other file systems, copy and link actions, and single items inside a trashed folder are not supported. These moves cannot be undone.

## Delete permanently

`Shift+Delete` removes the selected native items for good, including folder contents. Symbolic links are removed without touching their targets.

An empty native folder can be deleted even when its permissions are `0000`, provided its parent permits removal. The same applies to a regular file without read or write permission. Nonempty folders need the access required to enter them and remove their contents. Deletion does not change permissions.

By default it asks first. The dialog opens with **Cancel** focused, so `Enter` cancels and `Escape` closes it. `Tab` and `Shift+Tab` cycle the controls, `Left` and `Right` switch between **Cancel** and **Delete**, and **Delete** activates once preparation finishes. Turn off **Settings → General → Confirm Permanent Deletion** to delete at once, including items already in Trash.

> [!WARNING]
> Permanent deletion bypasses Trash and cannot be undone.
