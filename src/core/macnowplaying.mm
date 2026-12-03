#include "macnowplaying.h"

#import <AppKit/AppKit.h>
#import <MediaPlayer/MediaPlayer.h>

#include <functional>

#include <QMetaObject>

#include "constants/timeconstants.h"
#include "core/player.h"
#include "engine/enginebase.h"

namespace {

MPRemoteCommandHandlerStatus Dispatch(QObject *context, std::function<void()> action) {

  QMetaObject::invokeMethod(context, std::move(action), Qt::QueuedConnection);
  return MPRemoteCommandHandlerStatusSuccess;

}

NSImage *ToNSImage(const QImage &image) {

  if (image.isNull()) return nil;

  CGImageRef cg_image = image.toCGImage();
  if (!cg_image) return nil;

  NSImage *ns_image = [[NSImage alloc] initWithCGImage:cg_image size:NSMakeSize(image.width(), image.height())];
  CGImageRelease(cg_image);
  return [ns_image autorelease];

}

}

MacNowPlaying::MacNowPlaying(SharedPtr<Player> player, QObject *parent) : QObject(parent), player_(player), playing_(false), last_elapsed_(0.0) {

  RegisterCommands();

  QObject::connect(&*player_, &Player::Playing, this, &MacNowPlaying::MarkPlaying);
  QObject::connect(&*player_, &Player::Resumed, this, &MacNowPlaying::MarkPlaying);
  QObject::connect(&*player_, &Player::Paused, this, &MacNowPlaying::MarkPaused);
  QObject::connect(&*player_, &Player::Seeked, this, &MacNowPlaying::Seeked);
  QObject::connect(&*player_, &Player::Stopped, this, &MacNowPlaying::MarkStopped);

}

MacNowPlaying::~MacNowPlaying() {

  UnregisterCommands();
  [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = nil;

}

void MacNowPlaying::RegisterCommands() {

  MPRemoteCommandCenter *center = [MPRemoteCommandCenter sharedCommandCenter];
  QObject *context = this;
  SharedPtr<Player> player = player_;

  [center.playCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    Q_UNUSED(event);
    return Dispatch(context, [player]() {
      if (player->engine()->state() != EngineBase::State::Playing) player->PlayPauseHelper();
    });
  }];

  [center.pauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    Q_UNUSED(event);
    return Dispatch(context, [player]() {
      if (player->engine()->state() == EngineBase::State::Playing) player->Pause();
    });
  }];

  [center.togglePlayPauseCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    Q_UNUSED(event);
    return Dispatch(context, [player]() { player->PlayPauseHelper(); });
  }];

  [center.nextTrackCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    Q_UNUSED(event);
    return Dispatch(context, [player]() { player->Next(); });
  }];

  [center.previousTrackCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    Q_UNUSED(event);
    return Dispatch(context, [player]() { player->Previous(); });
  }];

  [center.changePlaybackPositionCommand addTargetWithHandler:^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent *event) {
    const NSTimeInterval position = static_cast<MPChangePlaybackPositionCommandEvent*>(event).positionTime;
    const quint64 position_nanosec = static_cast<quint64>(qMax(0.0, position) * static_cast<double>(kNsecPerSec));
    return Dispatch(context, [player, position_nanosec]() { player->SeekToNanosec(position_nanosec); });
  }];

  center.playCommand.enabled = YES;
  center.pauseCommand.enabled = YES;
  center.togglePlayPauseCommand.enabled = YES;
  center.nextTrackCommand.enabled = YES;
  center.previousTrackCommand.enabled = YES;
  center.changePlaybackPositionCommand.enabled = YES;
  center.skipForwardCommand.enabled = NO;
  center.skipBackwardCommand.enabled = NO;
  center.seekForwardCommand.enabled = NO;
  center.seekBackwardCommand.enabled = NO;

}

void MacNowPlaying::UnregisterCommands() {

  MPRemoteCommandCenter *center = [MPRemoteCommandCenter sharedCommandCenter];
  [center.playCommand removeTarget:nil];
  [center.pauseCommand removeTarget:nil];
  [center.togglePlayPauseCommand removeTarget:nil];
  [center.nextTrackCommand removeTarget:nil];
  [center.previousTrackCommand removeTarget:nil];
  [center.changePlaybackPositionCommand removeTarget:nil];

}

void MacNowPlaying::SongChanged(const Song &song) {

  if (song.url() != song_.url() || song.beginning_nanosec() != song_.beginning_nanosec()) {
    cover_ = QImage();
  }
  song_ = song;
  PublishTrack();

}

void MacNowPlaying::AlbumCoverLoaded(const Song &song, const AlbumCoverLoaderResult &result) {

  if (song.url() != song_.url()) return;

  cover_ = result.album_cover.image;
  PublishTrack();

}

void MacNowPlaying::PublishTrack() {

  if (!song_.is_valid()) return;

  NSMutableDictionary *info = [NSMutableDictionary dictionary];
  info[MPMediaItemPropertyTitle] = song_.PrettyTitle().toNSString();

  const QString &artist = song_.artist().isEmpty() ? song_.effective_albumartist() : song_.artist();
  if (!artist.isEmpty()) info[MPMediaItemPropertyArtist] = artist.toNSString();
  if (!song_.album().isEmpty()) info[MPMediaItemPropertyAlbumTitle] = song_.album().toNSString();
  if (song_.length_nanosec() > 0) {
    info[MPMediaItemPropertyPlaybackDuration] = @(static_cast<double>(song_.length_nanosec()) / static_cast<double>(kNsecPerSec));
  }

  NSImage *artwork_image = ToNSImage(cover_);
  if (artwork_image) {
    info[MPMediaItemPropertyArtwork] = [[[MPMediaItemArtwork alloc] initWithBoundsSize:artwork_image.size requestHandler:^NSImage *(CGSize size) {
      Q_UNUSED(size);
      return artwork_image;
    }] autorelease];
  }

  [MPNowPlayingInfoCenter defaultCenter].nowPlayingInfo = info;
  PublishPlaybackState();

}

void MacNowPlaying::MarkPlaying() {

  playing_ = true;
  PublishPlaybackState();

}

void MacNowPlaying::MarkPaused() {

  playing_ = false;
  PublishPlaybackState();

}

void MacNowPlaying::PublishPlaybackState() {

  PublishPlaybackStateAt(static_cast<double>(qMax(0LL, player_->engine()->position_nanosec() - song_.beginning_nanosec())) / static_cast<double>(kNsecPerSec));

}

void MacNowPlaying::Seeked(const qint64 microseconds) {

  PublishPlaybackStateAt(static_cast<double>(qMax(0LL, microseconds)) / 1000000.0);

}

void MacNowPlaying::PublishPlaybackStateAt(const double elapsed) {

  MPNowPlayingInfoCenter *center = [MPNowPlayingInfoCenter defaultCenter];
  const bool playing = playing_;

  if (!center.nowPlayingInfo) {
    if (!song_.is_valid()) return;
    PublishTrack();
    return;
  }

  NSMutableDictionary *info = [center.nowPlayingInfo mutableCopy];
  info[MPNowPlayingInfoPropertyElapsedPlaybackTime] = @(elapsed);
  info[MPNowPlayingInfoPropertyPlaybackRate] = @(playing ? 1.0 : 0.0);
  center.nowPlayingInfo = info;
  [info release];

  center.playbackState = playing ? MPNowPlayingPlaybackStatePlaying : MPNowPlayingPlaybackStatePaused;

  last_elapsed_ = elapsed;
  last_published_.restart();

}

void MacNowPlaying::MarkStopped() {

  const double elapsed = last_elapsed_ + (playing_ && last_published_.isValid() ? static_cast<double>(last_published_.elapsed()) / 1000.0 : 0.0);
  playing_ = false;
  PublishPlaybackStateAt(elapsed);

}
