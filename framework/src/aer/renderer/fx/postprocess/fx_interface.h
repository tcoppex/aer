#ifndef AER_RENDERER_FX_FX_INTERFACE_H_
#define AER_RENDERER_FX_FX_INTERFACE_H_

#include "aer/core/common.h"
#include "aer/gpu/command_encoder.h"
#include "aer/gpu/types.h"

class RenderContext;

/* -------------------------------------------------------------------------- */

class FxInterface {
 public:
  FxInterface() = default;

  virtual ~FxInterface() = default;

  virtual void init(RenderContext const& context) = 0;

  virtual void setup(VkExtent2D const dimension) = 0; //

  virtual void release() = 0;

  virtual void setupUI() = 0;

  virtual void execute(CommandEncoder const& cmd) const = 0;

  virtual void set_image_inputs(std::vector<gpu::Image> const& inputs) = 0;

  virtual void set_image_input(gpu::Image const& input) {
    set_image_inputs({ input });
  }

  virtual void set_buffer_inputs(std::vector<gpu::Buffer> const& inputs) = 0;

  virtual void set_buffer_input(gpu::Buffer const& input) {
    set_buffer_inputs({ input });
  }
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_FX_FX_INTERFACE_H_
