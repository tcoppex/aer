#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <thread>

#include "media_source.h"
#include "playback_control.h"

struct AAudioStreamStruct;
struct AMediaExtractor;
struct AMediaCodec;

/* -------------------------------------------------------------------------- */

class AudioPlayer {
 public:
  ~AudioPlayer() { stop(); }

  // Return false when there is no playable audio track.
  bool start(MediaSource const& source, PlaybackControl* control);

  void stop();

 private:
  void run();

  bool openStream();
  void closeStream();
  void pauseStream();
  void flushStream();

  void write(int16_t const* data, int32_t frames, int64_t pts_us, uint32_t serial);
  void publishClock(uint32_t serial);

 private:
  PlaybackControl *control_{};

  AMediaExtractor *extractor_{};
  AMediaCodec *codec_{};
  AAudioStreamStruct *stream_{};

  int32_t sample_rate_{0};
  int32_t channels_{0};

  // Media time <-> stream frame position.
  bool anchored_{false};
  int64_t anchor_pts_us_{0};
  int64_t anchor_frame_{0};

  std::thread thread_;
  std::atomic<bool> running_{false};
};

/* -------------------------------------------------------------------------- */
