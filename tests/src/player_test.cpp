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

#include <memory>

#include "gtest_include.h"

#include <gst/gst.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QMetaObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QString>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QUndoStack>
#include <QUrl>
#include <QDateTime>

#include "includes/shared_ptr.h"
#include "core/database.h"
#include "core/player.h"
#include "core/settings.h"
#include "core/song.h"
#include "core/taskmanager.h"
#include "core/urlhandler.h"
#include "core/urlhandlers.h"
#include "engine/enginebase.h"
#include "collection/collectionbackend.h"
#include "collection/collectionmanager.h"
#include "constants/backendsettings.h"
#include "constants/behavioursettings.h"
#include "covermanager/albumcoverloader.h"
#include "covermanager/currentalbumcoverloader.h"
#include "playlist/playlist.h"
#include "playlist/playlistbackend.h"
#include "playlist/playlistcontainer.h"
#include "playlist/playlistitem.h"
#include "playlist/playlistmanager.h"
#include "playlist/playlistsequence.h"
#include "tagreader/tagreaderclient.h"
#include "mock_settingsprovider.h"

using std::make_shared;
using namespace Qt::Literals::StringLiterals;

namespace {

// Records the URLs the player loads, which is the first thing it does when preloading the next track.
class TestUrlHandler : public UrlHandler {
 public:
  QString scheme() const override { return u"test"_s; }
  LoadResult StartLoading(const QUrl &url) override {
    started_urls << url;
    return LoadResult(url, load_asynchronously ? LoadResult::Type::WillLoadAsynchronously : LoadResult::Type::NoMoreTracks);
  }

  QList<QUrl> started_urls;
  bool load_asynchronously = false;
};

// Is in the middle of a track, an engine which doesn't play anything has the position at the end of the track.
class TestEngine : public EngineBase {
 public:
  bool Init() override { return true; }
  State state() const override { return state_; }
  bool Play(const bool pause, const quint64 offset_nanosec) override {
    state_ = pause ? State::Paused : State::Playing;
    play_offsets << offset_nanosec;
    return true;
  }
  void Stop(const bool stop_after = false) override {
    Q_UNUSED(stop_after)
    state_ = State::Idle;
  }
  void Pause() override {
    if (state_ == State::Playing) state_ = State::Paused;
  }
  void Unpause() override {
    if (state_ == State::Paused) state_ = State::Playing;
  }
  void Seek(const quint64 offset_nanosec) override { Q_UNUSED(offset_nanosec) }
  void SetVolumeSW(const uint percent) override { Q_UNUSED(percent) }
  void SetMuteSW(const bool mute) override { Q_UNUSED(mute) }
  qint64 position_nanosec() const override { return position_nanosec_; }
  qint64 length_nanosec() const override { return length_nanosec_; }
  OutputDetailsList GetOutputsList() const override { return OutputDetailsList(); }
  bool ValidOutput(const QString &output) override {
    Q_UNUSED(output)
    return true;
  }
  QString DefaultOutput() const override { return QString(); }
  bool CustomDeviceSupport(const QString &output) const override {
    Q_UNUSED(output)
    return false;
  }
  bool ALSADeviceSupport(const QString &output) const override {
    Q_UNUSED(output)
    return false;
  }
  bool ExclusiveModeSupport(const QString &output) const override {
    Q_UNUSED(output)
    return false;
  }
  bool FadingSupport(const QString &output) const override {
    Q_UNUSED(output)
    return false;
  }
  void StartPreloading(const QUrl &media_url, const QUrl &stream_url, const bool force_stop_at_end, const qint64 beginning_offset_nanosec, const qint64 end_offset_nanosec) override {
    Q_UNUSED(stream_url)
    Q_UNUSED(force_stop_at_end)
    Q_UNUSED(beginning_offset_nanosec)
    Q_UNUSED(end_offset_nanosec)
    preloaded_urls << media_url;
  }

  State state_ = State::Playing;
  qint64 position_nanosec_ = 1'000'000'000LL;
  qint64 length_nanosec_ = 10'000'000'000LL;
  QList<quint64> play_offsets;
  QList<QUrl> preloaded_urls;
};

}  // namespace

// At file scope, since it's a friend of Player.
class PlayerTest : public ::testing::Test {
 protected:
  PlayerTest()
      : tagreader_client_(new TagReaderClient()),
        tagreader_client_thread_(new QThread()),
        sequence_(nullptr, new DummySettingsProvider) {
    tagreader_client_->moveToThread(tagreader_client_thread_);
    tagreader_client_thread_->start();
  }

  ~PlayerTest() override {
    tagreader_client_thread_->exit();
    tagreader_client_thread_->wait(5000);
    delete tagreader_client_thread_;
  }

  void SetUp() override {

    gst_init(nullptr, nullptr);
    ASSERT_TRUE(temp_dir_.isValid());
    music_dir_ = temp_dir_.filePath(u"music"_s);
    ASSERT_TRUE(QDir().mkpath(music_dir_ + u"/Album"_s));

    task_manager_ = make_shared<TaskManager>();
    url_handlers_ = make_shared<UrlHandlers>();
    url_handlers_->Register(&url_handler_);
    database_ = make_shared<Database>(nullptr, nullptr, temp_dir_.filePath(u"strawberry.db"_s));
    collection_backend_ = make_shared<CollectionBackend>();
    collection_backend_->Init(database_, task_manager_, Song::Source::Collection, QLatin1String(CollectionManager::kSongsTable), QLatin1String(CollectionManager::kDirsTable), QLatin1String(CollectionManager::kSubdirsTable));
    playlist_backend_ = make_shared<PlaylistBackend>(database_, tagreader_client_, collection_backend_);
    current_albumcover_loader_ = make_shared<CurrentAlbumCoverLoader>(make_shared<AlbumCoverLoader>(tagreader_client_));

    playlist_manager_ = make_shared<PlaylistManager>(task_manager_, tagreader_client_, url_handlers_, playlist_backend_, collection_backend_, current_albumcover_loader_);
    playlist_manager_->Init(&sequence_, &playlist_container_);
    player_ = make_shared<Player>(task_manager_, url_handlers_, playlist_manager_);

    Playlist *playlist = playlist_manager_->active();
    playlist->InsertItems(PlaylistItemPtrList() << MakeItem(u"first"_s) << MakeItem(u"second"_s));
    playlist->set_current_row(0);

  }

  void TearDown() override {
    player_.reset();
    playlist_manager_.reset();
    QCoreApplication::processEvents();
    database_->Close();
  }

  static PlaylistItemPtr MakeItem(const QString &title) {
    Song song(Song::Source::Stream);
    song.Init(title, u"Artist"_s, u"Album"_s, 123);
    song.set_url(QUrl(u"test:"_s + title));
    return PlaylistItem::NewFromSong(song);
  }

  void TrackAboutToEnd() {
    ASSERT_TRUE(QMetaObject::invokeMethod(&*player_, "TrackAboutToEnd", Qt::DirectConnection));
  }

  void TrackEnded() {
    ASSERT_TRUE(QMetaObject::invokeMethod(&*player_, "TrackEnded", Qt::DirectConnection));
  }

  // Enables auto crossfade, also between tracks of the same album, and starts playing the first track, which is treated as loaded without starting it in the engine.
  void PlayFirstTrackWithAutoCrossfade() {
    Settings s;
    s.beginGroup(BackendSettings::kSettingsGroup);
    s.setValue(BackendSettings::kAutoCrossfadeEnabled, true);
    s.setValue(BackendSettings::kNoCrossfadeSameAlbum, false);
    s.endGroup();
    player_->engine()->ReloadSettings();
    ASSERT_TRUE(player_->engine()->is_autocrossfade_enabled());

    url_handler_.load_asynchronously = true;
    player_->PlayAt(0, false, 0, EngineBase::TrackChangeType::Manual, Playlist::AutoScroll::Never, true);
    ASSERT_TRUE(player_->GetCurrentItem());
    player_->current_track_loading_url_.clear();
    url_handler_.started_urls.clear();
  }

  void PlayTrackLoadingAsynchronously(const int row) {
    url_handler_.load_asynchronously = true;
    player_->PlayAt(row, false, 0, EngineBase::TrackChangeType::Manual, Playlist::AutoScroll::Never, true);
    ASSERT_TRUE(player_->GetCurrentItem());
  }

  void LoadFailed(const QUrl &url) {
    player_->HandleLoadResult(UrlHandler::LoadResult(url, UrlHandler::LoadResult::Type::Error));
  }

  bool PlaysPaused() const { return player_->pause_; }

  bool IsLoading(const QUrl &url) const { return player_->loading_async_.contains(url); }
  QUrl CurrentTrackLoadingUrl() const { return player_->current_track_loading_url_; }

  // Previous restarts the current track when the last press is older than two seconds.
  void UseRestartBehaviourWithLastPressed(const QDateTime &last_pressed) {
    player_->engine_ = make_shared<TestEngine>();
    player_->menu_previousmode_ = BehaviourSettings::PreviousBehaviour::Restart;
    player_->last_pressed_previous_ = last_pressed;
    url_handler_.load_asynchronously = true;
  }

  // Saves that the playlist was playing when exiting, and enables resuming playback.
  static void SavePlaybackStatus(const int playlist_id, const EngineBase::State state = EngineBase::State::Playing) {
    Settings s;
    s.beginGroup(BehaviourSettings::kSettingsGroup);
    s.setValue(BehaviourSettings::kResumePlayback, true);
    s.endGroup();
    s.beginGroup("Player");
    s.setValue("playback_state", static_cast<int>(state));
    s.setValue("playback_playlist", playlist_id);
    s.setValue("playback_position", 0);
    s.endGroup();
  }

  static void RemoveResumeSettings() {
    Settings s;
    s.beginGroup(BehaviourSettings::kSettingsGroup);
    s.remove(BehaviourSettings::kResumePlayback);
    s.endGroup();
    s.beginGroup("Player");
    s.remove("playback_state");
    s.remove("playback_playlist");
    s.remove("playback_position");
    s.endGroup();
  }

  SharedPtr<TestEngine> UseTestEngine() {
    SharedPtr<TestEngine> engine = make_shared<TestEngine>();
    player_->engine_ = engine;
    return engine;
  }

  PlaylistItemPtr MakeFileItem(const QString &title) const {
    const QString path = music_dir_ + u"/Album/"_s + title + u".mp3"_s;
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) file.close();
    Song song(Song::Source::LocalFile);
    song.Init(title, u"Artist"_s, u"Album"_s, 600);
    song.set_url(QUrl::fromLocalFile(path));
    return PlaylistItem::NewFromSong(song);
  }

  static bool DeleteFileAt(const Playlist *playlist, const int row) {
    return QFile::remove(playlist->item_at(row)->OriginalUrl().toLocalFile());
  }

  Playlist *NewFilePlaylist(const QString &name) {
    playlist_manager_->New(name);
    Playlist *playlist = playlist_manager_->current();
    playlist->InsertItems(PlaylistItemPtrList() << MakeFileItem(name + u"1"_s) << MakeFileItem(name + u"2"_s) << MakeFileItem(name + u"3"_s));
    return playlist;
  }

  Playlist *ActivateNewFilePlaylist(const QString &name) {
    Playlist *playlist = NewFilePlaylist(name);
    playlist_manager_->SetActivePlaylist(playlist->id());
    return playlist;
  }

  void PlayRow(const int row) {
    player_->PlayAt(row, false, 0, EngineBase::TrackChangeType::Manual, Playlist::AutoScroll::Never, true);
  }

  void EngineStateChanged(const EngineBase::State state) { player_->EngineStateChanged(state); }

  void InvalidSongRequested(const QUrl &url) { player_->InvalidSongRequested(url); }

  void EnableGreyout() { player_->greyout_ = true; }

  QTimer *BookmarkTimer() const { return player_->bookmark_timer_; }

  static void RemoveCrossfadeSettings() {
    Settings s;
    s.beginGroup(BackendSettings::kSettingsGroup);
    s.remove(BackendSettings::kAutoCrossfadeEnabled);
    s.remove(BackendSettings::kNoCrossfadeSameAlbum);
    s.endGroup();
  }

  QTemporaryDir temp_dir_;
  QString music_dir_;
  TestUrlHandler url_handler_;
  SharedPtr<TagReaderClient> tagreader_client_;
  QThread *tagreader_client_thread_;
  PlaylistSequence sequence_;
  PlaylistContainer playlist_container_;
  SharedPtr<TaskManager> task_manager_;
  SharedPtr<UrlHandlers> url_handlers_;
  SharedPtr<Database> database_;
  SharedPtr<CollectionBackend> collection_backend_;
  SharedPtr<PlaylistBackend> playlist_backend_;
  SharedPtr<CurrentAlbumCoverLoader> current_albumcover_loader_;
  SharedPtr<PlaylistManager> playlist_manager_;
  SharedPtr<Player> player_;
};

namespace {

// The next track is preloaded when the current track is about to end.
TEST_F(PlayerTest, PreloadsNextTrack) {

  TrackAboutToEnd();

  EXPECT_EQ(QList<QUrl>() << QUrl(u"test:second"_s), url_handler_.started_urls);

}

// Regression test: the end of the previous track, which the engine plays until the track is loaded, was taken for the end of the track being loaded, which was skipped.
TEST_F(PlayerTest, EndOfPreviousTrackDoesNotSkipLoadingTrack) {

  PlayTrackLoadingAsynchronously(1);
  url_handler_.started_urls.clear();

  TrackEnded();

  EXPECT_EQ(1, playlist_manager_->active()->current_row());
  EXPECT_TRUE(player_->GetCurrentItem());
  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

}

// Regression test: a URL which was loading when its URL handler was unregistered, like when the streaming service was disabled, was never loaded again, since the URL handler didn't complete the load anymore.
TEST_F(PlayerTest, UnregisteredUrlHandlerDoesNotKeepUrlLoading) {

  PlayTrackLoadingAsynchronously(1);
  const QUrl url(u"test:second"_s);
  ASSERT_TRUE(IsLoading(url));

  url_handlers_->Unregister(&url_handler_);
  EXPECT_FALSE(IsLoading(url));
  EXPECT_TRUE(CurrentTrackLoadingUrl().isEmpty());

  // The URL is loaded again when the URL handler is registered again.
  url_handlers_->Register(&url_handler_);
  url_handler_.started_urls.clear();
  PlayTrackLoadingAsynchronously(1);
  EXPECT_EQ(QList<QUrl>() << url, url_handler_.started_urls);

}

// The track can already be loading when it's preloaded as the next track.
TEST_F(PlayerTest, EndOfPreviousTrackDoesNotSkipTrackAlreadyLoading) {

  PlayTrackLoadingAsynchronously(1);
  PlayTrackLoadingAsynchronously(1);
  url_handler_.started_urls.clear();

  TrackEnded();

  EXPECT_EQ(1, playlist_manager_->active()->current_row());
  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

}

TEST_F(PlayerTest, PreviousTrackAboutToEndDoesNotPreloadWhileLoading) {

  PlayTrackLoadingAsynchronously(0);
  url_handler_.started_urls.clear();

  TrackAboutToEnd();

  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

}

// When the track finished loading, the end of a track is the end of that track again.
TEST_F(PlayerTest, TrackEndedChangesTrackAfterLoadFinished) {

  PlayTrackLoadingAsynchronously(0);
  LoadFailed(QUrl(u"test:first"_s));

  TrackEnded();

  EXPECT_EQ(1, playlist_manager_->active()->current_row());

}

// Regression test: restarting the current track with Previous counted as skipping it.
TEST_F(PlayerTest, PreviousRestartingTrackDoesNotCountSkip) {

  UseRestartBehaviourWithLastPressed(QDateTime::currentDateTime().addSecs(-10));
  player_->PlayAt(0, false, 0, EngineBase::TrackChangeType::Manual, Playlist::AutoScroll::Never, true);
  url_handler_.started_urls.clear();
  QSignalSpy spy_skipped(&*player_, &Player::TrackSkipped);

  player_->Previous();

  EXPECT_EQ(0, spy_skipped.count());
  EXPECT_EQ(0, playlist_manager_->active()->current_row());

}

// Going to another track with Previous is still a skip.
TEST_F(PlayerTest, PreviousChangingTrackCountsSkip) {

  UseRestartBehaviourWithLastPressed(QDateTime::currentDateTime());
  player_->PlayAt(1, false, 0, EngineBase::TrackChangeType::Manual, Playlist::AutoScroll::Never, true);
  QSignalSpy spy_skipped(&*player_, &Player::TrackSkipped);

  player_->Previous();

  EXPECT_EQ(1, spy_skipped.count());

}

// Regression test: with "Stop after this track", the next track was preloaded, or crossfaded into, which stopped the track seconds before it ended.
TEST_F(PlayerTest, DoesNotPreloadNextTrackWhenStoppingAfterCurrent) {

  player_->StopAfterCurrent();

  TrackAboutToEnd();

  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

}

// With auto crossfade, the next track starts when the current track is about to end.
TEST_F(PlayerTest, AutoCrossfadeStartsNextTrack) {

  const auto cleanup = qScopeGuard([]() { RemoveCrossfadeSettings(); });
  PlayFirstTrackWithAutoCrossfade();

  TrackAboutToEnd();

  EXPECT_EQ(1, playlist_manager_->active()->current_row());
  EXPECT_EQ(QList<QUrl>() << QUrl(u"test:second"_s), url_handler_.started_urls);

}

// Regression test: with auto crossfade and "Stop after this track", playback stopped when the track was about to end, seconds before it ended.
TEST_F(PlayerTest, AutoCrossfadeKeepsPlayingUntilTrackEndedWhenStoppingAfterCurrent) {

  const auto cleanup = qScopeGuard([]() { RemoveCrossfadeSettings(); });
  PlayFirstTrackWithAutoCrossfade();
  player_->StopAfterCurrent();
  Playlist *playlist = playlist_manager_->active();

  TrackAboutToEnd();

  EXPECT_TRUE(player_->GetCurrentItem());
  EXPECT_EQ(0, playlist->current_row());
  EXPECT_TRUE(playlist->stop_after_current());

  TrackEnded();

  EXPECT_FALSE(player_->GetCurrentItem());
  EXPECT_EQ(-1, playlist->current_row());
  EXPECT_FALSE(playlist->stop_after_current());
  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

}

// Regression test: playback was only resumed when the playlist that was playing was also the playlist shown when exiting.
TEST_F(PlayerTest, ResumesPlaybackOnPlaylistWhichIsNotCurrent) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  const int first_id = playlist_manager_->current_id();
  playlist_manager_->New(u"Second"_s);
  const int second_id = playlist_manager_->current_id();
  playlist_manager_->playlist(second_id)->InsertItems(PlaylistItemPtrList() << MakeItem(u"other"_s));
  playlist_manager_->SetCurrentPlaylist(first_id);
  url_handler_.load_asynchronously = true;
  SavePlaybackStatus(second_id);

  player_->PlaylistsLoaded();

  EXPECT_EQ(second_id, playlist_manager_->current_id());
  EXPECT_EQ(second_id, playlist_manager_->active_id());
  EXPECT_EQ(QList<QUrl>() << QUrl(u"test:other"_s), url_handler_.started_urls);

}

// Regression test: the saved playback replaced a playlist requested at startup, like with --play-playlist, which is handled before resuming.
TEST_F(PlayerTest, DoesNotResumePlaybackOverRequestedPlaylist) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  const int first_id = playlist_manager_->current_id();
  playlist_manager_->New(u"Second"_s);
  const int second_id = playlist_manager_->current_id();
  playlist_manager_->playlist(second_id)->InsertItems(PlaylistItemPtrList() << MakeItem(u"other"_s));
  url_handler_.load_asynchronously = true;
  SavePlaybackStatus(first_id);

  player_->PlayPlaylist(u"Second"_s);
  player_->PlaylistsLoaded();

  EXPECT_EQ(second_id, playlist_manager_->current_id());
  EXPECT_EQ(second_id, playlist_manager_->active_id());
  EXPECT_EQ(QList<QUrl>() << QUrl(u"test:other"_s), url_handler_.started_urls);

  // The saved playback is used up, so it isn't resumed the next time either.
  Settings s;
  s.beginGroup("Player");
  EXPECT_EQ(-1, s.value("playback_playlist").toInt());
  s.endGroup();

}

// Regression test: an empty playlist requested at startup doesn't set the current item, so it was replaced by the saved playback.
TEST_F(PlayerTest, DoesNotResumePlaybackOverRequestedEmptyPlaylist) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  const int first_id = playlist_manager_->current_id();
  playlist_manager_->New(u"Empty"_s);
  const int empty_id = playlist_manager_->current_id();
  url_handler_.load_asynchronously = true;
  SavePlaybackStatus(first_id);

  player_->PlayPlaylist(u"Empty"_s);
  player_->PlaylistsLoaded();

  EXPECT_EQ(empty_id, playlist_manager_->current_id());
  EXPECT_EQ(empty_id, playlist_manager_->active_id());
  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

}

// A requested playlist which doesn't exist doesn't prevent resuming.
TEST_F(PlayerTest, ResumesPlaybackWhenRequestedPlaylistIsNotFound) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  url_handler_.load_asynchronously = true;
  SavePlaybackStatus(playlist_manager_->current_id());

  player_->PlayPlaylist(u"Missing"_s);
  player_->PlaylistsLoaded();

  EXPECT_EQ(QList<QUrl>() << QUrl(u"test:first"_s), url_handler_.started_urls);

}

// Regression test: starting with --play while the saved playback was paused left the track paused.
TEST_F(PlayerTest, PlayRequestDoesNotResumePaused) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  url_handler_.load_asynchronously = true;
  SavePlaybackStatus(playlist_manager_->current_id(), EngineBase::State::Paused);

  player_->Play();
  player_->PlaylistsLoaded();

  EXPECT_EQ(QList<QUrl>() << QUrl(u"test:first"_s), url_handler_.started_urls);
  EXPECT_FALSE(PlaysPaused());

}

TEST_F(PlayerTest, ResumesPausedPlayback) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  url_handler_.load_asynchronously = true;
  SavePlaybackStatus(playlist_manager_->current_id(), EngineBase::State::Paused);

  player_->PlaylistsLoaded();

  EXPECT_EQ(QList<QUrl>() << QUrl(u"test:first"_s), url_handler_.started_urls);
  EXPECT_TRUE(PlaysPaused());

}

// Regression test: the saved playback switched away from the playlist that files passed on the command line are inserted into and played from.
TEST_F(PlayerTest, DoesNotResumePlaybackWhenFilesWillBePlayed) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  const int first_id = playlist_manager_->current_id();
  playlist_manager_->New(u"Second"_s);
  const int second_id = playlist_manager_->current_id();
  url_handler_.load_asynchronously = true;
  SavePlaybackStatus(first_id);

  player_->SkipResumePlayback();
  player_->PlaylistsLoaded();

  EXPECT_EQ(second_id, playlist_manager_->current_id());
  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

  // The saved playback is used up, so it isn't resumed the next time either.
  Settings s;
  s.beginGroup("Player");
  EXPECT_EQ(-1, s.value("playback_playlist").toInt());
  s.endGroup();

}

// A playlist that isn't open anymore can't be resumed.
TEST_F(PlayerTest, DoesNotResumePlaybackOnClosedPlaylist) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  const int current_id = playlist_manager_->current_id();
  SavePlaybackStatus(current_id + 1000);

  player_->PlaylistsLoaded();

  EXPECT_EQ(current_id, playlist_manager_->current_id());
  EXPECT_TRUE(url_handler_.started_urls.isEmpty());

}

TEST_F(PlayerTest, PauseSavesBookmark) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  ActivateNewFilePlaylist(u"A"_s);
  PlayRow(1);
  engine->position_nanosec_ = 42'000'000'000LL;

  player_->Pause();

  EXPECT_EQ(1, playlist_manager_->active()->bookmark_row());
  EXPECT_EQ(42000, playlist_manager_->active()->bookmark_position_ms());

}

TEST_F(PlayerTest, StopSavesBookmark) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(1);
  engine->position_nanosec_ = 15'000'000'000LL;

  player_->Stop();

  EXPECT_EQ(1, playlist->bookmark_row());
  EXPECT_EQ(15000, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, UnseekableTrackSavesBookmarkAtZero) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(1);
  engine->length_nanosec_ = 0;
  engine->position_nanosec_ = 42'000'000'000LL;

  player_->Stop();

  EXPECT_EQ(1, playlist->bookmark_row());
  EXPECT_EQ(0, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, PeriodicSaveOnlyWhilePlaying) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(0);
  EngineStateChanged(EngineBase::State::Playing);
  ASSERT_TRUE(BookmarkTimer()->isActive());
  EXPECT_EQ(5000, BookmarkTimer()->interval());

  engine->position_nanosec_ = 7'000'000'000LL;
  BookmarkTimer()->setInterval(1);
  QSignalSpy spy_timeout(BookmarkTimer(), &QTimer::timeout);
  ASSERT_TRUE(spy_timeout.wait(1000));

  EXPECT_EQ(0, playlist->bookmark_row());
  EXPECT_EQ(7000, playlist->bookmark_position_ms());

  engine->position_nanosec_ = 8'000'000'000LL;
  player_->Pause();
  EngineStateChanged(EngineBase::State::Paused);
  EXPECT_FALSE(BookmarkTimer()->isActive());
  EXPECT_EQ(8000, playlist->bookmark_position_ms());

  EXPECT_FALSE(player_->SaveBookmark());
  EXPECT_FALSE(playlist_manager_->active()->SetBookmark(0, 8000));

}

TEST_F(PlayerTest, SaveBookmarkQueuesWriteOnlyWhenChanged) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  ActivateNewFilePlaylist(u"A"_s);
  PlayRow(0);
  engine->position_nanosec_ = 3'000'000'000LL;

  EXPECT_TRUE(player_->SaveBookmark());
  EXPECT_FALSE(player_->SaveBookmark());

}

TEST_F(PlayerTest, ResumeOffsetUsesLivePositionForPlayingBookmarkedTrack) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(1);
  engine->position_nanosec_ = 10'000'000'000LL;
  player_->SaveBookmark();
  engine->position_nanosec_ = 13'000'000'000LL;

  EXPECT_EQ(13000ULL * 1000000ULL, player_->ResumeOffsetNanosecFor(playlist, 1));

  player_->Pause();
  engine->position_nanosec_ = 14'000'000'000LL;

  EXPECT_EQ(14000ULL * 1000000ULL, player_->ResumeOffsetNanosecFor(playlist, 1));

}

TEST_F(PlayerTest, ResumeOffsetForOtherRowIsZero) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(1);
  engine->position_nanosec_ = 10'000'000'000LL;

  EXPECT_EQ(0ULL, player_->ResumeOffsetNanosecFor(playlist, 2));

}

TEST_F(PlayerTest, ResumeOffsetUsesStoredBookmarkOfOtherPlaylist) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  ActivateNewFilePlaylist(u"A"_s);
  Playlist *playlist_b = NewFilePlaylist(u"B"_s);
  playlist_b->SetBookmark(2, 20000);
  PlayRow(0);
  engine->position_nanosec_ = 10'000'000'000LL;

  EXPECT_EQ(20000ULL * 1000000ULL, player_->ResumeOffsetNanosecFor(playlist_b, 2));
  EXPECT_EQ(0ULL, player_->ResumeOffsetNanosecFor(playlist_b, 1));

}

TEST_F(PlayerTest, StopAfterCurrentMovesBookmarkToNextAtZero) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(0);
  player_->StopAfterCurrent();
  engine->position_nanosec_ = 599'000'000'000LL;
  player_->SaveBookmark();

  TrackEnded();

  EXPECT_FALSE(player_->GetCurrentItem());
  EXPECT_EQ(1, playlist->bookmark_row());
  EXPECT_EQ(0, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, PlayFromIdleResumesBookmark) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  engine->state_ = EngineBase::State::Idle;
  Playlist *playlist = NewFilePlaylist(u"A"_s);
  playlist->SetBookmark(2, 30000);

  player_->PlayPause();

  EXPECT_EQ(playlist->id(), playlist_manager_->active_id());
  EXPECT_EQ(2, playlist->current_row());
  EXPECT_EQ(QList<quint64>() << 30000ULL * 1000000ULL, engine->play_offsets);

}

TEST_F(PlayerTest, PlayPlaylistFromBookmarkSwitchesAndSavesOld) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist_a = ActivateNewFilePlaylist(u"A"_s);
  Playlist *playlist_b = NewFilePlaylist(u"B"_s);
  playlist_b->SetBookmark(1, 20000);
  PlayRow(0);
  engine->position_nanosec_ = 10'000'000'000LL;
  engine->play_offsets.clear();

  player_->PlayPlaylistFromBookmark(playlist_b->id());

  EXPECT_EQ(0, playlist_a->bookmark_row());
  EXPECT_EQ(10000, playlist_a->bookmark_position_ms());
  EXPECT_EQ(playlist_b->id(), playlist_manager_->active_id());
  EXPECT_EQ(playlist_b->id(), playlist_manager_->current_id());
  EXPECT_EQ(1, playlist_b->current_row());
  EXPECT_EQ(QList<quint64>() << 20000ULL * 1000000ULL, engine->play_offsets);

}

TEST_F(PlayerTest, PlayPlaylistFromBookmarkNoopWhenAlreadyActive) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(1);
  engine->position_nanosec_ = 10'000'000'000LL;
  engine->play_offsets.clear();

  player_->PlayPlaylistFromBookmark(playlist->id());
  player_->Pause();
  player_->PlayPlaylistFromBookmark(playlist->id());

  EXPECT_TRUE(engine->play_offsets.isEmpty());
  EXPECT_EQ(1, playlist->current_row());
  EXPECT_EQ(EngineBase::State::Paused, engine->state());

}

TEST_F(PlayerTest, PlayPlaylistFromBookmarkWithoutBookmarkStartsFirstRow) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  ActivateNewFilePlaylist(u"A"_s);
  Playlist *playlist_b = NewFilePlaylist(u"B"_s);
  PlayRow(2);
  engine->play_offsets.clear();

  player_->PlayPlaylistFromBookmark(playlist_b->id());

  EXPECT_EQ(0, playlist_b->current_row());
  EXPECT_EQ(QList<quint64>() << 0ULL, engine->play_offsets);

}

TEST_F(PlayerTest, PlayAtInOtherPlaylistSavesOldBookmark) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist_a = ActivateNewFilePlaylist(u"A"_s);
  Playlist *playlist_b = NewFilePlaylist(u"B"_s);
  PlayRow(2);
  engine->position_nanosec_ = 33'000'000'000LL;

  playlist_manager_->SetActiveToCurrent();
  PlayRow(1);

  EXPECT_EQ(2, playlist_a->bookmark_row());
  EXPECT_EQ(33000, playlist_a->bookmark_position_ms());
  EXPECT_EQ(1, playlist_b->bookmark_row());
  EXPECT_EQ(0, playlist_b->bookmark_position_ms());

}

TEST_F(PlayerTest, TrackEndMovesBookmarkToNextAtZero) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(0);
  engine->position_nanosec_ = 599'000'000'000LL;
  player_->SaveBookmark();

  TrackEnded();

  EXPECT_EQ(1, playlist->bookmark_row());
  EXPECT_EQ(0, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, LastTrackEndKeepsBookmarkOnLastRowAtZero) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(2);
  engine->position_nanosec_ = 599'000'000'000LL;
  player_->SaveBookmark();
  ASSERT_EQ(599000, playlist->bookmark_position_ms());

  TrackEnded();

  EXPECT_FALSE(player_->GetCurrentItem());
  EXPECT_EQ(2, playlist->bookmark_row());
  EXPECT_EQ(0, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, ResumePlaybackUsesBookmark) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  SharedPtr<TestEngine> engine = UseTestEngine();
  engine->state_ = EngineBase::State::Idle;
  Playlist *playlist = NewFilePlaylist(u"A"_s);
  playlist->SetBookmark(2, 30000);
  SavePlaybackStatus(playlist->id());

  player_->PlaylistsLoaded();

  EXPECT_EQ(playlist->id(), playlist_manager_->active_id());
  EXPECT_EQ(2, playlist->current_row());
  EXPECT_EQ(QList<quint64>() << 30000ULL * 1000000ULL, engine->play_offsets);

}

TEST_F(PlayerTest, ResumePausedPlaybackUsesBookmark) {

  const auto cleanup = qScopeGuard([]() { RemoveResumeSettings(); });
  SharedPtr<TestEngine> engine = UseTestEngine();
  engine->state_ = EngineBase::State::Idle;
  Playlist *playlist = NewFilePlaylist(u"A"_s);
  playlist->SetBookmark(1, 12000);
  SavePlaybackStatus(playlist->id(), EngineBase::State::Paused);

  player_->PlaylistsLoaded();

  EXPECT_EQ(1, playlist->current_row());
  EXPECT_EQ(QList<quint64>() << 12000ULL * 1000000ULL, engine->play_offsets);
  EXPECT_EQ(EngineBase::State::Paused, engine->state());

}

TEST_F(PlayerTest, MissingNextIsRemovedAndSkipped) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  const QUrl third = playlist->item_at(2)->OriginalUrl();
  PlayRow(0);
  ASSERT_LT(0, playlist->undo_stack()->count());
  ASSERT_TRUE(DeleteFileAt(playlist, 1));

  player_->Next();

  EXPECT_EQ(2, playlist->rowCount());
  EXPECT_EQ(third, engine->media_url());
  EXPECT_EQ(EngineBase::State::Playing, engine->state());
  EXPECT_EQ(1, playlist->current_row());
  EXPECT_EQ(0, playlist->undo_stack()->count());

}

TEST_F(PlayerTest, MissingCurrentOnResumeIsRemoved) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  engine->state_ = EngineBase::State::Idle;
  Playlist *playlist = NewFilePlaylist(u"A"_s);
  const QUrl third = playlist->item_at(2)->OriginalUrl();
  playlist->SetBookmark(1, 30000);
  ASSERT_TRUE(DeleteFileAt(playlist, 1));

  player_->PlayPause();

  EXPECT_EQ(2, playlist->rowCount());
  EXPECT_EQ(third, engine->media_url());
  EXPECT_EQ(QList<quint64>() << 0ULL, engine->play_offsets);
  EXPECT_EQ(1, playlist->bookmark_row());
  EXPECT_EQ(0, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, UnreachableFolderStopsWithoutRemoving) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  playlist->SetFolders(QStringList() << music_dir_);
  PlayRow(0);
  engine->position_nanosec_ = 20'000'000'000LL;
  player_->SaveBookmark();
  QSignalSpy spy_error(&*player_, &Player::Error);
  ASSERT_TRUE(QDir().rename(music_dir_, temp_dir_.filePath(u"moved"_s)));

  player_->Next();

  EXPECT_EQ(3, playlist->rowCount());
  EXPECT_EQ(EngineBase::State::Idle, engine->state());
  EXPECT_FALSE(player_->GetCurrentItem());
  ASSERT_EQ(1, spy_error.count());
  EXPECT_EQ(u"Can't reach "_s + QDir::cleanPath(music_dir_) + u"; nothing was removed"_s, spy_error.at(0).at(0).toString());
  EXPECT_EQ(0, playlist->bookmark_row());
  EXPECT_EQ(20000, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, AllMissingStopsCleanly) {

  const auto cleanup = qScopeGuard([this]() { sequence_.SetRepeatMode(PlaylistSequence::RepeatMode::Off); });
  sequence_.SetRepeatMode(PlaylistSequence::RepeatMode::Playlist);
  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(0);
  for (int row = 0; row < playlist->rowCount(); ++row) {
    ASSERT_TRUE(DeleteFileAt(playlist, row));
  }

  player_->Next();

  EXPECT_EQ(0, playlist->rowCount());
  EXPECT_EQ(EngineBase::State::Idle, engine->state());
  EXPECT_FALSE(player_->GetCurrentItem());
  EXPECT_EQ(-1, playlist->bookmark_row());

}

TEST_F(PlayerTest, MissingPreviousIsRemovedAndGoesBackwards) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  const QUrl first = playlist->item_at(0)->OriginalUrl();
  PlayRow(0);
  PlayRow(1);
  PlayRow(2);
  ASSERT_TRUE(DeleteFileAt(playlist, 1));

  player_->Previous();

  EXPECT_EQ(2, playlist->rowCount());
  EXPECT_EQ(first, engine->media_url());
  EXPECT_EQ(0, playlist->current_row());

}

TEST_F(PlayerTest, InvalidSongForMissingFileRemovesItAndContinues) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  const QUrl first = playlist->item_at(0)->OriginalUrl();
  const QUrl second = playlist->item_at(1)->OriginalUrl();
  PlayRow(0);
  EnableGreyout();
  QSignalSpy spy_processed(&*player_, &Player::SongChangeRequestProcessed);
  ASSERT_TRUE(DeleteFileAt(playlist, 0));

  InvalidSongRequested(first);

  EXPECT_EQ(2, playlist->rowCount());
  EXPECT_EQ(second, engine->media_url());
  EXPECT_EQ(0, spy_processed.count());

}

TEST_F(PlayerTest, DoesNotPreloadMissingNextFile) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  const QUrl second = playlist->item_at(1)->OriginalUrl();
  PlayRow(0);

  TrackAboutToEnd();
  ASSERT_EQ(QList<QUrl>() << second, engine->preloaded_urls);
  engine->preloaded_urls.clear();
  ASSERT_TRUE(DeleteFileAt(playlist, 1));

  TrackAboutToEnd();

  EXPECT_TRUE(engine->preloaded_urls.isEmpty());
  EXPECT_EQ(3, playlist->rowCount());

}

TEST_F(PlayerTest, AutoAdvanceOntoMissingLastItemsFinishesPlaylist) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(0);
  engine->position_nanosec_ = 599'000'000'000LL;
  player_->SaveBookmark();
  ASSERT_EQ(599000, playlist->bookmark_position_ms());
  ASSERT_TRUE(DeleteFileAt(playlist, 1));
  ASSERT_TRUE(DeleteFileAt(playlist, 2));
  QSignalSpy spy_finished(&*player_, &Player::PlaylistFinished);

  TrackEnded();

  EXPECT_EQ(1, playlist->rowCount());
  EXPECT_EQ(EngineBase::State::Idle, engine->state());
  EXPECT_FALSE(player_->GetCurrentItem());
  EXPECT_EQ(1, spy_finished.count());
  EXPECT_EQ(0, playlist->bookmark_row());
  EXPECT_EQ(0, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, ManualNextOntoMissingLastItemsSavesBookmark) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  PlayRow(0);
  engine->position_nanosec_ = 42'000'000'000LL;
  ASSERT_TRUE(DeleteFileAt(playlist, 1));
  ASSERT_TRUE(DeleteFileAt(playlist, 2));

  player_->Next();

  EXPECT_EQ(1, playlist->rowCount());
  EXPECT_EQ(EngineBase::State::Idle, engine->state());
  EXPECT_FALSE(player_->GetCurrentItem());
  EXPECT_EQ(0, playlist->bookmark_row());
  EXPECT_EQ(42000, playlist->bookmark_position_ms());

}

TEST_F(PlayerTest, RenamingPlayingFileKeepsSavingBookmark) {

  SharedPtr<TestEngine> engine = UseTestEngine();
  Playlist *playlist = ActivateNewFilePlaylist(u"A"_s);
  for (int row = 0; row < playlist->rowCount(); ++row) {
    Song song = playlist->item_at(row)->OriginalMetadata();
    const QFileInfo info(song.url().toLocalFile());
    song.set_filesize(info.size());
    song.set_mtime(info.lastModified().toSecsSinceEpoch());
    playlist->item_at(row)->SetOriginalMetadata(song);
  }
  playlist->SetFolders(QStringList() << music_dir_);
  PlayRow(1);
  const QUrl renamed = QUrl::fromLocalFile(QDir::cleanPath(music_dir_ + u"/Album/renamed.mp3"_s));
  ASSERT_TRUE(QFile::rename(playlist->item_at(1)->OriginalUrl().toLocalFile(), renamed.toLocalFile()));

  QSignalSpy spy_refresh(playlist, &Playlist::RefreshFinished);
  playlist->Refresh();
  ASSERT_TRUE(spy_refresh.wait(5000));
  ASSERT_EQ(renamed, playlist->item_at(1)->OriginalUrl());

  engine->position_nanosec_ = 42'000'000'000LL;
  player_->Pause();

  EXPECT_EQ(1, playlist->bookmark_row());
  EXPECT_EQ(42000, playlist->bookmark_position_ms());

}

}  // namespace
