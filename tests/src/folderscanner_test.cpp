#include "gtest_include.h"

#include <QtGlobal>
#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>

#include "playlist/folderplaylistmerge.h"
#include "playlist/folderscanner.h"

using namespace Qt::Literals::StringLiterals;
using namespace FolderPlaylistMerge;

namespace {

void CreateFile(const QString &path, const qint64 mtime = 0, const QByteArray &content = "data") {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile file(path);
  ASSERT_TRUE(file.open(QIODevice::WriteOnly));
  file.write(content);
  file.flush();
  if (mtime != 0) {
    ASSERT_TRUE(file.setFileTime(QDateTime::fromSecsSinceEpoch(mtime), QFileDevice::FileModificationTime));
  }
  file.close();
}

QStringList FileNames(const QList<FileEntry> &entries) {
  QStringList names;
  for (const FileEntry &entry : entries) {
    names << entry.url.fileName();
  }
  return names;
}

}

class FolderScannerTest : public ::testing::Test {
 protected:
  void TearDown() override {
    for (const QString &path : restore_paths_) {
      QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
  }

  QTemporaryDir dir_;
  QStringList restore_paths_;
};

TEST_F(FolderScannerTest, ScanRecursesAndReadsMtime) {
  ASSERT_TRUE(dir_.isValid());
  CreateFile(dir_.filePath(u"a.mp3"_s), 1000, "12345");
  CreateFile(dir_.filePath(u"sub/b.flac"_s), 2000, "1234567");

  const QList<FileEntry> entries = FolderScanner::Scan(dir_.path());

  ASSERT_EQ(2, entries.size());
  EXPECT_EQ(QUrl::fromLocalFile(QDir::cleanPath(dir_.filePath(u"a.mp3"_s))), entries[0].url);
  EXPECT_EQ(1000, entries[0].mtime);
  EXPECT_EQ(5, entries[0].size);
  EXPECT_EQ(QUrl::fromLocalFile(QDir::cleanPath(dir_.filePath(u"sub/b.flac"_s))), entries[1].url);
  EXPECT_EQ(2000, entries[1].mtime);
  EXPECT_EQ(7, entries[1].size);
}

TEST_F(FolderScannerTest, ScanSkipsHiddenAndUnsupported) {
  ASSERT_TRUE(dir_.isValid());
  CreateFile(dir_.filePath(u".DS_Store"_s));
  CreateFile(dir_.filePath(u"._a.mp3"_s));
  CreateFile(dir_.filePath(u"cover.jpg"_s));
  CreateFile(dir_.filePath(u"notes.txt"_s));
  CreateFile(dir_.filePath(u".hidden/c.mp3"_s));
  CreateFile(dir_.filePath(u"A.MP3"_s));

  const QList<FileEntry> entries = FolderScanner::Scan(dir_.path());

  EXPECT_EQ(QStringList() << u"A.MP3"_s, FileNames(entries));
}

TEST_F(FolderScannerTest, ScanSortsByMtimeThenUrl) {
  ASSERT_TRUE(dir_.isValid());
  CreateFile(dir_.filePath(u"c.mp3"_s), 3000);
  CreateFile(dir_.filePath(u"b.mp3"_s), 1000);
  CreateFile(dir_.filePath(u"a.mp3"_s), 1000);
  CreateFile(dir_.filePath(u"sub/d.mp3"_s), 2000);

  const QList<FileEntry> entries = FolderScanner::Scan(dir_.path());

  EXPECT_EQ((QStringList() << u"a.mp3"_s << u"b.mp3"_s << u"d.mp3"_s << u"c.mp3"_s), FileNames(entries));
}

TEST_F(FolderScannerTest, ScanOrdersEqualMtimeNumericallyIgnoringCase) {
  ASSERT_TRUE(dir_.isValid());
  CreateFile(dir_.filePath(u"Chapter 10.mp3"_s), 1000);
  CreateFile(dir_.filePath(u"B.mp3"_s), 1000);
  CreateFile(dir_.filePath(u"Chapter 2.mp3"_s), 1000);
  CreateFile(dir_.filePath(u"a.mp3"_s), 1000);

  const QList<FileEntry> entries = FolderScanner::Scan(dir_.path());

  EXPECT_EQ((QStringList() << u"a.mp3"_s << u"B.mp3"_s << u"Chapter 2.mp3"_s << u"Chapter 10.mp3"_s), FileNames(entries));
}

TEST_F(FolderScannerTest, ScanDoesNotFollowSymlinkedDirectories) {
  ASSERT_TRUE(dir_.isValid());
  QTemporaryDir other;
  ASSERT_TRUE(other.isValid());
  CreateFile(other.filePath(u"x.mp3"_s));
  CreateFile(dir_.filePath(u"a.mp3"_s));
  ASSERT_TRUE(QFile::link(other.path(), dir_.filePath(u"link"_s)));

  const QList<FileEntry> entries = FolderScanner::Scan(dir_.path());

  EXPECT_EQ(QStringList() << u"a.mp3"_s, FileNames(entries));
}

TEST_F(FolderScannerTest, ScanWorksWhenRootIsUnderHiddenParent) {
  ASSERT_TRUE(dir_.isValid());
  CreateFile(dir_.filePath(u".hidden_parent/music/a.mp3"_s));
  CreateFile(dir_.filePath(u".hidden_parent/music/.skip/b.mp3"_s));

  const QList<FileEntry> entries = FolderScanner::Scan(dir_.filePath(u".hidden_parent/music"_s));

  EXPECT_EQ(QStringList() << u"a.mp3"_s, FileNames(entries));
}

TEST_F(FolderScannerTest, ScanOfMissingFolderIsEmpty) {
  ASSERT_TRUE(dir_.isValid());

  EXPECT_TRUE(FolderScanner::Scan(dir_.filePath(u"nope"_s)).isEmpty());
}

TEST_F(FolderScannerTest, IsReachableFalseForMissingAndUnreadable) {
  ASSERT_TRUE(dir_.isValid());
  EXPECT_TRUE(FolderScanner::IsReachable(dir_.path()));
  EXPECT_FALSE(FolderScanner::IsReachable(dir_.filePath(u"missing"_s)));

  CreateFile(dir_.filePath(u"plain.mp3"_s));
  EXPECT_FALSE(FolderScanner::IsReachable(dir_.filePath(u"plain.mp3"_s)));

  const QString locked = dir_.filePath(u"locked"_s);
  ASSERT_TRUE(QDir().mkpath(locked));
  restore_paths_ << locked;
  ASSERT_TRUE(QFile::setPermissions(locked, QFileDevice::Permissions()));
  EXPECT_FALSE(FolderScanner::IsReachable(locked));
}

TEST_F(FolderScannerTest, IsReachableFalseForWriteOnlyDirectory) {
  ASSERT_TRUE(dir_.isValid());
  const QString write_only = dir_.filePath(u"write_only"_s);
  ASSERT_TRUE(QDir().mkpath(write_only));
  restore_paths_ << write_only;
  ASSERT_TRUE(QFile::setPermissions(write_only, QFileDevice::WriteOwner | QFileDevice::ExeOwner));

  EXPECT_TRUE(QFileInfo::exists(write_only));
  EXPECT_TRUE(QFileInfo(write_only).isDir());
  EXPECT_FALSE(FolderScanner::IsReachable(write_only));
}

TEST_F(FolderScannerTest, IsReachableAndScanHandleNonAsciiFolderName) {
  ASSERT_TRUE(dir_.isValid());
  const QString folder = dir_.filePath(u"Мелодії é"_s);
  CreateFile(folder + u"/пісня é.mp3"_s, 1000);

  EXPECT_TRUE(FolderScanner::IsReachable(folder));
  const QList<FileEntry> entries = FolderScanner::Scan(folder);
  ASSERT_EQ(1, entries.size());
  EXPECT_EQ(u"пісня é.mp3"_s, entries[0].url.fileName());
}

TEST_F(FolderScannerTest, AddFolderParentReplacesChild) {
  EXPECT_EQ(QStringList() << u"/m/a"_s, FolderScanner::AddFolder(QStringList() << u"/m/a/b"_s, u"/m/a"_s));
}

TEST_F(FolderScannerTest, AddFolderChildOfExistingIsNoop) {
  EXPECT_EQ(QStringList() << u"/m/a"_s, FolderScanner::AddFolder(QStringList() << u"/m/a"_s, u"/m/a/b"_s));
}

TEST_F(FolderScannerTest, AddFolderNotPrefixSibling) {
  EXPECT_EQ((QStringList() << u"/m/ab"_s << u"/m/a"_s), FolderScanner::AddFolder(QStringList() << u"/m/ab"_s, u"/m/a"_s));
}

TEST_F(FolderScannerTest, AddFolderIgnoresDuplicatesAndCleansPaths) {
  EXPECT_EQ(QStringList() << u"/m/a"_s, FolderScanner::AddFolder(QStringList() << u"/m/a"_s, u"/m/a/"_s));
  EXPECT_EQ((QStringList() << u"/m/a"_s << u"/m/c"_s), FolderScanner::AddFolder(QStringList() << u"/m/a/./"_s, u"/m/x/../c"_s));
}

TEST_F(FolderScannerTest, AddFolderParentReplacesSeveralChildrenPreservingOthers) {
  const QStringList result = FolderScanner::AddFolder(QStringList() << u"/m/a/x"_s << u"/n"_s << u"/m/a/y"_s, u"/m/a"_s);

  EXPECT_EQ((QStringList() << u"/n"_s << u"/m/a"_s), result);
}

TEST_F(FolderScannerTest, RemoveFolderRemovesOnlyExactPath) {
  const QStringList folders = QStringList() << u"/m/a"_s << u"/m/a/b"_s << u"/m/ab"_s;

  EXPECT_EQ((QStringList() << u"/m/a/b"_s << u"/m/ab"_s), FolderScanner::RemoveFolder(folders, u"/m/a/"_s));
  EXPECT_EQ(folders, FolderScanner::RemoveFolder(folders, u"/m/zzz"_s));
}

TEST_F(FolderScannerTest, StateOfMissingVsUnreachable) {
  ASSERT_TRUE(dir_.isValid());
  const QString folder = dir_.filePath(u"lib"_s);
  const QString file = folder + u"/a.mp3"_s;
  CreateFile(file);
  const QStringList folders = QStringList() << folder;
  const QUrl url = QUrl::fromLocalFile(file);

  EXPECT_EQ(FileState::Present, FolderScanner::StateOf(url, folders));

  ASSERT_TRUE(QFile::remove(file));
  EXPECT_EQ(FileState::Missing, FolderScanner::StateOf(url, folders));

  ASSERT_TRUE(QDir(folder).removeRecursively());
  EXPECT_EQ(FileState::Unreachable, FolderScanner::StateOf(url, folders));
}

TEST_F(FolderScannerTest, StateOfUsesAncestorFolderNotParentDirectory) {
  ASSERT_TRUE(dir_.isValid());
  const QString folder = dir_.filePath(u"lib"_s);
  ASSERT_TRUE(QDir().mkpath(folder));
  const QUrl url = QUrl::fromLocalFile(folder + u"/gone/deep/a.mp3"_s);

  EXPECT_EQ(FileState::Missing, FolderScanner::StateOf(url, QStringList() << folder));

  ASSERT_TRUE(QDir(folder).removeRecursively());
  EXPECT_EQ(FileState::Unreachable, FolderScanner::StateOf(url, QStringList() << folder));
}

TEST_F(FolderScannerTest, StateOfInUnlistableSubdirectoryIsUnreachable) {
  ASSERT_TRUE(dir_.isValid());
  const QString folder = dir_.filePath(u"lib"_s);
  const QString locked = folder + u"/locked"_s;
  CreateFile(locked + u"/a.mp3"_s);
  CreateFile(locked + u"/deep/b.mp3"_s);
  const QStringList folders = QStringList() << folder;
  restore_paths_ << locked;
  ASSERT_TRUE(QFile::setPermissions(locked, QFileDevice::Permissions()));

  EXPECT_EQ(FileState::Unreachable, FolderScanner::StateOf(QUrl::fromLocalFile(locked + u"/a.mp3"_s), folders));
  EXPECT_EQ(FileState::Unreachable, FolderScanner::StateOf(QUrl::fromLocalFile(locked + u"/deep/b.mp3"_s), folders));
  EXPECT_EQ(FileState::Missing, FolderScanner::StateOf(QUrl::fromLocalFile(folder + u"/gone/c.mp3"_s), folders));
}

TEST_F(FolderScannerTest, StateOfWithoutRememberedFolderUsesParentDirectory) {
  ASSERT_TRUE(dir_.isValid());
  const QUrl in_existing_parent = QUrl::fromLocalFile(dir_.filePath(u"a.mp3"_s));
  const QUrl in_missing_parent = QUrl::fromLocalFile(dir_.filePath(u"nodir/a.mp3"_s));

  EXPECT_EQ(FileState::Missing, FolderScanner::StateOf(in_existing_parent, QStringList()));
  EXPECT_EQ(FileState::Unreachable, FolderScanner::StateOf(in_missing_parent, QStringList()));
}

TEST_F(FolderScannerTest, StateOfNonLocalUrlIsPresent) {
  EXPECT_EQ(FileState::Present, FolderScanner::StateOf(QUrl(u"http://example.com/a.mp3"_s), QStringList()));
}
