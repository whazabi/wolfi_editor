#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace wolfi::ui {
class Panel;
}  // namespace wolfi::ui

namespace wolfi::ui::functions {

// Position in the text: line index and byte offset within the line.
struct TextPosition {
  int line = 0;
  int column = 0;

  friend bool operator==(const TextPosition&, const TextPosition&) = default;
  friend auto operator<=>(const TextPosition&, const TextPosition&) = default;
};

// Multi-line source code editor drawn into a Panel with the monospace font: caret, selection, line numbers,
// Python syntax highlighting, its own text undo/redo and the system clipboard.
//
// Text is stored as UTF-8 lines without line terminators; positions are byte offsets that always lie on
// character boundaries, and every character takes one column (monospace). Tabs are kept and drawn with
// 4-column tab stops; typing Tab inserts spaces. Characters the font has no glyph for are drawn as '?'.
//
// All coordinates are panel-local content units. The owner forwards input only while the event concerns the
// editor (pointer inside, or editor focused for keys).
class CodeEditor {
 public:
  CodeEditor();

  void SetBounds(float x, float y, float width, float height);
  [[nodiscard]] bool Contains(float x, float y) const;

  // Replaces the whole text, clears the undo history and marks it unmodified.
  void SetText(std::string_view text);
  // Lines joined with '\n'.
  [[nodiscard]] std::string GetText() const;
  [[nodiscard]] bool IsModified() const { return _version != _savedVersion; }
  void MarkSaved() { _savedVersion = _version; }

  void SetFocused(bool focused);
  [[nodiscard]] bool IsFocused() const { return _focused; }
  [[nodiscard]] TextPosition GetCaret() const { return _caret; }
  [[nodiscard]] int GetLineCount() const { return static_cast<int>(_lines.size()); }

  void Draw(Panel& panel);
  void OnTick(double deltaSeconds);
  // Returns true when the event was used.
  bool OnCursorPos(float x, float y);
  bool OnMouseButton(int button, int action, int mods);
  bool OnScroll(double yoffset);
  bool OnKey(int key, int action, int mods);
  bool OnChar(unsigned int codepoint);

 private:
  enum class EditKind { Other, Typing, Deleting };

  struct Snapshot {
    std::vector<std::string> lines;
    TextPosition caret;
    TextPosition anchor;
    uint64_t version = 0;
  };

  // --- editing ---------------------------------------------------------------------------------
  void _BeginEdit(EditKind kind);
  void _FinishEdit();
  void _InsertText(std::string_view text);
  void _DeleteRange(TextPosition from, TextPosition to);
  bool _DeleteSelection();
  void _Backspace(bool word);
  void _DeleteForward(bool word);
  void _NewLine();
  void _InsertTab();
  void _IndentLines(bool dedent);
  void _ToggleComment();
  void _Undo();
  void _Redo();
  void _Copy(bool cut);
  void _Paste();

  // --- caret and selection ---------------------------------------------------------------------
  void _MoveCaret(TextPosition position, bool extendSelection);
  void _SelectAll();
  [[nodiscard]] bool _HasSelection() const { return _caret != _anchor; }
  [[nodiscard]] TextPosition _SelectionStart() const { return std::min(_caret, _anchor); }
  [[nodiscard]] TextPosition _SelectionEnd() const { return std::max(_caret, _anchor); }
  [[nodiscard]] std::string _TextInRange(TextPosition from, TextPosition to) const;
  [[nodiscard]] TextPosition _Clamp(TextPosition position) const;
  [[nodiscard]] TextPosition _PreviousPosition(TextPosition position, bool word) const;
  [[nodiscard]] TextPosition _NextPosition(TextPosition position, bool word) const;
  [[nodiscard]] TextPosition _WordAt(TextPosition position, TextPosition& wordEnd) const;
  void _MoveVertical(int lineDelta, bool extendSelection);

  // --- layout ----------------------------------------------------------------------------------
  [[nodiscard]] int _VisualColumn(int line, int column) const;
  [[nodiscard]] int _ColumnFromVisual(int line, int visualColumn) const;
  [[nodiscard]] float _GutterWidth() const;
  [[nodiscard]] float _TextLeft() const;
  [[nodiscard]] int _VisibleLineCount() const;
  [[nodiscard]] int _VisibleColumnCount() const;
  [[nodiscard]] TextPosition _PositionAt(float x, float y) const;
  void _EnsureCaretVisible();
  void _ClampScroll();
  void _UpdateLineStates();

  std::vector<std::string> _lines;
  TextPosition _caret;
  TextPosition _anchor;
  // Visual column Up/Down try to keep.
  int _preferredVisualColumn = 0;

  std::vector<Snapshot> _undo;
  std::vector<Snapshot> _redo;
  EditKind _lastEditKind = EditKind::Other;
  double _lastEditTime = -1.0;
  bool _editOpen = false;
  uint64_t _version = 0;
  uint64_t _savedVersion = 0;
  uint64_t _nextVersion = 1;

  // Syntax state at the start of each line (inside a triple-quoted string or not); rebuilt when the text
  // changes.
  std::vector<uint8_t> _lineStartStates;
  uint64_t _lineStatesVersion = UINT64_MAX;

  float _x = 0.0f;
  float _y = 0.0f;
  float _width = 0.0f;
  float _height = 0.0f;
  float _charWidth = 8.0f;
  int _scrollLine = 0;
  int _scrollColumn = 0;
  bool _caretVisibleRequest = false;

  bool _focused = false;
  bool _dragging = false;
  float _pointerX = -1.0f;
  float _pointerY = -1.0f;
  double _time = 0.0;
  double _blinkStart = 0.0;
  double _lastClickTime = -1.0;
  TextPosition _lastClickPosition;
};

}  // namespace wolfi::ui::functions
