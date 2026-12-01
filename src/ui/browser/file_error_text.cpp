#include "ui/browser/file_error_text.h"

#include "i18n/i18n.h"

std::string luciole::fileErrorText(const FileError& error) {
  if (!error.message.empty()) {
    return error.message;
  }
  using Kind = FileErrorKind;
  switch (error.kind) {
  case Kind::Missing:
    return i18n::tr("ui.file-error-text.item-is-no-longer-available");
  case Kind::Denied:
    return i18n::tr("ui.file-error-text.permission-denied");
  case Kind::NotDirectory:
    return i18n::tr("ui.file-error-text.not-folder");
  case Kind::IsDirectory:
    return i18n::tr("ui.file-error-text.item-is-folder");
  case Kind::Exists:
    return i18n::tr("ui.file-error-text.item-with-that-name-already-exists");
  case Kind::NotEmpty:
    return i18n::tr("ui.file-error-text.folder-is-not-empty");
  case Kind::NameTooLong:
    return i18n::tr("ui.file-error-text.name-is-too-long");
  case Kind::NoSpace:
    return i18n::tr("ui.file-error-text.there-is-not-enough-space");
  case Kind::ReadOnly:
    return i18n::tr("ui.file-error-text.location-is-read-only");
  case Kind::InvalidArgument:
    return i18n::tr("ui.file-error-text.request-is-not-valid");
  case Kind::WouldRecurse:
    return i18n::tr("ui.file-error-text.folder-cannot-be-placed-inside-itself");
  case Kind::WouldMerge:
    return i18n::tr("ui.file-error-text.folders-would-have-to-be");
  case Kind::NotMounted:
    return i18n::tr("ui.file-error-text.location-is-not-mounted");
  case Kind::Unavailable:
    return i18n::tr("ui.file-error-text.location-is-unavailable");
  case Kind::Unsupported:
    return i18n::tr("ui.file-error-text.this-operation-is-not-supported");
  case Kind::Changed:
    return i18n::tr("ui.file-error-text.item-changed-try-again");
  case Kind::Cancelled:
    return i18n::tr("common.cancelled-sentence");
  case Kind::Other:
    break;
  }
  return i18n::tr("ui.file-error-text.operation-failed");
}

std::string luciole::fileErrorText(const std::optional<FileError>& error) {
  return error ? fileErrorText(*error) : std::string{};
}

std::string luciole::nameErrorText(const FileError& error, std::string_view missing) {
  using Kind = FileErrorKind;
  switch (error.kind) {
  case Kind::Exists:
  case Kind::NotEmpty:
    return i18n::tr("ui.file-error-text.item-with-that-name-already-exists");
  case Kind::NameTooLong:
    return i18n::tr("ui.file-error-text.name-is-too-long-for");
  case Kind::Denied:
    return i18n::tr("ui.file-error-text.permission-denied");
  case Kind::Missing:
    return missing.empty() ? i18n::tr("ui.file-error-text.item-or-its-folder-is") : std::string(missing);
  default:
    return fileErrorText(error);
  }
}
