#include "aer/assets/private/extract_mesh_helpers.h"

#include <algorithm>
#include <iterator>

#if defined(FRAMEWORK_HAS_DRACO) && VKPLAYGROUND_HAS_DRACO
#include <draco/compression/decode.h>
#include <draco/mesh/mesh.h>
static constexpr bool kFrameworkHasDraco{true};
#else
static constexpr bool kFrameworkHasDraco{false};
#endif

/* -------------------------------------------------------------------------- */

namespace {

bool DecompressDracoPrimitive(
  cgltf_primitive const& prim,
  std::vector<VertexInternal_t>& vertices,
  std::vector<uint32_t>& indices
) {
  if (!prim.has_draco_mesh_compression) {
    LOGE("Error: Primitive does not have draco compression.");
    return false;
  }

  cgltf_draco_mesh_compression const& draco = prim.draco_mesh_compression;
  if (!draco.buffer_view || !draco.buffer_view->buffer || !draco.buffer_view->buffer->data) {
    LOGE("Error: Draco buffer view is invalid.");
    return false;
  }

#if VKPLAYGROUND_HAS_DRACO
  std::unique_ptr<draco::Mesh> draco_mesh{};
  {
    cgltf_accessor const* pos_accessor = nullptr;

    for (cgltf_size attrib_index = 0; attrib_index < draco.attributes_count; ++attrib_index) {
      if (draco.attributes[attrib_index].type == cgltf_attribute_type_position) {
        pos_accessor = draco.attributes[attrib_index].data;
        break;
      }
    }
    if (!pos_accessor) {
      LOGE("Draco primitive has no POSITION attribute");
      return false;
    }

    cgltf_buffer_view const* view = draco.buffer_view; //pos_accessor->buffer_view;
    LOG_CHECK(view);

    cgltf_buffer const* buffer = view->buffer;
    uint8_t const* draco_data = reinterpret_cast<const uint8_t*>(buffer->data) + view->offset;
    size_t const draco_size = view->size;

    draco::DecoderBuffer decoder_buffer;
    decoder_buffer.Init(reinterpret_cast<const char*>(draco_data), draco_size);

    draco::Decoder decoder;
    if (auto result = decoder.DecodeMeshFromBuffer(&decoder_buffer); result.ok()) {
      draco_mesh = std::move(result).value();
    }
  }

  if (!draco_mesh) {
    LOGE("Draco decompression failed");
    return false;
  }

  uint32_t const vertex_count = draco_mesh->num_points();
  vertices.resize(vertex_count);

  for (cgltf_size attrib_index = 0; attrib_index < draco.attributes_count; ++attrib_index) {
    cgltf_attribute const& attrib = draco.attributes[attrib_index];

    draco::PointAttribute const* pt_attr = nullptr;

    switch (attrib.type) {
      case cgltf_attribute_type_position:
        pt_attr = draco_mesh->GetNamedAttribute(draco::GeometryAttribute::POSITION);
        for (uint32_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
          auto &vertex = vertices[vertex_index];
          pt_attr->GetValue(draco::AttributeValueIndex(vertex_index), lina::ptr(vertex.position));
        }
        break;

      case cgltf_attribute_type_normal:
        pt_attr = draco_mesh->GetNamedAttribute(draco::GeometryAttribute::NORMAL);
        for (uint32_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
          auto &vertex = vertices[vertex_index];
          pt_attr->GetValue(draco::AttributeValueIndex(vertex_index), lina::ptr(vertex.normal));
        }
        break;

      case cgltf_attribute_type_texcoord:
        if (attrib.index > 0) {
          LOGW("MultiTexturing not supported (Draco)");
          continue;
        }
        pt_attr = draco_mesh->GetNamedAttribute(draco::GeometryAttribute::TEX_COORD);
        for (uint32_t vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
          auto &vertex = vertices[vertex_index];
          pt_attr->GetValue(draco::AttributeValueIndex(vertex_index), lina::ptr(vertex.texcoord));
        }
        break;

      default:
        LOGW("Unsupported Draco attribute type: {}", int(attrib.type));
        break;
    }
  }

  // Indices.
  if (prim.indices) {
    const int num_faces = draco_mesh->num_faces();
    indices.reserve(num_faces * 3);

    for (draco::FaceIndex face_index(0); face_index < num_faces; ++face_index) {
      const draco::Mesh::Face& face = draco_mesh->face(face_index);
      for (auto const& face_pt : face) {
        indices.push_back(face_pt.value());
      }
    }
  }
#endif

  return true;
}

// ----------------------------------------------------------------------------

void ExtractPrimitiveVertices(
  cgltf_primitive const& prim,
  std::vector<VertexInternal_t>& vertices
) {
  uint32_t const vertex_count = prim.attributes[0].data->count;
  vertices.resize(vertex_count);

  for (cgltf_size attrib_index = 0; attrib_index < prim.attributes_count; ++attrib_index) {
    cgltf_attribute const& attrib{ prim.attributes[attrib_index] };
    cgltf_accessor const* accessor = attrib.data;
    LOG_CHECK(accessor->count == vertex_count);

    // Positions.
    if (attrib.type == cgltf_attribute_type_position) {
      LOG_CHECK(accessor->type == cgltf_type_vec3);
      // LOGD( "> loading positions." );
      for (cgltf_size vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
        auto& vertex = vertices[vertex_index];
        cgltf_accessor_read_float( accessor, vertex_index, lina::ptr(vertex.position), 3);
      }
    }
    // Normals.
    else if (attrib.type == cgltf_attribute_type_normal) {
      LOG_CHECK(accessor->type == cgltf_type_vec3);
      // LOGD( "> loading normals." );
      for (cgltf_size vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
        auto& vertex = vertices[vertex_index];
        cgltf_accessor_read_float( accessor, vertex_index, lina::ptr(vertex.normal), 3);
      }
    }
    // Tangents
    else if (attrib.type == cgltf_attribute_type_tangent) {
      // LOG_CHECK(accessor->type == cgltf_type_vec4);
      // LOGD( "> loading tangents." );
      for (cgltf_size vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
        auto& vertex = vertices[vertex_index];
        cgltf_accessor_read_float( accessor, vertex_index, lina::ptr(vertex.tangent), 4);
        // vec3 t3 = vec3(lina::mul(world_matrix, vec4(lina::to_vec3(tangent), 0.0f)));
        // vertex.tangent = vec4(t3, vertex.tangent.w);
      }
    }
    // Texcoords.
    else if (attrib.type == cgltf_attribute_type_texcoord) {
      LOG_CHECK(accessor->type == cgltf_type_vec2);
      if (attrib.index <= 0) {
        // LOGD( "> loading texture coordinates." );
        for (cgltf_size vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
          auto& vertex = vertices[vertex_index];
          cgltf_accessor_read_float( accessor, vertex_index, lina::ptr(vertex.texcoord), 2);
        }
      }
    }
    // (Joints and weights are extracted apart, see ExtractPrimitiveSkin.)
  }
}

// ----------------------------------------------------------------------------

bool ExtractPrimitiveSkin(
  cgltf_primitive const& prim,
  uint32_t vertex_count,
  std::vector<scene::SkinVertex>& skin_vertices
) {
  cgltf_accessor const* joints{};
  cgltf_accessor const* weights{};

  for (cgltf_size attrib_index = 0; attrib_index < prim.attributes_count; ++attrib_index) {
    cgltf_attribute const& attrib{ prim.attributes[attrib_index] };

    if (attrib.type != cgltf_attribute_type_joints
     && attrib.type != cgltf_attribute_type_weights) {
      continue;
    }
    if (attrib.index > 0) {
      LOGW("[GLTF] Only 4 joint influences per vertex are supported ({} ignored).", attrib.name);
      continue;
    }
    (attrib.type == cgltf_attribute_type_joints ? joints : weights) = attrib.data;
  }

  if (!joints && !weights) {
    return false;
  }
  if (!joints || !weights) {
    LOGW("[GLTF] A primitive has joints without weights (or the opposite), skin ignored.");
    return false;
  }
  if (joints->type != cgltf_type_vec4 || weights->type != cgltf_type_vec4
   || joints->count != vertex_count   || weights->count != vertex_count) {
    LOGW("[GLTF] A primitive has malformed skin attributes, skin ignored.");
    return false;
  }

  skin_vertices.resize(vertex_count);

  for (cgltf_size vertex_index = 0; vertex_index < vertex_count; ++vertex_index) {
    auto& skin_vertex = skin_vertices[vertex_index];

    cgltf_uint j[scene::SkinVertex::kMaxInfluences]{};
    cgltf_float w[scene::SkinVertex::kMaxInfluences]{};
    cgltf_accessor_read_uint(joints, vertex_index, j, scene::SkinVertex::kMaxInfluences);
    cgltf_accessor_read_float(weights, vertex_index, w, scene::SkinVertex::kMaxInfluences);

    // Weights are expected to sum to one, but exporters are not always accurate.
    float sum = 0.0f;
    for (uint32_t k = 0; k < scene::SkinVertex::kMaxInfluences; ++k) {
      w[k] = std::max(w[k], 0.0f);
      sum += w[k];
    }
    if (sum <= lina::kEpsilon) {
      // Unweighted vertex, bind it to the first joint.
      std::fill(std::begin(w), std::end(w), 0.0f);
      w[0] = 1.0f;
      sum = 1.0f;
      j[0] = 0u;
    }

    for (uint32_t k = 0; k < scene::SkinVertex::kMaxInfluences; ++k) {
      // (an unused influence still points to a valid joint)
      skin_vertex.joints[k]  = (w[k] > 0.0f) ? j[k] : 0u;
      skin_vertex.weights[k] = w[k] / sum;
    }
  }
  return true;
}

// ----------------------------------------------------------------------------

// Reads position and normal deltas of every morph target (tangent deltas are ignored).
bool ExtractPrimitiveMorphTargets(
  cgltf_primitive const& prim,
  uint32_t vertex_count,
  std::vector<scene::MorphDelta>& deltas
) {
  deltas.assign(
    static_cast<size_t>(prim.targets_count) * vertex_count, scene::MorphDelta{}
  );
  std::vector<cgltf_float> scratch(static_cast<size_t>(vertex_count) * 3u);

  for (cgltf_size t = 0; t < prim.targets_count; ++t) {
    cgltf_morph_target const& target = prim.targets[t];
    scene::MorphDelta* dst = deltas.data() + t * vertex_count;

    for (cgltf_size a = 0; a < target.attributes_count; ++a) {
      cgltf_attribute const& attrib = target.attributes[a];
      bool const is_position = (attrib.type == cgltf_attribute_type_position);
      bool const is_normal   = (attrib.type == cgltf_attribute_type_normal);
      if (!is_position && !is_normal) {
        continue;
      }

      cgltf_accessor const* accessor = attrib.data;
      if (!accessor || accessor->type != cgltf_type_vec3 || accessor->count != vertex_count) {
        LOGW("[GLTF] A morph target has a malformed attribute, morph targets ignored.");
        return false;
      }
      if (cgltf_accessor_unpack_floats(accessor, scratch.data(), scratch.size()) < scratch.size()) {
        LOGW("[GLTF] A morph target attribute could not be read, morph targets ignored.");
        return false;
      }

      for (uint32_t v = 0; v < vertex_count; ++v) {
        auto& out = is_position ? dst[v].position : dst[v].normal;
        out = vec4{scratch[3u * v + 0u], scratch[3u * v + 1u], scratch[3u * v + 2u], 0.0f};
      }
    }
  }
  return true;
}

} // namespace ""

/* -------------------------------------------------------------------------- */

bool IsPrimitiveSupported(cgltf_primitive const& prim, bool restructure) {
  if (prim.attributes_count == 0u) {
    LOGW("[GLTF] A primitive was missing attributes.");
    return false;
  }
  if (prim.has_draco_mesh_compression && (!kFrameworkHasDraco || !restructure)) {
    LOGW("[GLTF] Draco mesh compression is not supported.");
    return false;
  }
  // The restructured path only builds triangle lists.
  if (restructure ? (prim.type != cgltf_primitive_type_triangles)
                  : (ConvertTopology(prim) == Geometry::Topology::kUnknown)) {
    LOGW("[GLTF] Unsupported primitive type, skipped.");
    return false;
  }
  if (prim.targets_count > 0) {
    LOGW("[GLTF] Morph targets are not supported.");
  }
  for (cgltf_size k = 0; k < prim.attributes_count; ++k) {
    if (prim.attributes[k].data->is_sparse) {
      LOGW("[GLTF] Sparse attributes are not supported.");
      return false;
    }
  }
  return true;
}

// ----------------------------------------------------------------------------

bool AppendPrimitiveIndices(
  cgltf_primitive const& prim,
  bool force32,
  scene::Mesh& mesh,
  Geometry::Primitive& primitive
) {
  cgltf_accessor const* accessor = prim.indices;
  auto const format = ConvertIndexFormat(accessor);
  if (format == Geometry::IndexFormat::kUnknown) {
    LOGW("[GLTF] Unsupported index format.");
    return false;
  }

  cgltf_buffer_view const* view = accessor->buffer_view;
  if (!view || !view->buffer) {
    LOGW("[GLTF] Invalid buffer view for indices.");
    return false;
  }

  auto const* view_data = cgltf_buffer_view_data(view);
  if (!view_data) {
    LOGW("[GLTF] Indices buffer view has no data.");
    return false;
  }

  size_t const index_size = cgltf_component_size(accessor->component_type);
  size_t const stride = accessor->stride ? accessor->stride : index_size;

  auto const* src = reinterpret_cast<std::byte const*>(view_data)
                  + accessor->offset;

  primitive.indexCount = static_cast<uint32_t>(accessor->count);

  if (force32 && format != Geometry::IndexFormat::U32) {
    std::vector<uint32_t> indices(accessor->count);
    for (size_t i = 0; i < accessor->count; ++i) {
      if (format == Geometry::IndexFormat::U16) {
        uint16_t v;
        std::memcpy(&v, src + i * stride, sizeof(v));
        indices[i] = v;
      } else {
        indices[i] = static_cast<uint8_t>(src[i * stride]);
      }
    }
    mesh.set_index_format(Geometry::IndexFormat::U32);
    primitive.indexOffset = mesh.addIndicesData(
      std::as_bytes(std::span(indices))
    );
  } else {
    if (mesh.index_count() > 0 && mesh.index_format() != format) {
      LOGW("[GLTF] Primitives of a mesh use different index formats.");
    }
    mesh.set_index_format(format);
    primitive.indexOffset = mesh.addIndicesData(
      std::span(src, accessor->count * stride)
    );
  }
  return true;
}

// ----------------------------------------------------------------------------

bool AppendPrimitiveRestructured(
  cgltf_primitive const& prim,
  bool force32,
  std::vector<VertexInternal_t>& vertices,   // scratch
  std::vector<scene::SkinVertex>& skin_vertices, // scratch
  scene::Mesh& mesh,
  Geometry::Primitive& primitive
) {
  vertices.clear();

  if (prim.has_draco_mesh_compression) {
    std::vector<uint32_t> indices{};
    if (!DecompressDracoPrimitive(prim, vertices, indices)) {
      return false;
    }
    if (prim.indices) {
      mesh.set_index_format(Geometry::IndexFormat::U32);
      primitive.indexCount  = static_cast<uint32_t>(indices.size());
      primitive.indexOffset = mesh.addIndicesData(
        std::as_bytes(std::span(indices))
      );
    }
  } else {
    ExtractPrimitiveVertices(prim, vertices);
    if (prim.indices && !AppendPrimitiveIndices(prim, force32, mesh, primitive)) {
      return false;
    }
  }

  uint64_t const offset = mesh.addVerticesData(std::as_bytes(std::span(vertices)));
  primitive.vertexCount   = static_cast<uint32_t>(vertices.size());
  primitive.bufferOffsets = VertexInternal_t::GetAttributeOffsetMap(offset); //

  if (!prim.has_draco_mesh_compression) {
    // [Optional] skin block right after the main one (same vertex order).
    if (ExtractPrimitiveSkin(prim, primitive.vertexCount, skin_vertices)) {
      if (!mesh.hasAttribute(Geometry::AttributeType::Joints)) {
        for (auto const& [type, info] : scene::SkinVertex::GetAttributeInfoMap()) {
          mesh.addAttribute(type, info);
        }
      }
      uint64_t const skin_offset = mesh.addVerticesData(std::as_bytes(std::span(skin_vertices)));
      primitive.bufferOffsets[Geometry::AttributeType::Joints]  = skin_offset;
      primitive.bufferOffsets[Geometry::AttributeType::Weights] = skin_offset;
    }

    // [Optional] morph targets block, after the skin one (same vertex order).
    if (prim.targets_count > 0u) {
      std::vector<scene::MorphDelta> morph_deltas{};
      if (ExtractPrimitiveMorphTargets(prim, primitive.vertexCount, morph_deltas)) {
        primitive.morphOffset      = mesh.addVerticesData(std::as_bytes(std::span(morph_deltas)));
        primitive.morphTargetCount = static_cast<uint32_t>(prim.targets_count);
      }
    }
  }

  return true;
}

// ----------------------------------------------------------------------------

bool AppendPrimitiveRaw(
  cgltf_primitive const& prim,
  scene::Mesh& mesh,
  Geometry::Primitive& primitive
) {
  auto is_flat = [](cgltf_accessor const* acc) {
    constexpr size_t kAccessorOffsetLimit = 2048;
    return (acc->offset == 0) || (acc->offset >= kAccessorOffsetLimit);
  };

  if (mesh.primitive_count() == 0u) {
    mesh.set_topology(ConvertTopology(prim));
    for (cgltf_size j = 0; j < prim.attributes_count; ++j) {
      auto const& attribute = prim.attributes[j];
      auto const* accessor  = attribute.data;
      if (auto type = ConvertAttributeType(attribute);
          type != Geometry::AttributeType::kUnknown) {
        mesh.addAttribute(type, {
          .format = ConvertAttributeFormat(accessor),
          .offset = static_cast<uint32_t>(is_flat(accessor) ? 0u : accessor->offset),
          .stride = static_cast<uint32_t>(accessor->stride),
        });
      }
    }
  } else if (ConvertTopology(prim) != mesh.topology()) {
    LOGW("[GLTF] Primitives of a mesh must share the same topology, skipped.");
    return false;
  }

  if (prim.indices && !AppendPrimitiveIndices(prim, /*force32*/false, mesh, primitive)) {
    return false;
  }

  std::map<cgltf_accessor const*, uint64_t> accessor_offsets{};
  for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
    auto const& attribute = prim.attributes[a];
    auto type = ConvertAttributeType(attribute);
    if (type == Geometry::AttributeType::kUnknown) {
      continue;
    }
    auto const* accessor = attribute.data;
    primitive.vertexCount = static_cast<uint32_t>(accessor->count);

    uint64_t offset{};
    if (is_flat(accessor)) {
      auto const* view = accessor->buffer_view;
      auto const* view_data = cgltf_buffer_view_data(view);
      auto const* base = reinterpret_cast<std::byte const*>(view_data)
                       + accessor->offset;
      offset = mesh.addVerticesData(std::span(base, view->size - accessor->offset));
      accessor_offsets[accessor] = offset;
    } else {
      offset = accessor_offsets[accessor];
    }
    primitive.bufferOffsets[type] = offset;
  }
  return true;
}

/* -------------------------------------------------------------------------- */
