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

## Upstream merges

### Schema number collision

The fork adds `data/schema/schema-32.sql`: four `ALTER TABLE playlists ADD COLUMN` statements (`folders`, `bookmark_url`, `bookmark_beginning_nanosec`, `bookmark_position_ms`). When upstream ships its own `schema-32.sql`, the two files collide on one version number. Resolve it like this:

1. Take upstream's `schema-32.sql` unchanged and rename ours to the next free number N (`schema-N.sql`, ending with `UPDATE schema_version SET version=N;`).
2. Set `Database::kSchemaVersion` in `src/core/database.cpp` to N, change the `INSERT INTO schema_version` in `data/schema/schema.sql` to N, and list `schema/schema-N.sql` in `data/data.qrc`.
3. Keep the new columns in the `CREATE TABLE playlists` of `schema.sql`, together with upstream's own changes to that file.

Risk: a fork database that was already migrated reports version 32 while it lacks upstream's 32 changes, and it already has our four columns. After the merge, the updater sees version 32 and never runs upstream's `schema-32.sql` on it, and a fresh run of our renamed file would fail on the duplicate columns. The merge must therefore ship a migration for such databases that applies upstream's 32 changes and tolerates the existing columns (for example, a migration at N that applies the upstream statements and adds our columns only when `pragma_table_info('playlists')` does not list them). Do not merge without handling this, or users of the installed fork will end up with a half-migrated database.
