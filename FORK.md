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

Route: no `macdeployqt`, no bundled GStreamer. The app is built with `USE_BUNDLE=ON`, but `build/strawberry.app` links Homebrew libraries by absolute `/opt/homebrew` paths, so it runs only on this Mac and only while the Homebrew formulas stay installed (qt, gstreamer, glib, taglib, icu4c@79, openssl, fftw, libebur128, libcdio, uchardet).

Fragility: a `brew upgrade` of qt, gstreamer, glib, icu4c, openssl (or any other linked formula) can break the installed app: dyld errors at launch when a library path or soname changed, or a stale GStreamer registry tied to the old Cellar version. The remedy is to rebuild (`cmake --build build`) and re-run the install steps below.

Runtime GStreamer: `GstStartup::SetEnvironment` looks for `Contents/PlugIns/gstreamer` and `Contents/PlugIns/gst-plugin-scanner`. They are absent, so it only logs errors and leaves `GST_PLUGIN_SCANNER` and `GST_PLUGIN_SYSTEM_PATH` unset. Homebrew's libgstreamer then uses its compiled-in plugin path and scanner, and the registry (`gst-registry-<version>-bin` in the database directory) lists plugins from `/opt/homebrew/Cellar/gstreamer/...`. `/opt/homebrew/bin/gst-inspect-1.0` finds `playbin`, `osxaudiosink`, `decodebin`, `flacparse` and `mpegaudioparse`. Actual audio output was not tested.

A `macdeployqt` run with every GStreamer plugin passed as `-executable` did not finish in 10 minutes and was abandoned.

Steps used. The database backup comes first, with a guard because `cp -R` onto an existing directory would nest the copy inside it:

```
SUPPORT="$HOME/Library/Application Support"
BACKUP="$SUPPORT/strawberry.bak-2026-12-03"
test -e "$BACKUP" && echo "backup already exists, pick another name" || cp -R "$SUPPORT/strawberry" "$BACKUP"
test -e /Applications/Strawberry.app && echo "already installed, stop" || {
  cmake --build build
  CPATH=/opt/homebrew/include cmake --build build --target build_tests
  cp -R build/strawberry.app /tmp/Strawberry.app.stage
  codesign --force --deep -s - /tmp/Strawberry.app.stage
  cp -R /tmp/Strawberry.app.stage /Applications/Strawberry.app
  rm -rf /tmp/Strawberry.app.stage
}
```

The `/tmp/Strawberry.app.stage` staging copy is removed after the install.

Quit the app with `osascript -e 'quit app "strawberry"'`. It printed "User cancelled (-128)" once although the app exited; `pkill -x strawberry` is the fallback.

Database: `~/Library/Application Support/strawberry/strawberry/strawberry.db`. Backup of the whole directory (made before the first launch of the fork, schema version 31): `~/Library/Application Support/strawberry.bak-2026-12-03`. After the first launch the database reported schema version 32 and the `playlists` table had `folders`, `bookmark_url`, `bookmark_beginning_nanosec` and `bookmark_position_ms`.

To roll back (the backup directory is left in place, nothing is deleted):

```
pkill -x strawberry
SUPPORT="$HOME/Library/Application Support"
mv "$SUPPORT/strawberry" "$SUPPORT/strawberry.migrated-$(date +%F)"
cp -R "$SUPPORT/strawberry.bak-2026-12-03" "$SUPPORT/strawberry"
```

To go back to stock Strawberry also remove `/Applications/Strawberry.app` (`rm -rf /Applications/Strawberry.app`) and install the stock app. The `gst-registry-<version>-bin` file created after the backup is not in the restored directory and is regenerated on the next launch.

Full suite: 115 tests on the untouched tree; 118 on the final tree, 115 passing with the 3 known baseline failures.

## Manual acceptance checklist

Not run by an agent (needs clicking in the UI). Use a scratch copy of a real folder.

1. Drop a folder on the empty tab bar: a new tab named after it appears, oldest file first.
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
