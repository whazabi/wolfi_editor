#pragma once

#include "ui/ModalDialog.h"

namespace wolfi::ui {

// Help > Keyboard Shortcuts: the bindings from GetKeyboardShortcuts() as a scrollable table.
class ShortcutsDialog final : public ModalDialog {
 protected:
  [[nodiscard]] std::string_view _Title() const override;
  [[nodiscard]] float _PreferredWidth() const override;
  [[nodiscard]] float _ContentHeight() const override;
  [[nodiscard]] float _HeaderHeight() const override;
  void _DrawHeader(Panel& panel, const Bounds& header) const override;
  void _DrawBody(Panel& panel) const override;
};

// Help > About: application icon, name, version and copyright, scaled down to fit small windows.
class AboutDialog final : public ModalDialog {
 protected:
  [[nodiscard]] std::string_view _Title() const override;
  [[nodiscard]] float _PreferredWidth() const override;
  [[nodiscard]] float _ContentHeight() const override;
  [[nodiscard]] float _BottomPadding() const override;
  [[nodiscard]] bool _IsScrollable() const override
  {
    return false;
  }
  void _DrawBody(Panel& panel) const override;
};

}  // namespace wolfi::ui
