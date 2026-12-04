#pragma once

#include "browser/directory_model.h"
#include "model/directory_options.h"
#include "render/scene/input_area.h"
#include "thumbnails/preview_service.h"
#include "ui/browser/file_icon.h"
#include "ui/controls/flex.h"
#include "ui/signal.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace luciole {
  class BrowserController;
  class FileIconCache;
  class ThumbnailService;
} // namespace luciole

class Box;
class Button;
class Glyph;
class InputArea;
class Label;
class ScrollView;

class GalleryView final : public Flex {
public:
  GalleryView(
      luciole::BrowserController& browser, luciole::FileIconCache& icons, luciole::ThumbnailService& thumbnails
  );
  ~GalleryView() override;

  void sync(
      const luciole::PreviewSnapshot& preview, luciole::BrowsePresentation presentation,
      luciole::ActivationMode activationMode, luciole::TimeFormat timeFormat
  );
  void scrollToEntry(luciole::EntryId id);
  void clear(Renderer& renderer);

  [[nodiscard]] InputArea* focusArea() const noexcept { return m_focusArea; }
  [[nodiscard]] std::optional<luciole::EntryId> activeEntryId() const;
  [[nodiscard]] std::optional<LayoutRect> entryRect(luciole::EntryId id) const;

  std::function<std::uint32_t()> modifiers;
  std::function<bool(const luciole::Location&)> cut;
  std::function<void(luciole::EntryId)> activate;
  std::function<void(std::optional<luciole::EntryId>, float, float)> context;
  std::function<void()> onSelectionChanged;
  std::function<void()> onRequestLayout;
  std::function<void()> onFocusRequest;

protected:
  void doLayout(Renderer& renderer) override;
  void doArrange(Renderer& renderer, const LayoutRect& rect) override;

private:
  class StripCanvas;
  class FilmstripTile;

  void buildStage();
  void buildFilmstrip();
  void layoutStage(Renderer& renderer);
  void syncStage(const luciole::PreviewSnapshot& preview, luciole::TimeFormat timeFormat);
  void updateTextHighlights();
  void stepSelection(int delta);
  void selectEntry(luciole::EntryId id);
  void contextEntry(std::optional<luciole::EntryId> id, float sceneX, float sceneY);
  bool handleStripWheel(const InputArea::PointerData& data);

  luciole::BrowserController& m_browser;
  luciole::FileIconCache& m_icons;
  luciole::ThumbnailService& m_thumbnails;

  Box* m_stageHost = nullptr;
  InputArea* m_focusArea = nullptr;
  Flex* m_stageBody = nullptr;
  luciole::FileIcon* m_heroIcon = nullptr;
  Flex* m_textCard = nullptr;
  ScrollView* m_textScroll = nullptr;
  Label* m_textLabel = nullptr;
  Label* m_emptyLabel = nullptr;
  Button* m_prevButton = nullptr;
  Button* m_nextButton = nullptr;
  Flex* m_captionRow = nullptr;
  Glyph* m_captionStar = nullptr;
  Label* m_captionName = nullptr;
  Label* m_captionMeta = nullptr;
  Box* m_divider = nullptr;
  ScrollView* m_filmstrip = nullptr;
  StripCanvas* m_strip = nullptr;

  luciole::BrowsePresentation m_presentation{};
  luciole::ActivationMode m_activationMode = luciole::ActivationMode::DoubleClick;
  bool m_heroHasImage = false;
  std::optional<luciole::EntryId> m_activeId;
  std::string m_location;
  std::string m_sourceText;
  std::shared_ptr<const std::vector<luciole::PreviewHighlightSpan>> m_highlights;
  std::optional<luciole::EntryId> m_lastClickId;
  std::chrono::steady_clock::time_point m_lastClickTime{};
  std::optional<luciole::EntryId> m_stageClickId;
  std::chrono::steady_clock::time_point m_stageClickTime{};
  Signal<>::ScopedConnection m_paletteConn;
};
