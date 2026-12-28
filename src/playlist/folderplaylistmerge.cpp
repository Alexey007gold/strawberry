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

QList<qsizetype> LongestAscendingRun(const QList<FileEntry> &items, const Less &less) {
  QList<qsizetype> run_ends;
  QList<qsizetype> previous(items.size(), -1);
  for (qsizetype i = 0; i < items.size(); ++i) {
    const qsizetype length = std::upper_bound(run_ends.cbegin(), run_ends.cend(), i, [&items, &less](const qsizetype a, const qsizetype b) { return less(items.at(a), items.at(b)); }) - run_ends.cbegin();
    if (length > 0) previous[i] = run_ends.at(length - 1);
    if (length == run_ends.size()) run_ends << i;
    else run_ends[length] = i;
  }

  QList<qsizetype> run;
  run.reserve(run_ends.size());
  for (qsizetype i = run_ends.isEmpty() ? -1 : run_ends.last(); i >= 0; i = previous.at(i)) {
    run << i;
  }
  std::reverse(run.begin(), run.end());
  return run;
}

struct Direction {
  bool descending;
  QList<qsizetype> run;
};

Direction DetectDirection(QList<FileEntry> items, const Less &less, const bool descending_on_tie) {
  const QList<qsizetype> ascending = LongestAscendingRun(items, less);
  std::reverse(items.begin(), items.end());
  const QList<qsizetype> descending = LongestAscendingRun(items, less);
  if (descending.size() > ascending.size() || (descending.size() == ascending.size() && descending_on_tie)) return { true, descending };
  return { false, ascending };
}

QList<FileEntry> InsertByRun(const QList<FileEntry> &items, const QList<qsizetype> &run, const QList<FileEntry> &sorted_new, const Less &less) {
  QList<FileEntry> merged;
  merged.reserve(items.size() + sorted_new.size());
  qsizetype copied = 0;
  qsizetype passed_in_run = 0;
  for (const FileEntry &entry : sorted_new) {
    while (passed_in_run < run.size() && !less(entry, items.at(run.at(passed_in_run)))) ++passed_in_run;
    qsizetype position = items.size();
    if (passed_in_run < run.size()) position = passed_in_run == 0 ? 0 : run.at(passed_in_run - 1) + 1;
    while (copied < position) merged << items.at(copied++);
    merged << entry;
  }
  while (copied < items.size()) merged << items.at(copied++);
  return merged;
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

Result Merge(const QList<FileEntry> &existing_in_order, const QList<FileEntry> &scanned, const std::function<FileState(const QUrl&)> &state_of_unscanned, const Less &column_less, const bool descending_on_tie) {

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

  const Less older = [](const FileEntry &a, const FileEntry &b) { return a.mtime < b.mtime; };
  Less less = older;
  Direction direction = DetectDirection(remaining, older, descending_on_tie);
  if (column_less) {
    const Direction column_direction = DetectDirection(remaining, column_less, descending_on_tie);
    if (column_direction.run.size() > direction.run.size() || remaining.size() < 2) {
      direction = column_direction;
      less = column_less;
      std::stable_sort(to_insert.begin(), to_insert.end(), column_less);
    }
  }

  if (direction.descending) std::reverse(remaining.begin(), remaining.end());
  remaining = InsertByRun(remaining, direction.run, to_insert, less);
  if (direction.descending) std::reverse(remaining.begin(), remaining.end());

  for (const FileEntry &entry : std::as_const(to_insert)) {
    result.added << entry.url;
  }

  result.order = remaining;
  return result;

}

}
