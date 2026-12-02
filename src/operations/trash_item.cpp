#include "operations/trash_item.h"

#include "fs/gio_interop.h"
#include "i18n/i18n.h"

#include <filesystem>
#include <set>
#include <string_view>

namespace {
  constexpr const char* attributes =
      "standard::name,standard::display-name,standard::type,standard::is-symlink,standard::size,"
      "time::modified,id::file,id::filesystem,etag::value,trash::orig-path,trash::deletion-date";

  luciole::TrashItemInfo readInfo(GFileInfo* info) {
    const auto attribute = [info](const char* name, bool bytes = false) -> std::optional<std::string> {
      if (g_file_info_get_attribute_type(info, name)
          != (bytes ? G_FILE_ATTRIBUTE_TYPE_BYTE_STRING : G_FILE_ATTRIBUTE_TYPE_STRING)) {
        return std::nullopt;
      }
      const char* value =
          bytes ? g_file_info_get_attribute_byte_string(info, name) : g_file_info_get_attribute_string(info, name);
      return value && *value ? std::optional<std::string>(value) : std::nullopt;
    };
    const auto number = [info](const char* name) -> std::optional<std::uint64_t> {
      return g_file_info_has_attribute(info, name) ? std::optional(g_file_info_get_attribute_uint64(info, name))
                                                   : std::nullopt;
    };
    return {
        .id = luciole::readFileIdentity(info),
        .type = luciole::fileType(g_file_info_get_file_type(info)),
        .symlink = g_file_info_get_is_symlink(info) != FALSE,
        .size = number(G_FILE_ATTRIBUTE_STANDARD_SIZE),
        .modified = number(G_FILE_ATTRIBUTE_TIME_MODIFIED),
        .etag = attribute(G_FILE_ATTRIBUTE_ETAG_VALUE),
        .original = attribute(G_FILE_ATTRIBUTE_TRASH_ORIG_PATH, true),
        .deleted = attribute(G_FILE_ATTRIBUTE_TRASH_DELETION_DATE)
    };
  }

  [[noreturn]] void throwGio(const luciole::GErrorPtr& error, const std::string& fallback) {
    if (error) {
      throw luciole::FileErrorException(luciole::fileError(*error));
    }
    luciole::throwFileError(luciole::FileErrorKind::Other, fallback);
  }
} // namespace

luciole::TrashItemIdentity luciole::TrashItemInfo::identity() const {
  if (!id || type == FileType::Unknown) {
    throwFileError(
        FileErrorKind::Unsupported, i18n::tr("operations.trash-item.trash-service-cannot-identify-these-items")
    );
  }
  return {.id = *id, .type = type, .symlink = symlink, .etag = etag, .original = original, .deleted = deleted};
}

bool luciole::isTopLevelTrashItem(const Location& location) {
  return location.isTrash() && location.parent() == Location::trash();
}

namespace {
  std::optional<std::string> originalToken(const luciole::Location& location) {
    if (const auto path = location.nativePath()) {
      return path;
    }
    return location.uri();
  }
} // namespace

luciole::TrashItemIdentity luciole::readTrashItemIdentity(const DirectoryEntry& entry) {
  auto identity = entry.identity();
  if (!identity || entry.type == FileType::Unknown) {
    throwFileError(
        FileErrorKind::Unsupported, i18n::tr("operations.trash-item.trash-service-cannot-identify-these-items")
    );
  }
  return {
      .id = std::move(*identity),
      .type = entry.type,
      .symlink = entry.symlink,
      .etag = entry.etag(),
      .original = entry.trashInfo().original ? originalToken(*entry.trashInfo().original) : std::nullopt,
      .deleted = entry.trashInfo().deletionDate
  };
}

luciole::TrashItemInfo luciole::queryTrashItem(const Location& location, const CancelToken& token, bool follow) {
  GError* raw = nullptr;
  const GioPtr<GFileInfo> info(g_file_query_info(
      gioFile(location).get(), attributes, follow ? G_FILE_QUERY_INFO_NONE : G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
      gioCancellable(token), &raw
  ));
  const GErrorPtr error(raw);
  if (!info) {
    throwGio(error, i18n::tr("operations.trash-item.could-not-read-item"));
  }
  auto result = readInfo(info.get());
  if (!result.original && isPhysicalTrashItem(location)) {
    const auto parent = location.parent();
    const auto name = location.basename();
    if (parent && name) {
      if (const auto dirs = physicalTrashFolders(*parent)) {
        if (const auto trash = readPhysicalTrashInfo(*dirs, *name)) {
          result.original = trash->original ? originalToken(*trash->original) : std::nullopt;
          result.deleted = trash->deletionDate;
        }
      }
    }
  }
  return result;
}

std::vector<luciole::TrashItem> luciole::listTrashItems(const CancelToken& token) {
  const auto trash = Location::trash();
  const auto root = gioFile(trash);
  GError* raw = nullptr;
  const GioPtr<GFileEnumerator> enumerator(g_file_enumerate_children(
      root.get(), attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, gioCancellable(token), &raw
  ));
  const GErrorPtr error(raw);
  if (!enumerator) {
    throwGio(error, i18n::tr("operations.trash-item.could-not-read-trash"));
  }
  std::vector<TrashItem> items;
  std::set<std::string> names;
  for (;;) {
    raw = nullptr;
    const GioPtr<GFileInfo> info(g_file_enumerator_next_file(enumerator.get(), gioCancellable(token), &raw));
    const GErrorPtr nextError(raw);
    if (nextError) {
      throw FileErrorException(fileError(*nextError));
    }
    if (!info) {
      break;
    }
    const char* name = g_file_info_get_name(info.get());
    if (name == nullptr
        || *name == '\0'
        || std::string_view(name).contains('/')
        || std::string_view(name) == "."
        || std::string_view(name) == ".."
        || !names.insert(name).second) {
      throwFileError(FileErrorKind::Other, i18n::tr("operations.trash-item.trash-service-returned-invalid-item"));
    }
    auto location = trash.child(name);
    if (!location.isTrash() || location.parent() != trash) {
      throwFileError(FileErrorKind::Other, i18n::tr("operations.trash-item.trash-service-returned-item-outside-trash"));
    }
    const char* display = g_file_info_get_display_name(info.get());
    const GString valid(g_utf8_make_valid(display != nullptr ? display : name, -1));
    items.push_back({std::move(location), valid.get(), readInfo(info.get()).identity()});
  }
  raw = nullptr;
  const bool closed = g_file_enumerator_close(enumerator.get(), gioCancellable(token), &raw);
  const GErrorPtr closeError(raw);
  if (!closed) {
    throwGio(closeError, i18n::tr("operations.trash-item.could-not-finish-reading-trash"));
  }
  std::set<std::pair<std::string, std::string>> listed;
  for (const auto& item : items) {
    listed.insert({item.identity.id.filesystem, item.identity.id.file});
  }
  for (const auto& trashDir : registeredTrashFolders(token)) {
    if (token.cancelled()) {
      break;
    }
    const auto filesDir = trashDir.child("files");
    const GioPtr<GFile> files(gioFile(filesDir));
    raw = nullptr;
    const GioPtr<GFileEnumerator> walker(g_file_enumerate_children(
        files.get(), attributes, G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS, gioCancellable(token), &raw
    ));
    const GErrorPtr walkError(raw);
    if (!walker) {
      continue;
    }
    for (;;) {
      raw = nullptr;
      const GioPtr<GFileInfo> info(g_file_enumerator_next_file(walker.get(), gioCancellable(token), &raw));
      const GErrorPtr nextError(raw);
      if (nextError || !info) {
        break;
      }
      const char* name = g_file_info_get_name(info.get());
      if (name == nullptr || *name == '\0' || std::string_view(name).contains('/')) {
        continue;
      }
      std::optional<luciole::TrashItemIdentity> identity;
      try {
        identity = queryTrashItem(filesDir.child(name), token).identity();
      } catch (const std::exception&) {
        continue;
      }
      if (!identity || !listed.insert({identity->id.filesystem, identity->id.file}).second) {
        continue; // Already listed by the provider enumeration (same file, other view).
      }
      const auto location = filesDir.child(name);
      const GString valid(g_utf8_make_valid(name, -1));
      items.push_back({location, valid.get(), *identity});
    }
  }
  return items;
}
