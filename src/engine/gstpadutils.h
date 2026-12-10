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

#ifndef GSTPADUTILS_H
#define GSTPADUTILS_H

#include <QtGlobal>

#include <glib.h>
#include <gst/gst.h>

#ifdef Q_OS_MACOS
#  include <algorithm>
#  include <vector>
#  include <fcntl.h>
#  include <unistd.h>
#endif

// Returns true when the pad has audio caps.
// Decodebin and uridecodebin can add pads for video, for example cover art, and subtitles, which should not be linked to the audio converter.
inline bool GstPadIsAudio(GstPad *pad) {

  GstCaps *caps = gst_pad_get_current_caps(pad);
  if (!caps) {
    caps = gst_pad_query_caps(pad, nullptr);
  }
  if (!caps) return false;

  bool is_audio = false;
  if (gst_caps_get_size(caps) > 0) {
    const GstStructure *structure = gst_caps_get_structure(caps, 0);
    const gchar *name = structure ? gst_structure_get_name(structure) : nullptr;
    is_audio = name && g_str_has_prefix(name, "audio/");
  }
  gst_caps_unref(caps);

  return is_audio;

}

// Unlinks the sink pad from the source pad it is linked to.
// gst_pad_unlink() takes the source pad first, and it takes a reference to the peer, since another thread can unlink it at the same time.
inline bool GstUnlinkSinkPad(GstPad *sinkpad) {

  GstPad *srcpad = gst_pad_get_peer(sinkpad);
  if (!srcpad) return false;

  const bool success = gst_pad_unlink(srcpad, sinkpad);
  gst_object_unref(srcpad);

  return success;

}

#ifdef Q_OS_MACOS
inline gsize GstRepairZeroFilledPages(GstPadProbeInfo *info, const char *location) {

  GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
  if (!buffer || !location || GST_BUFFER_OFFSET(buffer) == GST_BUFFER_OFFSET_NONE) return 0;

  const guint64 offset = GST_BUFFER_OFFSET(buffer);
  const guint64 page_size = static_cast<guint64>(getpagesize());

  std::vector<guint8> received(gst_buffer_get_size(buffer));
  gst_buffer_extract(buffer, 0, received.data(), received.size());

  bool zero_page = false;
  for (guint64 page = (offset + page_size - 1) / page_size * page_size; !zero_page && page < offset + received.size(); page += page_size) {
    const auto begin = received.cbegin() + static_cast<std::ptrdiff_t>(page - offset);
    const auto end = received.cbegin() + static_cast<std::ptrdiff_t>(std::min(page + page_size - offset, static_cast<guint64>(received.size())));
    zero_page = std::all_of(begin, end, [](const guint8 byte) { return byte == 0; });
  }
  if (!zero_page) return 0;

  std::vector<guint8> on_disk(received.size());
  const int fd = open(location, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return 0;
  const ssize_t read_bytes = pread(fd, on_disk.data(), on_disk.size(), static_cast<off_t>(offset));
  close(fd);
  if (read_bytes != static_cast<ssize_t>(on_disk.size())) return 0;

  gsize differing = 0;
  for (std::size_t i = 0; i < received.size(); ++i) {
    if (received[i] != on_disk[i]) ++differing;
  }
  if (differing == 0) return 0;

  buffer = gst_buffer_make_writable(buffer);
  gst_buffer_fill(buffer, 0, on_disk.data(), on_disk.size());
  GST_PAD_PROBE_INFO_DATA(info) = buffer;

  return differing;

}
#endif

#endif  // GSTPADUTILS_H
