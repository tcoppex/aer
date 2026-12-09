#ifndef AER_WORLD_ANIMATION_GRAPH_H_
#define AER_WORLD_ANIMATION_GRAPH_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "aer/core/common.h"

namespace assets {
struct Skeleton;
}

/* -------------------------------------------------------------------------- */

namespace animation {

struct ParamTag;
using ParamId = Handle<ParamTag>;

struct StateTag;
using StateId = Handle<StateTag>;

// ----------------------------------------------------------------------------

struct BlendTree1D {
  struct Entry {
    std::string clip{};
    float threshold{};
    uint32_t clip_index{kInvalidIndexU32};
  };

  struct Weights {
    uint32_t a{};
    uint32_t b{};
    float t{};
  };

  std::string name{};
  std::string parameter{};
  std::vector<Entry> entries{};
  ParamId parameter_id{};                 // resolved by CompileGraph
};

// ----------------------------------------------------------------------------

struct StateMachine {
  struct State {
    std::string name{};
    std::string motion{};                 // clip or blend tree name
    bool loop{true};                      // clip only (tree always loop)
  };

  struct Condition {
    enum class Op : uint8_t {
      Greater,
      Less,
      Trigger
    };
    std::string parameter{};
    Op op{Op::Greater};
    float value{};
  };

  struct Transition {
    std::string from{};
    std::string to{};
    std::vector<Condition> conditions{};
    bool on_finish{false};                // when true, source must be a non looping clip ending
    float exit_time{-1.0f};               // when >= 0.0f, reach time before transition
    float fade{0.25f};                    // cross-fade duration (s)
  };

  std::string name{};
  std::string initial{};
  std::vector<State> states{};
  std::vector<Transition> transitions{};

  [[nodiscard]]
  uint32_t findState(std::string const& state_name) const noexcept {
    for (size_t i = 0; i < states.size(); ++i) {
      if (states[i].name == state_name) {
        return static_cast<uint32_t>(i);
      }
    }
    return kInvalidIndexU32;
  }
};

// ----------------------------------------------------------------------------

struct GraphDesc {
  struct Parameter {
    std::string name{};
    float default_value{};
    bool trigger{false};
    float expiry{0.0f};                     // seconds before a pending trigger lapses (0 = never)
  };

  std::string name{};
  std::vector<Parameter> parameters{};      // optionnal
  std::vector<BlendTree1D> trees{};
  StateMachine machine{};                   // optionnal
};

// ----------------------------------------------------------------------------

/* Compiled graph resolved against one skeleton.
 * Immutable and shared by every animator using it.*/
struct Graph {
  struct State {
    std::string name{};
    uint32_t clip{kInvalidIndexU32};
    uint32_t tree{kInvalidIndexU32};        // only set when the motion is a blend tree
    bool loop{true};
  };

  struct Condition {
    ParamId parameter{};
    StateMachine::Condition::Op op{};
    float value{};
  };

  struct Transition {
    StateId from{};
    StateId to{};
    std::vector<Condition> conditions{};
    bool on_finish{false};
    float exit_time{-1.0f};
    float fade{0.25f};
  };

  std::string name{};

  std::shared_ptr<GraphDesc const> source{};
  std::vector<GraphDesc::Parameter> parameters{};

  std::vector<BlendTree1D>  trees{};
  std::vector<State>        states{};
  std::vector<Transition>   transitions{};
  StateId                   initial{};      // invalid when there is no machine

  [[nodiscard]]
  ParamId findParameter(std::string_view n) const noexcept {
    for (size_t i = 0; i < parameters.size(); ++i) {
      if (parameters[i].name == n) {
        return ParamId{static_cast<uint32_t>(i)};
      }
    }
    return {};
  }

  [[nodiscard]]
  StateId findState(std::string_view n) const noexcept {
    for (size_t i = 0; i < states.size(); ++i) {
      if (states[i].name == n) {
        return StateId{static_cast<uint32_t>(i)};
      }
    }
    return {};
  }

  [[nodiscard]]
  uint32_t findTree(std::string_view n) const noexcept {
    for (size_t i = 0; i < trees.size(); ++i) {
      if (trees[i].name == n) {
        return static_cast<uint32_t>(i);
      }
    }
    return kInvalidIndexU32;
  }
};

/* -------------------------------------------------------------------------- */

BlendTree1D::Weights ComputeBlendTreeWeights(BlendTree1D const& tree, float value);

/* Resolve a graph description against a skeleton (clip indices, parameter and state ids).
 * Returns null when a name can't be resolved. */
[[nodiscard]]
std::shared_ptr<Graph const> CompileGraph(
  std::shared_ptr<GraphDesc const> desc,
  assets::Skeleton const& skeleton
);

} // namespace animation

/* -------------------------------------------------------------------------- */

#endif // AER_WORLD_ANIMATION_GRAPH_H_