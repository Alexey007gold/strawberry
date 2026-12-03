#include <algorithm>
#include <functional>

#include <QtGlobal>
#include <QCollator>
#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QUrl>

#include "folderplaylistmerge.h"

namespace FolderPlaylistMerge {

namespace {

using SizeAndMtime = QPair<qint64, qint64>;

SizeAndMtime KeyOf(const FileEntry &entry) {
  return qMakePair(entry.size, entry.mtime);
}

}

void SortOlderFirst(QList<FileEntry> &entries) {

  QCollator collator;
  collator.setNumericMode(true);
  collator.setCaseSensitivity(Qt::CaseInsensitive);

  std::sort(entries.begin(), entries.end(), [&collator](const FileEntry &a, const FileEntry &b) {
    if (a.mtime != b.mtime) return a.mtime < b.mtime;
    const int path_order = collator.compare(a.url.toString(QUrl::PreferLocalFile), b.url.toString(QUrl::PreferLocalFile));
    if (path_order != 0) return path_order < 0;
    return a.url.toString() < b.url.toString();
  });

}

qsizetype InsertionIndex(const QList<qint64> &mtimes_in_order, const qint64 new_mtime) {

  qsizetype best_older = -1;
  qsizetype best_newer = -1;
  for (qsizetype i = 0; i < mtimes_in_order.size(); ++i) {
    const qint64 mtime = mtimes_in_order.at(i);
    if (mtime <= new_mtime) {
      if (best_older < 0 || mtime >= mtimes_in_order.at(best_older)) best_older = i;
    }
    else if (best_newer < 0 || mtime < mtimes_in_order.at(best_newer)) {
      best_newer = i;
    }
  }

  if (best_older >= 0) return best_older + 1;
  if (best_newer >= 0) return best_newer;
  return mtimes_in_order.size();

}

Result Merge(const QList<FileEntry> &existing_in_order, const QList<FileEntry> &scanned, const std::function<FileState(const QUrl&)> &state_of_unscanned) {

  QSet<QUrl> scanned_urls;
  scanned_urls.reserve(scanned.size());
  for (const FileEntry &entry : scanned) {
    scanned_urls.insert(entry.url);
  }

  QSet<QUrl> existing_urls;
  existing_urls.reserve(existing_in_order.size());
  QList<qsizetype> candidate_positions;
  for (qsizetype i = 0; i < existing_in_order.size(); ++i) {
    const FileEntry &entry = existing_in_order.at(i);
    existing_urls.insert(entry.url);
    if (!scanned_urls.contains(entry.url) && state_of_unscanned(entry.url) == FileState::Missing) {
      candidate_positions << i;
    }
  }

  QList<FileEntry> new_files;
  for (const FileEntry &entry : scanned) {
    if (!existing_urls.contains(entry.url)) new_files << entry;
  }

  QHash<SizeAndMtime, QList<qsizetype>> candidates_by_key;
  for (const qsizetype position : std::as_const(candidate_positions)) {
    candidates_by_key[KeyOf(existing_in_order.at(position))] << position;
  }
  QHash<SizeAndMtime, QList<qsizetype>> new_files_by_key;
  for (qsizetype i = 0; i < new_files.size(); ++i) {
    new_files_by_key[KeyOf(new_files.at(i))] << i;
  }

  Result result;
  QList<FileEntry> items = existing_in_order;
  QSet<qsizetype> removed_positions;
  QSet<qsizetype> paired_new_files;

  for (const qsizetype position : std::as_const(candidate_positions)) {
    const SizeAndMtime key = KeyOf(existing_in_order.at(position));
    const QList<qsizetype> &matching_candidates = candidates_by_key[key];
    const QList<qsizetype> &matching_new_files = new_files_by_key[key];
    if (matching_candidates.size() == 1 && matching_new_files.size() == 1) {
      const qsizetype new_index = matching_new_files.first();
      result.renamed << qMakePair(existing_in_order.at(position).url, new_files.at(new_index).url);
      items[position].url = new_files.at(new_index).url;
      paired_new_files.insert(new_index);
    }
    else {
      removed_positions.insert(position);
    }
  }

  QList<FileEntry> remaining;
  remaining.reserve(items.size());
  for (qsizetype i = 0; i < items.size(); ++i) {
    if (removed_positions.contains(i)) {
      result.removed << items.at(i).url;
    }
    else {
      remaining << items.at(i);
    }
  }

  QList<FileEntry> to_insert;
  for (qsizetype i = 0; i < new_files.size(); ++i) {
    if (!paired_new_files.contains(i)) to_insert << new_files.at(i);
  }
  SortOlderFirst(to_insert);

  QList<qint64> mtimes;
  mtimes.reserve(remaining.size() + to_insert.size());
  for (const FileEntry &entry : std::as_const(remaining)) {
    mtimes << entry.mtime;
  }

  for (const FileEntry &entry : std::as_const(to_insert)) {
    const qsizetype index = InsertionIndex(mtimes, entry.mtime);
    remaining.insert(index, entry);
    mtimes.insert(index, entry.mtime);
    result.added << entry.url;
  }

  result.order = remaining;
  return result;

}

}
