#include "app/page/shortcuts_controller.h"

#include "app/page/active_popup.h"
#include "app/page/page_context.h"
#include "browser/action_registry.h"
#include "config/keybinds.h"
#include "config/settings.h"
#include "i18n/i18n.h"
#include "ui/browser/action_shortcuts.h"
#include "ui/builders.h"
#include "ui/controls/scroll_view.h"
#include "ui/dialogs/dialog_chrome.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/popup_surface.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
  using Shortcut = std::pair<std::string, std::string>;
  using K = luciole::KeybindCommand;

  std::string joinShortcuts(std::initializer_list<K> commands, std::string_view separator) {
    std::string label;
    for (const auto command : commands) {
      const std::string part = luciole::keybindShortcutLabel(command);
      if (part.empty()) {
        continue;
      }
      if (!label.empty()) {
        label += separator;
      }
      label += part;
    }
    return label;
  }

  std::vector<Shortcut> fileShortcuts(bool singleWindow) {
    return {
        {i18n::tr("app.shortcuts-controller.move-cursor"), joinShortcuts({K::MoveUp, K::MoveDown}, " / ")},
        {i18n::tr("app.shortcuts-controller.enter-folder-list-columns"), luciole::keybindShortcutLabel(K::MoveRight)},
        {i18n::tr("app.shortcuts-controller.parent-folder-list-columns"), luciole::keybindShortcutLabel(K::MoveLeft)},
        {i18n::tr("app.shortcuts-controller.parent-folder"), luciole::keybindShortcutLabel(K::ParentFolder)},
        {i18n::tr("app.shortcuts-controller.open-folder-in-new-tab"), luciole::keybindShortcutLabel(K::OpenInNewTab)},
        {i18n::tr("app.shortcuts-controller.open-folder-in-new-tab-opposite"),
         luciole::keybindShortcutLabel(K::OpenInNewTabBackground)},
        {i18n::tr("app.shortcuts-controller.open-folder-in-other-pane"),
         luciole::keybindShortcutLabel(K::OpenInOtherPane)},
        {singleWindow ? i18n::tr("app.shortcuts-controller.open-folder-in-new-tab")
                      : i18n::tr("app.shortcuts-controller.open-folder-in-new-window"),
         luciole::keybindShortcutLabel(K::OpenInNewWindow)},
        {i18n::tr("app.shortcuts-controller.first-last-item"), joinShortcuts({K::MoveFirst, K::MoveLast}, " / ")},
        {i18n::tr("app.shortcuts-controller.previous-next-page"),
         joinShortcuts({K::MovePageUp, K::MovePageDown}, " / ")},
        {i18n::tr("app.shortcuts-controller.extend-selection"), i18n::tr("app.shortcuts-controller.shift-arrow-keys")},
        {i18n::tr("app.shortcuts-controller.move-cursor-without-selecting"),
         i18n::tr("app.shortcuts-controller.ctrl-arrow-keys")},
        {i18n::tr("app.shortcuts-controller.select-or-unselect-item-under-cursor"),
         luciole::keybindShortcutLabel(K::ToggleSelection)},
        {i18n::tr("app.shortcuts-controller.item-menu"), luciole::keybindShortcutLabel(K::ContextMenu)},
        {i18n::tr("app.shortcuts-controller.return-to-file-list"), luciole::keybindShortcutLabel(K::Cancel)},
        {i18n::tr("app.shortcuts-controller.clear-selection"), luciole::keybindShortcutLabel(K::ClearSelection)},
        {i18n::tr("app.shortcuts-controller.next-previous-control"),
         joinShortcuts({K::FocusNext, K::FocusPrevious}, " / ")},
        {i18n::tr("app.shortcuts-controller.search-files"), luciole::keybindShortcutLabel(K::Search)},
        {i18n::tr("app.shortcuts-controller.icon-size"), joinShortcuts({K::ZoomIn, K::ZoomOut, K::ZoomReset}, " / ")},
    };
  }

  std::vector<Shortcut> windowShortcuts(bool singleWindow) {
    return {
        {singleWindow ? i18n::tr("app.shortcuts-controller.new-tab")
                      : i18n::tr("app.shortcuts-controller.new-tab-new-window"),
         joinShortcuts({K::NewTab, K::NewWindow}, " / ")},
        {i18n::tr("app.shortcuts-controller.duplicate-tab-reopen-closed-tab"),
         joinShortcuts({K::DuplicateTab, K::ReopenTab}, " / ")},
        {i18n::tr("app.shortcuts-controller.close-tab-close-focused-split-pane"),
         joinShortcuts({K::CloseTab, K::ClosePane}, " / ")},
        {i18n::tr("app.shortcuts-controller.quit-close-window"), joinShortcuts({K::Quit, K::CloseWindow}, " / ")},
        {i18n::tr("app.shortcuts-controller.next-previous-tab"), joinShortcuts({K::NextTab, K::PreviousTab}, " / ")},
        {i18n::tr("app.shortcuts-controller.go-to-tab-9-last"),
         joinShortcuts(
             {K::SelectTab1, K::SelectTab2, K::SelectTab3, K::SelectTab4, K::SelectTab5, K::SelectTab6, K::SelectTab7,
              K::SelectTab8, K::SelectTab9},
             " … "
         )},
        {i18n::tr("app.shortcuts-controller.toggle-split-switch-pane"),
         joinShortcuts({K::SplitView, K::SwitchArea}, " / ")},
        {i18n::tr("app.shortcuts-controller.full-screen"), luciole::keybindShortcutLabel(K::Fullscreen)},
    };
  }

  class ShortcutRow final : public Flex {
  public:
    ShortcutRow(std::string_view text, std::string_view keys) {
      setAlign(FlexAlign::Start);
      setGap(Style::spaceMd);
      const auto literal = [](Label& label) { label.setUseMarkup(false); };
      addChild(
          ui::label(
              {.text = std::string(text),
               .fontSize = Style::fontSizeBody,
               .color = colorSpecFromRole(ColorRole::OnSurface),
               .maxLines = 2,
               .flexGrow = 1.0F,
               .configure = literal}
          )
      );
      addChild(
          ui::label(
              {.out = &m_bindings,
               .text = std::string(keys),
               .fontSize = Style::fontSizeCaption,
               .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
               .textAlign = TextAlign::End,
               .configure = literal}
          )
      );
    }

  protected:
    LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
      m_bindings->setMaxWidth(constraints.hasMaxWidth ? bindingWidthLimit(constraints.maxWidth) : 0.0F);
      return Flex::doMeasure(renderer, constraints);
    }

    void doArrange(Renderer& renderer, const LayoutRect& rect) override {
      m_bindings->setMaxWidth(bindingWidthLimit(rect.width));
      Flex::doArrange(renderer, rect);
    }

  private:
    static float bindingWidthLimit(float rowWidth) {
      // Leave room for the description when bindings need to wrap.
      return std::max(1.0F, std::floor((rowWidth - Style::spaceMd) * 2.0F / 3.0F));
    }

    Label* m_bindings = nullptr;
  };
} // namespace

ShortcutsController::ShortcutsController(PageContext& page) : m_page(page) {}

void ShortcutsController::open() {
  ScrollView* scroll = nullptr;
  auto body = ui::scrollView(
      {.out = &scroll, .viewportPaddingH = 0.0F, .viewportPaddingV = 0.0F, .fillWidth = true, .flexGrow = 1.0F}
  );
  auto* content = body->content();
  content->setAlign(FlexAlign::Stretch);
  content->setGap(Style::spaceSm);
  const auto heading = [&](std::string_view text) {
    content->addChild(
        ui::label(
            {.text = std::string(text),
             .fontSize = Style::fontSizeBody,
             .fontWeight = FontWeight::SemiBold,
             .configure = [](Label& label) { label.setUseMarkup(false); }}
        )
    );
  };
  const auto row = [&](std::string_view text, std::string_view keys) {
    if (keys.empty()) {
      return;
    }
    content->addChild(std::make_unique<ShortcutRow>(text, keys));
  };
  const bool singleWindow = m_page.settings().singleWindow;
  heading(i18n::tr("app.shortcuts-controller.files-and-folders"));
  for (const auto& [text, keys] : fileShortcuts(singleWindow)) {
    row(text, keys);
  }
  heading(i18n::tr("app.shortcuts-controller.tabs-and-windows"));
  for (const auto& [text, keys] : windowShortcuts(singleWindow)) {
    row(text, keys);
  }
  heading(i18n::tr("app.shortcuts-controller.commands"));
  std::array<bool, luciole::kKeybindCommandCount> listed{};
  for (const auto& definition : luciole::ActionRegistry::definitions()) {
    if (definition.keybind && std::exchange(listed[std::to_underlying(*definition.keybind)], true)) {
      continue;
    }
    const std::string keys = luciole::actionShortcutLabel(definition.action);
    if (!keys.empty()) {
      row(i18n::tr(definition.labelKey), keys);
    }
  }
  auto root = ui::column(
      {.align = FlexAlign::Stretch},
      luciole::dialogHeader(
          i18n::tr("app.shortcuts-controller.keyboard-shortcuts"), "keyboard", [this] { m_page.dismissPopup(); }
      ),
      std::move(body)
  );
  luciole::applyDialogStyle(*root);
  m_page.showDialog(std::move(root), DialogWidth::Medium, PopupDismiss::OutsideClick);
  if (m_page.popupSurface()) {
    m_page.activePopup().bind(ActivePopup::Kind::KeyboardShortcuts, [this] { m_scroll = nullptr; });
    m_scroll = scroll;
  }
}

bool ShortcutsController::key(const KeyboardEvent& event) {
  if (m_scroll == nullptr || !event.pressed || m_page.activePopup().kind() != ActivePopup::Kind::KeyboardShortcuts) {
    return false;
  }
  using K = luciole::KeybindCommand;
  const float page = m_scroll->contentViewportHeight() * 0.9F;
  if (luciole::keybindMatches(K::MoveUp, event.sym, event.modifiers)) {
    m_scroll->scrollBy(-Style::scrollWheelStep);
  } else if (luciole::keybindMatches(K::MoveDown, event.sym, event.modifiers)) {
    m_scroll->scrollBy(Style::scrollWheelStep);
  } else if (luciole::keybindMatches(K::MovePageUp, event.sym, event.modifiers)) {
    m_scroll->scrollBy(-page);
  } else if (luciole::keybindMatches(K::MovePageDown, event.sym, event.modifiers)) {
    m_scroll->scrollBy(page);
  } else if (luciole::keybindMatches(K::MoveFirst, event.sym, event.modifiers)) {
    m_scroll->setScrollOffset(0.0F);
  } else if (luciole::keybindMatches(K::MoveLast, event.sym, event.modifiers)) {
    m_scroll->setScrollOffset(m_scroll->maxScrollOffset());
  } else {
    return false;
  }
  m_page.popupSurface()->requestLayout();
  return true;
}
