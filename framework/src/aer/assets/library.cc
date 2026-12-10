#include "aer/assets/library.h"

#include <chrono>
#include "aer/core/logger.h"

namespace assets {

/* -------------------------------------------------------------------------- */

void Library::init(AssetUploader& uploader) {
  uploader_ = &uploader;
}

// ----------------------------------------------------------------------------

void Library::release() {
  for (auto& job : pending_) {
    if (job.future.valid()) {
      job.future.wait();
    }
  }
  pending_.clear();
  cache_.clear();
  entries_.clear();

  uploader_ = nullptr;
  next_ticket_ = 0u;
}

// ----------------------------------------------------------------------------

AssetHandle Library::upload(Asset&& asset) {
  LOG_CHECK(uploader_);

  /* Keep the prefab before the asset is consumed by the uploader. */
  auto prefab = asset.prefab;

  auto const ah = uploader_->uploadAsset(std::move(asset));
  if (ah.valid()) {
    entries_[ah.index] = Entry{ah, std::move(prefab)};
  }
  return ah;
}

// ----------------------------------------------------------------------------

AssetHandle Library::loadUncached(std::string_view filename, LoadOptions options) {
  if (auto asset = LoadGLTF(filename, options); asset) {
    return upload(std::move(*asset));
  }
  LOGE("[Library] failed to load asset \"{}\"", filename);
  return {};
}

// ----------------------------------------------------------------------------

AssetHandle Library::load(std::string_view filename, LoadOptions options, bool *out_reused) {
  Key key{std::string(filename), options};

  if (auto const ah = findCached(key); ah.valid()) {
    if (out_reused) { *out_reused = true; }
    return ah;
  }

  auto const ah = loadUncached(filename, options);
  if (ah.valid()) {
    if (out_reused) { *out_reused = false; }
    cache_[std::move(key)] = ah;
  }
  return ah;
}

// ----------------------------------------------------------------------------

bool Library::releaseAsset(AssetHandle ah) {
  LOG_CHECK(uploader_);

  if (!ah.valid()) {
    LOGE("[Library] releaseAsset: invalid handle");
    return false;
  }

  auto const it = entries_.find(ah.index);
  if (it == entries_.end() || it->second.handle != ah) {
    LOGW("[Library] releaseAsset: stale handle");
    return false;
  }

  for (auto const& job : pending_) {
    if (job.cached == ah) {
      LOGE("[Library] releaseAsset: a pending request uses this asset.");
      return false;
    }
  }

  if (!uploader_->releaseAsset(ah)) {
    return false;
  }

  std::erase_if(cache_, [ah](auto const& entry) {
    return entry.second == ah;
  });
  entries_.erase(it);
  return true;
}

// ----------------------------------------------------------------------------

Library::Ticket Library::request(std::string_view filename, LoadOptions options) {
  Pending job{};
  job.ticket = next_ticket_++;
  job.key = Key{std::string(filename), options};

  if (auto const ah = findCached(job.key); ah.valid()) {
    job.cached = ah;
  } else {
    job.future = utils::RunTaskGeneric<std::optional<Asset>>(
      [file = job.key.filename, options] {
        return LoadGLTF(file, options);
      }
    );
  }

  auto const ticket = job.ticket;
  pending_.push_back(std::move(job));
  return ticket;
}

// ----------------------------------------------------------------------------

void Library::cancel(Ticket ticket) {
  for (auto& job : pending_) {
    if (job.ticket == ticket) {
      job.cancelled = true;
      return;
    }
  }
}

// ----------------------------------------------------------------------------

std::vector<Library::Completed> Library::poll(uint32_t max_uploads) {
  std::vector<Completed> done{};
  uint32_t uploads = 0u;

  for (auto it = pending_.begin();
       it != pending_.end() && uploads < max_uploads;
  ) {
    bool const ready = it->cached.valid()
                    || it->future.wait_for(std::chrono::seconds::zero()) == std::future_status::ready;
    if (!ready) {
      ++it;
      continue;
    }

    /* Take the job out of the list first. */
    Pending job = std::move(*it);
    it = pending_.erase(it);

    std::optional<Asset> asset{};
    if (job.future.valid()) {
      asset = job.future.get();
    }

    /* Nobody wants it anymore : drop the host data. */
    if (job.cancelled) {
      continue;
    }

    Completed out{.ticket = job.ticket};

    /* Another request may have uploaded the same asset in the meantime. */
    auto ah = job.cached;
    if (!ah.valid()) {
      ah = findCached(job.key);
    }

    if (ah.valid()) {
      out.handle = ah;
      out.reused = true;
    } else if (asset) {
      ++uploads;
      out.handle = upload(std::move(*asset));
      if (out.handle.valid()) {
        cache_[job.key] = out.handle;
      }
    } else {
      LOGE("[Library] failed to load \"{}\".", job.key.filename);
    }
    done.push_back(out);
  }
  return done;
}

// ----------------------------------------------------------------------------

Prefab const* Library::findPrefab(AssetHandle ah) const {
  auto const it = entries_.find(ah.index);
  return (it != entries_.end() && it->second.handle == ah)
       ? it->second.prefab.get()
       : nullptr;
}

// ----------------------------------------------------------------------------

AssetHandle Library::findCached(Key const& key) {
  auto const it = cache_.find(key);
  if (it == cache_.end()) {
    return {};
  }
  if (findPrefab(it->second)) {
    return it->second;
  }
  cache_.erase(it);
  return {};
}

/* -------------------------------------------------------------------------- */

} // namespace "assets"