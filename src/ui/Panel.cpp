#include "ui/Panel.h"

#include "render/VulkanDevice.h"
#include "ui/panels/LogPanel.h"
#include "ui/panels/MaterialGraphPanel.h"
#include "ui/panels/PlaybackPanel.h"
#include "ui/panels/PropertiesPanel.h"
#include "ui/panels/ScriptingPanel.h"
#include "ui/panels/StageGraphPanel.h"
#include "ui/panels/Viewport.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace wolfi::ui {

namespace {

VkRect2D MakeRect(int x, int y, int width, int height)
{
  return VkRect2D{
      {static_cast<int32_t>(x), static_cast<int32_t>(y)},
      {static_cast<uint32_t>(std::max(width, 0)), static_cast<uint32_t>(std::max(height, 0))},
  };
}

}  // namespace

Panel::Panel()
{
  _header.label = "Panel";
  _ConfigureHeaderDropdown();
}

Panel::Panel(int x, int y, int width, int height) : _bounds(MakeRect(x, y, width, height))
{
  _header.label = "Panel";
  _ConfigureHeaderDropdown();
}

Panel::Panel(const VkRect2D& bounds) : _bounds(bounds)
{
  _header.label = "Panel";
  _ConfigureHeaderDropdown();
}

Panel::~Panel() = default;

void Panel::SetBounds(int x, int y, int width, int height)
{
  _bounds = MakeRect(x, y, width, height);
}

void Panel::SetBounds(const VkRect2D& bounds)
{
  _bounds = bounds;
}

int Panel::GetX() const
{
  return static_cast<int>(_bounds.offset.x);
}

int Panel::GetY() const
{
  return static_cast<int>(_bounds.offset.y);
}

int Panel::GetWidth() const
{
  return static_cast<int>(_bounds.extent.width);
}

int Panel::GetHeight() const
{
  return static_cast<int>(_bounds.extent.height);
}

const VkRect2D& Panel::GetBounds() const
{
  return _bounds;
}

float Panel::GetContentScale() const
{
  return _device != nullptr ? _device->GetContentScale() : 1.0f;
}

float Panel::GetContentWidth() const
{
  return static_cast<float>(_bounds.extent.width) / std::max(GetContentScale(), 1.0f);
}

float Panel::GetContentHeight() const
{
  return static_cast<float>(_bounds.extent.height) / std::max(GetContentScale(), 1.0f);
}

VkCommandBuffer Panel::GetCommandBuffer() const
{
  return _commandBuffer;
}

const std::vector<render::RectCommand>& Panel::GetRectCommands() const
{
  return _rectCommands;
}

const std::vector<render::TextCommand>& Panel::GetTextCommands() const
{
  return _textCommands;
}

const std::vector<render::ImageCommand>& Panel::GetImageCommands() const
{
  return _imageCommands;
}

PanelType Panel::GetPanelType() const
{
  return PanelType::Base;
}

bool Panel::TakeStageEdited()
{
  return std::exchange(_stageEdited, false);
}

void Panel::NotifyStageEdited()
{
  _stageEdited = true;
}

std::unique_ptr<Panel> Panel::TakeRequestedPanelReplacement()
{
  if (!_requestedPanelType.has_value()) {
    return nullptr;
  }

  const PanelType requestedType = *_requestedPanelType;
  _requestedPanelType.reset();

  if (requestedType == GetPanelType()) {
    return nullptr;
  }

  std::unique_ptr<Panel> panel = _CreatePanel(requestedType);
  if (panel == nullptr) {
    return nullptr;
  }

  panel->SetStage(_stage);
  panel->SetPlaybackState(_playbackState);
  panel->SetClipboard(_clipboard);
  return panel;
}

void Panel::EnsureRenderResources(render::VulkanDevice& device)
{
  const bool needsCommandBuffer = _commandBuffer == VK_NULL_HANDLE;
  _device = &device;
  if (needsCommandBuffer) {
    _commandBuffer = device.AllocateSecondaryCommandBuffer();
    OnRenderResourcesReady(device);
  }
}

void Panel::ReleaseRenderResources(render::VulkanDevice& device)
{
  if (_commandBuffer != VK_NULL_HANDLE) {
    device.FreeSecondaryCommandBuffer(_commandBuffer);
    _commandBuffer = VK_NULL_HANDLE;
  }
  _device = nullptr;
}

void Panel::ResetCommands()
{
  _rectCommands.clear();
  _textCommands.clear();
  _imageCommands.clear();
}

void Panel::Draw(float x, float y, float width, float height, const render::Color& color)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  Draw(render::RectCommand{x * scale, y * scale, width * scale, height * scale, color});
}

void Panel::Draw(const render::RectCommand& command)
{
  _rectCommands.push_back(command);
}

void Panel::DrawText(std::string_view text, float x, float y, float pixelSize, const render::Color& color)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  _textCommands.push_back(render::TextCommand{std::string(text), x * scale, y * scale, pixelSize * scale, color});
}

void Panel::DrawText(std::string_view text,
                     float x,
                     float y,
                     float pixelSize,
                     const render::Color& color,
                     render::Font font)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  _textCommands.push_back(
      render::TextCommand{std::string(text), x * scale, y * scale, pixelSize * scale, color, font});
}

float Panel::MeasureText(std::string_view text, float pixelSize, render::Font font) const
{
  if (_device == nullptr) {
    // Rough estimate before the device is attached; real measurements follow on the first frame.
    return static_cast<float>(text.size()) * pixelSize * 0.55f;
  }
  return _device->MeasureText(text, pixelSize, font);
}

void Panel::DrawImage(const std::filesystem::path& path,
                      float x,
                      float y,
                      float width,
                      float height,
                      const render::Color& tint)
{
  if (_device == nullptr || width <= 0.0f || height <= 0.0f) {
    return;
  }

  const float scale = std::max(GetContentScale(), 1.0f);
  const float scaledWidth = width * scale;
  const float scaledHeight = height * scale;
  // Rasterize vector images at the on-screen pixel size so they stay sharp at any content scale.
  const render::ImageHandle image = _device->AcquireImage(path,
                                                          static_cast<uint32_t>(std::ceil(scaledWidth)),
                                                          static_cast<uint32_t>(std::ceil(scaledHeight)));
  if (image == render::kInvalidImage) {
    return;
  }

  _imageCommands.push_back(render::ImageCommand{image, x * scale, y * scale, scaledWidth, scaledHeight, tint});
}

VkViewport Panel::GetViewport() const
{
  VkViewport viewport{};
  viewport.x = static_cast<float>(_bounds.offset.x);
  viewport.y = static_cast<float>(_bounds.offset.y);
  viewport.width = static_cast<float>(_bounds.extent.width);
  viewport.height = static_cast<float>(_bounds.extent.height);
  viewport.maxDepth = 1.0f;
  return viewport;
}

VkRect2D Panel::GetScissor() const
{
  return _bounds;
}

void Panel::SetStage(pxr::UsdStageRefPtr stage)
{
  _stage = stage;
  InvalidateSearchResults();
}

void Panel::SetPlaybackState(std::shared_ptr<scene::PlaybackState> playbackState)
{
  _playbackState = std::move(playbackState);
}

void Panel::SetClipboard(std::shared_ptr<functions::Clipboard> clipboard)
{
  _clipboard = std::move(clipboard);
}

pxr::UsdStageRefPtr Panel::GetStage() const
{
  return _stage;
}

void Panel::OnStageContentsChanged()
{
  InvalidateSearchResults();
}

void Panel::OnRenderResourcesReady(render::VulkanDevice&) {}

void Panel::RenderContent(render::VulkanDevice&) {}

void Panel::RecordRenderCommands(render::VulkanDevice& device)
{
  device.RecordPanelCommands(
      _commandBuffer, _rectCommands, _textCommands, _imageCommands, GetViewport(), GetScissor());
}

void Panel::Draw()
{
  const float width = GetContentWidth();
  const float height = GetContentHeight();
  const float border = 2.0f;

  Draw(0.0f, 0.0f, width, height, render::Color{0.11f, 0.12f, 0.15f, 1.0f});
  Draw(0.0f, 0.0f, width, border, render::Color{0.28f, 0.33f, 0.42f, 1.0f});
  Draw(0.0f, 0.0f, border, height, render::Color{0.28f, 0.33f, 0.42f, 1.0f});

  if (_search.NeedsRefresh()) {
    RefreshSearchResults();
  }

  DrawHeader();
}

void Panel::DrawHeader()
{
  const float width = GetContentWidth();
  const float border = 2.0f;

  Draw(0.0f, 0.0f, width, _header.size, render::Color{0.15f, 0.18f, 0.23f, 1.0f});
  Draw(0.0f, 0.0f, width, border, render::Color{0.28f, 0.33f, 0.42f, 1.0f});
  Draw(0.0f, 0.0f, border, _header.size, render::Color{0.28f, 0.33f, 0.42f, 1.0f});

  if (_search.IsOpen()) {
    _searchBar.Layout(_header.size, width);
    _searchBar.Draw(*this, _search);
  }

  // Drawn last so the dropdown popup lies over the search bar.
  DrawHeaderDropdown();
}

void Panel::DrawHeaderDropdown()
{
  _LayoutHeaderDropdown();
  _headerDropdown.Draw(*this);
}

void Panel::UpdateHeaderDropdownHover(double x, double y)
{
  const float scale = std::max(GetContentScale(), 1.0f);
  _lastLocalX = (static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / scale;
  _lastLocalY = (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / scale;

  _LayoutHeaderDropdown();
  _headerDropdown.OnCursorPos(_lastLocalX, _lastLocalY);
}

bool Panel::HandleHeaderMouseButton(int button, int action, int /*mods*/)
{
  _LayoutHeaderDropdown();

  const bool capturesClick = _HeaderDropdownHasPointer() || _headerDropdown.IsOpen();
  _headerDropdown.OnMouseButton(button, action);
  return capturesClick;
}

void Panel::OnCursorPos(double x, double y)
{
  UpdateHeaderDropdownHover(x, y);
}

bool Panel::OnMouseButton(int button, int action, int mods)
{
  return HandleHeaderMouseButton(button, action, mods);
}

void Panel::OnScroll(double) {}

void Panel::OnKey(int, int, int) {}

void Panel::OnChar(unsigned int) {}

// ---------------------------------------------------------------------------
// Input dispatch
// ---------------------------------------------------------------------------

void Panel::DispatchCursorPos(double x, double y)
{
  _lastLocalX = ToLocalX(x);
  _lastLocalY = ToLocalY(y);
  if (_search.IsOpen()) {
    _searchBar.Layout(_header.size, GetContentWidth());
    _searchBar.OnCursorPos(_lastLocalX, _lastLocalY);
  }
  OnCursorPos(x, y);
}

bool Panel::DispatchMouseButton(int button, int action, int mods)
{
  // The header dropdown popup overlaps the search bar, so it gets the first chance at the click.
  if (_search.IsOpen() && !_headerDropdown.IsOpen()) {
    const float localX = _lastLocalX;
    const float localY = _lastLocalY;
    _searchBar.Layout(_header.size, GetContentWidth());
    if (_searchBar.Contains(localX, localY)) {
      if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS && _searchBar.HitClose(localX, localY)) {
        CloseSearch();
      }
      return true;
    }
  }
  return OnMouseButton(button, action, mods);
}

void Panel::DispatchKey(int key, int action, int mods)
{
  if (_search.IsOpen()) {
    _ApplySearchKeyResult(_search.HandleKey(key, action, mods));
    return;
  }
  OnKey(key, action, mods);
}

void Panel::DispatchChar(unsigned int codepoint)
{
  if (_search.IsOpen()) {
    if (_search.AppendCodepoint(codepoint)) {
      RefreshSearchResults();
    }
    return;
  }
  OnChar(codepoint);
}

bool Panel::BuildContextMenu(float /*localX*/, float localY, std::vector<ContextMenuItem>& items)
{
  if (localY < GetContentTop()) {
    return false;
  }

  if (SupportsSearch()) {
    items.push_back(ContextMenuItem{"Search", [this]() { OpenSearch(); }});
  }
  return !items.empty();
}

// ---------------------------------------------------------------------------
// Search
// ---------------------------------------------------------------------------

void Panel::OpenSearch()
{
  if (!SupportsSearch()) {
    return;
  }
  _search.Open();
}

void Panel::CloseSearch()
{
  _search.Close();
}

bool Panel::IsSearchOpen() const
{
  return _search.IsOpen();
}

bool Panel::WantsTextInput() const
{
  return IsSearchOpen();
}

bool Panel::SupportsSearch() const
{
  return true;
}

void Panel::CollectSearchCandidates(std::vector<functions::SearchCandidate>&) {}

bool Panel::MatchesSearch(const functions::SearchCandidate& candidate, std::string_view query) const
{
  return functions::MatchesQuery(candidate.label, query);
}

void Panel::RevealSearchMatch(const std::string&) {}

void Panel::InvalidateSearchResults()
{
  _search.Invalidate();
}

void Panel::RefreshSearchResults()
{
  if (!_search.IsOpen()) {
    return;
  }

  std::vector<std::string> matches;
  if (!_search.Query().empty()) {
    std::vector<functions::SearchCandidate> candidates;
    CollectSearchCandidates(candidates);
    for (functions::SearchCandidate& candidate : candidates) {
      if (MatchesSearch(candidate, _search.Query())) {
        matches.push_back(std::move(candidate.id));
      }
    }
  }

  if (_search.SetMatches(std::move(matches))) {
    if (const std::string* active = _search.ActiveId(); active != nullptr) {
      RevealSearchMatch(*active);
    }
  }
}

bool Panel::IsSearchMatch(const std::string& id) const
{
  return _search.IsMatch(id);
}

bool Panel::IsActiveSearchMatch(const std::string& id) const
{
  return _search.IsActive(id);
}

const functions::PanelSearch& Panel::GetSearch() const
{
  return _search;
}

float Panel::GetContentTop() const
{
  return _header.size + (_search.IsOpen() ? functions::SearchBar::kHeight : 0.0f);
}

float Panel::ToLocalX(double x) const
{
  return (static_cast<float>(x) - static_cast<float>(_bounds.offset.x)) / std::max(GetContentScale(), 1.0f);
}

float Panel::ToLocalY(double y) const
{
  return (static_cast<float>(y) - static_cast<float>(_bounds.offset.y)) / std::max(GetContentScale(), 1.0f);
}

void Panel::_ApplySearchKeyResult(functions::SearchKeyResult result)
{
  switch (result) {
    case functions::SearchKeyResult::QueryChanged:
      RefreshSearchResults();
      break;
    case functions::SearchKeyResult::ActiveChanged:
      if (const std::string* active = _search.ActiveId(); active != nullptr) {
        RevealSearchMatch(*active);
      }
      break;
    case functions::SearchKeyResult::Ignored:
    case functions::SearchKeyResult::Consumed:
    case functions::SearchKeyResult::Closed:
      break;
  }
}

void Panel::OnTick(double) {}

void Panel::_ConfigureHeaderDropdown()
{
  _headerDropdown.options.clear();
  for (const PanelTypeOption& option : _AvailablePanelTypes()) {
    _headerDropdown.options.emplace_back(option.label);
  }

  _headerDropdown.onSelect = [this](int index) {
    const auto& options = _AvailablePanelTypes();
    if (index < 0 || index >= static_cast<int>(options.size())) {
      return;
    }

    const PanelType selectedType = options[static_cast<size_t>(index)].type;
    if (selectedType != GetPanelType()) {
      _requestedPanelType = selectedType;
    }
  };
}

void Panel::_LayoutHeaderDropdown()
{
  const float panelWidth = GetContentWidth();
  _headerDropdown.x = 8.0f;
  _headerDropdown.y = 3.0f;
  _headerDropdown.width = std::max(80.0f, std::min(160.0f, panelWidth - 16.0f));
  _headerDropdown.height = std::max(20.0f, _header.size - 6.0f);
  _headerDropdown.label.text = _header.label;
}

bool Panel::_HeaderDropdownHasPointer() const
{
  if (_lastLocalX < 0.0f || _lastLocalY < 0.0f) {
    return false;
  }

  const bool overButton = _lastLocalX >= _headerDropdown.x && _lastLocalX <= _headerDropdown.x + _headerDropdown.width &&
                          _lastLocalY >= _headerDropdown.y && _lastLocalY <= _headerDropdown.y + _headerDropdown.height;
  if (overButton) {
    return true;
  }

  if (!_headerDropdown.IsOpen()) {
    return false;
  }

  const float popupY = _headerDropdown.y + _headerDropdown.height;
  const float popupHeight = _headerDropdown.height * static_cast<float>(_headerDropdown.options.size());
  return _lastLocalX >= _headerDropdown.x && _lastLocalX <= _headerDropdown.x + _headerDropdown.width &&
         _lastLocalY >= popupY && _lastLocalY <= popupY + popupHeight;
}

const std::vector<Panel::PanelTypeOption>& Panel::_AvailablePanelTypes()
{
  static const std::vector<PanelTypeOption> kTypes = {
      {PanelType::Base, "Panel"},
      {PanelType::Viewport, "Viewport"},
      {PanelType::Log, "Log"},
      {PanelType::Properties, "Properties"},
      {PanelType::StageGraph, "Stage Graph"},
      {PanelType::MaterialGraph, "Material Graph"},
      {PanelType::Playback, "Playback"},
      {PanelType::Scripting, "Scripting"},
  };
  return kTypes;
}

std::unique_ptr<Panel> Panel::_CreatePanel(PanelType type)
{
  switch (type) {
    case PanelType::Base:
      return std::make_unique<Panel>();
    case PanelType::Viewport:
      return std::make_unique<Viewport>();
    case PanelType::Log:
      return std::make_unique<LogPanel>();
    case PanelType::Properties:
      return std::make_unique<PropertiesPanel>();
    case PanelType::StageGraph:
      return std::make_unique<StageGraphPanel>();
    case PanelType::MaterialGraph:
      return std::make_unique<MaterialGraphPanel>();
    case PanelType::Playback:
      return std::make_unique<PlaybackPanel>();
    case PanelType::Scripting:
      return std::make_unique<ScriptingPanel>();
  }

  return nullptr;
}

}  // namespace wolfi::ui
