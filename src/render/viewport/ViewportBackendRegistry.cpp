#include "render/viewport/ViewportBackendRegistry.h"

#include <algorithm>
#include <utility>

namespace wolfi::render {

ViewportBackendRegistry& ViewportBackendRegistry::Get()
{
  static ViewportBackendRegistry registry;
  return registry;
}

void ViewportBackendRegistry::Register(Entry entry)
{
  const auto it = std::find_if(
      _entries.begin(), _entries.end(), [&entry](const Entry& existing) { return existing.id == entry.id; });
  if (it != _entries.end()) {
    *it = std::move(entry);
  }
  else {
    _entries.push_back(std::move(entry));
  }
}

bool ViewportBackendRegistry::Contains(const pxr::TfToken& id) const
{
  return _Find(id) != nullptr;
}

std::string ViewportBackendRegistry::GetDisplayName(const pxr::TfToken& id) const
{
  const Entry* entry = _Find(id);
  return entry != nullptr && !entry->displayName.empty() ? entry->displayName : id.GetString();
}

std::unique_ptr<ViewportBackend> ViewportBackendRegistry::Create(const pxr::TfToken& id,
                                                                 VulkanDevice& device,
                                                                 std::string& error) const
{
  const Entry* entry = _Find(id);
  if (entry == nullptr) {
    error = "The renderer is not installed";
    return nullptr;
  }
  return entry->create(device, error);
}

const ViewportBackendRegistry::Entry* ViewportBackendRegistry::_Find(const pxr::TfToken& id) const
{
  const auto it = std::find_if(_entries.begin(), _entries.end(), [&id](const Entry& entry) { return entry.id == id; });
  return it != _entries.end() ? &*it : nullptr;
}

}  // namespace wolfi::render
