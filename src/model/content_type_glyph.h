#pragma once

#include <string_view>

namespace luciole {
  namespace detail {
    struct ContentTypeGlyphMapping {
      std::string_view contentType;
      std::string_view glyph;
    };
    // Tabler file glyphs cover most types; book, movie, package and photo are the deliberate exceptions.
    inline constexpr ContentTypeGlyphMapping kContentTypeGlyphs[] = {
        {"text/plain", "file-type-txt"},
        {"text/html", "file-type-html"},
        {"text/css", "file-type-css"},
        {"text/csv", "file-type-csv"},
        {"application/csv", "file-type-csv"},
        {"text/xml", "file-type-xml"},
        {"application/xml", "file-type-xml"},
        {"application/json", "file-code"},
        {"application/jsonl", "file-code"},
        {"application/x-ndjson", "file-code"},
        {"application/yaml", "file-code"},
        {"application/x-yaml", "file-code"},
        {"text/yaml", "file-code"},
        {"text/x-yaml", "file-code"},
        {"application/toml", "file-code"},
        {"application/x-toml", "file-code"},
        {"text/toml", "file-code"},
        {"text/x-toml", "file-code"},
        {"text/x-tex", "file-typography"},
        {"application/x-tex", "file-typography"},
        {"text/x-diff", "file-diff"},
        {"text/x-patch", "file-diff"},
        {"application/x-patch", "file-diff"},
        {"text/calendar", "file-time"},
        {"text/vcard", "file-description"},
        {"message/rfc822", "file-description"},
        {"application/rtf", "file-description"},
        {"text/rtf", "file-description"},
        {"application/x-desktop", "file-settings"},
        {"application/x-shellscript", "file-code"},
        {"text/x-shellscript", "file-code"},
        {"application/x-sh", "file-code"},
        {"application/x-nix", "file-code"},
        {"text/x-nix", "file-code"},
        {"text/x-makefile", "file-code"},
        {"text/x-cmake", "file-code"},
        {"application/x-meson", "file-code"},
        {"text/x-meson", "file-code"},
        {"text/x-python", "file-code"},
        {"application/x-python", "file-code"},
        {"text/x-csrc", "file-code"},
        {"text/x-chdr", "file-code"},
        {"text/x-c++src", "file-code"},
        {"text/x-c++hdr", "file-code"},
        {"text/x-java", "file-code"},
        {"text/x-go", "file-code"},
        {"text/x-csharp", "file-code"},
        {"application/x-ruby", "file-code"},
        {"text/x-ruby", "file-code"},
        {"application/x-perl", "file-code"},
        {"text/x-perl", "file-code"},
        {"application/x-lua", "file-code"},
        {"text/x-lua", "file-code"},
        {"text/javascript", "file-type-js"},
        {"application/javascript", "file-type-js"},
        {"application/ecmascript", "file-type-js"},
        {"text/ecmascript", "file-type-js"},
        {"application/typescript", "file-type-ts"},
        {"text/typescript", "file-type-ts"},
        {"text/x-typescript", "file-type-ts"},
        {"text/jsx", "file-type-jsx"},
        {"text/tsx", "file-type-tsx"},
        {"text/x-vue", "file-type-vue"},
        {"text/rust", "file-type-rs"},
        {"text/x-rust", "file-type-rs"},
        {"application/x-php", "file-type-php"},
        {"text/x-php", "file-type-php"},
        {"application/x-httpd-php", "file-type-php"},
        {"application/sql", "file-type-sql"},
        {"text/x-sql", "file-type-sql"},
        {"application/pdf", "file-type-pdf"},
        {"application/msword", "file-type-doc"},
        {"application/epub+zip", "book"},
        {"application/x-mobipocket-ebook", "book"},
        {"image/png", "file-type-png"},
        {"image/jpeg", "file-type-jpg"},
        {"image/svg+xml", "file-type-svg"},
        {"image/bmp", "file-type-bmp"},
        {"image/x-bmp", "file-type-bmp"},
        {"image/vnd.adobe.illustrator", "file-ai"},
        {"application/illustrator", "file-ai"},
        {"application/postscript", "file-ai"},
        {"image/x-eps", "file-ai"},
        {"application/zip", "file-type-zip"},
        {"application/x-zip-compressed", "file-type-zip"},
        {"application/x-tar", "file-zip"},
        {"application/gzip", "file-zip"},
        {"application/x-gzip", "file-zip"},
        {"application/x-bzip2", "file-zip"},
        {"application/x-xz", "file-zip"},
        {"application/x-lzma", "file-zip"},
        {"application/x-7z-compressed", "file-zip"},
        {"application/vnd.rar", "file-zip"},
        {"application/x-rar", "file-zip"},
        {"application/zstd", "file-zip"},
        {"application/x-lz4", "file-zip"},
        {"application/x-lzip", "file-zip"},
        {"application/x-compress", "file-zip"},
        {"application/x-iso9660-image", "file-zip"},
        {"application/x-cd-image", "file-zip"},
        {"application/vnd.sqlite3", "file-database"},
        {"application/x-sqlite3", "file-database"},
        {"application/x-dbf", "file-database"},
        {"application/x-hdf", "file-database"},
        {"application/x-netcdf", "file-database"},
        {"application/vnd.apache.parquet", "file-database"},
        {"application/x-parquet", "file-database"},
        {"application/x-x509-ca-cert", "file-certificate"},
        {"application/pkix-cert", "file-certificate"},
        {"application/pgp-keys", "file-certificate"},
        {"application/pgp-signature", "file-certificate"},
        {"application/x-pkcs12", "file-certificate"},
        {"application/x-pkcs7-certificates", "file-certificate"},
        {"application/x-3ds", "file-3d"},
        {"application/x-blender", "file-3d"},
        {"application/x-stl", "file-3d"},
        {"application/sla", "file-3d"},
        {"application/vnd.debian.binary-package", "package"},
        {"application/x-rpm", "package"},
        {"application/vnd.android.package-archive", "package"},
        {"application/vnd.flatpak", "package"},
        {"application/vnd.flatpak.ref", "package"},
        {"application/vnd.flatpak.repo", "package"},
    };
    struct GenericIconGlyphMapping {
      std::string_view iconName;
      std::string_view glyph;
    };
    // GIO generic icon names cover unlisted categories; the family prefixes stay as the last fallback.
    inline constexpr GenericIconGlyphMapping kGenericIconGlyphs[] = {
        {"text-x-generic", "file-text"},
        {"text-x-script", "file-code"},
        {"image-x-generic", "photo"},
        {"audio-x-generic", "file-music"},
        {"video-x-generic", "movie"},
        {"font-x-generic", "file-typography"},
        {"model-x-generic", "file-3d"},
        {"text-html", "file-type-html"},
        {"package-x-generic", "file-zip"},
        {"x-office-document", "file-word"},
        {"x-office-spreadsheet", "file-spreadsheet"},
        {"x-office-presentation", "file-type-ppt"},
        {"x-office-drawing", "file-ai"},
        {"x-office-calendar", "file-time"},
        {"x-office-address-book", "file-description"},
        {"media-optical", "file-zip"},
        {"application-x-executable", "file-code"},
    };
  } // namespace detail

  // Maps a GIO generic icon name to a shared glyph; empty when the name is not covered.
  constexpr std::string_view genericIconGlyph(std::string_view genericIconName) {
    for (const auto& mapping : detail::kGenericIconGlyphs) {
      if (mapping.iconName == genericIconName) {
        return mapping.glyph;
      }
    }
    return {};
  }

  // Exact MIME types and MIME-family rules win; the generic icon name covers unlisted types, and the
  // family prefixes remain when it is absent. Unknown types use file-unknown.
  constexpr std::string_view contentTypeGlyph(std::string_view contentType, std::string_view genericIconName) {
    for (const auto& mapping : detail::kContentTypeGlyphs) {
      if (mapping.contentType == contentType) {
        return mapping.glyph;
      }
    }
    if (contentType.starts_with("application/vnd.openxmlformats-officedocument.wordprocessingml.")) {
      return "file-type-docx";
    }
    if (contentType.starts_with("application/vnd.openxmlformats-officedocument.spreadsheetml.")) {
      return "file-spreadsheet";
    }
    if (contentType.starts_with("application/vnd.openxmlformats-officedocument.presentationml.")) {
      return "file-type-ppt";
    }
    if (contentType.starts_with("application/vnd.ms-word")) {
      return "file-type-doc";
    }
    if (contentType.starts_with("application/vnd.ms-excel")) {
      return "file-type-xls";
    }
    if (contentType.starts_with("application/vnd.ms-powerpoint")) {
      return "file-type-ppt";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.text")) {
      return "file-word";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.spreadsheet")) {
      return "file-spreadsheet";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.presentation")) {
      return "file-type-ppt";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.graphics")) {
      return "file-ai";
    }
    if (contentType.starts_with("application/vnd.oasis.opendocument.database")) {
      return "file-database";
    }
    if (const auto generic = genericIconGlyph(genericIconName); !generic.empty()) {
      return generic;
    }
    if (contentType.starts_with("text/")) {
      return "file-text";
    }
    if (contentType.starts_with("image/")) {
      return "photo";
    }
    if (contentType.starts_with("audio/")) {
      return "file-music";
    }
    if (contentType.starts_with("video/")) {
      return "movie";
    }
    if (contentType.starts_with("font/")
        || contentType.starts_with("application/font-")
        || contentType.starts_with("application/x-font-")) {
      return "file-typography";
    }
    if (contentType.starts_with("model/")) {
      return "file-3d";
    }
    return "file-unknown";
  }

  // MIME-only variant for callers without a generic icon name.
  constexpr std::string_view contentTypeGlyph(std::string_view contentType) {
    return contentTypeGlyph(contentType, {});
  }
} // namespace luciole
