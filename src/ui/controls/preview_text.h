#pragma once

#include "render/scene/input_area.h"

#include <utility>

class Label;

class PreviewText final : public InputArea {
public:
  explicit PreviewText(std::function<void()> changeSelection);

  void setSource(std::string_view text, bool newFile);
  const std::string& source() const { return m_source; }
  Label& label() const { return *m_label; }
  std::pair<std::size_t, std::size_t> selection() const;
  bool selectionKey(std::uint32_t sym, std::uint32_t modifiers);

private:
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override;
  void doArrange(Renderer& renderer, const LayoutRect& rect) override;
  void doRebindRenderer(Renderer& renderer) override { m_renderer = &renderer; }
  std::size_t byteAt(const PointerData& pointer) const;
  void select(std::size_t anchor, std::size_t caret);

  Label* m_label;
  Renderer* m_renderer = nullptr;
  std::string m_source;
  std::size_t m_anchor = 0;
  std::size_t m_caret = 0;
  std::function<void()> m_changeSelection;
};
