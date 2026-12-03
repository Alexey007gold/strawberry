# Fork notes

Personal fork of Strawberry Music Player. This file records how to build and test the fork on macOS arm64.

## Dependency route (macOS arm64, Homebrew)

The CI dependency bundle (`strawberry-macos-dependencies`, extracted into `/opt`) was not used because it needs `sudo`. Homebrew was used instead.

Formulas installed explicitly:

```
brew install --yes cmake ninja qt gstreamer taglib uchardet googletest fftw libebur128 libcdio clang-format google-sparsehash
```

Versions at the time of the baseline: cmake 4.5.1, ninja 1.13.2, qt 6.12.1, gstreamer 1.28.9 (bundles all gst plugins), taglib 2.3.2, uchardet 0.0.8, googletest 1.18.0, fftw 3.3.11, libebur128 1.2.6, libcdio 2.4.0, clang-format 23.1.7, google-sparsehash 2.0.4.

Already present and reused: pkgconf, icu4c@79 (keg-only), openssl@3 (keg-only), glib.

Not installed, so these components are switched off: chromaprint (and with it song tracking and tag fetcher), libgpod, libmtp, Sparkle, QtSparkle.

### KDSingleApplication (not in Homebrew)

Built from source into a prefix outside the repo:

```
mkdir -p ~/Projects/personal/strawberry-deps/src && cd ~/Projects/personal/strawberry-deps/src
git clone --depth 1 https://github.com/KDAB/KDSingleApplication
cd KDSingleApplication
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" \
  -DCMAKE_INSTALL_PREFIX=$HOME/Projects/personal/strawberry-deps/prefix \
  -DKDSingleApplication_QT6=ON -DKDSingleApplication_EXAMPLES=OFF -DKDSingleApplication_TESTS=OFF \
  -DBUILD_SHARED_LIBS=OFF -DKDSingleApplication_STATIC=ON
cmake --build build && cmake --install build
```

### System sqlite pkg-config file

Homebrew Qt's sqlite driver links Apple's system `/usr/lib/libsqlite3.dylib`, so Strawberry must link the same library, not Homebrew's keg-only sqlite. The macOS SDK ships no `sqlite3.pc`, so create one in the deps prefix:

```
mkdir -p ~/Projects/personal/strawberry-deps/prefix/lib/pkgconfig
cat > ~/Projects/personal/strawberry-deps/prefix/lib/pkgconfig/sqlite3.pc <<'EOF'
Name: SQLite
Description: macOS system SQLite
Version: 3.51.0
Libs: -lsqlite3
Cflags:
EOF
```

## Configure

Run from the repo root. `CMAKE_PREFIX_PATH` and `PKG_CONFIG_PATH` as environment variables are colon-separated (semicolons are not split by CMake there).

```
B=/opt/homebrew
export DEPS=$HOME/Projects/personal/strawberry-deps/prefix
export ICU_ROOT=$B/opt/icu4c
export PKG_CONFIG_PATH="$DEPS/lib/pkgconfig:$B/opt/icu4c/lib/pkgconfig:$B/opt/openssl@3/lib/pkgconfig:$B/lib/pkgconfig"
export CMAKE_PREFIX_PATH="$B/opt/qt:$DEPS:$B:$B/opt/icu4c:$B/opt/openssl@3"

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DENABLE_SPARKLE=OFF -DENABLE_QTSPARKLE=OFF -DENABLE_SPOTIFY=OFF -DENABLE_TIDAL=OFF -DENABLE_QOBUZ=OFF \
  -DENABLE_DISCORD_RPC=OFF -DENABLE_GPOD=OFF -DENABLE_MTP=OFF \
  -DENABLE_CHROMAPRINT=OFF -DENABLE_SONGTRACKING=OFF -DENABLE_TAGFETCHER=OFF \
  -DQT_SQLITE_SAME_LIBRARY_TEST=1
```

Differences from the stock configure command, and why:

- `-DENABLE_CHROMAPRINT=OFF -DENABLE_SONGTRACKING=OFF -DENABLE_TAGFETCHER=OFF`: chromaprint was skipped to avoid pulling ffmpeg; the two dependent components must be off with it.
- `-DQT_SQLITE_SAME_LIBRARY_TEST=1`: pre-seeds the result of the configure-time probe in `CMakeLists.txt` that registers `sqlite3_auto_extension`. Apple's system libsqlite3 makes that call a no-op ("Process-global auto extensions are not supported on Apple platforms"), so the probe fails even though Qt and Strawberry do link the same library. The source does not call `sqlite3_auto_extension`.

## Build

```
cmake --build build
CPATH=/opt/homebrew/include cmake --build build --target build_tests
```

`CPATH` is needed for the tests only: `gtest/gtest.h` lives in `/opt/homebrew/include`, which is not a default include path, and the test targets do not get the GTest include directory. The app is `build/strawberry.app`.

## Test

```
cd build
ctest -R "playlist|player|database" --output-on-failure
ctest -j4 --timeout 300
```

Baseline on the untouched tree: the playlist/player/database subset (17 tests) passes 17/17. The full suite (115 tests) passes 112/115.

## Known baseline failures

Three tests fail on the untouched tree, deterministically (they also fail when re-run serially). All are unrelated to playlists.

- `fancytabwidget_test`: `FancyTabWidgetTest.BackgroundDrawnAgainWhenBaseColorChanges` (border colour comparison, fancytabwidget_test.cpp:121 and :125)
- `albumcoverloader_test`: `AlbumCoverLoaderTest.RedirectLoopIsLimited` (expected 4 requests, got 5, albumcoverloader_test.cpp:273)
- `groupediconview_test`: `GroupedIconViewTest.LayoutUpdatedWhenRowsRemoved` (visualRect mismatch, groupediconview_test.cpp:82)

## Launch check

`open build/strawberry.app` starts and stays running (verified with `pgrep -x strawberry` after 12 s). Playback of a local file was not verified interactively.

## Package and install (this Mac only)

Run every command in this section from the repo root (`~/Projects/personal/strawberry`), because they use the relative path `build/`. Each block runs in a subshell with `set -e`, so it stops at the first failing command and leaves the interactive shell open.

Route: no `macdeployqt`, no bundled GStreamer. The app is built with `USE_BUNDLE=ON`, but `build/strawberry.app` links Homebrew libraries by absolute `/opt/homebrew` paths, so it runs only on this Mac and only while the Homebrew formulas stay installed (qt, gstreamer, glib, taglib, icu4c@79, openssl, fftw, libebur128, libcdio, uchardet).

Fragility: a `brew upgrade` of qt, gstreamer, glib, icu4c, openssl (or any other linked formula) can break the installed app: dyld errors at launch when a library path or soname changed, or a stale GStreamer registry tied to the old Cellar version. The remedy is the "Update an existing install" block below.

Runtime GStreamer: `GstStartup::SetEnvironment` looks for `Contents/PlugIns/gstreamer` and `Contents/PlugIns/gst-plugin-scanner`. They are absent, so it only logs errors and leaves `GST_PLUGIN_SCANNER` and `GST_PLUGIN_SYSTEM_PATH` unset. Homebrew's libgstreamer then uses its compiled-in plugin path and scanner, and the registry (`gst-registry-<version>-bin` in the database directory) lists plugins from `/opt/homebrew/Cellar/gstreamer/...`. `/opt/homebrew/bin/gst-inspect-1.0` finds `playbin`, `osxaudiosink`, `decodebin`, `flacparse` and `mpegaudioparse`. Actual audio output was not tested.

A `macdeployqt` run with every GStreamer plugin passed as `-executable` did not finish in 10 minutes and was abandoned.

### First install

Only when `/Applications/Strawberry.app` does not exist yet. The database backup comes first and gates the install: the block stops when the backup name is taken (`cp -R` onto an existing directory would nest the copy inside it), when Strawberry is running, or when the backup copy fails.

```
(
  set -e
  SUPPORT="$HOME/Library/Application Support"
  BACKUP="$SUPPORT/strawberry.bak-2026-12-03"
  if test -e /Applications/Strawberry.app; then echo "already installed, use the update block"; exit 1; fi
  if test -e "$BACKUP"; then echo "backup already exists, pick another name"; exit 1; fi
  if pgrep -x strawberry >/dev/null; then echo "quit Strawberry first"; exit 1; fi
  cp -R "$SUPPORT/strawberry" "$BACKUP"
  cmake --build build
  rm -rf /tmp/Strawberry.app.stage
  cp -R build/strawberry.app /tmp/Strawberry.app.stage
  codesign --force --deep -s - /tmp/Strawberry.app.stage
  cp -R /tmp/Strawberry.app.stage /Applications/Strawberry.app
  rm -rf /tmp/Strawberry.app.stage
)
```

### Update an existing install

After pulling or changing the source, or after a `brew upgrade` broke the app. The database is not touched; the backup from the first install stays as it is.

```
(
  set -e
  if ! test -d /Applications/Strawberry.app; then echo "not installed, use the first install block"; exit 1; fi
  if pgrep -x strawberry >/dev/null; then osascript -e 'quit app "strawberry"' || true; fi
  for i in $(seq 1 30); do pgrep -x strawberry >/dev/null || break; sleep 1; done
  if pgrep -x strawberry >/dev/null; then echo "Strawberry is still running, quit it and retry"; exit 1; fi
  cmake --build build
  rm -rf /tmp/Strawberry.app.stage
  cp -R build/strawberry.app /tmp/Strawberry.app.stage
  codesign --force --deep -s - /tmp/Strawberry.app.stage
  rm -rf /Applications/Strawberry.app.old
  mv /Applications/Strawberry.app /Applications/Strawberry.app.old
  cp -R /tmp/Strawberry.app.stage /Applications/Strawberry.app
  rm -rf /Applications/Strawberry.app.old /tmp/Strawberry.app.stage
)
```

If the block stops after the `mv`, the previous app is in `/Applications/Strawberry.app.old`; move it back with `mv /Applications/Strawberry.app.old /Applications/Strawberry.app`.

Check the result: `open /Applications/Strawberry.app`, wait about 10 s, and `pgrep -x strawberry` prints a PID.

The `/tmp/Strawberry.app.stage` staging copy is removed after an install or update.

Quit the app with `osascript -e 'quit app "strawberry"'`. It printed "User cancelled (-128)" once although the app exited, which is why the update block ignores its exit status and waits for the process to go away instead. `pkill -x strawberry` is the manual fallback, but a killed app skips its save on quit.

macOS privacy permissions: every rebuild gets a new ad-hoc signature, and macOS can treat the re-signed app as a different app and drop the access it had to protected folders (Desktop, Documents, Downloads, external and network volumes). Folder playlists in such places then report "Can't reach" (on Next) or "Skipped unreachable folder(s)" (on Refresh) although the files are there. Re-grant access in System Settings → Privacy & Security → Files and Folders (or Full Disk Access) and restart the app. Nothing is removed while access is missing.

Database: `~/Library/Application Support/strawberry/strawberry/strawberry.db`. Backup of the whole directory (made before the first launch of the fork, schema version 31): `~/Library/Application Support/strawberry.bak-2026-12-03`. After the first launch the database reported schema version 32 and the `playlists` table had `folders`, `bookmark_url`, `bookmark_beginning_nanosec` and `bookmark_position_ms`.

### Roll back the database

The backup directory is left in place, nothing is deleted. The block stops when today's `strawberry.migrated-<date>` name is already taken, and it waits until the app has exited before moving the database directory.

```
(
  set -e
  SUPPORT="$HOME/Library/Application Support"
  MIGRATED="$SUPPORT/strawberry.migrated-$(date +%F)"
  if test -e "$MIGRATED"; then echo "$MIGRATED already exists, pick another name"; exit 1; fi
  pkill -x strawberry || true
  for i in $(seq 1 30); do pgrep -x strawberry >/dev/null || break; sleep 1; done
  if pgrep -x strawberry >/dev/null; then echo "Strawberry is still running"; exit 1; fi
  mv "$SUPPORT/strawberry" "$MIGRATED" && cp -R "$SUPPORT/strawberry.bak-2026-12-03" "$SUPPORT/strawberry"
)
```

To go back to stock Strawberry also remove `/Applications/Strawberry.app` (`rm -rf /Applications/Strawberry.app`) and install the stock app. The `gst-registry-<version>-bin` file created after the backup is not in the restored directory and is regenerated on the next launch.

Full suite: 115 tests on the untouched tree; 118 on the final tree, 115 passing with the 3 known baseline failures.

## Known limitations

- A remembered folder that still exists but scans to no files while the playlist has items under it is treated like an unreachable folder: Refresh skips it, removes nothing and reports it. This protects against a stale, empty mount point of an unmounted drive or share. The trade-off: deleting every file from a real folder also counts as "skipped". Its items stay until playback reaches them (a missing file is removed when the player moves to it) or until the folder is removed with Folders… and the rows are deleted.
- A file whose folder exists but cannot be listed (for example a subfolder without read permission, or a broken share mounted inside the remembered folder) counts as unreachable, not deleted, so it is not removed.
- Adding a folder bypasses `SongLoader`: the files are inserted straight from the scan and their tags are read afterwards. Collection links are therefore not attached to folder-added files, so ratings, play counts and other collection data do not show for them, and CUE sheets are not used to split a file into tracks.

## Manual acceptance checklist

Not run by an agent (needs clicking in the UI). Use a scratch copy of a real folder.

1. Drop a folder on the empty area of the tab bar: a new tab appears with its files, oldest file first. Dropped from Finder, the tab is named "Playlist <number>"; dragged from the Files panel, it is named after the folder.
2. Drag one item to the top; add a new file in the folder; Refresh: the new file sits next to its closest older file, the moved item is untouched.
3. Delete a file on disk; Refresh: it is gone. Delete a row in the playlist; Refresh: it is back.
4. Play 40 s, quit, relaunch, double-click the tab: it resumes at about 40 s. Repeat with a second playlist and switch between them.
5. Delete the next file on disk while playing; let the track end: the missing one disappears, the following one plays.
6. Put a folder on a USB stick, add it, eject the stick, Refresh and press Next: nothing is removed, a message is shown.
7. Add a folder with 2000 or more files; Refresh: the window stays responsive.

## Upstream merges

### Schema number collision

The fork adds `data/schema/schema-32.sql`: four `ALTER TABLE playlists ADD COLUMN` statements (`folders`, `bookmark_url`, `bookmark_beginning_nanosec`, `bookmark_position_ms`). When upstream ships its own `schema-32.sql`, the two files collide on one version number. Resolve it like this:

1. Take upstream's `schema-32.sql` unchanged and rename ours to the next free number N (`schema-N.sql`, ending with `UPDATE schema_version SET version=N;`).
2. Set `Database::kSchemaVersion` in `src/core/database.cpp` to N, change the `INSERT INTO schema_version` in `data/schema/schema.sql` to N, and list `schema/schema-N.sql` in `data/data.qrc`.
3. Keep the new columns in the `CREATE TABLE playlists` of `schema.sql`, together with upstream's own changes to that file.

Risk: a fork database that was already migrated reports version 32 while it lacks upstream's 32 changes, and it already has our four columns. After the merge, the updater sees version 32 and never runs upstream's `schema-32.sql` on it, and a fresh run of our renamed file would fail on the duplicate columns. The merge must therefore ship a migration for such databases that applies upstream's 32 changes and tolerates the existing columns (for example, a migration at N that applies the upstream statements and adds our columns only when `pragma_table_info('playlists')` does not list them). Do not merge without handling this, or users of the installed fork will end up with a half-migrated database.
