#ifndef MACSLEEPNOTIFIER_H
#define MACSLEEPNOTIFIER_H

#include <QObject>

class MacSleepNotifier : public QObject {
  Q_OBJECT

 public:
  explicit MacSleepNotifier(QObject *parent = nullptr);
  ~MacSleepNotifier() override;

 Q_SIGNALS:
  void AboutToSleep();

 private:
  void *will_sleep_observer_;
};

#endif
