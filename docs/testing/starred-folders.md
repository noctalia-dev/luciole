# Starred folders verification

The implementation follows the requested Star feature plan. The initial `starred_test.cpp` compile failed because the new model and StateStore APIs did not exist. The same checks pass with the implementation.

| Guarantee | Test |
| --- | --- |
| Starred directories precede normal entries for every sort field, both directions and supported grouping modes | `starred_test.cpp`: `testProjection` |
| Regular files cannot acquire a star indicator or folder-star action | `starred_test.cpp`: `testProjection` |
| Expanded children remain attached to their parents after reordering | `starred_test.cpp`: `testProjection` |
| Star updates preserve bookmarks, windows and chooser state from other StateStore writers | `starred_test.cpp`: `testStorage` |
| Invalid URIs, credentials, duplicates and more than 1024 locations are rejected | `starred_test.cpp`: `testStorage` |
| Async saves survive restart; failures do not publish an unsaved snapshot | `starred_test.cpp`: `testService` |
| Controllers, duplicates and Miller columns inherit the shared snapshot | `starred_test.cpp`: `testService` |
| List, Grid and Miller indicators show amber, use OnPrimary for selection and hide on unstar/rebind | `starred_view_test.cpp` |

Both new tests were compiled with `-Wall -Wextra -Wpedantic -Werror` and linked against the debug static libraries and the normal test initialization. Both passed. The existing directory-model, browser-actions and file-grid-layout test executables also passed.

Both application targets were built with `meson compile -C build luciole` and `meson compile -C build-release luciole`.

## Known verification gaps

- The complete Meson test configuration requires the unavailable `libwebp` development dependency. Focused tests were compiled directly instead.
- `state_store_test.cpp` fails its privacy assertion at line 206 on this system. Recompiling the unmodified HEAD StateStore implementation reproduces the same failure.
- The translation checker finds five unused sidebar-heading keys left by previous sidebar work. The Star feature's keys are present and used.
- Coverage was not measured. Native GUI interactions still require manual verification.
- Automated review agents were unavailable in this harness. The changes were reviewed directly instead.
- No commits were created.
