#ifndef FOLDERSCANNER_H
#define FOLDERSCANNER_H

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include "folderplaylistmerge.h"

namespace FolderScanner {

bool IsReachable(const QString &folder);

QList<FolderPlaylistMerge::FileEntry> Scan(const QString &folder);

QStringList AddFolder(const QStringList &folders, const QString &added);

QStringList RemoveFolder(const QStringList &folders, const QString &removed);

QString RootOf(const QUrl &url, const QStringList &folders);

FolderPlaylistMerge::FileState StateOf(const QUrl &url, const QStringList &folders);

}

#endif
