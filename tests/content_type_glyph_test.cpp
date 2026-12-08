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
      {"application/xml", "file-type-xml"},
      {"application/json", "file-code"},
      {"text/javascript", "file-type-js"},
      {"application/typescript", "file-type-ts"},
      {"text/rust", "file-type-rs"},
      {"application/x-php", "file-type-php"},
      {"application/sql", "file-type-sql"},
      {"text/x-tex", "file-typography"},
      {"text/x-patch", "file-diff"},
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
      {"application/illustrator", "file-ai"},
      {"image/gif", "photo"},
      {"audio/mpeg", "file-music"},
      {"video/mp4", "movie"},
      {"font/ttf", "file-typography"},
      {"application/x-font-ttf", "file-typography"},
      {"application/zip", "file-type-zip"},
      {"application/x-tar", "file-zip"},
      {"application/vnd.efi.iso", "file-zip"},
      {"application/vnd.sqlite3", "file-database"},
      {"application/vnd.dbf", "file-database"},
      {"application/x-x509-ca-cert", "file-certificate"},
      {"application/pkcs12", "file-certificate"},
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
  struct GenericCase {
    std::string_view contentType;
    std::string_view genericIconName;
    std::string_view glyph;
  };
  constexpr GenericCase kGenericCases[] = {
      {"application/x-compressed-tar", "package-x-generic", "file-zip"},
      {"application/vnd.efi.iso", "media-optical", "file-zip"},
      {"text/x-script", "text-x-script", "file-code"},
      {"application/xhtml+xml", "text-html", "file-type-html"},
      {"application/x-unknown", "x-office-document", "file-word"},
      {"application/x-unknown", "x-office-spreadsheet", "file-spreadsheet"},
      {"application/x-unknown", "x-office-presentation", "file-type-ppt"},
      {"application/x-unknown", "x-office-drawing", "file-ai"},
      {"application/x-unknown", "x-office-calendar", "file-time"},
      {"application/x-unknown", "x-office-address-book", "file-description"},
      {"application/x-unknown", "application-x-executable", "file-code"},
      {"application/x-unknown", "text-x-generic", "file-text"},
      {"application/x-unknown", "model-x-generic", "file-3d"},
      {"application/vnd.ms-excel.sheet.macroenabled.12", "x-office-spreadsheet", "file-type-xls"},
      {"image/png", "text-x-generic", "file-type-png"},
      {"text/x-unknown", "application-x-generic", "file-text"},
      {"image/x-unknown", "image-x-generic", "photo"},
      {"application/x-unknown", "application-x-generic", "file-unknown"},
      {"application/x-unknown", "", "file-unknown"},
  };
} // namespace

int main() {
  for (const auto& testCase : kCases) {
    const auto glyph = luciole::contentTypeGlyph(testCase.contentType);
    TEST_CHECK(glyph == testCase.glyph);
    TEST_CHECK(GlyphRegistry::contains(glyph));
  }
  for (const auto& testCase : kGenericCases) {
    const auto glyph = luciole::contentTypeGlyph(testCase.contentType, testCase.genericIconName);
    TEST_CHECK(glyph == testCase.glyph);
    TEST_CHECK(GlyphRegistry::contains(glyph));
  }
  TEST_CHECK(luciole::genericIconGlyph("text-x-script") == "file-code");
  TEST_CHECK(luciole::genericIconGlyph("application-x-generic").empty());
  std::println("Content type glyph mapping passed");
}
