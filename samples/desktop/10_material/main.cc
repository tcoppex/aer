/* -------------------------------------------------------------------------- */
//
//    10 - material
//
//  Where we don't bother and use the internal rendering system.
//
/* -------------------------------------------------------------------------- */

#include "aer/application.h"
#include "aer/core/camera/arcball_controller.h"
#include "aer/core/input/events.h"

/* -------------------------------------------------------------------------- */

class SampleApp final : public Application {
 private:
  bool setup() final {
    wm_->set_title("10 - kavalkada materia");

    /* Setup the ArcBall camera. */
    {
      arcball_controller_.set_target(vec3(-1.25f, 0.75f, 0.0f));
      arcball_controller_.set_view(lina::kPi/16.0f, lina::kPi/6.0f);
      arcball_controller_.set_dolly(5.0f);
      camera_.set_controller(&arcball_controller_);
    }

    /* Fallback background color if the skybox is not rendered. */
    renderer_.set_clear_color({ 0.48f, 0.06f, 0.07f, 1.0f });

    /* Setup the renderer's skybox. */
    renderer_.setSkybox(ASSETS_DIR "textures/rogland_clear_night_2k.hdr");

    /* Load a glTF Scene. */
#if 0
    model = assets_.load(ASSETS_DIR "models/AlphaBlendModeTest.glb");
#else
    model_ = assets_.loadAsync(
      ASSETS_DIR "models/AlphaBlendModeTest.glb",
      entt::null,
      lina::identity,
      {},
      [](entt::entity, bool success) {
        LOGI("AlphaBlendModeTest: {}", success ? "ready" : "failed");
      }
    );
#endif

    return true;
  }

  void buildUI() final {
    ImGui::Begin("Settings");
    {
      ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
      ImGui::Separator();
      // ----------------------------------

      struct Operator { char const* name; Tonemapping value; };
      static constexpr Operator kOperators[] = {
        { "None",           Tonemapping::None },
        { "Linear",         Tonemapping::Linear },
        { "Reinhard",       Tonemapping::SimpleReinhard },
        { "Luma Reinhard",  Tonemapping::LumaReinhard },
        { "ACES",           Tonemapping::FilmicACES },
        { "Uncharted 2",    Tonemapping::Uncharted2 },
        { "PBR Neutral",    Tonemapping::PBRNeutral },
      };

      auto const current = renderer_.tonemapping();
      char const* label = "-";
      for (auto const& op : kOperators) {
        if (op.value == current) {
          label = op.name;
        }
      }
      if (ImGui::BeginCombo("Tonemapping", label)) {
        for (auto const& op : kOperators) {
          if (ImGui::Selectable(op.name, op.value == current)) {
            renderer_.set_tonemapping(op.value);
          }
        }
        ImGui::EndCombo();
      }

      float ev = renderer_.exposure();
      if (ImGui::SliderFloat("Exposure (EV)", &ev, -6.0f, 6.0f)) {
        renderer_.set_exposure(ev);
      }

      /* Background only brightness (the lighting is not affected). */
      float sky_intensity = renderer_.skybox().hdr_intensity();
      if (ImGui::SliderFloat("Sky intensity", &sky_intensity, 0.0f, 4.0f)) {
        renderer_.skybox().set_hdr_intensity(sky_intensity);
      }
      ImGui::Separator();
      // ----------------------------------

      /* Screen-door fade of the geometry close to the camera. */
      {
        auto fade = renderer_.near_fade();
        bool changed = ImGui::SliderFloat("Fade hidden dist.",  &fade.x, 0.0f, 10.0f);
        changed     |= ImGui::SliderFloat("Fade visible dist.", &fade.y, 0.0f, 10.0f);
        if (changed) {
          renderer_.set_near_fade(fade.x, fade.y);
        }
      }
      ImGui::Separator();
      // ----------------------------------

      if (assets_.isLoading(model_)) {
        ImGui::TextUnformatted("Loading model...");
      }
    }
    ImGui::End();
  }

  void update(float const /*dt*/) {
    auto const& E = Events::Get();
    for (auto const& fn : E.droppedFilenames()) {
      if (fn.ends_with(".glb") || fn.ends_with(".gltf")) {
        mat4 placement = lina::identity;
        placement[3] = vec4(next_x_, 0.0f, 0.0f, 1.0f);
        model_ = assets_.loadAsync(fn, entt::null, placement, {},
          [this](entt::entity e, bool success) {
            if (success) { next_x_ += 2.0f; }
          }
        );
      }
    }
  }

 private:
  ArcBallController arcball_controller_{};
  entt::entity model_{entt::null};
  float next_x_{0.0f};
};

// ----------------------------------------------------------------------------

ENTRY_POINT(SampleApp)

/* -------------------------------------------------------------------------- */
