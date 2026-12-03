#ifndef PLAYLISTFOLDERSDIALOG_H
#define PLAYLISTFOLDERSDIALOG_H

#include <QDialog>
#include <QPointer>

class QWidget;
class QListWidget;
class QPushButton;

class Playlist;

class PlaylistFoldersDialog : public QDialog {
  Q_OBJECT

 public:
  explicit PlaylistFoldersDialog(Playlist *playlist, QWidget *parent = nullptr);

 private Q_SLOTS:
  void Reload();
  void UpdateRemoveButton();
  void RemoveSelected();

 private:
  QPointer<Playlist> playlist_;
  QListWidget *list_;
  QPushButton *remove_button_;
};

#endif
