#include "model/content_type_glyph.h"
#include "render/text/glyph_registry.h"
#include "test_check.h"

#include <print>
#include <string_view>

namespace {
  struct Case {
    std::string_view contentType;
    std::string_view glyph;
  };
  constexpr Case kCases[] = {
      {"text/plain", "file-type-txt"},
      {"text/markdown", "file-text"},
      {"text/html", "file-type-html"},
      {"text/css", "file-type-css"},
      {"text/csv", "file-type-csv"},
      {"text/xml", "file-type-xml"},
      {"application/json", "file-code"},
      {"text/javascript", "file-type-js"},
      {"application/typescript", "file-type-ts"},
      {"text/jsx", "file-type-jsx"},
      {"text/tsx", "file-type-tsx"},
      {"text/x-vue", "file-type-vue"},
      {"text/rust", "file-type-rs"},
      {"application/x-php", "file-type-php"},
      {"application/sql", "file-type-sql"},
      {"text/x-tex", "file-typography"},
      {"text/x-diff", "file-diff"},
      {"text/calendar", "file-time"},
      {"text/vcard", "file-description"},
      {"application/x-desktop", "file-settings"},
      {"application/pdf", "file-type-pdf"},
      {"application/msword", "file-type-doc"},
      {"application/vnd.openxmlformats-officedocument.wordprocessingml.document", "file-type-docx"},
      {"application/vnd.oasis.opendocument.text", "file-word"},
      {"application/vnd.ms-excel", "file-type-xls"},
      {"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet", "file-spreadsheet"},
      {"application/vnd.oasis.opendocument.spreadsheet", "file-spreadsheet"},
      {"application/vnd.oasis.opendocument.presentation", "file-type-ppt"},
      {"application/vnd.ms-excel.sheet.macroenabled.12", "file-type-xls"},
      {"application/vnd.ms-powerpoint", "file-type-ppt"},
      {"application/epub+zip", "book"},
      {"image/png", "file-type-png"},
      {"image/jpeg", "file-type-jpg"},
      {"image/svg+xml", "file-type-svg"},
      {"image/bmp", "file-type-bmp"},
      {"image/vnd.adobe.illustrator", "file-ai"},
      {"image/gif", "photo"},
      {"audio/mpeg", "file-music"},
      {"video/mp4", "movie"},
      {"font/ttf", "file-typography"},
      {"application/x-font-ttf", "file-typography"},
      {"application/zip", "file-type-zip"},
      {"application/x-tar", "file-zip"},
      {"application/vnd.sqlite3", "file-database"},
      {"application/x-x509-ca-cert", "file-certificate"},
      {"model/gltf-binary", "file-3d"},
      {"application/vnd.debian.binary-package", "package"},
      {"application/octet-stream", "file-unknown"},
      {"text/x-unknown", "file-text"},
      {"image/x-unknown", "photo"},
      {"video/x-unknown", "movie"},
      {"audio/x-unknown", "file-music"},
      {"font/x-unknown", "file-typography"},
      {"model/x-unknown", "file-3d"},
      {"", "file-unknown"},
  };
} // namespace

int main() {
  for (const auto& testCase : kCases) {
    const auto glyph = luciole::contentTypeGlyph(testCase.contentType);
    TEST_CHECK(glyph == testCase.glyph);
    TEST_CHECK(GlyphRegistry::contains(glyph));
    const bool exception = glyph == "photo" || glyph == "movie" || glyph == "book" || glyph == "package";
    TEST_CHECK(glyph.starts_with("file-") || exception);
  }
  std::println("Content type glyph mapping passed");
}
