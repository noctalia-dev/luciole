#include "ui/controls/gallery_view.h"

#include "browser/browser_controller.h"
#include "browser/directory_model.h"
#include "browser/location_presentation.h"
#include "fs/gio_ptr.h"
#include "i18n/i18n.h"
#include "render/scene/input_area.h"
#include "thumbnails/thumbnail_service.h"
#include "ui/builders.h"
#include "ui/controls/box.h"
#include "ui/controls/button.h"
#include "ui/controls/glyph.h"
#include "ui/controls/label.h"
#include "ui/controls/scroll_view.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/wayland_seat.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <linux/input-event-codes.h>
#include <utility>
#include <wayland-client-protocol.h>

namespace {
  constexpr float kFilmstripHeight = 122.0F;
  constexpr float kFilmstripPadH = 12.0F;
  constexpr float kFilmstripPadV = 10.0F;
  constexpr float kTileWidth = 82.0F;
  constexpr float kTileHeight = 88.0F;
  constexpr float kTileGap = 8.0F;
  constexpr float kTileStride = kTileWidth + kTileGap;
  constexpr float kTileThumbSize = 54.0F;
  constexpr std::size_t kBufferTiles = 3;
  constexpr float kStageButtonSize = 32.0F;
  constexpr float kStageButtonInset = 12.0F;
  constexpr float kCaptionHeight = 28.0F;
  constexpr float kHeroFallbackMax = 144.0F;
  constexpr float kHeroTextMaxWidth = 760.0F;
  constexpr auto kDoubleClickInterval = std::chrono::milliseconds(400);
  constexpr float kHiddenOpacity = 0.55F;
  constexpr float kCutOpacity = 0.4F;
  constexpr std::string_view kStarGoldHex = "#f5b82e";

  std::string formatMetaLine(const luciole::DirectoryEntry& entry, std::string_view typeLabel) {
    const auto type = !typeLabel.empty()
        ? std::string(typeLabel)
        : luciole::fileTypeDescription(entry.type, entry.symlink, entry.contentType);
    if (entry.size && entry.type != luciole::FileType::Directory) {
      const luciole::GString size(g_format_size_full(*entry.size, G_FORMAT_SIZE_IEC_UNITS));
      return std::format("· {} · {}", type, size.get());
    }
    return std::format("· {}", type);
  }
} // namespace

class GalleryView::FilmstripTile final : public Node {
public:
  FilmstripTile(
      luciole::FileIconCache& icons, luciole::ThumbnailService& thumbnails,
      std::function<void(luciole::EntryId)> onLeftPress,
      std::function<void(luciole::EntryId, float, float)> onRightPress,
      std::function<bool(const InputArea::PointerData&)> onWheel
  )
      : m_onLeftPress(std::move(onLeftPress)), m_onRightPress(std::move(onRightPress)) {
    m_bg = static_cast<Box*>(addChild(ui::box({.styleRadius = Style::radiusMd})));
    m_bg->setHitTestVisible(false);

    auto icon = std::make_unique<luciole::FileIcon>(icons, kTileThumbSize, &thumbnails);
    m_icon = icon.get();
    addChild(std::move(icon));

    m_star = static_cast<Glyph*>(
        addChild(ui::glyph({.glyph = "star-filled", .glyphSize = 11.0F, .color = fixedColorSpec(hex(kStarGoldHex))}))
    );
    m_star->setHitTestVisible(false);
    m_star->setVisible(false);

    m_label = static_cast<Label*>(addChild(ui::label({
        .fontSize = Style::fontSizeMini,
        .color = colorSpecFromRole(ColorRole::OnSurface),
        .maxLines = 1,
        .textAlign = TextAlign::Center,
        .ellipsize = TextEllipsize::Middle,
        .configure = [](Label& label) { label.setUseMarkup(false); },
    })));
    m_label->setHitTestVisible(false);

    auto hit = std::make_unique<InputArea>();
    m_hit = hit.get();
    m_hit->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
    m_hit->setOnEnter([this](const InputArea::PointerData&) {
      m_hovered = true;
      applyChrome();
    });
    m_hit->setOnLeave([this] {
      m_hovered = false;
      applyChrome();
    });
    m_hit->setOnPress([this](const InputArea::PointerData& data) {
      if (!data.pressed || !m_entryId) {
        return;
      }
      if (data.button == BTN_RIGHT) {
        if (m_onRightPress) {
          m_onRightPress(*m_entryId, data.sceneX, data.sceneY);
        }
      } else if (data.button == BTN_LEFT) {
        if (m_onLeftPress) {
          m_onLeftPress(*m_entryId);
        }
      }
    });
    m_hit->setOnAxisHandler(std::move(onWheel));
    addChild(std::move(hit));
  }

  void bind(
      const luciole::DirectoryEntry& entry, bool active, bool selected, bool starred, bool isCut, bool readOnly,
      const luciole::BrowsePresentation& presentation
  ) {
    m_entryId = entry.id;
    m_active = active;
    m_selected = selected;
    m_icon->setThumbnailVisible(true);
    m_icon->bindFile(entry, colorSpecFromRole(ColorRole::OnSurface));
    m_icon->setIconSize(kTileThumbSize);
    m_icon->setEmblems(presentation.showEmblems && entry.symlink, presentation.showEmblems && readOnly);
    m_icon->setOpacity(isCut ? kCutOpacity : entry.hidden ? kHiddenOpacity : 1.0F);
    m_star->setVisible(starred);
    m_label->setText(entry.displayName());
    m_label->setEllipsize(
        presentation.filenameTruncation == luciole::FilenameTruncation::Middle ? TextEllipsize::Middle
                                                                               : TextEllipsize::End
    );
    m_label->setOpacity(entry.hidden && !selected ? kHiddenOpacity : 1.0F);
    m_label->setColor(colorSpecFromRole(active || selected ? ColorRole::OnSurface : ColorRole::OnSurfaceVariant));
    applyChrome();
  }

  void hideTile() {
    m_entryId.reset();
    m_hovered = false;
    m_active = false;
    m_selected = false;
    m_icon->setThumbnailVisible(false);
    setVisible(false);
  }

  void release(Renderer& renderer) { m_icon->releaseFile(renderer); }

  [[nodiscard]] std::optional<luciole::EntryId> entryId() const noexcept { return m_entryId; }

protected:
  void doLayout(Renderer& renderer) override {
    const float w = width();
    const float h = height();
    m_bg->arrange(renderer, {0.0F, 0.0F, w, h});
    const float iconX = std::round((w - kTileThumbSize) * 0.5F);
    m_icon->arrange(renderer, {iconX, 6.0F, kTileThumbSize, kTileThumbSize});
    if (m_star->visible()) {
      m_star->arrange(renderer, {w - 17.0F, 5.0F, 12.0F, 12.0F});
    }
    const float labelWidth = std::max(12.0F, w - 8.0F);
    m_label->setMaxWidth(labelWidth);
    m_label->measure(renderer);
    const float labelH = std::max(12.0F, m_label->height());
    const float labelY = std::max(62.0F, h - labelH - 6.0F);
    m_label->arrange(renderer, {4.0F, labelY, labelWidth, labelH});
    m_hit->arrange(renderer, {0.0F, 0.0F, w, h});
  }

private:
  void applyChrome() {
    if (m_active || m_selected) {
      m_bg->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
      m_bg->setBorder(colorSpecFromRole(ColorRole::Primary), m_active ? 2.0F : 1.0F);
    } else if (m_hovered) {
      m_bg->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
      m_bg->clearBorder();
    } else {
      m_bg->clearFill();
      m_bg->clearBorder();
    }
  }

  Box* m_bg = nullptr;
  luciole::FileIcon* m_icon = nullptr;
  Glyph* m_star = nullptr;
  Label* m_label = nullptr;
  InputArea* m_hit = nullptr;
  std::optional<luciole::EntryId> m_entryId;
  bool m_hovered = false;
  bool m_active = false;
  bool m_selected = false;
  std::function<void(luciole::EntryId)> m_onLeftPress;
  std::function<void(luciole::EntryId, float, float)> m_onRightPress;
};

class GalleryView::StripCanvas final : public Node {
public:
  StripCanvas(GalleryView& owner) : m_owner(owner) {
    auto bg = std::make_unique<InputArea>();
    m_bgArea = bg.get();
    m_bgArea->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
    m_bgArea->setOnPress([this](const InputArea::PointerData& data) {
      if (!data.pressed) {
        return;
      }
      if (m_owner.onFocusRequest) {
        m_owner.onFocusRequest();
      }
      if (data.button == BTN_RIGHT) {
        m_owner.contextEntry(std::nullopt, data.sceneX, data.sceneY);
      }
    });
    m_bgArea->setOnAxisHandler([this](const InputArea::PointerData& data) { return m_owner.handleStripWheel(data); });
    addChild(std::move(bg));
  }

  void hideAll() {
    for (auto* tile : m_pool) {
      tile->hideTile();
    }
  }

  void releaseAll(Renderer& renderer) {
    for (auto* tile : m_pool) {
      tile->release(renderer);
    }
  }

  [[nodiscard]] std::optional<LayoutRect> tileSceneRect(luciole::EntryId id) const {
    for (const auto* tile : m_pool) {
      if (tile->visible() && tile->entryId() == id) {
        float x = 0.0F;
        float y = 0.0F;
        Node::absolutePosition(tile, x, y);
        return LayoutRect{x, y, tile->width(), tile->height()};
      }
    }
    return std::nullopt;
  }

protected:
  LayoutSize doMeasure(Renderer&, const LayoutConstraints&) override {
    const auto count = m_owner.m_browser.model().rows().size();
    const float totalW = count == 0 ? 0.0F : static_cast<float>(count) * kTileStride - kTileGap;
    return {totalW, kTileHeight};
  }

  void doLayout(Renderer& renderer) override {
    m_bgArea->arrange(renderer, {0.0F, 0.0F, width(), height()});
    const auto& model = m_owner.m_browser.model();
    const auto& rows = model.rows();
    if (rows.empty()) {
      hideAll();
      return;
    }
    const float scrollX = m_owner.m_filmstrip->scrollOffset();
    const float viewW = std::max(kTileStride, m_owner.m_filmstrip->contentViewportWidth());
    const auto rawFirst = static_cast<std::size_t>(std::max(0.0F, std::floor(scrollX / kTileStride)));
    const std::size_t first = rawFirst > kBufferTiles ? rawFirst - kBufferTiles : 0;
    const std::size_t last = std::min(
        rows.size(), static_cast<std::size_t>(std::ceil((scrollX + viewW) / kTileStride)) + kBufferTiles
    );
    const std::size_t needed = last > first ? last - first : 0;
    while (m_pool.size() < needed) {
      auto tile = std::make_unique<FilmstripTile>(
          m_owner.m_icons, m_owner.m_thumbnails,
          [this](luciole::EntryId id) { m_owner.selectEntry(id); },
          [this](luciole::EntryId id, float x, float y) { m_owner.contextEntry(id, x, y); },
          [this](const InputArea::PointerData& data) { return m_owner.handleStripWheel(data); }
      );
      m_pool.push_back(tile.get());
      addChild(std::move(tile));
    }
    const auto& selection = model.selection();
    const bool readOnly = model.snapshot().metadata.filesystem.readOnly.value_or(false);
    for (std::size_t slot = 0; slot < m_pool.size(); ++slot) {
      auto* tile = m_pool[slot];
      if (slot >= needed) {
        tile->hideTile();
        continue;
      }
      const std::size_t rowIndex = first + slot;
      const luciole::EntryId id = rows[rowIndex];
      const auto* entry = model.entry(id);
      if (entry == nullptr) {
        tile->hideTile();
        continue;
      }
      const bool active = m_owner.m_activeId == id;
      const bool selected = selection.selected.contains(id);
      const bool isCut = m_owner.cut && m_owner.cut(entry->location());
      tile->setVisible(true);
      tile->bind(*entry, active, selected, model.isStarred(id), isCut, readOnly, m_owner.m_presentation);
      tile->arrange(renderer, {static_cast<float>(rowIndex) * kTileStride, 0.0F, kTileWidth, kTileHeight});
    }
  }

private:
  GalleryView& m_owner;
  InputArea* m_bgArea = nullptr;
  std::vector<FilmstripTile*> m_pool;
};

GalleryView::GalleryView(
    luciole::BrowserController& browser, luciole::FileIconCache& icons, luciole::ThumbnailService& thumbnails
)
    : m_browser(browser), m_icons(icons), m_thumbnails(thumbnails) {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  setFlexGrow(1.0F);
  buildStage();
  m_divider = static_cast<Box*>(
      addChild(ui::box({.fill = colorSpecFromRole(ColorRole::OutlineVariant), .height = 1.0F}))
  );
  m_divider->setHitTestVisible(false);
  buildFilmstrip();
  m_paletteConn = paletteChanged().connect([this] {
    if (m_highlights) {
      updateTextHighlights();
    }
  });
}

GalleryView::~GalleryView() = default;

void GalleryView::buildStage() {
  auto stage = ui::box({.out = &m_stageHost, .flexGrow = 1.0F});
  stage->setClipChildren(true);

  auto focus = std::make_unique<InputArea>();
  m_focusArea = focus.get();
  m_focusArea->setFocusable(true);
  m_focusArea->setTabStop(true);
  m_focusArea->setRetainsFocusOnPointerRelease(true);
  m_focusArea->setAcceptedButtons(InputArea::buttonMask({BTN_LEFT, BTN_RIGHT}));
  m_focusArea->setOnPress([this](const InputArea::PointerData& data) {
    if (!data.pressed) {
      return;
    }
    if (onFocusRequest) {
      onFocusRequest();
    }
    if (data.button == BTN_RIGHT) {
      contextEntry(m_activeId, data.sceneX, data.sceneY);
    } else if (data.button == BTN_LEFT && m_activeId) {
      const auto now = std::chrono::steady_clock::now();
      const bool doubleClick = m_stageClickId == m_activeId && (now - m_stageClickTime) < kDoubleClickInterval;
      m_stageClickId = doubleClick ? std::nullopt : m_activeId;
      m_stageClickTime = now;
      if (doubleClick && activate) {
        activate(*m_activeId);
      }
    }
  });
  stage->addChild(std::move(focus));

  auto heroIcon = std::make_unique<luciole::FileIcon>(m_icons, 192.0F);
  m_heroIcon = heroIcon.get();

  auto textScroll = ui::scrollView(
      {.out = &m_textScroll,
       .viewportPaddingH = Style::spaceSm,
       .viewportPaddingV = 0.0F,
       .fillWidth = true,
       .flexGrow = 1.0F}
  );
  textScroll->content()->addChild(ui::label({
      .out = &m_textLabel,
      .fontSize = Style::fontSizeCaption,
      .configure =
          [](Label& label) {
            label.setUseMarkup(false);
            label.setFontFamily("monospace");
            label.setMaxLines(400);
          },
  }));
  auto textCard = ui::column(
      {.out = &m_textCard,
       .align = FlexAlign::Stretch,
       .clipChildren = true,
       .visible = false,
       .participatesInLayout = false,
       .configure =
           [](Flex& card) {
             card.setCardStyle();
             card.setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
             card.setPadding(Style::spaceSm, 0.0F);
           }},
      std::move(textScroll)
  );

  auto empty = ui::label({
      .out = &m_emptyLabel,
      .text = i18n::tr("preview.panel.empty"),
      .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
      .visible = false,
      .participatesInLayout = false,
  });

  auto body = ui::column(
      {.out = &m_stageBody, .align = FlexAlign::Center, .justify = FlexJustify::Center}, std::move(heroIcon),
      std::move(textCard), std::move(empty)
  );
  stage->addChild(std::move(body));

  stage->addChild(ui::button({
      .out = &m_prevButton,
      .glyph = "chevron-left",
      .glyphSize = Style::baseGlyphSize,
      .controlHeight = kStageButtonSize,
      .variant = ButtonVariant::Ghost,
      .tooltip = i18n::tr("view.gallery.previous"),
      .padding = Style::spaceXs,
      .width = kStageButtonSize,
      .onClick = [this] { stepSelection(-1); },
  }));
  stage->addChild(ui::button({
      .out = &m_nextButton,
      .glyph = "chevron-right",
      .glyphSize = Style::baseGlyphSize,
      .controlHeight = kStageButtonSize,
      .variant = ButtonVariant::Ghost,
      .tooltip = i18n::tr("view.gallery.next"),
      .padding = Style::spaceXs,
      .width = kStageButtonSize,
      .onClick = [this] { stepSelection(1); },
  }));

  auto caption = ui::row(
      {.out = &m_captionRow,
       .align = FlexAlign::Center,
       .justify = FlexJustify::Center,
       .gap = Style::spaceXs,
       .paddingH = Style::spaceMd,
       .height = kCaptionHeight},
      ui::glyph({
          .out = &m_captionStar,
          .glyph = "star-filled",
          .glyphSize = 12.0F,
          .color = fixedColorSpec(hex(kStarGoldHex)),
          .visible = false,
          .participatesInLayout = false,
      }),
      ui::label({
          .out = &m_captionName,
          .fontWeight = FontWeight::Medium,
          .color = colorSpecFromRole(ColorRole::OnSurface),
          .maxLines = 1,
          .ellipsize = TextEllipsize::Middle,
          .configure = [](Label& label) { label.setUseMarkup(false); },
      }),
      ui::label({
          .out = &m_captionMeta,
          .fontSize = Style::fontSizeCaption,
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          .maxLines = 1,
          .ellipsize = TextEllipsize::End,
          .configure = [](Label& label) { label.setUseMarkup(false); },
      })
  );
  caption->setHitTestVisible(false);
  stage->addChild(std::move(caption));

  addChild(std::move(stage));
}

void GalleryView::buildFilmstrip() {
  auto scroll = ui::scrollView({
      .out = &m_filmstrip,
      .viewportPaddingH = kFilmstripPadH,
      .viewportPaddingV = kFilmstripPadV,
      .fillWidth = true,
  });
  m_filmstrip->setOrientation(ScrollOrientation::Horizontal);
  m_filmstrip->setMinHeight(kFilmstripHeight);
  m_filmstrip->setMaxHeight(kFilmstripHeight);
  m_filmstrip->setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
  m_filmstrip->setOnScrollChanged([this](float) {
    m_strip->markLayoutDirty();
    if (onRequestLayout) {
      onRequestLayout();
    }
  });
  auto strip = std::make_unique<StripCanvas>(*this);
  m_strip = strip.get();
  m_filmstrip->content()->addChild(std::move(strip));
  addChild(std::move(scroll));
}

std::optional<luciole::EntryId> GalleryView::activeEntryId() const {
  const auto& model = m_browser.model();
  const auto& selection = model.selection();
  if (selection.selected.size() == 1) {
    const auto id = *selection.selected.begin();
    if (model.entry(id) != nullptr) {
      return id;
    }
  }
  if (selection.focused && model.entry(*selection.focused) != nullptr) {
    return *selection.focused;
  }
  if (!model.rows().empty()) {
    return model.rows().front();
  }
  return std::nullopt;
}

std::optional<LayoutRect> GalleryView::entryRect(luciole::EntryId id) const {
  return m_strip != nullptr ? m_strip->tileSceneRect(id) : std::nullopt;
}

void GalleryView::sync(
    const luciole::PreviewSnapshot& preview, luciole::BrowsePresentation presentation,
    luciole::ActivationMode activationMode, luciole::TimeFormat timeFormat
) {
  m_presentation = presentation;
  m_activationMode = activationMode;
  m_activeId = activeEntryId();
  syncStage(preview, timeFormat);
  m_strip->markLayoutDirty();
  markLayoutDirty();
}

void GalleryView::syncStage(const luciole::PreviewSnapshot& preview, luciole::TimeFormat) {
  const auto& model = m_browser.model();
  const auto& rows = model.rows();
  const auto* entry = m_activeId ? model.entry(*m_activeId) : nullptr;
  const bool hasEntry = entry != nullptr;
  const std::string location = hasEntry ? entry->location().uri() : "";
  if (location != m_location) {
    m_location = location;
    m_textScroll->requestScrollToOffset(0.0F);
  }

  std::size_t index = 0;
  if (m_activeId) {
    const auto found = std::ranges::find(rows, *m_activeId);
    if (found != rows.end()) {
      index = static_cast<std::size_t>(found - rows.begin());
    }
  }
  const bool multi = rows.size() > 1;
  m_prevButton->setVisible(multi);
  m_prevButton->setEnabled(multi && index > 0);
  m_nextButton->setVisible(multi);
  m_nextButton->setEnabled(multi && index + 1 < rows.size());

  m_emptyLabel->setVisible(!hasEntry);
  m_emptyLabel->setParticipatesInLayout(!hasEntry);
  m_captionRow->setVisible(hasEntry);
  if (!hasEntry) {
    m_heroIcon->setVisible(false);
    m_heroIcon->setParticipatesInLayout(false);
    m_textCard->setVisible(false);
    m_textCard->setParticipatesInLayout(false);
    m_heroIcon->setPreparedImage(nullptr);
    return;
  }

  const bool starred = model.isStarred(*m_activeId);
  m_captionStar->setVisible(starred);
  m_captionStar->setParticipatesInLayout(starred);
  m_captionName->setText(entry->displayName());
  m_captionMeta->setText(formatMetaLine(*entry, model.typeLabel(entry->id)));

  const bool previewMatches = preview.entry && preview.entry->id == entry->id;
  std::shared_ptr<const luciole::FileIconImage> image = previewMatches ? preview.image : nullptr;
  if (!image || !image->pixels) {
    image = m_thumbnails.prepared(*entry);
  }
  const bool hasImage = image && image->pixels;
  const bool hasText = !hasImage && previewMatches && !preview.text.empty();
  m_heroHasImage = hasImage;

  m_heroIcon->bind(luciole::iconSource(entry->icon), colorSpecFromRole(ColorRole::OnSurface));
  m_heroIcon->setPreparedImage(hasImage ? image : nullptr);
  m_heroIcon->setVisible(!hasText);
  m_heroIcon->setParticipatesInLayout(!hasText);
  m_textCard->setVisible(hasText);
  m_textCard->setParticipatesInLayout(hasText);
  if (hasText && (m_sourceText != preview.text || m_highlights != preview.highlights)) {
    m_sourceText = preview.text;
    m_highlights = preview.highlights;
    updateTextHighlights();
  }
}

void GalleryView::updateTextHighlights() {
  m_textLabel->setUseMarkup(m_highlights != nullptr);
  if (!m_highlights) {
    m_textLabel->setText(m_sourceText);
    return;
  }
  constexpr std::array roles{
      ColorRole::OnSurfaceVariant, ColorRole::Error,   ColorRole::Tertiary, ColorRole::Secondary,
      ColorRole::Primary,          ColorRole::Primary, ColorRole::Tertiary, ColorRole::OnSurface,
  };
  std::array<std::string, roles.size()> colors;
  std::ranges::transform(roles, colors.begin(), [](ColorRole role) { return formatRgbHex(colorForRole(role)); });
  const std::string_view text = m_sourceText;
  std::string markup;
  const auto appendEscaped = [&markup](std::string_view part) {
    const luciole::GString escaped(g_markup_escape_text(part.data(), static_cast<gssize>(part.size())));
    markup += escaped.get();
  };
  std::size_t offset = 0;
  for (const auto& span : *m_highlights) {
    appendEscaped(text.substr(offset, span.begin - offset));
    markup += "<span foreground=\"";
    markup += colors[span.color];
    markup += "\">";
    appendEscaped(text.substr(span.begin, span.end - span.begin));
    markup += "</span>";
    offset = span.end;
  }
  appendEscaped(text.substr(offset));
  m_textLabel->setText(markup);
}

void GalleryView::doLayout(Renderer& renderer) {
  Flex::doLayout(renderer);
  layoutStage(renderer);
}

void GalleryView::doArrange(Renderer& renderer, const LayoutRect& rect) {
  Flex::doArrange(renderer, rect);
  layoutStage(renderer);
}

void GalleryView::layoutStage(Renderer& renderer) {
  const float stageW = m_stageHost->width();
  const float stageH = m_stageHost->height();
  if (stageW <= 0.0F || stageH <= 0.0F) {
    return;
  }
  m_focusArea->arrange(renderer, {0.0F, 0.0F, stageW, stageH});

  const float bodyH = std::max(40.0F, stageH - kCaptionHeight - Style::spaceSm * 2.0F);
  const float availW = std::max(120.0F, stageW - (kStageButtonSize + kStageButtonInset * 2.0F) * 2.0F);
  const float availH = std::max(80.0F, bodyH - Style::spaceMd * 2.0F);

  if (m_heroIcon->visible()) {
    if (m_heroHasImage) {
      m_heroIcon->setIconSize(availW);
      m_heroIcon->setPreviewHeight(availH);
    } else {
      m_heroIcon->setIconSize(std::min(kHeroFallbackMax, std::max(48.0F, availH * 0.55F)));
      m_heroIcon->setPreviewHeight(0.0F);
    }
  }
  if (m_textCard->visible()) {
    const float cardW = std::min(kHeroTextMaxWidth, availW);
    m_textCard->setMinWidth(cardW);
    m_textCard->setMaxWidth(cardW);
    m_textCard->setMinHeight(availH);
    m_textCard->setMaxHeight(availH);
    m_textLabel->setMaxWidth(std::max(80.0F, cardW - Style::spaceSm * 2.0F - Style::scrollbarWidth - Style::scrollbarGap));
  }

  m_stageBody->arrange(renderer, {0.0F, Style::spaceSm, stageW, bodyH});

  const float buttonY = std::round(Style::spaceSm + std::max(0.0F, (bodyH - kStageButtonSize) * 0.5F));
  if (m_prevButton->visible()) {
    m_prevButton->arrange(renderer, {kStageButtonInset, buttonY, kStageButtonSize, kStageButtonSize});
  }
  if (m_nextButton->visible()) {
    m_nextButton->arrange(
        renderer, {std::max(0.0F, stageW - kStageButtonInset - kStageButtonSize), buttonY, kStageButtonSize, kStageButtonSize}
    );
  }
  if (m_captionRow->visible()) {
    const float maxNameW = std::max(100.0F, stageW * 0.55F);
    m_captionName->setMaxWidth(maxNameW);
    m_captionMeta->setMaxWidth(std::max(80.0F, stageW - maxNameW - Style::spaceMd * 3.0F));
    m_captionRow->arrange(renderer, {0.0F, std::max(0.0F, stageH - kCaptionHeight - Style::spaceXs), stageW, kCaptionHeight});
  }
}

void GalleryView::stepSelection(int delta) {
  if (onFocusRequest) {
    onFocusRequest();
  }
  auto& model = m_browser.model();
  const auto& rows = model.rows();
  if (rows.empty()) {
    return;
  }
  std::ptrdiff_t index = 0;
  if (m_activeId) {
    const auto found = std::ranges::find(rows, *m_activeId);
    if (found != rows.end()) {
      index = found - rows.begin();
    }
  }
  const auto next = std::clamp(index + delta, std::ptrdiff_t{0}, static_cast<std::ptrdiff_t>(rows.size()) - 1);
  const auto id = rows[static_cast<std::size_t>(next)];
  if (model.select(id)) {
    m_activeId = id;
    scrollToEntry(id);
    if (onSelectionChanged) {
      onSelectionChanged();
    }
  }
}

void GalleryView::selectEntry(luciole::EntryId id) {
  if (onFocusRequest) {
    onFocusRequest();
  }
  const std::uint32_t mods = modifiers ? modifiers() : 0;
  const bool ctrl = (mods & KeyMod::Ctrl) != 0;
  const bool shift = (mods & KeyMod::Shift) != 0;
  const auto now = std::chrono::steady_clock::now();
  const bool doubleClick = !ctrl && !shift && m_lastClickId == id && (now - m_lastClickTime) < kDoubleClickInterval;
  m_lastClickId = doubleClick ? std::nullopt : std::optional(id);
  m_lastClickTime = now;

  auto& model = m_browser.model();
  const auto mode = shift ? (ctrl ? luciole::SelectionMode::AddRange : luciole::SelectionMode::Range)
      : ctrl              ? luciole::SelectionMode::Toggle
                          : luciole::SelectionMode::Replace;
  (void)model.select(id, mode);
  m_activeId = activeEntryId();
  scrollToEntry(id);
  if (onSelectionChanged) {
    onSelectionChanged();
  }
  if ((doubleClick || (!ctrl && !shift && m_activationMode == luciole::ActivationMode::SingleClick)) && activate) {
    activate(id);
  }
}

void GalleryView::contextEntry(std::optional<luciole::EntryId> id, float sceneX, float sceneY) {
  if (onFocusRequest) {
    onFocusRequest();
  }
  if (id) {
    auto& model = m_browser.model();
    if (!model.selection().selected.contains(*id)) {
      (void)model.select(*id);
      m_activeId = *id;
      if (onSelectionChanged) {
        onSelectionChanged();
      }
    }
  }
  if (context) {
    context(id, sceneX, sceneY);
  }
}

bool GalleryView::handleStripWheel(const InputArea::PointerData& data) {
  if (data.axis != WL_POINTER_AXIS_VERTICAL_SCROLL || !m_filmstrip->scrollable()) {
    return false;
  }
  const float extent = std::max(kTileStride, m_filmstrip->contentViewportWidth());
  const float delta = data.scrollDelta(std::max(Style::scrollWheelStep, std::pow(extent, 2.0F / 3.0F)));
  if (data.axisSource == WL_POINTER_AXIS_SOURCE_FINGER) {
    m_filmstrip->setScrollOffset(m_filmstrip->scrollOffset() + delta);
  } else {
    m_filmstrip->scrollBy(delta);
  }
  return true;
}

void GalleryView::scrollToEntry(luciole::EntryId id) {
  const auto& rows = m_browser.model().rows();
  const auto found = std::ranges::find(rows, id);
  if (found == rows.end()) {
    return;
  }
  const auto index = static_cast<std::size_t>(found - rows.begin());
  const float tileLeft = static_cast<float>(index) * kTileStride;
  const float tileRight = tileLeft + kTileWidth;
  const float viewW = m_filmstrip->contentViewportWidth();
  if (viewW <= 0.0F) {
    m_filmstrip->requestScrollToOffset(tileLeft);
    return;
  }
  const float current = m_filmstrip->scrollOffset();
  if (tileLeft < current) {
    m_filmstrip->requestScrollToOffset(std::max(0.0F, tileLeft - kTileGap));
  } else if (tileRight > current + viewW) {
    m_filmstrip->requestScrollToOffset(tileRight - viewW + kTileGap);
  }
}

void GalleryView::clear(Renderer& renderer) {
  m_heroIcon->releaseFile(renderer);
  if (m_strip != nullptr) {
    m_strip->releaseAll(renderer);
  }
}
