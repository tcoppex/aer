#ifndef AER_ASSETS_TYPES_SKELETON_H_
#define AER_ASSETS_TYPES_SKELETON_H_

#include <memory>
#include <unordered_map>
#include <vector>

#include "aer/assets/types/clip.h"

/* -------------------------------------------------------------------------- */

namespace assets {

struct Skeleton {
  std::string               name{};
  JointBuffer<std::string>  names{};
  JointBuffer<uint32_t>     parents{};
  JointBuffer<uint32_t>     joint_nodes{};      // glTF node index (see PrefabNode::source_node)
  JointBuffer<mat4>         inverse_bind_matrices{};
  JointBuffer<mat4>         global_bind_matrices{};

  Pose                      rest_pose{};        // local joint transforms of the bind pose (empty without animations)

  std::unordered_map<std::string, uint32_t> index_map{};
  std::vector<Clip> clips{}; //

  Skeleton() = default;
  Skeleton(size_t jointCount) { resize(jointCount); }

  [[nodiscard]]
  size_t jointCount() const {
    return global_bind_matrices.size();
  }

  void resize(size_t jointCount) {
    names.assign(jointCount, std::string{});
    parents.assign(jointCount, kInvalidIndexU32);
    joint_nodes.assign(jointCount, kInvalidIndexU32);
    inverse_bind_matrices.assign(jointCount, mat4{lina::identity});
    global_bind_matrices.assign(jointCount, mat4{lina::identity});
    index_map.clear();
  }

  void transformInverseBindMatrices(mat4 const& inv_world) {
    for (auto &inverse_bind_matrix : inverse_bind_matrices) {
      inverse_bind_matrix = lina::mul(inverse_bind_matrix, inv_world);
    }
  }

  [[nodiscard]]
  uint32_t findJoint(std::string const& joint_name) const {
    auto const it = index_map.find(joint_name);
    return (it != index_map.end()) ? it->second : kInvalidIndexU32;
  }

  [[nodiscard]]
  uint32_t findClip(std::string_view clip_name) const {
    for (size_t i = 0; i < clips.size(); ++i) {
      if (clips[i].name == clip_name) {
        return static_cast<uint32_t>(i);
      }
    }
    return kInvalidIndexU32;
  }
};

} // namespace "assets"

/* -------------------------------------------------------------------------- */

#endif // AER_ASSETS_TYPES_SKELETON_H_
