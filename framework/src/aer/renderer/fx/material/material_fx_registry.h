#ifndef AER_RENDERER_FX_MATERIAL_MATERIAL_FX_REGISTRY_H_
#define AER_RENDERER_FX_MATERIAL_MATERIAL_FX_REGISTRY_H_

#include <set>
#include <span>
#include <vector>

#include "aer/core/common.h"
#include "aer/backend/types.h"  // for DescriptorSetWriteEntry
#include "aer/assets/types/material.h"         // for assets::MaterialRef, assets::MaterialProxy
#include "aer/renderer/fx/material/material_fx.h"

class RenderContext;

/* -------------------------------------------------------------------------- */

class MaterialFxRegistry {
 public:
  struct Entry {
    MaterialFx* fx{};
    uint32_t material_index{kInvalidIndexU32};
  };

 public:
  MaterialFxRegistry() = default;

  /* Create the initial material fx LUT. */
  void init(RenderContext const& context);

  /* Release all allocated resources. */
  void release();

  /* Register materials of a new asset. Returns one entry per ref, in order,
   * or an empty vector (nothing modified) on failure.
   * Fills MaterialRef::material_index. */
  [[nodiscard]]
  std::vector<Entry> add(
    std::span<assets::MaterialProxy const> proxies,
    std::span<assets::MaterialRef> refs
  );

  /* Push updated for all MaterialFx. */
  void uploadMaterialStorageBuffers() const;

  /* Getters */

  [[nodiscard]]
  MaterialFx* material_fx(assets::MaterialRef const& ref) const;

 private:
  using MaterialModel     = assets::MaterialModel; // std::type_index
  using MaterialFxMap     = std::unordered_map<MaterialModel, MaterialFx*>;
  // using MaterialStatesMap = std::unordered_map<MaterialModel, std::set<assets::MaterialStates>>;

 private:
  MaterialFxMap fx_map_{};
  // MaterialStatesMap states_map_{};
  std::vector<MaterialFx*> active_fx_{};
};

/* -------------------------------------------------------------------------- */

#endif // AER_RENDERER_FX_MATERIAL_MATERIAL_FX_REGISTRY_H_
