#ifndef AER_WORLD_ANIMATION_SYSTEM_MODIFIER_H_
#define AER_WORLD_ANIMATION_SYSTEM_MODIFIER_H_

#include <cstdint>
#include <algorithm>                    // std::clamp

#include "entt/entt.hpp"

#include "aer/core/common.h"
#include "aer/world/animation/ik_states.h"   // animation::WeightRamp

/* -------------------------------------------------------------------------- */

namespace ecs {

class Hierarchy;

namespace component {
struct Skin;
}

// ----------------------------------------------------------------------------

struct ModifierTag;
using ModifierId = Handle<ModifierTag>;

enum class ModifierKind : uint8_t {
  LookAt,
  TwoBoneIK,
  ChainIK,
  FootIK,
};

// (tmp?)
[[nodiscard]]
constexpr int SolveOrder(ModifierKind kind) {
  switch (kind) {
    case ModifierKind::LookAt:    return 0;
    case ModifierKind::TwoBoneIK:
    case ModifierKind::FootIK:    return 1;
    case ModifierKind::ChainIK:   return 2;
  }
  return 3;
}

/* What a modifier may touch while it solves. */
struct ModifierContext {
  Hierarchy& scene;
  component::Skin const& skin;
  entt::entity entity{};
  animation::CollisionQuery const& ground;
  float dt{};
};

// ----------------------------------------------------------------------------

//
//    Modifier
//
//  An object of the animator's stack, solved after Hierarchy::update(): it reads
//  world transforms and writes local ones.
//
class Modifier {
 public:
  virtual ~Modifier() = default;

  /* Advance the time based state, in advance() before the pose evaluation. */
  virtual void tick(float dt) { blend.step(dt); }

  /* Before any modifier solves: update what the solvers need (targets, offsets). */
  virtual void prepare(ModifierContext const& /*ctx*/) {}

  /* Solve in postUpdate(), after the hierarchy update. */
  virtual void solve(ModifierContext const& /*ctx*/) {}

  /* After every modifier solved: corrections that depend on the solved pose. */
  virtual void finalize(ModifierContext const& /*ctx*/) {}

  [[nodiscard]]
  ModifierKind kind() const noexcept { return kind_; }

  void setWeight(float weight, float blend_seconds = 0.0f) {
    blend.set(std::clamp(weight, 0.0f, 1.0f), blend_seconds);
  }

  [[nodiscard]]
  float weight() const { return blend.applied; }

 public:
  uint32_t id{kInvalidIndexU32};
  animation::WeightRamp blend{};

 protected:
  explicit Modifier(ModifierKind kind) : kind_(kind) {}

 private:
  ModifierKind const kind_;
};

// ----------------------------------------------------------------------------

/* Typed access, nullptr if `modifier` is not a T. */
template<typename T>
[[nodiscard]]
T* As(Modifier& modifier) {
  return (modifier.kind() == T::kKind) ? static_cast<T*>(&modifier) : nullptr;
}

template<typename T>
[[nodiscard]]
T* As(Modifier* modifier) {
  return (modifier && (modifier->kind() == T::kKind)) ? static_cast<T*>(modifier) : nullptr;
}

} // namespace "ecs"

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ANIMATION_SYSTEM_MODIFIER_H_