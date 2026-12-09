#ifndef AER_PLATFORM_ENTRY_POINT_H_
#define AER_PLATFORM_ENTRY_POINT_H_

#include <memory>

#include "aer/platform/common.h"

/* -------------------------------------------------------------------------- */

#if defined(ANDROID)

#define ENTRY_POINT(AppClass)                                           \
extern "C" {                                                            \
  void android_main(struct android_app* app_data) {                     \
    std::unique_ptr<Application> app = std::make_unique<AppClass>();    \
    auto settings = app->settings();                                    \
    settings.use_xr = bool(AER_USE_OPENXR);                             \
    app->run(settings, app_data);                                       \
  }                                                                     \
}

#else // DESKTOP

#define ENTRY_POINT(AppClass)                                           \
  int main(int argc, char *argv[]) {                                    \
    std::unique_ptr<Application> app = std::make_unique<AppClass>();    \
    auto settings = app->settings();                                    \
    settings.use_xr = bool(AER_USE_OPENXR);                             \
    return app->run(settings);                                          \
  }                                                                     \

#endif

/* -------------------------------------------------------------------------- */

#endif