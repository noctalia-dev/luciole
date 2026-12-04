#include "browser/action_registry.h"
#include "browser/directory_model.h"
#include "browser/miller_columns.h"
#include "browser/starred_service.h"
#include "config/state_store.h"
#include "test_check.h"

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <print>
#include <thread>
#include <unistd.h>

namespace {
  using namespace luciole;

  DirectoryEntry entry(EntryId id, std::string name, FileType type = FileType::Directory) {
    return {
        .id = id, .place = Location::fromPath("/fixture/" + name), .name = std::move(name), .type = type,
        .hidden = id == 2, .size = id, .modifiedSeconds = id
    };
  }

  void testProjection() {
    DirectoryModel model;
    model.setFilter({.showHidden = true, .text = {}});
    model.applySnapshot({
        .generation = 1, .location = Location::fromPath("/fixture"), .status = DirectoryStatus::Ready,
        .entries = {entry(1, "alpha"), entry(2, "zulu"), entry(3, "file", FileType::Regular)},
        .error = {}, .monitorError = {}
    });
    auto stars = std::make_shared<std::unordered_set<std::string>>();
    stars->insert(Location::fromPath("/fixture/zulu").uri());
    stars->insert(Location::fromPath("/fixture/file").uri());
    model.select(1);
    model.setStarredUris(stars);
    TEST_CHECK(model.isStarred(2) && !model.isStarred(3));
    model.select(2);
    ActionContext context{.model = model, .query = {}, .pinned = {}, .starsEditable = true};
    auto request = ActionRegistry::capture(context);
    TEST_CHECK(ActionRegistry::state(BrowserAction::Unstar, context, request).enabled);
    TEST_CHECK(!ActionRegistry::state(BrowserAction::Star, context, request).enabled);
    model.select(1, SelectionMode::Toggle);
    request = ActionRegistry::capture(context);
    TEST_CHECK(ActionRegistry::state(BrowserAction::Star, context, request).enabled);
    model.select(3);
    request = ActionRegistry::capture(context);
    TEST_CHECK(!ActionRegistry::state(BrowserAction::Star, context, request).enabled);
    model.select(1);
    context.starsEditable = false;
    request = ActionRegistry::capture(context);
    TEST_CHECK(!ActionRegistry::state(BrowserAction::Star, context, request).enabled);
    for (const auto field : {SortField::Name, SortField::Type, SortField::Size, SortField::Modified,
                             SortField::Accessed, SortField::Created, SortField::Owner, SortField::Group,
                             SortField::Permissions, SortField::Location, SortField::Items}) {
      for (const bool descending : {false, true}) {
        for (const auto grouping : {Grouping::None, Grouping::Type, Grouping::Modified}) {
          model.setSort({.field = field, .descending = descending, .directoriesFirst = false,
                         .hiddenLast = true, .grouping = grouping});
          TEST_CHECK(model.rows().front() == 2);
          TEST_CHECK(model.selection().selected.contains(1));
          if (grouping != Grouping::None) {
            TEST_CHECK(model.groupStarts().front() == 0);
            TEST_CHECK(model.groupStarts().size() >= 2);
            TEST_CHECK(model.groupLabel(0) == "Starred");
          }
        }
      }
    }
    model.setStarredUris({});
    TEST_CHECK(!model.isStarred(2));
    model.setSort({});
    TEST_CHECK(model.rows().front() == 1);
    model.setStarredUris(stars);
    model.applySnapshot({
        .generation = 2, .location = Location::fromPath("/fixture"), .status = DirectoryStatus::Ready,
        .entries = {entry(1, "alpha"), entry(2, "zulu"), entry(4, "child")}, .error = {}, .monitorError = {}
    }, {{4, 1}});
    TEST_CHECK(model.rows() == std::vector<EntryId>({2, 1, 4}));
    model.setSort({.grouping = Grouping::Type});
    TEST_CHECK(model.rows() == std::vector<EntryId>({2, 1, 4}));
    TEST_CHECK(model.groupStarts() == std::vector<std::size_t>({0, 1}));
    auto nestedStars = std::make_shared<DirectoryModel::StarredUris>(*stars);
    nestedStars->insert(Location::fromPath("/fixture/child").uri());
    model.setStarredUris(nestedStars);
    TEST_CHECK(model.rows() == std::vector<EntryId>({2, 1, 4}));
    model.applySnapshot({
        .generation = 3, .location = Location::fromPath("/fixture"), .status = DirectoryStatus::Ready,
        .entries = {entry(1, "alpha"), entry(2, "zulu")}, .error = {}, .monitorError = {}
    }, {}, true);
    TEST_CHECK(model.rows() == std::vector<EntryId>({1, 2}));
  }

  template <class Predicate> void waitFor(Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!predicate() && std::chrono::steady_clock::now() < deadline) {
      while (g_main_context_iteration(nullptr, false)) {}
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    TEST_CHECK(predicate());
  }

  void testService() {
    char pattern[] = "/tmp/opencode/luciole-star-service-XXXXXX";
    const char* folder = mkdtemp(pattern);
    TEST_CHECK(folder != nullptr);
    const auto path = std::filesystem::path(folder) / "state.toml";
    {
      StarredService service(path);
      waitFor([&] { return !service.busy(); });
      TEST_CHECK(service.ready());
      BrowserController first({}, true), second({}, true);
      first.model().applySnapshot({
          .generation = 1, .location = Location::fromPath("/fixture"), .status = DirectoryStatus::Ready,
          .entries = {entry(1, "alpha"), entry(2, "zulu")}, .error = {}, .monitorError = {}
      });
      second.duplicateFrom(first);
      MillerColumns columns;
      columns.start(first, false);
      std::string error;
      service.setChangedCallback([&](const std::string& failure) {
        error = failure;
        first.setStarredUris(service.snapshot());
        second.setStarredUris(service.snapshot());
        for (const auto& column : columns.columns()) {
          column->browser->setStarredUris(service.snapshot());
        }
      });
      const auto zulu = Location::fromPath("/fixture/zulu");
      service.setStarred({zulu}, true);
      waitFor([&] { return !service.busy(); });
      TEST_CHECK(error.empty() && service.isStarred(zulu));
      TEST_CHECK(first.model().rows().front() == 2);
      TEST_CHECK(first.model().starredUris() == second.model().starredUris());
      TEST_CHECK(columns.columns().front()->browser->model().starredUris() == service.snapshot());
      BrowserController third({}, false);
      third.duplicateFrom(first);
      TEST_CHECK(third.model().starredUris() == service.snapshot());
      {
        StarredService restored(path);
        waitFor([&] { return !restored.busy(); });
        TEST_CHECK(restored.isStarred(zulu));
      }
      service.setStarred({zulu}, false);
      waitFor([&] { return !service.busy(); });
      TEST_CHECK(error.empty() && !service.isStarred(zulu));
      TEST_CHECK(first.model().rows().front() == 1);
      {
        std::ofstream invalid(path);
        invalid << "not valid TOML !";
      }
      service.setStarred({zulu}, true);
      waitFor([&] { return !service.busy(); });
      TEST_CHECK(!error.empty() && !service.isStarred(zulu));
    }
    std::filesystem::remove_all(folder);
  }

  void testStorage() {
    char pattern[] = "/tmp/opencode/luciole-stars-XXXXXX";
    const char* folder = mkdtemp(pattern);
    TEST_CHECK(folder != nullptr);
    const auto path = std::filesystem::path(folder) / "state.toml";
    StateStore first(path), second(path);
    TEST_CHECK(first.load() && second.load());
    const auto uri = Location::fromPath("/fixture/zulu").uri();
    TEST_CHECK(first.saveStarred({uri}) != AtomicWriteState::NotCommitted);
    TEST_CHECK(second.saveChooserFolder(Location::fromPath("/fixture")) != AtomicWriteState::NotCommitted);
    TEST_CHECK(second.state().starredUris == std::vector<std::string>{uri});
    TEST_CHECK(second.saveBookmarks({{"Fixture", Location::fromPath("/fixture"), {}}})
               != AtomicWriteState::NotCommitted);
    TEST_CHECK(second.saveWindows({{
        .tabs = {{.primary = Location::fromPath("/fixture"), .secondary = {}, .activePane = ActivePane::Primary}},
        .activeTab = 0
    }}) != AtomicWriteState::NotCommitted);
    TEST_CHECK(first.load());
    TEST_CHECK(first.state().chooserFolder == Location::fromPath("/fixture"));
    TEST_CHECK(first.state().bookmarks.size() == 1);
    TEST_CHECK(first.state().windows.size() == 1);
    TEST_CHECK(first.state().starredUris == std::vector<std::string>{uri});
    TEST_CHECK(first.saveStarred({"relative/path"}) == AtomicWriteState::NotCommitted);
    TEST_CHECK(first.saveStarred({uri, uri}) == AtomicWriteState::NotCommitted);
    TEST_CHECK(first.saveStarred({"sftp://user:secret@example.test/folder"}) == AtomicWriteState::NotCommitted);
    TEST_CHECK(first.saveStarred(std::vector<std::string>(StateStore::starredLimit + 1, uri))
               == AtomicWriteState::NotCommitted);
    TEST_CHECK(first.saveStarred({}) != AtomicWriteState::NotCommitted);
    TEST_CHECK(second.load() && second.state().starredUris.empty());
    TEST_CHECK(second.state().bookmarks.size() == 1);
    std::filesystem::remove_all(folder);
  }
} // namespace

int main() {
  testProjection();
  testStorage();
  testService();
  std::println("starred checks passed");
}
