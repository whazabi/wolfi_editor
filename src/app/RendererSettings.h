#pragma once

#include "render/hydra/rendererSettings.h"

#include <pxr/base/tf/token.h>
#include <pxr/base/vt/value.h>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wolfi::hydra {
class WolfiHydraEngine;
}  // namespace wolfi::hydra

namespace wolfi::app {

// The render settings Hydra renderers publish (HdRenderSettingDescriptor: name, key, default value), and the
// values the user chose for them.
//
// A Viewport publishes a renderer's descriptors when it activates the renderer, so the Preferences dialog can
// offer them without owning a renderer. Values that differ from a setting's default are kept in Settings
// under "viewport.rendererSettings.<pluginId>" as "key=value" entries and applied to every engine running
// that renderer.
namespace renderer_settings {

using Setting = hydra::WolfiHydraRendererSetting;
using SettingList = hydra::WolfiHydraRendererSettingsList;

// Records the settings a renderer offers; replaces what was published for pluginId before.
void PublishDescriptors(const pxr::TfToken& pluginId, SettingList settings);
// Renderers that published settings in this session, in the order they first did.
[[nodiscard]] std::vector<pxr::TfToken> PublishedRenderers();
// The settings pluginId published, or an empty list.
[[nodiscard]] SettingList Descriptors(const pxr::TfToken& pluginId);

// The stored values of pluginId's settings that differ from their defaults, as text, keyed by setting key.
[[nodiscard]] std::map<std::string, std::string> LoadOverrides(const pxr::TfToken& pluginId);
// The value a setting currently has: its stored override when it parses, otherwise its default.
[[nodiscard]] pxr::VtValue CurrentValue(const pxr::TfToken& pluginId, const Setting& setting);
// Stores text as the setting's value. A value equal to the default removes the stored entry.
// Returns false and fills error when text is not a valid value of the setting's type.
bool SetOverride(const pxr::TfToken& pluginId, const Setting& setting, std::string_view text, std::string* error);
void ClearOverride(const pxr::TfToken& pluginId, const pxr::TfToken& key);
void ClearOverrides(const pxr::TfToken& pluginId);

// The values a text setting accepts, or an empty list when it takes any text. Hydra's setting descriptors carry
// no choices, so the editor knows them by setting key.
[[nodiscard]] const std::vector<std::string>& Choices(const Setting& setting);

// Text form of a setting value, as stored and shown: true/false, integers, floats in round-trip form, strings.
[[nodiscard]] std::string FormatValue(const pxr::VtValue& value);
// Parses text into a value of the same type as the setting's default; nullopt when it does not parse or is not one
// of the setting's choices (matched in any case, returned as Choices spells them).
[[nodiscard]] std::optional<pxr::VtValue> ParseValue(const Setting& setting, std::string_view text);

// Sets every setting the engine's renderer offers to its stored value or, without one, to its default.
void ApplyToEngine(hydra::WolfiHydraEngine& engine, const pxr::TfToken& pluginId);

}  // namespace renderer_settings
}  // namespace wolfi::app
