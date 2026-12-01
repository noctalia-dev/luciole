#include "operations/permission_target.h"

#include "fs/gio_interop.h"
#include "i18n/i18n.h"
#include "operations/permission_accounts.h"

#include <fcntl.h>
#include <sys/statvfs.h>
#include <unistd.h>

namespace {
  [[noreturn]] void changed(const std::string& message) {
    luciole::throwFileError(luciole::FileErrorKind::Changed, message);
  }
  luciole::FileType typeFromMode(mode_t mode) {
    return S_ISDIR(mode) ? luciole::FileType::Directory
        : S_ISLNK(mode)  ? luciole::FileType::Symlink
        : S_ISREG(mode)  ? luciole::FileType::Regular
                         : luciole::FileType::Special;
  }
} // namespace

bool luciole::samePermissions(const struct stat& a, const struct stat& b) {
  return a.st_uid == b.st_uid && a.st_gid == b.st_gid && (a.st_mode & 07777) == (b.st_mode & 07777);
}

luciole::PermissionTarget::PermissionTarget(DirectoryEntry entry)
    : entry(std::move(entry)), path(*this->entry.location().nativePath()),
      fd(checkedFd(::open(path.c_str(), O_PATH | O_NOFOLLOW | O_CLOEXEC))), baseline(statFd(fd.get())) {}

luciole::PermissionTarget::PermissionTarget(
    DirectoryEntry entry, int descriptor, std::vector<std::shared_ptr<PermissionTarget>> ancestors
)
    : entry(std::move(entry)), path(*this->entry.location().nativePath()), fd(checkedFd(descriptor)),
      baseline(statFd(fd.get())), identified(true), ancestors(std::move(ancestors)) {
  this->entry.type = typeFromMode(baseline.st_mode);
  this->entry.symlink = S_ISLNK(baseline.st_mode);
  this->entry.setIdentity(std::nullopt); // Identified directly by the held native descriptor.
}

bool luciole::PermissionTarget::current() const {
  struct stat value{};
  return ::lstat(path.c_str(), &value) == 0 && sameIdentity(value, baseline);
}

void luciole::PermissionTarget::validate() const {
  for (const auto& ancestor : ancestors) {
    if (!ancestor->current() || !samePermissions(statFd(ancestor->fd.get()), ancestor->baseline)) {
      changed(i18n::tr("operations.permission-target.containing-folder-changed-reopen-properties"));
    }
  }
  if (!identified) {
    throwFileError(
        FileErrorKind::Unsupported, i18n::tr("operations.permission-target.captured-item-has-no-provider-identity")
    );
  }
  if (!current()) {
    changed(i18n::tr("operations.permission-target.item-moved-or-was-replaced-reopen"));
  }
  if (!samePermissions(statFd(fd.get()), baseline)) {
    changed(i18n::tr("operations.permission-target.permissions-or-ownership-changed-elsewhere-reopen"));
  }
  if (aclBaseline && aclBaseline->supported && !sameAcl(inspectAcl(fd.get()), *aclBaseline)) {
    changed(i18n::tr("operations.permission-target.access-control-changed-elsewhere-reopen-properties"));
  }
}

luciole::PermissionInfo luciole::PermissionTarget::inspect(bool names) const {
  const auto value = statFd(fd.get());
  const bool root = ::geteuid() == 0, owned = value.st_uid == ::geteuid();
  struct statvfs filesystem{};
  const bool readOnly = ::statvfs(("/proc/self/fd/" + std::to_string(fd.get())).c_str(), &filesystem) == 0
      && (filesystem.f_flag & ST_RDONLY) != 0;
  const bool valid = current(), editable = identified && valid && !readOnly;
  PermissionInfo info{
      .mode = value.st_mode & 07777,
      .owner = value.st_uid,
      .group = value.st_gid,
      .ownerName = {},
      .groupName = {},
      .canMode = editable && (root || owned) && !S_ISLNK(value.st_mode),
      .canOwner = editable && root,
      .canGroup = editable && (root || owned),
      .symlink = S_ISLNK(value.st_mode),
      .multipleLinks = S_ISREG(value.st_mode) && value.st_nlink > 1,
      .current = valid,
      .directory = S_ISDIR(value.st_mode),
      .acl = aclView,
      .reason = {}
  };
  // Display names are optional; unavailable account services must not hide known IDs/mode.
  try {
    if (names) {
      info.ownerName = accountName(info.owner, AccountKind::User);
    }
  } catch (const std::exception&) {
  }
  try {
    if (names) {
      info.groupName = accountName(info.group, AccountKind::Group);
    }
  } catch (const std::exception&) {
  }
  if (!valid) {
    info.reason = i18n::tr("operations.permission-target.item-moved-or-was-replaced-reopen");
  } else if (!identified) {
    info.reason = i18n::tr("operations.permission-target.this-provider-does-not-identify-captured");
  } else if (readOnly) {
    info.reason = i18n::tr("operations.permission-target.this-filesystem-is-read-only");
  } else if (!root && !owned) {
    info.reason = i18n::tr("operations.permission-target.only-owner-or-administrator-can-change");
  } else if (info.symlink) {
    info.reason = i18n::tr("operations.permission-target.link-permissions-cannot-be-edited-ownership");
  }
  return info;
}

void luciole::PermissionTarget::loadAcl(bool adopt) {
  auto value = inspectAcl(fd.get());
  const auto basic = inspect(false);
  value.editable = value.supported
      && basic.canMode
      && samePermissions(statFd(fd.get()), baseline)
      && (adopt || (aclBaseline && sameAcl(value, *aclBaseline)));
  if (value.supported && !value.editable) {
    value.message = basic.reason.empty()
        ? i18n::tr("operations.permission-target.access-control-changed-reopen-properties")
        : basic.reason;
  }
  if (adopt) {
    aclBaseline = value;
  }
  aclView = std::make_shared<const AclInfo>(std::move(value));
}

std::shared_ptr<luciole::PermissionTarget>
luciole::preparePermissionTarget(const DirectoryEntry& entry, bool captureCurrentLocation) {
  const auto location = entry.location();
  if (!location.nativePath() || location.isTrash()) {
    throwFileError(
        FileErrorKind::Unsupported, i18n::tr("operations.permission-target.permission-editing-is-available-for-native")
    );
  }
  auto target = std::make_shared<PermissionTarget>(entry);
  const GioPtr<GFileInfo> info(g_file_query_info(
      gioFile(location).get(), "id::file,id::filesystem,unix::device,unix::inode", G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,
      nullptr, nullptr
  ));
  const auto identity = entry.identity();
  if (!info || !target->current() || (identity && readFileIdentity(info.get()) != identity)) {
    changed(i18n::tr("operations.permission-target.item-changed-reopen-properties"));
  }
  if (g_file_info_has_attribute(info.get(), "unix::device")
      && g_file_info_has_attribute(info.get(), "unix::inode")
      && (g_file_info_get_attribute_uint32(info.get(), "unix::device") != target->baseline.st_dev
          || g_file_info_get_attribute_uint64(info.get(), "unix::inode") != target->baseline.st_ino)) {
    changed(i18n::tr("operations.permission-target.item-changed-reopen-properties"));
  }
  target->identified = identity.has_value() || (captureCurrentLocation && readFileIdentity(info.get()).has_value());
  return target;
}
