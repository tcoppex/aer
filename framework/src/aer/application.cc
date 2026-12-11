#include "aer/application.h"
#include "aer/core/input/events.h"
#include "aer/platform/window.h"

/* -------------------------------------------------------------------------- */

struct DefaultAppEventCallbacks final : public EventCallbacks {
  using OnResizeCB = std::function<void(int32_t, int32_t)>;

  DefaultAppEventCallbacks(OnResizeCB on_resize_cb)
    : on_resize_cb_(on_resize_cb)
  {}
  ~DefaultAppEventCallbacks() = default;

  void onResize(int w, int h) final {
    on_resize_cb_(w, h);
  }

  OnResizeCB on_resize_cb_{};
};

/* -------------------------------------------------------------------------- */

int Application::run(AppSettings const& app_settings, AppData_t app_data) {
  settings_ = app_settings;
  if (settings_.app_name.empty()) {
    settings_.app_name = "aer::AppName";
  }

  /* Framework initialization. */
  if (!presetup(app_data)) {
    shutdown();
    return EXIT_FAILURE;
  }

  /* User initialization. */
  {
    LOGD("--- App Setup ---");
    if (!setup()) {
      shutdown();
      return EXIT_FAILURE;
    }
    context_.clearStagingBuffers();
  }

  mainloop(app_data);
  shutdown();

  return EXIT_SUCCESS;
}

// ----------------------------------------------------------------------------

float Application::elapsed_time() const noexcept {
  auto now{ std::chrono::high_resolution_clock::now() };
  return std::chrono::duration<float>(now - chrono_).count();
}

// ----------------------------------------------------------------------------

void Application::draw(CommandEncoder const& cmd) {
  auto pass = cmd.beginRendering();
  {
    renderer_.render(pass);
    drawPass(pass);
  }
  cmd.endRendering();

  drawUI(cmd);
}

// ----------------------------------------------------------------------------

void Application::drawUI(CommandEncoder const& cmd) {
  auto const& image = renderer_.main_render_target().resolve_attachment();

  cmd.transitionColorImages(
    { image },
    VK_IMAGE_LAYOUT_UNDEFINED,
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
  );

#if !defined(ANDROID)
  ui_->draw(cmd, image.view, renderer_.surface_size());
#endif
}

// ----------------------------------------------------------------------------

bool Application::presetup(AppData_t app_data) {
  /* Singletons & Globals */
  {
    Logger::Initialize();
    Events::Initialize();
    assets::InitializeLoaders(); //
  }

  LOGD("--- Framework Setup ---");

#if defined(ANDROID)
  app_data->userData = (void*)&user_data_;
#endif

  /* Window manager. */
  wm_ = std::make_unique<Window>();
  if (!wm_ || !wm_->init(settings_.surface, app_data)) {
    LOGE("Window creation fails");
    return false;
  }

  /* OpenXR */
  if (settings_.use_xr) {
    if (xr_ = std::make_unique<OpenXRContext>(); xr_) {
      user_data_.xr = xr_.get(); //
      if (!xr_->init(wm_->xr_platform_interface(),
                     settings_.app_name,
                     xrExtensions()))
      {
        LOGE("XR initialization fails.");
        return false;
      }
    }
  }
  LOGD("OpenXR is {}.", xr_ ? "enabled" : "disabled");

  /* Vulkan context. */
  if (!context_.init(settings_.renderer,
                     settings_.app_name,
                     wm_->vk_instance_extensions(),
                     xr_ ? xr_->graphics_interface() : nullptr))
  {
    LOGE("Vulkan context initialization fails");
    return false;
  }

  /* Initialize OpenXR Sessions. */
  if (xr_) {
    if (!xr_->initSession()) {
      LOGE("OpenXR sessions initialization fails.");
      return false;
    }
  }

  /* Surface & Swapchain. */
  if (!resetSwapchain()) {
    LOGE("Surface creation fails");
    return false;
  }

  // ---------------------------------------

  /* Complete OpenXR setup (Controllers & Spaces). */
  if (xr_) {
    if (!xr_->completeSetup(camera_)) {
      LOGE("OpenXR initialization completion fails.");
      return false;
    }
  }

  /* World simulation handlers. */
  if (! world_.setup()) {
    LOGE("World managers failed to initialized.");
    return false;
  }

  /* Default Renderer. */
  if (!renderer_.init(context_, &swapchain_interface_)) {
    LOGE("Renderer failed to initialized.");
    return false;
  }

  /* Load assets & instantiate them into the world. */
  assets_.init(world_.scene(), renderer_.uploader());

  /* User Interface. */
  ui_ = std::make_unique<UIController>();
  if (!ui_ || !ui_->init(context_, renderer_.main_render_target(), swapchain_interface_, *wm_)) {
    LOGE("[UI] imgui initialization failed.");
    return false;
  }

  // [~] Capture and handle surface resolution change.
  {
    auto on_resize = [this](uint32_t w, uint32_t h) {
      context_.deviceWaitIdle();
      viewport_size_ = {
        .width = w,
        .height = h,
      };
      LOGV("[Surface resize (w: {}, h: {})]", viewport_size_.width, viewport_size_.height);
      resetSwapchain();
    };
    default_callbacks_ = std::make_unique<DefaultAppEventCallbacks>(on_resize);
    Events::Get().registerCallbacks(default_callbacks_.get());

    viewport_size_ = {
      .width = wm_->surface_width(),
      .height = wm_->surface_height(),
    };
    LOGD("[original viewport size (w: {}, h: {})]", viewport_size_.width, viewport_size_.height);
  }

  /* Framework internal data. */
  {
    // Register user's app callbacks.
    Events::Get().registerCallbacks(this);

    // Time tracker.
    chrono_ = std::chrono::high_resolution_clock::now();

    // Initialize the standard C RNG seed, in cases any lib use it.
    rng_seed_ = static_cast<uint32_t>(std::time(nullptr));
    std::srand(rng_seed_);
  }

  LOGD("--------------------------------------------\n");

  // Default camera setup.
  camera_.makeDefault({viewport_size_.width, viewport_size_.height});

  return true;
}

// ----------------------------------------------------------------------------

bool Application::nextFrame(AppData_t app_data) {
  Events::Get().prepareNextFrame();

  return wm_->poll(app_data)
#if defined(ANDROID)
      && !app_data->destroyRequested
#endif
      ;
}

// ----------------------------------------------------------------------------

void Application::updateTimer() noexcept {
  auto const tick = elapsed_time();
  last_frame_time_ = frame_time_;
  frame_time_ = tick;
}

// ----------------------------------------------------------------------------

void Application::updateInternal() noexcept {
  auto const dt = delta_time();

  if (!swapchain_interface_->is_valid()) {
    resetSwapchain();
  }

  /* User Interface. */
  if (ui_) {
#if !defined(ANDROID)
    ui_->beginFrame();
    buildUI();
    ui_->endFrame();
#elif !defined(NDEBUG)
    HLOGW("Imgui ui is disabled on Android.");
#endif
  }

  /* Set default space on OpenXR */
  if (xr_) {
    auto const& xr_frame_data = xr_->frame_data();
    auto const& xr_default_space = xr_frame_data.space_matrix(XRSpaceId::Local);
    context_.set_default_world_matrix(xr_default_space);
  }

  /* Camera. */
  camera_.update(dt);

  /* Resize renderer on swapchain resize. */
  {
    // (suppose they use the same scale)
    auto const& A = swapchain_interface_->surface_size();
    auto const& B = renderer_.surface_size();
    if (A.width != B.width || A.height != B.height) {
      renderer_.resize(A.width, A.height);
    }
  }

  update(dt);

  /* Internal Systems. */
  assets_.update(frame_time_);
  world_.update(frame_time_);
  renderer_.update(camera_, scene_hierarchy(), frame_time_);
  submitPhysicsDebugDraw();

  lateUpdate(dt);
}

// ----------------------------------------------------------------------------

void Application::submitPhysicsDebugDraw() {
  auto& ph = world_.physics();
  auto const& options = ph.debug();
  if (!options.enabled) {
    ph.set_debug_stats(0.0f, 0u);
    return;
  }

  auto& dd = renderer_.debug_draw();
  auto const depth = options.depth_test ? DebugDraw::Depth::On : DebugDraw::Depth::Off;

  uint32_t lines = 0u;
  auto const t0 = physics::Clock::now();
  world_.submitDebugDraw(
    camera_.matrices().position(),
    [&](vec3 const& a, vec3 const& b, vec3 const& color) {
      ++lines;
      dd.line(a, b, color, options.line_width, depth);
    }
  );
  ph.set_debug_stats(physics::ElapsedMs(t0), lines);
}

// ----------------------------------------------------------------------------

void Application::mainloop(AppData_t app_data) {
  using frame_fn = std::function<bool()>;

  // ----------------------
  // XR
  // ----------------------
  frame_fn xrFrame{[this]() -> bool {
    xr_->pollEvents();

    if (xr_->shouldStopRender()) {
      return false;
    }

    if (xr_->isSessionRunning()) [[likely]] {
      xr_->processFrame(
        [this]() {
          updateInternal();
        },
        [this]() {
          auto const& cmd = renderer_.beginFrame();
          draw(cmd);
          renderer_.endFrame();
        }
      );
    } else {
      std::this_thread::sleep_for(10ms);
    }
    return true;
  }};

  // ----------------------
  // Non XR
  // ----------------------
  frame_fn classicFrame{[this]() -> bool {
    if (wm_->is_active()) [[likely]] {
      updateInternal();
      auto const& cmd = renderer_.beginFrame();
      draw(cmd);
      renderer_.endFrame();
    } else {
      std::this_thread::sleep_for(10ms);
    }
    return true;
  }};

  auto frame{xr_ ? xrFrame : classicFrame};

  LOGD("--- Mainloop ---");
  while (nextFrame(app_data)) {
    updateTimer();
    if (!frame()) {
      break;
    }
    frame_index_++;
  }
}

// ----------------------------------------------------------------------------

bool Application::resetSwapchain() {
  LOGD("[Reset the Swapchain]");
  
  context_.deviceWaitIdle();
  bool bSuccess = false;

  if (!xr_) {
    auto surface_creation = VK_SUCCESS;

    /* Release previous swapchain if any, and create the surface when needed. */
    if (VK_NULL_HANDLE != surface_) [[likely]] {
#if defined(ANDROID)
      // On Android we use a new window, so we recreate everything.
      context_.destroySurface(surface_);
      swapchain_.release();
      surface_creation = CHECK_VK(
        wm_->createWindowSurface(context_.instance(), &surface_)
      );
#else
      // On Desktop we can recreate a new swapchain from the old one.
      swapchain_.release(Swapchain::kKeepPreviousSwapchain);
#endif
    } else {
      // First surface creation.
      surface_creation = CHECK_VK(
        wm_->createWindowSurface(context_.instance(), &surface_)
      );
    }

    // Recreate the Swapchain.
    if (VK_SUCCESS == surface_creation) {
      bSuccess = swapchain_.init(context_, surface_);
    }
  } else {
    // [OpenXR bypass traditionnal Vulkan surface + swapchain creation]
    bSuccess = xr_->resetSwapchain();
  }

  // Update the pointer to the underlying swapchain.
  swapchain_interface_ = xr_ ? xr_->swapchain_interface()
                             : &swapchain_
                             ;
  return bSuccess;
}

// ----------------------------------------------------------------------------

void Application::shutdown() {
  LOGD("--- Shutdown ---");

  context_.deviceWaitIdle();

  LOGD("> Application");
  release();

  if (ui_) {
    LOGD("> UI");
    ui_->release(context_);
    ui_.reset();
  }

  LOGD("> Assets");
  assets_.release();

  LOGD("> Renderer");
  renderer_.release();

  LOGD("> World");
  world_.release();

  if (xr_) {
    LOGD("> OpenXR");
    xr_->shutdown();
    xr_.reset();
  } else {
    LOGD("> Swapchain");
    swapchain_.release();
    context_.destroySurface(surface_);
  }

  LOGD("> Device Context");
  context_.release();

  if (wm_) {
    LOGD("> Window Manager");
    wm_->shutdown();
    wm_.reset();
  }

  LOGD("> Singletons");
  Events::Deinitialize();
  Logger::Deinitialize();
}

/* -------------------------------------------------------------------------- */
