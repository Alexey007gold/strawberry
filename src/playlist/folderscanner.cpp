#include <algorithm>
#include <filesystem>
#include <system_error>

#include <QtGlobal>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QUrl>

#include "core/song.h"
#include "folderplaylistmerge.h"
#include "folderscanner.h"

namespace FolderScanner {

namespace {

QString Normalised(const QString &path) {
  return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool IsSameOrDescendant(const QString &ancestor, const QString &path) {
  if (path == ancestor) return true;
  const QString prefix = ancestor.endsWith(u'/') ? ancestor : ancestor + u'/';
  return path.startsWith(prefix);
}

QStringList NormalisedUnique(const QStringList &folders) {
  QStringList result;
  for (const QString &folder : folders) {
    const QString normalised = Normalised(folder);
    if (!result.contains(normalised)) result << normalised;
  }
  return result;
}

std::filesystem::path FilesystemPath(const QString &folder) {
#ifdef Q_OS_WIN32
  return std::filesystem::path(folder.toStdWString());
#else
  return std::filesystem::path(QFile::encodeName(folder).toStdString());
#endif
}

bool HasHiddenComponent(const QString &relative_path) {
  const QStringList components = relative_path.split(u'/', Qt::SkipEmptyParts);
  return std::any_of(components.cbegin(), components.cend(), [](const QString &component) { return component.startsWith(u'.'); });
}

bool IsAcceptedFile(const QFileInfo &info) {
  return Song::kAcceptedExtensions.contains(info.suffix(), Qt::CaseInsensitive);
}

}

bool IsReachable(const QString &folder) {
  const QFileInfo info(folder);
  if (!info.exists() || !info.isDir() || !info.isReadable()) return false;

  std::error_code error;
  const std::filesystem::directory_iterator listing(FilesystemPath(folder), error);
  return !error;
}

QList<FolderPlaylistMerge::FileEntry> Scan(const QString &folder) {
  QList<FolderPlaylistMerge::FileEntry> entries;
  QSet<QUrl> seen;

  const QString root = Normalised(folder);
  const QDir root_dir(root);
  QDirIterator iterator(root, QDir::Files | QDir::Readable | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  while (iterator.hasNext()) {
    iterator.next();
    const QFileInfo info = iterator.fileInfo();
    if (!IsAcceptedFile(info) || HasHiddenComponent(root_dir.relativeFilePath(info.absoluteFilePath()))) continue;

    FolderPlaylistMerge::FileEntry entry;
    entry.url = QUrl::fromLocalFile(QDir::cleanPath(info.absoluteFilePath()));
    if (seen.contains(entry.url)) continue;
    seen.insert(entry.url);
    entry.size = info.size();
    entry.mtime = info.lastModified().toSecsSinceEpoch();
    entries << entry;
  }

  FolderPlaylistMerge::SortOlderFirst(entries);
  return entries;
}

QStringList AddFolder(const QStringList &folders, const QString &added) {
  QStringList result = NormalisedUnique(folders);
  const QString normalised_added = Normalised(added);

  const bool covered = std::any_of(result.cbegin(), result.cend(), [&normalised_added](const QString &existing) {
    return IsSameOrDescendant(existing, normalised_added);
  });
  if (covered) return result;

  result.removeIf([&normalised_added](const QString &existing) { return IsSameOrDescendant(normalised_added, existing); });
  result << normalised_added;
  return result;
}

QStringList RemoveFolder(const QStringList &folders, const QString &removed) {
  const QString normalised_removed = Normalised(removed);
  QStringList result = NormalisedUnique(folders);
  result.removeAll(normalised_removed);
  return result;
}

QString RootOf(const QUrl &url, const QStringList &folders) {
  const QString path = QDir::cleanPath(url.toLocalFile());
  for (const QString &folder : NormalisedUnique(folders)) {
    if (IsSameOrDescendant(folder, path)) return folder;
  }
  return QFileInfo(path).absolutePath();
}

namespace {

bool NearestExistingDirectoryIsListable(const QString &directory, const QString &root) {
  for (QString current = directory; current != root && IsSameOrDescendant(root, current); current = QFileInfo(current).absolutePath()) {
    if (QFileInfo::exists(current)) return IsReachable(current);
  }
  return true;
}

}

FolderPlaylistMerge::FileState StateOf(const QUrl &url, const QStringList &folders) {
  if (!url.isLocalFile()) return FolderPlaylistMerge::FileState::Present;
  const QString path = QDir::cleanPath(url.toLocalFile());
  if (QFileInfo::exists(path)) return FolderPlaylistMerge::FileState::Present;

  const QString root = RootOf(url, folders);
  if (!IsReachable(root)) return FolderPlaylistMerge::FileState::Unreachable;

  return NearestExistingDirectoryIsListable(QFileInfo(path).absolutePath(), root) ? FolderPlaylistMerge::FileState::Missing : FolderPlaylistMerge::FileState::Unreachable;
}

}
