#include "aer/asset_manager.h"

/* -------------------------------------------------------------------------- */

void AssetManager::init(ecs::Hierarchy& scene, assets::AssetUploader& uploader) {
  library_.init(uploader);
  loader_.init(library_, scene);
}

void AssetManager::release() {
  loader_.release();
  library_.release();
}

void AssetManager::update(float time) {
  loader_.update(time);
}

entt::entity AssetManager::load(
  std::string_view filename,
  entt::entity parent,
  mat4 const& local,
  assets::LoadOptions options
) {
  return loader_.load(filename, parent, local, options);
}

entt::entity AssetManager::loadAsync(
  std::string_view filename,
  entt::entity parent,
  mat4 const& local,
  assets::LoadOptions options,
  SceneLoader::LoadCallback load_cb
) {
  return loader_.loadAsync(filename, parent, local, options, load_cb);
}

bool AssetManager::isLoading(entt::entity instance_root) const {
  return loader_.isLoading(instance_root);
}

AssetHandle AssetManager::addAsset(assets::Asset&& asset) {
  return library_.upload(std::move(asset));
}

bool AssetManager::releaseAsset(AssetHandle ah) {
  return loader_.releaseAsset(ah);
}

entt::entity AssetManager::createInstance(
  AssetHandle ah,
  entt::entity parent,
  mat4 const& local
) {
  return loader_.createInstance(ah, parent, local);
}

void AssetManager::destroyInstance(entt::entity instance_root) {
  loader_.destroyInstance(instance_root);
}

AssetHandle AssetManager::loadAsset(
  std::string_view filename,
  assets::LoadOptions options
) {
  return library_.load(filename, options);
}

assets::Prefab const* AssetManager::findPrefab(AssetHandle ah) const {
  return library_.findPrefab(ah);
}

/* -------------------------------------------------------------------------- */