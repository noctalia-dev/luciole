#include "fs/trash_info.h"

#include "fs/filename.h"
#include "fs/gio_interop.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string_view>

luciole::TrashInfo luciole::readTrashInfo(GFileInfo* info) {
  TrashInfo result;
  if (g_file_info_get_attribute_type(info, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH) == G_FILE_ATTRIBUTE_TYPE_BYTE_STRING) {
    const char* path = g_file_info_get_attribute_byte_string(info, G_FILE_ATTRIBUTE_TRASH_ORIG_PATH);
    if (path != nullptr && g_path_is_absolute(path)) {
      result.original = Location::fromPath(path);
    }
  }
  if (g_file_info_get_attribute_type(info, G_FILE_ATTRIBUTE_TRASH_DELETION_DATE) == G_FILE_ATTRIBUTE_TYPE_STRING) {
    const char* date = g_file_info_get_attribute_string(info, G_FILE_ATTRIBUTE_TRASH_DELETION_DATE);
    if (date != nullptr && *date != '\0') {
      const GString valid(g_utf8_make_valid(date, -1));
      result.deletionDate = valid.get();
    }
  }
  return result;
}
std::string luciole::trashOriginalParentText(const TrashInfo& info) {
  if (!info.original) {
    return {};
  }
  const auto parent = info.original->parent();
  const auto path = parent ? parent->nativePath() : std::nullopt;
  return path ? filenameDisplayText(*path) : "";
}

namespace {
  bool isTrashDirectoryName(std::string_view name) {
    if (name == ".Trash") {
      return true;
    }
    static constexpr std::string_view prefix = ".Trash-";
    if (!name.starts_with(prefix) || name.size() == prefix.size()) {
      return false;
    }
    return std::ranges::all_of(name.substr(prefix.size()), [](char c) { return c >= '0' && c <= '9'; });
  }
  // The URI path, for boundary checks that must not touch provider vfuncs during listings.
  std::optional<std::string> uriPath(const luciole::Location& location) {
    const std::unique_ptr<GUri, void (*)(GUri*)> uri(
        g_uri_parse(location.uri().c_str(), G_URI_FLAGS_NONE, nullptr), &g_uri_unref
    );
    const char* path = uri ? g_uri_get_path(uri.get()) : nullptr;
    if (path == nullptr) {
      return std::nullopt;
    }
    return std::optional<std::string>(path);
  }
  // The last path segment, trailing slash trimmed.
  std::string_view uriLeaf(std::string_view path) {
    if (path.size() > 1 && path.ends_with('/')) {
      path.remove_suffix(1);
    }
    const auto slash = path.find_last_of('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
  }
} // namespace

std::optional<luciole::PhysicalTrashFolders> luciole::physicalTrashFolders(const Location& folder) {
  const auto path = uriPath(folder);
  if (!path) {
    return std::nullopt;
  }
  std::string_view rest{*path};
  if (rest.size() > 1 && rest.ends_with('/')) {
    rest.remove_suffix(1);
  }
  if (!rest.ends_with("/files")) {
    return std::nullopt;
  }
  rest.remove_suffix(std::string_view("/files").size());
  if (!isTrashDirectoryName(uriLeaf(rest))) {
    return std::nullopt;
  }
  std::string trashUri = folder.uri();
  if (trashUri.size() > 1 && trashUri.ends_with('/')) {
    trashUri.pop_back();
  }
  trashUri.resize(trashUri.size() - std::string_view("/files").size());
  const auto trashDir = Location::fromUri(trashUri);
  return PhysicalTrashFolders{.infoDir = trashDir.child("info"), .trashDir = trashDir};
}

bool luciole::isPhysicalTrashItem(const Location& location) {
  const auto parent = location.parent();
  return parent && physicalTrashFolders(*parent).has_value();
}

void luciole::removePhysicalTrashInfo(const Location& source) {
  const auto parent = source.parent();
  if (!parent) {
    return;
  }
  const auto dirs = physicalTrashFolders(*parent);
  if (!dirs) {
    return;
  }
  const auto path = uriPath(source);
  const std::string_view name = path ? uriLeaf(*path) : std::string_view{};
  if (name.empty()) {
    return;
  }
  GError* raw = nullptr;
  g_file_delete(gioFile(dirs->infoDir.child(std::string(name) + ".trashinfo")).get(), nullptr, &raw);
  g_clear_error(&raw);
}

std::optional<luciole::TrashInfo>
luciole::readPhysicalTrashInfo(const PhysicalTrashFolders& folders, const std::string& name) {
  char* rawContents = nullptr;
  gsize length = 0;
  if (!g_file_load_contents(
          gioFile(folders.infoDir.child(name + ".trashinfo")).get(), nullptr, &rawContents, &length, nullptr, nullptr
      )) {
    return std::nullopt;
  }
  const std::unique_ptr<char, void (*)(void*)> contents(rawContents, &g_free);
  const std::string_view text(rawContents, length);
  const auto parent = folders.trashDir.parent();
  TrashInfo result;
  bool hasOriginal = false;
  for (std::size_t start = 0; start < text.size() && (!hasOriginal || !result.deletionDate);) {
    const auto end = text.find('\n', start);
    const std::string_view line =
        text.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
    start = end == std::string_view::npos ? text.size() : end + 1;
    if (!hasOriginal && line.starts_with("Path=")) {
      const GString unescaped(g_uri_unescape_string(std::string(line.substr(std::strlen("Path="))).c_str(), nullptr));
      if (unescaped && parent && g_utf8_validate(unescaped.get(), -1, nullptr)) {
        result.original = parent->resolve(unescaped.get());
        hasOriginal = true;
      }
    } else if (!result.deletionDate && line.starts_with("DeletionDate=")) {
      const std::string_view value = line.substr(std::strlen("DeletionDate="));
      if (!value.empty()) {
        result.deletionDate = std::string(value);
      }
    }
  }
  if (!hasOriginal) {
    return std::nullopt;
  }
  return result;
}
