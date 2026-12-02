#include "ui/controls/preview_text.h"

#include "core/input/key_modifiers.h"
#include "core/text_clipboard.h"
#include "cursor-shape-v1-client-protocol.h"
#include "render/core/renderer.h"
#include "ui/controls/input.h"
#include "ui/controls/label.h"
#include "ui/style.h"

#include <algorithm>
#include <glib.h>
#include <xkbcommon/xkbcommon-keysyms.h>

PreviewText::PreviewText(std::function<void()> changeSelection) : m_changeSelection(std::move(changeSelection)) {
  auto label = std::make_unique<Label>();
  m_label = label.get();
  m_label->setFontSize(Style::fontSizeCaption);
  m_label->setFontFamily("monospace");
  addChild(std::move(label));
  setFocusable(true);
  setRetainsFocusOnPointerRelease(true);
  setAcceptedButtons(buttonMask(BTN_LEFT));
  setCursorShape(WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT);
  setOnPress([this](const PointerData& pointer) {
    const auto byte = byteAt(pointer);
    select(pointer.pressed ? byte : m_anchor, byte);
  });
  setOnMotion([this](const PointerData& pointer) {
    if (pressed()) {
      select(m_anchor, byteAt(pointer));
    }
  });
}

void PreviewText::setSource(std::string_view text, bool newFile) {
  if (newFile || m_source != text) {
    m_source = text;
    m_anchor = m_caret = 0;
  }
}

LayoutSize PreviewText::doMeasure(Renderer& renderer, const LayoutConstraints& constraints) {
  return m_label->Node::measure(renderer, constraints);
}

void PreviewText::doArrange(Renderer& renderer, const LayoutRect& rect) {
  m_renderer = &renderer;
  setPosition(rect.x, rect.y);
  setSize(rect.width, rect.height);
  m_label->arrange(renderer, {0, 0, rect.width, rect.height});
}

std::size_t PreviewText::byteAt(const PointerData& pointer) const {
  if (m_renderer == nullptr) {
    return 0;
  }
  return std::min(
      m_source.size(),
      m_renderer->textIndexAtPoint(
          m_source, m_label->fontSize(), m_label->font(), m_label->textWrapWidth(),
          {pointer.localX - m_label->textOriginX(), pointer.localY - m_label->baselineOffset()}
      )
  );
}

std::pair<std::size_t, std::size_t> PreviewText::selection() const {
  return {std::min(m_anchor, m_caret), std::max(m_anchor, m_caret)};
}

void PreviewText::select(std::size_t anchor, std::size_t caret) {
  if (m_anchor != anchor || m_caret != caret) {
    m_anchor = anchor;
    m_caret = caret;
    m_changeSelection();
  }
}

bool PreviewText::selectionKey(std::uint32_t sym, std::uint32_t modifiers) {
  if (!focused() || m_source.empty()) {
    return false;
  }
  if (modifiers == KeyMod::Ctrl && (sym == XKB_KEY_a || sym == XKB_KEY_A)) {
    select(0, m_source.size());
    return true;
  }
  if (modifiers == KeyMod::Ctrl && (sym == XKB_KEY_c || sym == XKB_KEY_C)) {
    const auto [begin, end] = selection();
    if (auto* clipboard = Input::textClipboard(); clipboard != nullptr && begin != end) {
      clipboard->setClipboardText(m_source.substr(begin, end - begin));
    }
    return true;
  }
  return false;
}
