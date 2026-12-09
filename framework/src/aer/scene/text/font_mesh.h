#ifndef AER_SCENE_TEXT_FONT_MESH_H_
#define AER_SCENE_TEXT_FONT_MESH_H_

#include <span>
#include <string>
#include <unordered_map>
#include <vector>

#include "aer/core/common.h"
#include "aer/assets/types/mesh.h"
#include "aer/scene/text/font.h"

namespace scene {

/* -------------------------------------------------------------------------- */

class FontMesh : public assets::Mesh {
 public:
  struct GlyphInfo {
    uint32_t primitive_index{};
    uint32_t count{};
  };

  struct GlyphDrawInfo {
    char16_t code{};
    mat4 matrix{lina::identity};
    uint32_t primitive_index{};
    uint32_t primitive_count{};
  };

  struct TextDrawInfo {
    std::vector<GlyphDrawInfo> glyphs{};
    int32_t cx{};
  };

 public:
  FontMesh() = default;
  ~FontMesh() = default;

  void reset() {
    *this = {};
  }

  [[nodiscard]]
  bool generate(
    Font const& font,
    float extrusionDepth = Path2D::kDefaultExtrusionDepth,
    uint32_t extrusionSampleCount = Path2D::kDefaultExtrusionSampleCount
  );

  [[nodiscard]]
  TextDrawInfo buildTextDrawInfo(
    std::u16string const& text,
    bool enableKerning = true
  ) const;

 private:
  Font const* font_ptr_{};
  std::unordered_map<char16_t, GlyphInfo> glyph_info_map_{};
};

/* -------------------------------------------------------------------------- */

} // namespace "scene"

#endif // AER_SCENE_TEXT_FONT_MESH_H_
