#include "macsleepnotifier.h"

#import <AppKit/NSWorkspace.h>
#import <Foundation/NSNotification.h>
#import <Foundation/NSOperation.h>

MacSleepNotifier::MacSleepNotifier(QObject *parent) : QObject(parent), will_sleep_observer_(nullptr) {

  NSNotificationCenter *notification_center = [[NSWorkspace sharedWorkspace] notificationCenter];
  id observer = [notification_center addObserverForName:NSWorkspaceWillSleepNotification
                                                  object:nil
                                                   queue:[NSOperationQueue mainQueue]
                                              usingBlock:^(NSNotification *notification) {
                                                Q_UNUSED(notification)
                                                Q_EMIT AboutToSleep();
                                              }];
  will_sleep_observer_ = [observer retain];

}

MacSleepNotifier::~MacSleepNotifier() {

  id observer = static_cast<id>(will_sleep_observer_);
  [[[NSWorkspace sharedWorkspace] notificationCenter] removeObserver:observer];
  [observer release];

}
