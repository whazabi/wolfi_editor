#include "ui/PreferencesDialog.h"

#include "app/PluginPathResolver.h"
#include "app/Settings.h"
#include "render/hydra/HydraEngine.h"
#include "scripting/PythonEnvironment.h"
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

namespace {

using namespace dialog_style;

constexpr float kDialogWidth = 680.0f;
constexpr float kItemHeight = 28.0f;
// Fraction of the dialog width at which the value column starts.
constexpr float kValueColumn = 0.34f;
constexpr float kButtonHeight = 22.0f;
constexpr float kButtonGap = 6.0f;
constexpr float kButtonTextPadding = 10.0f;
// Buttons are laid out without a Panel at hand (for hit testing), so their width uses an approximate glyph width.
constexpr float kApproxCharWidth = 7.5f;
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

void PreferencesDialog::Open(float boundsWidth, float boundsHeight)
{
  _open = true;
  _scroll = 0.0f;
  _statuses = {};
  _Rebuild();
  SetBounds(boundsWidth, boundsHeight);
}

void PreferencesDialog::Close()
{
  _open = false;
}

bool PreferencesDialog::IsOpen() const
{
  return _open;
}

void PreferencesDialog::SetBounds(float boundsWidth, float boundsHeight)
{
  _boundsWidth = boundsWidth;
  _boundsHeight = boundsHeight;

  const float fullHeight = kTitleHeight + _ContentHeight() + kBottomPadding;
  _width = std::max(0.0f, std::min(kDialogWidth, boundsWidth - kMargin * 2.0f));
  _height = std::max(0.0f, std::min(fullHeight, boundsHeight - kMargin * 2.0f));
  _x = std::max(0.0f, (boundsWidth - _width) * 0.5f);
  _y = std::max(0.0f, (boundsHeight - _height) * 0.5f);
  _scroll = std::clamp(_scroll, 0.0f, _MaxScroll());
}

// ---------------------------------------------------------------------------------------------------------------
// Content

void PreferencesDialog::_Rebuild()
{
  _rows.clear();
  _BuildGeneral();
  _BuildViewport();
  _BuildScripting();
  if (_open) {
    SetBounds(_boundsWidth, _boundsHeight);
  }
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
  _AddStatus(SectionId::Viewport);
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
  const std::string chosen = SelectDirectoryDialog("Import Hydra renderer plugin");
  if (chosen.empty()) {
    return;
  }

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

void PreferencesDialog::_ChooseVenv()
{
  const std::string chosen = SelectDirectoryDialog("Choose a Python " + scripting::EmbeddedPythonVersion() + " venv",
                                                   PathToUtf8(scripting::ConfiguredVenvDirectory()));
  if (chosen.empty()) {
    return;
  }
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

void PreferencesDialog::Draw(Panel& panel) const
{
  if (!_open) {
    return;
  }

  panel.Draw(0.0f, 0.0f, _boundsWidth, _boundsHeight, kBackdrop);
  if (_width < kCloseSize + kTextPadding || _height < kTitleHeight) {
    return;
  }
  const Bounds dialog = _Bounds();
  panel.Draw(dialog, kBackground);

  // Title bar with close button.
  panel.Draw(_x, _y, _width, kTitleHeight, kTitleBackground);
  panel.DrawText(
      "Preferences", _x + kTextPadding, CenteredTextY(_y, kTitleHeight, kTitleTextSize), kTitleTextSize, kTextColor);
  const Bounds close = _CloseBounds();
  if (close.Contains(_cursorX, _cursorY)) {
    panel.Draw(close, kHover);
  }
  panel.DrawText("X", close.x + 8.0f, CenteredTextY(close.y, close.height, kTextSize), kTextSize, kTextColor);

  _DrawRows(panel);

  // Scrollbar, only when the content does not fit.
  if (const float maxScroll = _MaxScroll(); maxScroll > 0.0f) {
    const float bodyTop = _BodyTop();
    const float bodyHeight = _BodyHeight();
    const float contentHeight = bodyHeight + maxScroll;
    const float thumbHeight = std::max(16.0f, bodyHeight * bodyHeight / contentHeight);
    const float thumbY = bodyTop + (bodyHeight - thumbHeight) * (_scroll / maxScroll);
    panel.Draw(_x + _width - kBorder - kScrollbarWidth - 2.0f, thumbY, kScrollbarWidth, thumbHeight, kScrollbarColor);
  }
  panel.DrawBorder(dialog, kBorder, kBorderColor);
}

void PreferencesDialog::_DrawRows(Panel& panel) const
{
  const float labelX = _x + kTextPadding;
  const float valueX = _ValueX();
  const int hoveredRow = _SelectableRowAt(_cursorX, _cursorY);
  HitButton hoveredButton{};
  const bool buttonHovered = _ButtonAt(_cursorX, _cursorY, hoveredButton);

  std::size_t stripe = 0;
  _ForEachVisibleRow([&](std::size_t index, float rowY) {
    const Row& row = _rows[index];
    const float rowHeight = _RowHeight(row);
    const float textY = CenteredTextY(rowY, rowHeight, kTextSize);

    if (row.kind == Row::Kind::Section) {
      panel.Draw(_x, rowY, _width, rowHeight, kSectionBackground);
      panel.DrawText(row.label, labelX, textY, kTextSize, kTextColor);
      stripe = 0;
      return false;
    }
    if (row.kind == Row::Kind::Status) {
      panel.DrawText(FitTextFromStart(panel, row.value, _width - 2.0f * kTextPadding - kRowIndent),
                     labelX + kRowIndent,
                     textY,
                     kTextSize,
                     row.valueColor);
      return false;
    }

    if (static_cast<int>(index) == hoveredRow) {
      panel.Draw(_x, rowY, _width, rowHeight, kHover);
    }
    else if (stripe % 2 == 1) {
      panel.Draw(_x, rowY, _width, rowHeight, kStripeBackground);
    }
    ++stripe;

    float textX = labelX + kRowIndent;
    if (row.radio) {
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
    panel.DrawText(
        FitTextFromStart(panel, row.label, valueX - textX - kTextPadding), textX, textY, kTextSize, kTextColor);

    // Buttons on the right; the value fills the space between the value column and the first button.
    float valueRight = _x + _width - kTextPadding - kScrollbarWidth;
    for (std::size_t buttonIndex = 0; buttonIndex < row.buttons.size(); ++buttonIndex) {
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
    if (!row.value.empty()) {
      panel.DrawText(FitTextFromStart(panel, row.value, valueRight - valueX), valueX, textY, kTextSize, row.valueColor);
    }
    return false;
  });
}

void PreferencesDialog::OnCursorPos(float cursorX, float cursorY)
{
  _cursorX = cursorX;
  _cursorY = cursorY;
}

bool PreferencesDialog::OnMouseButton(int button, int action)
{
  if (!_open) {
    return false;
  }
  if (action != GLFW_PRESS || button != GLFW_MOUSE_BUTTON_LEFT) {
    return true;
  }
  if (_CloseBounds().Contains(_cursorX, _cursorY) || !_Bounds().Contains(_cursorX, _cursorY)) {
    Close();
    return true;
  }

  // Copy the callback first: running it rebuilds the rows.
  std::function<void()> callback;
  if (HitButton hit{}; _ButtonAt(_cursorX, _cursorY, hit)) {
    callback = _rows[hit.row].buttons[hit.button].action;
  }
  else if (const int row = _SelectableRowAt(_cursorX, _cursorY); row >= 0) {
    callback = _rows[static_cast<std::size_t>(row)].onSelect;
  }
  if (callback) {
    callback();
  }
  return true;
}

void PreferencesDialog::OnScroll(double yoffset)
{
  if (!_open) {
    return;
  }
  _scroll = std::clamp(_scroll - static_cast<float>(yoffset) * kScrollStep, 0.0f, _MaxScroll());
}

// ---------------------------------------------------------------------------------------------------------------
// Layout

float PreferencesDialog::_RowHeight(const Row& row) const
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
  const float bodyTop = _BodyTop();
  const float bodyBottom = bodyTop + _BodyHeight();
  float rowY = bodyTop - _scroll;
  for (std::size_t index = 0; index < _rows.size(); ++index) {
    const float rowHeight = _RowHeight(_rows[index]);
    if (rowY >= bodyTop && rowY + rowHeight <= bodyBottom && visit(index, rowY)) {
      return;
    }
    rowY += rowHeight;
  }
}

Bounds PreferencesDialog::_ButtonBounds(std::size_t rowIndex, std::size_t buttonIndex, float rowY) const
{
  // Buttons are right-aligned, the first one leftmost.
  const std::vector<RowButton>& buttons = _rows[rowIndex].buttons;
  float right = _x + _width - kTextPadding - kScrollbarWidth;
  for (std::size_t index = buttons.size(); index-- > buttonIndex;) {
    const float width = ButtonWidth(buttons[index].text);
    if (index == buttonIndex) {
      return {right - width, rowY + (kItemHeight - kButtonHeight) * 0.5f, width, kButtonHeight};
    }
    right -= width + kButtonGap;
  }
  return {};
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
  if (!_Bounds().Contains(cursorX, cursorY)) {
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

float PreferencesDialog::_BodyTop() const
{
  return _y + kTitleHeight;
}

float PreferencesDialog::_BodyHeight() const
{
  return std::max(0.0f, _height - kTitleHeight - kBottomPadding);
}

float PreferencesDialog::_MaxScroll() const
{
  return std::max(0.0f, _ContentHeight() - _BodyHeight());
}

float PreferencesDialog::_ValueX() const
{
  return _x + _width * kValueColumn;
}

Bounds PreferencesDialog::_Bounds() const
{
  return {_x, _y, _width, _height};
}

Bounds PreferencesDialog::_CloseBounds() const
{
  const float inset = (kTitleHeight - kCloseSize) * 0.5f;
  return {_x + _width - kCloseSize - inset, _y + inset, kCloseSize, kCloseSize};
}

}  // namespace wolfi::ui
