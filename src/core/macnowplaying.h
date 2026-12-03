#ifndef MACNOWPLAYING_H
#define MACNOWPLAYING_H

#include <QObject>
#include <QImage>
#include <QElapsedTimer>

#include "includes/shared_ptr.h"
#include "core/song.h"
#include "covermanager/albumcoverloaderresult.h"

class Player;

class MacNowPlaying : public QObject {
  Q_OBJECT

 public:
  explicit MacNowPlaying(SharedPtr<Player> player, QObject *parent = nullptr);
  ~MacNowPlaying() override;

 public Q_SLOTS:
  void SongChanged(const Song &song);
  void AlbumCoverLoaded(const Song &song, const AlbumCoverLoaderResult &result);

 private Q_SLOTS:
  void MarkPlaying();
  void MarkPaused();
  void PublishPlaybackState();
  void Seeked(const qint64 microseconds);
  void MarkStopped();

 private:
  void RegisterCommands();
  void UnregisterCommands();
  void PublishTrack();
  void PublishPlaybackStateAt(const double elapsed);

  SharedPtr<Player> player_;
  Song song_;
  QImage cover_;
  bool playing_;
  double last_elapsed_;
  QElapsedTimer last_published_;
};

#endif
