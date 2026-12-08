#include "ui/functions/CodeEditor.h"

#include "text/Utf8.h"

#include "ui/Panel.h"
#include "ui/functions/Keys.h"
#include "ui/functions/TextClipboard.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_set>

namespace wolfi::ui::functions {
namespace {

constexpr float kFontSize = 14.0f;
constexpr float kLineHeight = 20.0f;
constexpr float kGutterPad = 10.0f;
constexpr float kTextPad = 8.0f;
constexpr int kTabSize = 4;
constexpr int kScrollLines = 3;
constexpr size_t kMaxUndo = 500;
// Typing within this time joins the previous undo step.
constexpr double kUndoMergeSeconds = 1.0;
constexpr double kDoubleClickSeconds = 0.4;

constexpr render::Color kBackground{0.09f, 0.10f, 0.12f, 1.0f};
constexpr render::Color kGutterBackground{0.11f, 0.12f, 0.15f, 1.0f};
constexpr render::Color kGutterText{0.40f, 0.45f, 0.54f, 1.0f};
constexpr render::Color kGutterTextActive{0.78f, 0.82f, 0.90f, 1.0f};
constexpr render::Color kCurrentLine{0.14f, 0.16f, 0.20f, 1.0f};
constexpr render::Color kSelection{0.22f, 0.33f, 0.52f, 1.0f};
constexpr render::Color kCaret{0.90f, 0.93f, 1.0f, 1.0f};
constexpr render::Color kFocusBorder{0.34f, 0.52f, 0.80f, 1.0f};

// Syntax token kinds, one per byte of a line.
enum Token : uint8_t { Plain, Keyword, Builtin, Constant, String, Number, Comment, Decorator, Definition, Self };

constexpr std::array<render::Color, 10> kTokenColors{{
    {0.86f, 0.89f, 0.94f, 1.0f},  // Plain
    {0.80f, 0.56f, 0.95f, 1.0f},  // Keyword
    {0.45f, 0.75f, 0.95f, 1.0f},  // Builtin
    {0.95f, 0.62f, 0.45f, 1.0f},  // Constant
    {0.62f, 0.82f, 0.48f, 1.0f},  // String
    {0.95f, 0.72f, 0.45f, 1.0f},  // Number
    {0.47f, 0.53f, 0.62f, 1.0f},  // Comment
    {0.95f, 0.82f, 0.40f, 1.0f},  // Decorator
    {0.98f, 0.86f, 0.52f, 1.0f},  // Definition
    {0.92f, 0.56f, 0.58f, 1.0f},  // Self
}};

// Line start states of the tokenizer.
enum LineState : uint8_t { Normal = 0, InSingleTriple = 1, InDoubleTriple = 2 };

const std::unordered_set<std::string_view>& Keywords()
{
  static const std::unordered_set<std::string_view> keywords{
      "and",   "as",     "assert", "async",  "await", "break",  "class",    "continue", "def",   "del",
      "elif",  "else",   "except", "finally", "for",  "from",   "global",   "if",       "import", "in",
      "is",    "lambda", "nonlocal", "not",  "or",    "pass",   "raise",    "return",   "try",   "while",
      "with",  "yield",  "match",  "case",   "type"};
  return keywords;
}

const std::unordered_set<std::string_view>& Builtins()
{
  static const std::unordered_set<std::string_view> builtins{
      "abs",       "all",        "any",        "ascii",     "bin",       "bool",       "breakpoint", "bytearray",
      "bytes",     "callable",   "chr",        "classmethod", "compile", "complex",    "delattr",    "dict",
      "dir",       "divmod",     "enumerate",  "eval",      "exec",      "filter",     "float",      "format",
      "frozenset", "getattr",    "globals",    "hasattr",   "hash",      "help",       "hex",        "id",
      "input",     "int",        "isinstance", "issubclass", "iter",     "len",        "list",       "locals",
      "map",       "max",        "memoryview", "min",       "next",      "object",     "oct",        "open",
      "ord",       "pow",        "print",      "property",  "range",     "repr",       "reversed",   "round",
      "set",       "setattr",    "slice",      "sorted",    "staticmethod", "str",     "sum",        "super",
      "tuple",     "type",       "vars",       "zip",       "__import__", "Exception", "ValueError", "TypeError",
      "KeyError",  "IndexError", "RuntimeError", "AttributeError", "ImportError", "StopIteration",
      "NotImplementedError", "OSError"};
  return builtins;
}

// Bytes of non-ASCII characters count as identifier characters: Python allows Unicode identifiers.
bool IsIdentifierStart(char c)
{
  return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
}

bool IsIdentifierChar(char c)
{
  return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
}

bool IsWordChar(char c)
{
  return IsIdentifierChar(c);
}

bool IsContinuationByte(char c)
{
  return text::IsUtf8Continuation(c);
}

// Visual column after the character starting at text[index] (a tab advances to the next tab stop).
int NextVisual(const std::string& text, size_t index, int visual)
{
  return text[index] == '\t' ? (visual / kTabSize + 1) * kTabSize : visual + 1;
}

// Byte index after the code point starting at text[index].
size_t NextCodepoint(const std::string& text, size_t index)
{
  (void)text::DecodeUtf8(text, index);
  return index;
}

int LeadingSpaces(const std::string& line)
{
  int count = 0;
  while (count < static_cast<int>(line.size()) && (line[count] == ' ' || line[count] == '\t')) {
    ++count;
  }
  return count;
}

// Finds the end of a string body starting at `from`. Returns the index after the closing quote, or npos
// when the string does not end on this line.
size_t FindStringEnd(std::string_view line, size_t from, char quote, bool triple)
{
  for (size_t i = from; i < line.size(); ++i) {
    if (line[i] == '\\') {
      ++i;
      continue;
    }
    if (line[i] != quote) {
      continue;
    }
    if (!triple) {
      return i + 1;
    }
    if (i + 2 < line.size() && line[i + 1] == quote && line[i + 2] == quote) {
      return i + 3;
    }
  }
  return std::string_view::npos;
}

// Tokenizes one line of Python. `state` is the line start state on input and the next line's on output.
void Tokenize(std::string_view line, uint8_t& state, std::vector<uint8_t>& tokens)
{
  tokens.assign(line.size(), Plain);
  size_t i = 0;

  if (state != Normal) {
    const char quote = state == InSingleTriple ? '\'' : '"';
    const size_t end = FindStringEnd(line, 0, quote, true);
    const size_t stop = end == std::string_view::npos ? line.size() : end;
    std::fill(tokens.begin(), tokens.begin() + static_cast<std::ptrdiff_t>(stop), String);
    if (end == std::string_view::npos) {
      return;
    }
    state = Normal;
    i = end;
  }

  bool expectDefinition = false;
  bool lineStart = true;
  while (i < line.size()) {
    const char c = line[i];
    if (c == ' ' || c == '\t') {
      ++i;
      continue;
    }

    if (c == '#') {
      std::fill(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.end(), Comment);
      return;
    }

    // String, with an optional prefix such as r, b, f, rb.
    size_t quoteIndex = i;
    while (quoteIndex < line.size() && quoteIndex - i < 2 && line[quoteIndex] != '\0' &&
           std::strchr("rRbBuUfF", line[quoteIndex]) != nullptr) {
      ++quoteIndex;
    }
    if (quoteIndex < line.size() && (line[quoteIndex] == '\'' || line[quoteIndex] == '"') &&
        (quoteIndex == i || !IsIdentifierChar(i > 0 ? line[i - 1] : ' '))) {
      const char quote = line[quoteIndex];
      const bool triple =
          quoteIndex + 2 < line.size() && line[quoteIndex + 1] == quote && line[quoteIndex + 2] == quote;
      const size_t bodyStart = quoteIndex + (triple ? 3 : 1);
      size_t end = FindStringEnd(line, bodyStart, quote, triple);
      if (end == std::string_view::npos) {
        if (triple) {
          state = quote == '\'' ? InSingleTriple : InDoubleTriple;
        }
        end = line.size();
      }
      std::fill(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.begin() + static_cast<std::ptrdiff_t>(end),
                String);
      i = end;
      expectDefinition = false;
      lineStart = false;
      continue;
    }

    if (std::isdigit(static_cast<unsigned char>(c)) != 0 ||
        (c == '.' && i + 1 < line.size() && std::isdigit(static_cast<unsigned char>(line[i + 1])) != 0)) {
      size_t end = i + 1;
      while (end < line.size() && (IsIdentifierChar(line[end]) || line[end] == '.' ||
                                   ((line[end] == '+' || line[end] == '-') &&
                                    (line[end - 1] == 'e' || line[end - 1] == 'E')))) {
        ++end;
      }
      std::fill(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.begin() + static_cast<std::ptrdiff_t>(end),
                Number);
      i = end;
      lineStart = false;
      continue;
    }

    if (c == '@' && lineStart) {
      size_t end = i + 1;
      while (end < line.size() && (IsIdentifierChar(line[end]) || line[end] == '.')) {
        ++end;
      }
      std::fill(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.begin() + static_cast<std::ptrdiff_t>(end),
                Decorator);
      i = end;
      lineStart = false;
      continue;
    }

    if (IsIdentifierStart(c)) {
      size_t end = i + 1;
      while (end < line.size() && IsIdentifierChar(line[end])) {
        ++end;
      }
      const std::string_view word = line.substr(i, end - i);
      const bool afterDot = i > 0 && line[i - 1] == '.';
      Token token = Plain;
      if (expectDefinition) {
        token = Definition;
        expectDefinition = false;
      }
      else if (word == "True" || word == "False" || word == "None") {
        token = Constant;
      }
      else if (word == "self" || word == "cls") {
        token = Self;
      }
      else if (!afterDot && Keywords().contains(word)) {
        token = Keyword;
        expectDefinition = word == "def" || word == "class";
      }
      else if (!afterDot && Builtins().contains(word)) {
        token = Builtin;
      }
      std::fill(tokens.begin() + static_cast<std::ptrdiff_t>(i), tokens.begin() + static_cast<std::ptrdiff_t>(end),
                token);
      i = end;
      lineStart = false;
      continue;
    }

    expectDefinition = false;
    lineStart = false;
    ++i;
  }
}

}  // namespace

CodeEditor::CodeEditor()
{
  _lines.emplace_back();
}

void CodeEditor::SetBounds(float x, float y, float width, float height)
{
  _x = x;
  _y = y;
  _width = std::max(0.0f, width);
  _height = std::max(0.0f, height);
}

bool CodeEditor::Contains(float x, float y) const
{
  return x >= _x && x <= _x + _width && y >= _y && y <= _y + _height;
}

void CodeEditor::SetText(std::string_view text)
{
  _lines.clear();
  size_t start = 0;
  for (;;) {
    const size_t end = text.find('\n', start);
    std::string line(text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    _lines.push_back(std::move(line));
    if (end == std::string_view::npos) {
      break;
    }
    start = end + 1;
  }
  if (_lines.empty()) {
    _lines.emplace_back();
  }

  _caret = {};
  _anchor = {};
  _preferredVisualColumn = 0;
  _undo.clear();
  _redo.clear();
  _editOpen = false;
  _lastEditKind = EditKind::Other;
  _version = _nextVersion++;
  _savedVersion = _version;
  _scrollLine = 0;
  _scrollColumn = 0;
}

std::string CodeEditor::GetText() const
{
  std::string text;
  for (size_t i = 0; i < _lines.size(); ++i) {
    if (i > 0) {
      text += '\n';
    }
    text += _lines[i];
  }
  return text;
}

void CodeEditor::SetFocused(bool focused)
{
  if (focused == _focused) {
    return;
  }
  _focused = focused;
  _blinkStart = _time;
  if (!focused) {
    _dragging = false;
  }
}

// ---------------------------------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------------------------------

// Columns count code points (every character has the same width in the monospace font), not bytes.
int CodeEditor::_VisualColumn(int line, int column) const
{
  const std::string& text = _lines[static_cast<size_t>(line)];
  const size_t end = std::min(static_cast<size_t>(std::max(column, 0)), text.size());
  int visual = 0;
  for (size_t index = 0; index < end; index = NextCodepoint(text, index)) {
    visual = NextVisual(text, index, visual);
  }
  return visual;
}

int CodeEditor::_ColumnFromVisual(int line, int visualColumn) const
{
  // The last character boundary at or before visualColumn.
  const std::string& text = _lines[static_cast<size_t>(line)];
  int visual = 0;
  size_t index = 0;
  while (index < text.size()) {
    const int next = NextVisual(text, index, visual);
    if (next > visualColumn) {
      break;
    }
    visual = next;
    index = NextCodepoint(text, index);
  }
  return static_cast<int>(index);
}

float CodeEditor::_GutterWidth() const
{
  const int digits = std::max(2, static_cast<int>(std::to_string(_lines.size()).size()));
  return static_cast<float>(digits) * _charWidth + kGutterPad * 2.0f;
}

float CodeEditor::_TextLeft() const
{
  return _x + _GutterWidth() + kTextPad;
}

int CodeEditor::_VisibleLineCount() const
{
  return std::max(1, static_cast<int>(std::floor((_height - kTextPad) / kLineHeight)));
}

int CodeEditor::_VisibleColumnCount() const
{
  return std::max(1, static_cast<int>(std::floor((_x + _width - _TextLeft() - kTextPad) / _charWidth)));
}

TextPosition CodeEditor::_PositionAt(float x, float y) const
{
  const int line = std::clamp(_scrollLine + static_cast<int>(std::floor((y - _y - kTextPad * 0.5f) / kLineHeight)),
                              0,
                              static_cast<int>(_lines.size()) - 1);
  const float column = (x - _TextLeft()) / _charWidth;
  const int visual = std::max(0, _scrollColumn + static_cast<int>(std::floor(column + 0.5f)));
  const std::string& text = _lines[static_cast<size_t>(line)];
  int currentVisual = 0;
  size_t index = 0;
  while (index < text.size()) {
    const int next = NextVisual(text, index, currentVisual);
    if (visual < next) {
      // Inside a tab: go to the nearer edge.
      if (visual - currentVisual > (next - currentVisual) / 2) {
        index = NextCodepoint(text, index);
      }
      break;
    }
    currentVisual = next;
    index = NextCodepoint(text, index);
  }
  return {line, static_cast<int>(index)};
}

void CodeEditor::_ClampScroll()
{
  const int maxLine = std::max(0, static_cast<int>(_lines.size()) - 1);
  _scrollLine = std::clamp(_scrollLine, 0, maxLine);
  _scrollColumn = std::max(0, _scrollColumn);
}

void CodeEditor::_EnsureCaretVisible()
{
  const int visibleLines = _VisibleLineCount();
  if (_caret.line < _scrollLine) {
    _scrollLine = _caret.line;
  }
  else if (_caret.line >= _scrollLine + visibleLines) {
    _scrollLine = _caret.line - visibleLines + 1;
  }

  const int visual = _VisualColumn(_caret.line, _caret.column);
  const int visibleColumns = _VisibleColumnCount();
  if (visual < _scrollColumn) {
    _scrollColumn = std::max(0, visual - 4);
  }
  else if (visual >= _scrollColumn + visibleColumns) {
    _scrollColumn = visual - visibleColumns + 4;
  }
  _ClampScroll();
}

void CodeEditor::_UpdateLineStates()
{
  if (_lineStatesVersion == _version && _lineStartStates.size() == _lines.size()) {
    return;
  }
  _lineStartStates.resize(_lines.size());
  uint8_t state = Normal;
  std::vector<uint8_t> scratch;
  for (size_t i = 0; i < _lines.size(); ++i) {
    _lineStartStates[i] = state;
    Tokenize(_lines[i], state, scratch);
  }
  _lineStatesVersion = _version;
}

// ---------------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------------

void CodeEditor::Draw(Panel& panel)
{
  if (_width <= 0.0f || _height <= 0.0f) {
    return;
  }

  _charWidth = std::max(1.0f, panel.MeasureTextWidth("M", kFontSize, render::Font::Mono));
  if (_caretVisibleRequest) {
    _EnsureCaretVisible();
    _caretVisibleRequest = false;
  }
  _ClampScroll();
  _UpdateLineStates();

  const float gutterWidth = _GutterWidth();
  const float textLeft = _TextLeft();
  const int visibleLines = _VisibleLineCount();
  const int visibleColumns = _VisibleColumnCount();
  const int firstLine = _scrollLine;
  const int lastLine = std::min(static_cast<int>(_lines.size()), firstLine + visibleLines);
  const float textOffsetY = (kLineHeight - kFontSize) * 0.5f;

  panel.Draw(_x, _y, _width, _height, kBackground);
  panel.Draw(_x, _y, gutterWidth, _height, kGutterBackground);

  const TextPosition selectionStart = _SelectionStart();
  const TextPosition selectionEnd = _SelectionEnd();
  const bool hasSelection = _HasSelection();
  std::vector<uint8_t> tokens;

  for (int line = firstLine; line < lastLine; ++line) {
    const float rowY = _y + kTextPad * 0.5f + static_cast<float>(line - firstLine) * kLineHeight;
    const std::string& text = _lines[static_cast<size_t>(line)];

    if (line == _caret.line && !hasSelection) {
      panel.Draw(_x + gutterWidth, rowY, _width - gutterWidth, kLineHeight, kCurrentLine);
    }

    // Selection, clipped to the visible columns.
    if (hasSelection && line >= selectionStart.line && line <= selectionEnd.line) {
      const int fromVisual = line == selectionStart.line ? _VisualColumn(line, selectionStart.column) : 0;
      int toVisual = line == selectionEnd.line ? _VisualColumn(line, selectionEnd.column) :
                                                 _VisualColumn(line, static_cast<int>(text.size())) + 1;
      const int clippedFrom = std::max(fromVisual, _scrollColumn);
      const int clippedTo = std::min(toVisual, _scrollColumn + visibleColumns);
      if (clippedTo > clippedFrom) {
        panel.Draw(textLeft + static_cast<float>(clippedFrom - _scrollColumn) * _charWidth,
                   rowY,
                   static_cast<float>(clippedTo - clippedFrom) * _charWidth,
                   kLineHeight,
                   kSelection);
      }
    }

    // Line number, right-aligned in the gutter.
    const std::string number = std::to_string(line + 1);
    panel.DrawText(number,
                   _x + gutterWidth - kGutterPad - static_cast<float>(number.size()) * _charWidth,
                   rowY + textOffsetY,
                   kFontSize,
                   line == _caret.line ? kGutterTextActive : kGutterText,
                   render::Font::Mono);

    // Runs of visible characters of one token kind, split at tabs, clipped to the visible columns.
    uint8_t state = _lineStartStates[static_cast<size_t>(line)];
    Tokenize(text, state, tokens);
    const int lastVisible = _scrollColumn + visibleColumns;
    std::string run;
    int runVisual = 0;
    uint8_t runToken = Plain;
    const auto flushRun = [&] {
      if (!run.empty()) {
        panel.DrawText(run,
                       textLeft + static_cast<float>(runVisual - _scrollColumn) * _charWidth,
                       rowY + textOffsetY,
                       kFontSize,
                       kTokenColors[runToken],
                       render::Font::Mono);
        run.clear();
      }
    };
    int visual = 0;
    for (size_t index = 0; index < text.size() && visual < lastVisible;) {
      const size_t next = NextCodepoint(text, index);
      const int nextVisual = NextVisual(text, index, visual);
      const bool tab = text[index] == '\t';
      if (tab || visual < _scrollColumn || tokens[index] != runToken) {
        flushRun();
      }
      if (!tab && visual >= _scrollColumn) {
        if (run.empty()) {
          runVisual = visual;
          runToken = tokens[index];
        }
        run.append(text, index, next - index);
      }
      visual = nextVisual;
      index = next;
    }
    flushRun();

    // Caret.
    if (_focused && line == _caret.line && std::fmod(_time - _blinkStart, 1.0) < 0.6) {
      const int caretVisual = _VisualColumn(line, _caret.column);
      if (caretVisual >= _scrollColumn && caretVisual <= _scrollColumn + visibleColumns) {
        panel.Draw(textLeft + static_cast<float>(caretVisual - _scrollColumn) * _charWidth - 1.0f,
                   rowY + 2.0f,
                   2.0f,
                   kLineHeight - 4.0f,
                   kCaret);
      }
    }
  }

  if (_focused) {
    panel.Draw(_x, _y, _width, 1.0f, kFocusBorder);
    panel.Draw(_x, _y + _height - 1.0f, _width, 1.0f, kFocusBorder);
    panel.Draw(_x, _y, 1.0f, _height, kFocusBorder);
    panel.Draw(_x + _width - 1.0f, _y, 1.0f, _height, kFocusBorder);
  }
}

void CodeEditor::OnTick(double deltaSeconds)
{
  _time += deltaSeconds;
}

// ---------------------------------------------------------------------------------------------------
// Input
// ---------------------------------------------------------------------------------------------------

bool CodeEditor::OnCursorPos(float x, float y)
{
  _pointerX = x;
  _pointerY = y;
  if (!_dragging) {
    return false;
  }

  // Dragging past the edges scrolls.
  if (y < _y) {
    _scrollLine = std::max(0, _scrollLine - 1);
  }
  else if (y > _y + _height) {
    _scrollLine = std::min(static_cast<int>(_lines.size()) - 1, _scrollLine + 1);
  }
  const TextPosition position = _PositionAt(x, y);
  _caret = position;
  _preferredVisualColumn = _VisualColumn(_caret.line, _caret.column);
  _caretVisibleRequest = true;
  _blinkStart = _time;
  return true;
}

bool CodeEditor::OnMouseButton(int button, int action, int mods)
{
  if (button != GLFW_MOUSE_BUTTON_LEFT) {
    return false;
  }

  if (action == GLFW_RELEASE) {
    const bool wasDragging = _dragging;
    _dragging = false;
    return wasDragging;
  }

  if (action != GLFW_PRESS || !Contains(_pointerX, _pointerY)) {
    return false;
  }

  _FinishEdit();
  const TextPosition position = _PositionAt(_pointerX, _pointerY);
  const double now = glfwGetTime();
  const bool doubleClick = now - _lastClickTime < kDoubleClickSeconds && position == _lastClickPosition;
  _lastClickTime = doubleClick ? -1.0 : now;
  _lastClickPosition = position;

  if (doubleClick) {
    TextPosition wordEnd;
    const TextPosition wordStart = _WordAt(position, wordEnd);
    _anchor = wordStart;
    _caret = wordEnd;
    _dragging = false;
  }
  else {
    _MoveCaret(position, (mods & GLFW_MOD_SHIFT) != 0);
    _dragging = true;
  }
  _blinkStart = _time;
  return true;
}

bool CodeEditor::OnScroll(double yoffset)
{
  _scrollLine -= static_cast<int>(std::round(yoffset * kScrollLines));
  _ClampScroll();
  return true;
}

bool CodeEditor::OnKey(int key, int action, int mods)
{
  if (action != GLFW_PRESS && action != GLFW_REPEAT) {
    return false;
  }
  const bool ctrl = (mods & GLFW_MOD_CONTROL) != 0;
  const bool shift = (mods & GLFW_MOD_SHIFT) != 0;
  _blinkStart = _time;

  switch (key) {
    case GLFW_KEY_LEFT:
      _FinishEdit();
      if (_HasSelection() && !shift) {
        _MoveCaret(_SelectionStart(), false);
      }
      else {
        _MoveCaret(_PreviousPosition(_caret, ctrl), shift);
      }
      return true;
    case GLFW_KEY_RIGHT:
      _FinishEdit();
      if (_HasSelection() && !shift) {
        _MoveCaret(_SelectionEnd(), false);
      }
      else {
        _MoveCaret(_NextPosition(_caret, ctrl), shift);
      }
      return true;
    case GLFW_KEY_UP:
      _FinishEdit();
      _MoveVertical(-1, shift);
      return true;
    case GLFW_KEY_DOWN:
      _FinishEdit();
      _MoveVertical(1, shift);
      return true;
    case GLFW_KEY_PAGE_UP:
      _FinishEdit();
      _MoveVertical(-_VisibleLineCount(), shift);
      return true;
    case GLFW_KEY_PAGE_DOWN:
      _FinishEdit();
      _MoveVertical(_VisibleLineCount(), shift);
      return true;
    case GLFW_KEY_HOME: {
      _FinishEdit();
      if (ctrl) {
        _MoveCaret({0, 0}, shift);
        return true;
      }
      // Smart home: first non-blank character, then column 0.
      const int indent = LeadingSpaces(_lines[static_cast<size_t>(_caret.line)]);
      _MoveCaret({_caret.line, _caret.column == indent ? 0 : indent}, shift);
      return true;
    }
    case GLFW_KEY_END:
      _FinishEdit();
      if (ctrl) {
        const int last = static_cast<int>(_lines.size()) - 1;
        _MoveCaret({last, static_cast<int>(_lines.back().size())}, shift);
      }
      else {
        _MoveCaret({_caret.line, static_cast<int>(_lines[static_cast<size_t>(_caret.line)].size())}, shift);
      }
      return true;
    case GLFW_KEY_BACKSPACE:
      _Backspace(ctrl);
      return true;
    case GLFW_KEY_DELETE:
      _DeleteForward(ctrl);
      return true;
    case GLFW_KEY_ENTER:
    case GLFW_KEY_KP_ENTER:
      if (ctrl) {
        return false;  // Ctrl+Enter is the owner's (run script)
      }
      _NewLine();
      return true;
    case GLFW_KEY_TAB:
      if (shift) {
        _IndentLines(true);
      }
      else if (_HasSelection() && _SelectionStart().line != _SelectionEnd().line) {
        _IndentLines(false);
      }
      else {
        _InsertTab();
      }
      return true;
    case GLFW_KEY_ESCAPE:
      if (_HasSelection()) {
        _anchor = _caret;
        return true;
      }
      return false;
    default:
      break;
  }

  if (!ctrl) {
    return false;
  }

  if (IsLayoutKey(key, 'a', GLFW_KEY_A)) {
    _SelectAll();
    return true;
  }
  if (IsLayoutKey(key, 'c', GLFW_KEY_C)) {
    _Copy(false);
    return true;
  }
  if (IsLayoutKey(key, 'x', GLFW_KEY_X)) {
    _Copy(true);
    return true;
  }
  if (IsLayoutKey(key, 'v', GLFW_KEY_V)) {
    _Paste();
    return true;
  }
  if (IsLayoutKey(key, 'z', GLFW_KEY_Z)) {
    if (shift) {
      _Redo();
    }
    else {
      _Undo();
    }
    return true;
  }
  if (IsLayoutKey(key, 'y', GLFW_KEY_Y)) {
    _Redo();
    return true;
  }
  if (key == GLFW_KEY_SLASH || key == GLFW_KEY_KP_DIVIDE) {
    _ToggleComment();
    return true;
  }
  return false;
}

bool CodeEditor::OnChar(unsigned int codepoint)
{
  // Control characters (C0, DEL, C1) and surrogates are not text.
  if (codepoint < 32 || (codepoint >= 0x7F && codepoint <= 0x9F) || (codepoint >= 0xD800 && codepoint <= 0xDFFF) ||
      codepoint > 0x10FFFF) {
    return false;
  }
  _BeginEdit(codepoint == ' ' ? EditKind::Other : EditKind::Typing);
  _DeleteSelection();
  std::string encoded;
  text::AppendUtf8(encoded, static_cast<char32_t>(codepoint));
  _InsertText(encoded);
  _blinkStart = _time;
  return true;
}

// ---------------------------------------------------------------------------------------------------
// Caret movement
// ---------------------------------------------------------------------------------------------------

TextPosition CodeEditor::_Clamp(TextPosition position) const
{
  position.line = std::clamp(position.line, 0, static_cast<int>(_lines.size()) - 1);
  position.column = std::clamp(position.column, 0, static_cast<int>(_lines[static_cast<size_t>(position.line)].size()));
  return position;
}

void CodeEditor::_MoveCaret(TextPosition position, bool extendSelection)
{
  _caret = _Clamp(position);
  if (!extendSelection) {
    _anchor = _caret;
  }
  _preferredVisualColumn = _VisualColumn(_caret.line, _caret.column);
  _caretVisibleRequest = true;
}

void CodeEditor::_MoveVertical(int lineDelta, bool extendSelection)
{
  if (!extendSelection && _HasSelection()) {
    _caret = lineDelta < 0 ? _SelectionStart() : _SelectionEnd();
  }
  const int line = std::clamp(_caret.line + lineDelta, 0, static_cast<int>(_lines.size()) - 1);
  int column = 0;
  if (line == _caret.line && lineDelta < 0) {
    column = 0;  // already on the first line
  }
  else if (line == _caret.line && lineDelta > 0) {
    column = static_cast<int>(_lines[static_cast<size_t>(line)].size());
  }
  else {
    column = _ColumnFromVisual(line, _preferredVisualColumn);
  }
  const int preferred = _preferredVisualColumn;
  _MoveCaret({line, column}, extendSelection);
  _preferredVisualColumn = preferred;
}

TextPosition CodeEditor::_PreviousPosition(TextPosition position, bool word) const
{
  if (position.column == 0) {
    return position.line > 0 ? TextPosition{position.line - 1, static_cast<int>(_lines[static_cast<size_t>(position.line - 1)].size())} :
                               position;
  }
  const std::string& text = _lines[static_cast<size_t>(position.line)];
  int column = position.column;
  if (word) {
    while (column > 0 && std::isspace(static_cast<unsigned char>(text[static_cast<size_t>(column - 1)])) != 0) {
      --column;
    }
    if (column > 0 && IsWordChar(text[static_cast<size_t>(column - 1)])) {
      while (column > 0 && IsWordChar(text[static_cast<size_t>(column - 1)])) {
        --column;
      }
    }
    else if (column > 0) {
      --column;
    }
  }
  else {
    --column;
    while (column > 0 && IsContinuationByte(text[static_cast<size_t>(column)])) {
      --column;
    }
  }
  return {position.line, column};
}

TextPosition CodeEditor::_NextPosition(TextPosition position, bool word) const
{
  const std::string& text = _lines[static_cast<size_t>(position.line)];
  const int size = static_cast<int>(text.size());
  if (position.column >= size) {
    return position.line + 1 < static_cast<int>(_lines.size()) ? TextPosition{position.line + 1, 0} : position;
  }
  int column = position.column;
  if (word) {
    if (IsWordChar(text[static_cast<size_t>(column)])) {
      while (column < size && IsWordChar(text[static_cast<size_t>(column)])) {
        ++column;
      }
    }
    else if (std::isspace(static_cast<unsigned char>(text[static_cast<size_t>(column)])) == 0) {
      ++column;
    }
    while (column < size && std::isspace(static_cast<unsigned char>(text[static_cast<size_t>(column)])) != 0) {
      ++column;
    }
  }
  else {
    ++column;
    while (column < size && IsContinuationByte(text[static_cast<size_t>(column)])) {
      ++column;
    }
  }
  return {position.line, column};
}

TextPosition CodeEditor::_WordAt(TextPosition position, TextPosition& wordEnd) const
{
  const std::string& text = _lines[static_cast<size_t>(position.line)];
  int start = position.column;
  int end = position.column;
  while (start > 0 && IsWordChar(text[static_cast<size_t>(start - 1)])) {
    --start;
  }
  while (end < static_cast<int>(text.size()) && IsWordChar(text[static_cast<size_t>(end)])) {
    ++end;
  }
  wordEnd = {position.line, end};
  return {position.line, start};
}

void CodeEditor::_SelectAll()
{
  _FinishEdit();
  _anchor = {0, 0};
  _caret = {static_cast<int>(_lines.size()) - 1, static_cast<int>(_lines.back().size())};
  _caretVisibleRequest = true;
}

std::string CodeEditor::_TextInRange(TextPosition from, TextPosition to) const
{
  from = _Clamp(from);
  to = _Clamp(to);
  if (to < from) {
    std::swap(from, to);
  }
  if (from.line == to.line) {
    return _lines[static_cast<size_t>(from.line)].substr(static_cast<size_t>(from.column),
                                                          static_cast<size_t>(to.column - from.column));
  }
  std::string text = _lines[static_cast<size_t>(from.line)].substr(static_cast<size_t>(from.column));
  for (int line = from.line + 1; line < to.line; ++line) {
    text += '\n';
    text += _lines[static_cast<size_t>(line)];
  }
  text += '\n';
  text += _lines[static_cast<size_t>(to.line)].substr(0, static_cast<size_t>(to.column));
  return text;
}

// ---------------------------------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------------------------------

void CodeEditor::_BeginEdit(EditKind kind)
{
  const double now = _time;
  const bool merge = _editOpen && kind != EditKind::Other && kind == _lastEditKind &&
                     now - _lastEditTime < kUndoMergeSeconds && !_HasSelection();
  if (!merge) {
    _undo.push_back(Snapshot{_lines, _caret, _anchor, _version});
    if (_undo.size() > kMaxUndo) {
      _undo.erase(_undo.begin());
    }
  }
  _redo.clear();
  _lastEditKind = kind;
  _lastEditTime = now;
  _editOpen = kind != EditKind::Other;
  _version = _nextVersion++;
}

void CodeEditor::_FinishEdit()
{
  _editOpen = false;
  _lastEditKind = EditKind::Other;
}

void CodeEditor::_InsertText(std::string_view text)
{
  std::string& line = _lines[static_cast<size_t>(_caret.line)];
  const std::string tail = line.substr(static_cast<size_t>(_caret.column));
  line.erase(static_cast<size_t>(_caret.column));

  size_t start = 0;
  int lineIndex = _caret.line;
  for (;;) {
    const size_t end = text.find('\n', start);
    std::string_view piece = text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
    if (!piece.empty() && piece.back() == '\r') {
      piece.remove_suffix(1);
    }
    _lines[static_cast<size_t>(lineIndex)] += piece;
    if (end == std::string_view::npos) {
      break;
    }
    ++lineIndex;
    _lines.insert(_lines.begin() + lineIndex, std::string());
    start = end + 1;
  }

  _caret = {lineIndex, static_cast<int>(_lines[static_cast<size_t>(lineIndex)].size())};
  _lines[static_cast<size_t>(lineIndex)] += tail;
  _anchor = _caret;
  _preferredVisualColumn = _VisualColumn(_caret.line, _caret.column);
  _caretVisibleRequest = true;
}

void CodeEditor::_DeleteRange(TextPosition from, TextPosition to)
{
  from = _Clamp(from);
  to = _Clamp(to);
  if (to < from) {
    std::swap(from, to);
  }
  if (from == to) {
    return;
  }
  std::string& first = _lines[static_cast<size_t>(from.line)];
  const std::string tail = _lines[static_cast<size_t>(to.line)].substr(static_cast<size_t>(to.column));
  first.erase(static_cast<size_t>(from.column));
  first += tail;
  _lines.erase(_lines.begin() + from.line + 1, _lines.begin() + to.line + 1);
  _caret = from;
  _anchor = from;
  _preferredVisualColumn = _VisualColumn(_caret.line, _caret.column);
  _caretVisibleRequest = true;
}

bool CodeEditor::_DeleteSelection()
{
  if (!_HasSelection()) {
    return false;
  }
  _DeleteRange(_SelectionStart(), _SelectionEnd());
  return true;
}

void CodeEditor::_Backspace(bool word)
{
  if (_HasSelection()) {
    _BeginEdit(EditKind::Other);
    _DeleteSelection();
    return;
  }
  if (_caret == TextPosition{0, 0}) {
    return;
  }
  _BeginEdit(EditKind::Deleting);

  const std::string& line = _lines[static_cast<size_t>(_caret.line)];
  // In leading spaces, remove up to the previous indentation stop.
  if (!word && _caret.column > 0 && LeadingSpaces(line) >= _caret.column &&
      line.find('\t') == std::string::npos) {
    const int target = ((_caret.column - 1) / kTabSize) * kTabSize;
    _DeleteRange({_caret.line, target}, _caret);
    return;
  }
  _DeleteRange(_PreviousPosition(_caret, word), _caret);
}

void CodeEditor::_DeleteForward(bool word)
{
  if (_HasSelection()) {
    _BeginEdit(EditKind::Other);
    _DeleteSelection();
    return;
  }
  const TextPosition next = _NextPosition(_caret, word);
  if (next == _caret) {
    return;
  }
  _BeginEdit(EditKind::Deleting);
  _DeleteRange(_caret, next);
}

void CodeEditor::_NewLine()
{
  _BeginEdit(EditKind::Other);
  _DeleteSelection();
  const std::string& line = _lines[static_cast<size_t>(_caret.line)];
  const int indentLength = std::min(LeadingSpaces(line), _caret.column);
  std::string indent = line.substr(0, static_cast<size_t>(indentLength));

  // One level deeper after a line ending in ':' (comments aside).
  std::string_view before = std::string_view(line).substr(0, static_cast<size_t>(_caret.column));
  if (const size_t hash = before.find('#'); hash != std::string_view::npos) {
    before = before.substr(0, hash);
  }
  while (!before.empty() && std::isspace(static_cast<unsigned char>(before.back())) != 0) {
    before.remove_suffix(1);
  }
  if (!before.empty() && before.back() == ':') {
    indent += std::string(kTabSize, ' ');
  }
  _InsertText("\n" + indent);
  _FinishEdit();
}

void CodeEditor::_InsertTab()
{
  _BeginEdit(EditKind::Other);
  _DeleteSelection();
  const int visual = _VisualColumn(_caret.line, _caret.column);
  const int spaces = kTabSize - visual % kTabSize;
  _InsertText(std::string(static_cast<size_t>(spaces), ' '));
  _FinishEdit();
}

void CodeEditor::_IndentLines(bool dedent)
{
  _BeginEdit(EditKind::Other);
  const TextPosition start = _SelectionStart();
  TextPosition end = _SelectionEnd();
  int lastLine = end.line;
  // A selection ending at column 0 does not include that line.
  if (end.column == 0 && end.line > start.line) {
    --lastLine;
  }

  auto shift = [&](TextPosition& position, int line, int delta) {
    if (position.line == line) {
      position.column = std::max(0, position.column + delta);
    }
  };

  for (int line = start.line; line <= lastLine; ++line) {
    std::string& text = _lines[static_cast<size_t>(line)];
    if (dedent) {
      int remove = 0;
      if (!text.empty() && text[0] == '\t') {
        remove = 1;
      }
      else {
        while (remove < kTabSize && remove < static_cast<int>(text.size()) && text[static_cast<size_t>(remove)] == ' ') {
          ++remove;
        }
      }
      text.erase(0, static_cast<size_t>(remove));
      shift(_caret, line, -remove);
      shift(_anchor, line, -remove);
    }
    else if (!text.empty()) {
      text.insert(0, static_cast<size_t>(kTabSize), ' ');
      shift(_caret, line, kTabSize);
      shift(_anchor, line, kTabSize);
    }
  }
  _caret = _Clamp(_caret);
  _anchor = _Clamp(_anchor);
  _caretVisibleRequest = true;
  _FinishEdit();
}

void CodeEditor::_ToggleComment()
{
  _BeginEdit(EditKind::Other);
  const TextPosition start = _SelectionStart();
  const TextPosition end = _SelectionEnd();
  int lastLine = end.line;
  if (end.column == 0 && end.line > start.line) {
    --lastLine;
  }

  // Comment all lines unless every non-blank line already is.
  bool allCommented = true;
  int minIndent = INT32_MAX;
  for (int line = start.line; line <= lastLine; ++line) {
    const std::string& text = _lines[static_cast<size_t>(line)];
    const int indent = LeadingSpaces(text);
    if (indent == static_cast<int>(text.size())) {
      continue;
    }
    minIndent = std::min(minIndent, indent);
    if (text[static_cast<size_t>(indent)] != '#') {
      allCommented = false;
    }
  }
  if (minIndent == INT32_MAX) {
    _FinishEdit();
    return;
  }

  for (int line = start.line; line <= lastLine; ++line) {
    std::string& text = _lines[static_cast<size_t>(line)];
    const int indent = LeadingSpaces(text);
    if (indent == static_cast<int>(text.size())) {
      continue;
    }
    int delta = 0;
    int at = indent;
    if (allCommented) {
      const int remove = (indent + 1 < static_cast<int>(text.size()) && text[static_cast<size_t>(indent + 1)] == ' ') ? 2 : 1;
      text.erase(static_cast<size_t>(indent), static_cast<size_t>(remove));
      delta = -remove;
    }
    else {
      at = minIndent;
      text.insert(static_cast<size_t>(minIndent), "# ");
      delta = 2;
    }
    for (TextPosition* position : {&_caret, &_anchor}) {
      if (position->line == line && position->column >= at) {
        position->column = std::max(at, position->column + delta);
      }
    }
  }
  _caret = _Clamp(_caret);
  _anchor = _Clamp(_anchor);
  _FinishEdit();
}

void CodeEditor::_Undo()
{
  _FinishEdit();
  if (_undo.empty()) {
    return;
  }
  _redo.push_back(Snapshot{_lines, _caret, _anchor, _version});
  Snapshot snapshot = std::move(_undo.back());
  _undo.pop_back();
  _lines = std::move(snapshot.lines);
  _caret = _Clamp(snapshot.caret);
  _anchor = _Clamp(snapshot.anchor);
  _version = snapshot.version;
  _caretVisibleRequest = true;
}

void CodeEditor::_Redo()
{
  _FinishEdit();
  if (_redo.empty()) {
    return;
  }
  _undo.push_back(Snapshot{_lines, _caret, _anchor, _version});
  Snapshot snapshot = std::move(_redo.back());
  _redo.pop_back();
  _lines = std::move(snapshot.lines);
  _caret = _Clamp(snapshot.caret);
  _anchor = _Clamp(snapshot.anchor);
  _version = snapshot.version;
  _caretVisibleRequest = true;
}

void CodeEditor::_Copy(bool cut)
{
  _FinishEdit();
  // Without a selection, copy/cut the whole line (like most code editors).
  if (!_HasSelection()) {
    SetClipboardText(_lines[static_cast<size_t>(_caret.line)] + "\n");
    if (cut) {
      _BeginEdit(EditKind::Other);
      if (_lines.size() > 1) {
        const int line = _caret.line;
        _lines.erase(_lines.begin() + line);
        _caret = _Clamp({line, 0});
        _anchor = _caret;
      }
      else {
        _lines[0].clear();
        _caret = _anchor = {0, 0};
      }
      _caretVisibleRequest = true;
      _FinishEdit();
    }
    return;
  }
  SetClipboardText(_TextInRange(_SelectionStart(), _SelectionEnd()));
  if (cut) {
    _BeginEdit(EditKind::Other);
    _DeleteSelection();
    _FinishEdit();
  }
}

void CodeEditor::_Paste()
{
  const std::string text = GetClipboardText();
  if (text.empty()) {
    return;
  }
  _BeginEdit(EditKind::Other);
  _DeleteSelection();
  _InsertText(text);
  _FinishEdit();
}

}  // namespace wolfi::ui::functions
