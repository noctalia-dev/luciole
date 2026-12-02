#include "core/input/key_modifiers.h"
#include "core/text_clipboard.h"
#include "fs/gio_interop.h"
#include "render/backend/gles_render_backend.h"
#include "render/scene/input_dispatcher.h"
#include "render/text/cairo_text_renderer.h"
#include "test_check.h"
#include "thumbnails/preview_service.h"
#include "ui/browser/preview_layout.h"
#include "ui/controls/file_preview_view.h"
#include "ui/controls/input.h"
#include "ui/controls/label.h"
#include "ui/controls/preview_text.h"
#include "ui/palette_file.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <pango/pango.h>
#include <thread>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace {
  class PreviewMetricsRenderer final : public Renderer {
  public:
    PreviewMetricsRenderer() { m_text.initialize(nullptr, nullptr); }
    TextMetrics measureText(
        std::string_view text, float size, const TextFont& font, float width, int lines, TextAlign align,
        TextEllipsize ellipsize, bool markup
    ) override {
      const auto m = m_text.measure(1, text, size, font, width, lines, align, ellipsize, markup);
      return {
          .width = m.width,
          .top = m.top,
          .bottom = m.bottom,
          .inkTop = m.inkTop,
          .inkBottom = m.inkBottom,
          .inkLeft = m.inkLeft,
          .inkRight = m.inkRight,
          .capHeight = m.capHeight,
          .lineCount = m.lineCount,
          .alignOffsetX = m.alignOffsetX
      };
    }
    TextMetrics measureFont(float size, const TextFont& font) override {
      const auto m = m_text.measureFont(1, size, font);
      return {.top = m.top, .bottom = m.bottom, .capHeight = m.capHeight};
    }
    void measureTextCursorStops(
        std::string_view, float, const std::vector<std::size_t>&, std::vector<float>&, const TextFont&
    ) override {}
    void measureTextCursorStopsWrapped(
        std::string_view, float, const std::vector<std::size_t>&, float, std::vector<TextCursorStop>&, const TextFont&
    ) override {}
    std::size_t
    textIndexAtPoint(std::string_view text, float size, const TextFont& font, float width, Vec2 point) override {
      return m_text.indexAtPoint(1, text, size, font, width, point);
    }
    TextMetrics measureGlyph(char32_t, float) override { return {}; }
    TextureManager& textureManager() override { std::abort(); }
    float renderScale() const noexcept override { return 1; }

  private:
    CairoTextRenderer m_text;
  };

  class PreviewClipboard final : public TextClipboard {
  public:
    std::optional<std::string> clipboardText() override { return value; }
    void setClipboardText(std::string text) override { value = std::move(text); }

    std::string value;
  };

  void pointerSelectionChecks() {
    PreviewMetricsRenderer renderer;
    PreviewClipboard clipboard;
    Input::setTextClipboard(&clipboard);
    Node scene;
    scene.setSize(300, 200);
    auto text = std::make_unique<PreviewText>([] {});
    const std::string source = "é<&\n日本語 with words that wrap in the preview";
    text->setSource(source, true);
    text->label().setText(source);
    auto* area = text.get();
    scene.addChild(std::move(text));
    LayoutConstraints constraints;
    constraints.setExactWidth(115.0F);
    const auto size = area->measure(renderer, constraints);
    area->arrange(renderer, {18.0F, 25.0F, size.width, size.height});
    TEST_CHECK(size.height > renderer.fontRowExtent(area->label().fontSize(), area->label().font()) * 2);
    InputDispatcher dispatcher;
    dispatcher.setSceneRoot(&scene);
    const float firstLine = 25.0F + area->label().baselineOffset() - 3.0F;
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, true, 1, 1, false));
    dispatcher.pointerMotion(150.0F, firstLine, 2);
    TEST_CHECK(dispatcher.pointerButton(150.0F, firstLine, BTN_LEFT, false, 3, 3, false));
    TEST_CHECK(area->selectionKey(XKB_KEY_c, KeyMod::Ctrl) && clipboard.value == "é<&");
    const float belowText = 25.0F + size.height + 5.0F;
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, true, 4, 4, false));
    dispatcher.pointerMotion(150.0F, belowText, 5);
    TEST_CHECK(dispatcher.pointerButton(150.0F, belowText, BTN_LEFT, false, 6, 6, false));
    TEST_CHECK(area->selectionKey(XKB_KEY_c, KeyMod::Ctrl) && clipboard.value == source);
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, true, 7, 7, false));
    TEST_CHECK(dispatcher.pointerButton(18.1F, firstLine, BTN_LEFT, false, 8, 8, false));
    TEST_CHECK(area->selectionKey(XKB_KEY_a, KeyMod::Ctrl));
    TEST_CHECK((area->selection() == std::pair{std::size_t{0}, source.size()}));
    TEST_CHECK(area->selectionKey(XKB_KEY_c, KeyMod::Ctrl) && clipboard.value == source);
    Input::setTextClipboard(nullptr);
  }

  class TextTextureCapture final : public TextureManager {
  public:
    TextureHandle loadFromRgba(const std::uint8_t*, int, int, bool) override { return {}; }
    TextureHandle loadFromRaw(const std::uint8_t*, std::size_t, int, int, int, PixmapFormat, bool) override {
      return {};
    }
    TextureHandle loadFromPixels(
        const std::uint8_t* data, int width, int height, TextureDataFormat format, TextureFilter, bool
    ) override {
      capturedFormat = format;
      const auto stride = format == TextureDataFormat::Rgba ? 4U : 1U;
      for (std::size_t i = 0; i < static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * stride;
           i += stride) {
        if (format != TextureDataFormat::Rgba || data[i + 3] == 0) {
          continue;
        }
        red |= data[i] > data[i + 2];
        blue |= data[i + 2] > data[i];
      }
      // Record the rasterized pixels without an actual texture or GL draw.
      return {};
    }
    TextureHandle createEmpty(int, int, TextureDataFormat, TextureFilter) override { return {}; }
    bool replace(TextureHandle&, const std::uint8_t*, int, int, TextureDataFormat, TextureFilter, bool) override {
      return false;
    }
    bool updateSubImage(TextureHandle&, const std::uint8_t*, int, int, int, int, TextureDataFormat) override {
      return false;
    }
    void unload(TextureHandle&) override {}
    void cleanup() override {}
    void abandonGpuResources() noexcept override {}
    void probeExtensions() override {}

    std::optional<TextureDataFormat> capturedFormat;
    bool red = false, blue = false;
  };

  void rasterizedColorChecks() {
    GlesRenderBackend backend;
    TextTextureCapture capture;
    CairoTextRenderer renderer;
    renderer.initialize(&backend, &capture);
    const auto drawMarkup = [&](std::string_view text) {
      renderer.draw(
          1.0F, 300.0F, 100.0F, 0.0F, 32.0F, text, 24.0F, rgbHex(0xFFFFFFU), Mat3::identity(),
          {.family = "monospace", .features = {}}, 0.0F, 0, TextAlign::Start, TextEllipsize::End, true
      );
    };
    drawMarkup("<b>plain</b>");
    TEST_CHECK(capture.capturedFormat == TextureDataFormat::Alpha);
    drawMarkup("<span foreground='#ff0000'>red</span> <span foreground='#0000ff'>blue</span>");
    TEST_CHECK(capture.capturedFormat == TextureDataFormat::Rgba && capture.red && capture.blue);
  }

  void wait(auto predicate) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!predicate()) {
      while (g_main_context_iteration(nullptr, false)) {
      }
      TEST_CHECK(std::chrono::steady_clock::now() < deadline);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }

  void finish(luciole::PreviewService& preview) {
    wait([&] { return !preview.busy(); });
  }

  luciole::DirectoryEntry entry(const std::filesystem::path& path, std::string_view mime = "text/plain") {
    return {
        .id = 1,
        .place = luciole::Location::fromPath(path.native()),
        .name = path.filename().native(),
        .type = luciole::FileType::Regular,
        .size = std::nullopt,
        .modifiedSeconds = std::nullopt,
        .contentType = mime,
    };
  }

  const Label* codeLabel(const Node& node) {
    if (const auto* label = dynamic_cast<const Label*>(&node); label && label->font().family == "monospace") {
      return label;
    }
    for (const auto& child : node.children()) {
      if (const auto* label = codeLabel(*child)) {
        return label;
      }
    }
    return nullptr;
  }
  void syntaxPreviewChecks(const std::filesystem::path& root) {
    const luciole::GString bat(g_find_program_in_path("bat"));
    const luciole::GString batcat(g_find_program_in_path("batcat"));
    std::optional<std::vector<std::string>> themes;
    luciole::listPreviewThemesAsync([&](auto names) { themes = std::move(names); });
    wait([&] { return themes.has_value(); });
    if (bat || batcat) {
      TEST_CHECK(std::ranges::contains(*themes, "Dracula"));
      TEST_CHECK(std::ranges::contains(*themes, "Solarized (light)"));
    } else {
      TEST_CHECK(themes->empty());
    }
    const std::string source = "int main() {\n    return 42; // café <b>&</b>\n}";
    const auto code = root / "-sample café.cpp";
    const auto plain = root / "sample.txt";
    std::ofstream(code, std::ios::binary) << source;
    std::ofstream(plain, std::ios::binary) << source;

    luciole::ThumbnailService thumbnails;
    luciole::PreviewService preview(thumbnails);
    preview.show(entry(code, "text/x-c++src"), 512);
    finish(preview);
    TEST_CHECK(preview.snapshot().status == luciole::PreviewStatus::Ready && preview.snapshot().text == source);
    const auto highlights = preview.snapshot().highlights;
    if (bat || batcat) {
      TEST_CHECK(highlights && highlights->size() > 1);
      TEST_CHECK(
          source.substr(highlights->front().begin, highlights->front().end - highlights->front().begin) == "int"
      );
      TEST_CHECK(std::ranges::any_of(*highlights, [&](const auto& span) {
        return source.substr(span.begin, span.end - span.begin) == "// café <b>&</b>";
      }));
    } else {
      TEST_CHECK(!highlights);
    }

    const auto colored = preview.snapshot();
    preview.show(entry(code, "text/x-c++src"), 512, {}, "Dracula");
    finish(preview);
    const auto dracula = preview.snapshot();
    if (highlights) {
      TEST_CHECK(dracula.text == source && dracula.highlights);
      TEST_CHECK(std::ranges::any_of(*dracula.highlights, [](const auto& span) { return span.color > 7; }));
      preview.show(entry(code, "text/x-c++src"), 512, {}, "Missing bat theme");
      finish(preview);
      TEST_CHECK(preview.snapshot().highlights);
      TEST_CHECK(std::ranges::all_of(*preview.snapshot().highlights, [](const auto& span) { return span.color < 8; }));
    }
    preview.show(entry(plain), 512);
    finish(preview);
    TEST_CHECK(preview.snapshot().text == source && !preview.snapshot().highlights);

    luciole::FileIconCache icons;
    for (bool quick : {false, true}) {
      setPalette(luciole::defaultPalette(luciole::ColorScheme::Dark));
      FilePreviewView view(icons, quick, [] {}, [] {}, [] {});
      view.sync(colored, 500, 550);
      const auto* label = codeLabel(view);
      TEST_CHECK(label != nullptr);
      if (highlights) {
        const auto dark = label->text();
        setPalette(luciole::defaultPalette(luciole::ColorScheme::Light));
        TEST_CHECK(label->text() != dark);
        view.sync(colored, 500, 550, {}, "dark");
        TEST_CHECK(label->text() == dark);
        TEST_CHECK(label->color() == luciole::defaultPalette(luciole::ColorScheme::Dark).onSurface);
        view.sync(dracula, 500, 550, {}, "Dracula");
        TEST_CHECK(label->text() != dark);
        const auto themed = label->text();
        setPalette(luciole::defaultPalette(luciole::ColorScheme::Dark));
        TEST_CHECK(label->text() == themed);
        char* parsed = nullptr;
        TEST_CHECK(label->text().starts_with("<span"));
        TEST_CHECK(pango_parse_markup(label->text().c_str(), -1, 0, nullptr, &parsed, nullptr, nullptr));
        const luciole::GString displayed(parsed);
        TEST_CHECK(source == displayed.get());
      } else {
        TEST_CHECK(label->text() == source);
      }
      InputDispatcher dispatcher;
      dispatcher.setSceneRoot(&view);
      dispatcher.setFocus(dynamic_cast<PreviewText*>(label->parent()));
      TEST_CHECK(view.selectionKey(XKB_KEY_a, KeyMod::Ctrl));
      TEST_CHECK(label->text().contains("background="));
      view.sync(colored, 820, 660, {}, "auto", quick);
      TEST_CHECK(label->text().contains("background="));
      view.sync(preview.snapshot(), 500, 550);
      TEST_CHECK(label->text() == source);
    }
  }
} // namespace

int main() {
  rasterizedColorChecks();
  pointerSelectionChecks();
  const auto compact = luciole::previewStage(600, 620, true);
  const auto expanded = luciole::previewStage(880, 700, true, true);
  TEST_CHECK(expanded.width > compact.width && expanded.height > compact.height);
  const luciole::GString directory(g_dir_make_tmp("luciole-preview-syntax-test-XXXXXX", nullptr));
  TEST_CHECK(directory != nullptr);
  const std::filesystem::path root(directory.get());
  syntaxPreviewChecks(root);
  std::filesystem::remove_all(root);
}
