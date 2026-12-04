#include "app/page/dialog_dropdown.h"

#include "app/page/page_context.h"
#include "platform/desktop_integration.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/style.h"
#include "wayland/popup_surface.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

DialogDropdown::DialogDropdown(PageContext& page, WaylandConnection& connection, RenderContext& renderer)
    : m_page(page), m_connection(connection), m_renderer(renderer) {}

DialogDropdown::~DialogDropdown() = default;

bool DialogDropdown::key(const KeyboardEvent& event) {
  if (!isSelectDropdownOpen()) {
    return false;
  }
  m_dropdown->onKeyboardEvent(event);
  return true;
}

bool DialogDropdown::pointer(const PointerEvent& event) {
  if (!isSelectDropdownOpen()) {
    return false;
  }
  if (event.surface == m_dropdown->wlSurface()) {
    (void)m_dropdown->onPointerEvent(event);
    return true;
  }
  if (event.type == PointerEvent::Type::Button && event.pressed) {
    // Like a native select: a press outside only closes the dropdown.
    m_dropdown->close();
    return true;
  }
  return false;
}

bool DialogDropdown::owns(const wl_surface* surface) const {
  return isSelectDropdownOpen() && m_dropdown->wlSurface() == surface;
}

void DialogDropdown::reset() {
  if (m_dropdown) {
    m_dropdown->close();
    m_dropdown.reset();
  }
  m_dialogLifetime.reset();
}

void DialogDropdown::openSelectDropdown(const DropdownRequest& request, DropdownCallbacks callbacks) {
  auto* dialog = m_page.popupSurface();
  if (!dialog) {
    if (callbacks.onDismiss) {
      callbacks.onDismiss();
    }
    return;
  }
  if (!m_dropdown) {
    m_dropdown = std::make_unique<ContextMenuPopup>(m_connection, m_renderer);
  }
  if (!m_dialogLifetime) {
    m_dialogLifetime = std::make_shared<int>(0);
  }
  // Close first so a previously open dropdown delivers its dismiss to its own owner before the
  // callbacks are rebound to the new one.
  m_dropdown->close();

  std::vector<ContextMenuControlEntry> entries;
  entries.reserve(request.options.size());
  for (std::size_t i = 0; i < request.options.size(); ++i) {
    entries.push_back(
        ContextMenuControlEntry{
            .id = static_cast<std::int32_t>(i),
            .label = request.options[i],
            .checkmark = true,
            .toggleState = i == request.selectedIndex ? 1 : 0,
            .indicatorColor = i < request.indicatorColors.size() ? std::optional<ColorSpec>(request.indicatorColors[i])
                                                                 : std::nullopt,
            .swatchPreview =
                i < request.optionSwatchPreviews.size() ? request.optionSwatchPreviews[i] : ColorSwatchPreview{},
        }
    );
  }

  const std::weak_ptr<int> lifetime = m_dialogLifetime;
  m_dropdown->setOnActivate(
      [lifetime, select = std::move(callbacks.onSelect)](const ContextMenuControlEntry& entry) {
        if (!lifetime.expired() && select) {
          select(static_cast<std::size_t>(std::max<std::int32_t>(0, entry.id)));
        }
      }
  );
  m_dropdown->setOnDismissed([lifetime, dismiss = std::move(callbacks.onDismiss)] {
    if (!lifetime.expired() && dismiss) {
      dismiss();
    }
  });

  // The menu row font is kMenuFontSize == fontSizeCaption, so scaling by fontSize/fontSizeCaption
  // renders options at exactly the requested (pre-scaled) font size, with row metrics to match.
  const float contentScale = request.fontSize > 0.0F ? request.fontSize / Style::fontSizeCaption : 1.0F;

  m_dropdown->open(
      ContextMenuPopupRequest{
          .entries = std::move(entries),
          .minMenuWidth = request.menuWidth,
          .maxMenuWidth = std::max(request.menuWidth, request.maxMenuWidth),
          .contentScale = contentScale,
          .maxVisible = std::max<std::size_t>(1, request.maxVisibleOptions),
          .initialHighlight = request.selectedIndex,
          .anchor =
              PopupAnchorRect{
                  .x = request.anchorX,
                  .y = request.anchorY,
                  .width = request.anchorWidth,
                  .height = request.anchorHeight,
              },
          // The dialog is grabbing, so the dropdown may grab above it. The parent surface is passed only for
          // pointer-capture mapping (scrollbar drags).
          .parent =
              PopupSurfaceParent{
                  .attach = {},
                  .xdgSurface = dialog->xdgSurface(),
                  .output = m_connection.outputForSurface(m_page.surface().wlSurface()),
                  .keyboardGrab = {},
              },
          .pointerParentSurface = dialog->wlSurface(),
          // Select opens on button release, so use the last press serial: Mutter rejects release serials for grabs.
          .inputSerial = m_page.popupSerial(),
      }
  );
}

void DialogDropdown::closeSelectDropdown() {
  if (m_dropdown) {
    m_dropdown->close();
  }
}

bool DialogDropdown::isSelectDropdownOpen() const { return m_dropdown && m_dropdown->isOpen(); }
