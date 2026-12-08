#include "ui/KeyboardShortcuts.h"

namespace wolfi::ui {

const std::vector<ShortcutSection>& GetKeyboardShortcuts()
{
  static const std::vector<ShortcutSection> kShortcuts{
      {"General",
       {
           {"Undo", "Ctrl+Z"},
           {"Redo", "Ctrl+Shift+Z"},
           {"Copy selected prims", "Ctrl+C"},
           {"Paste prims", "Ctrl+V"},
           {"Save", "Ctrl+S"},
           {"Save as", "Ctrl+Shift+S"},
           {"Delete selected prims", "Delete"},
           {"Close menu, context menu or dialog", "Esc"},
           {"Search: next match", "Enter / Down"},
           {"Search: previous match", "Shift+Enter / Up"},
           {"Search: close", "Esc"},
       }},
      {"Viewport (Editor navigation)",
       {
           {"Reset camera to stage", "Home"},
           {"Frame selection (or whole stage)", "Numpad . or ."},
           {"Front / back view", "Numpad 1 / Ctrl+Numpad 1"},
           {"Right / left view", "Numpad 3 / Ctrl+Numpad 3"},
           {"Top / bottom view", "Numpad 7 / Ctrl+Numpad 7"},
           {"Toggle perspective / orthographic", "Numpad 5"},
           {"Zoom in / out", "Numpad + / Numpad - or Mouse Wheel"},
           {"Pan camera", "Shift+Middle-drag"},
           {"Rotate camera", "Middle-drag"},
           {"Toggle prim in selection", "Ctrl+Click"},
           {"Add box selection to selection", "Ctrl+Drag"},
       }},
      {"Viewport (Ego navigation)",
       {
           {"Move forward / back", "W / S"},
           {"Move left / right", "A / D"},
           {"Move up / down", "Space / C"},
           {"Move faster", "Hold Shift"},
           {"Release mouse cursor", "Esc"},
       }},
      {"Stage Graph / Material Graph",
       {
           {"Frame selected node (or whole graph)", "F"},
       }},
      {"Properties",
       {
           {"Toggle prim in selection", "Ctrl+Click"},
       }},
      {"Scripting",
       {
           {"Run script", "Ctrl+Enter"},
           {"New / open script", "Ctrl+N / Ctrl+O"},
           {"Save / save as", "Ctrl+S / Ctrl+Shift+S"},
           {"Undo / redo text edit (editor focused)", "Ctrl+Z / Ctrl+Shift+Z"},
           {"Copy / cut / paste", "Ctrl+C / Ctrl+X / Ctrl+V"},
           {"Indent / dedent", "Tab / Shift+Tab"},
           {"Toggle comment", "Ctrl+/"},
       }},
  };
  return kShortcuts;
}

}  // namespace wolfi::ui
