#ifndef AER_RENDERER_RESOURCES_RETIRED_BUFFERS_H_
#define AER_RENDERER_RESOURCES_RETIRED_BUFFERS_H_

#include <vector>

#include "aer/backend/types.h"
#include "aer/renderer/render_context.h"

/* -------------------------------------------------------------------------- */

/**
 * Deferred destruction of buffers that frames in flight may still read.
 *
 * `retire` takes the first frame at which destruction is safe
 * (usually `frame_counter + frames_in_flight`).
 */
class RetiredBuffers {
 public:
  void retire(backend::Buffer const& buffer, uint64_t safe_frame) {
    entries_.push_back({buffer, safe_frame});
  }

  /* Destroy the buffers that are safe to free at `frame`. */
  void collect(RenderContext const& context, uint64_t frame) {
    std::erase_if(entries_, [&](Entry const& e) {
      if (frame < e.frame) {
        return false;
      }
      context.destroyBuffer(e.buffer);
      return true;
    });
  }

  /* Destroy everything now (shutdown). */
  void release(RenderContext const& context) {
    for (auto const& e : entries_) {
      context.destroyBuffer(e.buffer);
    }
    entries_.clear();
  }

 private:
  struct Entry {
    backend::Buffer buffer{};
    uint64_t frame{};
  };

  std::vector<Entry> entries_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_RESOURCES_RETIRED_BUFFERS_H_