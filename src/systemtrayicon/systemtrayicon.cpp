/*
 * Strawberry Music Player
 * This file was part of Clementine.
 * Copyright 2010, David Sansome <me@davidsansome.com>
 * Copyright 2019-2025, Jonas Kvinge <jonas@jkvinge.net>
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

#include <cmath>

#include <QPixmap>
#include <QPainter>
#include <QColor>
#include <QPoint>
#include <QPointF>
#include <QPolygon>
#include <QPolygonF>
#include <QRect>
#include <QRectF>

#ifdef Q_OS_MACOS
#  include "macsystemtrayicon.h"
#else
#  include "qtsystemtrayicon.h"
#endif

QPixmap SystemTrayIcon::CreateIcon(const QPixmap &pixmap_icon_normal, const QPixmap &pixmap_icon_grey) {

  const qreal dpr = pixmap_icon_normal.devicePixelRatio();
  const QRect pixmap_rect = pixmap_icon_normal.rect();

  QPixmap pixmap_drawn(pixmap_icon_normal.size());
  pixmap_drawn.setDevicePixelRatio(dpr);
  pixmap_drawn.fill(Qt::transparent);

  QPainter p(&pixmap_drawn);
  p.setRenderHint(QPainter::SmoothPixmapTransform, true);
  p.drawPixmap(0, 0, pixmap_icon_normal);

  if (trayicon_progress_) {
    // The angle of the line that's used to cover the icon.
    // Centered on rect.topLeft()
    const double angle = static_cast<double>(100 - song_progress_) / 100.0 * M_PI_2;
    const double length = std::sqrt(std::pow(pixmap_rect.width(), 2.0) + std::pow(pixmap_rect.height(), 2.0));

    QPolygon mask;
    mask << pixmap_rect.topLeft();
    mask << pixmap_rect.topLeft() + QPoint(static_cast<int>(length * std::sin(angle)), static_cast<int>(length * std::cos(angle)));

    if (song_progress_ > 50) {
      mask << pixmap_rect.bottomRight();
    }

    mask << pixmap_rect.topRight();
    mask << pixmap_rect.topLeft();

    // Draw the grey bit
    p.setClipRegion(mask);
    p.drawPixmap(0, 0, pixmap_icon_grey);
    p.setClipping(false);
  }

#ifdef Q_OS_MACOS
  if (!current_state_icon_.isNull()) {
    const qreal side = pixmap_rect.width() / dpr;
    const qreal artwork_margin = side * (1.0 - 824.0 / 1024.0) / 2.0;
    const qreal badge_diameter = side * 0.30;
    const QPointF badge_center(side - artwork_margin - side * 0.06, artwork_margin + side * 0.06);
    const QColor badge_glyph_color(239, 0, 97);

    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);

    for (int layer = 0; layer < 3; ++layer) {
      const qreal grow = side * 0.004 * layer;
      const qreal radius = badge_diameter / 2.0 + grow;
      p.setBrush(QColor(0, 0, 0, 24));
      p.drawEllipse(QPointF(badge_center.x(), badge_center.y() + side * 0.006), radius, radius);
    }

    p.setBrush(Qt::white);
    p.drawEllipse(badge_center, badge_diameter / 2.0, badge_diameter / 2.0);

    const qreal glyph_height = badge_diameter * 0.46;
    p.setBrush(badge_glyph_color);

    if (state_paused_) {
      const qreal bar_width = glyph_height * 0.30;
      const qreal bar_gap = glyph_height * 0.26;
      const qreal left = badge_center.x() - (bar_width * 2.0 + bar_gap) / 2.0;
      const qreal top = badge_center.y() - glyph_height / 2.0;
      const qreal bar_radius = bar_width / 4.0;
      p.drawRoundedRect(QRectF(left, top, bar_width, glyph_height), bar_radius, bar_radius);
      p.drawRoundedRect(QRectF(left + bar_width + bar_gap, top, bar_width, glyph_height), bar_radius, bar_radius);
    }
    else {
      const qreal glyph_width = glyph_height * 0.86;
      const qreal left = badge_center.x() - glyph_width / 2.0 + glyph_height * 0.07;
      QPolygonF triangle;
      triangle << QPointF(left, badge_center.y() - glyph_height / 2.0) << QPointF(left, badge_center.y() + glyph_height / 2.0) << QPointF(left + glyph_width, badge_center.y());
      p.drawPolygon(triangle);
    }
  }
#else
  // Draw the playing or paused icon in the top-right
  if (!current_state_icon_.isNull()) {
    const int height = pixmap_rect.height() / 2;
    QPixmap current_state_scaled = current_state_icon_.scaledToHeight(height, Qt::SmoothTransformation);
    current_state_scaled.setDevicePixelRatio(dpr);

    const QRect state_rect(static_cast<int>((pixmap_rect.width() - current_state_scaled.width()) / dpr), 0, static_cast<int>(current_state_scaled.width() / dpr), static_cast<int>(current_state_scaled.height() / dpr));
    p.drawPixmap(state_rect, current_state_scaled);
  }
#endif

  p.end();

  return pixmap_drawn;

}
