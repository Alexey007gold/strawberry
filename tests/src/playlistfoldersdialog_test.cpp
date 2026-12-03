#include "config.h"

#include "gtest_include.h"

#include <QList>
#include <QListWidget>
#include <QPushButton>
#include <QString>
#include <QStringList>

#include "playlist/playlist.h"
#include "playlist/playlistfoldersdialog.h"

using namespace Qt::Literals::StringLiterals;

namespace {

QPushButton *FindButton(PlaylistFoldersDialog *dialog, const QString &text) {
  const QList<QPushButton*> buttons = dialog->findChildren<QPushButton*>();
  for (QPushButton *button : buttons) {
    if (button->text() == text) return button;
  }
  return nullptr;
}

TEST(PlaylistFoldersDialogTest, ListsFoldersOfPlaylist) {

  Playlist playlist(nullptr, nullptr, nullptr, nullptr, nullptr, 1);
  playlist.SetFolders({u"/music/a"_s, u"/music/b"_s});

  PlaylistFoldersDialog dialog(&playlist, nullptr);

  EXPECT_EQ(u"Folders"_s, dialog.windowTitle());
  QListWidget *list = dialog.findChild<QListWidget*>();
  ASSERT_NE(nullptr, list);
  ASSERT_EQ(2, list->count());
  EXPECT_EQ(u"/music/a"_s, list->item(0)->text());
  EXPECT_EQ(u"/music/b"_s, list->item(1)->text());

}

TEST(PlaylistFoldersDialogTest, RemoveButtonRemovesSelectedFolder) {

  Playlist playlist(nullptr, nullptr, nullptr, nullptr, nullptr, 1);
  playlist.SetFolders({u"/music/a"_s, u"/music/b"_s});
  PlaylistFoldersDialog dialog(&playlist, nullptr);
  QListWidget *list = dialog.findChild<QListWidget*>();
  QPushButton *remove = FindButton(&dialog, u"Remove"_s);
  ASSERT_NE(nullptr, list);
  ASSERT_NE(nullptr, remove);
  EXPECT_FALSE(remove->isEnabled());

  list->setCurrentRow(0);
  ASSERT_TRUE(remove->isEnabled());
  remove->click();

  EXPECT_EQ(QStringList{u"/music/b"_s}, playlist.folders());
  ASSERT_EQ(1, list->count());
  EXPECT_EQ(u"/music/b"_s, list->item(0)->text());
  EXPECT_FALSE(remove->isEnabled());

}

}  // namespace
