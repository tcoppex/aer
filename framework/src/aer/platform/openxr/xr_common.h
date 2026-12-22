#ifndef AER_PLATFORM_OPENXR_XR_COMMON_H_
#define AER_PLATFORM_OPENXR_XR_COMMON_H_

/* -------------------------------------------------------------------------- */

extern "C" {

#if defined(ANDROID)
#include <jni.h>
#endif

#include "aer/gpu/vulkan_wrapper.h"

#include <openxr/openxr_platform.h>
#include <openxr/openxr.h>

}

/* -------------------------------------------------------------------------- */

#include <array>
#include <functional>

#include "aer/core/common.h"

/* -------------------------------------------------------------------------- */

enum XRSide : uint32_t {
  Left,
  Right,
  kNumSide
};

enum XRSpaceId : uint32_t {
  Head,
  Local,
  Stage,
  kNumSpaceId
};

// ----------------------------------------------------------------------------

template<typename T>
using XRSidedBuffer_t = std::array<T, XRSide::kNumSide>;

// using XRImageHandle_t = uint64_t; //

// ----------------------------------------------------------------------------

// [Match Oculus Touch controls]
struct XRControlState_t {
  XrActionSet action_set{};

  struct Hand {
    XRSidedBuffer_t<XrPath> path{};
    XRSidedBuffer_t<XrSpace> aim_space{};
    XRSidedBuffer_t<XrSpace> grip_space{};
  } hand{};

  struct Action {
    XrAction aim_pose{};
    XrAction grip_pose{};
    XrAction index_trigger{};
    XrAction grip_squeeze{};

    XrAction joystick{};
    XrAction click_joystick{};

    XrAction button_x{};
    XrAction button_y{};
    XrAction button_menu{};
    XrAction button_a{};
    XrAction button_b{};
    XrAction button_system{};

    XrAction touch_trigger{};
    XrAction touch_joystick{};
    XrAction touch_x{};
    XrAction touch_y{};
    XrAction touch_a{};
    XrAction touch_b{};

    XrAction click_trigger{};

    // output
    XrAction vibrate{};
  } action;

  // Per-frame input values.
  struct Frame {
    XrFrameState state{XR_TYPE_FRAME_STATE};

    // XrPosef head_pose{};

    XRSidedBuffer_t<bool> active{};

    XRSidedBuffer_t<XrPosef> aim_pose{};
    XRSidedBuffer_t<XrPosef> grip_pose{};

    XRSidedBuffer_t<float> grip_squeeze{};

    XRSidedBuffer_t<float> index_trigger{};
    XRSidedBuffer_t<bool> touch_trigger{};
    XRSidedBuffer_t<bool> button_trigger{};

    XRSidedBuffer_t<bool> button_thumbstick{};
    XRSidedBuffer_t<bool> touch_thumbstick{};

    XRSidedBuffer_t<XrVector2f> joystick{};

    bool button_x{};
    bool button_y{};
    bool touch_x{};
    bool touch_y{};
    bool button_menu{};

    bool button_a{};
    bool button_b{};
    bool touch_a{};
    bool touch_b{};
    bool button_system{};
  } frame;


  XrSpace right_aim_space()     const noexcept { return hand.aim_space[XRSide::Right]; }
  XrPosef right_aim_pose()      const noexcept { return frame.aim_pose[XRSide::Right]; }

  XrSpace right_grip_space()    const noexcept { return hand.grip_space[XRSide::Right]; }
  XrPosef right_grip_pose()     const noexcept { return frame.grip_pose[XRSide::Right]; }
  float   right_grip_squeeze()  const noexcept { return frame.grip_squeeze[XRSide::Right]; }

  XrSpace left_aim_space()      const noexcept { return hand.aim_space[XRSide::Left]; }
  XrPosef left_aim_pose()       const noexcept { return frame.aim_pose[XRSide::Left]; }

  XrSpace left_grip_space()     const noexcept { return hand.grip_space[XRSide::Left]; }
  XrPosef left_grip_pose()      const noexcept { return frame.grip_pose[XRSide::Left]; }
  float   left_grip_squeeze()   const noexcept { return frame.grip_squeeze[XRSide::Left]; }
};

// ----------------------------------------------------------------------------

struct XRFrameData {
  XRSidedBuffer_t<mat4f> viewMatrices{};
  XRSidedBuffer_t<mat4f> projMatrices{};

  std::array<mat4f const*, XRSpaceId::kNumSpaceId> spaceMatrices{}; //
  double predictedDisplayTime{};
  bool shouldRender{};

  mat4f space_matrix(XRSpaceId space_id) const {
    auto *m = spaceMatrices[space_id];
    return  (m != nullptr) ? *m : lina::identity;
  }
};

// ----------------------------------------------------------------------------

using XRUpdateFunc_t = std::function<void()>;
using XRRenderFunc_t = std::function<void()>;

/* -------------------------------------------------------------------------- */

#endif // AER_PLATFORM_OPENXR_XR_COMMON_H_