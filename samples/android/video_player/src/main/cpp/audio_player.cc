#include "audio_player.h"

#include <aaudio/AAudio.h>
#include <aer/core/logger.h>
#include <media/NdkMediaCodec.h>
#include <media/NdkMediaExtractor.h>
#include <media/NdkMediaFormat.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>

using namespace std::chrono_literals;

/* -------------------------------------------------------------------------- */

bool AudioPlayer::start(MediaSource const& source, PlaybackControl* control) {
  control_ = control;

  extractor_ = AMediaExtractor_new();
  if (!extractor_ || !SetDataSource(extractor_, source)) {
    stop();
    return false;
  }

  size_t const count = AMediaExtractor_getTrackCount(extractor_);
  for (size_t i = 0; i < count && !codec_; ++i) {
    AMediaFormat *format = AMediaExtractor_getTrackFormat(extractor_, i);
    char const* mime{};
    if (AMediaFormat_getString(format, AMEDIAFORMAT_KEY_MIME, &mime)
     && strncmp(mime, "audio/", 6) == 0)
    {
      AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_SAMPLE_RATE, &sample_rate_);
      AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &channels_);
      codec_ = AMediaCodec_createDecoderByType(mime);
      if (codec_
       && (AMediaCodec_configure(codec_, format, nullptr, nullptr, 0) != AMEDIA_OK
        || AMediaCodec_start(codec_) != AMEDIA_OK
        || AMediaExtractor_selectTrack(extractor_, i) != AMEDIA_OK))
      {
        AMediaCodec_delete(codec_);
        codec_ = nullptr;
      }
    }
    AMediaFormat_delete(format);
  }

  if (!codec_) {
    LOGW("No playable audio track.");
    stop();
    return false;
  }

  control_->has_audio = true;
  running_ = true;
  thread_ = std::thread(&AudioPlayer::run, this);
  return true;
}

// ----------------------------------------------------------------------------

void AudioPlayer::stop() {
  running_ = false;
  if (thread_.joinable()) {
    thread_.join();
  }
  closeStream();
  if (codec_) {
    AMediaCodec_stop(codec_);
    AMediaCodec_delete(codec_);
    codec_ = nullptr;
  }
  if (extractor_) {
    AMediaExtractor_delete(extractor_);
    extractor_ = nullptr;
  }
}

// ----------------------------------------------------------------------------

bool AudioPlayer::openStream() {
  AAudioStreamBuilder *builder{};
  if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) {
    return false;
  }
  AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
  AAudioStreamBuilder_setSampleRate(builder, sample_rate_);
  AAudioStreamBuilder_setChannelCount(builder, channels_);
  AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA);
  AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MOVIE);

  auto const result = AAudioStreamBuilder_openStream(builder, &stream_);
  AAudioStreamBuilder_delete(builder);

  if (result != AAUDIO_OK) {
    LOGE("AAudio open failed: {}", AAudio_convertResultToText(result));
    stream_ = nullptr;
    return false;
  }
  anchored_ = false;
  return true;
}

void AudioPlayer::closeStream() {
  if (stream_) {
    AAudioStream_close(stream_);
    stream_ = nullptr;
  }
  anchored_ = false;
}

void AudioPlayer::pauseStream() {
  if (!stream_) return;
  auto const state = AAudioStream_getState(stream_);
  if (state == AAUDIO_STREAM_STATE_STARTED || state == AAUDIO_STREAM_STATE_STARTING) {
    AAudioStream_requestPause(stream_);
  }
}

// Drop the samples queued before a seek.
void AudioPlayer::flushStream() {
  anchored_ = false;
  if (!stream_) return;

  int64_t const timeout_ns = 200'000'000;
  aaudio_stream_state_t next{};
  pauseStream();
  AAudioStream_waitForStateChange(stream_, AAUDIO_STREAM_STATE_PAUSING, &next, timeout_ns);
  if (AAudioStream_requestFlush(stream_) == AAUDIO_OK) {
    AAudioStream_waitForStateChange(stream_, AAUDIO_STREAM_STATE_FLUSHING, &next, timeout_ns);
  }
}

// ----------------------------------------------------------------------------

void AudioPlayer::publishClock(uint32_t serial) {
  int64_t frame{};
  int64_t time_ns{};

  if (AAudioStream_getTimestamp(stream_, CLOCK_MONOTONIC, &frame, &time_ns) == AAUDIO_OK) {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    int64_t const now_ns = now.tv_sec * 1'000'000'000LL + now.tv_nsec;
    frame += (now_ns - time_ns) * sample_rate_ / 1'000'000'000LL;
  } else {
    frame = AAudioStream_getFramesRead(stream_);
  }

  control_->clock.set(
    anchor_pts_us_ + (frame - anchor_frame_) * 1'000'000LL / sample_rate_,
    serial
  );
}

// ----------------------------------------------------------------------------

void AudioPlayer::write(
  int16_t const* data, int32_t frames, int64_t pts_us, uint32_t serial
) {
  if (!stream_ && !openStream()) {
    control_->has_audio = false; // the video falls back to its own clock
    running_ = false;            // and the audio thread exits
    return;
  }
  if (!anchored_) {
    anchor_pts_us_ = pts_us;
    anchor_frame_ = AAudioStream_getFramesWritten(stream_);
    anchored_ = true;
  }

  while (frames > 0 && running_ && control_->serial == serial) {
    if (control_->paused) {
      pauseStream();
      std::this_thread::sleep_for(10ms);
      continue;
    }
    auto const state = AAudioStream_getState(stream_);
    if (state != AAUDIO_STREAM_STATE_STARTED && state != AAUDIO_STREAM_STATE_STARTING) {
      AAudioStream_requestStart(stream_);
    }

    int32_t const chunk = std::min(frames, sample_rate_ / 100); // 10 ms
    auto const written = AAudioStream_write(stream_, data, chunk, 100'000'000);
    if (written < 0) {
      closeStream();
      return;
    }
    data += written * channels_;
    frames -= written;
    publishClock(serial);
  }
}

// ----------------------------------------------------------------------------

void AudioPlayer::run() {
  uint32_t serial = control_->serial;
  int64_t target_us = 0;
  bool input_eos = false;

  while (running_) {
    if (control_->serial != serial) {
      serial = control_->serial;
      target_us = control_->seek_target_us;
      AMediaExtractor_seekTo(extractor_, target_us, AMEDIAEXTRACTOR_SEEK_PREVIOUS_SYNC);
      AMediaCodec_flush(codec_);
      flushStream();
      input_eos = false;
    }

    if (control_->paused) {
      pauseStream();
      std::this_thread::sleep_for(10ms);
      continue;
    }

    if (!input_eos) {
      ssize_t const in = AMediaCodec_dequeueInputBuffer(codec_, 2000);
      if (in >= 0) {
        size_t capacity{};
        uint8_t *buffer = AMediaCodec_getInputBuffer(codec_, in, &capacity);
        ssize_t const size = AMediaExtractor_readSampleData(extractor_, buffer, capacity);
        if (size < 0) {
          AMediaCodec_queueInputBuffer(
            codec_, in, 0, 0, 0, AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM
          );
          input_eos = true;
        } else {
          AMediaCodec_queueInputBuffer(
            codec_, in, 0, size, AMediaExtractor_getSampleTime(extractor_), 0
          );
          AMediaExtractor_advance(extractor_);
        }
      }
    }

    AMediaCodecBufferInfo info{};
    ssize_t const out = AMediaCodec_dequeueOutputBuffer(codec_, &info, 5000);

    if (out == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED) {
      AMediaFormat *format = AMediaCodec_getOutputFormat(codec_);
      AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_SAMPLE_RATE, &sample_rate_);
      AMediaFormat_getInt32(format, AMEDIAFORMAT_KEY_CHANNEL_COUNT, &channels_);
      AMediaFormat_delete(format);
      closeStream();
    }
    if (out < 0) {
      continue;
    }

    size_t capacity{};
    uint8_t const* buffer = AMediaCodec_getOutputBuffer(codec_, out, &capacity);
    if (buffer && info.size > 0 && info.presentationTimeUs >= target_us) {
      write(
        reinterpret_cast<int16_t const*>(buffer + info.offset),
        info.size / (channels_ * static_cast<int32_t>(sizeof(int16_t))),
        info.presentationTimeUs,
        serial
      );
    }
    AMediaCodec_releaseOutputBuffer(codec_, out, false);

    if (info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM) {
      // Let the queued samples play, then loop both streams.
      for (int i = 0; i < 100 && stream_ && running_; ++i) {
        if (AAudioStream_getFramesRead(stream_) >= AAudioStream_getFramesWritten(stream_)) {
          break;
        }
        publishClock(serial);
        std::this_thread::sleep_for(5ms);
      }
      if (running_ && control_->serial == serial) {
        control_->seek(0);
      }
    }
  }
}

/* -------------------------------------------------------------------------- */
