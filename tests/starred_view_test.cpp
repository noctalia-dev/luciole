#include "render/scene/glyph_node.h"
#include "render/text/glyph_registry.h"
#include "test_check.h"
#include "ui/browser/file_view.h"

#include <print>

namespace {
  struct Indicator {
    const GlyphNode* glyph = nullptr;
    bool visible = false;
  };

  Indicator indicator(const Node& node, char32_t codepoint, bool visible = true) {
    visible = visible && node.visible();
    if (const auto* glyph = dynamic_cast<const GlyphNode*>(&node); glyph && glyph->codepoint() == codepoint) {
      return {glyph, visible};
    }
    for (const auto& child : node.children()) {
      const auto found = indicator(*child, codepoint, visible);
      if (found.glyph) {
        return found;
      }
    }
    return {};
  }

  void testMode(luciole::ViewMode mode) {
    using namespace luciole;
    BrowserController browser({}, false);
    FileIconCache icons;
    ThumbnailService thumbnails;
    FileViewAdapter adapter(browser, icons, thumbnails, mode, [] { return 0U; }, [] { return false; });
    browser.model().applySnapshot({
        .generation = 1, .location = Location::fromPath("/fixture"), .status = DirectoryStatus::Ready,
        .entries = {{.id = 1, .place = Location::fromPath("/fixture/folder"), .name = "folder",
                     .type = FileType::Directory, .size = {}, .modifiedSeconds = {}}},
        .error = {}, .monitorError = {}
    });
    auto stars = std::make_shared<DirectoryModel::StarredUris>();
    stars->insert(Location::fromPath("/fixture/folder").uri());
    browser.setStarredUris(stars);
    auto tile = adapter.createTile();
    adapter.setTileVisible(*tile, false);
    const auto codepoint = GlyphRegistry::lookup("star-filled");
    TEST_CHECK(codepoint != 0);
    adapter.bindTile(*tile, 0, false, false);
    auto star = indicator(*tile, codepoint);
    TEST_CHECK(star.glyph && star.visible);
    TEST_CHECK(star.glyph->fontSize() == 13.0F);
    TEST_CHECK(star.glyph->color() == hex("#f5b82e"));
    browser.model().select(1);
    adapter.bindTile(*tile, 0, true, false);
    star = indicator(*tile, codepoint);
    TEST_CHECK(star.visible);
    TEST_CHECK(star.glyph->color() == resolveColorSpec(colorSpecFromRole(ColorRole::OnPrimary)));
    browser.setStarredUris({});
    adapter.bindTile(*tile, 0, true, false);
    TEST_CHECK(!indicator(*tile, codepoint).visible);
  }
} // namespace

int main() {
  for (const auto mode : {luciole::ViewMode::List, luciole::ViewMode::Grid, luciole::ViewMode::Miller}) {
    testMode(mode);
  }
  std::println("starred view checks passed");
}
