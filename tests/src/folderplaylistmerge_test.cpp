#include "gtest_include.h"

#include <functional>

#include <QtGlobal>
#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QUrl>

#include "playlist/folderplaylistmerge.h"

using namespace Qt::Literals::StringLiterals;
using namespace FolderPlaylistMerge;

namespace {

QUrl UrlFor(const QString &name) {
  return QUrl(u"file:///m/%1.mp3"_s.arg(name));
}

FileEntry Entry(const QString &name, const qint64 mtime, const qint64 size = 100) {
  FileEntry entry;
  entry.url = UrlFor(name);
  entry.size = size;
  entry.mtime = mtime;
  return entry;
}

QStringList Names(const QList<FileEntry> &entries) {
  QStringList names;
  for (const FileEntry &entry : entries) {
    names << entry.url.fileName().chopped(4);
  }
  return names;
}

QStringList Names(const QList<QUrl> &urls) {
  QStringList names;
  for (const QUrl &url : urls) {
    names << url.fileName().chopped(4);
  }
  return names;
}

const std::function<FileState(const QUrl&)> kAllPresent = [](const QUrl&) { return FileState::Present; };

std::function<FileState(const QUrl&)> StateFor(const QString &name, const FileState state) {
  return [name, state](const QUrl &url) { return url == UrlFor(name) ? state : FileState::Present; };
}

QList<FileEntry> HandOrdered() {
  return { Entry(u"D"_s, 40), Entry(u"A"_s, 10), Entry(u"B"_s, 20), Entry(u"C"_s, 30) };
}

}

TEST(FolderPlaylistMergeTest, SpecExampleBetween) {
  QList<FileEntry> scanned = HandOrdered();
  scanned << Entry(u"E"_s, 25);
  const Result result = Merge(HandOrdered(), scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"D"_s, u"A"_s, u"B"_s, u"E"_s, u"C"_s }));
  EXPECT_EQ(Names(result.added), QStringList({ u"E"_s }));
  EXPECT_TRUE(result.removed.isEmpty());
  EXPECT_TRUE(result.renamed.isEmpty());
}

TEST(FolderPlaylistMergeTest, SpecExampleNewest) {
  QList<FileEntry> scanned = HandOrdered();
  scanned << Entry(u"F"_s, 50);
  const Result result = Merge(HandOrdered(), scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"D"_s, u"A"_s, u"B"_s, u"C"_s, u"F"_s }));
}

TEST(FolderPlaylistMergeTest, NewestFirstPlaylistGetsNewerFilesOnTop) {
  const QList<FileEntry> existing = { Entry(u"C"_s, 30), Entry(u"B"_s, 20), Entry(u"A"_s, 10) };
  const QList<FileEntry> scanned = QList<FileEntry>(existing) << Entry(u"E"_s, 50) << Entry(u"D"_s, 40) << Entry(u"M"_s, 25) << Entry(u"Z"_s, 5);
  const Result result = Merge(existing, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"E"_s, u"D"_s, u"C"_s, u"M"_s, u"B"_s, u"A"_s, u"Z"_s }));
}

TEST(FolderPlaylistMergeTest, NewestFirstPlaylistPutsNewestOnTopDespiteHandPlacedTrack) {
  const QList<FileEntry> existing = { Entry(u"C"_s, 30), Entry(u"B"_s, 20), Entry(u"F"_s, 60), Entry(u"A"_s, 10) };
  const QList<FileEntry> scanned = QList<FileEntry>(existing) << Entry(u"Y"_s, 80) << Entry(u"X"_s, 70);
  const Result result = Merge(existing, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"Y"_s, u"X"_s, u"C"_s, u"B"_s, u"F"_s, u"A"_s }));
}

TEST(FolderPlaylistMergeTest, ColumnIsUsedOnlyWhenTheOrderMatchesItBetterThanDates) {
  const Less by_name = [](const FileEntry &a, const FileEntry &b) { return a.url.fileName() < b.url.fileName(); };
  const QList<FileEntry> by_date = { Entry(u"n"_s, 40), Entry(u"b"_s, 30), Entry(u"x"_s, 20), Entry(u"a"_s, 10) };
  const Result dated = Merge(by_date, QList<FileEntry>(by_date) << Entry(u"c"_s, 50), kAllPresent, by_name, false);
  EXPECT_EQ(Names(dated.order), QStringList({ u"c"_s, u"n"_s, u"b"_s, u"x"_s, u"a"_s }));
  const QList<FileEntry> named = { Entry(u"e"_s, 30), Entry(u"c"_s, 10), Entry(u"b"_s, 50), Entry(u"a"_s, 20) };
  const Result sorted = Merge(named, QList<FileEntry>(named) << Entry(u"d"_s, 99), kAllPresent, by_name, false);
  EXPECT_EQ(Names(sorted.order), QStringList({ u"e"_s, u"d"_s, u"c"_s, u"b"_s, u"a"_s }));
}

TEST(FolderPlaylistMergeTest, EmptyPlaylistSortsAscending) {
  const QList<FileEntry> scanned = { Entry(u"c"_s, 30), Entry(u"a"_s, 10), Entry(u"b"_s, 20) };
  const Result result = Merge({}, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"a"_s, u"b"_s, u"c"_s }));
  EXPECT_EQ(Names(result.added), QStringList({ u"a"_s, u"b"_s, u"c"_s }));
}

TEST(FolderPlaylistMergeTest, OlderThanAllGoesToTheOldestEnd) {
  const QList<FileEntry> existing = { Entry(u"B"_s, 20), Entry(u"A"_s, 10), Entry(u"C"_s, 30) };
  const QList<FileEntry> scanned = QList<FileEntry>(existing) << Entry(u"Z"_s, 5);
  const Result result = Merge(existing, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"Z"_s, u"B"_s, u"A"_s, u"C"_s }));
}

TEST(FolderPlaylistMergeTest, SeveralNewOnSameNeighbourKeepAscending) {
  const QList<FileEntry> existing = { Entry(u"A"_s, 10), Entry(u"B"_s, 100) };
  const QList<FileEntry> scanned = { Entry(u"A"_s, 10), Entry(u"B"_s, 100), Entry(u"x"_s, 30), Entry(u"y"_s, 20) };
  const Result result = Merge(existing, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"A"_s, u"y"_s, u"x"_s, u"B"_s }));
}

TEST(FolderPlaylistMergeTest, EqualMtimeOrderedByUrl) {
  const QList<FileEntry> scanned = { Entry(u"b"_s, 10), Entry(u"a"_s, 10), Entry(u"c"_s, 10) };
  const Result first = Merge({}, scanned, kAllPresent);
  EXPECT_EQ(Names(first.order), QStringList({ u"a"_s, u"b"_s, u"c"_s }));

  const QList<FileEntry> existing = { Entry(u"a"_s, 10), Entry(u"b"_s, 10), Entry(u"c"_s, 10) };
  const QList<FileEntry> rescanned = { Entry(u"a"_s, 10), Entry(u"b"_s, 10), Entry(u"c"_s, 10), Entry(u"aa"_s, 10) };
  const Result second = Merge(existing, rescanned, kAllPresent);
  EXPECT_EQ(Names(second.order), QStringList({ u"a"_s, u"b"_s, u"c"_s, u"aa"_s }));
}

TEST(FolderPlaylistMergeTest, EqualMtimeOrderedNumericallyIgnoringCase) {
  const QList<FileEntry> scanned = { Entry(u"Chapter 10"_s, 10), Entry(u"B"_s, 10), Entry(u"Chapter 2"_s, 10), Entry(u"a"_s, 10) };
  const Result result = Merge({}, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"a"_s, u"B"_s, u"Chapter 2"_s, u"Chapter 10"_s }));
}

TEST(FolderPlaylistMergeTest, EqualMtimeSameNameIgnoringCaseOrderedByUrl) {
  const QList<FileEntry> scanned = { Entry(u"a"_s, 10), Entry(u"A"_s, 10) };
  const Result result = Merge({}, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"A"_s, u"a"_s }));
}

TEST(FolderPlaylistMergeTest, MissingRemovedOthersKeepPlace) {
  const QList<FileEntry> existing = { Entry(u"C"_s, 30), Entry(u"A"_s, 10), Entry(u"B"_s, 20) };
  const QList<FileEntry> scanned = { Entry(u"C"_s, 30), Entry(u"A"_s, 10) };
  const Result result = Merge(existing, scanned, StateFor(u"B"_s, FileState::Missing));
  EXPECT_EQ(Names(result.order), QStringList({ u"C"_s, u"A"_s }));
  EXPECT_EQ(result.removed, QList<QUrl>({ UrlFor(u"B"_s) }));
  EXPECT_TRUE(result.added.isEmpty());
}

TEST(FolderPlaylistMergeTest, UnreachableKept) {
  const QList<FileEntry> existing = { Entry(u"C"_s, 30), Entry(u"A"_s, 10), Entry(u"B"_s, 20) };
  const QList<FileEntry> scanned = { Entry(u"C"_s, 30), Entry(u"A"_s, 10) };
  const Result result = Merge(existing, scanned, StateFor(u"B"_s, FileState::Unreachable));
  EXPECT_EQ(Names(result.order), QStringList({ u"C"_s, u"A"_s, u"B"_s }));
  EXPECT_TRUE(result.removed.isEmpty());
}

TEST(FolderPlaylistMergeTest, PresentUnscannedKept) {
  const QList<FileEntry> existing = { Entry(u"C"_s, 30), Entry(u"A"_s, 10), Entry(u"B"_s, 20) };
  const QList<FileEntry> scanned = { Entry(u"C"_s, 30), Entry(u"A"_s, 10) };
  const Result result = Merge(existing, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"C"_s, u"A"_s, u"B"_s }));
  EXPECT_TRUE(result.removed.isEmpty());
}

TEST(FolderPlaylistMergeTest, RecordedMtimeWinsOverScanned) {
  const QList<FileEntry> existing = { Entry(u"A"_s, 10), Entry(u"B"_s, 20) };
  const QList<FileEntry> scanned = { Entry(u"A"_s, 99), Entry(u"B"_s, 20), Entry(u"N"_s, 15) };
  const Result result = Merge(existing, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"A"_s, u"N"_s, u"B"_s }));
  EXPECT_EQ(result.order.first().mtime, 10);
}

TEST(FolderPlaylistMergeTest, RenameKeepsPosition) {
  const QList<FileEntry> existing = { Entry(u"C"_s, 30), Entry(u"A"_s, 10), Entry(u"B"_s, 20, 7) };
  const QList<FileEntry> scanned = { Entry(u"C"_s, 30), Entry(u"A"_s, 10), Entry(u"B2"_s, 20, 7) };
  const Result result = Merge(existing, scanned, StateFor(u"B"_s, FileState::Missing));
  EXPECT_EQ(Names(result.order), QStringList({ u"C"_s, u"A"_s, u"B2"_s }));
  ASSERT_EQ(result.renamed.size(), 1);
  EXPECT_EQ(result.renamed.first().first, UrlFor(u"B"_s));
  EXPECT_EQ(result.renamed.first().second, UrlFor(u"B2"_s));
  EXPECT_TRUE(result.added.isEmpty());
  EXPECT_TRUE(result.removed.isEmpty());
}

TEST(FolderPlaylistMergeTest, AmbiguousRenameFallsBack) {
  const QList<FileEntry> existing = { Entry(u"C"_s, 30), Entry(u"B1"_s, 20, 7), Entry(u"A"_s, 10), Entry(u"B2"_s, 20, 7) };
  const QList<FileEntry> scanned = { Entry(u"C"_s, 30), Entry(u"A"_s, 10), Entry(u"N"_s, 20, 7) };
  const std::function<FileState(const QUrl&)> all_missing = [](const QUrl &url) {
    return url == UrlFor(u"B1"_s) || url == UrlFor(u"B2"_s) ? FileState::Missing : FileState::Present;
  };
  const Result result = Merge(existing, scanned, all_missing);
  EXPECT_EQ(Names(result.removed), QStringList({ u"B1"_s, u"B2"_s }));
  EXPECT_TRUE(result.renamed.isEmpty());
  EXPECT_EQ(Names(result.added), QStringList({ u"N"_s }));
  EXPECT_EQ(Names(result.order), QStringList({ u"C"_s, u"N"_s, u"A"_s }));
}

TEST(FolderPlaylistMergeTest, HandMovedTracksAreIgnored) {
  const QList<FileEntry> existing = { Entry(u"A"_s, 10), Entry(u"H"_s, 100), Entry(u"B"_s, 20), Entry(u"C"_s, 30), Entry(u"L"_s, 1) };
  const QList<FileEntry> scanned = QList<FileEntry>(existing) << Entry(u"M"_s, 25) << Entry(u"N"_s, 150);
  const Result result = Merge(existing, scanned, kAllPresent);
  EXPECT_EQ(Names(result.order), QStringList({ u"A"_s, u"H"_s, u"B"_s, u"M"_s, u"C"_s, u"L"_s, u"N"_s }));
  EXPECT_EQ(Names(result.added), QStringList({ u"M"_s, u"N"_s }));
}
