/* -------------------------------------------------------------------------- */
//
//    17 - ragdoll
//
//  Where a character falls apart.
//
//  Note: in Debug build the physic engine can drop framerate unexpectedly.
//
/* -------------------------------------------------------------------------- */

#include <algorithm>
#include <string_view>

#include "aer/application.h"
#include "aer/core/camera/arcball_controller.h"
#include "aer/core/input/events.h"

#include "aer/assets/asset.h"
#include "aer/world/animation/system/animation_system.h"
#include "aer/world/physics/system/physics_components.h"
#include "aer/world/ragdoll/ragdoll_components.h"
#include "aer/world/ragdoll/ragdoll_system.h"

/* -------------------------------------------------------------------------- */

class SampleApp final : public Application {
 private:
  // A walking cycle of the genan asset.
  static constexpr size_t kDefaultClip    = 19u;
  static constexpr float  kClipFade       = 0.25f;
  static constexpr float  kFloorHalfSize  = 1.5f;
  static constexpr float  kBallRadius     = 0.12f;
  static constexpr float  kKillHeight     = -20.0f;
  static constexpr float  kHitMargin      = 0.015f;
  static constexpr size_t kMaxBalls       = 24u;

  static constexpr std::string_view kModelFilename = ASSETS_DIR "models/genan_fixed.glb";

  static
  assets::Mesh BuildBallMesh() {
    assets::Mesh mesh{};
    Geometry::MakeSphere(mesh, kBallRadius);
    return mesh;
  }

  static
  physics::JointDesc Swing(float max_swing, float max_twist) {
    return physics::SwingTwistJoint{ max_swing, -max_twist, max_twist };
  }

  static
  assets::MaterialProxy MakeLook(float r, float g, float b, float roughness) {
    assets::MaterialProxy m{};
    m.pbr_mr.basecolor_factor = vec4(r, g, b, 1.0f);
    m.pbr_mr.metallic_factor  = 0.0f;
    m.pbr_mr.roughness_factor = roughness;
    return m;
  }

  static
  assets::Mesh BuildFloorMesh(vec3 size) {
    assets::Mesh mesh{};
    Geometry::MakeBox(mesh, size.x, size.y, size.z);
    return mesh;
  }

  /* Capsule layout of the genan rig, lengths come from its skeleton.
   * (clavicles and feet have no body, they follow their parent) */
  static
  std::vector<ecs::BoneDesc> MakeBones(float k) {
    return {
      { .joint = "bone0",  .child = "bone7",  .radius = k * 0.11f },                                  // pelvis (root)
      { .joint = "bone7",  .child = "bone8",  .radius = k * 0.10f, .joint_type = Swing(0.30f, 0.20f) },   // spine
      { .joint = "bone8",  .child = "bone9",  .radius = k * 0.12f, .joint_type = Swing(0.30f, 0.20f) },   // chest
      { .joint = "bone9",  .length = 0.22f,   .radius = k * 0.10f, .joint_type = Swing(0.60f, 0.60f) },   // head (leaf)

      { .joint = "bone13", .child = "bone14", .radius = k * 0.05f,  .joint_type = Swing(1.20f, 0.80f) },  // +X arm
      { .joint = "bone14", .child = "bone15", .radius = k * 0.04f,  .joint_type = Swing(1.00f, 0.30f) },
      { .joint = "bone15", .child = "bone28", .radius = k * 0.035f, .joint_type = Swing(0.60f, 0.30f) },
      { .joint = "bone17", .child = "bone18", .radius = k * 0.05f,  .joint_type = Swing(1.20f, 0.80f) },  // -X arm
      { .joint = "bone18", .child = "bone19", .radius = k * 0.04f,  .joint_type = Swing(1.00f, 0.30f) },
      { .joint = "bone19", .child = "bone29", .radius = k * 0.035f, .joint_type = Swing(0.60f, 0.30f) },

      { .joint = "bone1",  .child = "bone2",  .radius = k * 0.08f,  .joint_type = Swing(1.00f, 0.40f) },  // +X leg
      { .joint = "bone2",  .child = "bone3",  .radius = k * 0.06f,  .joint_type = Swing(0.90f, 0.20f) },
      { .joint = "bone4",  .child = "bone5",  .radius = k * 0.08f,  .joint_type = Swing(1.00f, 0.40f) },  // -X leg
      { .joint = "bone5",  .child = "bone6",  .radius = k * 0.06f,  .joint_type = Swing(0.90f, 0.20f) },
    };
  }

  /* Combo box over a list of names, the index is clamped. */
  static
  bool Combo(char const* label, std::vector<std::string> const& items, int& index) {
    if (items.empty()) {
      return false;
    }
    index = std::clamp(index, 0, static_cast<int>(items.size()) - 1);

    bool changed = false;
    if (ImGui::BeginCombo(label, items[index].c_str())) {
      for (int i = 0; i < static_cast<int>(items.size()); ++i) {
        bool const selected = (i == index);
        if (ImGui::Selectable(items[i].c_str(), selected)) {
          index = i;
          changed = true;
        }
        if (selected) {
          ImGui::SetItemDefaultFocus();
        }
      }
      ImGui::EndCombo();
    }
    return changed;
  }

 private:
  bool setup() final {
    wm_->set_title("17 - ragdoll");

#if !defined(NDEBUG)
  LOGW("In Debug mode the physic engine can drop framerate unexpectedly!");
#endif

    /* Setup the ArcBall camera. */
    {
      arcball_controller_.set_target(vec3(0.0f, 1.0f, 0.0f));
      arcball_controller_.set_view(lina::kPi/16.0f, lina::kPi/6.0f);
      arcball_controller_.set_dolly(5.0f);
      camera_.set_controller(&arcball_controller_);
    }

    renderer_.set_clear_color({ 0.35f, 0.5f, 0.2f, 1.0f });
    renderer_.setSkybox(ASSETS_DIR "textures/qwantani_dusk_2_puresky_2k.hdr");

    /* The bodies are drawn over the mesh. */
    physics_system().debug().enabled = false;

    createFloor();

    ball_asset_ = assets_.addAsset(
      assets::CreateNamedMeshAsset("ball", BuildBallMesh(), MakeLook(
        lina::to_linear_channel(0.85f),
        lina::to_linear_channel(0.16f),
        lina::to_linear_channel(0.22f),
        1.0f
      ))
    );

    return createCharacter();
  }

  void update(float const dt) final {
    if (Events::Get().keyPressed(Key_R)) {
      auto& ragdoll = ragdoll_system();
      if (!ragdoll.isActive(character_)) {
        ragdoll.activate(character_);
      } else {
        resetRagdoll();
      }
    }

    if (Events::Get().keyPressed(Key_Space)) {
      shoot();
    }
    if (lethal_balls_) {
      activateOnBallHit(dt);
    }
    removeFallenBalls();
  }

  void buildUI() final {
    auto& physics = physics_system();
    auto& debug = physics.debug();
    auto& animation = animation_system();

    ImGui::Begin("Settings");
    {
      ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);

      auto const& stats = physics.stats();
      ImGui::Text("Bodies: %u (active %u)", physics.simulation().body_count(), stats.active_bodies);
      ImGui::Text("Steps: %u | %.2f ms (peak %.2f)", stats.steps, stats.update_ms, stats.update_peak_ms);
      ImGui::Text("Write back: %.2f ms", stats.writeback_ms);
      ImGui::Text("Debug draw: %.2f ms | %u lines", stats.debug_ms, stats.debug_lines);

      ImGui::SeparatorText("Animation");
      if (!clip_names_.empty()) {
        auto const state = animation.state(character_);

        Combo("Clip", clip_names_, clip_);
        if (ImGui::Button("Play")) {
          play();
        }
        ImGui::SameLine();
        if (ImGui::Button(state.playing ? "Pause" : "Resume")) {
          if (state.playing) {
            animation.pause(character_);
          } else {
            animation.resume(character_);
          }
        }
        if (ImGui::SliderFloat("Speed", &speed_, 0.0f, 2.0f, "%.2f")) {
          animation.setSpeed(character_, speed_);
        }
      } else {
        ImGui::TextUnformatted("No animation clip in this asset.");
      }

      ImGui::SeparatorText("Ragdoll");
      {
        auto &ragdoll = ragdoll_system();
        bool bodies = hasRagdoll();

        if (ImGui::Checkbox("Bodies", &bodies)) {
          if (bodies) {
            createRagdoll();
          } else {
            ragdoll.destroy(character_);
          }
        }
        ImGui::Text("Physics bodies: %u", physics.simulation().body_count());

        if (ImGui::SliderFloat("Radius scale", &radius_scale_, 0.5f, 1.5f, "%.2f") && hasRagdoll()) {
          resetRagdoll();
        }

        ImGui::BeginDisabled(!hasRagdoll());
        if (!ragdoll.isActive(character_)) {
          if (ImGui::Button("Ragdoll! (r)")) {
            if (!ragdoll.activate(character_)) {
              LOGW("The ragdoll could not be activated.");
            }
          }
        } else if (ImGui::Button("Reset (r)")) {
          resetRagdoll();
        }
      }
      ImGui::EndDisabled();

      ImGui::SeparatorText("Shoot (Space)");
      ImGui::SliderFloat("Speed (m/s)", &shoot_speed_, 2.0f, 40.0f, "%.1f");
      ImGui::Checkbox("Lethal balls", &lethal_balls_);
      if (ImGui::Button("Shoot (space)")) {
        shoot();
      }

      ImGui::SeparatorText("Debug draw");
      ImGui::Checkbox("Enabled", &debug.enabled);
      ImGui::Checkbox("Shapes", &debug.shapes);
      ImGui::Checkbox("Sleeping colors", &debug.sleeping_colors);
      ImGui::Checkbox("Bounding boxes", &debug.bounding_boxes);
      ImGui::Checkbox("Centers of mass", &debug.centers_of_mass);
      ImGui::Checkbox("Constraints", &debug.constraints);
      ImGui::Checkbox("Depth test", &debug.depth_test);
    }
    ImGui::End();
  }

 private:
  /* A static body: a Collider alone on a mesh instance. */
  void createFloor() {
    using namespace ecs::component;

    auto const floorSize = vec3(kFloorHalfSize, 0.1f, kFloorHalfSize);
    auto const ah = assets_.addAsset(
      assets::CreateNamedMeshAsset("floor",
        BuildFloorMesh(floorSize),
        MakeLook(0.30f, 0.33f, 0.37f, 0.9f)
      )
    );
    if (!ah.valid()) {
      LOGW("Invalid floor asset handle");
      return;
    }

    auto const e = assets_.createInstance(ah);
    if (e == entt::null) {
      return;
    }

    auto& hierarchy = scene_hierarchy();
    hierarchy.registry.emplace<Collider>(e, Collider{
      .shape = physics::BoxShape{floorSize},
      .friction = 0.6f,
    });
    hierarchy.get<Transform>(e).translation = vec3(0.0f, -floorSize.y, 0.0f);
  }

  void shoot() {
    using namespace ecs::component;

    if (!ball_asset_.valid()) {
      return;
    }
    auto const e = assets_.createInstance(ball_asset_);
    if (e == entt::null) {
      return;
    }

    auto const& M = camera_.matrices();
    vec3 const direction = M.direction();

    auto& hierarchy = scene_hierarchy();
    hierarchy.registry.emplace<Collider>(e, Collider{
      .shape = physics::SphereShape{kBallRadius},
      .friction = 0.6f,
    });
    hierarchy.registry.emplace<RigidBody>(e, RigidBody{
      .quality = physics::MotionQuality::Continuous,
      .density = 2000.0f,
      .linear_velocity = shoot_speed_ * direction,
    });
    hierarchy.get<Transform>(e).translation = M.position() + 1.0f * direction;

    balls_.push_back(e);
    if (balls_.size() > kMaxBalls) {
      assets_.destroyInstance(balls_.front());
      balls_.erase(balls_.begin());
    }
  }

  void clearBalls() {
    for (auto const e : balls_) {
      assets_.destroyInstance(e);
    }
    balls_.clear();
  }

  /* Activates the ragdoll when a ball is about to touch one of its bodies.
   *
   * The ball is swept along its path over the coming physics step. Activating
   * one step *before* the contact lets the ball meet dynamic bodies, so the
   * solver gives them its momentum. */
  void activateOnBallHit(float dt) {
    using namespace ecs::component;

    auto& registry = scene_hierarchy().registry;
    auto& ragdoll = ragdoll_system();
    if (!hasRagdoll() || ragdoll.isActive(character_)) {
      return;
    }

    auto const& world = physics_system().simulation();
    float const look_ahead = std::max(dt, physics::SimulationSettings{}.fixed_timestep);

    // The bodies of a ragdoll carry their instance as user data.
    auto const owner = static_cast<uint64_t>(entt::to_integral(character_));

    for (auto const e : balls_) {
      auto const* body = registry.try_get<PhysicsBody>(e);
      if (!body || body->id == physics::kInvalidBodyId) {
        continue;   // not simulated yet
      }

      auto const hits = world.sweepBody(
        body->id, look_ahead * world.linearVelocity(body->id), kHitMargin
      );
      bool const hit_character = std::any_of(hits.begin(), hits.end(), [&](auto const& hit) {
        return world.userData(hit.body) == owner;
      });

      if (hit_character) {
        if (!ragdoll.activate(character_)) {
          LOGW("The ragdoll could not be activated.");
        }
        return;
      }
    }
  }

  void removeFallenBalls() {
    auto& hierarchy = scene_hierarchy();
    std::erase_if(balls_, [&](entt::entity e) {
      if (hierarchy.get<ecs::component::Transform>(e).translation.y >= kKillHeight) {
        return false;
      }
      assets_.destroyInstance(e);
      return true;
    });
  }

  void play() {
    animation_system().play(character_, clip_names_[clip_], true, kClipFade);
  }


  bool createCharacter() {
    asset_ = assets_.loadAsset(kModelFilename);
    if (!asset_.valid()) {
      return false;
    }

    character_ = assets_.createInstance(asset_);
    if (character_ == entt::null) {
      return false;
    }

    clip_names_ = animation_system().clipNames(character_);
    if (!clip_names_.empty()) {
      clip_ = static_cast<int>(std::min(kDefaultClip, clip_names_.size() - 1u));
      play();
    }

    createRagdoll();
    return true;
  }

  void createRagdoll() {
    auto const bones = MakeBones(radius_scale_);
    if (!ragdoll_system().create(character_, bones)) {
      LOGW("the ragdoll could not be created.");
    }
  }

  void resetRagdoll() {
    ragdoll_system().destroy(character_);
    createRagdoll();
    clearBalls();
  }

  bool hasRagdoll() {
    return scene_hierarchy().registry.all_of<ecs::component::Ragdoll>(character_);
  }

 private:
  ArcBallController arcball_controller_{};

  AssetHandle ball_asset_{};
  std::vector<entt::entity> balls_{};
  float shoot_speed_{18.0f};
  bool lethal_balls_{true};

  AssetHandle asset_{};
  entt::entity character_{entt::null};

  std::vector<std::string> clip_names_{};
  int clip_{0};
  float speed_{1.0f};

  float radius_scale_{1.25f};
};

// ----------------------------------------------------------------------------

ENTRY_POINT(SampleApp)

/* -------------------------------------------------------------------------- */