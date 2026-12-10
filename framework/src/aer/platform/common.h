#ifndef AER_PLATFORM_COMMON_H_
#define AER_PLATFORM_COMMON_H_

/* -------------------------------------------------------------------------- */
// -- Android

#if defined(ANDROID)

extern "C" {
#include <jni.h>
#include <android/log.h>
#include <android/native_window.h>
#include <android/window.h>
#include <android/keycodes.h>
#include <android_native_app_glue.h> //
}

#endif // defined(ANDROID)

/* -------------------------------------------------------------------------- */
// -- OpenXR

#if defined(USE_OPENXR)
#include "aer/platform/openxr/openxr_context.h"
#endif

#if !defined(AER_USE_OPENXR)
#define AER_USE_OPENXR 0 //
#endif

/* -------------------------------------------------------------------------- */
// -- Structures

#if defined(ANDROID)
using AppData_t = struct android_app*;
#else
using AppData_t = void*;
#endif

// [wip] Android user data for AppData_t->userData.
struct UserData {
  void *self{};
  OpenXRContext *xr{};
};

// [used only by Android app]
struct AppCmdCallbacks {
  virtual ~AppCmdCallbacks() {}
  virtual void onInitWindow(AppData_t app) {}
  virtual void onTermWindow(AppData_t app) {}
  virtual void onWindowResized(AppData_t app) {}
  virtual void onStart(AppData_t app) {}
  virtual void onResume(AppData_t app) {}
  virtual void onPause(AppData_t app) {}
  virtual void onStop(AppData_t app) {}
  virtual void onGainedFocus(AppData_t app) {}
  virtual void onLostFocus(AppData_t app) {}
  virtual void onSaveState(AppData_t app) {}
  virtual void onDestroy(AppData_t app) {}
};

/* -------------------------------------------------------------------------- */

#endif