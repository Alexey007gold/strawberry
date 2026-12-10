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


#include "gtest_include.h"

#include <glib.h>
#include <gst/gst.h>

#include <QtGlobal>
#include <QByteArray>

#ifdef Q_OS_MACOS
#  include <glib/gstdio.h>
#  include <unistd.h>
#endif

#include "engine/gstpadutils.h"

// clazy:excludeall=non-pod-global-static,returning-void-expression

namespace {

// Counts the GStreamer criticals, a call with wrong arguments logs a critical and returns without doing anything.
int critical_count = 0;

void CountCriticals(const gchar *log_domain, const GLogLevelFlags log_level, const gchar *message, gpointer user_data) {

  Q_UNUSED(log_domain)
  Q_UNUSED(log_level)
  Q_UNUSED(message)
  Q_UNUSED(user_data)

  ++critical_count;

}

class GstPadUtilsTest : public ::testing::Test {
 protected:
  void SetUp() override {

    gst_init(nullptr, nullptr);
    critical_count = 0;
    handler_id_ = g_log_set_handler("GStreamer", static_cast<GLogLevelFlags>(G_LOG_LEVEL_CRITICAL | G_LOG_FLAG_FATAL | G_LOG_FLAG_RECURSION), CountCriticals, nullptr);

    first_source_ = gst_element_factory_make("identity", "first_source");
    second_source_ = gst_element_factory_make("identity", "second_source");
    sink_ = gst_element_factory_make("identity", "sink");
    ASSERT_NE(nullptr, first_source_);
    ASSERT_NE(nullptr, second_source_);
    ASSERT_NE(nullptr, sink_);

    first_srcpad_ = gst_element_get_static_pad(first_source_, "src");
    second_srcpad_ = gst_element_get_static_pad(second_source_, "src");
    sinkpad_ = gst_element_get_static_pad(sink_, "sink");

  }

  void TearDown() override {

    gst_object_unref(first_srcpad_);
    gst_object_unref(second_srcpad_);
    gst_object_unref(sinkpad_);
    gst_object_unref(first_source_);
    gst_object_unref(second_source_);
    gst_object_unref(sink_);
    g_log_remove_handler("GStreamer", handler_id_);

  }

  guint handler_id_ = 0;
  GstElement *first_source_ = nullptr;
  GstElement *second_source_ = nullptr;
  GstElement *sink_ = nullptr;
  GstPad *first_srcpad_ = nullptr;
  GstPad *second_srcpad_ = nullptr;
  GstPad *sinkpad_ = nullptr;
};

// Regression test: the sink pad was passed to gst_pad_unlink() as the source pad, so the old pad was never unlinked and the new pad could not be linked.
TEST_F(GstPadUtilsTest, UnlinkSinkPadAllowsLinkingAnotherPad) {

  ASSERT_EQ(GST_PAD_LINK_OK, gst_pad_link(first_srcpad_, sinkpad_));

  EXPECT_TRUE(GstUnlinkSinkPad(sinkpad_));
  EXPECT_FALSE(gst_pad_is_linked(sinkpad_));
  EXPECT_FALSE(gst_pad_is_linked(first_srcpad_));

  EXPECT_EQ(GST_PAD_LINK_OK, gst_pad_link(second_srcpad_, sinkpad_));
  EXPECT_EQ(second_srcpad_, GST_PAD_PEER(sinkpad_));
  EXPECT_EQ(0, critical_count);

}

TEST_F(GstPadUtilsTest, UnlinkSinkPadWhichIsNotLinked) {

  EXPECT_FALSE(GstUnlinkSinkPad(sinkpad_));
  EXPECT_EQ(0, critical_count);

}

#ifdef Q_OS_MACOS
class GstRepairZeroFilledPagesTest : public ::testing::Test {
 protected:
  void SetUp() override {

    gst_init(nullptr, nullptr);
    page_size_ = static_cast<gsize>(getpagesize());
    file_data_ = QByteArray(static_cast<qsizetype>(page_size_ * 4), Qt::Uninitialized);
    for (qsizetype i = 0; i < file_data_.size(); ++i) {
      file_data_[i] = static_cast<char>(i % 251 + 1);
    }
    WriteFile();

  }

  void TearDown() override {
    g_unlink(path_);
    g_free(path_);
  }

  void WriteFile() {
    if (path_) {
      g_unlink(path_);
      g_free(path_);
    }
    const int fd = g_file_open_tmp("gstpadutils-XXXXXX", &path_, nullptr);
    ASSERT_GE(fd, 0);
    close(fd);
    ASSERT_TRUE(g_file_set_contents(path_, file_data_.constData(), file_data_.size(), nullptr));
  }

  GstBuffer *ReadBuffer(const gsize offset, const gsize size) const {
    GstBuffer *buffer = gst_buffer_new_memdup(file_data_.constData() + offset, size);
    GST_BUFFER_OFFSET(buffer) = offset;
    return buffer;
  }

  static QByteArray Contents(GstBuffer *buffer) {
    QByteArray contents(static_cast<qsizetype>(gst_buffer_get_size(buffer)), Qt::Uninitialized);
    gst_buffer_extract(buffer, 0, contents.data(), static_cast<gsize>(contents.size()));
    return contents;
  }

  static void ZeroFrom(GstBuffer *buffer, const gsize from) {
    gst_buffer_memset(buffer, from, 0, gst_buffer_get_size(buffer) - from);
  }

  gsize page_size_ = 0;
  QByteArray file_data_;
  gchar *path_ = nullptr;
};

TEST_F(GstRepairZeroFilledPagesTest, ZerosFromPageBoundaryToEndAreReReadFromFile) {

  const gsize offset = page_size_ / 2;
  const gsize size = page_size_ * 2;
  GstBuffer *buffer = ReadBuffer(offset, size);
  ZeroFrom(buffer, page_size_ - offset);

  GstPadProbeInfo info{};
  info.type = GST_PAD_PROBE_TYPE_BUFFER;
  info.data = buffer;

  EXPECT_EQ(size - (page_size_ - offset), GstRepairZeroFilledPages(&info, path_));
  EXPECT_EQ(file_data_.mid(static_cast<qsizetype>(offset), static_cast<qsizetype>(size)), Contents(GST_PAD_PROBE_INFO_BUFFER(&info)));
  EXPECT_EQ(offset, GST_BUFFER_OFFSET(GST_PAD_PROBE_INFO_BUFFER(&info)));

  gst_buffer_unref(GST_PAD_PROBE_INFO_BUFFER(&info));

}

TEST_F(GstRepairZeroFilledPagesTest, ShortZeroTailPastPageBoundaryIsReReadFromFile) {

  const gsize offset = page_size_ - 1000;
  const gsize size = 1100;
  GstBuffer *buffer = ReadBuffer(offset, size);
  ZeroFrom(buffer, 1000);

  GstPadProbeInfo info{};
  info.type = GST_PAD_PROBE_TYPE_BUFFER;
  info.data = buffer;

  EXPECT_EQ(100U, GstRepairZeroFilledPages(&info, path_));
  EXPECT_EQ(file_data_.mid(static_cast<qsizetype>(offset), static_cast<qsizetype>(size)), Contents(GST_PAD_PROBE_INFO_BUFFER(&info)));

  gst_buffer_unref(GST_PAD_PROBE_INFO_BUFFER(&info));

}

TEST_F(GstRepairZeroFilledPagesTest, BufferWithoutZeroPageIsKept) {

  GstBuffer *buffer = ReadBuffer(page_size_ / 2, page_size_ * 2);

  GstPadProbeInfo info{};
  info.type = GST_PAD_PROBE_TYPE_BUFFER;
  info.data = buffer;

  EXPECT_EQ(0U, GstRepairZeroFilledPages(&info, path_));
  EXPECT_EQ(buffer, GST_PAD_PROBE_INFO_BUFFER(&info));

  gst_buffer_unref(buffer);

}

TEST_F(GstRepairZeroFilledPagesTest, ZerosInFileAreKept) {

  file_data_.replace(static_cast<qsizetype>(page_size_), static_cast<qsizetype>(page_size_), QByteArray(static_cast<qsizetype>(page_size_), '\0'));
  WriteFile();
  GstBuffer *buffer = ReadBuffer(page_size_ / 2, page_size_ * 2);

  GstPadProbeInfo info{};
  info.type = GST_PAD_PROBE_TYPE_BUFFER;
  info.data = buffer;

  EXPECT_EQ(0U, GstRepairZeroFilledPages(&info, path_));
  EXPECT_EQ(buffer, GST_PAD_PROBE_INFO_BUFFER(&info));

  gst_buffer_unref(buffer);

}
#endif

}  // namespace
