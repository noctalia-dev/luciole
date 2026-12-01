#include "ui/controls/folder_totals_view.h"

#include "fs/gio_ptr.h"
#include "i18n/i18n.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/label.h"
#include "ui/style.h"

#include <algorithm>
#include <format>

FolderTotalsView::FolderTotalsView(
    std::span<const luciole::DirectoryEntry> targets, bool start, std::function<void()> requestSync
)
    : m_targets(targets.begin(), targets.end()) {
  setDirection(FlexDirection::Vertical);
  setAlign(FlexAlign::Stretch);
  setGap(Style::spaceXs);
  const auto literal = [](Label& label) { label.setUseMarkup(false); };
  addChild(
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm},
          ui::label(
              {.text = i18n::tr("ui.folder-totals-view.contents"),
               .fontSize = Style::fontSizeTitle,
               .fontWeight = FontWeight::Bold,
               .color = colorSpecFromRole(ColorRole::OnSurface),
               .flexGrow = 1}
          ),
          ui::button(
              {.out = &m_stop,
               .text = i18n::tr("ui.folder-totals-view.stop"),
               .controlHeight = Style::controlHeightSm,
               .variant = ButtonVariant::Default,
               .tooltip = i18n::tr("ui.folder-totals-view.stop-calculating-folder-contents"),
               .onClick =
                   [this, requestSync] {
                     m_service.cancel();
                     requestSync();
                   }}
          ),
          ui::button(
              {.out = &m_calculate,
               .text = i18n::tr("ui.folder-totals-view.calculate"),
               .controlHeight = Style::controlHeightSm,
               .variant = ButtonVariant::Default,
               .tooltip = i18n::tr("ui.folder-totals-view.calculate-folder-contents"),
               .onClick = [this, requestSync] {
                 (void)m_service.start(m_targets);
                 requestSync();
               }}
          )
      )
  );
  addChild(
      ui::label(
          {.out = &m_status,
           .text = i18n::tr("ui.folder-totals-view.calculating"),
           .fontSize = Style::fontSizeCaption,
           .maxLines = 3,
           .configure = literal}
      )
  );
  addChild(ui::label({.out = &m_counts, .fontSize = Style::fontSizeCaption, .maxLines = 3, .configure = literal}));
  addChild(ui::label({.out = &m_freeSpace, .fontSize = Style::fontSizeCaption, .maxLines = 2, .configure = literal}));
  addChild(
      ui::label(
          {.out = &m_note,
           .fontSize = Style::fontSizeCaption,
           .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
           .maxLines = 8,
           .configure = literal}
      )
  );
  m_service.setChangedCallback(std::move(requestSync));
  if (start) {
    (void)m_service.start(m_targets);
  }
  m_freeSpace->setVisible(false);
  m_freeSpace->setParticipatesInLayout(false);
}

std::string folderTotalsSizeText(const luciole::FolderTotalsSnapshot& value) {
  if (value.overflow) {
    return i18n::tr("ui.folder-totals-view.size-overflow");
  }
  if (value.bytes == 0 && value.partial()) {
    return i18n::tr("ui.folder-totals-view.size-unknown");
  }
  const luciole::GString size(g_format_size_full(value.bytes, G_FORMAT_SIZE_IEC_UNITS));
  return value.bytes < 1024 ? std::string(size.get())
                            : i18n::tr("ui.folder-totals-view.size-bytes", "size", size.get(), "bytes", value.bytes);
}

std::string folderTotalsCountsText(const luciole::FolderTotalsSnapshot& value) {
  std::string counts = i18n::trp("ui.folder-totals-view.files", value.files)
      + " · "
      + i18n::trp("ui.folder-totals-view.folders", value.folders);
  if (value.links) {
    counts += " · " + i18n::trp("ui.folder-totals-view.links", value.links);
  }
  if (value.other) {
    counts += " · " + i18n::trp("ui.folder-totals-view.other", value.other);
  }
  return counts;
}

void FolderTotalsView::sync(float width) {
  const auto& value = m_service.snapshot();
  const bool running = m_service.busy();
  const char* phase = running
      ? (value.cancelRequested ? "ui.folder-totals-view.stopping" : "ui.folder-totals-view.calculating")
      : value.phase == luciole::FolderTotalsPhase::Cancelled ? "ui.folder-totals-view.stopped-partial-result"
      : value.partial()                                      ? "ui.folder-totals-view.partial-result"
                                                             : "ui.folder-totals-view.calculated";
  const bool idle = !running && value.phase == luciole::FolderTotalsPhase::Idle;
  m_status->setText(
      idle ? i18n::tr("ui.folder-totals-view.not-calculated")
           : std::format("{} · {}", i18n::tr(phase), folderTotalsSizeText(value))
  );
  m_counts->setText(folderTotalsCountsText(value));
  for (auto* label : {m_counts, m_note}) {
    label->setVisible(!idle);
    label->setParticipatesInLayout(!idle);
  }
  std::string note = i18n::tr("ui.folder-totals-view.includes-hidden-items-and-subfolders");
  if (value.unavailable) {
    note += "\n" + i18n::tr("ui.folder-totals-view.unreadable-missing-or-repeated", "count", value.unavailable);
  }
  if (value.unsupported) {
    note += "\n" + i18n::tr("ui.folder-totals-view.non-native-or-trash-items", "count", value.unsupported);
  }
  if (value.changed) {
    note += "\n" + i18n::tr("ui.folder-totals-view.items-changed-during-inspection");
  }
  if (value.limited) {
    note += "\n" + i18n::tr("ui.folder-totals-view.inspection-limit-reached");
  }
  if (!value.error.empty()) {
    note += "\n" + value.error;
  }
  m_note->setText(note);
  const bool hasFreeSpace = !m_freeSpace->text().empty();
  m_freeSpace->setVisible(hasFreeSpace);
  m_freeSpace->setParticipatesInLayout(hasFreeSpace);
  for (auto* label : {m_status, m_counts, m_freeSpace, m_note}) {
    label->setMaxWidth(std::max(1.0F, width));
  }
  m_stop->setVisible(running);
  m_stop->setParticipatesInLayout(running);
  m_stop->setEnabled(!value.cancelRequested);
  m_calculate->setVisible(idle);
  m_calculate->setParticipatesInLayout(idle);
}

void FolderTotalsView::setFreeSpace(const std::string& text) { m_freeSpace->setText(text); }
