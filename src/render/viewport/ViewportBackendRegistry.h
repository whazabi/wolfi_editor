#pragma once

#include "render/viewport/ViewportBackend.h"

#include <pxr/base/tf/token.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace wolfi::render {

// The renderers a viewport can use, in the order they are offered. Filled once at startup, before the first
// viewport exists. Used from the main thread only.
class ViewportBackendRegistry {
 public:
  // Creates a backend. Returns null and fills `error` on failure.
  using Factory = std::function<std::unique_ptr<ViewportBackend>(VulkanDevice& device, std::string& error)>;

  struct Entry {
    pxr::TfToken id;
    std::string displayName;
    Factory create;
  };

  [[nodiscard]] static ViewportBackendRegistry& Get();

  // Adds a backend; an entry with the same id is replaced.
  void Register(Entry entry);

  [[nodiscard]] const std::vector<Entry>& GetEntries() const
  {
    return _entries;
  }
  [[nodiscard]] bool Contains(const pxr::TfToken& id) const;
  // The backend's display name, or the id itself when the backend is not registered.
  [[nodiscard]] std::string GetDisplayName(const pxr::TfToken& id) const;
  [[nodiscard]] std::unique_ptr<ViewportBackend> Create(const pxr::TfToken& id,
                                                        VulkanDevice& device,
                                                        std::string& error) const;

 private:
  [[nodiscard]] const Entry* _Find(const pxr::TfToken& id) const;

  std::vector<Entry> _entries;
};

}  // namespace wolfi::render
