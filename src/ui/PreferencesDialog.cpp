#include "ui/PreferencesDialog.h"

#include "app/PluginPathResolver.h"
#include "app/Settings.h"
#include "render/hydra/HydraEngine.h"
#include "scripting/PythonEnvironment.h"
#include "text/Utf8.h"
#include "ui/DialogStyle.h"
#include "ui/FileDialog.h"
#include "ui/Panel.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <string_view>
#include <system_error>
#include <utility>

namespace wolfi::ui {

using namespace dialog_style;

namespace {

constexpr float kDialogWidth = 680.0f;
constexpr float kItemHeight = 28.0f;
// Fraction of the dialog width at which the value column starts.
constexpr float kValueColumn = 0.34f;
// The same for render setting rows, whose labels are long and values short.
constexpr float kWideLabelValueColumn = 0.64f;
constexpr float kCaretWidth = 1.5f;
constexpr float kButtonHeight = 22.0f;
constexpr float kButtonGap = 6.0f;
constexpr float kButtonTextPadding = 10.0f;
// Buttons are laid out without a Panel at hand (for hit testing), so their width uses an approximate glyph width.
constexpr float kApproxCharWidth = 7.5f;
constexpr float kChoiceHeight = 24.0f;
constexpr float kChoiceArrowWidth = 10.0f;
constexpr float kRadioSize = 12.0f;
constexpr float kRadioInset = 3.0f;

constexpr render::Color kButtonBackground{0.19f, 0.23f, 0.30f, 1.0f};
constexpr render::Color kAccent{0.38f, 0.62f, 0.95f, 1.0f};
constexpr render::Color kWarningColor{0.95f, 0.74f, 0.36f, 1.0f};
constexpr render::Color kErrorColor{0.95f, 0.45f, 0.42f, 1.0f};

constexpr std::string_view kStormRendererId = "HdStormRendererPlugin";

std::string PathToUtf8(const std::filesystem::path& path)
{
  const std::u8string text = path.u8string();
  return std::string(text.begin(), text.end());
}

std::filesystem::path PathFromUtf8(const std::string& text)
{
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

std::string RendererName(const pxr::TfToken& id)
{
  std::string name = hydra::WolfiHydraEngine::GetRendererDisplayName(id);
  return name.empty() ? id.GetString() : name;
}

// The renderer the Viewport starts with when no default is chosen (see Viewport::_EnsureEngine).
std::string FallbackRendererId()
{
#ifdef WOLFI_BUNDLED_RENDERER_PLUGIN
  return WOLFI_BUNDLED_RENDERER_PLUGIN;
#else
  return std::string(kStormRendererId);
#endif
}

// Shortens `text` from the front with "..." until it fits into maxWidth.
std::string FitTextFromStart(Panel& panel, const std::string& text, float maxWidth)
{
  if (maxWidth <= 0.0f) {
    return {};
  }
  if (panel.MeasureTextWidth(text, kTextSize) <= maxWidth) {
    return text;
  }
  constexpr std::string_view kEllipsis = "...";
  std::size_t start = 0;
  while (start < text.size()) {
    ++start;
    // Never cut a UTF-8 sequence in half.
    while (start < text.size() && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
      ++start;
    }
    std::string candidate = std::string(kEllipsis) + text.substr(start);
    if (panel.MeasureTextWidth(candidate, kTextSize) <= maxWidth) {
      return candidate;
    }
  }
  return std::string(kEllipsis);
}

float ButtonWidth(const std::string& text)
{
  return kApproxCharWidth * static_cast<float>(text.size()) + kButtonTextPadding * 2.0f;
}

}  // namespace

std::string_view PreferencesDialog::_Title() const
{
  return "Preferences";
}

float PreferencesDialog::_PreferredWidth() const
{
  return kDialogWidth;
}

void PreferencesDialog::_OnOpen()
{
  _statuses = {};
  _edit = {};
  _openChoices = {};
  _Rebuild();
}

void PreferencesDialog::_OnClose()
{
  if (_edit.active && !_CommitEdit()) {
    _CancelEdit();
  }
}

bool PreferencesDialog::_OnKey(int key, int action, int /*mods*/)
{
  if (_OpenChoiceListBounds() && key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
    _CloseChoiceList();
    return true;
  }
  if (!_edit.active) {
    return false;
  }
  if (action == GLFW_PRESS || action == GLFW_REPEAT) {
    switch (key) {
      case GLFW_KEY_ENTER:
      case GLFW_KEY_KP_ENTER:
        _CommitEdit();
        break;
      case GLFW_KEY_ESCAPE:
        if (action == GLFW_PRESS) {
          _CancelEdit();
        }
        break;
      case GLFW_KEY_BACKSPACE:
        // Remove the last code point, not just its last byte.
        while (!_edit.text.empty() && text::IsUtf8Continuation(_edit.text.back())) {
          _edit.text.pop_back();
        }
        if (!_edit.text.empty()) {
          _edit.text.pop_back();
        }
        _Rebuild();
        break;
      default:
        break;
    }
  }
  // Every key belongs to the edit while it is open.
  return true;
}

void PreferencesDialog::_OnChar(unsigned int codepoint)
{
  if (!_edit.active) {
    return;
  }
  text::AppendUtf8(_edit.text, static_cast<char32_t>(codepoint));
  _Rebuild();
}

// ---------------------------------------------------------------------------------------------------------------
// Content

void PreferencesDialog::_Rebuild()
{
  _rows.clear();
  _BuildGeneral();
  _BuildViewport();
  _BuildScripting();
  _Relayout();
}

void PreferencesDialog::_AddStatus(SectionId section)
{
  const Status& status = _statuses[static_cast<std::size_t>(section)];
  if (status.text.empty()) {
    return;
  }
  Row row;
  row.kind = Row::Kind::Status;
  row.value = status.text;
  row.valueColor = status.warning ? kErrorColor : kWarningColor;
  _rows.push_back(std::move(row));
}

void PreferencesDialog::_SetStatus(SectionId section, std::string text, bool warning)
{
  _statuses[static_cast<std::size_t>(section)] = {std::move(text), warning};
}

void PreferencesDialog::_BuildGeneral()
{
  _rows.push_back({.kind = Row::Kind::Section, .label = "General"});

  Row file;
  file.label = "Settings file";
  file.value = PathToUtf8(app::Settings::Get().GetFilePath());
  file.valueColor = kDimTextColor;
  file.buttons = {{"Open in editor", [this] { _OpenSettingsFile(); }}, {"Reload", [this] { _ReloadSettings(); }}};
  _rows.push_back(std::move(file));
  _AddStatus(SectionId::General);
}

void PreferencesDialog::_BuildViewport()
{
  _rows.push_back({.kind = Row::Kind::Section, .label = "Viewport"});

  const app::Settings& settings = app::Settings::Get();
  const std::string defaultRenderer = settings.GetString(app::kDefaultRendererSettingKey);
  const std::vector<std::string> importedFolders = settings.GetStringList(app::kRendererPluginPathsSettingKey);

  // Renderer types each imported folder declares, to mark imported renderers and folders that are not loaded yet.
  std::map<std::string, std::vector<std::string>> importedTypes;
  for (const std::string& folder : importedFolders) {
    std::string ignored;
    importedTypes[folder] = app::PluginPathResolver::FindRendererPluginTypes(PathFromUtf8(folder), ignored);
  }
  const auto isImported = [&importedTypes](const std::string& id) {
    return std::any_of(importedTypes.begin(), importedTypes.end(), [&id](const auto& entry) {
      return std::find(entry.second.begin(), entry.second.end(), id) != entry.second.end();
    });
  };

  const pxr::TfTokenVector installed = hydra::WolfiHydraEngine::GetRendererPlugins();
  const auto isInstalled = [&installed](const std::string& id) {
    return std::find(installed.begin(), installed.end(), pxr::TfToken(id)) != installed.end();
  };

  _rows.push_back({.kind = Row::Kind::Item,
                   .label = "Default renderer",
                   .value = "Used by the Viewport at startup",
                   .valueColor = kDimTextColor});

  Row fallback;
  fallback.label = "Automatic";
  const std::string fallbackId = FallbackRendererId();
  fallback.value = isInstalled(fallbackId) ? RendererName(pxr::TfToken(fallbackId)) : std::string(kStormRendererId);
  fallback.valueColor = kDimTextColor;
  fallback.radio = true;
  fallback.selected = defaultRenderer.empty();
  fallback.onSelect = [this] { _SetDefaultRenderer({}); };
  _rows.push_back(std::move(fallback));

  for (const pxr::TfToken& id : installed) {
    Row row;
    row.label = RendererName(id);
    row.value = id.GetString() + (isImported(id.GetString()) ? "  (imported)" : "");
    row.valueColor = kDimTextColor;
    row.radio = true;
    row.selected = defaultRenderer == id.GetString();
    row.onSelect = [this, plugin = id.GetString()] { _SetDefaultRenderer(plugin); };
    _rows.push_back(std::move(row));
  }

  // A chosen default that is no longer installed stays visible, so it can be replaced.
  if (!defaultRenderer.empty() && !isInstalled(defaultRenderer)) {
    Row row;
    row.label = defaultRenderer;
    row.value = isImported(defaultRenderer) ? "restart required" : "not installed";
    row.valueColor = kWarningColor;
    row.radio = true;
    row.selected = true;
    _rows.push_back(std::move(row));
  }

  for (const std::string& folder : importedFolders) {
    const std::vector<std::string>& types = importedTypes[folder];
    const bool loaded = std::any_of(types.begin(), types.end(), isInstalled);
    Row row;
    row.label = loaded ? "Imported plugin" :
                         (types.empty() ? "Imported plugin (missing)" : "Imported plugin (restart)");
    row.value = folder;
    row.valueColor = loaded ? kDimTextColor : kWarningColor;
    row.buttons = {{"Remove", [this, folder] { _RemoveImportedRenderer(folder); }}};
    _rows.push_back(std::move(row));
  }

  Row import;
  import.label = "Add renderer";
  import.value = "Hydra plugin folder with a plugInfo.json";
  import.valueColor = kDimTextColor;
  import.buttons = {{"Import...", [this] { _ImportRenderer(); }}};
  _rows.push_back(std::move(import));

  // Renderers publish their settings when a viewport activates them, so only those used this session are listed.
  const std::vector<pxr::TfToken> renderers = app::renderer_settings::PublishedRenderers();
  if (renderers.empty()) {
    _rows.push_back({.kind = Row::Kind::Item,
                     .label = "Render settings",
                     .value = "Listed once a viewport uses a renderer",
                     .valueColor = kDimTextColor});
  }
  for (const pxr::TfToken& renderer : renderers) {
    _BuildRendererSettings(renderer);
  }
  _AddStatus(SectionId::Viewport);
}

void PreferencesDialog::_BuildRendererSettings(const pxr::TfToken& renderer)
{
  namespace rs = app::renderer_settings;
  const rs::SettingList settings = rs::Descriptors(renderer);
  const std::map<std::string, std::string> overrides = rs::LoadOverrides(renderer);
  const auto isOverridden = [&overrides](const rs::Setting& setting) {
    return overrides.find(setting.key.GetString()) != overrides.end();
  };

  Row header;
  header.label = RendererName(renderer) + " render settings";
  header.value = settings.empty() ? "This renderer publishes no settings" : "Applied to every viewport using it";
  header.valueColor = kDimTextColor;
  if (std::any_of(settings.begin(), settings.end(), isOverridden)) {
    header.buttons = {{"Reset all", [this, renderer] { _ResetRendererSettings(renderer); }}};
  }
  _rows.push_back(std::move(header));

  for (const rs::Setting& setting : settings) {
    const bool overridden = isOverridden(setting);
    const pxr::VtValue value = rs::CurrentValue(renderer, setting);
    Row row;
    row.label = setting.name.empty() ? setting.key.GetString() : setting.name;
    row.wideLabel = true;
    row.valueColor = overridden ? kAccent : kDimTextColor;
    if (setting.type == rs::Setting::TYPE_FLAG) {
      row.checkbox = true;
      row.selected = value.IsHolding<bool>() && value.UncheckedGet<bool>();
      row.onSelect = [this, renderer, setting] { _ToggleRendererSetting(renderer, setting); };
    }
    else if (const std::vector<std::string>& choices = rs::Choices(setting); !choices.empty()) {
      row.value = rs::FormatValue(value);
      row.choices = choices;
      row.choicesOpen = _openChoices.active && _openChoices.renderer == renderer && _openChoices.key == setting.key;
      row.onSelect = [this, renderer, key = setting.key] { _OpenChoiceList(renderer, key); };
      row.onChoose = [this, renderer, setting](std::size_t index) {
        _ChooseRendererSetting(renderer, setting, rs::Choices(setting)[index]);
      };
    }
    else {
      row.editing = _edit.active && _edit.renderer == renderer && _edit.setting.key == setting.key;
      if (row.editing) {
        row.value = _edit.text;
        row.valueColor = kTextColor;
      }
      else {
        row.value = rs::FormatValue(value);
        if (row.value.empty()) {
          row.value = "(none)";
        }
      }
      row.onSelect = [this, renderer, setting] { _BeginEdit(renderer, setting); };
    }
    if (overridden) {
      row.buttons = {{"Reset", [this, renderer, key = setting.key] { _ResetRendererSetting(renderer, key); }}};
    }
    _rows.push_back(std::move(row));
  }
}

void PreferencesDialog::_BuildScripting()
{
  _rows.push_back({.kind = Row::Kind::Section, .label = "Scripting"});

  Row venv;
  venv.label = "Python venv";
  venv.value = PathToUtf8(scripting::ConfiguredVenvDirectory()) +
               (scripting::IsDefaultVenvConfigured() ? "  (default)" : "");
  venv.valueColor = kDimTextColor;
  venv.buttons = {{"Choose...", [this] { _ChooseVenv(); }}, {"Reset", [this] { _ResetVenv(); }}};
  _rows.push_back(std::move(venv));

  if (scripting::IsVenvChangePending() && _statuses[static_cast<std::size_t>(SectionId::Scripting)].text.empty()) {
    _SetStatus(SectionId::Scripting, "Python env changed: restart the editor to use it");
  }
  _AddStatus(SectionId::Scripting);
}

// ---------------------------------------------------------------------------------------------------------------
// Actions

void PreferencesDialog::_OpenSettingsFile()
{
  const std::filesystem::path& path = app::Settings::Get().GetFilePath();
  std::error_code error;
  if (!std::filesystem::exists(path, error)) {
    // Nothing was saved yet; give the editor an empty object to start from.
    std::filesystem::create_directories(path.parent_path(), error);
    std::ofstream(path, std::ios::binary) << "{}\n";
  }
  if (OpenWithSystem(PathToUtf8(path))) {
    _SetStatus(SectionId::General, "Opened externally. Press Reload after saving your changes.");
  }
  else {
    _SetStatus(SectionId::General, "Cannot open " + PathToUtf8(path), true);
  }
  _Rebuild();
}

void PreferencesDialog::_ReloadSettings()
{
  app::Settings::Get().Reload();
  _SetStatus(SectionId::General, "Settings reloaded. Some changes apply after a restart.");
  _Rebuild();
}

void PreferencesDialog::_ImportRenderer()
{
  SelectDirectoryDialog(_fileDialogs, "Import Hydra renderer plugin", {}, [this](const std::string& folder) {
    _ImportRendererFolder(folder);
  });
}

void PreferencesDialog::_ImportRendererFolder(const std::string& chosen)
{

  std::string error;
  const std::vector<std::string> types = app::PluginPathResolver::FindRendererPluginTypes(PathFromUtf8(chosen), error);
  if (types.empty()) {
    _SetStatus(SectionId::Viewport, "Not imported: " + error, true);
    _Rebuild();
    return;
  }

  app::Settings& settings = app::Settings::Get();
  std::vector<std::string> folders = settings.GetStringList(app::kRendererPluginPathsSettingKey);
  if (std::find(folders.begin(), folders.end(), chosen) == folders.end()) {
    folders.push_back(chosen);
    settings.SetStringList(app::kRendererPluginPathsSettingKey, std::move(folders));
  }

  std::string names;
  for (const std::string& type : types) {
    names += (names.empty() ? "" : ", ") + type;
  }
  _SetStatus(SectionId::Viewport, "Imported " + names + ". Restart the editor to load it.");
  _Rebuild();
}

void PreferencesDialog::_RemoveImportedRenderer(const std::string& path)
{
  app::Settings& settings = app::Settings::Get();
  std::vector<std::string> folders = settings.GetStringList(app::kRendererPluginPathsSettingKey);
  folders.erase(std::remove(folders.begin(), folders.end(), path), folders.end());
  settings.SetStringList(app::kRendererPluginPathsSettingKey, std::move(folders));
  _SetStatus(SectionId::Viewport, "Removed " + path + ". Restart the editor to unload it.");
  _Rebuild();
}

void PreferencesDialog::_SetDefaultRenderer(const std::string& id)
{
  app::Settings::Get().SetString(app::kDefaultRendererSettingKey, id);
  _SetStatus(SectionId::Viewport, "Default renderer saved; it is used from the next start.");
  _Rebuild();
}

void PreferencesDialog::_ToggleRendererSetting(const pxr::TfToken& renderer,
                                               const app::renderer_settings::Setting& setting)
{
  const pxr::VtValue value = app::renderer_settings::CurrentValue(renderer, setting);
  const bool enabled = value.IsHolding<bool>() && value.UncheckedGet<bool>();
  app::renderer_settings::SetOverride(renderer, setting, enabled ? "false" : "true", nullptr);
  _Rebuild();
}

void PreferencesDialog::_OpenChoiceList(const pxr::TfToken& renderer, const pxr::TfToken& key)
{
  _openChoices = {true, renderer, key};
  _Rebuild();
}

void PreferencesDialog::_CloseChoiceList()
{
  _openChoices = {};
  _Rebuild();
}

void PreferencesDialog::_ChooseRendererSetting(const pxr::TfToken& renderer,
                                               const app::renderer_settings::Setting& setting,
                                               const std::string& choice)
{
  app::renderer_settings::SetOverride(renderer, setting, choice, nullptr);
  _CloseChoiceList();
}

void PreferencesDialog::_BeginEdit(const pxr::TfToken& renderer, const app::renderer_settings::Setting& setting)
{
  if (_edit.active && _edit.renderer == renderer && _edit.setting.key == setting.key) {
    return;
  }
  _edit.active = true;
  _edit.renderer = renderer;
  _edit.setting = setting;
  _edit.text = app::renderer_settings::FormatValue(app::renderer_settings::CurrentValue(renderer, setting));
  _Rebuild();
}

bool PreferencesDialog::_CommitEdit()
{
  if (!_edit.active) {
    return true;
  }
  std::string error;
  if (!app::renderer_settings::SetOverride(_edit.renderer, _edit.setting, _edit.text, &error)) {
    const std::string& name = _edit.setting.name.empty() ? _edit.setting.key.GetString() : _edit.setting.name;
    _SetStatus(SectionId::Viewport, "Not saved: " + name + " " + error, true);
    _Rebuild();
    return false;
  }
  _edit = {};
  _Rebuild();
  return true;
}

void PreferencesDialog::_CancelEdit()
{
  _edit = {};
  _Rebuild();
}

void PreferencesDialog::_ResetRendererSetting(const pxr::TfToken& renderer, const pxr::TfToken& key)
{
  app::renderer_settings::ClearOverride(renderer, key);
  _Rebuild();
}

void PreferencesDialog::_ResetRendererSettings(const pxr::TfToken& renderer)
{
  app::renderer_settings::ClearOverrides(renderer);
  _SetStatus(SectionId::Viewport, RendererName(renderer) + " render settings reset to their defaults.");
  _Rebuild();
}

void PreferencesDialog::_ChooseVenv()
{
  SelectDirectoryDialog(_fileDialogs,
                        "Choose a Python " + scripting::EmbeddedPythonVersion() + " venv",
                        PathToUtf8(scripting::ConfiguredVenvDirectory()),
                        [this](const std::string& folder) { _ApplyVenv(folder); });
}

void PreferencesDialog::_ApplyVenv(const std::string& chosen)
{
  std::string error;
  if (scripting::ChooseVenv(chosen, error)) {
    _SetStatus(SectionId::Scripting, "Python env set. Restart the editor to use it.");
  }
  else {
    _SetStatus(SectionId::Scripting, "Python env not changed: " + error, true);
  }
  _Rebuild();
}

void PreferencesDialog::_ResetVenv()
{
  scripting::ResetVenv();
  _SetStatus(SectionId::Scripting, "Python env reset to the default venv. Restart the editor to use it.");
  _Rebuild();
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing and input

void PreferencesDialog::_DrawBody(Panel& panel) const
{
  const Bounds body = _BodyBounds();
  const float labelX = body.x + kTextPadding;
  HitButton hoveredButton{};
  const std::optional<ChoiceList> choiceList = _OpenChoiceListBounds();
  // An open dropdown list takes the hover.
  const bool buttonHovered = !choiceList && _ButtonAt(_CursorX(), _CursorY(), hoveredButton);
  const int hoveredRow = choiceList ? -1 : _SelectableRowAt(_CursorX(), _CursorY());

  std::size_t stripe = 0;
  _ForEachVisibleRow([&](std::size_t index, float rowY) {
    const Row& row = _rows[index];
    const float rowHeight = _RowHeight(row);
    const float textY = CenteredTextY(rowY, rowHeight, kTextSize);
    // The panel draws all text above all rectangles, so rows leave out the text an open dropdown list would cover.
    const bool covered = choiceList && rowY < choiceList->bounds.y + choiceList->bounds.height &&
                         rowY + rowHeight > choiceList->bounds.y;
    const float contentRight = covered ? choiceList->bounds.x - kButtonGap : body.x + body.width - kTextPadding;

    if (row.kind == Row::Kind::Section) {
      panel.Draw(body.x, rowY, body.width, rowHeight, kSectionBackground);
      panel.DrawText(row.label, labelX, textY, kTextSize, kTextColor);
      stripe = 0;
      return false;
    }
    if (row.kind == Row::Kind::Status) {
      panel.DrawText(FitTextFromStart(panel, row.value, contentRight - labelX - kRowIndent),
                     labelX + kRowIndent,
                     textY,
                     kTextSize,
                     row.valueColor);
      return false;
    }

    if (static_cast<int>(index) == hoveredRow) {
      panel.Draw(body.x, rowY, body.width, rowHeight, kHover);
    }
    else if (stripe % 2 == 1) {
      panel.Draw(body.x, rowY, body.width, rowHeight, kStripeBackground);
    }
    ++stripe;

    const float valueX = _ValueX(row);
    float textX = labelX + kRowIndent;
    // Radio rows and check box rows share the marker: a frame, filled while selected.
    if (row.radio || row.checkbox) {
      const Bounds box{textX, rowY + (rowHeight - kRadioSize) * 0.5f, kRadioSize, kRadioSize};
      panel.DrawBorder(box, 1.0f, row.selected ? kAccent : kDimTextColor);
      if (row.selected) {
        panel.Draw(box.x + kRadioInset,
                   box.y + kRadioInset,
                   box.width - 2.0f * kRadioInset,
                   box.height - 2.0f * kRadioInset,
                   kAccent);
      }
      textX += kRadioSize + 8.0f;
    }

    // Buttons on the right; the value fills the space between the value column and the first button.
    float valueRight = covered ? contentRight : contentRight - kScrollbarWidth;
    for (std::size_t buttonIndex = 0; !covered && buttonIndex < row.buttons.size(); ++buttonIndex) {
      const Bounds button = _ButtonBounds(index, buttonIndex, rowY);
      const bool hovered = buttonHovered && hoveredButton.row == index && hoveredButton.button == buttonIndex;
      panel.Draw(button, hovered ? kHover : kButtonBackground);
      panel.DrawBorder(button, 1.0f, kBorderColor);
      const std::string& text = row.buttons[buttonIndex].text;
      const float width = panel.MeasureTextWidth(text, kTextSize);
      panel.DrawText(text,
                     button.x + (button.width - width) * 0.5f,
                     CenteredTextY(button.y, button.height, kTextSize),
                     kTextSize,
                     kTextColor);
      valueRight = std::min(valueRight, button.x - kButtonGap);
    }

    // A label without a value may run up to the buttons.
    const float labelRight = row.value.empty() && !row.editing ? valueRight :
                                                                 std::min(valueRight, valueX - kTextPadding);
    panel.DrawText(FitTextFromStart(panel, row.label, labelRight - textX), textX, textY, kTextSize, kTextColor);
    if (!row.choices.empty() && !covered) {
      const Bounds field = _ChoiceFieldBounds(index, rowY);
      panel.Draw(field, kButtonBackground);
      panel.DrawBorder(field, 1.0f, row.choicesOpen ? kAccent : kBorderColor);
      const float arrowX = field.x + field.width - kChoiceArrowWidth - 6.0f;
      panel.DrawText(FitTextFromStart(panel, row.value, arrowX - valueX), valueX, textY, kTextSize, row.valueColor);
      // A downward arrow of three stacked bars.
      for (int bar = 0; bar < 3; ++bar) {
        const float inset = 2.0f * static_cast<float>(bar);
        panel.Draw(arrowX + inset,
                   field.y + field.height * 0.5f - 3.0f + inset,
                   kChoiceArrowWidth - 2.0f * inset,
                   2.0f,
                   kDimTextColor);
      }
    }
    else if (row.editing) {
      // Inline text field: the framed value with a caret after it; long text shows its end.
      const Bounds field{valueX - 4.0f, rowY + 3.0f, valueRight - valueX + 4.0f, rowHeight - 6.0f};
      panel.DrawBorder(field, 1.0f, kAccent);
      const std::string shown = FitTextFromStart(panel, row.value, field.width - 12.0f);
      panel.DrawText(shown, valueX, textY, kTextSize, row.valueColor);
      const float caretX = valueX + panel.MeasureTextWidth(shown, kTextSize) + 1.0f;
      panel.Draw(caretX, field.y + 3.0f, kCaretWidth, field.height - 6.0f, kTextColor);
    }
    else if (!row.value.empty()) {
      panel.DrawText(FitTextFromStart(panel, row.value, valueRight - valueX), valueX, textY, kTextSize, row.valueColor);
    }
    return false;
  });
  if (choiceList) {
    _DrawChoiceList(panel, *choiceList);
  }
}

void PreferencesDialog::_DrawChoiceList(Panel& panel, const ChoiceList& list) const
{
  const Row& row = _rows[list.row];
  const Bounds& bounds = list.bounds;
  panel.Draw(bounds, kBackground);
  for (std::size_t index = 0; index < row.choices.size(); ++index) {
    const Bounds option{bounds.x, bounds.y + kChoiceHeight * static_cast<float>(index), bounds.width, kChoiceHeight};
    if (option.Contains(_CursorX(), _CursorY())) {
      panel.Draw(option, kHover);
    }
    panel.DrawText(row.choices[index],
                   _ValueX(row),
                   CenteredTextY(option.y, option.height, kTextSize),
                   kTextSize,
                   row.choices[index] == row.value ? kAccent : kTextColor);
  }
  panel.DrawBorder(bounds, 1.0f, kAccent);
}

void PreferencesDialog::_OnClick(float cursorX, float cursorY)
{
  if (const std::optional<ChoiceList> list = _OpenChoiceListBounds()) {
    // A click beside the open list only closes it.
    if (!list->bounds.Contains(cursorX, cursorY)) {
      _CloseChoiceList();
      return;
    }
    const Row& row = _rows[list->row];
    const std::size_t index = std::min(static_cast<std::size_t>((cursorY - list->bounds.y) / kChoiceHeight),
                                       row.choices.size() - 1);
    // Copied, as running it rebuilds the rows.
    const std::function<void(std::size_t)> onChoose = row.onChoose;
    onChoose(index);
    return;
  }
  // Copy the callback first: running it rebuilds the rows.
  std::function<void()> callback;
  bool onEditedRow = false;
  if (HitButton hit{}; _ButtonAt(cursorX, cursorY, hit)) {
    callback = _rows[hit.row].buttons[hit.button].action;
  }
  else if (const int row = _SelectableRowAt(cursorX, cursorY); row >= 0) {
    callback = _rows[static_cast<std::size_t>(row)].onSelect;
    onEditedRow = _rows[static_cast<std::size_t>(row)].editing;
  }
  if (onEditedRow) {
    return;
  }
  // A click anywhere else finishes the edit; a value that does not parse is dropped (the status says why).
  if (_edit.active && !_CommitEdit()) {
    _CancelEdit();
  }
  if (callback) {
    callback();
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Layout

float PreferencesDialog::_RowHeight(const Row& row)
{
  switch (row.kind) {
    case Row::Kind::Section:
      return kSectionHeight;
    case Row::Kind::Status:
      return kRowHeight;
    case Row::Kind::Item:
      break;
  }
  return kItemHeight;
}

float PreferencesDialog::_ContentHeight() const
{
  float height = 0.0f;
  for (const Row& row : _rows) {
    height += _RowHeight(row);
  }
  return height;
}

void PreferencesDialog::_ForEachVisibleRow(const std::function<bool(std::size_t, float)>& visit) const
{
  // Rows are only used when they lie fully inside the body, as there is no clipping.
  float rowY = _ContentTop();
  for (std::size_t index = 0; index < _rows.size(); ++index) {
    const float rowHeight = _RowHeight(_rows[index]);
    if (_IsInBody(rowY, rowHeight) && visit(index, rowY)) {
      return;
    }
    rowY += rowHeight;
  }
}

Bounds PreferencesDialog::_ButtonBounds(std::size_t rowIndex, std::size_t buttonIndex, float rowY) const
{
  // Buttons are right-aligned, the first one leftmost.
  const std::vector<RowButton>& buttons = _rows[rowIndex].buttons;
  const Bounds body = _BodyBounds();
  float right = body.x + body.width - kTextPadding - kScrollbarWidth;
  for (std::size_t index = buttons.size(); index-- > buttonIndex;) {
    const float width = ButtonWidth(buttons[index].text);
    if (index == buttonIndex) {
      return {right - width, rowY + (kItemHeight - kButtonHeight) * 0.5f, width, kButtonHeight};
    }
    right -= width + kButtonGap;
  }
  return {};
}

Bounds PreferencesDialog::_ChoiceFieldBounds(std::size_t rowIndex, float rowY) const
{
  const Row& row = _rows[rowIndex];
  const Bounds body = _BodyBounds();
  const float right = row.buttons.empty() ? body.x + body.width - kTextPadding - kScrollbarWidth :
                                            _ButtonBounds(rowIndex, 0, rowY).x - kButtonGap;
  const float left = _ValueX(row) - 6.0f;
  return {left, rowY + (kItemHeight - kButtonHeight) * 0.5f, right - left, kButtonHeight};
}

std::optional<PreferencesDialog::ChoiceList> PreferencesDialog::_OpenChoiceListBounds() const
{
  std::optional<ChoiceList> list;
  _ForEachVisibleRow([&](std::size_t index, float rowY) {
    const Row& row = _rows[index];
    if (!row.choicesOpen) {
      return false;
    }
    const Bounds dialog = _DialogBounds();
    const float height = kChoiceHeight * static_cast<float>(row.choices.size());
    const float below = rowY + _RowHeight(row);
    const float y = below + height <= dialog.y + dialog.height ? below : rowY - height;
    // As wide as the value column, so it covers the values and buttons of the rows behind it completely.
    const float left = _ValueX(row) - 6.0f;
    const float right = dialog.x + dialog.width - kTextPadding - kScrollbarWidth;
    list = ChoiceList{index, {left, y, right - left, height}};
    return true;
  });
  return list;
}

bool PreferencesDialog::_ButtonAt(float cursorX, float cursorY, HitButton& hit) const
{
  bool found = false;
  _ForEachVisibleRow([&](std::size_t index, float rowY) {
    for (std::size_t buttonIndex = 0; buttonIndex < _rows[index].buttons.size(); ++buttonIndex) {
      if (_ButtonBounds(index, buttonIndex, rowY).Contains(cursorX, cursorY)) {
        hit = {index, buttonIndex};
        found = true;
        return true;
      }
    }
    return false;
  });
  return found;
}

int PreferencesDialog::_SelectableRowAt(float cursorX, float cursorY) const
{
  if (!_BodyBounds().Contains(cursorX, cursorY)) {
    return -1;
  }
  int found = -1;
  _ForEachVisibleRow([&](std::size_t index, float rowY) {
    if (cursorY >= rowY && cursorY < rowY + _RowHeight(_rows[index])) {
      if (_rows[index].onSelect) {
        found = static_cast<int>(index);
      }
      return true;
    }
    return false;
  });
  return found;
}

float PreferencesDialog::_ValueX() const
{
  const Bounds body = _BodyBounds();
  return body.x + body.width * kValueColumn;
}

float PreferencesDialog::_ValueX(const Row& row) const
{
  if (!row.wideLabel) {
    return _ValueX();
  }
  const Bounds body = _BodyBounds();
  return body.x + body.width * kWideLabelValueColumn;
}

}  // namespace wolfi::ui
