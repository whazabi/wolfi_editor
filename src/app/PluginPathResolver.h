#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace wolfi::app {

// Settings key: Hydra renderer plugin id the Viewport starts with. Empty selects the built-in fallback.
inline constexpr const char* kDefaultRendererSettingKey = "viewport.defaultRenderer";
// Settings key: folders of user-imported Hydra renderer plugins, registered by Initialize().
inline constexpr const char* kRendererPluginPathsSettingKey = "viewport.rendererPluginPaths";

class PluginPathResolver {
 public:
  // Registers the bundled USD plugins and the imported renderer plugin folders. Must run before Hydra first
  // looks for renderer plugins: USD searches for them only once per process.
  static void Initialize();

  // The renderer type names (types deriving from HdRendererPlugin) declared by the plugInfo.json files below
  // `directory`. Empty with a readable reason in `error` when there are none.
  [[nodiscard]] static std::vector<std::string> FindRendererPluginTypes(const std::filesystem::path& directory,
                                                                        std::string& error);
};

}  // namespace wolfi::app
