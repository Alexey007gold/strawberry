#include "config.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QString>
#include <QVBoxLayout>
#include <QWidget>

#include "playlist.h"
#include "playlistfoldersdialog.h"

PlaylistFoldersDialog::PlaylistFoldersDialog(Playlist *playlist, QWidget *parent)
    : QDialog(parent),
      playlist_(playlist),
      list_(new QListWidget(this)),
      remove_button_(nullptr) {

  setWindowTitle(tr("Folders"));

  QDialogButtonBox *buttons = new QDialogButtonBox(this);
  remove_button_ = buttons->addButton(tr("Remove"), QDialogButtonBox::ActionRole);
  buttons->addButton(tr("Close"), QDialogButtonBox::RejectRole);

  QVBoxLayout *layout = new QVBoxLayout(this);
  layout->addWidget(list_);
  layout->addWidget(buttons);

  QObject::connect(list_, &QListWidget::itemSelectionChanged, this, &PlaylistFoldersDialog::UpdateRemoveButton);
  QObject::connect(remove_button_, &QPushButton::clicked, this, &PlaylistFoldersDialog::RemoveSelected);
  QObject::connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

  Reload();

}

void PlaylistFoldersDialog::Reload() {

  list_->clear();
  if (playlist_) {
    list_->addItems(playlist_->folders());
  }
  UpdateRemoveButton();

}

void PlaylistFoldersDialog::UpdateRemoveButton() {

  remove_button_->setEnabled(!list_->selectedItems().isEmpty());

}

void PlaylistFoldersDialog::RemoveSelected() {

  if (!playlist_) return;

  const QList<QListWidgetItem*> selected = list_->selectedItems();
  if (selected.isEmpty()) return;

  const QString folder = selected.first()->text();
  playlist_->RemoveFolder(folder);
  Reload();

}
