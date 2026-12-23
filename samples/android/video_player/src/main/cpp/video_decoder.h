#pragma once

// ----------------------------------------------------------------------------

#include <atomic>
#include <chrono>
#include <string>
#include <thread>

#include "media_source.h"
#include "playback_control.h"

struct AHardwareBuffer;
struct AImageReader;
struct AImage;
struct AMediaExtractor;
struct AMediaCodec;
struct AMediaFormat;

/* -------------------------------------------------------------------------- */

class VideoDecoder {
 public:
  VideoDecoder() = default;
  ~VideoDecoder();

  bool start(MediaSource const& source, PlaybackControl* control);

  void stop();

  [[nodiscard]]
  AHardwareBuffer* acquireLatestFrame(AImage** out_image);

  void releaseImage(AImage* image);

  [[nodiscard]]
  uint32_t width() const noexcept {
    return width_;
  }

  [[nodiscard]]
  uint32_t height() const noexcept {
    return height_;
  }


  [[nodiscard]]
  bool is_running() const noexcept {
    return is_running_;
  }

 private:
  void decodeTask();

  // Block until the frame is due. False when a seek or a stop cancels it.
  bool waitForPresentation(int64_t pts_us, uint32_t serial);

 private:
  AMediaExtractor *extractor_{nullptr};

  int video_stream_idx_{-1};
  AMediaFormat* video_format_{nullptr};

  AMediaCodec *media_codec_{nullptr};
  AImageReader *image_reader_{nullptr};

  uint32_t width_{0};
  uint32_t height_{0};

  std::thread decoder_thread_;
  std::atomic<bool> is_running_{false};

  PlaybackControl *control_{};
};

/* -------------------------------------------------------------------------- */