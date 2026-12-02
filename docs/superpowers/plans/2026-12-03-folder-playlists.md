# Folder Playlists and Per-Playlist Bookmarks Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Strawberry playlists remember the folders they were filled from, refresh from them without disturbing hand-made order, drop missing files during playback, and each keeps one persistent bookmark (track + position).

**Architecture:** Two new pure units carry the logic that matters most and are unit-tested in isolation: `FolderPlaylistMerge` (neighbour rule, rename matching, final order) and `FolderScanner` (recursive scan, reachability, folder-list normalisation). `Playlist` owns folders and the bookmark and applies merges; `PlaylistBackend` persists them in new `playlists` columns added by schema upgrade 32; `Player` drives bookmark saving/resume and the missing-file rule; `PlaylistTabBar` exposes Refresh, Folders… and double-click-to-play.

**Tech Stack:** C++20, Qt 6 (≥ 6.4), CMake, SQLite via QtSql, GStreamer, GoogleTest/GMock.

**Spec:** `docs/superpowers/specs/2026-12-02-folder-playlists-design.md` (approved). Read it before every task; goal numbers below refer to it.

## Global Constraints

- No comments of any kind in code (owner rule). Names must carry the meaning.
- Format changed C++ files with the repo's `.clang-format`.
- Commit messages: `ClassName: short explanation` (no trailing period); omit the class name when several classes change.
- Schema version becomes `32`; new columns live on `playlists` only.
- Folder file filter: `Song::kAcceptedExtensions`, case-insensitive; skip any file whose name starts with `.` (covers `.DS_Store` and AppleDouble `._name.mp3`).
- File dates are `Song::mtime()` units: seconds since epoch (`QFileInfo::lastModified().toSecsSinceEpoch()`). Ties are broken by URL string ascending.
- Bookmark position is stored in milliseconds; periodic save interval is `5000` ms, only while playing and only when the value changed.
- All database writes from the GUI thread go through queued `...Async` methods on `PlaylistBackend` (pattern: `SavePlaylistLastPlayedAsync`).
- Folder scanning never runs on the GUI thread.
- Every build/test command runs from `/Users/oleksii/Projects/personal/strawberry` with the build dir `build/` produced in Task 1.

## Review Focus

1. A remembered folder on an unplugged drive, an unmounted share, or a folder macOS privacy blocks: Refresh and playback must remove nothing and must report the folder (tests: Task 5 `RefreshSkipsUnreachableFolder`, Task 8 `UnreachableFolderStopsWithoutRemoving`).
2. Many files copied in one go share the same mtime second: order must be deterministic by path, both on first add and on later refresh (test: Task 3 `EqualMtimeOrderedByUrl`).
3. macOS junk files inside folders (`.DS_Store`, `._track.mp3` from exFAT/FAT drives, `cover.jpg`) must never become playlist items (test: Task 4 `ScanSkipsHiddenAndUnsupported`).
4. Refresh while the playlist is playing: the playing item must stay current and keep playing even when items before it are removed or inserted (test: Task 5 `RefreshKeepsCurrentItemPlaying`).
5. A folder with thousands of files: Refresh must not freeze the window; the scan result is applied in one model update (test: Task 5 `RefreshAppliesInSingleReorder` plus manual check in Task 10).

---

### Task 1: Baseline build and test run

**Files:**
- Create: `FORK.md`

**Interfaces:**
- Produces: a configured `build/` directory; `cmake --build build` builds `strawberry.app`; `cmake --build build --target build_tests` builds test binaries.

- [ ] **Step 1: Obtain dependencies.** Try Strawberry CI's macOS dependency bundle first: read the macOS job in `.github/workflows/build.yaml` (around lines 1318–1440) for the download URL of `strawberry-macos-dependencies` for `arm64` release and the env vars it sets (`PKG_CONFIG_PATH`, `CMAKE_PREFIX_PATH`, `ICU_ROOT`, install prefix `/opt/strawberry_macos_arm64_release`). Installing into `/opt` needs `sudo`; if `sudo` is not available non-interactively, stop and ask the owner to run the extraction command. If the bundle is not publicly downloadable, fall back to Homebrew: `brew install cmake ninja qt gstreamer taglib boost protobuf fftw chromaprint libcdio uchardet kdsingleapplication googletest` (adjust names to what `brew info` resolves) and set `CMAKE_PREFIX_PATH="$(brew --prefix qt);$(brew --prefix)"`.
- [ ] **Step 2: Configure.**
  Run: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DENABLE_SPARKLE=OFF -DENABLE_QTSPARKLE=OFF -DENABLE_SPOTIFY=OFF -DENABLE_TIDAL=OFF -DENABLE_QOBUZ=OFF -DENABLE_DISCORD_RPC=OFF -DENABLE_GPOD=OFF -DENABLE_MTP=OFF`
  Expected: `-- Configuring done` and `-- Generating done`, GTest found (tests enabled).
- [ ] **Step 3: Build app and tests.**
  Run: `cmake --build build && cmake --build build --target build_tests`
  Expected: exit 0; `build/strawberry.app` exists.
- [ ] **Step 4: Run the existing playlist-related tests.**
  Run: `cd build && ctest -R "playlist|player|database" --output-on-failure`
  Expected: all pass. Record any test that already fails on the untouched tree in `FORK.md` under "Known baseline failures" so later tasks do not chase them.
- [ ] **Step 5: Launch the app once** with `open build/strawberry.app` and confirm it plays a local file. Note in `FORK.md` the exact dependency route used and the configure command.
- [ ] **Step 6: Commit** `FORK.md` with message `Add fork notes with macOS build instructions`.

### Task 2: Schema 32 and backend persistence

**Files:**
- Create: `data/schema/schema-32.sql`
- Modify: `data/schema/schema.sql` (playlists table, version insert at line 7), `data/data.qrc` (~line 25), `src/core/database.cpp:55`, `src/playlist/playlistbackend.h`, `src/playlist/playlistbackend.cpp` (queries at :134, :164; add new save methods next to `SavePlaylistLastPlayed` :496-515)
- Modify: `FORK.md` (renumber procedure)
- Test: `tests/src/playlistbackend_test.cpp`, `tests/src/database_test.cpp`

**Interfaces:**
- Produces, columns on `playlists`: `folders TEXT NOT NULL DEFAULT ''` (JSON array of absolute folder paths, `''` = none), `bookmark_url TEXT NOT NULL DEFAULT ''`, `bookmark_beginning_nanosec INTEGER NOT NULL DEFAULT 0`, `bookmark_position_ms INTEGER NOT NULL DEFAULT -1` (`-1` = no bookmark).
- Produces, in `PlaylistBackend::Playlist`: `QStringList folders; QUrl bookmark_url; qint64 bookmark_beginning_nanosec = 0; qint64 bookmark_position_ms = -1;`
- Produces: `void PlaylistBackend::SavePlaylistFoldersAsync(const int playlist_id, const QStringList &folders);` with slot `SavePlaylistFolders(const int, const QStringList&)`.
- Produces: `void PlaylistBackend::SavePlaylistBookmarkAsync(const int playlist_id, const QUrl &url, const qint64 beginning_nanosec, const qint64 position_ms);` with slot `SavePlaylistBookmark(...)` (same parameters). An empty `url` with `position_ms == -1` clears the bookmark.

- [ ] **Step 1: Write failing tests** in `playlistbackend_test.cpp`:
  - `TEST_F(PlaylistBackendTest, FoldersRoundTrip)`: create playlist, `SavePlaylistFolders(id, {"/a/b", "/c d/é"})`, `GetPlaylist(id).folders == QStringList{"/a/b", "/c d/é"}`.
  - `TEST_F(PlaylistBackendTest, BookmarkRoundTrip)`: save `(QUrl::fromLocalFile("/x/1.mp3"), 0, 123456)`; `GetPlaylist(id)` returns the same url, `0`, `123456`; then save `(QUrl(), 0, -1)` and expect empty url and `-1`.
  - `TEST_F(PlaylistBackendTest, NewPlaylistHasNoFoldersOrBookmark)`: `folders.isEmpty()`, `bookmark_url.isEmpty()`, `bookmark_position_ms == -1`.
  - `TEST_F(PlaylistBackendTest, GetAllPlaylistsReturnsFoldersAndBookmark)`: values visible through `GetAllOpenPlaylists()` too.
  In `database_test.cpp`, extend or add a test asserting the fresh schema version is `32` (follow how the file checks the current version).
- [ ] **Step 2: Run** `cmake --build build --target playlistbackend_test database_test && ./build/tests/playlistbackend_test && ./build/tests/database_test` — expected FAIL (compile errors for missing members).
- [ ] **Step 3: Implement.** `schema-32.sql` mirrors `schema-31.sql` style: four `ALTER TABLE playlists ADD COLUMN ...;` statements separated by blank lines, then `UPDATE schema_version SET version=32;`. Add the same columns to the `CREATE TABLE playlists` in `schema.sql` and change its version insert to 32. List `schema/schema-32.sql` in `data/data.qrc`. Set `Database::kSchemaVersion = 32`. Read/write the columns in both SELECTs and the new slots; encode folders with `QJsonDocument(QJsonArray::fromStringList(folders)).toJson(QJsonDocument::Compact)`.
- [ ] **Step 4: Run** the two test binaries — expected PASS. Also run `./build/tests/playlist_test` and `./build/tests/playlistmanager_test` — expected PASS (no regressions).
- [ ] **Step 5: Document** in `FORK.md` under "Upstream merges": when upstream adds its own `schema-32.sql`, rename ours to the next free number N, update `kSchemaVersion`, `schema.sql` version insert and `data.qrc`, and make our file's `ALTER TABLE` statements tolerate an existing database already at our old 32 (an installed fork DB will report 32 while lacking upstream's 32 changes — the merge must ship a migration that applies upstream's 32 changes to such DBs). State this risk plainly.
- [ ] **Step 6: Commit** `PlaylistBackend: Store playlist folders and bookmark`.

### Task 3: Merge logic (pure)

**Files:**
- Create: `src/playlist/folderplaylistmerge.h`, `src/playlist/folderplaylistmerge.cpp`
- Modify: `src/CMakeLists.txt` or root `CMakeLists.txt` source list (where `src/playlist/playlist.cpp` is listed), `tests/CMakeLists.txt`
- Test: `tests/src/folderplaylistmerge_test.cpp` (`add_test_file(src/folderplaylistmerge_test.cpp false)`)

**Interfaces:**
- Produces, namespace `FolderPlaylistMerge`:
  - `struct FileEntry { QUrl url; qint64 size = 0; qint64 mtime = 0; };`
  - `enum class FileState { Present, Missing, Unreachable };`
  - `struct Result { QList<FileEntry> order; QList<QUrl> removed; QList<QPair<QUrl, QUrl>> renamed; QList<QUrl> added; };`
  - `qsizetype InsertionIndex(const QList<qint64> &mtimes_in_order, const qint64 new_mtime);` — index in the current list at which a new file is inserted.
  - `Result Merge(const QList<FileEntry> &existing_in_order, const QList<FileEntry> &scanned, const std::function<FileState(const QUrl&)> &state_of_unscanned);`

Rules `Merge` must implement (spec goals 4, 5, 8):
- Existing items whose URL is in `scanned` keep their position and their recorded `mtime` (not the scanned one).
- Existing items not in `scanned`: `state_of_unscanned(url)`; `Present` and `Unreachable` keep their position; `Missing` becomes a removal candidate.
- Rename: a removal candidate and a new scanned file with equal `size` and `mtime` are paired only if each has exactly one such counterpart; the pair keeps the old position with the new URL and appears in `renamed` (old, new). Ambiguous matches fall back to remove + add.
- Remaining new files are inserted in ascending `(mtime, url)` order, each via `InsertionIndex` against the list as it stands after previous insertions and after removals.

`InsertionIndex` algorithm (the spec's neighbour rule):

```
best_older = index of the item with the greatest mtime <= new_mtime (latest such index on ties)
if best_older exists: return best_older + 1
best_newer = index of the item with the smallest mtime > new_mtime (earliest such index on ties)
if best_newer exists: return best_newer
return size
```

- [ ] **Step 1: Write failing tests** in `folderplaylistmerge_test.cpp` (URLs `file:///m/<name>.mp3`, size 100 unless stated):
  - `SpecExampleBetween`: existing in hand order `D(40) A(10) B(20) C(30)` (mtimes in parentheses), scanned all four plus `E(25)`; expect order `D A B E C`.
  - `SpecExampleNewest`: same existing, new `F(50)`; expect `D F A B C`.
  - `EmptyPlaylistSortsAscending`: existing empty, scanned `c(30) a(10) b(20)`; expect `a b c`.
  - `OlderThanAllGoesBeforeClosestNewer`: existing `B(20) A(10)` (hand order), new `Z(5)`; expect `B Z A`.
  - `SeveralNewOnSameNeighbourKeepAscending`: existing `A(10) B(100)`, new `x(30) y(20)`; expect `A y x B`.
  - `EqualMtimeOrderedByUrl`: existing empty, scanned `b(10) a(10) c(10)`; expect `a b c`; then existing `a b c` + new `aa(10)`; expect `a b c aa`.
  - `MissingRemovedOthersKeepPlace`: existing `C A B` (hand order), `B` not scanned and `Missing`; expect order `C A`, `removed == {B}`.
  - `UnreachableKept`: same with `Unreachable`; expect `C A B`, `removed` empty.
  - `RecordedMtimeWinsOverScanned`: existing `A(10) B(20)`, scanned `A(99) B(20)`, new `N(15)`; expect `A N B`.
  - `RenameKeepsPosition`: existing `C A B`, `B(size 7, mtime 20)` missing, scanned has `B2(size 7, mtime 20)`; expect `C A B2`, `renamed == {(B, B2)}`, `added` empty.
  - `AmbiguousRenameFallsBack`: two missing with size 7 mtime 20 and one new with same; expect both removed and the new one added by the neighbour rule.
- [ ] **Step 2: Run** `cmake --build build --target folderplaylistmerge_test && ./build/tests/folderplaylistmerge_test` — expected FAIL (missing header).
- [ ] **Step 3: Implement** `InsertionIndex` and `Merge` in `folderplaylistmerge.cpp`.
- [ ] **Step 4: Run** the test — expected PASS.
- [ ] **Step 5: Commit** `FolderPlaylistMerge: Add neighbour-rule merge for folder playlists`.

### Task 4: Folder scanning, reachability, folder-list normalisation

**Files:**
- Create: `src/playlist/folderscanner.h`, `src/playlist/folderscanner.cpp`
- Modify: CMake source list, `tests/CMakeLists.txt`
- Test: `tests/src/folderscanner_test.cpp` (`add_test_file(src/folderscanner_test.cpp false)`)

**Interfaces:**
- Consumes: `FolderPlaylistMerge::FileEntry`, `FolderPlaylistMerge::FileState` (Task 3).
- Produces, namespace `FolderScanner`:
  - `bool IsReachable(const QString &folder);` — exists, is a directory, is readable, and listing it succeeds.
  - `QList<FolderPlaylistMerge::FileEntry> Scan(const QString &folder);` — recursive, files only, filters per Global Constraints, `size`/`mtime` from `QFileInfo`, does not follow symlinked directories.
  - `QStringList AddFolder(const QStringList &folders, const QString &added);` — returns the normalised list: cleaned absolute paths; adding a parent removes its descendants; adding a descendant of an existing entry returns the list unchanged; duplicates ignored; insertion order otherwise preserved.
  - `QStringList RemoveFolder(const QStringList &folders, const QString &removed);`
  - `FolderPlaylistMerge::FileState StateOf(const QUrl &url, const QStringList &folders);` — `Present` if the file exists; otherwise `Unreachable` if the containing root (the remembered folder that contains it, else the file's parent directory) is not `IsReachable`; else `Missing`. Non-local URLs return `Present`.

- [ ] **Step 1: Write failing tests** using `QTemporaryDir`, creating files with `QFile` and setting dates with `QFile::setFileTime(..., QFileDevice::FileModificationTime)`:
  - `ScanRecursesAndReadsMtime`: `a.mp3` (t=1000), `sub/b.flac` (t=2000); expect two entries with those mtimes and sizes.
  - `ScanSkipsHiddenAndUnsupported`: `.DS_Store`, `._a.mp3`, `cover.jpg`, `notes.txt`, `.hidden/c.mp3` absent; `A.MP3` present.
  - `IsReachableFalseForMissingAndUnreadable`: missing path → false; directory with permissions `0` → false (restore permissions in teardown).
  - `AddFolderParentReplacesChild`: `AddFolder({"/m/a/b"}, "/m/a") == {"/m/a"}`.
  - `AddFolderChildOfExistingIsNoop`: `AddFolder({"/m/a"}, "/m/a/b") == {"/m/a"}`.
  - `AddFolderNotPrefixSibling`: `AddFolder({"/m/ab"}, "/m/a") == {"/m/ab", "/m/a"}` (string prefix is not ancestry).
  - `StateOfMissingVsUnreachable`: file deleted inside an existing remembered folder → `Missing`; remembered folder itself deleted → `Unreachable`.
- [ ] **Step 2: Run** `cmake --build build --target folderscanner_test && ./build/tests/folderscanner_test` — expected FAIL.
- [ ] **Step 3: Implement** with `QDirIterator(folder, QDir::Files | QDir::Readable | QDir::NoDotAndDotDot, QDirIterator::Subdirectories)`, skipping entries whose path contains a component starting with `.`.
- [ ] **Step 4: Run** — expected PASS.
- [ ] **Step 5: Commit** `FolderScanner: Add recursive scan and folder list handling`.

### Task 5: Playlist folders — remember on add, merge-insert, Refresh, forget on clear

**Files:**
- Modify: `src/playlist/playlist.h`, `src/playlist/playlist.cpp` (`InsertUrls` :1190, `dropMimeData` clear-first branch :1087, `Clear` :2476, restore around `last_played` handling, `Save`/save scheduling :2021-2124)
- Test: `tests/src/playlist_test.cpp`

**Interfaces:**
- Consumes: Task 2 backend API and `PlaylistBackend::Playlist` fields; Task 3 `Merge`; Task 4 `Scan`, `IsReachable`, `AddFolder`, `RemoveFolder`, `StateOf`.
- Produces on `Playlist`:
  - `const QStringList &folders() const;`
  - `void SetFolders(const QStringList &folders);` (persists via `SavePlaylistFoldersAsync`)
  - `void RemoveFolder(const QString &folder);`
  - public slot `void Refresh();`
  - signal `void RefreshFinished(const QStringList &skipped_folders);`
  - Unreachable folders are also reported through the existing `Error(const QString&)` signal with text `Skipped unreachable folder(s): <paths joined by ", ">`.

Behaviour:
- `InsertUrls`: split URLs into local directories and the rest. The rest goes through `SongLoaderInserter` unchanged at `pos`. Each directory is added to `folders_` via `FolderScanner::AddFolder` and persisted; then a merge runs with `scanned = Scan(dir)` for the new directories only and `state_of_unscanned` returning `Present` (adding never removes). The drop position is ignored for directory contents.
- `Refresh`: scan every reachable folder in `folders_` on a worker (`QtConcurrent::run`), collect unreachable ones, then on the GUI thread run `Merge(existing, scanned, StateOf)` where `StateOf` treats items under an unreachable root as `Unreachable`. Apply the result in one step: build new `SongPlaylistItem`s for `added` (song from `Song::InitFromFilePartial` with `set_filesize`/`set_mtime` from the scan entry), update URLs of `renamed` items, remove `removed` items, then one `ReOrderWithoutUndo(final_items)`; afterwards `ReloadItems(rows of added and renamed)` to read tags asynchronously; `ScheduleSave()`; emit `RefreshFinished`. Refresh changes are not undoable: clear the undo stack after applying.
- Existing items' recorded mtime comes from `item->EffectiveMetadata().mtime()`.
- `Clear()` and the `clear_first_` path call `SetFolders({})` before loading.
- On restore, `folders_` is loaded from `PlaylistBackend::Playlist::folders`.

- [ ] **Step 1: Write failing tests** in `playlist_test.cpp` using the existing `PlaylistTest` fixture plus a `QTemporaryDir` with real files and controlled mtimes (copy `:/audio/strawberry.flac` as the file body so tag reads succeed). Use `QSignalSpy` on `RefreshFinished` and wait for it.
  - `AddFolderRemembersAndSortsByMtime`: `InsertUrls({dirUrl})`; wait for rows; `folders() == {dir}`; row URLs in ascending mtime.
  - `AddFolderIgnoresDropPosition`: playlist with one older file at row 0 and a newer file at row 1; insert a folder whose single file is between them with `pos = 0`; file lands at row 1.
  - `RefreshAddsAndRemoves`: after initial add, create a new file and delete another; `Refresh()`; new file at neighbour position, deleted one gone, a hand-moved item still where it was moved.
  - `RefreshSkipsUnreachableFolder`: two folders; rename one folder away on disk; `Refresh()`; none of its items removed; `RefreshFinished` carries that path.
  - `RefreshReaddsHiddenItem`: delete a row via `removeRows` (file still exists); `Refresh()`; item is back at its neighbour position.
  - `RefreshKeepsCurrentItemPlaying`: set current row to item X, delete an earlier file on disk, `Refresh()`; `current_item()` is still X.
  - `RefreshAppliesInSingleReorder`: `QSignalSpy` on `layoutChanged` (or the signal `ReOrderWithoutUndo` emits) shows exactly one emission per refresh.
  - `RenameKeepsPosition`: rename a hand-moved file on disk (same size/mtime preserved via `setFileTime`); `Refresh()`; same row, new URL.
  - `ClearForgetsFolders`: `Clear()` → `folders().isEmpty()`.
- [ ] **Step 2: Run** `cmake --build build --target playlist_test && ./build/tests/playlist_test --gtest_filter='PlaylistTest.*Folder*:PlaylistTest.Refresh*:PlaylistTest.RenameKeepsPosition:PlaylistTest.ClearForgetsFolders'` — expected FAIL.
- [ ] **Step 3: Implement** as described.
- [ ] **Step 4: Run** the filter above, then the whole `./build/tests/playlist_test` — expected PASS.
- [ ] **Step 5: Commit** `Playlist: Remember folders and refresh from them`.

### Task 6: Playlist bookmark model

**Files:**
- Modify: `src/playlist/playlist.h`, `src/playlist/playlist.cpp` (restore, removal paths `RemoveItemsWithoutUndo` :403, `ReOrderWithoutUndo`)
- Test: `tests/src/playlist_test.cpp`

**Interfaces:**
- Consumes: Task 2 `SavePlaylistBookmarkAsync` and `PlaylistBackend::Playlist` bookmark fields.
- Produces on `Playlist`:
  - `bool SetBookmark(const int row, const qint64 position_ms);` — stores URL and beginning of `item_at(row)`; persists only if URL, beginning, or position differ from the stored value, and returns whether a write was queued.
  - `int bookmark_row() const;` — row of the item matching bookmark URL and beginning, `-1` if none.
  - `qint64 bookmark_position_ms() const;` — `-1` if none.
  - `void ClearBookmark();`

Behaviour: when the bookmarked item is removed by any path, the bookmark moves to the item that took its row (the next item) at `0`; if it was the last item, to the new last item at `0`; if the playlist is empty, it is cleared. Renamed items (Task 5) keep the bookmark with the new URL and the same position. Restore loads the bookmark from the backend.

- [ ] **Step 1: Write failing tests**:
  - `BookmarkSurvivesReorder`: bookmark row 2 at 5000; move that item to row 0; `bookmark_row() == 0`, position 5000.
  - `BookmarkMovesToNextOnRemoval`: bookmark row 1 of 3; remove row 1; `bookmark_row() == 1`, position `0`.
  - `BookmarkMovesToPreviousWhenLastRemoved`: bookmark last row; remove it; `bookmark_row() == rowCount() - 1`, position `0`.
  - `BookmarkClearedWhenEmpty`: remove all; `bookmark_row() == -1`, `bookmark_position_ms() == -1`.
  - `BookmarkFollowsRename`: (reuse Task 5 rename setup) bookmark on the renamed file keeps position.
  - `BookmarkPersistsAcrossRestore`: set bookmark, wait for save, construct a new `Playlist` with the same id and restore; same row and position.
- [ ] **Step 2: Run** the new tests — expected FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the new tests and full `playlist_test` — expected PASS.
- [ ] **Step 5: Commit** `Playlist: Add per-playlist bookmark`.

### Task 7: Player bookmark saving and resume

**Files:**
- Modify: `src/core/player.h`, `src/core/player.cpp` (`PlayPause` :601-636, `PlayAt` :846-950, `Pause`, `Stop`, `ResumePlayback` :263-295, `SavePlaybackStatus` :220-235), `src/core/mainwindow.cpp` (`PlaylistDoubleClick` ~:1817, quit path ~:1470), `src/playlist/playlistmanager.h/.cpp` (`SetActivePlaylist` :621)
- Create: `src/core/macsleepnotifier.h`, `src/core/macsleepnotifier.mm`
- Modify: root `CMakeLists.txt` Apple source list (~:1373)
- Test: `tests/src/player_test.cpp`

**Interfaces:**
- Consumes: Task 6 `SetBookmark`, `bookmark_row`, `bookmark_position_ms`.
- Produces on `Player`:
  - public slot `void SaveBookmark();` — writes the active playlist's bookmark from the current item row and `engine_->position_nanosec() / 1000000`.
  - public slot `void PlayPlaylistFromBookmark(const int playlist_id);` — no-op if that playlist is already active and the engine is Playing or Paused; otherwise saves the current bookmark, sets the playlist active and current, and plays `bookmark_row()` at the bookmark offset (fallback: current row, then `last_played_row()`, then 0, offset 0).
  - private `QTimer *bookmark_timer_` with interval `5000`, running only in the Playing state, firing `SaveBookmark()`.
- Produces: `class MacSleepNotifier : public QObject` with signal `void AboutToSleep();`, observing `NSWorkspaceWillSleepNotification`; created in `Player::Init()` under `#ifdef Q_OS_MACOS` and connected to `SaveBookmark()`.

Behaviour:
- `SaveBookmark()` is called on pause, stop, before `PlayAt` switches item, from `PlaylistManager::SetActivePlaylist` before the active playlist changes (save the old one), and from `SavePlaybackStatus()` at quit.
- When a track ends and the next begins, the bookmark becomes the next row at `0` (covered by `PlayAt` calling `SetBookmark(new_row, offset_ms)`).
- When the last track ends and playback stops, the bookmark stays on the last row at `0`.
- `PlayPause` idle branch: start from `bookmark_row()` with offset `bookmark_position_ms()` when a bookmark exists.
- `MainWindow::PlaylistDoubleClick` `Play` case: offset is the bookmark position when the clicked row equals `bookmark_row()` of that playlist, else `0`.
- `ResumePlayback` on startup uses the playlist's bookmark instead of `Player/playback_position`.

- [ ] **Step 1: Write failing tests** in `player_test.cpp` with the existing `PlayerTest` fixture and its fake engine:
  - `PauseSavesBookmark`: play row 1, fake engine position 42 s, `Pause()`; active playlist `bookmark_row() == 1`, `bookmark_position_ms() == 42000`.
  - `PeriodicSaveOnlyWhilePlaying`: advance the timer (`QTest::qWait(5100)` or trigger the timer directly) while playing → saved; while paused with unchanged position, calling `SaveBookmark()` again leaves the active playlist's `SetBookmark` returning `false` (no write queued).
  - `PlayFromIdleResumesBookmark`: bookmark row 2 at 30000; `PlayPause()` from Idle; engine asked to play row 2 with offset `30000 * 1000000` ns.
  - `PlayPlaylistFromBookmarkSwitchesAndSavesOld`: playlist A playing row 0 at 10 s; `PlayPlaylistFromBookmark(B)`; A's bookmark `(0, 10000)`; B active, playing its bookmark.
  - `PlayPlaylistFromBookmarkNoopWhenAlreadyActive`.
  - `TrackEndMovesBookmarkToNextAtZero`.
- [ ] **Step 2: Run** `cmake --build build --target player_test && ./build/tests/player_test` — expected FAIL.
- [ ] **Step 3: Implement**, including `macsleepnotifier.mm` (register an observer on `[[NSWorkspace sharedWorkspace] notificationCenter]` in the constructor, remove it in the destructor).
- [ ] **Step 4: Run** `player_test`, `playlist_test`, `playlistmanager_test` — expected PASS.
- [ ] **Step 5: Commit** `Player: Save and resume per-playlist bookmarks`.

### Task 8: Missing file on track change

**Files:**
- Modify: `src/core/player.cpp` (`PlayAt` :846-950, `InvalidSongRequested` :1159-1180, `TrackAboutToEnd` preload path), `src/playlist/playlist.h/.cpp`
- Test: `tests/src/player_test.cpp`

**Interfaces:**
- Consumes: Task 4 `FolderScanner::StateOf`; Task 5 `Playlist::folders()`; Task 6 bookmark repair.
- Produces on `Playlist`: `FolderPlaylistMerge::FileState FileStateAt(const int row) const;` (uses `StateOf` with this playlist's folders; non-local URLs `Present`).

Behaviour:
- Before starting a local item in `PlayAt`: `Missing` → remove that row without undo and continue with the item that now follows in playback order (respecting shuffle/repeat via `next_row`), using the same direction as the requested change (Previous goes backwards); `Unreachable` → `Stop()` and emit the player's error with `Can't reach <folder>; nothing was removed`.
- `InvalidSongRequested` for a local URL applies the same check (covers files that vanish between check and open); greying-out is not applied when the file is `Missing`.
- Preloading the next track skips a `Missing` or `Unreachable` next item (the check at `PlayAt` handles it when it becomes current).
- Removals here clear nothing else from the undo stack and do not push undo commands.
- Guard: at most `rowCount()` consecutive removals per request.

- [ ] **Step 1: Write failing tests**:
  - `MissingNextIsRemovedAndSkipped`: rows a, b, c with b deleted on disk; play a, `Next()`; row count 2 and engine playing c.
  - `MissingCurrentOnResumeIsRemoved`: bookmark on a deleted file; `PlayPause()` from Idle; it is removed and the next one plays from 0.
  - `UnreachableFolderStopsWithoutRemoving`: remembered folder renamed away; `Next()`; row count unchanged, engine stopped, error emitted.
  - `AllMissingStopsCleanly`: every file deleted; `Next()`; playlist empty, engine stopped, no infinite loop.
- [ ] **Step 2: Run** `./build/tests/player_test` — expected FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** `player_test` and `playlist_test` — expected PASS.
- [ ] **Step 5: Commit** `Player: Remove missing files when changing track`.

### Task 9: Tab bar actions — Refresh, Folders…, double-click to play

**Files:**
- Modify: `src/playlist/playlisttabbar.h`, `src/playlist/playlisttabbar.cpp` (menu :85-108, `contextMenuEvent` :127-141, `mouseDoubleClickEvent` :164-185), `src/playlist/playlistcontainer.cpp` (wiring), `src/core/mainwindow.cpp` (connect play request to `Player::PlayPlaylistFromBookmark`, show `Playlist::Error`/`RefreshFinished` skips via the existing error dialog)
- Create: `src/playlist/playlistfoldersdialog.h`, `src/playlist/playlistfoldersdialog.cpp`
- Modify: CMake source list
- Test: `tests/src/playlisttabbar_test.cpp`

**Interfaces:**
- Consumes: Task 5 `Refresh()`, `folders()`, `RemoveFolder()`; Task 7 `PlayPlaylistFromBookmark(int)`.
- Produces on `PlaylistTabBar`: signals `void RefreshRequested(const int id);`, `void FoldersRequested(const int id);`, `void PlayRequested(const int id);`.
- Produces: `class PlaylistFoldersDialog : public QDialog` — constructor `(Playlist *playlist, QWidget *parent)`; a list of `playlist->folders()`, a "Remove" button acting on the selection via `RemoveFolder`, a "Close" button. Window title `Folders`.

Behaviour: menu entries "Refresh" and "Folders…" are added after "Rename…"; both are enabled only when the right-clicked playlist has at least one folder. Double-click on a tab emits `PlayRequested` (no rename editor); double-click on empty bar area still creates a new playlist.

- [ ] **Step 1: Write failing tests** in `playlisttabbar_test.cpp`:
  - `DoubleClickTabEmitsPlayRequested`: `QTest::mouseDClick` on tab 1's rect centre → `PlayRequested` with tab 1's id; rename editor not visible.
  - `DoubleClickEmptyAreaCreatesPlaylist` (existing behaviour preserved).
  - `RefreshActionDisabledWithoutFolders` / `RefreshActionEmitsRefreshRequested`.
- [ ] **Step 2: Run** `cmake --build build --target playlisttabbar_test && ./build/tests/playlisttabbar_test` — expected FAIL.
- [ ] **Step 3: Implement** the tab bar changes, dialog, and wiring.
- [ ] **Step 4: Run** `playlisttabbar_test` — expected PASS.
- [ ] **Step 5: Commit** `PlaylistTabBar: Add refresh, folders and play actions`.

### Task 10: Full verification, package, install

**Files:**
- Modify: `FORK.md` (install steps)

- [ ] **Step 1: Run the whole suite.** `cd build && ctest --output-on-failure` — expected: all pass except failures recorded as baseline in Task 1.
- [ ] **Step 2: Build the bundle** with the route from Task 1 (`cmake --build build`, then the DMG/bundle target from `cmake/Dmg.cmake` if the dependency bundle route was used, or `macdeployqt build/strawberry.app` plus copying GStreamer plugins for the Homebrew route). Ad-hoc sign: `codesign --force --deep -s - build/strawberry.app`.
- [ ] **Step 3: Manual acceptance on the owner's Mac**, with a scratch copy of a real folder:
  1. Drop a folder on the empty tab bar → new tab named after it, oldest file first.
  2. Drag one item to the top; add a new file in the folder; Refresh → new file next to its closest older file, the moved item untouched.
  3. Delete a file on disk; Refresh → gone. Delete a row in the playlist; Refresh → back.
  4. Play 40 s, quit, relaunch, double-click the tab → resumes at ~40 s. Repeat with a second playlist and switch between them.
  5. Delete the next file on disk while playing; let the track end → the missing one disappears, the following plays.
  6. Put a folder on a USB stick, add it, eject the stick, Refresh and press Next → nothing removed, message shown.
  7. Add a folder with ≥ 2000 files; Refresh → window stays responsive.
- [ ] **Step 4: Install.** Back up the database first: `cp ~/Library/Application\ Support/strawberry/strawberry/strawberry.db{,.bak}` (verify the real path from `Database` first-run log). Copy the app to `/Applications/Strawberry.app`.
- [ ] **Step 5: Commit** `FORK.md` update `Document fork install steps`.
