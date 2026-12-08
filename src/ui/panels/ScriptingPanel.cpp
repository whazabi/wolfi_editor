#include "ui/panels/ScriptingPanel.h"

#include "text/Utf8.h"

#include "app/Settings.h"
#include "logging/Logger.h"
#include "scripting/PythonEnvironment.h"
#include "scripting/PythonHost.h"
#include "ui/FileDialog.h"
#include "ui/Icons.h"
#include "ui/functions/CodeEditor.h"
#include "ui/functions/Keys.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <system_error>

namespace wolfi::ui {
namespace {

using functions::CodeEditor;
using functions::IsLayoutKey;

constexpr float kPad = 6.0f;
constexpr float kToolbarHeight = 26.0f;
constexpr float kTabHeight = 24.0f;
constexpr float kSplitterHeight = 6.0f;
constexpr float kOutputHeaderHeight = 22.0f;
constexpr float kOutputFontSize = 13.0f;
constexpr float kMinEditorHeight = 60.0f;
constexpr float kMinOutputHeight = 40.0f;
constexpr size_t kMaxOutputLines = 5000;
constexpr const char* kOpenFilesKey = "scripting.openFiles";
constexpr const char* kLastDirectoryKey = "scripting.lastDirectory";

constexpr render::Color kToolbarBackground{0.13f, 0.15f, 0.19f, 1.0f};
constexpr render::Color kTabBackground{0.15f, 0.17f, 0.22f, 1.0f};
constexpr render::Color kTabActive{0.09f, 0.10f, 0.12f, 1.0f};
constexpr render::Color kTabHover{0.20f, 0.23f, 0.29f, 1.0f};
constexpr render::Color kTabAccent{0.34f, 0.52f, 0.80f, 1.0f};
constexpr render::Color kTextColor{0.88f, 0.91f, 0.96f, 1.0f};
constexpr render::Color kDimText{0.55f, 0.60f, 0.70f, 1.0f};
constexpr render::Color kErrorText{1.0f, 0.42f, 0.42f, 1.0f};
constexpr render::Color kWarningText{1.0f, 0.82f, 0.35f, 1.0f};
constexpr render::Color kInfoText{0.50f, 0.70f, 0.95f, 1.0f};
constexpr render::Color kSplitterColor{0.20f, 0.23f, 0.29f, 1.0f};
constexpr render::Color kSplitterHover{0.34f, 0.52f, 0.80f, 1.0f};
constexpr render::Color kOutputBackground{0.08f, 0.09f, 0.11f, 1.0f};

constexpr const char* kNewScriptTemplate =
    "# The stage open in the editor is in USD's stage cache.\n"
    "from pxr import Usd, UsdGeom, Sdf, Gf, UsdUtils\n"
    "\n"
    "stage = UsdUtils.StageCache.Get().GetAllStages()[0]\n"
    "\n"
    "for prim in stage.Traverse():\n"
    "    print(prim.GetPath(), prim.GetTypeName())\n";

enum class OutputKind { Stdout, Stderr, Info };

struct OutputLine {
  OutputKind kind = OutputKind::Stdout;
  std::string text;
};

struct ScriptDocument {
  std::filesystem::path path;  // empty while untitled
  std::string untitledName;
  bool crlf = false;
  CodeEditor editor;

  [[nodiscard]] std::string DisplayName() const
  {
    if (path.empty()) {
      return untitledName;
    }
    const std::u8string name = path.filename().u8string();
    return std::string(name.begin(), name.end());
  }
};

// Scripts and output live for the whole editor session, independent of the panel instance: switching a view
// to another panel type and back keeps unsaved scripts.
struct ScriptSession {
  std::vector<std::unique_ptr<ScriptDocument>> documents;
  int active = -1;
  int untitledCounter = 0;
  std::deque<OutputLine> output;
  int outputScroll = 0;  // first visible output line
  bool followOutput = true;
  float outputFraction = 0.3f;
  bool restored = false;
};

ScriptSession& Session()
{
  static ScriptSession session;
  return session;
}

ScriptDocument* ActiveDocument()
{
  ScriptSession& session = Session();
  if (session.active < 0 || session.active >= static_cast<int>(session.documents.size())) {
    return nullptr;
  }
  return session.documents[static_cast<size_t>(session.active)].get();
}

std::string PathToUtf8(const std::filesystem::path& path)
{
  const std::u8string text = path.u8string();
  return std::string(text.begin(), text.end());
}

std::filesystem::path PathFromUtf8(const std::string& text)
{
  return std::filesystem::path(std::u8string(text.begin(), text.end()));
}

void AppendOutput(OutputKind kind, std::string_view text)
{
  ScriptSession& session = Session();
  size_t start = 0;
  while (start <= text.size()) {
    const size_t end = text.find('\n', start);
    std::string line(text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
    if (end == std::string_view::npos && line.empty()) {
      break;  // text ended with a newline
    }
    line.erase(std::remove(line.begin(), line.end(), '\r'), line.end());
    // The output font has no tab glyph.
    for (size_t tab = line.find('\t'); tab != std::string::npos; tab = line.find('\t', tab)) {
      line.replace(tab, 1, "    ");
    }
    session.output.push_back(OutputLine{kind, std::move(line)});
    if (end == std::string_view::npos) {
      break;
    }
    start = end + 1;
  }
  while (session.output.size() > kMaxOutputLines) {
    session.output.pop_front();
    session.outputScroll = std::max(0, session.outputScroll - 1);
  }
}

void PersistOpenFiles()
{
  std::vector<std::string> paths;
  for (const auto& document : Session().documents) {
    if (!document->path.empty()) {
      paths.push_back(PathToUtf8(document->path));
    }
  }
  app::Settings::Get().SetStringList(kOpenFilesKey, std::move(paths));
}

bool ReadFile(const std::filesystem::path& path, std::string& contents)
{
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    return false;
  }
  std::stringstream buffer;
  buffer << file.rdbuf();
  contents = buffer.str();
  return true;
}

std::unique_ptr<ScriptDocument> MakeUntitled()
{
  auto document = std::make_unique<ScriptDocument>();
  document->untitledName = "Untitled " + std::to_string(++Session().untitledCounter);
  document->editor.SetText(kNewScriptTemplate);
  return document;
}

std::unique_ptr<ScriptDocument> LoadDocument(const std::filesystem::path& path, std::string& error)
{
  std::string contents;
  if (!ReadFile(path, contents)) {
    error = "Cannot read " + PathToUtf8(path);
    return nullptr;
  }
  // Drop a UTF-8 byte order mark.
  if (contents.rfind("\xEF\xBB\xBF", 0) == 0) {
    contents.erase(0, 3);
  }
  auto document = std::make_unique<ScriptDocument>();
  document->path = path;
  document->crlf = contents.find("\r\n") != std::string::npos;
  document->editor.SetText(contents);
  return document;
}

// Restores the scripts that were open in the previous session (once per editor run).
void RestoreSession()
{
  ScriptSession& session = Session();
  if (session.restored) {
    return;
  }
  session.restored = true;

  for (const std::string& stored : app::Settings::Get().GetStringList(kOpenFilesKey)) {
    std::string error;
    if (auto document = LoadDocument(PathFromUtf8(stored), error); document != nullptr) {
      session.documents.push_back(std::move(document));
    }
  }
  if (session.documents.empty()) {
    session.documents.push_back(MakeUntitled());
  }
  session.active = 0;
}

std::string LastDirectory()
{
  const ScriptDocument* document = ActiveDocument();
  if (document != nullptr && !document->path.empty()) {
    return PathToUtf8(document->path.parent_path());
  }
  return app::Settings::Get().GetString(kLastDirectoryKey);
}

void RememberDirectory(const std::filesystem::path& file)
{
  app::Settings::Get().SetString(kLastDirectoryKey, PathToUtf8(file.parent_path()));
}

// Keeps the end of `text` that fits into maxWidth, prefixed with "...".
std::string ElideLeft(const Panel& panel, const std::string& text, float maxWidth, float size)
{
  if (panel.MeasureTextWidth(text, size) <= maxWidth) {
    return text;
  }
  for (size_t cut = 1; cut < text.size(); ++cut) {
    if (text::IsUtf8Continuation(text[cut])) {
      continue;  // never cut inside a character
    }
    std::string candidate = "..." + text.substr(cut);
    if (panel.MeasureTextWidth(candidate, size) <= maxWidth) {
      return candidate;
    }
  }
  return {};
}

// Writes `document` to `path` and makes it the document's file. Reports failures in the output pane.
bool WriteDocument(ScriptDocument& document, const std::filesystem::path& path)
{
  std::string text = document.editor.GetText();
  if (!text.empty() && text.back() != '\n') {
    text += '\n';
  }
  if (document.crlf) {
    std::string converted;
    converted.reserve(text.size() + text.size() / 32);
    for (const char c : text) {
      if (c == '\n') {
        converted += '\r';
      }
      converted += c;
    }
    text = std::move(converted);
  }

  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  if (!file || !(file << text) || !file.flush()) {
    const std::string message = "Cannot write " + PathToUtf8(path);
    AppendOutput(OutputKind::Stderr, message);
    logging::Logger::Error(message);
    return false;
  }

  document.path = path;
  document.editor.MarkSaved();
  RememberDirectory(path);
  PersistOpenFiles();
  AppendOutput(OutputKind::Info, "Saved " + PathToUtf8(path));
  return true;
}

// True while `document` is still open; a file dialog may outlive the document it was opened for.
bool IsDocumentOpen(const ScriptDocument* document)
{
  const auto& documents = Session().documents;
  return std::any_of(documents.begin(), documents.end(), [document](const auto& open) {
    return open.get() == document;
  });
}

}  // namespace

ScriptingPanel::ScriptingPanel()
{
  _header.label = "Scripting";
  RestoreSession();

  _buttons[kNew].label.text = "New";
  _buttons[kNew].onClick = [this] { _NewScript(); };
  _buttons[kOpen].label.text = "Open";
  _buttons[kOpen].onClick = [this] { _OpenScript(); };
  _buttons[kSave].label.text = "Save";
  _buttons[kSave].onClick = [this] { _SaveScript(false); };
  _buttons[kSaveAs].label.text = "Save As";
  _buttons[kSaveAs].onClick = [this] { _SaveScript(true); };
  _buttons[kRun].label.image = IconPath("transport_play.svg");
  _buttons[kRun].label.text = "Run";
  _buttons[kRun].onClick = [this] { _RunScript(); };
  _buttons[kPythonEnv].label.text = "Python Env...";
  _buttons[kPythonEnv].onClick = [this] { _ChoosePythonEnv(); };
}

// ---------------------------------------------------------------------------------------------------
// Layout and drawing
// ---------------------------------------------------------------------------------------------------

void ScriptingPanel::_Layout()
{
  ScriptSession& session = Session();
  const float width = GetContentWidth();
  const float height = GetContentHeight();
  const float top = GetContentTop();

  _toolbar = {0.0f, top, width, kToolbarHeight + kPad};
  float x = kPad;
  const float buttonY = top + kPad * 0.5f + 1.0f;
  for (int index = 0; index < kButtonCount; ++index) {
    Button& button = _buttons[static_cast<size_t>(index)];
    const float textWidth = MeasureTextWidth(button.label.text, 14.0f);
    const float buttonWidth = textWidth + 16.0f + (button.label.image.empty() ? 0.0f : 18.0f);
    button.SetSize(buttonWidth, kToolbarHeight - 2.0f);
    if (index == kPythonEnv) {
      button.SetPosition(std::max(x, width - kPad - buttonWidth), buttonY);
    }
    else {
      button.SetPosition(x, buttonY);
      x += buttonWidth + (index == kSaveAs ? 14.0f : 4.0f);
    }
  }

  _tabStrip = {0.0f, _toolbar.y + _toolbar.height, width, kTabHeight};
  _tabs.clear();
  float tabX = kPad;
  for (const auto& document : session.documents) {
    const std::string label = document->DisplayName() + (document->editor.IsModified() ? " *" : "");
    const float tabWidth = MeasureTextWidth(label, 13.0f) + 38.0f;
    TabLayout layout;
    layout.tab = {tabX, _tabStrip.y + 2.0f, tabWidth, kTabHeight - 2.0f};
    layout.close = {tabX + tabWidth - 20.0f, _tabStrip.y + 5.0f, 16.0f, kTabHeight - 8.0f};
    _tabs.push_back(layout);
    tabX += tabWidth + 2.0f;
  }

  const float bodyTop = _tabStrip.y + _tabStrip.height;
  const float bodyHeight = std::max(0.0f, height - bodyTop);
  float outputHeight = std::round(bodyHeight * session.outputFraction);
  outputHeight = std::clamp(outputHeight, std::min(kMinOutputHeight, bodyHeight),
                            std::max(std::min(kMinOutputHeight, bodyHeight), bodyHeight - kMinEditorHeight));
  const float editorHeight = std::max(0.0f, bodyHeight - outputHeight - kSplitterHeight);

  _editorRect = {2.0f, bodyTop, std::max(0.0f, width - 2.0f), editorHeight};
  _splitter = {0.0f, bodyTop + editorHeight, width, kSplitterHeight};
  _outputHeader = {0.0f, _splitter.y + kSplitterHeight, width, kOutputHeaderHeight};
  _clearButton = {width - kPad - 46.0f, _outputHeader.y + 2.0f, 46.0f, kOutputHeaderHeight - 4.0f};
  _outputRect = {2.0f, _outputHeader.y + kOutputHeaderHeight, std::max(0.0f, width - 2.0f),
                 std::max(0.0f, height - (_outputHeader.y + kOutputHeaderHeight))};

  if (ScriptDocument* document = ActiveDocument(); document != nullptr) {
    document->editor.SetBounds(_editorRect.x, _editorRect.y, _editorRect.width, _editorRect.height);
  }
}

void ScriptingPanel::Draw()
{
  Panel::Draw();
  _Layout();

  Draw(_toolbar.x, _toolbar.y, _toolbar.width, _toolbar.height, kToolbarBackground);
  for (const Button& button : _buttons) {
    button.Draw(*this);
  }
  _DrawStatus();
  _DrawTabs();

  if (ScriptDocument* document = ActiveDocument(); document != nullptr) {
    document->editor.SetFocused(_editorFocused && HasKeyboardFocus());
    document->editor.Draw(*this);
  }

  const bool splitterHot = _draggingSplitter || _splitter.Contains(_localX, _localY);
  Draw(_splitter.x, _splitter.y, _splitter.width, _splitter.height, splitterHot ? kSplitterHover : kSplitterColor);
  _DrawOutput();

  DrawHeader();
}

void ScriptingPanel::_DrawStatus()
{
  // Python / venv status between the toolbar buttons and the "Python Env..." button.
  const scripting::PythonHost& host = scripting::PythonHost::Get();
  const Bounds& lastLeft = _buttons[kRun].GetBounds();
  const float left = lastLeft.x + lastLeft.width + 12.0f;
  const float right = _buttons[kPythonEnv].GetBounds().x - 8.0f;
  if (right - left < 40.0f) {
    return;
  }

  std::string text;
  render::Color color = kDimText;
  if (scripting::IsVenvChangePending()) {
    text = "Python env changed: restart the editor to use it";
    color = kWarningText;
  }
  else {
    switch (host.GetVenvState()) {
      case scripting::VenvState::Unavailable:
        text = host.GetInitError().empty() ? "Python is not available" : host.GetInitError();
        color = kErrorText;
        break;
      case scripting::VenvState::Creating:
        text = host.GetVenvMessage();
        color = kWarningText;
        break;
      case scripting::VenvState::Ready:
        text = host.GetVenvMessage();
        if (text.rfind("Using default venv", 0) == 0) {
          color = kWarningText;
        }
        break;
      case scripting::VenvState::Failed:
        text = host.GetVenvMessage();
        color = kErrorText;
        break;
    }
  }
  constexpr float kStatusSize = 12.0f;
  DrawText(ElideLeft(*this, text, right - left, kStatusSize), left, _toolbar.y + 8.0f, kStatusSize, color);
}

void ScriptingPanel::_DrawTabs()
{
  ScriptSession& session = Session();
  Draw(_tabStrip.x, _tabStrip.y, _tabStrip.width, _tabStrip.height, kTabBackground);
  for (size_t index = 0; index < _tabs.size() && index < session.documents.size(); ++index) {
    const TabLayout& layout = _tabs[index];
    const ScriptDocument& document = *session.documents[index];
    const bool active = static_cast<int>(index) == session.active;
    const bool hovered = layout.tab.Contains(_localX, _localY);
    Draw(layout.tab.x, layout.tab.y, layout.tab.width, layout.tab.height,
         active ? kTabActive : (hovered ? kTabHover : kTabBackground));
    if (active) {
      Draw(layout.tab.x, layout.tab.y, layout.tab.width, 2.0f, kTabAccent);
    }
    const std::string label = document.DisplayName() + (document.editor.IsModified() ? " *" : "");
    DrawText(label, layout.tab.x + 10.0f, layout.tab.y + 5.0f, 13.0f, active ? kTextColor : kDimText);

    const bool confirming = static_cast<int>(index) == _confirmCloseTab;
    const bool closeHovered = layout.close.Contains(_localX, _localY);
    if (closeHovered || confirming) {
      Draw(layout.close.x, layout.close.y, layout.close.width, layout.close.height,
           confirming ? render::Color{0.55f, 0.18f, 0.18f, 1.0f} : kTabHover);
    }
    DrawText("x", layout.close.x + 4.5f, layout.close.y + 1.0f, 13.0f,
             confirming ? kErrorText : (closeHovered ? kTextColor : kDimText));
  }

  if (_confirmCloseTab >= 0 && _confirmCloseTab < static_cast<int>(_tabs.size())) {
    const TabLayout& layout = _tabs[static_cast<size_t>(_confirmCloseTab)];
    const float x = std::max(layout.tab.x + layout.tab.width + 8.0f, kPad);
    DrawText("Unsaved changes: click x again to discard", x, _tabStrip.y + 6.0f, 12.0f, kErrorText);
  }
}

float ScriptingPanel::_OutputLineHeight() const
{
  return kOutputFontSize + 5.0f;
}

int ScriptingPanel::_OutputVisibleLines() const
{
  return std::max(1, static_cast<int>(std::floor((_outputRect.height - 4.0f) / _OutputLineHeight())));
}

void ScriptingPanel::_ClampOutputScroll()
{
  ScriptSession& session = Session();
  const int maxScroll = std::max(0, static_cast<int>(session.output.size()) - _OutputVisibleLines());
  if (session.followOutput) {
    session.outputScroll = maxScroll;
  }
  session.outputScroll = std::clamp(session.outputScroll, 0, maxScroll);
}

void ScriptingPanel::_DrawOutput()
{
  ScriptSession& session = Session();
  Draw(_outputHeader.x, _outputHeader.y, _outputHeader.width, _outputHeader.height, kToolbarBackground);
  DrawText("Output", kPad + 4.0f, _outputHeader.y + 4.0f, 13.0f, kDimText);

  const bool clearHovered = _clearButton.Contains(_localX, _localY);
  Draw(_clearButton.x, _clearButton.y, _clearButton.width, _clearButton.height, clearHovered ? kTabHover : kTabBackground);
  DrawText("Clear", _clearButton.x + 9.0f, _clearButton.y + 2.0f, 12.0f, clearHovered ? kTextColor : kDimText);

  Draw(_outputRect.x, _outputRect.y, _outputRect.width, _outputRect.height, kOutputBackground);
  _ClampOutputScroll();

  const float lineHeight = _OutputLineHeight();
  const int visible = _OutputVisibleLines();
  const int first = session.outputScroll;
  const int last = std::min(static_cast<int>(session.output.size()), first + visible);
  for (int index = first; index < last; ++index) {
    const OutputLine& line = session.output[static_cast<size_t>(index)];
    const render::Color& color =
        line.kind == OutputKind::Stderr ? kErrorText : (line.kind == OutputKind::Info ? kInfoText : kTextColor);
    DrawText(line.text,
             _outputRect.x + kPad + 2.0f,
             _outputRect.y + 3.0f + static_cast<float>(index - first) * lineHeight,
             kOutputFontSize,
             color,
             render::Font::Mono);
  }
}

// ---------------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------------

void ScriptingPanel::OnCursorPos(double x, double y)
{
  Panel::OnCursorPos(x, y);
  _localX = ToLocalX(x);
  _localY = ToLocalY(y);
  _Layout();

  for (Button& button : _buttons) {
    button.OnCursorPos(_localX, _localY);
  }

  if (_draggingSplitter) {
    const float bodyTop = _tabStrip.y + _tabStrip.height;
    const float bodyHeight = std::max(1.0f, GetContentHeight() - bodyTop);
    Session().outputFraction = std::clamp((GetContentHeight() - _localY) / bodyHeight, 0.05f, 0.9f);
    return;
  }

  if (ScriptDocument* document = ActiveDocument(); document != nullptr) {
    document->editor.OnCursorPos(_localX, _localY);
  }
}

bool ScriptingPanel::OnMouseButton(int button, int action, int mods)
{
  if (HandleHeaderMouseButton(button, action, mods)) {
    return true;
  }
  _Layout();
  ScriptSession& session = Session();
  ScriptDocument* document = ActiveDocument();

  if (action == GLFW_RELEASE) {
    _draggingSplitter = false;
    return document != nullptr && document->editor.OnMouseButton(button, action, mods);
  }
  if (button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS) {
    return false;
  }

  if (document != nullptr && _editorRect.Contains(_localX, _localY)) {
    _editorFocused = true;
    _confirmCloseTab = -1;
    return document->editor.OnMouseButton(button, action, mods);
  }
  _editorFocused = false;

  for (Button& toolbarButton : _buttons) {
    if (toolbarButton.Contains(_localX, _localY)) {
      toolbarButton.OnMouseButton(button, action);
      return true;
    }
  }

  if (const int tab = _TabAt(_localX, _localY); tab >= 0) {
    if (_tabs[static_cast<size_t>(tab)].close.Contains(_localX, _localY)) {
      _CloseScript(tab);
    }
    else {
      session.active = tab;
      _confirmCloseTab = -1;
      _editorFocused = true;
    }
    return true;
  }
  _confirmCloseTab = -1;

  if (_splitter.Contains(_localX, _localY)) {
    _draggingSplitter = true;
    return true;
  }

  if (_clearButton.Contains(_localX, _localY)) {
    session.output.clear();
    session.outputScroll = 0;
    session.followOutput = true;
    return true;
  }
  return _outputRect.Contains(_localX, _localY) || _toolbar.Contains(_localX, _localY) ||
         _tabStrip.Contains(_localX, _localY);
}

void ScriptingPanel::OnScroll(double yoffset)
{
  ScriptSession& session = Session();
  if (_outputRect.Contains(_localX, _localY) || _outputHeader.Contains(_localX, _localY)) {
    session.outputScroll -= static_cast<int>(std::round(yoffset * 3.0));
    session.followOutput = false;
    const int maxScroll = std::max(0, static_cast<int>(session.output.size()) - _OutputVisibleLines());
    session.outputScroll = std::clamp(session.outputScroll, 0, maxScroll);
    session.followOutput = session.outputScroll >= maxScroll;
    return;
  }
  if (ScriptDocument* document = ActiveDocument(); document != nullptr && _editorRect.Contains(_localX, _localY)) {
    document->editor.OnScroll(yoffset);
  }
}

void ScriptingPanel::OnKey(int key, int action, int mods)
{
  const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
  const bool shift = (mods & GLFW_MOD_SHIFT) != 0;

  if (action == GLFW_PRESS && ctrl) {
    if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) {
      _RunScript();
      return;
    }
    if (IsLayoutKey(key, 's', GLFW_KEY_S)) {
      _SaveScript(shift);
      return;
    }
    if (IsLayoutKey(key, 'o', GLFW_KEY_O)) {
      _OpenScript();
      return;
    }
    if (IsLayoutKey(key, 'n', GLFW_KEY_N)) {
      _NewScript();
      return;
    }
  }

  ScriptDocument* document = ActiveDocument();
  if (_editorFocused && document != nullptr) {
    document->editor.OnKey(key, action, mods);
  }
}

void ScriptingPanel::OnChar(unsigned int codepoint)
{
  ScriptDocument* document = ActiveDocument();
  if (_editorFocused && document != nullptr) {
    document->editor.OnChar(codepoint);
  }
}

void ScriptingPanel::OnTick(double deltaSeconds)
{
  if (ScriptDocument* document = ActiveDocument(); document != nullptr) {
    document->editor.OnTick(deltaSeconds);
  }
}

bool ScriptingPanel::WantsTextInput() const
{
  return _editorFocused || IsSearchOpen();
}

bool ScriptingPanel::BuildContextMenu(float /*localX*/, float localY, std::vector<ContextMenuItem>& items)
{
  if (localY < GetContentTop()) {
    return false;
  }
  const bool hasDocument = ActiveDocument() != nullptr;
  items.push_back(ContextMenuItem{"New Script", [this] { _NewScript(); }});
  items.push_back(ContextMenuItem{"Open Script...", [this] { _OpenScript(); }});
  items.push_back(ContextMenuItem{"Save Script", [this] { _SaveScript(false); }, hasDocument});
  items.push_back(ContextMenuItem{"Save Script As...", [this] { _SaveScript(true); }, hasDocument});
  items.push_back(ContextMenuItem{"Run Script    Ctrl+Enter", [this] { _RunScript(); }, hasDocument});
  items.push_back(ContextMenuItem{"Choose Python Env...", [this] { _ChoosePythonEnv(); }});
  items.push_back(
      ContextMenuItem{"Use Default Python Env", [this] { _ResetPythonEnv(); }, !scripting::IsDefaultVenvConfigured()});
  return true;
}

int ScriptingPanel::_TabAt(float x, float y) const
{
  for (size_t index = 0; index < _tabs.size(); ++index) {
    if (_tabs[index].tab.Contains(x, y)) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

// ---------------------------------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------------------------------

void ScriptingPanel::_NewScript()
{
  ScriptSession& session = Session();
  session.documents.push_back(MakeUntitled());
  session.active = static_cast<int>(session.documents.size()) - 1;
  _editorFocused = true;
  _confirmCloseTab = -1;
}

void ScriptingPanel::_OpenScript()
{
  OpenPythonFileDialog(_fileDialogs, LastDirectory(), [this](const std::string& path) { _OpenFile(path); });
}

void ScriptingPanel::_OpenFile(const std::string& pathText)
{
  ScriptSession& session = Session();
  const std::filesystem::path path = PathFromUtf8(pathText);

  // Switch to the script if it is already open.
  std::error_code error;
  for (size_t index = 0; index < session.documents.size(); ++index) {
    const std::filesystem::path& open = session.documents[index]->path;
    if (!open.empty() && std::filesystem::equivalent(open, path, error)) {
      session.active = static_cast<int>(index);
      return;
    }
  }

  std::string message;
  std::unique_ptr<ScriptDocument> document = LoadDocument(path, message);
  if (document == nullptr) {
    AppendOutput(OutputKind::Stderr, message);
    logging::Logger::Error(message);
    return;
  }

  // Replace a single untouched untitled script instead of keeping it around.
  ScriptDocument* active = ActiveDocument();
  if (session.documents.size() == 1 && active != nullptr && active->path.empty() && !active->editor.IsModified()) {
    session.documents.clear();
  }
  session.documents.push_back(std::move(document));
  session.active = static_cast<int>(session.documents.size()) - 1;
  _editorFocused = true;
  RememberDirectory(path);
  PersistOpenFiles();
}

void ScriptingPanel::_SaveScript(bool saveAs)
{
  ScriptDocument* document = ActiveDocument();
  if (document == nullptr) {
    return;
  }
  if (!saveAs && !document->path.empty()) {
    WriteDocument(*document, document->path);
    return;
  }

  std::filesystem::path proposal = PathFromUtf8(LastDirectory());
  std::string name = document->path.empty() ? document->untitledName : document->DisplayName();
  std::replace(name.begin(), name.end(), ' ', '_');
  if (std::filesystem::path(name).extension() != ".py") {
    name += ".py";
  }
  proposal = proposal.empty() ? std::filesystem::path(name) : proposal / name;
  SavePythonFileDialog(_fileDialogs, PathToUtf8(proposal), [document](const std::string& chosen) {
    if (!IsDocumentOpen(document)) {
      AppendOutput(OutputKind::Stderr, "Not saved: the script was closed while the dialog was open");
      return;
    }
    WriteDocument(*document, PathFromUtf8(chosen));
  });
}

void ScriptingPanel::_CloseScript(int index)
{
  ScriptSession& session = Session();
  if (index < 0 || index >= static_cast<int>(session.documents.size())) {
    return;
  }
  ScriptDocument& document = *session.documents[static_cast<size_t>(index)];
  if (document.editor.IsModified() && _confirmCloseTab != index) {
    _confirmCloseTab = index;
    return;
  }
  _confirmCloseTab = -1;

  session.documents.erase(session.documents.begin() + index);
  if (session.documents.empty()) {
    session.documents.push_back(MakeUntitled());
  }
  if (session.active >= index) {
    session.active = std::max(0, session.active - 1);
  }
  session.active = std::min(session.active, static_cast<int>(session.documents.size()) - 1);
  PersistOpenFiles();
}

void ScriptingPanel::_RunScript()
{
  ScriptDocument* document = ActiveDocument();
  if (document == nullptr) {
    return;
  }

  const std::string name = document->DisplayName();
  // Untitled scripts get a pseudo file name like the interactive interpreter ("<Untitled 1>").
  const std::string filename = document->path.empty() ? "<" + name + ">" : PathToUtf8(document->path);
  const std::string source = document->editor.GetText();

  Session().followOutput = true;
  AppendOutput(OutputKind::Info, "> Running " + name);

  scripting::ScriptResult result;
  const auto run = [&] {
    result = scripting::PythonHost::Get().Run(source, filename);
    return true;
  };
  // One undo step for everything the script changes in the stage (Clipboard keeps it only if the stage
  // actually changed).
  if (_clipboard != nullptr && _stage != nullptr) {
    _clipboard->Record("Run Script " + name, run);
  }
  else {
    run();
  }

  for (const scripting::ScriptOutput& output : result.output) {
    AppendOutput(output.stream == scripting::ScriptOutput::Stream::Stderr ? OutputKind::Stderr : OutputKind::Stdout,
                 output.text);
  }

  char seconds[32];
  std::snprintf(seconds, sizeof(seconds), "%.3f", result.seconds);
  if (result.success) {
    AppendOutput(OutputKind::Info, "> Finished " + name + " in " + seconds + " s");
  }
  else {
    AppendOutput(OutputKind::Info, "> " + name + " failed after " + seconds + " s");
    // The last traceback line holds the exception.
    std::string summary;
    for (auto it = result.output.rbegin(); it != result.output.rend() && summary.empty(); ++it) {
      if (it->stream != scripting::ScriptOutput::Stream::Stderr) {
        continue;
      }
      std::string_view text = it->text;
      while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1);
      }
      const size_t lastBreak = text.rfind('\n');
      summary = std::string(lastBreak == std::string_view::npos ? text : text.substr(lastBreak + 1));
    }
    logging::Logger::Error("Script " + name + " failed" + (summary.empty() ? std::string() : ": " + summary));
  }

  // Scripts may change anything in the stage; let every panel refresh.
  NotifyStageEdited();
}

void ScriptingPanel::_ChoosePythonEnv()
{
  const std::filesystem::path current = scripting::ConfiguredVenvDirectory();
  SelectDirectoryDialog(_fileDialogs,
                        "Choose a Python " + scripting::EmbeddedPythonVersion() + " venv",
                        PathToUtf8(current),
                        [](const std::string& chosen) {
                          std::string error;
                          if (!scripting::ChooseVenv(chosen, error)) {
                            AppendOutput(OutputKind::Stderr, "Python env not changed: " + error);
                            return;
                          }
                          AppendOutput(OutputKind::Info,
                                       "Python env set to " + chosen + ". Restart the editor to use it.");
                        });
}

void ScriptingPanel::_ResetPythonEnv()
{
  scripting::ResetVenv();
  AppendOutput(OutputKind::Info,
               "Python env reset to the default venv (" + PathToUtf8(scripting::DefaultVenvDirectory()) +
                   "). Restart the editor to use it.");
}

}  // namespace wolfi::ui
