#include "app/RendererSettings.h"

#include "app/Settings.h"
#include "render/hydra/HydraEngine.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <system_error>
#include <utility>

namespace wolfi::app::renderer_settings {

namespace {

constexpr std::string_view kOverridesKeyPrefix = "viewport.rendererSettings.";

// Descriptors published in this session, in publication order. Used from the main thread only.
std::vector<std::pair<pxr::TfToken, SettingList>>& Published()
{
  static std::vector<std::pair<pxr::TfToken, SettingList>> published;
  return published;
}

std::string OverridesKey(const pxr::TfToken& pluginId)
{
  return std::string(kOverridesKeyPrefix) + pluginId.GetString();
}

std::string_view Trim(std::string_view text)
{
  const auto isSpace = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
  while (!text.empty() && isSpace(text.front())) {
    text.remove_prefix(1);
  }
  while (!text.empty() && isSpace(text.back())) {
    text.remove_suffix(1);
  }
  return text;
}

std::string Lower(std::string_view text)
{
  std::string result(text);
  std::transform(result.begin(), result.end(), result.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return result;
}

template <typename T>
std::optional<T> ParseNumber(std::string_view text)
{
  text = Trim(text);
  if (!text.empty() && text.front() == '+') {
    text.remove_prefix(1);
  }
  T value{};
  const char* end = text.data() + text.size();
  const auto [last, error] = std::from_chars(text.data(), end, value);
  if (text.empty() || error != std::errc() || last != end) {
    return std::nullopt;
  }
  return value;
}

template <typename T>
std::string FormatNumber(T value)
{
  char buffer[64];
  const auto [last, error] = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return error == std::errc() ? std::string(buffer, last) : std::string();
}

// Rewrites pluginId's stored overrides, keeping entries of keys the renderer no longer publishes.
void StoreOverrides(const pxr::TfToken& pluginId, const std::map<std::string, std::string>& overrides)
{
  std::vector<std::string> entries;
  entries.reserve(overrides.size());
  for (const auto& [key, text] : overrides) {
    entries.push_back(key + "=" + text);
  }
  Settings::Get().SetStringList(OverridesKey(pluginId), std::move(entries));
}

}  // namespace

void PublishDescriptors(const pxr::TfToken& pluginId, SettingList settings)
{
  auto& published = Published();
  const auto it = std::find_if(
      published.begin(), published.end(), [&pluginId](const auto& entry) { return entry.first == pluginId; });
  if (it != published.end()) {
    it->second = std::move(settings);
  }
  else {
    published.emplace_back(pluginId, std::move(settings));
  }
}

std::vector<pxr::TfToken> PublishedRenderers()
{
  std::vector<pxr::TfToken> ids;
  for (const auto& entry : Published()) {
    ids.push_back(entry.first);
  }
  return ids;
}

SettingList Descriptors(const pxr::TfToken& pluginId)
{
  for (const auto& entry : Published()) {
    if (entry.first == pluginId) {
      return entry.second;
    }
  }
  return {};
}

std::map<std::string, std::string> LoadOverrides(const pxr::TfToken& pluginId)
{
  std::map<std::string, std::string> overrides;
  for (const std::string& entry : Settings::Get().GetStringList(OverridesKey(pluginId))) {
    // Keys may contain ':' (namespaces), never '=': split at the first '='.
    const std::size_t separator = entry.find('=');
    if (separator == std::string::npos || separator == 0) {
      continue;
    }
    overrides.insert_or_assign(entry.substr(0, separator), entry.substr(separator + 1));
  }
  return overrides;
}

pxr::VtValue CurrentValue(const pxr::TfToken& pluginId, const Setting& setting)
{
  const std::map<std::string, std::string> overrides = LoadOverrides(pluginId);
  if (const auto it = overrides.find(setting.key.GetString()); it != overrides.end()) {
    if (std::optional<pxr::VtValue> value = ParseValue(setting, it->second)) {
      return *value;
    }
  }
  return setting.defValue;
}

bool SetOverride(const pxr::TfToken& pluginId, const Setting& setting, std::string_view text, std::string* error)
{
  const std::optional<pxr::VtValue> value = ParseValue(setting, text);
  if (!value) {
    if (error != nullptr) {
      switch (setting.type) {
        case Setting::TYPE_FLAG:
          *error = "expects true or false";
          break;
        case Setting::TYPE_INT:
          *error = setting.defValue.IsHolding<unsigned int>() ? "expects a whole number >= 0" : "expects a whole number";
          break;
        case Setting::TYPE_FLOAT:
          *error = "expects a number";
          break;
        case Setting::TYPE_STRING:
          *error = "is not one of its choices";
          break;
      }
    }
    return false;
  }

  std::map<std::string, std::string> overrides = LoadOverrides(pluginId);
  if (*value == setting.defValue) {
    overrides.erase(setting.key.GetString());
  }
  else {
    overrides.insert_or_assign(setting.key.GetString(), FormatValue(*value));
  }
  StoreOverrides(pluginId, overrides);
  return true;
}

void ClearOverride(const pxr::TfToken& pluginId, const pxr::TfToken& key)
{
  std::map<std::string, std::string> overrides = LoadOverrides(pluginId);
  if (overrides.erase(key.GetString()) > 0) {
    StoreOverrides(pluginId, overrides);
  }
}

void ClearOverrides(const pxr::TfToken& pluginId)
{
  // Entries of settings the renderer did not publish this session stay, as they may belong to another version.
  std::map<std::string, std::string> overrides = LoadOverrides(pluginId);
  for (const Setting& setting : Descriptors(pluginId)) {
    overrides.erase(setting.key.GetString());
  }
  StoreOverrides(pluginId, overrides);
}

const std::vector<std::string>& Choices(const Setting& setting)
{
  static const std::vector<std::string> none;
  // HdWolfi's shadow technique.
  static const std::vector<std::string> shadowModes = {"Off", "PCF", "PCSS", "RTX"};
  static const pxr::TfToken shadowModeKey("wolfi:shadowMode");
  return setting.type == Setting::TYPE_STRING && setting.key == shadowModeKey ? shadowModes : none;
}

std::string FormatValue(const pxr::VtValue& value)
{
  if (value.IsHolding<bool>()) {
    return value.UncheckedGet<bool>() ? "true" : "false";
  }
  if (value.IsHolding<int>()) {
    return FormatNumber(value.UncheckedGet<int>());
  }
  if (value.IsHolding<unsigned int>()) {
    return FormatNumber(value.UncheckedGet<unsigned int>());
  }
  if (value.IsHolding<float>()) {
    return FormatNumber(value.UncheckedGet<float>());
  }
  if (value.IsHolding<std::string>()) {
    return value.UncheckedGet<std::string>();
  }
  return {};
}

std::optional<pxr::VtValue> ParseValue(const Setting& setting, std::string_view text)
{
  switch (setting.type) {
    case Setting::TYPE_FLAG: {
      const std::string word = Lower(Trim(text));
      if (word == "true" || word == "1" || word == "on" || word == "yes") {
        return pxr::VtValue(true);
      }
      if (word == "false" || word == "0" || word == "off" || word == "no") {
        return pxr::VtValue(false);
      }
      return std::nullopt;
    }
    case Setting::TYPE_INT:
      // The value keeps the default's type: renderers read it back with that type.
      if (setting.defValue.IsHolding<unsigned int>()) {
        if (const std::optional<unsigned int> number = ParseNumber<unsigned int>(text)) {
          return pxr::VtValue(*number);
        }
        return std::nullopt;
      }
      if (const std::optional<int> number = ParseNumber<int>(text)) {
        return pxr::VtValue(*number);
      }
      return std::nullopt;
    case Setting::TYPE_FLOAT:
      if (const std::optional<float> number = ParseNumber<float>(text)) {
        return pxr::VtValue(*number);
      }
      return std::nullopt;
    case Setting::TYPE_STRING: {
      const std::vector<std::string>& choices = Choices(setting);
      if (choices.empty()) {
        return pxr::VtValue(std::string(text));
      }
      const std::string word = Lower(Trim(text));
      for (const std::string& choice : choices) {
        if (Lower(choice) == word) {
          return pxr::VtValue(choice);
        }
      }
      return std::nullopt;
    }
  }
  return std::nullopt;
}

void ApplyToEngine(hydra::WolfiHydraEngine& engine, const pxr::TfToken& pluginId)
{
  const std::map<std::string, std::string> overrides = LoadOverrides(pluginId);
  for (const Setting& setting : engine.GetRendererSettingsList()) {
    pxr::VtValue value = setting.defValue;
    if (const auto it = overrides.find(setting.key.GetString()); it != overrides.end()) {
      if (std::optional<pxr::VtValue> parsed = ParseValue(setting, it->second)) {
        value = std::move(*parsed);
      }
    }
    // Defaults are applied too, so removing an override takes effect in running viewports.
    if (engine.GetRendererSetting(setting.key) != value) {
      engine.SetRendererSetting(setting.key, value);
    }
  }
}

}  // namespace wolfi::app::renderer_settings
