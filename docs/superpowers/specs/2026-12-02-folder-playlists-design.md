# Folder playlists and per-playlist bookmarks — design

Personal fork of Strawberry (branch `folder-playlists`), built for one Mac (Apple Silicon, macOS 26). Not intended for upstream.

## Intent

The owner listens to folders of audio files and wants each playlist to behave like a bookmarked reading list:

- a playlist follows one or more folders on disk (recursively), ordered by file date modified, oldest first;
- the owner can fix the order by hand with drag-and-drop, and that hand order must survive refreshes;
- a refresh picks up new files and drops deleted ones without scrambling anything else;
- every playlist remembers where the owner stopped (one track and a position inside it), so any playlist can be resumed later, including after quitting the app or rebooting.

Success: the owner can switch between several folder playlists for weeks, refreshing as folders grow, and every playlist always resumes at the exact spot they left it.

## Goals

1. Folder memory, implicit in the existing UI. Whenever a folder is added to a playlist through any existing route, the playlist remembers that folder path. A playlist can remember several folders. Routes:
   - Music menu → Add folder…
   - dropping a folder (from Finder or the Files panel) on the empty area of the tab bar (creates a new playlist; existing behaviour)
   - dropping a folder into the track list of an existing playlist
   - Files panel → "Open in new playlist" / append actions on a folder
2. Date ordering. Files coming from a folder are ordered by file date modified (`mtime`), oldest first. All files from all folders and subfolders are interleaved by date; no grouping by subfolder.
3. Manual order. Drag-and-drop reordering keeps working as today and is persisted.
4. Refresh. A "Refresh" action on the playlist tab context menu rescans all remembered folders of that playlist:
   - new files are inserted using the neighbour rule (below);
   - files that no longer exist on disk are removed (this applies to every item in the playlist, including files added individually, not just folder files);
   - every other item keeps its current position, including files whose mtime changed since they were added.
5. Neighbour rule (used by refresh and by adding a folder to a non-empty playlist). Files are placed by mtime, or by the column of the header's sort indicator when the playlist's order matches that column better than it matches mtime (owner decision; the indicator is shared by all tabs). The playlist's direction is that of its longest run of items in that order (on a tie, the indicator's direction). Items outside that run were moved by hand and are ignored (owner decision). In oldest-first terms, each new file goes directly after the newest run item with an older-or-equal mtime; if it is at least as new as the whole run it goes to the end of the playlist, and if it is older than the whole run it goes to the start. Newest-first is the mirror image. Example: `D A B C` (D moved to top by hand, dates A=1 B=2 C=3 D=4), new E with date 2.5 → `D A B E C`; new F with date 5 → after C, at the end.
   - Owner decision: when a folder is dropped at a specific row, the drop position is ignored and the neighbour rule is applied, so the result equals what a later refresh would produce.
6. Mirroring. A playlist mirrors its folders. Deleting a track from the playlist while the file still exists on disk only hides it until the next refresh, which re-adds it (owner decision). To permanently exclude a file the owner deletes or moves it on disk.
   - Owner decision: Clear playlist, and any add action that replaces the playlist's contents, also forget the playlist's remembered folders.
7. Missing file on advance. When playback moves to a track (auto-advance, Next, double-click, resume) and the file does not exist, that item is removed from the playlist and playback continues with the following item. No greying-out. Applies to all playlists.
   - Owner decision, reachability guard: a file is only treated as deleted when the folder that should contain it is reachable (its remembered folder root, or for individually added files its parent directory, exists and is readable). If that folder or its volume is missing or unreadable (unplugged drive, unmounted share, macOS privacy permission denied), nothing is removed and playback stops with a visible message instead.
   - The same guard applies to Refresh: an unreachable remembered folder is skipped (none of its items are removed) and the owner is told which folder was skipped.
8. Renames and moves. Owner decision: during refresh, an item whose file disappeared and a newly found file with the same file size and the same mtime are treated as the same file moved or renamed. The item keeps its position and, if bookmarked, the bookmark (URL updated, position kept). Strawberry already stores `filesize` and `mtime` per playlist item. If several candidates match ambiguously, fall back to remove-and-add.
9. Bookmarks, one per playlist. Each playlist stores exactly one bookmark: the track (identified by file URL, not row index, so it survives reorder and refresh) and the position inside it.
   - Saved roughly every 5 seconds while playing, and on pause, stop, track change, switching to another playlist, and quit.
   - When a track ends and the next one starts, the bookmark moves to the next track at 0.
10. Playback controls (owner decision: keep Strawberry's model).
   - The Play/Pause button always controls the playlist that is currently playing. Selecting another tab only changes what is shown.
   - When nothing is playing, Play starts the viewed playlist from its bookmark (track and position).
   - Double-clicking a playlist tab starts that playlist from its bookmark. If that playlist is already the playing one, nothing changes.
   - Double-clicking a track starts it; if it is the playlist's bookmarked track it resumes at the bookmark position, otherwise from 0.
   - Starting another playlist saves the bookmark of the one that was playing.
11. Restarts. Bookmarks and folder lists are persisted in the database and survive app and system restarts. The existing "Resume playback on start" setting keeps working and resumes the previously playing playlist from its bookmark.

## Non-goals

- Per-file positions or a progress column (owner rejected; one bookmark per playlist only).
- Remembering tracks the owner deleted from the playlist (owner chose mirroring).
- Automatic refresh or file-system watching; refresh is manual (builder's/assistant's call; see "Calls made").
- A new "folder playlist" type or new creation menu items; any playlist can follow folders (owner decision).
- Upstreaming, Windows/Linux builds, signing for distribution.

## Anti-goals (would be a failure even if it technically works)

- Losing a bookmark, or resuming at the wrong track or position.
- Emptying a playlist because its drive or share was temporarily unavailable.
- Refresh moving items the owner placed by hand.
- Existing playlists or the database being damaged by the upgrade.
- Breaking ordinary Strawberry use: regular playlists, the collection, streaming, etc.

## Constraints

- C++20, Qt 6, CMake (as the repo builds today). Follow `.clang-format` and the repo's `CLAUDE.md`.
- Owner rule: no comments in code at all. Code must be self-explanatory.
- Commit style per repo `CLAUDE.md` (`ClassName: short explanation`).
- Database changes go through Strawberry's numbered upgrade mechanism (owner decision), see Approaches.
- Threading: database and tag reading live off the main thread; follow existing async patterns (`PlaylistBackend` async save methods, `SongLoaderInserter`).
- Output: a runnable `strawberry.app` for macOS arm64 that the owner can put in /Applications.

## Approaches considered (storage of folders and bookmarks)

1. **New columns via Strawberry's schema upgrade (#32)** — chosen by the owner. Cleanest code, everything lives with the playlist row. Trade-off: when upstream ships its own schema 32, merging upstream into the fork needs a manual renumber of this migration; doing it wrong can leave the database un-upgradable.
2. Own side table in the same database, created idempotently outside the numbered upgrades. Merge-proof, still one file. Not chosen.
3. Separate settings/JSON file. Simplest, but drifts from the playlists (stale entries after deleting a playlist) and is a poor fit for writing a position every 5 s. Not chosen.

Also rejected: writing a new player from scratch (owner chose Strawberry to keep everything else it does).

## Decided how

- Storage: `data/schema/schema-32.sql` adds columns to `playlists`; `data/schema/schema.sql` gets the same columns and inserts version 32; `data/data.qrc` lists the new file; `Database::kSchemaVersion` becomes 32. Proposed columns (builder may adjust names/types): `folders TEXT` (list of absolute folder paths; encoding is the builder's choice), `bookmark_url TEXT`, `bookmark_position_ms INTEGER`.
- The fork's migration is the only upstream-divergent schema change; document the renumber procedure in the repo (a short note in the spec or a `FORK.md`) so a future upstream merge is safe.
- Build: use Strawberry CI's prebuilt macOS dependency bundle (`.github/workflows/build.yaml`, macOS job) to produce a proper `.app`; fall back to Homebrew dependencies and running from the build tree if the bundle is not obtainable.
- Implementation is split across subagents (owner request).

## Calls made by the assistant (owner can override)

- Oldest first by default. Clicking the Date modified column header still re-sorts once, as today.
- Files considered: only extensions accepted by `Song::kAcceptedExtensions` (what Strawberry already accepts); images, text, etc. ignored.
- mtime source: read with a filesystem stat at scan time rather than waiting for the asynchronous tag read, so ordering is correct immediately.
- Overlapping folders: adding a parent of a remembered folder replaces the child; adding a child of a remembered folder adds nothing new to the list (files are still merged).
- Removing a remembered folder: tab context menu → "Folders…" shows the list with a remove button. Removing a folder keeps its tracks in the playlist; they just stop being refreshed (missing ones are still removed by refresh).
- Refresh lives in the tab context menu ("Refresh"). The playlists side panel is unchanged.
- Double-click on a tab no longer renames; rename stays in the tab context menu.
- Bookmark on a removed track: if refresh or the missing-file rule removes the bookmarked track, the bookmark moves to the next item at 0; if it was the last item, to the previous item at 0; if the playlist becomes empty, the bookmark is cleared.
- End of playlist: when the last track finishes, playback stops and the bookmark stays on the last track at 0.
- Missing-file check: an explicit existence check for local files before starting a track, plus handling of the engine's "not found" error as a fallback. Removal of a missing item is not put on the undo stack.
- Bookmark save granularity of ~5 s; position stored in milliseconds.
- Bookmark writes: a single `UPDATE playlists SET bookmark_url, bookmark_position_ms WHERE ROWID` on the database thread through a queued call, same pattern as `PlaylistBackend::SavePlaylistLastPlayedAsync`, so the UI never waits on disk. The periodic save runs only while actually playing and only when the value changed since the last write (nothing is written while paused or stopped). Event saves (pause, stop, track change, playlist switch, quit) cover clean cases; the timer only exists for crashes, force-quit and power loss. Also save when macOS announces system sleep (`NSWorkspaceWillSleepNotification` via a small `.mm` hook), since a sleeping laptop that later loses power would otherwise lose up to one interval.
- Write cost estimate: each autocommit writes a few 4 KB pages plus the rollback journal, about 10–20 KB, so roughly 10–15 MB per hour of playback and on the order of 10–20 GB per year at 4 h a day; negligible against SSD endurance. The database journal mode is left unchanged.
- The neighbour rule compares against the mtime recorded for existing items when they were added, not their current on-disk mtime.
- "Following item" (missing-file rule, bookmark moves) follows Strawberry's own playback order, so shuffle and repeat are respected.
- Tracks split from one file by a cue sheet: the bookmark is identified by file URL plus the track's start offset.
- A playlist without a bookmark falls back to today's behaviour: current row, then last played row, then the first item.
- Double-clicking the tab of the playlist that is already playing or paused changes nothing.
- A drop that mixes folders and loose files: folder contents follow the neighbour rule, loose files go where they were dropped.

## Left to the builder

- Exact class boundaries (likely: `PlaylistBackend` read/write of new columns; `Playlist` holds folders and bookmark and implements the merge/refresh; `Player` drives bookmark saving and resume; `PlaylistTabBar` gets Refresh, Folders…, and double-click-to-play; `SongLoaderInserter`/`Playlist::InsertUrls` path records folders and applies the neighbour rule).
- Make the neighbour rule a pure function with unit tests in `tests/src/` (`add_test_file`), covering the examples above, ties, empty playlists, and many-files-same-neighbour.
- How refresh runs off the main thread and applies its result atomically to the model.
- How the existing global `Player/playback_position` setting and `playlists.last_played` relate to the new bookmark (keep them working or route them through the bookmark), as long as Goals 9–11 hold.
