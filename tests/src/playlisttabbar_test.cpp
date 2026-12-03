/*
 * Strawberry Music Player
 * Copyright 2026, Jonas Kvinge <jonas@jkvinge.net>
 *
 * Strawberry is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Strawberry is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Strawberry.  If not, see <http://www.gnu.org/licenses/>.
 *
 */

#include "config.h"

#include "gtest_include.h"

#include <QAction>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QElapsedTimer>
#include <QIcon>
#include <QList>
#include <QMenu>
#include <QMimeData>
#include <QPixmap>
#include <QPoint>
#include <QPointF>
#include <QSignalSpy>
#include <QSize>
#include <QString>
#include <QTest>
#include <QUrl>

#include "core/settings.h"
#include "constants/playlistsettings.h"
#include "playlist/playlisttabbar.h"
#include "widgets/renametablineedit.h"

using namespace Qt::Literals::StringLiterals;

namespace {

class PlaylistTabBarTest : public ::testing::Test {
 protected:
  void SetUp() override {
    // Don't ask before closing, the tab bar has no playlist manager to check the playlists.
    Settings s;
    s.beginGroup(PlaylistSettings::kSettingsGroup);
    s.setValue(PlaylistSettings::kWarnClosePlaylist, false);
    s.endGroup();

    tab_bar_.InsertTab(1, 0, u"Playlist 1"_s, false);
    tab_bar_.InsertTab(2, 1, u"Playlist 2"_s, false);
    tab_bar_.InsertTab(3, 2, u"Playlist 3"_s, false);

    // The playlist container removes the tab when the playlist manager has closed the playlist.
    QObject::connect(&tab_bar_, &PlaylistTabBar::Close, &tab_bar_, [this](const int id) { tab_bar_.RemoveTab(id); });
  }

  void TearDown() override {
    Settings().remove(QLatin1String(PlaylistSettings::kSettingsGroup));
  }

  int CurrentId() const { return tab_bar_.tabData(tab_bar_.currentIndex()).toInt(); }

  PlaylistTabBar tab_bar_;
};

// Counts the tabs laid out, every tab is measured when the tabs are laid out.
class CountingPlaylistTabBar : public PlaylistTabBar {
 public:
  int tab_size_hints() const { return tab_size_hints_; }
  void reset_tab_size_hints() { tab_size_hints_ = 0; }

 protected:
  QSize tabSizeHint(const int index) const override {
    ++tab_size_hints_;
    return PlaylistTabBar::tabSizeHint(index);
  }

 private:
  mutable int tab_size_hints_ = 0;
};

class FolderPlaylistTabBar : public PlaylistTabBar {
 public:
  void set_playlists_with_folders(const QList<int> &ids) { playlists_with_folders_ = ids; }

 protected:
  bool PlaylistHasFolders(const int id) const override { return playlists_with_folders_.contains(id); }

 private:
  QList<int> playlists_with_folders_;
};

class PlaylistTabBarActionsTest : public ::testing::Test {
 protected:
  void SetUp() override {
    tab_bar_.InsertTab(1, 0, u"Playlist 1"_s, false);
    tab_bar_.InsertTab(2, 1, u"Playlist 2"_s, false);
    tab_bar_.InsertTab(3, 2, u"Playlist 3"_s, false);
    tab_bar_.SetActions(&new_playlist_, &load_playlist_);
    tab_bar_.setExpanding(false);
    tab_bar_.resize(800, 40);
    tab_bar_.show();
  }

  void TearDown() override {
    for (QMenu *menu : tab_bar_.findChildren<QMenu*>()) {
      menu->hide();
    }
  }

  QPoint TabCenter(const int id) const { return tab_bar_.tabRect(tab_bar_.index_of(id)).center(); }

  QAction *ContextMenuAction(const int id, const QString &text) {
    QContextMenuEvent event(QContextMenuEvent::Mouse, TabCenter(id), tab_bar_.mapToGlobal(TabCenter(id)));
    QApplication::sendEvent(&tab_bar_, &event);
    const QList<QAction*> actions = tab_bar_.findChild<QMenu*>()->actions();
    for (QAction *action : actions) {
      if (action->text() == text) return action;
    }
    return nullptr;
  }

  FolderPlaylistTabBar tab_bar_;
  QAction new_playlist_;
  QAction load_playlist_;
};

QIcon MakeIcon(const Qt::GlobalColor color) {
  QPixmap pixmap(16, 16);
  pixmap.fill(color);
  return QIcon(pixmap);
}

// Regression test: setting the icon of the active playlist set the icon of every tab, which laid out all the tabs for every tab, so playing and pausing was slow with many playlists.
TEST(PlaylistTabBarActiveIconTest, ChangingActiveIconDoesNotLayOutTabsForEveryTab) {

  constexpr int kTabs = 50;
  CountingPlaylistTabBar tab_bar;
  for (int i = 0; i < kTabs; ++i) {
    tab_bar.InsertTab(i + 1, i, u"Playlist %1"_s.arg(i + 1), false);
  }
  // The tabs are only laid out when the tab bar is visible.
  tab_bar.show();

  const QIcon play_icon = MakeIcon(Qt::green);
  const QIcon pause_icon = MakeIcon(Qt::red);

  // Laying out the tabs measures each tab twice, each change of the icons can lay out the tabs once.
  tab_bar.reset_tab_size_hints();
  tab_bar.SetActiveIcon(5, play_icon);
  EXPECT_LE(tab_bar.tab_size_hints(), 2 * kTabs);

  // Changing the icon of the tab with an icon doesn't lay out the tabs.
  tab_bar.reset_tab_size_hints();
  tab_bar.SetActiveIcon(5, pause_icon);
  EXPECT_EQ(0, tab_bar.tab_size_hints());

  tab_bar.reset_tab_size_hints();
  tab_bar.SetActiveIcon(7, play_icon);
  EXPECT_LE(tab_bar.tab_size_hints(), 4 * kTabs);

  for (int i = 0; i < kTabs; ++i) {
    EXPECT_EQ(i == tab_bar.index_of(7), !tab_bar.tabIcon(i).isNull()) << i;
  }
  EXPECT_EQ(play_icon.cacheKey(), tab_bar.tabIcon(tab_bar.index_of(7)).cacheKey());

  // Stopped.
  tab_bar.reset_tab_size_hints();
  tab_bar.SetActiveIcon(7, QIcon());
  EXPECT_LE(tab_bar.tab_size_hints(), 2 * kTabs);
  for (int i = 0; i < kTabs; ++i) {
    EXPECT_TRUE(tab_bar.tabIcon(i).isNull()) << i;
  }

}

// Regression test: closing a tab which wasn't the current tab, like with its close button, switched to the tab left of it.
TEST_F(PlaylistTabBarTest, ClosingOtherTabKeepsCurrentTab) {

  tab_bar_.setCurrentIndex(0);
  ASSERT_EQ(1, CurrentId());

  Q_EMIT tab_bar_.tabCloseRequested(2);

  ASSERT_EQ(2, tab_bar_.count());
  EXPECT_EQ(1, CurrentId());

}

// Closing the current tab selects the tab left of it.
TEST_F(PlaylistTabBarTest, ClosingCurrentTabSelectsTabLeftOfIt) {

  tab_bar_.setCurrentIndex(2);
  ASSERT_EQ(3, CurrentId());

  Q_EMIT tab_bar_.tabCloseRequested(2);

  ASSERT_EQ(2, tab_bar_.count());
  EXPECT_EQ(2, CurrentId());

}

// Regression test: the time before a hovered tab is selected when dragging wasn't started again for the next tab, so a tab which was only just reached was selected.
TEST_F(PlaylistTabBarTest, DraggingToNextTabStartsHoverTimeAgain) {

  tab_bar_.resize(tab_bar_.sizeHint());
  tab_bar_.show();
  tab_bar_.setCurrentIndex(0);
  ASSERT_EQ(1, CurrentId());

  QMimeData mimedata;
  mimedata.setUrls(QList<QUrl>() << QUrl(u"https://example.com/song"_s));
  const auto tab_center = [this](const int index) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    return QPointF(tab_bar_.tabRect(index).center());
#else
    return tab_bar_.tabRect(index).center();
#endif
  };
  const auto drag_move = [this, &mimedata, tab_center](const int index) {
    QDragMoveEvent event(tab_center(index), Qt::CopyAction, &mimedata, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&tab_bar_, &event);
  };
  QDragEnterEvent drag_enter_event(tab_center(1), Qt::CopyAction, &mimedata, Qt::LeftButton, Qt::NoModifier);
  QCoreApplication::sendEvent(&tab_bar_, &drag_enter_event);
  ASSERT_TRUE(drag_enter_event.isAccepted());

  // No events are handled while sleeping, so the tab can't be selected before moving to the next tab.
  drag_move(1);
  QTest::qSleep(300);
  drag_move(2);
  QElapsedTimer hover_time;
  hover_time.start();
  ASSERT_TRUE(QTest::qWaitFor([this]() { return CurrentId() != 1; }, 5000));
  EXPECT_EQ(3, CurrentId());
  // The timer can be up to 5% early.
  EXPECT_GE(hover_time.elapsed(), 450);

  // Moving within the tab doesn't start the time again, so the tab is selected right away when the time has passed.
  drag_move(1);
  QTest::qSleep(600);
  drag_move(1);
  QCoreApplication::processEvents();
  EXPECT_EQ(2, CurrentId());

}

TEST_F(PlaylistTabBarActionsTest, DoubleClickTabEmitsPlayRequested) {

  QSignalSpy play_spy(&tab_bar_, &PlaylistTabBar::PlayRequested);
  QSignalSpy new_spy(&new_playlist_, &QAction::triggered);

  QTest::mouseDClick(&tab_bar_, Qt::LeftButton, Qt::NoModifier, TabCenter(2));

  ASSERT_EQ(1, play_spy.count());
  EXPECT_EQ(2, play_spy.first().first().toInt());
  EXPECT_EQ(0, new_spy.count());
  EXPECT_FALSE(tab_bar_.findChild<RenameTabLineEdit*>()->isVisible());

}

TEST_F(PlaylistTabBarActionsTest, DoubleClickEmptyAreaCreatesPlaylist) {

  QSignalSpy play_spy(&tab_bar_, &PlaylistTabBar::PlayRequested);
  QSignalSpy new_spy(&new_playlist_, &QAction::triggered);

  QTest::mouseDClick(&tab_bar_, Qt::LeftButton, Qt::NoModifier, QPoint(tab_bar_.width() - 5, tab_bar_.height() / 2));

  EXPECT_EQ(1, new_spy.count());
  EXPECT_EQ(0, play_spy.count());

}

TEST_F(PlaylistTabBarActionsTest, RefreshAndFoldersActionsDisabledWithoutFolders) {

  tab_bar_.set_playlists_with_folders({1});

  QAction *refresh = ContextMenuAction(2, u"Refresh"_s);
  ASSERT_NE(nullptr, refresh);
  EXPECT_FALSE(refresh->isEnabled());
  QAction *folders = ContextMenuAction(2, u"Folders…"_s);
  ASSERT_NE(nullptr, folders);
  EXPECT_FALSE(folders->isEnabled());

}

TEST_F(PlaylistTabBarActionsTest, RefreshActionEmitsRefreshRequested) {

  tab_bar_.set_playlists_with_folders({1, 2});
  QSignalSpy refresh_spy(&tab_bar_, &PlaylistTabBar::RefreshRequested);

  QAction *refresh = ContextMenuAction(2, u"Refresh"_s);
  ASSERT_NE(nullptr, refresh);
  ASSERT_TRUE(refresh->isEnabled());
  refresh->trigger();

  ASSERT_EQ(1, refresh_spy.count());
  EXPECT_EQ(2, refresh_spy.first().first().toInt());

}

TEST_F(PlaylistTabBarActionsTest, FoldersActionEmitsFoldersRequested) {

  tab_bar_.set_playlists_with_folders({3});
  QSignalSpy folders_spy(&tab_bar_, &PlaylistTabBar::FoldersRequested);

  QAction *folders = ContextMenuAction(3, u"Folders…"_s);
  ASSERT_NE(nullptr, folders);
  ASSERT_TRUE(folders->isEnabled());
  folders->trigger();

  ASSERT_EQ(1, folders_spy.count());
  EXPECT_EQ(3, folders_spy.first().first().toInt());

}

}  // namespace
