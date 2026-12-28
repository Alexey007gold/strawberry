#ifndef FOLDERPLAYLISTMERGE_H
#define FOLDERPLAYLISTMERGE_H

#include <functional>

#include <QtGlobal>
#include <QList>
#include <QPair>
#include <QUrl>

namespace FolderPlaylistMerge {

struct FileEntry {
  QUrl url;
  qint64 size = 0;
  qint64 mtime = 0;
};

enum class FileState {
  Present,
  Missing,
  Unreachable
};

struct Result {
  QList<FileEntry> order;
  QList<QUrl> removed;
  QList<QPair<QUrl, QUrl>> renamed;
  QList<QUrl> added;
};

using Less = std::function<bool(const FileEntry&, const FileEntry&)>;

void SortOlderFirst(QList<FileEntry> &entries);

Result Merge(const QList<FileEntry> &existing_in_order, const QList<FileEntry> &scanned, const std::function<FileState(const QUrl&)> &state_of_unscanned, const Less &column_less = Less(), const bool descending_on_tie = false);

}

#endif
