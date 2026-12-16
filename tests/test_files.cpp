// The files app (apps/files): its model headless on temporary folders (navigation and history,
// sorting, filtering, selection and the keyboard, type-to-select, watcher changes that keep the
// selection and the scroll, rename, new folders, delete, copy and move with conflicts and cancel,
// the address field, settings), and its UI on a Screen (the virtualized rows, clicks and keys, inline
// rename, the context menu, the delete dialog).
//
// Included after test_fs.cpp: it reuses its loop (wait_for, settle) and its files (TempDir,
// write_file, make_dir).
#define IW_FILES_COUNT_CELLS 1  // file_list.h: g_cell_renders; sidebar.h: g_tree_row_renders
static unsigned long long g_files_cut_compares;
#define IW_TEST_FILES_CUT_COMPARE() (++g_files_cut_compares)
// The watcher entries' relist bound and reserve (model.cpp, kExtraFloor, kExtraReserve); 0: the model's.
static size_t g_files_extra_floor, g_files_extra_reserve;
#define IW_TEST_FILES_EXTRA_FLOOR(bytes) (g_files_extra_floor ? g_files_extra_floor : (bytes))
#define IW_TEST_FILES_EXTRA_RESERVE(bytes) (g_files_extra_reserve ? g_files_extra_reserve : (bytes))
// Rows and items the model's selection and row passes walk, and items its watcher changes move (model.cpp).
static unsigned long long g_files_visits, g_files_moves;
#define IW_TEST_FILES_VISIT(n) (g_files_visits += (n))
#define IW_TEST_FILES_MOVES(n) (g_files_moves += (n))
#include "../src/files_app.h"
#include "../src/screenshot.h"
#include "../src/bench_run.h"
#include "format/json.h"
#include "gpu/surface.h"
#include "../src/model.cpp"
#include "../src/folder_path.cpp"
#include "platform/platform_util.h"
#include "ui/events_internal.h"  // the palette's tests count the document's listeners
#include "ui/testing.h"

// Defined in test_ui_style.cpp (the tests_ui.cpp unit).
namespace iw::test_images { Slice<const u8> base420_jpg(); }  // test_images.cpp, in tests_components.cpp
namespace iw::ui::style_test { f64 contrast_ratio(Color text, Color surface); }

namespace iw::test_files {

using namespace iw::test_fs;
using namespace iw::ui;
using files::Model;
using files::FolderView;
using files::Tab;
using files::kNoRow;

// Files' --screenshot fixtures: synthetic folders, repeatable bytes, distinct views, no folder paths.
TEST(files_screenshot_fixture_hash) {
  const char* args[] = {"grid", "fixture.png", "--size", "900x600", "--at", "0"};
  Slice<const char* const> options{args, IW_COUNT(args)};
  String err;
  Array<u8> bytes;
  auto save = [&bytes](Str, Slice<const u8> png) {
    bytes.clear();
    bytes.append(png.data, (u32)png.len);
    return true;
  };
  REQUIRE_EQ(files::shots::command(options, err, save), 0);
  codec::Image img;
  REQUIRE_EQ(codec::png_decode(bytes.slice(), &img), codec::PngError::None);
  EXPECT_EQ(img.w, 900);
  EXPECT_EQ(img.h, 600);
  u64 grid = hash_bytes(bytes.data, bytes.len);
  REQUIRE_EQ(files::shots::command(options, err, save), 0);
  EXPECT_EQ(hash_bytes(bytes.data, bytes.len), grid);
  // --theme replaces the fixture's Blue: Graphite Lime is dark under the default light mode too.
  const char* lime[] = {"grid", "fixture.png", "--size", "900x600", "--at", "0", "--theme", "graphite-lime"};
  REQUIRE_EQ(files::shots::command({lime, IW_COUNT(lime)}, err, save), 0);
  EXPECT(hash_bytes(bytes.data, bytes.len) != grid);
  args[0] = "/empty";
  REQUIRE_EQ(files::shots::command(options, err, save), 0);
  EXPECT(hash_bytes(bytes.data, bytes.len) != grid);
  args[0] = "/not-a-fixture";
  EXPECT_EQ(files::shots::command(options, err, save), 2);
  EXPECT(find(err.str(), "list, grid, empty, palette or theme") >= 0);
  err.clear();
  // The palette and the theme dialog over the list: repeatable, and not the list alone.
  const char* overlays[] = {"palette", "theme"};
  u64 overlay[2];
  for (u32 i = 0; i < 2; i++) {
    args[0] = overlays[i];
    EXPECT_EQ(files::shots::command(options, err, save), 0);
    overlay[i] = hash_bytes(bytes.data, bytes.len);
    EXPECT_EQ(files::shots::command(options, err, save), 0);
    EXPECT_EQ(hash_bytes(bytes.data, bytes.len), overlay[i]);
  }
  args[0] = "list";
  EXPECT_EQ(files::shots::command(options, err, save), 0);
  u64 list = hash_bytes(bytes.data, bytes.len);
  EXPECT(list != overlay[0] && list != overlay[1] && overlay[0] != overlay[1]);
  EXPECTF(!err.len(), "%s", err.c_str());
  err.clear();
  EXPECT_EQ(files::shots::command(options, err, [](Str, Slice<const u8>) { return false; }), 1);
  EXPECT(find(err.str(), "cannot write 'fixture.png'") >= 0);
}

// The palette fixture: the list fixture with the command palette open on "dow", which finds the
// fixture's pinned Downloads. Still no file system.
TEST(files_screenshot_palette_fixture) {
  REQUIRE(fs::idle());
  files::shots::Fixture f("palette");
  testing::Screen s({.viewport = {900, 600}});
  f.mount(s);
  EXPECT(f.m.settings.view == files::ViewMode::List);
  Element* box = s.query_by_test_id("command-palette");
  REQUIRE(box);
  Element* input = s.within(box).query_by_role(testing::Role::Combobox, "Search commands and places");
  REQUIRE(input);
  EXPECT(s.doc.focus == input);
  EXPECT_EQ(testing::value(input), "dow");
  EXPECT(s.within(box).query_by_role(testing::Role::Option, "Downloads") != nullptr);
  EXPECT(fs::idle());
}

// The theme fixture: the list fixture with the theme dialog open on "lime". Its 11 themes are listed
// and the window previews the first, Graphite Lime, while the settings keep Blue.
TEST(files_screenshot_theme_fixture) {
  REQUIRE(fs::idle());
  files::shots::Fixture f("theme");
  testing::Screen s({.viewport = {900, 600}});
  f.mount(s);
  EXPECT(f.m.settings.view == files::ViewMode::List);
  Element* dialog = s.query_by_test_id("theme-dialog");
  REQUIRE(dialog);
  Element* input = s.within(dialog).query_by_role(testing::Role::Combobox, "Search themes");
  REQUIRE(input);
  EXPECT(s.doc.focus == input);
  EXPECT_EQ(testing::value(input), "lime");
  EXPECT_EQ(s.within(dialog).query_all_by_role(testing::Role::Option).len, 11u);
  EXPECT(&s.rt.theme.row() == theme_find("graphite-lime") && f.m.settings.theme == theme_find("blue"));
  EXPECT(fs::idle());
}

// A fixture never touches the file system, even with the sibling folder popup open: it offers the
// fixture's own folders instead of listing the parent of /Fixtures (the current drive's root).
TEST(files_screenshot_fixture_siblings_offline) {
  REQUIRE(fs::idle());
  files::shots::Fixture f("list");
  testing::Screen s({.viewport = {900, 600}});
  f.mount(s);
  String err;
  bool opened = iw::ui::capture::state(s, "open=role=button:Switch folder beside Fixtures", err);
  EXPECTF(!err.len(), "%s", err.c_str());
  REQUIRE(opened);
  s.act();
  EXPECT(fs::idle());
  EXPECT(iw::ui::capture::select(s, "text=Archive", err) != nullptr);
  EXPECT(iw::ui::capture::select(s, "text=Shared", err) != nullptr);
  EXPECTF(!err.len(), "%s", err.c_str());
}

// The default PNG output takes an absolute path beyond MAX_PATH (CreateFileW alone refuses it).
// A nested folder keeps every path component under NAME_MAX (255 bytes) while exceeding 260 chars
// even when the system temporary folder is short (such as /tmp).
TEST(files_screenshot_long_output_path) {
  TempDir dir("shot");
  String folder;
  folder.appendf("%s%clong-output-directory", dir.path.c_str(), fs::kSeparator);
  REQUIRE(make_dir(folder.str()));
  String path;
  path.appendf("%s%c", folder.c_str(), fs::kSeparator);
  for (int i = 0; i < 230; i++) path.append('a');
  path.append(".png");
  REQUIRE(path.len() > 260);
  const char* args[] = {"empty", path.c_str(), "--size", "320x200", "--at", "0"};
  String err;
  EXPECT_EQ(files::shots::command({args, IW_COUNT(args)}, err), 0);
  EXPECTF(!err.len(), "%s", err.c_str());
  String png;
  REQUIRE(read_file(path.str(), &png));
  codec::Image img;
  EXPECT_EQ(codec::png_decode({(const u8*)png.str().ptr, png.len()}, &img), codec::PngError::None);
  EXPECT_EQ(img.w, 320);
}

// The world outside the file system layer: a clock the tests move, a private clipboard (its cut or
// copy effect and change count as the system's), the files "opened", drags out.
struct FakeHost {
  u64 clock = 1000000000ull;
  Array<String> opened;
  Array<String> clip;
  bool clip_cut = false;
  u64 clip_seq = 1;
  Array<u64> cut_pasted;  // clipboard_cut_pasted calls
  String clip_text;
  Array<String> dragged;  // the last drag_files paths
  u32 drags = 0;
  bool drag_ok = true;
  u32 has_files_calls = 0;  // clipboard_has_files: the system's clipboard format queries
  // post_after's tasks, due at their time on clock (fire_timer runs them).
  struct Timer {
    u64 at;
    Fn<void()> task;
  };
  Array<Timer> timers;
};

// The window's timers on the fake clock: runs the earliest post_after task, the clock moved to its
// time. False: none was pending.
static bool fire_timer(FakeHost* h) {
  if (!h->timers.len) return false;
  u32 first = 0;
  for (u32 i = 1; i < h->timers.len; i++)
    if (h->timers[i].at < h->timers[first].at) first = i;
  FakeHost::Timer t = h->timers[first];
  h->timers.remove(first);
  h->clock = max(h->clock, t.at);
  t.task();
  return true;
}

// Another app puts files on the clipboard.
static void external_clip(FakeHost* h, Slice<const Str> paths, bool cut) {
  h->clip.clear();
  for (Str p : paths) h->clip.push(String(p));
  h->clip_cut = cut;
  h->clip_seq++;
}

static files::Host host_of(FakeHost* h) {
  files::Host host;
  host.post = [](Fn<void()> task) {
    if (g_loop.platform) platform::post(task);
    else queue_post(task);
  };
  host.now = [h] { return h->clock; };
  host.post_after = [h](u64 delay_ns, Fn<void()> task) { h->timers.push({h->clock + delay_ns, task}); };
  host.open = [h](Str path) {
    h->opened.push(String(path));
    return true;
  };
  host.clipboard_write = [h](Slice<const Str> paths, bool cut) {
    h->clip.clear();
    for (Str p : paths) h->clip.push(String(p));
    h->clip_cut = cut;
    h->clip_seq++;
    return true;
  };
  host.clipboard_has_files = [h] {
    h->has_files_calls++;
    return h->clip.len > 0;
  };
  host.clipboard_change_count = [h] { return h->clip_seq; };
  host.clipboard_cut_pasted = [h](u64 seq) {
    h->cut_pasted.push(seq);
    if (seq == h->clip_seq) {
      h->clip.clear();
      h->clip_seq++;
    }
  };
  host.drag_files = [h](Slice<const Str> paths) {
    h->drags++;
    h->dragged.clear();
    for (Str p : paths) h->dragged.push(String(p));
    return h->drag_ok;
  };
  host.clipboard_read = [h](Arena& a, Slice<const Str>* paths, bool* cut) {
    Str* out = arena_array<Str>(a, max<u32>(h->clip.len, 1));
    for (u32 i = 0; i < h->clip.len; i++) {
      Str s = h->clip[i].str();
      char* c = arena_array<char>(a, s.len() + 1);
      memcpy(c, s.ptr, s.len() + 1);
      out[i] = Str(c, s.len());
    }
    *paths = {out, h->clip.len};
    *cut = h->clip_cut;
    return h->clip.len > 0;
  };
  host.clipboard_text = [h](Str text) {
    h->clip_text.clear();
    h->clip_text.append(text);
    return true;
  };
  return host;
}

// A model on the fake host; shut down (its listings closed, its operations finished) before it goes.
struct Fixture {
  FakeHost host;
  Model m;
  Fixture() {
    loop_init();
    files::model_init(&m, host_of(&host));
  }
  ~Fixture() {
    files::model_shutdown(&m);
    EXPECT(settle());
  }
  FolderView* view() { return files::active_view(&m); }
  // The active tab shows a listed folder (no navigation pending).
  bool listed() {
    Tab* t = files::active_tab(&m);
    return t && t->view && !t->pending && t->view->phase != files::Phase::Listing;
  }
  bool wait_listed() { return wait_for([&] { return listed(); }); }
  u32 row_of(Str name) {
    FolderView* v = view();
    for (u32 r = 0; v && r < v->count(); r++)
      if (v->row(r)->name() == name) return r;
    return kNoRow;
  }
  Str name_at(u32 r) {
    FolderView* v = view();
    return v && r < v->count() ? v->row(r)->name() : Str();
  }
  bool selected(Str name) {
    u32 r = row_of(name);
    return r != kNoRow && view()->selected(r);
  }
  // The names of the rows, joined by spaces.
  String rows() {
    String o;
    FolderView* v = view();
    for (u32 r = 0; v && r < v->count(); r++) {
      if (r) o.append(' ');
      o.append(v->row(r)->name());
    }
    return o;
  }
  // Runs the pending post_after tasks in time order and waits for each save they start. Returns how
  // many ran.
  u32 run_timers() {
    u32 ran = 0;
    while (fire_timer(&host)) {
      ran++;
      bool saved = wait_for([&] { return !m.persist.job; });
      EXPECT(saved);
      if (!saved) break;
    }
    return ran;
  }
};

// The trash failed because the volume has none (a skip), not for another reason (a failure).
static bool trash_unsupported(const Model& m) {
  for (const files::OpRecord* r : m.ops)
    if (r->kind == fs::OpKind::Trash && r->done && r->error == fs::Error::Unsupported) return true;
  return false;
}

static void make_files(const TempDir& d, const char* const* names, u32 n) {
  for (u32 i = 0; i < n; i++) {
    Str name = cstr(names[i]);
    if (name.len() && name[name.len() - 1] == '/') IW_CHECK(make_dir(d.at(sub(name, 0, name.len() - 1))));
    else IW_CHECK(write_file(d.at(name), name));
  }
}

// ---------------------------------------------------------------------------------------------
// Pure helpers

TEST(files_format_and_match) {
  ArenaScope scope(scratch());
  EXPECT_EQ(files::format_size(scratch(), 0), "0 bytes");
  EXPECT_EQ(files::format_size(scratch(), 1), "1 byte");
  EXPECT_EQ(files::format_size(scratch(), 1023), "1023 bytes");
  EXPECT_EQ(files::format_size(scratch(), 1536), "1.5 KB");
  EXPECT_EQ(files::format_size(scratch(), 150ull << 20), "150 MB");
  EXPECT_EQ(files::format_count(scratch(), 1234567), "1,234,567");
  EXPECT_EQ(files::format_count(scratch(), 999), "999");
  Str f = files::fold_text(scratch(), "R\xC3\xA9SUM\xC3\x89");  // "RéSUMÉ"
  EXPECT_EQ(f, "r\xC3\xA9sum\xC3\xA9");
  EXPECT(files::name_contains("My Report.DOCX", files::fold_text(scratch(), "report.doc")));
  EXPECT(!files::name_contains("notes.txt", files::fold_text(scratch(), "nte")));
  EXPECT(files::name_subsequence("notes.txt", files::fold_text(scratch(), "nte")));
  EXPECT(!files::name_subsequence("notes.txt", files::fold_text(scratch(), "xn")));
}

// path_crumbs splits rooted '/' paths identically on every platform (matching fs::path_parent and
// fs::path_name) and splits drive, UNC, and forward-slash paths on Windows.
TEST(files_path_crumbs) {
  struct Props { bool* ran; };
  bool ran = false;
  testing::Screen s({.viewport = {320, 200}});
  s.mount(+[](const Props& p) -> Node* {
    [&] {
      *p.ran = true;
      files::Crumb out[8];
      EXPECT_EQ(files::path_crumbs("/Fixtures", out, 0), 0u);
      REQUIRE_EQ(files::path_crumbs("/", out, IW_COUNT(out)), 1u);
      EXPECT_EQ(out[0].label, "/");
      EXPECT_EQ(out[0].path, "/");
      REQUIRE_EQ(files::path_crumbs("/Fixtures", out, 1), 1u);
      EXPECT_EQ(out[0].label, "/");
      REQUIRE_EQ(files::path_crumbs("/Fixtures", out, IW_COUNT(out)), 2u);
      EXPECT_EQ(out[0].label, "/");
      EXPECT_EQ(out[0].path, "/");
      EXPECT_EQ(out[1].label, "Fixtures");
      EXPECT_EQ(out[1].path, "/Fixtures");
      REQUIRE_EQ(files::path_crumbs("/Fixtures/Projects", out, IW_COUNT(out)), 3u);
      EXPECT_EQ(out[2].label, "Projects");
      EXPECT_EQ(out[2].path, "/Fixtures/Projects");
#if IW_OS_WINDOWS
      REQUIRE_EQ(files::path_crumbs("C:\\Users\\me", out, IW_COUNT(out)), 3u);
      EXPECT_EQ(out[0].label, "C:");
      EXPECT_EQ(out[0].path, "C:\\");
      EXPECT_EQ(out[1].label, "Users");
      EXPECT_EQ(out[1].path, "C:\\Users");
      EXPECT_EQ(out[2].label, "me");
      EXPECT_EQ(out[2].path, "C:\\Users\\me");
      REQUIRE_EQ(files::path_crumbs("C:/Users/me", out, IW_COUNT(out)), 3u);
      EXPECT_EQ(out[0].label, "C:");
      EXPECT_EQ(out[0].path, "C:/");
      EXPECT_EQ(out[1].label, "Users");
      EXPECT_EQ(out[1].path, "C:/Users");
      EXPECT_EQ(out[2].label, "me");
      EXPECT_EQ(out[2].path, "C:/Users/me");
      REQUIRE_EQ(files::path_crumbs("C:rel", out, IW_COUNT(out)), 2u);
      EXPECT_EQ(out[0].label, "C:");
      EXPECT_EQ(out[0].path, "C:");
      EXPECT_EQ(out[1].label, "rel");
      EXPECT_EQ(out[1].path, "C:rel");
      REQUIRE_EQ(files::path_crumbs("\\Fixtures", out, IW_COUNT(out)), 2u);
      EXPECT_EQ(out[0].label, "\\");
      EXPECT_EQ(out[0].path, "\\");
      EXPECT_EQ(out[1].label, "Fixtures");
      EXPECT_EQ(out[1].path, "\\Fixtures");
      REQUIRE_EQ(files::path_crumbs("//server/share/dir", out, IW_COUNT(out)), 2u);
      EXPECT_EQ(out[0].label, "//server/share");
      EXPECT_EQ(out[1].label, "dir");
      EXPECT_EQ(out[1].path, "//server/share/dir");
#endif
    }();
    return div("");
  }, Props{&ran});
  EXPECT(ran);
}

TEST(files_settings_round_trip) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir d("files-settings");
  files::SavedState s;
  s.settings.show_hidden = true;
  s.settings.widths[(u32)files::Column::Type] = 222;
  s.settings.sidebar = 300;
  s.settings.view = files::ViewMode::Grid;
  s.settings.preview = true;
  s.settings.theme = theme_find("graphite-lime");
  s.settings.mode = ThemeMode::Dark;
  s.folder_sorts.push({String("Drafts %2C,=\n "), {.by = fs::SortBy::Modified, .descending = true}});
  s.folder.append(s.folder_sorts[0].key.str());
  s.window_valid = true;
  s.window[0] = 10, s.window[1] = 20, s.window[2] = 900, s.window[3] = 700;
  s.maximized = true;
  s.size[0] = 1000, s.size[1] = 640;
  Str path = d.at("settings.txt");
  REQUIRE(files::settings_save(path, s));
  files::SavedState t;
  REQUIRE(files::settings_load(path, &t));
  EXPECT_EQ(t.folder.str(), s.folder.str());
  EXPECT(t.settings.show_hidden);
  EXPECT_EQ(t.settings.widths[(u32)files::Column::Type], 222.0f);
  EXPECT_EQ(t.settings.sidebar, 300.0f);
  EXPECT(t.settings.view == files::ViewMode::Grid && t.settings.preview);
  EXPECT(t.settings.theme == theme_find("graphite-lime") && t.settings.mode == ThemeMode::Dark);
  String text;
  EXPECT(read_file(path, &text) && find(text.str(), "theme=graphite-lime\nmode=dark\n") >= 0);
  REQUIRE_EQ(t.folder_sorts.len, 1u);
  EXPECT_EQ(t.folder_sorts[0].key.str(), s.folder_sorts[0].key.str());
  EXPECT(t.folder_sorts[0].order.by == fs::SortBy::Modified && t.folder_sorts[0].order.descending);
  EXPECT(t.window_valid && t.window[2] == 900 && t.window[3] == 700 && t.maximized);
  EXPECT(t.size[0] == 1000 && t.size[1] == 640);
  files::SavedState none;
  EXPECT(!files::settings_load(d.at("missing.txt"), &none));
  // No theme, a theme this build lacks or a mode spelled otherwise: Blue in System mode.
  EXPECT(none.settings.theme == theme_find("blue") && none.settings.mode == ThemeMode::System);
  REQUIRE(write_file(path, "theme=bleu\nmode=Dark\n"));
  REQUIRE(files::settings_load(path, &none));
  EXPECT(none.settings.theme == theme_find("blue") && none.settings.mode == ThemeMode::System);
  REQUIRE(write_file(path, "folder_sort=2,1,Z\nfolder_sort=9,1,Unknown\nfolder_sort=1,0,A\n"
                           "folder_sort=1,1,B%00ad\nfolder_sort=0,0,Z\nfolder_sort=1,2,Bad\n"));
  REQUIRE(files::settings_load(path, &none));
  REQUIRE_EQ(none.folder_sorts.len, 1u);
  EXPECT_EQ(none.folder_sorts[0].key.str(), "A");
  EXPECT(none.folder_sorts[0].order.by == fs::SortBy::Size && !none.folder_sorts[0].order.descending);
}

// F1 (#7): a navigation reaches settings.txt about a second later, with no exit, and so does a
// settings change. Once written, nothing stays scheduled: an idle window has no timer to wake for.
TEST(files_settings_saved_without_exit) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-settings-autosave");
  REQUIRE(make_dir(d.at("a")));
  REQUIRE(make_dir(d.at("config")));
  Str path = join(d.at("config"), "settings.txt");
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::SavedState loaded;
  loaded.folder.append(d.str());
  files::persist_start(&f.m, path, loaded);
  EXPECT_EQ(f.host.timers.len, 0u);  // the state as loaded: nothing to write
  files::open_row(&f.m, f.row_of("a"));
  REQUIRE(f.wait_listed());
  EXPECT(!exists(path));  // about a second later, not at each change
  u32 ran = f.run_timers();
  files::SavedState s;
  EXPECT(files::settings_load(path, &s));
  EXPECT_EQ(s.folder.str(), d.at("a"));
  EXPECT_EQ(ran, 1u);
  EXPECT(!f.host.timers.len && !f.m.persist.armed && !f.m.persist.job);
  files::set_show_hidden(&f.m, true);
  EXPECT_EQ(f.run_timers(), 1u);
  files::SavedState t;
  EXPECT(files::settings_load(path, &t));
  EXPECT(t.settings.show_hidden);
  EXPECT_EQ(t.folder.str(), d.at("a"));
  EXPECT(!f.host.timers.len && !f.m.persist.armed && !f.m.persist.job);
}

// Before its first frame the window clears to the background of the theme's row that shows:
// Graphite Lime is dark in any mode, and Blue follows the mode (in System mode, the system's).
TEST(files_window_background) {
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {400, 300}});
  files::window_theme(s.rt.theme, *theme_find("graphite-lime"));
  s.rt.theme.set_mode(ThemeMode::Light);
  EXPECT(files::window_background(s.rt.theme) == rgb(0x191A1B));
  files::window_theme(s.rt.theme);
  EXPECT(&s.rt.theme.row() == theme_find("blue"));
  EXPECT(files::window_background(s.rt.theme) == rgb(0xFAFAFA));
  s.rt.theme.set_mode(ThemeMode::System);
  s.rt.set_system_theme({.dark = true});
  EXPECT(files::window_background(s.rt.theme) == rgb(0x09090B));
  s.rt.set_system_theme({.dark = false});
  EXPECT(files::window_background(s.rt.theme) == rgb(0xFAFAFA));
}

// ---------------------------------------------------------------------------------------------
// Navigation

TEST(files_navigation_history_and_tabs) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-nav");
  const char* names[] = {"alpha/", "beta/", "a.txt", "b.txt", "c.txt", "alpha/inner.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.rows().str(), "alpha beta a.txt b.txt c.txt");  // folders first, natural order
  EXPECT(!files::can_go_back(files::active_tab(&f.m)));

  // Select b.txt and go into alpha: the state stays in the history.
  files::click_row(&f.m, f.row_of("b.txt"), 0);
  files::open_row(&f.m, f.row_of("alpha"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), d.at("alpha"));
  EXPECT_EQ(f.rows().str(), "inner.txt");
  EXPECT(files::can_go_back(files::active_tab(&f.m)));

  // Back: b.txt selected and under the cursor again.
  files::go_back(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), d.str());
  EXPECT(f.selected("b.txt"));
  EXPECT_EQ(f.view()->cursor, f.row_of("b.txt"));
  EXPECT(files::can_go_forward(files::active_tab(&f.m)));
  files::go_forward(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), d.at("alpha"));

  // Up: the parent, with the cursor on the folder we came from.
  files::go_up(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), d.str());
  EXPECT_EQ(f.view()->cursor, f.row_of("alpha"));
  EXPECT(f.selected("alpha"));

  // A folder that does not exist: the shown folder stays, the status says why.
  String missing(d.at("nowhere"));
  files::navigate(&f.m, missing.str());
  EXPECT(wait_for([&] { return !files::active_tab(&f.m)->pending; }));
  EXPECT_EQ(f.view()->path.str(), d.str());
  EXPECT(f.m.status_error);
  EXPECT(find(f.m.status.str(), "nowhere") >= 0);

  // Tabs keep their own folders and histories.
  files::tab_open(&f.m, d.at("beta"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.m.tabs.len, 2);
  EXPECT_EQ(f.m.active, 1);
  EXPECT_EQ(files::tab_title(files::active_tab(&f.m)), "beta");
  EXPECT(!files::can_go_back(files::active_tab(&f.m)));
  files::tab_cycle(&f.m, 1);
  EXPECT_EQ(f.m.active, 0);
  EXPECT_EQ(f.view()->path.str(), d.str());
  EXPECT(files::can_go_back(files::active_tab(&f.m)));
  // Moving a tab keeps the active one active.
  files::Tab* first = files::active_tab(&f.m);
  files::tab_move(&f.m, 0, 1);
  EXPECT(f.m.tabs[1] == first);
  EXPECT_EQ(f.m.active, 1);
  files::tab_move(&f.m, 1, 2);  // past the end: nothing
  EXPECT_EQ(f.m.active, 1);
  files::tab_move(&f.m, 1, 0);
  EXPECT(f.m.tabs[0] == first);
  EXPECT_EQ(f.m.active, 0);
  files::tab_close(&f.m, 0);
  EXPECT_EQ(f.m.tabs.len, 1);
  EXPECT_EQ(f.view()->path.str(), d.at("beta"));
  files::tab_close(&f.m, 0);  // the last tab stays
  EXPECT_EQ(f.m.tabs.len, 1);
}

TEST(files_address_field) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-address");
  const char* names[] = {"sub/", "sub/deep/", "file.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  auto go = [&](Str text) {
    files::address_start(&f.m);
    EXPECT(f.m.address.active);
    EXPECT_EQ(f.m.address.text.str(), f.view()->path.str());
    files::address_set_text(&f.m, text);
    files::address_commit(&f.m);
    EXPECT(!f.m.address.active);
    return f.wait_listed();
  };
  // Relative paths, from the folder shown.
  EXPECT(go("sub"));
  EXPECT_EQ(f.view()->path.str(), d.at("sub"));
  EXPECT(go("deep/../.."));
  EXPECT_EQ(f.view()->path.str(), d.str());
  // A file: its folder, with the cursor on it.
  String file(d.at("file.txt"));
  EXPECT(go(file.str()));
  EXPECT(wait_for([&] { return f.view()->path.str() == d.str() && f.view()->cursor != kNoRow; }));
  EXPECT_EQ(f.name_at(f.view()->cursor), "file.txt");
  // Quoted, with spaces around.
  String quoted;
  quoted.appendf("  \"%s\"  ", d.at("sub").ptr);
  EXPECT(go(quoted.str()));
  EXPECT_EQ(f.view()->path.str(), d.at("sub"));
  // Escape restores nothing and goes nowhere.
  files::address_start(&f.m);
  files::address_set_text(&f.m, "zzz");
  files::address_cancel(&f.m);
  EXPECT(!f.m.address.active);
  EXPECT_EQ(f.view()->path.str(), d.at("sub"));
}

// ---------------------------------------------------------------------------------------------
// Sorting, filtering, hidden files

// The model merges listing batches and finds watcher changes' places with its own comparator: it
// must agree with fs::sort's order for every key and direction.
TEST(files_sort_order_matches_fs_sort) {
  const char* names[] = {"zeta", "Alpha", "file10.txt", "file2.TXT", "File1.txt", "a.tar.gz", "b.TAR.GZ", ".bashrc", "noext",
                         "\xC3\x89t\xC3\xA9.doc", "etude.doc", "\xD0\x96\xD1\x83\xD0\xBA.txt", "x9.png", "x10.PNG", "same.txt",
                         "Same.TXT", "\xE6\x97\xA5\xE6\x9C\xAC.md", "README", "readme.md", "z"};
  constexpr u32 n = IW_COUNT(names);
  fs::Entry entries[n];
  for (u32 i = 0; i < n; i++) {
    entries[i].name_ptr = names[i];
    entries[i].name_len = (u32)strlen(names[i]);
    entries[i].flags = (i % 7 == 0) ? fs::EntryDir : 0;
    entries[i].size = (i * 37) % 5 * 1000;  // ties
    entries[i].modified = (i64)((i * 13) % 4) * 1000000000ll;
    entries[i].created = (i64)((i * 7) % 3) * 1000000000ll;
  }
  const fs::SortBy keys[] = {fs::SortBy::Name, fs::SortBy::Size, fs::SortBy::Modified, fs::SortBy::Created, fs::SortBy::Type};
  for (fs::SortBy by : keys)
    for (u32 d = 0; d < 2; d++)
      for (u32 ff = 0; ff < 2; ff++) {
        fs::SortOptions o = {.by = by, .descending = d == 1, .folders_first = ff == 1};
        const fs::Entry* items[n];
        for (u32 i = 0; i < n; i++) items[i] = &entries[(i * 7) % n];
        fs::sort({items, n}, o);
        for (u32 i = 0; i + 1 < n; i++)
          EXPECTF(files::entry_cmp(items[i], items[i + 1], o) < 0, "by %d desc %u folders %u: %s before %s", (int)by, d, ff,
                  items[i]->name_ptr, items[i + 1]->name_ptr);
      }
}

// The grid sorted by type groups the rows by kind (folders, documents, images, archives, other),
// by extension within a group; the list keeps the plain extension order.
TEST(files_type_sort_groups_by_kind) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-kind");
  const char* names[] = {"zeta/", "Alpha/", "file10.txt", "notes.md", "big.bin", "pic.png", "a.zip"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::set_sort(&f.m, fs::SortBy::Type, false);
  EXPECT_EQ(f.rows().str(), "Alpha zeta big.bin notes.md pic.png file10.txt a.zip");
  files::set_view_mode(&f.m, files::ViewMode::Grid);
  EXPECT_EQ(f.rows().str(), "Alpha zeta notes.md file10.txt pic.png a.zip big.bin");
  files::set_filter(&f.m, "a");  // a filter orders by match, not by kind
  files::set_filter(&f.m, "");
  EXPECT_EQ(f.rows().str(), "Alpha zeta notes.md file10.txt pic.png a.zip big.bin");
  files::set_view_mode(&f.m, files::ViewMode::List);
  EXPECT_EQ(f.rows().str(), "Alpha zeta big.bin notes.md pic.png file10.txt a.zip");
}

TEST(files_bookmarks_model_and_persist) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  TempDir d("files-bookmarks");
  TempDir cfg("files-bookmarks-cfg");
  const char* names[] = {"alpha/", "beta folder/", "gamma/"};
  make_files(d, names, IW_COUNT(names));
  Str sp = cfg.at("settings.txt");
  Str alpha = d.at("alpha");
  Str beta = d.at("beta folder");
  Str gamma = d.at("gamma");

  Fixture f;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::SavedState init;
  init.settings = f.m.settings;
  init.folder.append(d.str());
  files::persist_start(&f.m, sp, init);

  // Add, deduplicate (including trailing separator), and toggle.
  EXPECT(!files::is_bookmarked(&f.m, alpha));
  EXPECT(files::bookmark_add(&f.m, alpha));
  EXPECT(!files::bookmark_add(&f.m, alpha));
  String alpha_slash(alpha);
  alpha_slash.append(fs::kSeparator);
  EXPECT(!files::bookmark_add(&f.m, alpha_slash.str()));
  EXPECT(files::bookmark_add(&f.m, beta));
  EXPECT(files::bookmark_add(&f.m, gamma));
  EXPECT_EQ(f.m.bookmarks.len, 3u);
  EXPECT_EQ(files::bookmark_index(&f.m, alpha), 0);
  EXPECT_EQ(files::bookmark_index(&f.m, beta), 1);
  EXPECT_EQ(files::bookmark_index(&f.m, gamma), 2);

  // Reorder and ignore out-of-range moves.
  EXPECT(!files::bookmark_move(&f.m, 0, 0));
  EXPECT(!files::bookmark_move(&f.m, 0, 3));
  EXPECT(files::bookmark_move(&f.m, 2, 0));
  EXPECT(files::same_path(f.m.bookmarks[0].str(), gamma));
  EXPECT(files::same_path(f.m.bookmarks[1].str(), alpha));
  EXPECT(files::same_path(f.m.bookmarks[2].str(), beta));

  // Auto-save fires on ChangedBookmarks without exit.
  EXPECT(f.host.timers.len == 1u);
  EXPECT(f.run_timers() >= 1u);

  // Reopen in a fresh model via settings_load: bookmarks and order survive restart.
  files::SavedState loaded;
  REQUIRE(files::settings_load(sp, &loaded));
  REQUIRE_EQ(loaded.bookmarks.len, 3u);
  EXPECT(files::same_path(loaded.bookmarks[0].str(), gamma));
  EXPECT(files::same_path(loaded.bookmarks[1].str(), alpha));
  EXPECT(files::same_path(loaded.bookmarks[2].str(), beta));

  // Remove via toggle and bookmark_remove, then persist_now.
  EXPECT(!files::bookmark_toggle(&f.m, alpha));
  EXPECT(!files::is_bookmarked(&f.m, alpha));
  EXPECT(files::bookmark_remove(&f.m, gamma));
  EXPECT(!files::bookmark_remove(&f.m, gamma));
  EXPECT_EQ(f.m.bookmarks.len, 1u);
  EXPECT(files::persist_now(&f.m));

  files::SavedState after;
  REQUIRE(files::settings_load(sp, &after));
  REQUIRE_EQ(after.bookmarks.len, 1u);
  EXPECT(files::same_path(after.bookmarks[0].str(), beta));
}

TEST(files_sort_and_filter) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-sort");
  const char* names[] = {"zeta/", "Alpha/", "file10.txt", "file2.txt", "File1.TXT", "notes.md", "big.bin", "report.txt"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_size(d.at("big.bin"), 5000));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.rows().str(), "Alpha zeta big.bin File1.TXT file2.txt file10.txt notes.md report.txt");

  // Size: largest first on the first click, folders first either way.
  files::sort_by_column(&f.m, files::Column::Size);
  EXPECT(f.view()->sort.by == fs::SortBy::Size && f.view()->sort.descending);
  EXPECT_EQ(f.name_at(0), "zeta");  // folders keep their place, by name descending
  EXPECT_EQ(f.name_at(2), "big.bin");
  files::sort_by_column(&f.m, files::Column::Size);
  EXPECT(!f.view()->sort.descending);
  EXPECT_EQ(f.name_at(f.view()->count() - 1), "big.bin");
  // Type: by extension, then name.
  files::sort_by_column(&f.m, files::Column::Type);
  EXPECT_EQ(f.rows().str(), "Alpha zeta big.bin notes.md File1.TXT file2.txt file10.txt report.txt");

  // The selection follows the items through a sort.
  files::click_row(&f.m, f.row_of("notes.md"), 0);
  files::sort_by_column(&f.m, files::Column::Name);
  EXPECT(f.selected("notes.md"));
  EXPECT_EQ(f.view()->cursor, f.row_of("notes.md"));
  EXPECT_EQ(f.view()->selection.count, 1);

  // Filter: substring matches first, then fuzzy ones (letters in order), each in sort order.
  files::set_filter(&f.m, "fle");
  EXPECT_EQ(f.rows().str(), "File1.TXT file2.txt file10.txt");  // all fuzzy: f..l..e
  files::set_filter(&f.m, "file");
  EXPECT_EQ(f.rows().str(), "File1.TXT file2.txt file10.txt");
  files::set_filter(&f.m, "file1");
  EXPECT_EQ(f.rows().str(), "File1.TXT file10.txt");
  EXPECT_EQ(f.view()->cursor, 0);  // the best match under the cursor
  files::set_filter(&f.m, "et");
  EXPECT_EQ(f.rows().str(), "zeta File1.TXT file2.txt file10.txt report.txt");  // "et" in zeta, then e..t
  files::set_fuzzy(&f.m, false);
  EXPECT_EQ(f.rows().str(), "zeta");
  files::set_fuzzy(&f.m, true);
  // The selection stays on rows the filter hides, but only the rows shown count.
  EXPECT(f.view()->selection.count == 0);
  files::set_filter(&f.m, "");
  EXPECT_EQ(f.view()->count(), 8);
  EXPECT(f.selected("notes.md"));
  EXPECT_EQ(f.view()->selection.count, 1);

  // A navigation clears the filter.
  files::set_filter(&f.m, "zeta");
  files::open_row(&f.m, f.row_of("zeta"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.m.filter.len(), 0);
}

TEST(files_hidden_files) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-hidden");
#if IW_OS_WINDOWS
  const char* names[] = {"shown.txt", "secret.txt"};
  make_files(d, names, IW_COUNT(names));
  set_attrs(d.at("secret.txt"), FILE_ATTRIBUTE_HIDDEN);
  Str hidden = "secret.txt";
#else
  const char* names[] = {"shown.txt", ".secret"};
  make_files(d, names, IW_COUNT(names));
  Str hidden = ".secret";
#endif
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.rows().str(), "shown.txt");
  files::set_show_hidden(&f.m, true);
  EXPECT(f.row_of(hidden) != kNoRow);
  EXPECT_EQ(f.view()->count(), 2);
  files::set_show_hidden(&f.m, false);
  EXPECT_EQ(f.view()->count(), 1);
}

// ---------------------------------------------------------------------------------------------
// Selection and the keyboard

TEST(files_selection_and_keys) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-select");
  const char* names[] = {"a1.txt", "a2.txt", "b1.txt", "b2.txt", "c1.txt", "c2.txt", "d1.txt", "d2.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  FolderView* v = f.view();
  using files::ClickRange;
  using files::ClickToggle;
  using files::CursorMove;

  files::click_row(&f.m, 1, 0);
  EXPECT_EQ(v->selection.count, 1);
  files::click_row(&f.m, 4, ClickRange);  // Shift: rows 1..4
  EXPECT_EQ(v->selection.count, 4);
  EXPECT_EQ(v->cursor, 4);
  EXPECT_EQ(v->anchor, 1);
  files::click_row(&f.m, 2, ClickToggle);  // Ctrl: 2 off
  EXPECT_EQ(v->selection.count, 3);
  EXPECT(!v->selected(2));
  files::click_row(&f.m, 6, ClickToggle | ClickRange);  // Ctrl+Shift: adds 2..6 from the new anchor
  EXPECT_EQ(v->selection.count, 6);

  // Keys: Down selects the next row alone, Shift+Down extends, Ctrl+Down moves the cursor only.
  files::click_row(&f.m, 0, 0);
  files::cursor_key(&f.m, CursorMove::Down, false, false);
  EXPECT_EQ(v->cursor, 1);
  EXPECT_EQ(v->selection.count, 1);
  EXPECT(v->selected(1));
  files::cursor_key(&f.m, CursorMove::Down, true, false);
  files::cursor_key(&f.m, CursorMove::Down, true, false);
  EXPECT_EQ(v->selection.count, 3);
  files::cursor_key(&f.m, CursorMove::Down, false, true);
  EXPECT_EQ(v->cursor, 4);
  EXPECT_EQ(v->selection.count, 3);
  files::toggle_cursor(&f.m);  // Ctrl+Space
  EXPECT_EQ(v->selection.count, 4);
  files::cursor_key(&f.m, CursorMove::End, false, false);
  EXPECT_EQ(v->cursor, 7);
  files::cursor_key(&f.m, CursorMove::Home, true, false);
  EXPECT_EQ(v->selection.count, 8);
  files::select_none(&f.m);
  EXPECT_EQ(v->selection.count, 0);
  files::select_all(&f.m);
  EXPECT_EQ(v->selection.count, 8);
  Slice<const Str> paths = files::selected_paths(&f.m, scratch());
  EXPECT_EQ(paths.len, 8);
  EXPECT_EQ(paths[0], d.at("a1.txt"));

  // Type-to-select: a prefix typed within a second; the same letter again cycles.
  files::click_row(&f.m, 0, 0);
  files::type_select(&f.m, "c");
  EXPECT_EQ(f.name_at(v->cursor), "c1.txt");
  f.host.clock += 100000000;  // 0.1 s
  files::type_select(&f.m, "c");
  EXPECT_EQ(f.name_at(v->cursor), "c2.txt");
  f.host.clock += 100000000;
  files::type_select(&f.m, "c");
  EXPECT_EQ(f.name_at(v->cursor), "c1.txt");
  f.host.clock += 2000000000ull;  // a pause starts a new search
  files::type_select(&f.m, "b");
  f.host.clock += 100000000;
  files::type_select(&f.m, "2");
  EXPECT_EQ(f.name_at(v->cursor), "b2.txt");
  EXPECT_EQ(v->selection.count, 1);
  EXPECT(v->selected(v->cursor));

  // Enter on files opens them with their apps (all selected ones).
  files::click_row(&f.m, 0, 0);
  files::click_row(&f.m, 1, ClickToggle);
  files::open_selection(&f.m);
  EXPECT_EQ(f.host.opened.len, 2);
  if (f.host.opened.len == 2) EXPECT_EQ(f.host.opened[1].str(), d.at("a2.txt"));
}

// An arrow key touches the rows it changes, wherever the cursor is: holding Down or Shift+Down in a
// folder of 100,000 files walked every item twice per press (#7).
TEST(files_arrow_key_cost_constant) {
  constexpr u32 count = 100000;
  Array<fs::Entry> entries;
  Array<char> names;
  entries.resize(count);
  names.resize(count * 16);
  Fixture f;
  Tab* t = heap_new<Tab>();
  f.m.tabs.push(t);
  FolderView* v = t->view = heap_new<FolderView>();
  v->m = &f.m;
  v->tab = t;
  v->path.append("Studio");
  v->phase = files::Phase::Done;
  v->marks.resize(count);
  for (u32 i = 0; i < count; i++) {
    char* name = names.data + 16 * i;
    int len = snprintf(name, 16, "item%05u.txt", i);
    entries[i] = {.name_ptr = name, .name_len = (u32)len, .size = i + 1};
    v->items.push(&entries[i]);
    v->view.push(i);
  }
  v->unfiltered = count;
  files::click_row(&f.m, 50000, 0);
  REQUIRE_EQ(v->selection.count, 1);
  unsigned long long most = 0;
  auto press = [&](files::CursorMove k, bool extend) {
    g_files_visits = 0;
    files::cursor_key(&f.m, k, extend, false);
    most = max(most, g_files_visits);
  };
  auto bytes = [](u32 r0, u32 r1) { return (u64)(r1 - r0 + 1) * (r0 + r1 + 2) / 2; };  // sizes r + 1
  for (u32 i = 0; i < 100; i++) press(files::CursorMove::Down, false);
  EXPECT_EQ(v->cursor, 50100);
  EXPECT_EQ(v->selection.count, 1);
  EXPECT(v->selected(50100) && !v->selected(50099));
  for (u32 i = 0; i < 100; i++) press(files::CursorMove::Down, true);
  EXPECT_EQ(v->cursor, 50200);
  EXPECT_EQ(v->selection.count, 101);
  EXPECT_EQ(v->selection.bytes, bytes(50100, 50200));
  // Back across the anchor (row 50100): the rows below it go, the rows above it come.
  for (u32 i = 0; i < 150; i++) press(files::CursorMove::Up, true);
  EXPECT_EQ(v->cursor, 50050);
  EXPECT_EQ(v->selection.count, 51);
  EXPECT_EQ(v->selection.bytes, bytes(50050, 50100));
  EXPECT(v->selected(50050) && v->selected(50100) && !v->selected(50101) && !v->selected(50049));
  EXPECTF(most <= 4, "%llu rows or items walked by one arrow key among 100000", most);
  // A selection of more than one run (Ctrl) is cleared through the items it spans.
  files::click_row(&f.m, 10, files::ClickToggle);
  EXPECT_EQ(v->selection.count, 52);
  files::cursor_key(&f.m, files::CursorMove::Down, false, false);
  EXPECT_EQ(v->selection.count, 1);
  EXPECT(v->selected(11) && !v->selected(10) && !v->selected(50050));
  // So are the selected items the filter hides.
  files::select_all(&f.m);
  files::set_filter(&f.m, "item99999");
  REQUIRE_EQ(v->count(), 1u);
  files::click_row(&f.m, 0, 0);
  files::set_filter(&f.m, "");
  EXPECT_EQ(v->selection.count, 1);
  EXPECT(v->selected(99999));
}

// ---------------------------------------------------------------------------------------------
// Watcher changes

TEST(files_watcher_keeps_selection_and_scroll) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-watch");
  char name[64];
  for (u32 i = 0; i < 200; i++) {
    snprintf(name, sizeof name, "m%03u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "x"));
  }
  f.m.row_h = 20;
  f.m.list_h = 200;  // 10 rows show
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  FolderView* v = f.view();
  REQUIRE_EQ(v->count(), 200);
  // Scroll to row 100 at the top, select m120 and m121, cursor on m121.
  files::set_scroll(v, 100 * 20 + 5);
  files::click_row(&f.m, f.row_of("m120.txt"), 0);
  files::click_row(&f.m, f.row_of("m121.txt"), files::ClickToggle);
  const fs::Entry* top = v->row(100);
  EXPECT_EQ(top->name(), "m100.txt");

  // Files come in above the top row (names sorting first) and some go away.
  for (u32 i = 0; i < 5; i++) {
    snprintf(name, sizeof name, "a%u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "new"));
  }
  {
    fs::OsResult r;
    REQUIRE(fs::os_remove(d.at("m010.txt"), stat_of(d.at("m010.txt")), &r));
  }
  EXPECT(wait_for([&] { return f.view()->count() == 204 && f.row_of("m010.txt") == kNoRow; }));
  v = f.view();
  EXPECT(f.row_of("m010.txt") == kNoRow);
  // The selection and the cursor stayed on their items.
  EXPECT(f.selected("m120.txt"));
  EXPECT(f.selected("m121.txt"));
  EXPECT_EQ(v->selection.count, 2);
  EXPECT_EQ(f.name_at(v->cursor), "m121.txt");
  // The row at the top stayed there: 4 more rows above it, the scroll moved by 4 rows.
  u32 top_row = f.row_of("m100.txt");
  EXPECT_EQ(top_row, 104);
  EXPECT_NEAR(v->scroll_y, 104 * 20 + 5, 0.01);

  // A file that changes keeps its row and its selection.
  REQUIRE(write_file(d.at("m120.txt"), "a longer content"));
  EXPECT(wait_for([&] {
    u32 r = f.row_of("m120.txt");
    return r != kNoRow && f.view()->row(r)->size == 16;
  }));
  EXPECT(f.selected("m120.txt"));

  // A rename elsewhere moves the item to its new place, still selected.
  // On macOS, FSEvents reports external renames as unpaired Removed + Added events rather than
  // ChangeKind::Renamed (see fs_macos.mm), so verify the filesystem rename lands and exercise
  // ChangeKind::Renamed selection/cursor preservation directly.
  {
    fs::OsResult r;
    REQUIRE(fs::os_rename(d.at("m121.txt"), d.at("z121.txt"), false, &r));
  }
  EXPECT(wait_for([&] { return f.row_of("z121.txt") != kNoRow && f.row_of("m121.txt") == kNoRow; }));
#if defined(__APPLE__)
  {
    EXPECT(f.selected("m120.txt"));
    files::click_row(&f.m, f.row_of("m120.txt"), 0);
    files::click_row(&f.m, f.row_of("z121.txt"), files::ClickToggle);
    EXPECT_EQ(f.view()->selection.count, 2);
    EXPECT_EQ(f.name_at(f.view()->cursor), "z121.txt");
    char renamed[] = "z121_moved.txt";
    fs::Change c{.kind = fs::ChangeKind::Renamed,
                 .entry = {.name_ptr = renamed, .name_len = (u32)(sizeof(renamed) - 1), .size = 1},
                 .old_name = "z121.txt"};
    files::on_change(f.view(), {&c, 1});
    EXPECT(f.selected("z121_moved.txt"));
    EXPECT_EQ(f.name_at(f.view()->cursor), "z121_moved.txt");
    EXPECT_EQ(f.view()->selection.count, 2);
  }
#else
  EXPECT(f.selected("z121.txt"));
  EXPECT_EQ(f.name_at(f.view()->cursor), "z121.txt");
  EXPECT_EQ(f.view()->selection.count, 2);
#endif
}

TEST(files_watched_folder_gone) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-gone");
  REQUIRE(make_dir(d.at("doomed")));
  REQUIRE(write_file(d.at("doomed/x.txt"), "x"));
  files::tab_open(&f.m, d.at("doomed"));
  REQUIRE(f.wait_listed());
  remove_tree(d.at("doomed"));
  // The tab goes to the nearest folder that still exists.
  EXPECT(wait_for([&] { return f.listed() && f.view()->path.str() == d.str(); }));
}

// The shown folder deleted while a navigation lists: the navigation goes on, and the deleted folder
// goes onto neither history stack.
TEST(files_folder_gone_keeps_pending_back) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-gone-back");
  const char* names[] = {"first/", "second/", "third/", "away/", "up/", "up/gone/", "one/", "two/", "three/"};
  make_files(d, names, IW_COUNT(names));
  String first(d.at("first")), second(d.at("second")), third(d.at("third"));

  // History first, second, third; Back lists second, then third is deleted: second shows.
  files::Tab* t = files::tab_open(&f.m, first.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, second.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, third.str());
  REQUIRE(f.wait_listed());
  files::go_back(&f.m);
  REQUIRE(t->pending && t->back.len == 1 && t->forward.len == 1);
  remove_tree(third.str());
  files::folder_gone(&f.m, t->view);  // what the watch reports, before second's listing ends
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), second.str());
  EXPECT_EQ(t->back.len, 1);
  EXPECT(t->back.len && t->back[0].path.str() == first.str());
  EXPECT_EQ(t->forward.len, 0);

  // Back to a folder deleted too: it fails, and the tab goes up from the deleted one.
  String away(d.at("away")), gone(d.at("up/gone"));
  t = files::tab_open(&f.m, away.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, gone.str());
  REQUIRE(f.wait_listed());
  remove_tree(away.str());
  files::go_back(&f.m);
  REQUIRE(t->pending);
  remove_tree(gone.str());
  files::folder_gone(&f.m, t->view);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), d.at("up"));
  EXPECT_EQ(t->back.len, 0);
  EXPECT_EQ(t->forward.len, 0);
  EXPECT(f.m.status_error && find(f.m.status.str(), "away") >= 0);

  // Back pressed once the shown folder is gone (a navigation lists): it goes onto no stack.
  String one(d.at("one")), two(d.at("two")), three(d.at("three"));
  t = files::tab_open(&f.m, one.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, two.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, three.str());
  remove_tree(two.str());
  files::folder_gone(&f.m, t->view);
  files::go_back(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), one.str());
  EXPECT_EQ(t->back.len, 0);
  EXPECT_EQ(t->forward.len, 0);
}

// A Rescan, or a move of the shown folder, reported while a navigation lists: when the navigation
// fails, the shown folder is listed again.
TEST(files_rescan_during_failed_navigation) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-rescan-nav");
  const char* names[] = {"kept.txt", "lost.txt"};
  make_files(d, names, IW_COUNT(names));
  files::Tab* t = files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  // The view misses lost.txt, as when the notification of its creation was lost.
  constexpr Str lost = "lost.txt";
  fs::Change removed{.kind = fs::ChangeKind::Removed, .entry = {.name_ptr = lost.ptr, .name_len = (u32)lost.len()}};
  files::on_change(f.view(), {&removed, 1});
  REQUIRE_EQ(f.rows().str(), "kept.txt");
  files::navigate(&f.m, d.at("missing"));
  REQUIRE(t->pending);
  fs::Change rescan{.kind = fs::ChangeKind::Rescan};
  files::on_change(f.view(), {&rescan, 1});
  REQUIRE(f.wait_listed());
  EXPECT(f.m.status_error && find(f.m.status.str(), "missing") >= 0);
  EXPECT_EQ(f.rows().str(), "kept.txt lost.txt");

  // A move reported meanwhile (to the same path here, so no watch sees a rename).
  files::on_change(f.view(), {&removed, 1});
  REQUIRE_EQ(f.rows().str(), "kept.txt");
  files::navigate(&f.m, d.at("missing"));
  REQUIRE(t->pending);
  String same(f.view()->path.str());
  files::folder_moved(&f.m, f.view(), same.str());
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.rows().str(), "kept.txt lost.txt");
}

// A file written all day (a log) takes one watcher entry, updated where it is: 100,000 writes
// took 64 bytes each before (#7, an "arena exhausted" panic after 4,194,304 of them).
TEST(files_watch_changes_reuse_memory) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-watch-log");
  const char* names[] = {"a.txt", "log.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  FolderView* v = f.view();
  REQUIRE_EQ(f.rows().str(), "a.txt log.txt");
  fs::Change c{.kind = fs::ChangeKind::Modified, .entry = *v->row(f.row_of("log.txt"))};
  for (u32 i = 1; i <= 100000; i++) {
    c.entry.size = i;
    c.entry.modified += 1000;
    files::on_change(v, {&c, 1});
  }
  EXPECTF(v->extra.pos < 64 * 1024, "%zu bytes of watcher entries after 100000 writes", (size_t)v->extra.pos);
  EXPECT_EQ(f.rows().str(), "a.txt log.txt");
  EXPECT_EQ(v->row(f.row_of("log.txt"))->size, 100000);
}

// Names that come and go (temporary files) still take entries: past the bound (lowered to 64 KB
// here) the folder is listed again, once, and a change that does not fit meanwhile is skipped (the
// new listing has it), never a panic. The new view starts with no watcher entries.
TEST(files_watch_extra_bound_relists) {
  struct Bound {
    Bound() {
      g_files_extra_floor = 64 << 10;
      g_files_extra_reserve = 128 << 10;
    }
    ~Bound() { g_files_extra_floor = g_files_extra_reserve = 0; }
  };
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-watch-churn");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  Bound bound;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  Tab* t = files::active_tab(&f.m);
  FolderView* v = f.view();
  char name[32];
  auto change = [&](fs::ChangeKind kind, u32 i) {
    snprintf(name, sizeof name, "tmp%05u.txt", i);
    fs::Change c{.kind = kind, .entry = {.name_ptr = name, .name_len = (u32)strlen(name), .size = 1}};
    files::on_change(v, {&c, 1});
  };
  u32 n = 0;
  for (; n < 100000 && !t->pending; n++) {
    change(fs::ChangeKind::Added, n);
    change(fs::ChangeKind::Removed, n);
  }
  EXPECTF(t->pending, "no relist after %u names came and went: %zu bytes of watcher entries", n, (size_t)v->extra.pos);
  if (!t->pending) return;
  FolderView* p = t->pending;
  EXPECT(p->refresh);
  EXPECT_EQ(f.rows().str(), "a.txt b.txt");
  // While it lists, changes apply as long as they fit, then they are skipped.
  for (u32 i = 0; i < 4000 && t->pending == p; i++) change(fs::ChangeKind::Added, 50000 + i);
  EXPECT(t->pending == p);  // listed once
  EXPECT(v->extra.pos <= v->extra.reserved);
  EXPECT(f.row_of("tmp50000.txt") != kNoRow);
  EXPECT_EQ(f.row_of("tmp53999.txt"), kNoRow);
  REQUIRE(f.wait_listed());
  EXPECT(f.view() == p);
#if defined(__APPLE__)
  // macOS FSEvents (SinceNow) can still deliver the 2 initial make_files creation events (~126 B)
  // onto p's new stream; verify the 64 KB+ churn buffer was reset rather than carried over.
  EXPECT(p->extra.pos < 1024);
#else
  EXPECT_EQ(p->extra.pos, 0);
#endif
  EXPECT_EQ(f.rows().str(), "a.txt b.txt");
}

// A write to one file among 100,000 sorted by name updates its entry where it is: no item moves and
// no pass over the rows (each such delivery walked the rows 3 times, then up to the top row, here
// row 90,000). Other deliveries merge their changes in one pass and find the top row by a binary
// search: 1,000 new files in one delivery moved items about 50,000,000 times, one insert after
// another (#7).
TEST(files_watch_modified_in_place) {
  constexpr u32 count = 100000, k = 1000;
  Array<fs::Entry> entries;
  Array<char> names;
  entries.resize(count);
  names.resize((count + k) * 16);
  Fixture f;
  f.m.row_h = 20;
  f.m.list_h = 200;
  Tab* t = heap_new<Tab>();
  f.m.tabs.push(t);
  FolderView* v = t->view = heap_new<FolderView>();
  v->m = &f.m;
  v->tab = t;
  v->path.append("Studio");
  v->phase = files::Phase::Done;
  v->marks.resize(count);
  for (u32 i = 0; i < count; i++) {
    char* name = names.data + 16 * i;
    int len = snprintf(name, 16, "item%05u.txt", i);
    entries[i] = {.name_ptr = name, .name_len = (u32)len, .size = i + 1};
    v->items.push(&entries[i]);
    v->view.push(i);
  }
  v->unfiltered = count;
  files::click_row(&f.m, 50000, 0);
  files::set_scroll(v, 90000 * 20 + 5);  // item90000.txt at the top, 5 pixels up
  // The first write takes a watcher entry for the file (a copy); the next ones update it.
  fs::Change c{.kind = fs::ChangeKind::Modified, .entry = entries[50000]};
  files::on_change(v, {&c, 1});
  REQUIRE(v->row(50000) != &entries[50000]);
  g_files_moves = g_files_visits = 0;
  c.entry.modified += 1000;
  files::on_change(v, {&c, 1});
  EXPECTF(g_files_moves <= 2 && g_files_visits <= 4, "%llu items moved and %llu rows walked by one write among 100000",
          g_files_moves, g_files_visits);
  // It grew: the selection's size takes the difference.
  c.entry.size = 70001;
  g_files_moves = g_files_visits = 0;
  files::on_change(v, {&c, 1});
  EXPECTF(g_files_moves <= 2 && g_files_visits <= 4, "%llu items moved and %llu rows walked by a size change",
          g_files_moves, g_files_visits);
  EXPECT_EQ(v->row(50000)->size, 70001);
  EXPECT_EQ(v->cursor, 50000);
  EXPECT(v->selected(50000));
  EXPECT_EQ(v->selection.bytes, 70001);
  EXPECT_NEAR(v->scroll_y, 90000 * 20 + 5, 0.01);
  // Deselecting it takes away the size it has now (not the 50,001 bytes it had when selected).
  files::click_row(&f.m, 50000, files::ClickToggle);
  EXPECT_EQ(v->selection.count, 0);
  EXPECT_EQ(v->selection.bytes, 0);
  files::click_row(&f.m, 50000, files::ClickToggle);
  REQUIRE_EQ(v->selection.bytes, 70001);

  // 1,000 new files in one delivery, one before every 100th (item00000.new, item00100.new and so
  // on): one merge, one rebuild, and item90000.txt stays at the top, 901 rows down.
  Array<fs::Change> batch;
  batch.resize(k + 1);
  for (u32 j = 0; j < k; j++) {
    char* name = names.data + 16 * (count + j);
    int len = snprintf(name, 16, "item%05u.new", j * 100);
    batch[j] = {.kind = fs::ChangeKind::Added, .entry = {.name_ptr = name, .name_len = (u32)len, .size = 1}};
  }
  g_files_moves = g_files_visits = 0;
  files::on_change(v, {batch.data, k});
  REQUIRE_EQ(v->count(), count + k);
  EXPECTF(g_files_moves <= count + k, "%llu items moved by 1000 new files among 100000", g_files_moves);
  EXPECTF(g_files_visits <= 3 * (count + k), "%llu rows walked by 1000 new files among 100000", g_files_visits);
  EXPECT_EQ(v->row(0)->name(), "item00000.new");
  EXPECT_EQ(v->row(101)->name(), "item00100.new");
  EXPECT_EQ(v->cursor, 50501);
  EXPECT_EQ(v->row(50501)->name(), "item50000.txt");
  EXPECT(v->selected(50501));
  EXPECT_EQ(v->selection.count, 1);
  EXPECT_EQ(v->selection.bytes, 70001);
  EXPECT_NEAR(v->scroll_y, 90901 * 20 + 5, 0.01);

  // A burst of writes to the 1,000 new files, in one delivery: each entry is updated where it is.
  for (u32 j = 0; j < k; j++) {
    batch[j].kind = fs::ChangeKind::Modified;
    batch[j].entry.modified = 1;
  }
  g_files_moves = g_files_visits = 0;
  files::on_change(v, {batch.data, k});
  EXPECTF(g_files_moves == 0 && g_files_visits == 0, "%llu items moved and %llu rows walked by 1000 writes in one delivery",
          g_files_moves, g_files_visits);
  EXPECT_EQ(v->row(101)->modified, 1);
  EXPECT_NEAR(v->scroll_y, 90901 * 20 + 5, 0.01);

  // They go again in one delivery, and item50000.txt is renamed to the end, still selected and
  // under the cursor; item90000.txt moves up one row.
  for (u32 j = 0; j < k; j++) batch[j].kind = fs::ChangeKind::Removed;
  fs::Entry renamed = *v->row(50501);
  renamed.name_ptr = "zzz.txt";
  renamed.name_len = 7;
  batch[k] = {.kind = fs::ChangeKind::Renamed, .entry = renamed, .old_name = "item50000.txt"};
  g_files_moves = g_files_visits = 0;
  files::on_change(v, {batch.data, k + 1});
  REQUIRE_EQ(v->count(), count);
  EXPECTF(g_files_moves <= count + k + 1, "%llu items moved by 1000 files gone and a rename", g_files_moves);
  EXPECTF(g_files_visits <= 3 * count, "%llu rows walked by 1000 files gone and a rename", g_files_visits);
  EXPECT_EQ(v->row(50000)->name(), "item50001.txt");
  EXPECT_EQ(v->row(count - 1)->name(), "zzz.txt");
  EXPECT_EQ(v->cursor, count - 1);
  EXPECT(v->selected(count - 1));
  EXPECT_EQ(v->selection.count, 1);
  EXPECT_EQ(v->selection.bytes, 70001);
  EXPECT_NEAR(v->scroll_y, 89999 * 20 + 5, 0.01);

  // Sorted by size, zzz.txt (70,001 bytes) comes after item70000.txt (70,001 bytes, row 69,999).
  // Grown to 80,001 bytes it passes 10,000 files: that write moves its row, so the delivery takes
  // the full path, and the cursor and the selection follow it to row 80,000.
  v->sort_ready = true;
  files::set_sort(&f.m, fs::SortBy::Size, false);
  REQUIRE_EQ(v->row(70000)->name(), "zzz.txt");
  REQUIRE_EQ(v->cursor, 70000);
  fs::Change grow{.kind = fs::ChangeKind::Modified, .entry = *v->row(70000)};
  grow.entry.size = 80001;
  files::on_change(v, {&grow, 1});
  EXPECT_EQ(v->row(70000)->name(), "item70001.txt");
  EXPECT_EQ(v->row(80000)->name(), "zzz.txt");
  EXPECT_EQ(v->cursor, 80000);
  EXPECT(v->selected(80000) && !v->selected(70000));
  EXPECT_EQ(v->selection.bytes, 80001);
  files::cursor_key(&f.m, files::CursorMove::Down, true, false);  // Shift+Down: item80001.txt, 80,002 bytes
  EXPECT_EQ(v->selection.count, 2);
  EXPECT_EQ(v->selection.bytes, 80001 + 80002);
  files::click_row(&f.m, 80000, files::ClickToggle);
  files::click_row(&f.m, 80001, files::ClickToggle);
  EXPECT_EQ(v->selection.count, 0);
  EXPECT_EQ(v->selection.bytes, 0);
}

// ---------------------------------------------------------------------------------------------
// Operations

TEST(files_rename_new_folder_delete) {
  PrivateOpLoop loop;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ops");
  const char* names[] = {"keep.txt", "old name.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());

  // F2: the cursor row's name in the field; Enter renames, and the new name gets selected.
  files::click_row(&f.m, f.row_of("old name.txt"), 0);
  files::rename_start(&f.m);
  EXPECT(f.m.rename.active);
  EXPECT_EQ(f.m.rename.text.str(), "old name.txt");
  files::rename_set_text(&f.m, "new name.txt");
  files::rename_commit(&f.m);
  EXPECT(!f.m.rename.active);
  EXPECT(wait_for([&] { return f.row_of("new name.txt") != kNoRow && f.row_of("old name.txt") == kNoRow; }));
  EXPECT(exists(d.at("new name.txt")));
  EXPECT(wait_for([&] { return f.selected("new name.txt"); }));
  EXPECT_EQ(f.name_at(f.view()->cursor), "new name.txt");
  // Names with separators are refused before anything runs.
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "a/b");
  files::rename_commit(&f.m);
  EXPECT(f.m.rename.active);
  EXPECT(f.m.status_error);
  files::rename_cancel(&f.m);
  EXPECT(!f.m.rename.active);
  // A name that exists: the conflict prompt; Skip leaves both items as they were.
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "keep.txt");
  files::rename_commit(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  EXPECT_EQ(fs::path_name(f.m.conflicts[0].target.str()), "keep.txt");
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));
  EXPECT(exists(d.at("new name.txt")));
  String text;
  EXPECT(read_file(d.at("keep.txt"), &text) && text.str() == "keep.txt");

  // Ctrl+Shift+N: "New folder", then "New folder (2)", each selected with an inline rename.
  files::new_folder(&f.m);
  EXPECT(wait_for([&] { return f.m.rename.active && f.m.rename.original.str() == "New folder"; }));
  EXPECT(exists(d.at("New folder")));
  files::rename_cancel(&f.m);
  files::new_folder(&f.m);
  EXPECT(wait_for([&] { return f.m.rename.active && f.m.rename.original.str() == "New folder (2)"; }));
  files::rename_set_text(&f.m, "Projects");
  files::rename_commit(&f.m);
  EXPECT(wait_for([&] { return f.row_of("Projects") != kNoRow; }));
  EXPECT(exists(d.at("Projects")));

  // Shift+Delete asks first; Delete in the dialog deletes for good.
  files::click_row(&f.m, f.row_of("Projects"), 0);
  files::click_row(&f.m, f.row_of("new name.txt"), files::ClickToggle);
  files::delete_selection(&f.m, true);
  EXPECT(f.m.dialog.kind == files::DialogKind::ConfirmDelete);
  EXPECT_EQ(f.m.dialog.paths.len, 2);
  EXPECT(exists(d.at("Projects")));
  files::confirm_delete(&f.m);
  EXPECT(f.m.dialog.kind == files::DialogKind::None);
  EXPECT(wait_for([&] { return f.row_of("Projects") == kNoRow && f.row_of("new name.txt") == kNoRow; }));
  EXPECT(!exists(d.at("Projects")));
  EXPECT(!exists(d.at("new name.txt")));
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));  // finished operations leave the panel
}

TEST(files_rename_refuses_win32_unreachable_names) {
#if !IW_OS_WINDOWS
  test::skip("Windows-only file name rules");
  return;
#else
  PrivateOpLoop loop;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-win32-names");
  const char* names[] = {"d.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());

  auto rename_to = [&](Str current, Str wanted) {
    files::click_row(&f.m, f.row_of(current), 0);
    files::rename_start(&f.m);
    REQUIRE(f.m.rename.active);
    files::rename_set_text(&f.m, wanted);
    files::rename_commit(&f.m);
  };

  // Trailing dots and spaces are stripped, so "report." and "report. ." rename to "report".
  const Str stripped[] = {"report.", "report. ."};
  for (Str wanted : stripped) {
    rename_to("d.txt", wanted);
    EXPECT(!f.m.rename.active);
    REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
    EXPECTF(!f.m.ops.len && !f.m.status_error, "rename to \"%.*s\" failed: ops=%u err=%d status=\"%.*s\"",
            (int)wanted.len(), wanted.ptr, (unsigned)f.m.ops.len, f.m.ops.len ? (int)f.m.ops[0]->error : 0,
            (int)f.m.status.len(), f.m.status.c_str());
    if (f.m.ops.len) files::dismiss_op(&f.m, f.m.ops[0]->id);
    if (!exists(d.at("report"))) continue;
    EXPECT(wait_for([&] { return f.row_of("report") != kNoRow && f.row_of("d.txt") == kNoRow; }));
    EXPECT(exists(d.at("report")) && !exists(d.at("d.txt")));
    // Renaming "report" to "report." reduces to the same name and cancels without an op.
    rename_to("report", "report.");
    EXPECT(!f.m.rename.active && !f.m.ops.len && !f.m.status_error);
    // Rename back to d.txt for the next case.
    rename_to("report", "d.txt");
    REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
    REQUIRE(!f.m.ops.len);
    REQUIRE(wait_for([&] { return f.row_of("d.txt") != kNoRow && f.row_of("report") == kNoRow; }));
  }

  // Names that reduce to empty after dropping trailing dots and spaces are rejected immediately.
  const Str empty_after[] = {"...", ". ."};
  for (Str wanted : empty_after) {
    f.m.status.clear();
    f.m.status_error = false;
    rename_to("d.txt", wanted);
    EXPECTF(f.m.rename.active && f.m.status_error && f.m.status.str() == "That name is not valid" && !f.m.ops.len,
            "rename to \"%.*s\" active=%d err=%d status=\"%.*s\" ops=%u", (int)wanted.len(), wanted.ptr,
            (int)f.m.rename.active, (int)f.m.status_error, (int)f.m.status.len(), f.m.status.c_str(),
            (unsigned)f.m.ops.len);
    if (f.m.ops.len) {
      REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
      if (f.m.ops.len) files::dismiss_op(&f.m, f.m.ops[0]->id);
    }
    if (f.m.rename.active) files::rename_cancel(&f.m);
  }

  // Reserved device names are rejected before starting an op, keeping the rename field open.
  const Str reserved[] = {"CON", "aux.txt", "nul.tar.gz", "CON."};
  for (Str wanted : reserved) {
    f.m.status.clear();
    f.m.status_error = false;
    rename_to("d.txt", wanted);
    EXPECTF(f.m.rename.active && f.m.rename.text.str() == wanted && f.m.status_error &&
                f.m.status.str() == "That name is not valid" && !f.m.ops.len,
            "rename to \"%.*s\" active=%d text=\"%.*s\" err=%d status=\"%.*s\" ops=%u", (int)wanted.len(), wanted.ptr,
            (int)f.m.rename.active, (int)f.m.rename.text.len(), f.m.rename.text.c_str(), (int)f.m.status_error,
            (int)f.m.status.len(), f.m.status.c_str(), (unsigned)f.m.ops.len);
    if (f.m.ops.len) {
      REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
      if (f.m.ops.len) files::dismiss_op(&f.m, f.m.ops[0]->id);
    }
    if (f.m.rename.active) files::rename_cancel(&f.m);
    EXPECT(exists(d.at("d.txt")));
    EXPECT(f.row_of("d.txt") != kNoRow);
  }
#endif
}

TEST(files_copy_move_conflicts) {
  PrivateOpLoop loop;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-copy");
  REQUIRE(make_dir(d.at("src")));
  REQUIRE(make_dir(d.at("dst")));
  REQUIRE(write_file(d.at("src/a.txt"), "new a"));
  REQUIRE(write_file(d.at("src/b.txt"), "new b"));
  REQUIRE(write_file(d.at("src/c.txt"), "new c"));
  REQUIRE(write_file(d.at("dst/a.txt"), "old a"));
  REQUIRE(write_file(d.at("dst/b.txt"), "old b"));
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());

  // Ctrl+C on a, b and c, Ctrl+V in dst: a and b conflict.
  files::select_all(&f.m);
  files::copy_selection(&f.m, false);
  EXPECT_EQ(f.host.clip.len, 3);
  files::navigate(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  EXPECT_EQ(fs::path_name(f.m.conflicts[0].target.str()), "a.txt");
  EXPECT_EQ(f.m.conflicts[0].source_entry.size, 5);
  files::resolve_conflict(&f.m, fs::Resolution::Replace, false);  // a: replaced
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  EXPECT_EQ(fs::path_name(f.m.conflicts[0].target.str()), "b.txt");
  files::resolve_conflict(&f.m, fs::Resolution::KeepBoth, false);  // b: "b (2).txt"
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));
  String text;
  EXPECT(read_file(d.at("dst/a.txt"), &text) && text.str() == "new a");
  EXPECT(read_file(d.at("dst/b.txt"), &text) && text.str() == "old b");
  EXPECT(read_file(d.at("dst/b (2).txt"), &text) && text.str() == "new b");
  EXPECT(read_file(d.at("dst/c.txt"), &text) && text.str() == "new c");
  EXPECT(exists(d.at("src/a.txt")));
  // The pasted item shows up selected.
  EXPECT(wait_for([&] { return f.row_of("c.txt") != kNoRow && f.selected("c.txt"); }));

  // A second paste: skip for all.
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  files::resolve_conflict(&f.m, fs::Resolution::Skip, true);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && f.m.conflicts.len == 0; }));
  EXPECT(read_file(d.at("dst/c.txt"), &text) && text.str() == "new c");
  EXPECT(!exists(d.at("dst/a (2).txt")));

  // Ctrl+X then Ctrl+V moves (the model knows its cut), answering Cancel stops the move.
  files::navigate(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("c.txt"), 0);
  files::copy_selection(&f.m, true);
  EXPECT(f.view()->row_marks(f.row_of("c.txt")) & files::MarkCut);
  files::navigate(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  files::resolve_conflict(&f.m, fs::Resolution::Cancel, false);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && f.m.conflicts.len == 0; }));
  EXPECT(exists(d.at("src/c.txt")));
  // Again, replacing: the file moves. The watcher may report the move over dst's c.txt in two
  // batches (NTFS: REMOVED alone, then ADDED with the next read), and the move can be done before
  // either comes (#7). Held here, the watcher brings nothing in until it is done; then the first
  // batch comes alone.
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  fs::fs_test_watch_hold(true);
  files::resolve_conflict(&f.m, fs::Resolution::Replace, false);
  bool moved = wait_for([&] { return f.m.ops.len == 0 && f.m.conflicts.len == 0; });
  bool replaced_listed = f.row_of("c.txt") != kNoRow;
  constexpr Str c_txt = "c.txt";
  fs::Change removed{.kind = fs::ChangeKind::Removed, .entry = {.name_ptr = c_txt.ptr, .name_len = (u32)c_txt.len()}};
  files::on_change(f.view(), {&removed, 1});
  fs::fs_test_watch_hold(false);  // before any return: the fixture waits for the watches to go
  REQUIRE(moved);
  EXPECT(replaced_listed);
  EXPECT(!exists(d.at("src/c.txt")));
  EXPECT(read_file(d.at("dst/c.txt"), &text) && text.str() == "new c");
  EXPECT_EQ(f.m.cut_paths.len, 0);
  // Only the second batch brings the moved c.txt in. A click before it found no row: the copy took
  // the cursor's row (b.txt) and "c (2).txt" never came.
  EXPECT(wait_for([&] { return f.row_of("c.txt") != kNoRow; }));
  // It shows up selected all the same, with the cursor.
  EXPECT(f.selected("c.txt"));
  EXPECT_EQ(f.name_at(f.view()->cursor), "c.txt");

  // Copies into the folder they come from get free names, without asking.
  files::click_row(&f.m, f.row_of("c.txt"), 0);
  files::copy_selection(&f.m, false);
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && f.row_of("c (2).txt") != kNoRow; }));
  EXPECT(f.m.conflicts.len == 0);
}

TEST(files_ordered_restore_destinations) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  TempDir d("ordered-restore");
  Str sources[] = {d.at("token-a"), d.at("missing"), d.at("token-b")};
  Str targets[] = {d.at("a"), d.at("unused"), d.at("b")};
  REQUIRE(write_file(sources[0], "from A") && write_file(sources[2], "from B"));
  REQUIRE(write_file(targets[0], "resident A") && write_file(targets[2], "resident B") && write_file(d.at("a (2)"), "another"));
  BareOp b;
  b.op.opts = {.kind = fs::OpKind::Restore, .sources = {sources, 3}, .targets = {targets, 3},
               .record_transfers = true, .conflicts = fs::Resolution::KeepBoth};
  // Substitute only the native restore action: move ordinary generated files within this root.
  fs::op_restore<fs::os_rename>(&b.op);
  REQUIRE_EQ(b.op.result.failed, 1u);  // the missing token made no placement
  REQUIRE_EQ(b.op.transfers.len, 2u);
  EXPECT(b.op.transfers[0].sequence < b.op.transfers[1].sequence);
  EXPECT(fs::fs_same_path(b.op.transfers[0].source, sources[0]));
  EXPECT(fs::fs_same_path(b.op.transfers[1].source, sources[2]));
  Str a = d.at("a (3)"), bb = d.at("b (2)");
  EXPECT(fs::fs_same_path(b.op.transfers[0].actual_destination, a));
  EXPECT(fs::fs_same_path(b.op.transfers[1].actual_destination, bb));
  String bytes_a, bytes_b;
  EXPECT(read_file(a, &bytes_a) && bytes_a.str() == "from A");
  EXPECT(read_file(bb, &bytes_b) && bytes_b.str() == "from B");
}

static void check_partial_move_retirements(bool record) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  Str entries[] = {"out/set/plain", "out/set/held", "out/set/sub/child", "out/set/sub", "out/set", "out",
                   "set/plain", "set/held", "set/sub/child", "set/sub", "set"};
  OwnedOpFolder d("partial-cleanup", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  Str src = d.at("set"), out = d.at("out");
  REQUIRE(make_dir(src) && make_dir(out) && make_dir(d.at("set/sub")));
  REQUIRE(write_file(d.at("set/plain"), "plain bytes") && write_file(d.at("set/held"), "held bytes") &&
          write_file(d.at("set/sub/child"), "child bytes"));
  BareOp b;
  b.op.opts = {.kind = fs::OpKind::Move, .sources = {&src, 1}, .target = out, .record_transfers = record};
  constexpr auto across = [](Str, Str, bool, fs::OsResult* r) {
    r->cross_device = true;
    return false;
  };
  constexpr auto keep_held = [](fs::DirReader* parent, Str name, Str path, const fs::Entry& was, const fs::Entry& now, fs::OsResult* r) {
    if (name == "held") {
      r->error = fs::Error::Busy;
      return false;
    }
    return fs::os_remove_unchanged(parent, name, path, was, now, r);
  };
  bool removed = fs::op_move_item<across, keep_held>(&b.op, src, stat_of(src), out, "set");
  REQUIRE(!removed && b.op.result.error == fs::Error::Busy);
  REQUIRE(!exists(d.at("set/plain")) && !exists(d.at("set/sub")));
  REQUIRE(text_of(d.at("set/held")).str() == "held bytes");
  REQUIRE(text_of(d.at("out/set/plain")).str() == "plain bytes" && text_of(d.at("out/set/held")).str() == "held bytes" &&
          text_of(d.at("out/set/sub/child")).str() == "child bytes");
  if (!record) {
    EXPECT_EQ(b.op.transfers.len, 0u);
    return;
  }
  REQUIRE_EQ(b.op.transfers.len, 1u);
  const fs::OpTransfer& t = b.op.transfers[0];
  EXPECT(fs::fs_same_path(t.source, src) && fs::fs_same_path(t.actual_destination, d.at("out/set")));
  REQUIRE(t.partial_move);
  REQUIRE_EQ(t.partial_move->retired_roots.len, 2u);
  bool plain = false, subdir = false;
  for (Str p : t.partial_move->retired_roots) {
    plain |= fs::fs_same_path(p, d.at("set/plain"));
    subdir |= fs::fs_same_path(p, d.at("set/sub"));
  }
  EXPECT(plain && subdir);
}

TEST(files_partial_move_retirements) {
  check_partial_move_retirements(false);
  check_partial_move_retirements(true);
}

TEST(files_transfers_interrupted_new_subtree) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  Str names[] = {"out/ok", "out/fail", "out", "new/ok", "new/fail", "new"};
  OwnedOpFolder d("interrupted-copy", {names, IW_COUNT(names)});
  REQUIRE(d.root.len() && make_dir(d.at("new")));
  REQUIRE(write_file(d.at("new/ok"), "arrived") && write_file(d.at("new/fail"), "not copied"));
  // Use the real entries but fix their order and inject an unsupported entry on the copy walk.
  constexpr auto fault = [](fs::Op* op, Str path, bool details, Slice<fs::Entry>* entries, fs::OsResult* r) {
    if (!fs::op_read_dir(op, path, details, entries, r)) return false;
    IW_CHECK(entries->len == 2);
    if ((*entries)[0].name() != "ok") swap((*entries)[0], (*entries)[1]);
    IW_CHECK((*entries)[1].name() == "fail");
    (*entries)[1].flags |= fs::EntrySpecial;
    return true;
  };
  BareOp b;
  b.op.opts.record_transfers = true;
  REQUIRE(!fs::op_copy_to<fault>(&b.op, d.at("new"), stat_of(d.at("new")), d.at("out"),
                                 fs::CopyMode::New, fs::kOpNoRecord));
  REQUIRE(b.op.result.error == fs::Error::Unsupported);
  REQUIRE(text_of(d.at("out/ok")).str() == "arrived" && !exists(d.at("out/fail")));
  for (const fs::OpTransfer& t : b.op.transfers) EXPECT(!t.merged_dir);
}

TEST(files_transfers_distinct_last_writer) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  Str names[] = {"a/x", "a/hold", "a", "b/x", "b", "out/x", "out/hold", "out"};
  OwnedOpFolder d("distinct-writers", {names, IW_COUNT(names)});
  REQUIRE(d.root.len() && make_dir(d.at("a")) && make_dir(d.at("b")) && make_dir(d.at("out")));
  Str a[] = {d.at("a/x"), d.at("a/hold")}, b = d.at("b/x"), x = d.at("out/x");
  REQUIRE(write_file(a[0], "A") && write_file(a[1], "held") && write_file(b, "B") && write_file(d.at("out/hold"), "gate"));
  Fixture f;
  auto* first = files::op_launch(&f.m, {.sources = {a, 2}, .target = d.at("out")}, "First");
  REQUIRE(wait_for([&] { return f.m.conflicts.len; }));
  REQUIRE(text_of(x).str() == "A");
  auto* second = files::op_launch(&f.m, {.sources = {&b, 1}, .target = d.at("out"), .conflicts = fs::Resolution::Replace}, "Second");
  EXPECT(!second->op && second->current.str() == "Waiting for First");
  ui::testing::Screen screen({.viewport = {800, 200}});
  screen.mount(+[](const files::AppCtx& ctx) { return provide(files::kAppCtx, ctx, component(files::OpsPanel)); },
               files::AppCtx{&f.m, &screen.rt});
  EXPECT(screen.query_by_text("Waiting for First"));
  files::cancel_op(&f.m, first->id);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  screen.act();
  EXPECT(!screen.query_by_text("Waiting for First"));
  REQUIRE(text_of(x).str() == "B");
}

TEST(files_transfers_disjoint_while_waiting) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  Str names[] = {"p/x", "p", "q/source", "q/copied", "q", "held/x", "held"};
  OwnedOpFolder d("separate-ops", {names, IW_COUNT(names)});
  REQUIRE(d.root.len() && make_dir(d.at("p")) && make_dir(d.at("q")) && make_dir(d.at("held")));
  Str src = d.at("held/x"), qsrc = d.at("q/source"), qto = d.at("q/copied");
  REQUIRE(write_file(src, "first") && write_file(d.at("p/x"), "resident") && write_file(qsrc, "independent"));
  Fixture f;
  auto* a = files::op_launch(&f.m, {.sources = {&src, 1}, .target = d.at("p")}, "First");
  REQUIRE(wait_for([&] { return f.m.conflicts.len; }));
  auto* wait = files::op_launch(&f.m, {.sources = {&src, 1}, .target = d.at("p")}, "Waiting copy");
  EXPECT(!wait->op);
  u32 independent = files::op_launch(&f.m, {.kind = fs::OpKind::Move, .sources = {&qsrc, 1}, .targets = {&qto, 1}}, "Elsewhere")->id;
  REQUIRE(wait_for([&] { return !files::find_op(&f.m, independent); }));
  REQUIRE(text_of(qto).str() == "independent" && f.m.conflicts.len && f.m.conflicts[0].op_id == a->id);
  files::cancel_op(&f.m, wait->id);
  files::cancel_op(&f.m, a->id);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  EXPECT(text_of(d.at("p/x")).str() == "resident");
}

TEST(files_transfers_whole_subtree_link) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  Str names[] = {"in/set/link", "out/set/link", "in/set", "out/set", "in/target/x", "out/target/x",
                 "in/target", "out/target", "in", "out"};
  OwnedOpFolder d("whole-link", {names, IW_COUNT(names)});
  REQUIRE(d.root.len() && make_dir(d.at("in")) && make_dir(d.at("out")) && make_dir(d.at("in/set")) &&
          make_dir(d.at("in/target")) && make_dir(d.at("out/target")));
  REQUIRE(write_file(d.at("in/target/x"), "original") && write_file(d.at("out/target/x"), "different"));
#if IW_OS_WINDOWS
  if (!CreateSymbolicLinkW(fs::win_path(scratch(), d.at("in/set/link")), L"..\\target",
                           SYMBOLIC_LINK_FLAG_DIRECTORY | SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE)) {
    if (GetLastError() == ERROR_PRIVILEGE_NOT_HELD) return test::skip("relative directory links unavailable");
    REQUIRE(false);
  }
#else
  REQUIRE(make_symlink(d.at("in/set/link"), "../target", true));
#endif
  Fixture f;
  Str src = d.at("in/set");
  files::op_launch(&f.m, {.sources = {&src, 1}, .target = d.at("out")}, "Copy");
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(text_of(d.at("in/set/link/x")).str() == "original" && text_of(d.at("out/set/link/x")).str() == "different");
}

TEST(files_transfer_r1_partial_history) {
  PrivateOpLoop loop;
  for (int last_fails = 0; last_fails < 2; last_fails++) {
    ArenaScope scope(scratch());
    Str names[] = {"out/a", "out/b", "out/c", "out", "set/a", "set/b", "set/c", "set"};
    OwnedOpFolder d("observe-mid-tree", {names, IW_COUNT(names)});
    REQUIRE(d.root.len() && make_dir(d.at("set")));
    Str inputs[] = {"set/a", "set/b", "set/c"};
    for (Str name : inputs) REQUIRE(write_file(d.at(name), name));
    static int fail_last;
    fail_last = last_fails;
    constexpr auto list = [](fs::Op* op, Str path, bool details, Slice<fs::Entry>* entries, fs::OsResult* r) {
      if (!fs::op_read_dir(op, path, details, entries, r)) return false;
      IW_CHECK(entries->len == 3);
      for (u32 i = 0; i < 3; i++)
        for (u32 j = i + 1; j < 3; j++)
          if ((*entries)[i].name()[0] > (*entries)[j].name()[0]) swap((*entries)[i], (*entries)[j]);
      (*entries)[0].flags |= fs::EntrySpecial;
      if (fail_last) (*entries)[2].flags |= fs::EntrySpecial;
      return true;
    };
    BareOp b;
    static fs::Op* observing;
    observing = &b.op;
    fs::fs_store(&fs::g_fs_test_op_hook, +[](u32 where, Str path) {
      if (where == fs::kFsTestCopied && fs::path_name(path) == "b") fs::op_record_transfers(observing);
    });
    bool copied = fs::op_copy_to<list>(&b.op, d.at("set"), stat_of(d.at("set")), d.at("out"), fs::CopyMode::New, fs::kOpNoRecord);
    fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str))nullptr);
    observing = nullptr;
    REQUIRE(!copied && !exists(d.at("out/a")) && exists(d.at("out/b")) && exists(d.at("out/c")) == !last_fails);
    bool saw_c = false;
    for (const fs::OpTransfer& t : b.op.transfers) {
      EXPECT(exists(t.actual_destination));  // no receipt for the unobserved, failed a
      saw_c |= fs::fs_same_path(t.actual_destination, d.at("out/c"));
    }
    EXPECT(saw_c == !last_fails);
  }
}

TEST(files_transfer_r1_late_link_boundary) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  Str names[] = {"out/set/link", "out/set", "out", "set/link", "set", "target"};
  OwnedOpFolder d("observe-after-link", {names, IW_COUNT(names)});
  REQUIRE(d.root.len() && make_dir(d.at("set")) && make_dir(d.at("out")) && make_dir(d.at("target")));
  REQUIRE(make_dir_link(d.at("set/link"), d.at("target")));
  BareOp b;
  Str src = d.at("set");
  b.op.opts.sources = {&src, 1};
  b.op.opts.target = d.at("out");
  static fs::Op* observing;
  observing = &b.op;
  fs::fs_store(&fs::g_fs_test_op_hook, +[](u32 where, Str) {
    if (where == fs::kFsTestCopied) fs::op_record_transfers(observing);
  });
  fs::op_copy_move(&b.op, false);
  fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str))nullptr);
  observing = nullptr;
  REQUIRE(!b.op.result.failed && is_dir_link(stat_of(d.at("out/set/link"))));
  for (const fs::OpTransfer& t : b.op.transfers) {
    if (t.merged_dir || t.incomplete_dir || !fs::fs_inside(d.at("set/link/under"), t.source)) continue;
    bool bounded = (t.flags & fs::EntryLink) != 0;
    for (Str link : t.link_roots)
      if (fs::fs_inside(d.at("set/link/under"), link)) bounded = true;
    EXPECT(bounded);
  }
}

#if IW_OS_WINDOWS
TEST(files_transfer_r1_windows_scopes) {
  ArenaScope scope(scratch());
  OwnedOpFolder d("scope-spelling", {});
  REQUIRE(d.root.len());
  Str folder = d.at("Données");
  String alias("\\\\?\\");
  alias.append(d.at("DONNÉES"));
  EXPECT(files::scopes_overlap(folder, d.at("DONNÉES/child")));
  EXPECT(files::scopes_overlap(folder, fs::path_join(scratch(), alias.str(), "child")));
  EXPECT(files::scopes_overlap(alias.str(), folder));
  EXPECT(!files::scopes_overlap(folder, d.at("DONNÉES-other/child")));
  // Device-namespace spellings of a drive or a share are the same scope, not a share named "." or "?".
  String device("\\\\.\\");
  device.append(d.at("DONNÉES"));
  EXPECT(files::scopes_overlap(folder, fs::path_join(scratch(), device.str(), "child")));
  EXPECT(files::scopes_overlap(device.str(), folder));
  EXPECT(files::scopes_overlap("\\\\.\\c:\\a", "C:\\A\\b"));
  EXPECT(files::scopes_overlap("//./C:/a", "C:\\a"));
  EXPECT(!files::scopes_overlap("\\\\.\\C:\\ab", "C:\\a"));
  EXPECT(!files::scopes_overlap("\\\\?\\C:\\a", "C:\\ab"));
  EXPECT(files::scopes_overlap("\\\\.\\UNC\\server\\share\\a", "\\\\server\\share\\a\\b"));
  EXPECT(files::scopes_overlap("\\\\?\\unc\\Server\\share", "\\\\server\\SHARE\\x"));
  EXPECT(!files::scopes_overlap("\\\\.\\UNC\\server\\share", "\\\\server\\shares"));
  EXPECT(!files::scopes_overlap("\\\\.\\C:\\a", "\\\\server\\C:\\a"));
}
#endif

TEST(files_cancel_copy) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-cancel");
  REQUIRE(make_dir(d.at("src")));
  REQUIRE(make_dir(d.at("dst")));
  char name[32];
  for (u32 i = 0; i < 40; i++) {
    snprintf(name, sizeof name, "src/f%02u.bin", i);
    REQUIRE(write_size(d.at(cstr(name)), 256 << 10));
  }
  files::tab_open(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  Str* paths = arena_array<Str>(scratch(), 1);
  paths[0] = d.at("src");
  u32 id = files::start_transfer(&f.m, {paths, 1}, d.at("dst"), false);
  REQUIRE(id != 0);
  EXPECT(files::find_op(&f.m, id) != nullptr);
  files::cancel_op(&f.m, id);
  EXPECT(wait_for([&] { return files::find_op(&f.m, id) == nullptr; }));  // cancelled: off the panel
  EXPECT(!f.m.status_error);
  // Whatever was copied stays whole: no partial file is left behind.
  DirList copied(d.at("dst/src"));
  for (const fs::Entry& e : copied.all) EXPECT_EQ(e.size, 256u << 10);
}

// The clipboard's effect decides cut or copy: the same paths copied by another app after a cut
// here paste as a copy. A cut paste moves, tells the clipboard (with its count from before the
// read) and the cut rows stop showing cut; a clipboard another app changed drops the cut marks.
TEST(files_clipboard_cut_copy_paste) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-clip");
  REQUIRE(make_dir(d.at("src")));
  REQUIRE(make_dir(d.at("dst")));
  REQUIRE(write_file(d.at("src/a.txt"), "a"));
  REQUIRE(write_file(d.at("src/b.txt"), "b"));
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());

  // Nothing on the clipboard: the background menu's Paste is off; rows have no Paste.
  files::menu_open(&f.m, {10, 10}, false);
  EXPECT(!f.m.menu.can_paste);
  files::menu_close(&f.m);

  // Cut a.txt, then another app copies the same file: the paste copies it.
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  files::copy_selection(&f.m, true);
  EXPECT(f.host.clip_cut);
  EXPECT(f.view()->row_marks(f.row_of("a.txt")) & files::MarkCut);
  Str a = d.at("src/a.txt");
  external_clip(&f.host, {&a, 1}, false);
  files::menu_open(&f.m, {10, 10}, false);
  EXPECT(f.m.menu.can_paste);
  // Opening the menu looked at the clipboard: a.txt no longer shows cut.
  EXPECT(!(f.view()->row_marks(f.row_of("a.txt")) & files::MarkCut));
  EXPECT_EQ(f.m.cut_paths.len, 0);
  files::menu_open(&f.m, {10, 10}, true);
  EXPECT(!f.m.menu.can_paste);
  files::menu_close(&f.m);
  files::navigate(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/a.txt")); }));
  EXPECT(exists(d.at("src/a.txt")));
  EXPECT_EQ(f.host.cut_pasted.len, 0);
  EXPECT_EQ(f.host.clip.len, 1);

  // A cut here, pasted: a move, the clipboard empties (it was still the cut).
  files::navigate(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("b.txt"), 0);
  files::copy_selection(&f.m, true);
  u64 seq = f.host.clip_seq;
  files::navigate(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/b.txt")); }));
  EXPECT(!exists(d.at("src/b.txt")));
  REQUIRE_EQ(f.host.cut_pasted.len, 1);
  EXPECT_EQ(f.host.cut_pasted[0], seq);
  EXPECT_EQ(f.host.clip.len, 0);
  EXPECT_EQ(f.m.cut_paths.len, 0);
  EXPECT_EQ(f.m.status.str(), "Moved 1 item");  // not "Cut 1 item" any longer

  // Another app's cut: pasted here, it moves too.
  REQUIRE(write_file(d.at("c.txt"), "c"));
  Str c = d.at("c.txt");
  external_clip(&f.host, {&c, 1}, true);
  seq = f.host.clip_seq;
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/c.txt")) && f.row_of("c.txt") != kNoRow; }));
  EXPECT(!exists(d.at("c.txt")));
  REQUIRE_EQ(f.host.cut_pasted.len, 2);
  EXPECT_EQ(f.host.cut_pasted[1], seq);

  // A cut the clipboard lost while the window was away (FocusIn checks): the marks go.
  files::click_row(&f.m, f.row_of("c.txt"), 0);
  files::copy_selection(&f.m, true);
  EXPECT(f.view()->row_marks(f.row_of("c.txt")) & files::MarkCut);
  files::clipboard_check(&f.m);
  EXPECT(f.view()->row_marks(f.row_of("c.txt")) & files::MarkCut);  // unchanged: still cut
  external_clip(&f.host, {&a, 1}, false);
  files::clipboard_check(&f.m);
  EXPECT(!(f.view()->row_marks(f.row_of("c.txt")) & files::MarkCut));
}

// Ctrl+A, Ctrl+X in a folder of 50,000 files marks every row cut in one pass: a set of the cut
// names in the folder, then one lookup per row (50,000 inserts, 50,000 lookups). A scan of the rows
// for each cut path took n(n+1)/2 = 1,250,025,000 name compares. Another folder's rows stay unmarked.
TEST(files_cut_marks_linear) {
  constexpr u32 count = 50000;
  Array<fs::Entry> entries;
  Array<char> names;
  entries.resize(count);
  names.resize(count * 16);
  for (u32 i = 0; i < count; i++) {
    char* name = names.data + 16 * i;
    int len = snprintf(name, 16, "item%05u.txt", i);
    entries[i] = {.name_ptr = name, .name_len = (u32)len};
  }
  Fixture f;
  // In-memory listings (no disk): "Other" holds the first 3 names, "Studio" all of them. The model
  // frees the tabs and the views.
  auto folder = [&](Str path, u32 n) {
    Tab* t = heap_new<Tab>();
    f.m.tabs.push(t);
    FolderView* v = t->view = heap_new<FolderView>();
    v->m = &f.m;
    v->tab = t;
    v->path.append(path);
    v->phase = files::Phase::Done;
    v->marks.resize(n);
    for (u32 i = 0; i < n; i++) {
      v->items.push(&entries[i]);
      v->view.push(i);
    }
    v->unfiltered = n;
    return v;
  };
  FolderView* other = folder("Other", 3);
  FolderView* v = folder("Studio", count);
  f.m.active = 1;
  files::select_all(&f.m);
  g_files_cut_compares = 0;
  files::copy_selection(&f.m, true);
  REQUIRE_EQ(f.m.cut_paths.len, count);
  unsigned long long bound = 3ull * count;
  EXPECTF(g_files_cut_compares <= bound, "compares %llu > %llu", g_files_cut_compares, bound);
  if (test::verbose()) printf("  %u rows cut: %llu compares\n", (unsigned)count, g_files_cut_compares);
  u32 cut = 0;
  for (u32 i = 0; i < count; i++) cut += (v->marks[i] & files::MarkCut) != 0;
  EXPECT_EQ(cut, count);
  for (u32 i = 0; i < other->marks.len; i++) EXPECT(!(other->marks[i] & files::MarkCut));
}

// Cut rows look cut in every listing of their folder while the clipboard holds the cut: after a
// refresh (a watcher's rescan refreshes too), after Back, in a new tab, and from the first batch of a
// listing on. Once another app replaces the clipboard, a new listing marks nothing.
TEST(files_cut_mark_survives_relist) {
  static constexpr fs::Entry kBatch[] = {{"a.txt", 5}, {"b.txt", 5}, {"c.txt", 5}};
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-cut-relist");
  const char* names[] = {"sub/", "a.txt", "b.txt", "c.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  files::click_row(&f.m, f.row_of("c.txt"), files::ClickToggle);
  files::copy_selection(&f.m, true);
  // The names of the rows marked cut, joined by spaces.
  auto cut = [&] {
    String o;
    FolderView* v = f.view();
    for (u32 r = 0; v && r < v->count(); r++)
      if (v->row_marks(r) & files::MarkCut) {
        if (o.len()) o.append(' ');
        o.append(v->row(r)->name());
      }
    return o;
  };
  EXPECT_EQ(cut().str(), "a.txt c.txt");
  files::refresh(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(cut().str(), "a.txt c.txt");
  files::navigate(&f.m, d.at("sub"));
  REQUIRE(f.wait_listed());
  files::go_back(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(cut().str(), "a.txt c.txt");
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  REQUIRE_EQ(f.m.tabs.len, 2u);
  EXPECT_EQ(cut().str(), "a.txt c.txt");

  // A listing of the folder fed by hand: it shows at its first batch (a.txt b.txt), with a.txt cut
  // at once; c.txt comes in the second batch and is marked when the listing completes.
  Tab* t = files::active_tab(&f.m);
  FolderView* v = heap_new<FolderView>();
  v->m = &f.m;
  v->tab = t;
  v->id = f.m.next_id++;
  v->path.append(d.str());
  v->sort_ready = true;  // no listing: skip the directory identity lookup
  t->pending = v;
  files::on_batch(v, {kBatch, 2});
  REQUIRE(t->view == v);
  EXPECT_EQ(cut().str(), "a.txt");
  files::on_batch(v, {kBatch + 2, 1});
  files::on_done(v, {});
  EXPECT_EQ(cut().str(), "a.txt c.txt");

  // Another app copies b.txt: the clipboard no longer holds the cut (nothing has checked it yet).
  Str b = d.at("b.txt");
  external_clip(&f.host, {&b, 1}, false);
  files::refresh(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(cut().str(), "");
  EXPECT_EQ(f.m.cut_paths.len, 2u);
}

// Ctrl+Z undoes the last operation: a rename, a move, a copy, a new folder, a delete to the trash.
// Items put over others (Replace) are not undone.
TEST(files_undo) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-undo");
  REQUIRE(make_dir(d.at("src")));
  REQUIRE(make_dir(d.at("dst")));
  REQUIRE(write_file(d.at("src/a.txt"), "a"));
  REQUIRE(write_file(d.at("src/b.txt"), "b"));
  REQUIRE(write_file(d.at("dst/b.txt"), "old b"));
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  EXPECT(!files::can_undo(&f.m));
  EXPECT_EQ(files::undo_label(&f.m), "Undo");

  // Rename, undone.
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "z.txt");
  files::rename_commit(&f.m);
  EXPECT(wait_for([&] {
    return f.m.ops.len == 0 && exists(d.at("src/z.txt")) && f.row_of("z.txt") != kNoRow && f.row_of("a.txt") == kNoRow;
  }));
  EXPECT_EQ(files::undo_label(&f.m), "Undo rename");
  files::undo(&f.m);
  EXPECT(wait_for([&] {
    return f.m.ops.len == 0 && exists(d.at("src/a.txt")) && f.row_of("a.txt") != kNoRow && f.row_of("z.txt") == kNoRow;
  }));
  EXPECT(!exists(d.at("src/z.txt")));
  EXPECT(!files::can_undo(&f.m));  // an undo is not undone

  // Move (cut and paste), undone: back where it came from.
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  files::copy_selection(&f.m, true);
  files::navigate(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/a.txt")); }));
  EXPECT_EQ(files::undo_label(&f.m), "Undo move");
  EXPECT_EQ(f.m.status.str(), "Moved 1 item");
  files::undo(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("src/a.txt")); }));
  EXPECT(!exists(d.at("dst/a.txt")));
  EXPECT_EQ(f.m.status.str(), "Undone");

  // A copy that met a conflict, kept both: undone (by the name it got). One that replaced: nothing
  // to undo (what it replaced is gone).
  files::navigate(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("b.txt"), 0);
  files::copy_selection(&f.m, false);
  files::navigate(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  files::resolve_conflict(&f.m, fs::Resolution::KeepBoth, false);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/b (2).txt")) && f.row_of("b (2).txt") != kNoRow; }));
  EXPECT_EQ(files::undo_label(&f.m), "Undo copy");
  REQUIRE_EQ(f.m.undo.len, 1);
  EXPECT_EQ(fs::path_name(f.m.undo[0].to[0].str()), "b (2).txt");
  f.m.undo.clear();
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  files::resolve_conflict(&f.m, fs::Resolution::Replace, false);
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));
  EXPECT(!files::can_undo(&f.m));

  // New folder, then a copy: undone newest first, each to the trash.
  files::new_folder(&f.m);
  EXPECT(wait_for([&] { return f.m.rename.active; }));
  files::rename_cancel(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));
  EXPECT_EQ(files::undo_label(&f.m), "Undo new folder");
  Str a = d.at("src/a.txt");
  external_clip(&f.host, {&a, 1}, false);
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/a.txt")); }));
  EXPECT_EQ(files::undo_label(&f.m), "Undo copy");
  files::undo(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 || f.m.status_error; }));
  if (trash_unsupported(f.m)) return test::skip("no trash support on this volume");
  EXPECT(!f.m.status_error);
  EXPECT(!exists(d.at("dst/a.txt")));
  EXPECT(exists(d.at("src/a.txt")));
  files::undo(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && !exists(d.at("dst/New folder")); }));

  // Delete to the trash, undone: restored.
  files::click_row(&f.m, f.row_of("b (2).txt"), 0);
  files::delete_selection(&f.m, false);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && !exists(d.at("dst/b (2).txt")); }));
  EXPECT_EQ(files::undo_label(&f.m), "Undo delete");
  files::undo(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/b (2).txt")); }));
  String text;
  EXPECT(read_file(d.at("dst/b (2).txt"), &text) && text.str() == "b");
  EXPECT(!files::can_undo(&f.m));
}

TEST(files_undo_rename_win32_reserved_names) {
#if !IW_OS_WINDOWS
  test::skip("Windows-only file name rules");
  return;
#else
  PrivateOpLoop loop;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-undo-win32-names");
  REQUIRE(write_file(d.at("old.txt"), "old"));
  REQUIRE(write_file(d.at("report."), "dot"));
  REQUIRE(write_file(d.at("aux.txt"), "aux"));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());

  auto rename_to = [&](Str from, Str to) {
    REQUIRE(wait_for([&] { return f.row_of(from) != kNoRow; }));
    files::click_row(&f.m, f.row_of(from), 0);
    files::rename_start(&f.m);
    REQUIRE(f.m.rename.active);
    files::rename_set_text(&f.m, to);
    files::rename_commit(&f.m);
    REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
    REQUIRE(!f.m.ops.len && !f.m.status_error);
    REQUIRE(exists(d.at(to)) && !exists(d.at(from)));
  };

  rename_to("old.txt", "older.txt");
  rename_to("report.", "fixed.txt");
  rename_to("aux.txt", "notes.txt");
  REQUIRE_EQ(f.m.undo.len, 3u);

  // Undoing back to "aux.txt", then "report.", must succeed and unblock the older undo of "old.txt".
  const struct {
    Str from;
    Str to;
    Str data;
  } steps[] = {
      {"notes.txt", "aux.txt", "aux"},
      {"fixed.txt", "report.", "dot"},
      {"older.txt", "old.txt", "old"},
  };
  for (u32 i = 0; i < IW_COUNT(steps); i++) {
    files::undo(&f.m);
    REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
    EXPECTF(!f.m.ops.len && !f.m.status_error, "undo #%u (%.*s -> %.*s) failed: ops=%u err=%d status=\"%.*s\"", i,
            (int)steps[i].from.len(), steps[i].from.ptr, (int)steps[i].to.len(), steps[i].to.ptr, (unsigned)f.m.ops.len,
            f.m.ops.len ? (int)f.m.ops[0]->error : 0, (int)f.m.status.len(), f.m.status.c_str());
    if (f.m.ops.len) files::dismiss_op(&f.m, f.m.ops[0]->id);
    EXPECT(exists(d.at(steps[i].to)) && !exists(d.at(steps[i].from)));
    String body;
    EXPECT(read_file(d.at(steps[i].to), &body) && body.str() == steps[i].data);
  }
  EXPECT_EQ(f.m.undo.len, 0u);
  EXPECT(!files::can_undo(&f.m));
#endif
}

// Drags out of the list and drops onto it: the selection goes to Host::drag_files from a posted
// task; drops move this app's own drags on one volume and copy others (Ctrl copies, Shift moves,
// Alt refuses); a folder does not go into itself and items not into the folder they are in.
TEST(files_drag_and_drop) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-dnd");
  REQUIRE(make_dir(d.at("sub")));
  REQUIRE(make_dir(d.at("other")));
  REQUIRE(write_file(d.at("a.txt"), "a"));
  REQUIRE(write_file(d.at("b.txt"), "b"));
  REQUIRE(write_file(d.at("other/x.txt"), "x"));
  fs::Volume vol{.path = d.str()};
  files::set_volumes(&f.m, {&vol, 1});
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  using namespace platform;
  constexpr u8 kAll = DropCopy | DropMove | DropLink;

  // Drag a.txt and b.txt: the platform gets both, after the press's dispatch.
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  files::click_row(&f.m, f.row_of("b.txt"), files::ClickToggle);
  files::drag_out(&f.m);
  EXPECT_EQ(f.host.drags, 0);
  EXPECT(wait_for([&] { return !f.m.drag_pending; }));  // the posted drag ran
  REQUIRE_EQ(f.host.drags, 1);
  REQUIRE_EQ(f.host.dragged.len, 2);
  EXPECT_EQ(fs::path_name(f.host.dragged[0].str()), "a.txt");
  EXPECT_EQ(fs::path_name(f.host.dragged[1].str()), "b.txt");
  // Over sub: an own drag on one volume moves; Ctrl copies; Alt and Ctrl+Shift refuse.
  u32 sub = f.row_of("sub");
  EXPECT_EQ(files::drop_over(&f.m, sub, kAll, 0), DropMove);
  EXPECT_EQ(f.m.drop_row, sub);
  EXPECT_EQ(files::drop_over(&f.m, sub, kAll, ModCtrl), DropCopy);
  EXPECT_EQ(files::drop_over(&f.m, sub, kAll, ModAlt), DropNone);
  EXPECT_EQ(files::drop_over(&f.m, sub, kAll, ModCtrl | ModShift), DropNone);
  EXPECT_EQ(f.m.drop_row, kNoRow);
  EXPECT_EQ(files::drop_over(&f.m, sub, DropCopy, 0), DropCopy);  // what the source allows
  // Over the folder they are in (the background, a file row): a move does nothing, a copy duplicates.
  EXPECT_EQ(files::drop_over(&f.m, kNoRow, kAll, 0), DropNone);
  EXPECT_EQ(files::drop_over(&f.m, f.row_of("a.txt"), kAll, 0), DropNone);
  EXPECT_EQ(files::drop_over(&f.m, kNoRow, kAll, ModCtrl), DropCopy);
  // Dropped on sub: moved by this app; the drag's end then deletes nothing.
  Str dragged[2] = {f.host.dragged[0].str(), f.host.dragged[1].str()};
  EXPECT_EQ(files::drop(&f.m, sub, {dragged, 2}, kAll, 0), DropMove);
  EXPECT_EQ(f.m.drop_row, kNoRow);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("sub/a.txt")) && exists(d.at("sub/b.txt")); }));
  files::drag_done(&f.m, DropMove, true);
  test_fs::pump();
  EXPECT(exists(d.at("sub/a.txt")));
  EXPECT_EQ(f.m.ops.len, 0);
  EXPECT_EQ(f.m.dragging.len, 0);

  // A folder over itself: refused.
  files::click_row(&f.m, f.row_of("sub"), 0);
  files::drag_out(&f.m);
  EXPECT(wait_for([&] { return !f.m.drag_pending; }));  // the posted drag ran
  EXPECT_EQ(files::drop_over(&f.m, f.row_of("sub"), kAll, 0), DropNone);
  Str self = d.at("sub");
  EXPECT_EQ(files::drop(&f.m, f.row_of("sub"), {&self, 1}, kAll, 0), DropNone);
  files::drag_done(&f.m, DropNone, false);

  // From another app (no drag of ours): a copy unless Shift. A copy the source does not allow is
  // refused, not made a move (its items would go); a move it does not allow copies.
  EXPECT_EQ(files::drop_over(&f.m, kNoRow, kAll, 0), DropCopy);
  EXPECT_EQ(files::drop_over(&f.m, kNoRow, kAll, ModShift), DropMove);
  EXPECT_EQ(files::drop_over(&f.m, kNoRow, DropMove, 0), DropNone);
  EXPECT_EQ(files::drop_over(&f.m, kNoRow, DropMove, ModCtrl), DropNone);
  EXPECT_EQ(files::drop_over(&f.m, kNoRow, DropCopy, ModShift), DropCopy);
  Str x = d.at("other/x.txt");
  EXPECT_EQ(files::drop(&f.m, kNoRow, {&x, 1}, kAll, 0), DropCopy);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("x.txt")) && f.row_of("x.txt") != kNoRow; }));
  EXPECT(exists(d.at("other/x.txt")));

  // A drag the platform refused leaves nothing behind; one whose target copied a move and leaves
  // the originals to us puts them in the trash.
  f.host.drag_ok = false;
  files::click_row(&f.m, f.row_of("x.txt"), 0);
  files::drag_out(&f.m);
  EXPECT(wait_for([&] { return !f.m.drag_pending; }));  // the posted drag ran
  EXPECT_EQ(f.m.dragging.len, 0);
  f.host.drag_ok = true;
  files::drag_out(&f.m);
  EXPECT(wait_for([&] { return !f.m.drag_pending; }));  // the posted drag ran
  EXPECT_EQ(f.m.dragging.len, 1);
  u32 undo_steps = f.m.undo.len;
  files::drag_done(&f.m, DropMove, true);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 || f.m.status_error; }));
  if (trash_unsupported(f.m)) return test::skip("no trash support on this volume");
  EXPECT(!f.m.status_error);
  EXPECT(f.m.status.str() != "Undone");
  EXPECT(!exists(d.at("x.txt")));
  EXPECT_EQ(f.m.undo.len, undo_steps);  // the drag's own cleanup is not an undo step
}

// A volume holds the paths under its root on a component boundary: an own drag from "vol2" into
// "vol" (the one volume known) copies, it is not on vol.
TEST(files_drop_volume_boundary) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-volb");
  REQUIRE(make_dir(d.at("vol")) && make_dir(d.at("vol/in")) && make_dir(d.at("vol2")));
  REQUIRE(write_file(d.at("vol2/x.txt"), "x") && write_file(d.at("vol/y.txt"), "y"));
  fs::Volume vol{.path = d.at("vol")};
  files::set_volumes(&f.m, {&vol, 1});
  files::tab_open(&f.m, d.at("vol2"));
  REQUIRE(f.wait_listed());
  using namespace platform;
  constexpr u8 kAll = DropCopy | DropMove;
  files::click_row(&f.m, f.row_of("x.txt"), 0);
  files::drag_out(&f.m);
  EXPECT(wait_for([&] { return !f.m.drag_pending; }));
  files::navigate(&f.m, d.at("vol"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(files::drop_over(&f.m, f.row_of("in"), kAll, 0), DropCopy);
  files::drag_done(&f.m, DropNone, false);
  // From vol itself: a move.
  files::click_row(&f.m, f.row_of("y.txt"), 0);
  files::drag_out(&f.m);
  EXPECT(wait_for([&] { return !f.m.drag_pending; }));
  EXPECT_EQ(files::drop_over(&f.m, f.row_of("in"), kAll, 0), DropMove);
  files::drag_done(&f.m, DropNone, false);
}

TEST(files_undo_partial_folder_retry) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"D/a", "D/b", "D/b (2)", "m/D/a", "m/D/b", "D", "m/D", "m"};
  OwnedOpFolder d("folder-retry", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Fixture f;
  Str src = d.at("D"), dir = d.at("m");
  REQUIRE(make_dir(src) && make_dir(dir));
  REQUIRE(write_file(d.at("D/a"), "a") && write_file(d.at("D/b"), "b"));
  files::start_transfer(&f.m, {&src, 1}, dir, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(make_dir(src) && write_file(d.at("D/b"), "keep"));
  REQUIRE(fs::os_file_id(src));
  for (int attempt = 0; attempt < 2; ++attempt) {
    files::undo(&f.m);
    fs::Resolution answers[] = {fs::Resolution::Replace, attempt ? fs::Resolution::KeepBoth : fs::Resolution::Skip};
    for (fs::Resolution answer : answers) {
      REQUIRE(wait_for([&] { return f.m.conflicts.len || f.m.status_error; }));
      EXPECTF(f.m.conflicts.len, "attempt %d: %s", attempt + 1, f.m.status.c_str());
      if (!f.m.conflicts.len) return;
      files::resolve_conflict(&f.m, answer, false);
    }
    REQUIRE(wait_for([&] { return !f.m.ops.len; }));
    EXPECT(exists(d.at("D/a")));
  }
  EXPECT(!files::can_undo(&f.m) && !exists(d.at("m/D")) && exists(d.at("D/b (2)")));
}

TEST(files_undo_retry_withdrawn_merge_destination) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"D/a", "D/b", "D/a (2)", "D/b (2)", "aside/a", "aside/b", "m/D/a", "m/D/b", "D", "aside", "m/D", "m"};
  OwnedOpFolder d("withdrawn-retry", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Fixture f;
  Str dst = d.at("D"), dir = d.at("m"), src = d.at("m/D"), aside = d.at("aside");
  REQUIRE(make_dir(dst) && make_dir(dir));
  REQUIRE(write_file(d.at("D/a"), "a") && write_file(d.at("D/b"), "b"));
  files::start_transfer(&f.m, {&dst, 1}, dir, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  DirList order(src);
  REQUIRE_EQ(order.all.len, 2);
  Str first = test_fs::join(dst, order.all[0].name()), conflict = test_fs::join(dst, order.all[1].name());
  REQUIRE(make_dir(dst) && write_file(conflict, "keep") && fs::os_file_id(dst));
  auto prompt = [&] {
    return wait_for([&] { return f.m.conflicts.len || (f.m.ops.len && f.m.ops[0]->done); }) && f.m.conflicts.len;
  };
  files::undo(&f.m);
  REQUIRE(prompt());
  files::resolve_conflict(&f.m, fs::Resolution::Replace, false);
  REQUIRE(prompt());
  REQUIRE(exists(first));
  fs::OsResult r;
  REQUIRE(fs::os_rename(dst, aside, false, &r));
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  REQUIRE(wait_for([&] { return f.m.ops.len && f.m.ops[0]->done; }));
  EXPECT_EQ(f.m.ops[0]->error, fs::Error::Busy);
  files::dismiss_op(&f.m, f.m.ops[0]->id);
  REQUIRE(fs::os_rename(aside, dst, false, &r) && fs::os_file_id(dst));
  files::undo(&f.m);
  REQUIRE(prompt());
  files::resolve_conflict(&f.m, fs::Resolution::Replace, false);
  REQUIRE(prompt());
  files::resolve_conflict(&f.m, fs::Resolution::KeepBoth, false);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  String text;
  EXPECT(!files::can_undo(&f.m) && !exists(src) && exists(first));
  EXPECT(read_file(conflict, &text) && text.str() == "keep");
  EXPECT(exists(order.all[1].name() == "a" ? d.at("D/a (2)") : d.at("D/b (2)")));
}

// Waits for f's operations to leave the panel. One that prompts or fails (it stays, done) ends the
// wait at once with what happened, e.g. `Moving "D" to m failed: a file or folder in it is open in
// another program (...\D)`, instead of when the wait runs out.
static bool ops_left(Fixture& f) {
  auto stays = [&]() -> const files::OpRecord* {
    for (const files::OpRecord* r : f.m.ops)
      if (r->done) return r;
    return nullptr;
  };
  wait_for([&] { return !f.m.ops.len || f.m.conflicts.len || stays(); });
  if (f.m.conflicts.len) {
    const files::ConflictPrompt& c = f.m.conflicts[0];
    test::fail(__FILE__, __LINE__, "unexpected prompt: %s is in the way of %s", c.target.c_str(), c.source.c_str());
  } else if (const files::OpRecord* r = stays()) {
    Str why = fs::error_text(r->error);
    test::fail(__FILE__, __LINE__, "%s failed: %.*s (%s)", r->title.c_str(), (int)why.len(), why.ptr, r->error_path.c_str());
  }
  return !f.m.ops.len;
}

static void nested_journal_retry(bool change) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"D/a/n/p", "D/a/n/q", "D/b/n/p", "D/b/n/q", "D/a/n/p (2)", "D/a/n/q (2)",
                 "D/b/n/p (2)", "D/b/n/q (2)", "m/D/a/n/p", "m/D/a/n/q", "m/D/b/n/p", "m/D/b/n/q",
                 "aside/p", "aside/q", "saved", "aside", "D/a/n", "D/b/n", "m/D/a/n", "m/D/b/n",
                 "D/a", "D/b", "m/D/a", "m/D/b", "D", "m/D", "m"};
  OwnedOpFolder d("nested-journal", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Fixture f;
  Str dst = d.at("D"), dir = d.at("m"), src = d.at("m/D");
  REQUIRE(make_dir(dst) && make_dir(dir));
  Str parts[] = {"a", "b"};
  for (Str part : parts) {
    Str branch = test_fs::join(dst, part), n = test_fs::join(branch, "n");
    REQUIRE(make_dir(branch) && make_dir(n));
    REQUIRE(write_file(test_fs::join(n, "p"), "p") && write_file(test_fs::join(n, "q"), "q"));
  }
  files::start_transfer(&f.m, {&dst, 1}, dir, true, fs::Resolution::Ask);
  REQUIRE(ops_left(f));
  DirList order(src);
  REQUIRE_EQ(order.all.len, 2);
  Str sub = test_fs::join(dst, order.all[1].name()), nested = test_fs::join(sub, "n");
  REQUIRE(make_dir(dst) && make_dir(sub) && make_dir(nested));
  REQUIRE(write_file(test_fs::join(nested, "p"), "keep") && write_file(test_fs::join(nested, "q"), "keep"));
  REQUIRE(fs::os_file_id(dst) && fs::os_file_id(sub) && fs::os_file_id(nested));
  auto event = [&] { return wait_for([&] {
    return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done;
  }); };
  files::undo(&f.m);
  for (int i = 0; i < 3; ++i) {
    REQUIRE(event() && f.m.conflicts.len);
    files::resolve_conflict(&f.m, fs::Resolution::Replace, false);
  }
  REQUIRE(event() && f.m.conflicts.len);
  Str leaf = f.m.conflicts[0].source.str();
  Str other = test_fs::join(fs::path_parent(leaf), fs::path_name(leaf) == "p" ? Str("q") : Str("p"));
  Str first_leaf = test_fs::join(fs::path_parent(other), fs::path_name(leaf));
  u64 other_id = fs::os_file_id(other), first_id = fs::os_file_id(first_leaf);
  REQUIRE(other_id && first_id);
  REQUIRE(exists(test_fs::join(dst, order.all[0].name())));
  fs::OsResult r;
  REQUIRE(fs::os_rename(nested, d.at("aside"), false, &r));
  if (change) {
    fs::Entry before = stat_of(other);
    REQUIRE(fs::os_rename(other, d.at("saved"), false, &r) && write_file(other, "x"));
    fs::os_copy_dir_times(other, before);
  }
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  REQUIRE(event() && f.m.ops.len && f.m.ops[0]->done);
  EXPECT_EQ(f.m.ops[0]->error, fs::Error::Busy);
  REQUIRE_EQ(f.m.undo.len, 1);
  REQUIRE_EQ(f.m.undo[0].leaves.len, 2);
  unsigned seen = 0;
  for (const files::UndoLeaf& pending : f.m.undo[0].leaves) {
    EXPECT_EQ(pending.folders.len, 3);
    if (pending.source.str() == other && pending.entry.id == other_id) seen |= 1;
    if (pending.source.str() == first_leaf && pending.entry.id == first_id) seen |= 2;
  }
  EXPECT_EQ(seen, 3);
  files::dismiss_op(&f.m, f.m.ops[0]->id);
  REQUIRE(fs::os_rename(d.at("aside"), nested, false, &r));
  files::undo(&f.m);
  REQUIRE(event());
  if (change) {
    bool rejected = !f.m.conflicts.len && f.m.ops.len && f.m.ops[0]->error == fs::Error::Busy;
    if (f.m.conflicts.len) files::resolve_conflict(&f.m, fs::Resolution::Cancel, false);
    EXPECT(rejected);
    String bytes;
    EXPECT(read_file(other, &bytes) && bytes.str() == "x");
    return;
  }
  for (unsigned i = 0; i < 5; ++i) {
    REQUIRE(f.m.conflicts.len);
    files::resolve_conflict(&f.m, i < 3 ? fs::Resolution::Replace : fs::Resolution::KeepBoth, false);
    REQUIRE(event());
  }
  EXPECT(!f.m.ops.len && !files::can_undo(&f.m) && !exists(src));
  EXPECT(exists(test_fs::join(nested, "p (2)")) && exists(test_fs::join(nested, "q (2)")));
}

TEST(files_undo_journal_rejects_nested_replacement) { nested_journal_retry(true); }
TEST(files_undo_journal_retries_nested_leaves) { nested_journal_retry(false); }

TEST(files_undo_journal_rejects_case_only_rename) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"D/a", "D/q", "m/D/a", "m/D/q", "m/D/Q", "staging", "D", "m/D", "m"};
  OwnedOpFolder d("journal-case", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Fixture f;
  Str dst = d.at("D"), dir = d.at("m"), src = d.at("m/D"), q = d.at("m/D/q"), upper = d.at("m/D/Q");
  REQUIRE(make_dir(dst) && make_dir(dir));
  REQUIRE(write_file(d.at("D/a"), "done") && write_file(d.at("D/q"), "pending"));
  if (!exists(d.at("D/Q"))) return test::skip("requires case-insensitive lookup");
  files::start_transfer(&f.m, {&dst, 1}, dir, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(make_dir(dst) && write_file(d.at("D/q"), "keep") && fs::os_file_id(dst));
  auto event = [&] {
    return wait_for([&] { return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done; });
  };
  files::undo(&f.m);
  REQUIRE(event() && f.m.conflicts.len);
  files::resolve_conflict(&f.m, fs::Resolution::Replace, false);
  REQUIRE(event() && f.m.conflicts.len);
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  REQUIRE(event() && !f.m.ops.len && exists(d.at("D/a")));
  u64 id = fs::os_file_id(q);
  REQUIRE(id && fs::os_file_id(upper) == id);
  fs::OsResult r;
  REQUIRE(fs::os_rename(q, d.at("staging"), false, &r) && fs::os_rename(d.at("staging"), upper, false, &r));
  DirList renamed(src);
  REQUIRE(renamed.find("Q") && !renamed.find("q") && fs::os_file_id(q) == id);
  files::undo(&f.m);
  REQUIRE(event());
  bool busy = !f.m.conflicts.len && f.m.ops.len && f.m.ops[0]->done && f.m.ops[0]->error == fs::Error::Busy;
  if (f.m.conflicts.len) files::resolve_conflict(&f.m, fs::Resolution::Cancel, false);
  EXPECT(busy);
  DirList after(src);
  String bytes;
  EXPECT(after.find("Q") && !after.find("q") && fs::os_file_id(upper) == id);
  EXPECT(read_file(upper, &bytes) && bytes.str() == "pending");
  EXPECT(read_file(d.at("D/q"), &bytes) && bytes.str() == "keep");
}

static void journal_root_case_retry(bool occupied) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"q", "occupant", "m/q", "m/Q", "staging", "m"};
  OwnedOpFolder d("root-case", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Fixture f;
  Str original = d.at("q"), dir = d.at("m"), q = d.at("m/q"), upper = d.at("m/Q");
  REQUIRE(write_file(original, "pending") && make_dir(dir));
  if (!exists(d.at("Q"))) return test::skip("requires case-insensitive lookup");
  files::start_transfer(&f.m, {&original, 1}, dir, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(write_file(original, "keep"));
  auto event = [&] {
    return wait_for([&] { return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done; });
  };
  files::undo(&f.m);
  REQUIRE(event() && f.m.conflicts.len);
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  REQUIRE(event() && !f.m.ops.len && files::can_undo(&f.m));
  u64 id = fs::os_file_id(q);
  fs::OsResult r;
  REQUIRE(id && fs::os_rename(q, d.at("staging"), false, &r) && fs::os_rename(d.at("staging"), upper, false, &r));
  DirList renamed(dir);
  REQUIRE(renamed.find("Q") && !renamed.find("q") && fs::os_file_id(q) == id);
  if (!occupied) REQUIRE(fs::os_rename(original, d.at("occupant"), false, &r));
  files::undo(&f.m);
  REQUIRE(event());
  bool busy = !f.m.conflicts.len && f.m.ops.len && f.m.ops[0]->done && f.m.ops[0]->error == fs::Error::Busy;
  if (f.m.conflicts.len) files::resolve_conflict(&f.m, fs::Resolution::Cancel, false);
  EXPECT(busy);
  DirList after(dir);
  String bytes;
  EXPECT(after.find("Q") && !after.find("q") && fs::os_file_id(upper) == id);
  EXPECT(read_file(upper, &bytes) && bytes.str() == "pending");
  EXPECT(read_file(occupied ? original : d.at("occupant"), &bytes) && bytes.str() == "keep");
  if (!occupied) EXPECT(!exists(original));
}

TEST(files_undo_journal_root_case_occupied) { journal_root_case_retry(true); }
TEST(files_undo_journal_root_case_vacant) { journal_root_case_retry(false); }

TEST(files_undo_journal_root_case_retry_cs) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  for (int occupied = 0; occupied < 2; ++occupied) {
    Str names[] = {"q", "occupant", "m/q", "m/Q", "staging", "m"};
    OwnedOpFolder d("root-case-cs", {names, IW_COUNT(names)});
    REQUIRE(d.root.len());
    Fixture f;
    Str original = d.at("q"), dir = d.at("m"), q = d.at("m/q"), upper = d.at("m/Q");
    REQUIRE(write_file(original, "pending") && make_dir(dir));
    files::start_transfer(&f.m, {&original, 1}, dir, true, fs::Resolution::Ask);
    REQUIRE(wait_for([&] { return !f.m.ops.len; }));
    REQUIRE(write_file(original, "keep"));
    auto event = [&] {
      return wait_for([&] { return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done; });
    };
    files::undo(&f.m);
    REQUIRE(event() && f.m.conflicts.len);
    files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
    REQUIRE(event() && !f.m.ops.len && files::can_undo(&f.m));
    u64 id = fs::os_file_id(q);
    fs::OsResult r;
    REQUIRE(id && fs::os_rename(q, d.at("staging"), false, &r) && fs::os_rename(d.at("staging"), upper, false, &r));
    if (!occupied) REQUIRE(fs::os_rename(original, d.at("occupant"), false, &r));
    files::undo(&f.m);
    REQUIRE(event());
    fs::Error err = f.m.ops.len ? f.m.ops[0]->error : fs::Error::None;
    bool busy = !f.m.conflicts.len && f.m.ops.len && f.m.ops[0]->done && err == fs::Error::Busy;
    if (f.m.conflicts.len) files::resolve_conflict(&f.m, fs::Resolution::Cancel, false);
    EXPECTF(busy, "occupied=%d expected Busy, got error=%d", occupied, (int)err);
    DirList after(dir);
    String bytes;
    EXPECT(after.find("Q") && !after.find("q") && fs::os_file_id(upper) == id);
    EXPECT(read_file(upper, &bytes) && bytes.str() == "pending");
    EXPECT(read_file(occupied ? original : d.at("occupant"), &bytes) && bytes.str() == "keep");
    if (!occupied) EXPECT(!exists(original));
  }
}

#if IW_OS_LINUX
struct FilesVfatGuard {
  String dir;
  explicit FilesVfatGuard(Str path) : dir(path) {
    fs::fs_store(&fs::g_lx_test_vfat_dir_len, dir.len());
    fs::fs_store(&fs::g_lx_test_vfat_dir, dir.c_str());
  }
  ~FilesVfatGuard() {
    fs::fs_store(&fs::g_lx_test_vfat_dir, (const char*)nullptr);
    fs::fs_store(&fs::g_lx_test_vfat_dir_len, (usize)0);
  }
};

TEST(files_undo_journal_unreadable_parent) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("files-0300");
  REQUIRE(d.ok);
  Str src = d.at("src"), box = d.at("box");
  REQUIRE(make_dir(src) && make_dir(box));
  Str f1 = join(src, "alpha.txt"), f2 = join(src, "note (deleted)");
  REQUIRE(write_file(f1, "a") && write_file(f2, "b"));
  REQUIRE(chmod(fs::fs_dup(scratch(), box), 0300) == 0);
  ModeGuard guard{String(box), 0700};
  DIR* probe = opendir(fs::fs_dup(scratch(), box));
  if (probe) {
    closedir(probe);
    return test::skip("requires non-root process without CAP_DAC_OVERRIDE");
  }
  REQUIRE_EQ(errno, EACCES);

  Fixture f;
  Str srcs[] = {f1, f2};
  files::start_transfer(&f.m, {srcs, 2}, box, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  EXPECTF(files::can_undo(&f.m), "move into 0300 directory must offer undo");
  if (!files::can_undo(&f.m)) return;

  files::undo(&f.m);
  REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
  EXPECT(!f.m.ops.len);
  String b1, b2;
  EXPECT(read_file(f1, &b1) && b1.str() == "a");
  EXPECT(read_file(f2, &b2) && b2.str() == "b");
}

TEST(files_undo_journal_vfat_shortname_lower) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("vfat-lower");
  REQUIRE(d.ok);
  Str src = d.at("src"), vfat = d.at("vfat");
  REQUIRE(make_dir(src) && make_dir(vfat));
  FilesVfatGuard vfat_guard(vfat);

  // Part 1: move README.TXT -> vfat (listed as readme.txt), undo restores README.TXT.
  Str orig = join(src, "README.TXT");
  REQUIRE(write_file(orig, "hello-vfat"));
  Fixture f;
  files::start_transfer(&f.m, {&orig, 1}, vfat, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  {
    DirList listed(vfat);
    REQUIRE(listed.find("readme.txt") && !listed.find("README.TXT"));
  }
  EXPECTF(files::can_undo(&f.m), "move onto VFAT shortname=lower must offer undo");
  if (!files::can_undo(&f.m)) return;

  files::undo(&f.m);
  REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
  EXPECT(!f.m.ops.len);
  {
    DirList restored(src);
    EXPECT(restored.find("README.TXT") && !restored.find("readme.txt"));
  }
  String bytes;
  EXPECT(read_file(orig, &bytes) && bytes.str() == "hello-vfat");

  // Part 2: move again, skip conflict, rename readme.txt -> readme2.txt, retry must return Busy.
  files::start_transfer(&f.m, {&orig, 1}, vfat, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(files::can_undo(&f.m));
  REQUIRE(write_file(orig, "keep"));
  auto event = [&] {
    return wait_for([&] { return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done; });
  };
  files::undo(&f.m);
  REQUIRE(event() && f.m.conflicts.len);
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  REQUIRE(event() && !f.m.ops.len && files::can_undo(&f.m));

  fs::OsResult r;
  REQUIRE(fs::os_rename(join(vfat, "readme.txt"), join(vfat, "readme2.txt"), false, &r));
  files::undo(&f.m);
  REQUIRE(event());
  fs::Error err = f.m.ops.len ? f.m.ops[0]->error : fs::Error::None;
  bool busy = !f.m.conflicts.len && f.m.ops.len && f.m.ops[0]->done && err == fs::Error::Busy;
  if (f.m.conflicts.len) files::resolve_conflict(&f.m, fs::Resolution::Cancel, false);
  EXPECTF(busy, "expected Busy after renaming readme.txt -> readme2.txt, got error=%d", (int)err);
  EXPECT(read_file(join(vfat, "readme2.txt"), &bytes) && bytes.str() == "hello-vfat");
  EXPECT(read_file(orig, &bytes) && bytes.str() == "keep");
}
#endif

TEST(files_undo_conflict_retry) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str owned[] = {"a", "b", "a (2)", "moved/a", "moved/b", "moved"};
  OwnedOpFolder d("undo-retry", {owned, IW_COUNT(owned)});
  REQUIRE(d.root.len());
  Fixture f;
  Str a = d.at("a"), b = d.at("b"), dir = d.at("moved");
  REQUIRE(make_dir(dir) && write_file(a, "a") && write_file(b, "b"));
  Str sources[] = {a, b};
  files::start_transfer(&f.m, {sources, 2}, dir, true, fs::Resolution::Ask);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(write_file(a, "conflict"));

  auto skip = [&] {
    files::undo(&f.m);
    if (!wait_for([&] { return f.m.conflicts.len || !f.m.ops.len; }) || !f.m.conflicts.len) return false;
    files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
    return wait_for([&] { return !f.m.ops.len; });
  };
  REQUIRE(skip());
  EXPECT_EQ(f.m.status.str(), "Partially undone");
  EXPECT(exists(b) && !exists(d.at("moved/b")));
  REQUIRE(files::can_undo(&f.m));
  REQUIRE(skip());
  EXPECT_EQ(f.m.status.str(), "Nothing undone");
  REQUIRE(files::can_undo(&f.m));
  files::undo(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len; }));
  files::resolve_conflict(&f.m, fs::Resolution::KeepBoth, false);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  EXPECT_EQ(f.m.status.str(), "Undone");
  EXPECT(!files::can_undo(&f.m));
  String text;
  EXPECT(read_file(a, &text) && text.str() == "conflict");
  EXPECT(read_file(d.at("a (2)"), &text) && text.str() == "a");
}

// Undo knows where each item went: a paste of items from the target folder and elsewhere (one got
// a free name) is undone item by item; a move from several folders goes back in one operation; an
// item replaced or changed since stays, and says so.
TEST(files_undo_exact_places) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-undo2");
  REQUIRE(make_dir(d.at("x")) && make_dir(d.at("y")) && make_dir(d.at("dst")));
  REQUIRE(write_file(d.at("dst/a.txt"), "a") && write_file(d.at("x/b.txt"), "b"));
  REQUIRE(write_file(d.at("x/m1.txt"), "1") && write_file(d.at("y/m2.txt"), "2"));
  files::tab_open(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());

  // dst/a.txt and x/b.txt copied into dst: "a (2).txt" and "b.txt". Undone: those go, a.txt stays.
  Str mixed[] = {d.at("dst/a.txt"), d.at("x/b.txt")};
  external_clip(&f.host, {mixed, 2}, false);
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/a (2).txt")) && exists(d.at("dst/b.txt")); }));
  EXPECT_EQ(files::undo_label(&f.m), "Undo copy");
  files::undo(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 || f.m.status_error; }));
  if (trash_unsupported(f.m)) return test::skip("no trash support on this volume");
  EXPECT(!f.m.status_error);
  EXPECT(exists(d.at("dst/a.txt")));
  EXPECT(!exists(d.at("dst/a (2).txt")) && !exists(d.at("dst/b.txt")));

  // x/m1.txt and y/m2.txt cut and pasted into dst; undone in one operation, each to its folder.
  Str two[] = {d.at("x/m1.txt"), d.at("y/m2.txt")};
  external_clip(&f.host, {two, 2}, true);
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/m1.txt")) && exists(d.at("dst/m2.txt")); }));
  u32 ids = f.m.next_id;
  files::undo(&f.m);
  EXPECT_EQ(f.m.next_id, ids + 1);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("x/m1.txt")) && exists(d.at("y/m2.txt")); }));
  EXPECT(!exists(d.at("dst/m1.txt")) && !exists(d.at("dst/m2.txt")));
  EXPECT_EQ(f.m.status.str(), "Undone");

  // A copy whose file was replaced since (another app saved over it): undo leaves it.
  Str b = d.at("x/b.txt");
  external_clip(&f.host, {&b, 1}, false);
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/b.txt")); }));
  fs::OsResult rr;
  fs::Entry was;
  REQUIRE(fs::os_stat(scratch(), d.at("dst/b.txt"), &was, &rr));
  REQUIRE(fs::os_remove(d.at("dst/b.txt"), was, &rr) && write_file(d.at("dst/b.txt"), "someone else's b"));
  files::undo(&f.m);
  EXPECT(wait_for([&] { return f.m.status_error; }));
  EXPECT_EQ(f.m.status.str(), "Not undone: b.txt changed since");
  String text;
  EXPECT(read_file(d.at("dst/b.txt"), &text) && text.str() == "someone else's b");
  for (const files::OpRecord* r : f.m.ops) files::dismiss_op(&f.m, r->id);

  // A new folder that got a file since: undo leaves it.
  files::new_folder(&f.m);
  EXPECT(wait_for([&] { return f.m.rename.active; }));
  files::rename_cancel(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/New folder")); }));
  REQUIRE(write_file(d.at("dst/New folder/note.txt"), "keep me"));
  files::undo(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len > 0 && f.m.ops[0]->done; }));
  EXPECT(exists(d.at("dst/New folder/note.txt")));
  EXPECT_EQ(f.m.status.str(), "Not undone: New folder changed since");
}

// A cut paste that moved some items: those are no longer cut, the rest stay cut (and on the
// clipboard), the status counts both. A cut made while a paste runs stays cut when it ends.
TEST(files_cut_paste_partial) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-cutp");
  REQUIRE(make_dir(d.at("src")) && make_dir(d.at("dst")));
  REQUIRE(write_file(d.at("src/a.txt"), "a") && write_file(d.at("src/b.txt"), "b"));
  REQUIRE(write_file(d.at("src/c.txt"), "c") && write_file(d.at("dst/b.txt"), "old b") && write_file(d.at("dst/k.txt"), "k"));
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  files::click_row(&f.m, f.row_of("b.txt"), files::ClickToggle);
  files::copy_selection(&f.m, true);
  REQUIRE_EQ(f.m.cut_paths.len, 2);
  files::tab_open(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len > 0; }));
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));
  EXPECT(!exists(d.at("src/a.txt")) && exists(d.at("src/b.txt")));
  EXPECT_EQ(f.m.status.str(), "Moved 1 of 2 items, 1 skipped");
  REQUIRE_EQ(f.m.cut_paths.len, 1);
  EXPECT_EQ(f.m.cut_paths[0].str(), fs::path_join(scratch(), d.at("src"), "b.txt"));
  EXPECT_EQ(f.host.cut_pasted.len, 0);
  EXPECT_EQ(f.host.clip.len, 2);
  // Undo moves back only what moved.
  REQUIRE_EQ(f.m.undo.len, 1);
  EXPECT_EQ(f.m.undo[0].from.len, 1);

  // Another cut pasted; before it ends (the UI thread hears of it only once events run), k.txt is
  // cut here: k stays cut, the status says so.
  Str c = d.at("src/c.txt");
  external_clip(&f.host, {&c, 1}, true);
  files::paste(&f.m);
  REQUIRE_EQ(f.m.ops.len, 1);
  files::click_row(&f.m, f.row_of("k.txt"), 0);
  files::copy_selection(&f.m, true);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dst/c.txt")); }));
  REQUIRE_EQ(f.m.cut_paths.len, 1);
  EXPECT_EQ(f.m.cut_paths[0].str(), fs::path_join(scratch(), d.at("dst"), "k.txt"));
  EXPECT(f.view()->row_marks(f.row_of("k.txt")) & files::MarkCut);
  EXPECT_EQ(f.m.status.str(), "Cut 1 item");
}

// Cutting a file and pasting it onto its hard link in another folder skips it: both names stay.
TEST(files_cut_paste_hardlink_skipped) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-cuthl");
  REQUIRE(make_dir(d.at("src")) && make_dir(d.at("dst")));
  REQUIRE(write_file(d.at("src/a.txt"), "same") && make_hardlink(d.at("dst/a.txt"), d.at("src/a.txt")));
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  files::copy_selection(&f.m, true);
  REQUIRE_EQ(f.m.cut_paths.len, 1);
  files::tab_open(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));
  EXPECT_EQ(f.m.conflicts.len, 0);
  EXPECT(exists(d.at("src/a.txt")) && exists(d.at("dst/a.txt")));
  EXPECT_EQ(f.m.status.str(), "Moved 0 of 1 items, 1 skipped");
  REQUIRE_EQ(f.m.cut_paths.len, 1);
  EXPECT_EQ(f.m.cut_paths[0].str(), fs::path_join(scratch(), d.at("src"), "a.txt"));
  EXPECT_EQ(f.host.cut_pasted.len, 0);
  EXPECT_EQ(f.m.undo.len, 0);
}

#if !IW_OS_WINDOWS
static void cut_move_unreadable_directory(bool mixed) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str owned[] = {"src/parcel", "dst/parcel", "src/keep", "dst/keep", "src/note", "dst/note", "src", "dst"};
  OwnedOpFolder d("cut-unreadable", {owned, IW_COUNT(owned)});
  REQUIRE(d.root.len());
  Fixture f;
  Str src = d.at("src/parcel"), dst = d.at("dst/parcel");
  REQUIRE(make_dir(d.at("src")) && make_dir(d.at("dst")) && make_dir(src));
  REQUIRE(chmod(fs::fs_dup(scratch(), src), 0300) == 0);
  if (DirList(src).res.error == fs::Error::None)
    return test::skip("requires enforced directory read permissions");
  if (mixed) {
    REQUIRE(write_file(d.at("src/note"), "note") && write_file(d.at("src/keep"), "source"));
    REQUIRE(write_file(d.at("dst/keep"), "target"));
  }
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  REQUIRE(f.row_of("parcel") != kNoRow);
  files::select_all(&f.m);
  files::copy_selection(&f.m, true);
  REQUIRE_EQ(f.m.cut_paths.len, mixed ? 3u : 1u);
  files::tab_open(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  if (mixed) {
    REQUIRE(wait_for([&] { return f.m.conflicts.len; }));
    files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  }
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(!exists(src) && exists(dst));
  REQUIRE_EQ(DirList(dst).res.error, fs::Error::AccessDenied);
  if (mixed) {
    EXPECT_EQ(f.m.status.str(), "Moved 2 of 3 items, 1 skipped");
    EXPECT(!exists(d.at("src/note")) && exists(d.at("dst/note")));
    EXPECT(exists(d.at("src/keep")) && exists(d.at("dst/keep")));
    REQUIRE_EQ(f.m.cut_paths.len, 1);
    EXPECT_EQ(f.m.cut_paths[0].str(), d.at("src/keep"));
    EXPECT_EQ(f.host.cut_pasted.len, 0);
    REQUIRE_EQ(f.m.undo.len, 1);
    REQUIRE_EQ(f.m.undo[0].to.len, 1);
    EXPECT_EQ(f.m.undo[0].to[0].str(), d.at("dst/note"));
  } else {
    EXPECT(!files::can_undo(&f.m));
    EXPECT_EQ(f.m.status.str(), "Moved 1 item");
    EXPECT_EQ(f.m.cut_paths.len, 0);
    EXPECT_EQ(f.host.cut_pasted.len, 1);
  }
}

TEST(files_cut_move_unreadable_directory) { cut_move_unreadable_directory(false); }
TEST(files_cut_move_unreadable_directory_mixed) { cut_move_unreadable_directory(true); }
#endif

// The clipboard still names A after A moved and B was skipped. A now names a replacement:
// only B can be submitted to the next move, unless a newer cut explicitly includes A.
TEST(files_cut_retry_excludes_replaced_source) {
  ArenaScope scope(scratch());
  FakeHost host;
  Model m;
  files::model_init(&m, host_of(&host));
  Str sources[] = {"A", "B"};
  REQUIRE(m.host.clipboard_write({sources, 2}, true));
  for (Str path : sources) m.cut_paths.push(String(path));
  m.cut_seq = host.clip_seq;
  files::OpRecord op;
  op.clip_seq = m.cut_seq;
  op.cut_gen = ++m.cut_gen;
  files::retire_cut_paths(&m, &op, {sources, 1});

  Slice<const Str> paths;
  bool cut = false;
  REQUIRE(files::read_paste(&m, host.clip_seq, &paths, &cut));
  EXPECT(cut);
  REQUIRE_EQ(paths.len, 1);
  EXPECT_EQ(paths[0], sources[1]);
  // A new owner's cut of even the exact same paths is not the previous retry.
  external_clip(&host, {sources, 2}, true);
  REQUIRE(files::read_paste(&m, host.clip_seq, &paths, &cut));
  EXPECT(cut);
  REQUIRE_EQ(paths.len, 2);
  EXPECT_EQ(paths[0], sources[0]);
}

// Volumes coming and going: the sidebar's roots follow, a volume that stays keeps its open subtree.
TEST(files_volumes_change) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-vols");
  REQUIRE(make_dir(d.at("v1")));
  REQUIRE(make_dir(d.at("v1/inner")));
  REQUIRE(make_dir(d.at("v2")));
  fs::Volume vols[2] = {{.path = d.at("v1")}, {.path = d.at("v2")}};
  files::set_volumes(&f.m, {vols, 2});
  REQUIRE_EQ(f.m.tree.len, 2);
  files::tree_toggle(&f.m, 0, f.m.tree[0].serial);
  EXPECT(wait_for([&] { return f.m.tree[0].loaded; }));
  REQUIRE_EQ(f.m.tree.len, 3);
  EXPECT_EQ(f.m.tree[2].name.str(), "inner");
  // v2 goes, a new one comes before v1: v1 keeps its child.
  REQUIRE(make_dir(d.at("v0")));
  fs::Volume now[2] = {{.path = d.at("v0")}, {.path = d.at("v1")}};
  files::set_volumes(&f.m, {now, 2});
  REQUIRE_EQ(f.m.tree.len, 3);
  EXPECT_EQ(f.m.tree[0].path.str(), d.at("v0"));
  EXPECT_EQ(f.m.tree[1].path.str(), d.at("v1"));
  EXPECT(f.m.tree[1].expanded && f.m.tree[1].loaded);
  REQUIRE_EQ(f.m.tree[1].children.len, 1);
  EXPECT_EQ(f.m.tree[f.m.tree[1].children[0]].name.str(), "inner");
  EXPECT_EQ(f.m.tree[f.m.tree[1].children[0]].parent, 1);
  EXPECT_EQ(f.m.volumes.len, 2);
}

// Every expand lists the folder again: a subfolder made meanwhile shows, one deleted goes, the
// children that stay keep their nodes (and what is open below them), one listed empty gets its
// chevron back, and the hidden-files setting lists the folders again.
TEST(files_tree_shows_new_subfolder) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-tree-new");
  const char* names[] = {"d/", "d/a/", "d/a/inner/", "d/e/", "d/old/"};
  make_files(d, names, IW_COUNT(names));
  fs::Volume vols[1] = {{.path = d.at("d")}};
  files::set_volumes(&f.m, {vols, 1});
  Array<files::TreeNode>& tree = f.m.tree;
  auto listed = [&](u32 node) { return wait_for([&] { return !tree[node].loading; }); };
  auto children = [&](u32 node) {
    String o;
    for (u32 c : tree[node].children) {
      if (o.len()) o.append(' ');
      o.append(tree[c].name.str());
    }
    return o;
  };
  files::tree_toggle(&f.m, 0, f.m.tree[0].serial);
  REQUIRE(listed(0));
  REQUIRE_EQ(children(0).str(), "a e old");
  u32 a = tree[0].children[0], e = tree[0].children[1];
  files::tree_toggle(&f.m, a, f.m.tree[a].serial);
  REQUIRE(listed(a));
  files::tree_toggle(&f.m, e, f.m.tree[e].serial);
  REQUIRE(listed(e));
  EXPECT(tree[e].loaded && !tree[e].children.len);  // a leaf: no chevron
  REQUIRE_EQ(tree.len, 5);

  REQUIRE(make_dir(d.at("d/b")));
  REQUIRE(make_dir(d.at("d/e/sub")));
  remove_tree(d.at("d/old"));
  files::tree_toggle(&f.m, 0, f.m.tree[0].serial);
  files::tree_toggle(&f.m, 0, f.m.tree[0].serial);
  REQUIRE(listed(0));
  EXPECT_EQ(children(0).str(), "a b e");
  // a kept its node, open with inner below it; old's node went to b.
  EXPECT_EQ(tree[0].children[0], a);
  EXPECT(tree[a].expanded);
  EXPECT_EQ(children(a).str(), "inner");
  EXPECT_EQ(tree.len, 5);
  // e has its chevron back, and its expand lists sub.
  EXPECT_EQ(tree[0].children[2], e);
  EXPECT(!tree[e].loaded && !tree[e].expanded);
  files::tree_toggle(&f.m, e, f.m.tree[e].serial);
  REQUIRE(listed(e));
  EXPECT_EQ(children(e).str(), "sub");

  // Hidden folders come and go with the setting.
  REQUIRE(make_dir(d.at("d/.hid")));
#if IW_OS_WINDOWS
  set_attrs(d.at("d/.hid"), FILE_ATTRIBUTE_HIDDEN);
#endif
  files::set_show_hidden(&f.m, true);
  REQUIRE(listed(0));
  EXPECT_EQ(children(0).str(), ".hid a b e");
  files::set_show_hidden(&f.m, false);
  REQUIRE(listed(0));
  EXPECT_EQ(children(0).str(), "a b e");
}

// ---------------------------------------------------------------------------------------------
// Benchmarks (-v): the 100k-entry folder of tools/mkfiles.ps1 (IW_FS_BENCH_DIR, else its default
// place), listed through the model: time to the first rows and to all, sorting, filter keystrokes.

static String bench_dir() {
  String d;
  if (const char* env = getenv("IW_FS_BENCH_DIR"); env && *env) {
    d.append(cstr(env));
  } else {
    ArenaScope scope(scratch());
    Str tmp = platform::known_folder(scratch(), platform::Folder::Temp);
    d.append(fs::path_join(scratch(), fs::path_join(scratch(), tmp, "iw-fs-bench"), "files-100000"));
  }
  return d;
}

TEST(files_bench_model_100k) {
  if (!test::verbose()) return;
  String dir = bench_dir();
  if (!exists(dir.str())) {
    printf("  files_bench_model_100k: no %s (tools\\mkfiles.ps1 makes it)\n", dir.c_str());
    return;
  }
  Fixture f;
  u64 t0 = time_ns();
  files::tab_open(&f.m, dir.str());
  REQUIRE(wait_for([&] { return f.view() && f.view()->count() > 0; }));
  f64 first = ms_since(t0);
  REQUIRE(f.wait_listed());
  f64 all = ms_since(t0);
  FolderView* v = f.view();
  printf("  100k: %u rows, first rows %.1f ms, all %.1f ms (%u batches)\n", v->count(), first, all, v->batches);
  auto timed = [](const char* what, auto&& fn) {
    u64 t = time_ns();
    fn();
    printf("  %-28s %8.2f ms\n", what, ms_since(t));
  };
  timed("sort by size", [&] { files::set_sort(&f.m, fs::SortBy::Size, true); });
  timed("sort by type", [&] { files::set_sort(&f.m, fs::SortBy::Type, false); });
  timed("sort by name", [&] { files::set_sort(&f.m, fs::SortBy::Name, false); });
  timed("select all", [&] { files::select_all(&f.m); });
  timed("select none", [&] { files::select_none(&f.m); });
  const char* text = "repor";
  for (u32 i = 1; i <= 5; i++) {
    char label[64];
    snprintf(label, sizeof label, "filter \"%.*s\" (%s)", (int)i, text, "grows");
    timed(label, [&] { files::set_filter(&f.m, Str(text, i)); });
  }
  printf("  %u rows match\n", f.view()->count());
  for (u32 i = 5; i-- > 0;) {
    char label[64];
    snprintf(label, sizeof label, "filter \"%.*s\" (%s)", (int)i, text, "shrinks");
    timed(label, [&] { files::set_filter(&f.m, Str(text, i)); });
  }
  timed("filter \"zzqx\" (no match)", [&] { files::set_filter(&f.m, "zzqx"); });
  files::set_fuzzy(&f.m, false);
  timed("filter \"zzq\" (no fuzzy)", [&] { files::set_filter(&f.m, "zzq"); });
  files::set_fuzzy(&f.m, true);
  timed("filter cleared", [&] { files::set_filter(&f.m, ""); });
  timed("cursor End", [&] { files::cursor_key(&f.m, files::CursorMove::End, false, false); });
  u64 allocs = heap_alloc_count();
  for (u32 i = 0; i < 100; i++) files::cursor_key(&f.m, files::CursorMove::Up, false, false);
  printf("  100 cursor moves: %llu heap allocations\n", (unsigned long long)(heap_alloc_count() - allocs));
}

// ---------------------------------------------------------------------------------------------
// UI

static Model* g_ui_model = nullptr;
static ui::Runtime* g_ui_rt = nullptr;
static Node* FilesPage() { return files::FilesApp(files::FilesAppProps{g_ui_model, g_ui_rt, nullptr}); }

TEST(files_toolbar_toggles_fill_the_group) {
  Model m;
  ui::testing::Screen s({.viewport = {1100, 700}});
  s.mount(files::FilesApp, files::FilesAppProps{&m, &s.rt});
  using ui::testing::Role;
  Element* grid = s.get_by_role(Role::Button, "Grid view");
  Element* list = s.get_by_role(Role::Button, "List view");
  Element* preview = s.get_by_role(Role::Button, "Preview pane");
  Element* toolbar = s.get_by_role(Role::Toolbar);
  REQUIRE(grid && list && preview && toolbar);
  auto flush = [&](Element* first, Element* last) {
    Rect group = s.box(first->parent), a = s.box(first), b = s.box(last);
    EXPECT_EQ(a.x0, group.x0 + 1);
    EXPECT_EQ(b.x1, group.x1 - 1);
    EXPECT_EQ(a.y0, group.y0 + 1);
    EXPECT_EQ(a.y1, group.y1 - 1);
  };
  flush(grid, list);
  flush(preview, preview);
  EXPECT_EQ(s.box(grid).x1, s.box(list).x0);
  EXPECT_EQ(list->style->layout.border[SideLeft], 1);
  EXPECT_EQ(grid->style->layout.border[SideLeft], 0);
  EXPECT_EQ(s.box(toolbar).h(), 28);
}

// The tree shows every root and at most 2,000 folders below them. Where that cuts a folder's
// subfolders, a row says how many are left out and opens the folder, where the list shows them all.
// Rows are memoized: a navigation between two folders of the tree renders those two rows again.
TEST(files_tree_cap_keeps_roots) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-tree-cap");
  const char* names[] = {"r0/", "r1/", "r1/a/", "r1/b/"};
  make_files(d, names, IW_COUNT(names));
  char name[32];
  for (u32 i = 0; i < 2500; i++) {
    snprintf(name, sizeof name, "r0/f%04u", i);
    REQUIRE(make_dir(d.at(cstr(name))));
  }
  fs::Volume vols[2] = {{.path = d.at("r0")}, {.path = d.at("r1")}};
  files::set_volumes(&f.m, {vols, 2});
  Array<files::TreeNode>& tree = f.m.tree;
  REQUIRE_EQ(tree.len, 2);
  files::tree_toggle(&f.m, 0, f.m.tree[0].serial);
  files::tree_toggle(&f.m, 1, f.m.tree[1].serial);
  REQUIRE(wait_for([&] { return !tree[0].loading && !tree[1].loading; }));
  REQUIRE_EQ(tree[0].children.len, 2500);
  REQUIRE_EQ(tree[1].children.len, 2);
  files::tab_open(&f.m, d.at("r0"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  s.click(s.get_by_role(Role::Button, "Folders"));
  auto item = [&](Str text) -> Element* {
    for (Element* e : s.query_all_by_role(Role::TreeItem))
      if (ui::testing::text_content(e).str() == text) return e;
    return nullptr;
  };

  // From r0 to r1: their two rows render again.
  u64 renders = files::g_tree_row_renders;
  files::navigate(&f.m, d.at("r1"));
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT_EQ(files::g_tree_row_renders - renders, 2);

  // r0, 2,000 of its folders and a row for the other 500, then r1 and a row for its two folders
  // (no budget is left for them).
  Array<String> rows;
  for (Element* e : s.query_all_by_role(Role::TreeItem)) rows.push(ui::testing::text_content(e));
  auto row = [&](u32 i) { return i < rows.len ? rows[i].str() : Str(); };
  EXPECT_EQ(rows.len, 2004);
  EXPECT_EQ(row(0), d.at("r0"));
  EXPECT_EQ(row(2000), "f1999");
  EXPECT_EQ(row(2001), "500 more folders");
  EXPECT_EQ(row(2002), d.at("r1"));
  EXPECT_EQ(row(2003), "2 more folders");
  Element* shown = item(d.at("r1"));
  EXPECT(shown && find_attr(shown, "data-active"));

  // The row for the 500 opens r0, where the list shows all of its folders.
  Element* more = item("500 more folders");
  REQUIRE(more);
  ui::scroll_into_view(more);
  s.act();
  s.click(more);
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT_EQ(f.view()->path.str(), d.at("r0"));
  EXPECT_EQ(f.view()->count(), 2500);
  s.ui.unmount();
}

// A row drawn before a listing changed the tree names a node that may be free, or another folder's,
// until the next render. A click on it meanwhile toggles nothing: b's row drawn, b deleted and c
// made, c takes b's node, and a click on b's chevron leaves c closed; a's row drawn, a deleted, its
// node free, and a double click on a's row neither opens nor lists the free node.
TEST(files_tree_stale_row_toggles_nothing) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-tree-stale");
  const char* names[] = {"v0/", "v0/a/", "v0/b/"};
  make_files(d, names, IW_COUNT(names));
  fs::Volume vols[1] = {{.path = d.at("v0")}};
  files::set_volumes(&f.m, {vols, 1});
  Array<files::TreeNode>& tree = f.m.tree;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  s.click(s.get_by_role(Role::Button, "Folders"));
  auto item = [&](Str text) -> Element* {
    for (Element* e : s.query_all_by_role(Role::TreeItem))
      if (ui::testing::text_content(e).str() == text) return e;
    return nullptr;
  };
  // A row's first child is its chevron.
  Element* root = item(d.at("v0"));
  REQUIRE(root && root->first);
  s.click(root->first);
  REQUIRE(wait_for([&] { return tree[0].loaded && !tree[0].loading; }));
  REQUIRE_EQ(tree[0].children.len, 2);
  u32 a = tree[0].children[0], b = tree[0].children[1];
  // v0 listed again, with no render after it.
  auto relist = [&] {
    files::tree_reload(&f.m);
    return wait_for([&] { return !tree[0].loading; });
  };
  auto center = [&](Element* el) {
    ui::scroll_into_view(el);
    s.act();
    Rect r = s.box(el);
    return V2{(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
  };
  // A click at `at` reaches el, as last rendered.
  auto reaches = [&](V2 at, Element* el) {
    for (Element* t = hit_test(&s.doc, at).el; t; t = t->parent)
      if (t == el) return true;
    return false;
  };
  // A press and its release before the next render: the handlers of the rows drawn run.
  auto press = [&](V2 at, u8 clicks) {
    using platform::EventKind;
    using platform::MouseButton;
    s.rt.input({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = clicks, .pos = at, .time = s.clock});
    s.rt.input({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = at, .time = s.clock});
  };

  // c takes b's node: b's chevron, clicked before a render, leaves c closed and unlisted.
  s.act();
  Element* b_row = item("b");
  REQUIRE(b_row && b_row->first);
  V2 at = center(b_row->first);
  remove_tree(d.at("v0/b"));
  REQUIRE(make_dir(d.at("v0/c")));
  REQUIRE(relist());
  REQUIRE_EQ(tree[b].name.str(), "c");
  REQUIRE(reaches(at, b_row->first));
  press(at, 1);
  EXPECT(!tree[b].expanded);
  EXPECT(!tree[b].loading && !tree[b].listing);

  // a's node is free: a double click on a's row, before a render, neither opens nor lists it (its
  // first click navigates to a, which fails).
  s.act();
  Element* a_row = item("a");
  REQUIRE(a_row && a_row->first);
  at = center(a_row);
  remove_tree(d.at("v0/a"));
  REQUIRE(relist());
  REQUIRE_EQ(f.m.tree_free.len, 1);
  REQUIRE_EQ(f.m.tree_free[0], a);
  REQUIRE(reaches(at, a_row) && !reaches(at, a_row->first));
  press(at, 1);
  press(at, 2);
  EXPECT(!tree[a].expanded);
  EXPECT(!tree[a].loading && !tree[a].listing);
  EXPECT_EQ(f.m.tree_free.len, 1);
  REQUIRE(f.wait_listed());

  // Rendered again, c's own row toggles c.
  s.act();
  Element* c_row = item("c");
  REQUIRE(c_row && c_row->first);
  bool open = tree[b].expanded;
  s.click(c_row->first);
  EXPECT_EQ(tree[b].expanded, !open);
  REQUIRE(wait_for([&] { return !tree[b].loading; }));
  s.ui.unmount();
}

// The file list's scroll container (the table's rows).
static Element* find_slot(Element* el, Str slot) {
  if (const Attr* a = find_attr(el, "data-slot"); a && a->value == slot) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* r = find_slot(c, slot)) return r;
  return nullptr;
}
static Element* file_list(ui::testing::Screen& s) {
  Element* grid = s.get_by_role(ui::testing::Role::Grid, "Files");
  return grid ? find_slot(grid, "virtual-list") : nullptr;
}

namespace bc = files::bench_checks;

TEST(files_workload_no_frame) {
  EXPECT(cstr(bc::scroll_step(17, {.frame = 18, .rendered = false}, 0, 100, -1)) == "no-frame");
  EXPECT(cstr(bc::scroll_step(17, {.frame = 17, .rendered = true}, 0, 100, -1)) == "no-frame");
}

TEST(files_workload_missing_samples) {
  bc::CpuWindows cpu;
  EXPECT(cstr(cpu.complete(0, 590, 1)) == "missing-samples");
  EXPECT(cstr(cpu.complete(589, 590, 1)) == "missing-samples");
}

TEST(files_workload_cpu_saturation) {
  auto trace = [](u32 early, u32 late) {
    bc::CpuWindows cpu;
    bc::Clock c{};
    cpu.begin(c);
    for (u32 i = 0; i < 100; i++) {
      c.wall += 10'000'000;
      c.cpu += (i < 50 ? early : late) * 100'000;
      cpu.sample(c);
    }
    return cpu.complete(100, 100, 1);
  };
  EXPECT(!trace(100, 92));
  EXPECT(!trace(95, 95));
  EXPECT(cstr(trace(96, 96)) == "cpu-saturated");
  bc::CpuWindows short_run;
  short_run.begin({0, 0});
  short_run.sample({100'000'000, 98'000'000});
  EXPECT(cstr(short_run.complete(50, 50, 1)) == "cpu-windows-unavailable");
  bc::CpuWindows cpu;
  cpu.begin({100, 50});
  cpu.sample({200, UINT64_MAX});
  EXPECT(cstr(cpu.complete(1, 1, 1)) == "clock-unavailable");
}

TEST(files_workload_cpu_partial_tail) {
  auto trace = [](u64 wall_ns, u64 cpu_ns, u64 tick_ns = 15'625'000) {
    bc::CpuWindows cpu;
    cpu.begin({0, 0});
    cpu.sample({500'000'000, 500'000'000});
    cpu.sample({1'000'000'000, 1'000'000'000});
    cpu.sample({1'000'000'000 + wall_ns, 1'000'000'000 + cpu_ns});
    return cpu.complete(3, 3, tick_ns);
  };
  EXPECT(!trace(400'000'000, 368'000'000));  // 92% after two 100% windows
  EXPECT(cstr(trace(400'000'000, 400'000'000)) == "cpu-saturated");
  EXPECT(cstr(trace(16'500'000, 15'625'000)) == "cpu-saturated");  // one busy tick plus an unreported fraction
  EXPECT(!trace(31'250'000, 15'625'000));  // two whole ticks fit, but only one was busy
  EXPECT(cstr(trace(15'624'999, 0)) == "cpu-saturated");
  EXPECT(!trace(15'625'000, 0));
  EXPECT(!trace(1'000'000, 0, 1));
  EXPECT(cstr(trace(400'000'000, 368'000'000, 0)) == "clock-unavailable");
}

TEST(files_workload_cpu_whole_ticks) {
  constexpr u64 tick = 15'625'000;
  bc::CpuWindows sustained;
  sustained.begin({0, 0});
  sustained.sample({500'000'000, 484'375'000});
  sustained.sample({1'000'000'000, 968'750'000});
  sustained.sample({1'030'000'000, 984'375'000});
  EXPECT(cstr(sustained.complete(3, 3, tick)) == "cpu-saturated");

  auto short_run = [](u64 charged) {
    bc::CpuWindows cpu;
    cpu.begin({0, 0});
    for (u64 i = 1; i <= 50; i++) cpu.sample({2'000'000 * i, charged * i / 50 * tick});
    return cpu.complete(50, 50, tick);
  };
  EXPECT(cstr(short_run(6)) == "cpu-windows-unavailable");
  EXPECT(!short_run(0));
}

TEST(files_workload_listing_must_finish_on_requested_view) {
  Model m;
  Tab* t = heap_new<Tab>();
  m.tabs.push(t);
  t->view = heap_new<FolderView>();
  FolderView& v = *t->view;
  v.id = 42;
  auto deadline = [](auto ready, int) { return ready(); };
  u32 frames = 0;
  auto first = [&] { frames++; };
  EXPECT(cstr(bc::await_listing(&m, 42, deadline, first)) == "no-first-rows");
  EXPECT_EQ(frames, 0u);
  v.view.push(0);
  EXPECT(cstr(bc::await_listing(&m, 42, deadline, first)) == "listing-incomplete");
  EXPECT_EQ(frames, 1u);
  v.phase = files::Phase::Failed;
  EXPECT(cstr(bc::await_listing(&m, 42, deadline, first)) == "listing-incomplete");
  v.phase = files::Phase::Done;
  EXPECT(cstr(bc::await_listing(&m, 43, deadline, first)) == "no-first-rows");
  EXPECT(!bc::await_listing(&m, 42, deadline, first));
}

TEST(files_workload_tab_keeps_original_folder) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("file-workload-tabs");
  REQUIRE(make_dir(d.at("child")));
  Tab* child = files::tab_open(&f.m, d.at("child"));
  REQUIRE(f.wait_listed());
  u32 child_view = child->view->id;
  Tab* parent = files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::TabBenchPair pair{{child->id, parent->id}, {child_view, parent->view->id}};
  EXPECT(!bc::tab_step(&f.m, pair, 1));
  EXPECT(cstr(bc::tab_step(&f.m, pair, 0)) == "unchanged-tab");
  files::tab_activate(&f.m, 0);
  files::navigate(&f.m, d.str());
  REQUIRE(f.wait_listed());
  EXPECT(cstr(bc::tab_step(&f.m, pair, 0)) == "listing-incomplete");
}

TEST(files_workload_filter_checks_applied_text_and_rows) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("file-workload-filter");
  const char* names[] = {"map", "paper", "moon"};
  make_files(d, names, 3);
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::set_filter(&f.m, "a");
  FrameStats drawn{.frame = 2, .rendered = true};
  EXPECT(!bc::filter_step(f.m, f.view(), "a", bc::matching_rows(f.m, *f.view(), "a"), 1, drawn));
  EXPECT(cstr(bc::filter_step(f.m, f.view(), "ab", 0, 1, drawn)) == "filter-not-applied");
  files::set_filter(&f.m, "ap");  // same two visible rows, despite a new applied filter
  u32 expected = bc::matching_rows(f.m, *f.view(), "ap");
  EXPECT_EQ(expected, 2u);
  EXPECT(!bc::filter_step(f.m, f.view(), "ap", expected, 1, drawn));
  f.view()->view.pop();
  EXPECT(cstr(bc::filter_step(f.m, f.view(), "ap", expected, 1, drawn)) == "wrong-filter-count");
}

// One wall-clock watchdog for a whole bench case (#386). The bench's waits for a listing move its
// test clock by 1 ns at most, so a listing that never arrives reaches no bench timeout, and a
// watchdog per wait, retried, adds up to days. It bounds the case's time outside its frames: a
// ReportHost frame moves the deadline by its own time (kWatchdogNs is no time budget for
// rendering) and the bench clock by 10 ms, so the bench's own timeouts bound a case that only
// renders. Its first expiry fails the case (unless the test expects it) and ends the bench loop:
// running() and wait() return false from then on.
struct CaseWatchdog {
  u64 deadline = time_ns() + test::kWatchdogNs;
  bool expected = false;  // the test lets it expire on purpose
  bool expired = false;
  bool running() {
    if (expired) return false;
    if (time_ns() <= deadline) return true;
    expired = true;
    if (!expected)
      test::fail(__FILE__, __LINE__, "the case's %llu s watchdog expired (a listing that never arrives?)",
                 (unsigned long long)(test::kWatchdogNs / 1'000'000'000ull));
    return false;
  }
  // done() is checked before the deadline, as wait_for does.
  template<typename F> bool wait(F&& done) {
    if (expired) return false;
    u64 now = time_ns();
    if (wait_for(done, deadline > now ? deadline - now : 0)) return true;
    running();
    return false;
  }
  void exclude(u64 since) { deadline += time_ns() - since; }  // a frame's time, from its start
};

struct ReportHost {
  ui::testing::Screen& s;
  CaseWatchdog dog{};
  bool backend_changed = false;
  u64 waited = 0;  // pauses: each moves the clock 1 ns, as a real wait moves the window's (#386)
  gpu::Surface target{.backend = s.canvas};
  gpu::Surface* current_surface() { return &target; }
  void send(platform::Event e) { e.time = s.clock; s.rt.input(e); }
  f64 frame() {
    u64 t = time_ns();
    s.rt.frame(s.canvas);
    dog.exclude(t);
    return 1;
  }
  void settle() { s.act(); }
  bool alive() { test_fs::pump(); return dog.running(); }
  void pause() { test_fs::yield(); waited++; }
  template<typename F> bool wait(F done, f64) { return dog.wait(done); }
  u64 wall_ns() { return s.rt.stats.frame * 10'000'000 + waited; }
  bc::Clock clock() { return {wall_ns(), 0}; }
  u64 cpu_tick_ns() { return 1; }
  bool idle() { return true; }
  platform::MemoryUsage memory() { return {}; }
};

struct FilesTestCwd {
#if IW_OS_WINDOWS
  wchar_t old[32768] = {};
  bool save() { DWORD n = GetCurrentDirectoryW(IW_COUNT(old), old); return n && n < IW_COUNT(old); }
  bool enter(Str path) { return SetCurrentDirectoryW(fs::win_path(scratch(), path)); }
  ~FilesTestCwd() { if (*old) SetCurrentDirectoryW(old); }
#else
  char old[PATH_MAX] = {};
  bool save() { return getcwd(old, sizeof old) != nullptr; }
  bool enter(Str path) { return chdir(fs::fs_dup(scratch(), path)) == 0; }
  ~FilesTestCwd() { if (*old) chdir(old); }
#endif
};

static bool read_bench_report(Str path, json::Value* doc) {
  Array<u8> bytes;
  return file_read(path, &bytes) &&
         json::parse(Str((const char*)bytes.data, bytes.len), scratch(), doc, nullptr, {.copy_strings = true});
}

// An object's keys in order, space-separated: the shape of a report section.
static String json_keys(const json::Value& v) {
  String keys;
  for (const json::Member& m : v.object()) {
    if (keys.len()) keys.append(' ');
    keys.append(m.key);
  }
  return keys;
}

static bool populate_workload_rows(const TempDir& rows) {
  if (!rows.ok) return false;
  for (u32 i = 0; i < 80; i++) {
    char name[32];
    snprintf(name, sizeof name, "%s_%u.txt", i % 2 ? "project" : "invoice", i);
    if (!write_file(rows.at(cstr(name)), "x")) return false;
  }
  return true;
}

TEST(files_workload_filter_escape_before_scripted_clear) {
  ArenaScope scope(scratch());
  TempDir root("file-workload-escape"), rows("rows", root.str());
  REQUIRE(populate_workload_rows(rows));
  Fixture f;
  files::tab_open(&f.m, rows.str());
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {640, 360}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  struct EscapeInPump : ReportHost {
    Model& m;
    u32 p_steps = 0;
    bool cleared = false;
    bool alive() {
      if (!ReportHost::alive()) return false;
      // The fourth "p" is followed by "" in the first sampled round, after warmup.
      if (m.filter.str() == "p" && ++p_steps == 4) {
        focus(&s.doc, s.get_by_test_id("filter"), true);
        send({.kind = platform::EventKind::KeyDown, .key = platform::Key::Escape});
        cleared = !m.filter.len() && !files::active_view(&m)->filter_applied.len();
      }
      return true;
    }
  } host{{s}, f.m};
  files::Startup startup{};
  String path(root.at("out.json"));
  EXPECT_EQ(files::run_bench_report(host, s.rt, &f.m, path.c_str(), {}, startup), 1);
  EXPECT(host.cleared);
  json::Value doc;
  REQUIRE(read_bench_report(path.str(), &doc));
  const json::Value& rejected = doc.find("rejected");
  EXPECT_EQ(rejected.find("workload").string(), "filter");
  EXPECT_EQ(rejected.find("reason").string(), "interrupted");
  EXPECT(!doc.has("filter"));
  // The keystrokes sampled before the interruption: the first sampled round's five (#386).
  EXPECT_EQ(json_keys(rejected).str(), "workload reason count median_ms p90_ms max_ms");
  EXPECT_EQ(rejected.find("count").number_or(0), 5);
  f64 median = rejected.find("median_ms").number_or(-1), p90 = rejected.find("p90_ms").number_or(-1);
  EXPECT(median > 0 && median <= p90 && p90 <= rejected.find("max_ms").number_or(-1));
}

TEST(files_workload_backend_notification_in_pump) {
  ArenaScope scope(scratch());
  TempDir root("file-workload-notify"), rows("rows", root.str());
  REQUIRE(populate_workload_rows(rows));
  Fixture f;
  files::tab_open(&f.m, rows.str());
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {640, 360}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  struct ReplaceInPump : ReportHost {
    u32 wheels = 0;
    bool replaced = false;
    void send(platform::Event e) {
      if (e.kind == platform::EventKind::Wheel) wheels++;
      ReportHost::send(e);
    }
    bool alive() {
      if (!ReportHost::alive()) return false;
      if (!replaced && wheels == 12) {
        replaced = true;
        target.options.changed();  // the window's paint replaced the device, outside the host frame
      }
      return !backend_changed;
    }
  } host{{s}};
  u32 redraws = 0;
  host.target.options.changed = [&redraws] { redraws++; };
  files::Startup startup{};
  String path(root.at("out.json"));
  EXPECT_EQ(files::run_bench_report(host, s.rt, &f.m, path.c_str(), {}, startup), 1);
  EXPECT(host.replaced && host.backend_changed);
  EXPECT_EQ(host.wheels, 12u);
  EXPECT_EQ(redraws, 1u);
  json::Value doc;
  REQUIRE(read_bench_report(path.str(), &doc));
  EXPECT_EQ(doc.find("rejected").find("workload").string(), "frame");
  EXPECT_EQ(doc.find("rejected").find("reason").string(), "backend-changed");
  // Two notches were sampled, but across two backends: none reported.
  EXPECT_EQ(json_keys(doc.find("rejected")).str(), "workload reason");
  host.backend_changed = false;
  host.target.options.changed();
  EXPECT_EQ(redraws, 2u);
  EXPECT(!host.backend_changed);
}

TEST(files_workload_report_backend_changed) {
  TempDir root("file-workload-loss");
  ArenaScope scope(scratch());
  Fixture f;
  REQUIRE(write_file(root.at("one.txt"), "x"));
  files::tab_open(&f.m, root.str());
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {640, 360}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  struct LossOnWheel : ReportHost {
    struct Backend { u32 drains = 0; void finish() { drains++; } } gpu{}, cpu{};
    struct Surface { Backend* backend; } surface{&gpu};
    u32 drains_before_loss = 0;
    bool lose = false;
    void send(platform::Event e) {
      ReportHost::send(e);
      if (e.kind == platform::EventKind::Wheel) lose = true;
    }
    f64 frame() {
      Backend* submitted = surface.backend;
      f64 ms = ReportHost::frame();
      if (!bc::finish_frame(&surface, submitted, [&](Surface* surface) {
            if (lose) {
              drains_before_loss = gpu.drains;
              surface->backend = &cpu;
            }
          })) backend_changed = true;
      return ms;
    }
  } host{{s}};
  files::Startup startup{};
  String path(root.at("out.json"));
  EXPECT_EQ(files::run_bench_report(host, s.rt, &f.m, path.c_str(), {}, startup), 1);
  EXPECT(host.backend_changed);
  EXPECT(host.drains_before_loss > 0);
  EXPECT_EQ(host.gpu.drains, host.drains_before_loss);
  EXPECT_EQ(host.cpu.drains, 0u);
  json::Value doc;
  REQUIRE(read_bench_report(path.str(), &doc));
  EXPECT_EQ(doc.find("rejected").find("workload").string(), "frame");
  EXPECT_EQ(doc.find("rejected").find("reason").string(), "backend-changed");
}

TEST(files_workload_report_path_round_trip) {
  ArenaScope scope(scratch());
  Str path = "/data/a\tb";
  String encoded;
  FolderView folder;
  files::write_folder_report(encoded, path, folder, 0, 0);
  json::Value doc;
  REQUIRE(json::parse(encoded.str(), scratch(), &doc));
  EXPECT_EQ(doc.find("path").string(), path);
}

TEST(files_workload_report_exit_and_json) {
  ArenaScope scope(scratch());
  TempDir root("file-workload"), one("short", root.str()), many("scroll", root.str());
  REQUIRE(one.ok && many.ok);
  FilesTestCwd cwd;
  REQUIRE(cwd.save() && cwd.enter(root.str()));
  REQUIRE(write_file(one.at("one.txt"), "x"));
  // Names only from mkfiles -Count 80 -Seed 4119: "p", "pr", "pro" match 34, 0, 0 rows.
  const char* names[] = {
      "😀 smile 70.7z", "😀 smile.35.v5.cpp", "00007 - letter.psd", "00008 - Q3 numbers.jpg",
      "00011 - 日本語.heic", "00017 - Q3 numbers.pptx", "00019 - résumé.xlsx", "00023 - copy of.docx",
      "00026 - track.xlsx", "00030 - draft.png", "00031 - DSC.psd", "00033 - DSC.pdf",
      "00038 - ελληνικά.txt", "00041 - 😀 smile.mp3", "00042 - photo.JPG", "00046 - backup.zip",
      "00048 - Screenshot.tar.gz", "00049 - invoice.7z", "00051 - DSC.cpp", "00053 - 日本語.csv",
      "00059 - ελληνικά.xlsx", "00074 - naïve café.csv", "00076 - copy of.html", "00079 - DSC.7z",
      "backup 32.pptx", "backup.52.v6.exe", "budget_000000.tar.gz", "budget34.docx",
      "copy of_000071.mov", "copy of75.pdf", "data 44.jpg", "data_000063.csv",
      "data.43.v9.cpp", "data27.dll", "data36.7z", "draft 68.dll",
      "DSC_000078.exe", "DSC64.h", "final.14.v5.dll", "final.37.v5.csv",
      "IMG_000001.dll", "IMG.77.v4.csv", "IMG16.mov", "invoice 61.mov",
      "invoice_000028.md", "invoice24.cpp", "meeting_000067.dll", "naïve café47.tar.gz",
      "naïve café9.tar.gz", "notes 73.txt", "notes_000013.heic", "notes_000054.psd",
      "photo 15.h", "photo 45.mov", "photo 50.html", "photo 6.log",
      "Q3 numbers 4.pdf", "Q3 numbers 72.jpg", "readme_000021.jpg", "readme_000022.exe",
      "readme_000057.md", "readme_000065.md", "readme.56.v9", "résumé 3.h",
      "résumé62.heic", "scan_000010.xlsx", "scan_000040.heic", "Screenshot 58.mov",
      "slides_000060.mp3", "slides25.html", "test 66.zip", "track_000055.psd",
      "track.39.v1.md", "track18.psd", "ελληνικά 69.tar.gz", "Привет 12.txt",
      "Привет.5.v2.md", "日本語 2.cpp", "日本語.20.v2.zip", "日本語29.html"};
  make_files(many, names, IW_COUNT(names));
  Fixture f;
  files::tab_open(&f.m, one.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {640, 360}, .pixels = true});
  f32 notch = -1;
  EXPECT(cstr(bc::scroll_frame(&f.m, f.view()->id, s.rt, notch, [](Element*, f32) {})) == "missing-list");
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  String path(root.at("out.json"));
  ReportHost host{s};
  files::Startup startup{};
  for (u32 accepted = 0; accepted < 2; accepted++) {
    Str requested = accepted ? fs::path_name(many.str()) : one.str();
    int status = files::run_bench_report(host, s.rt, &f.m, path.c_str(), requested, startup);
    json::Value doc;
    REQUIRE(read_bench_report(path.str(), &doc));
    if (accepted) {
      EXPECT_EQ(status, 0);
      EXPECTF(!doc.has("rejected"), "rejected: %.*s", (int)doc.find("rejected").find("reason").string().len(),
              doc.find("rejected").find("reason").string().ptr);
      EXPECT_EQ(doc.find("folder").find("path").string(), requested);
      EXPECT_EQ(doc.find("folder").find("rows").number_or(0), 80);
      EXPECT_EQ(doc.find("scroll").find("frames").number_or(0), 590);
      EXPECT_EQ(doc.find("filter").find("keystrokes").number_or(0), 50);
      // At least 40 switches and 1.2 s on the host's clock, 10 ms a frame: 120, each 10 ms.
      EXPECT_EQ(doc.find("tab_switch").find("switches").number_or(0), 120);
      EXPECT_EQ(doc.find("tab_switch").find("max_ms").number_or(0), 10);
    } else {
      EXPECT_EQ(status, 1);
      EXPECT_EQ(doc.find("rejected").find("workload").string(), "scroll");
      EXPECT_EQ(doc.find("rejected").find("reason").string(), "unchanged-scroll");
      EXPECT_EQ(json_keys(doc.find("rejected")).str(), "workload reason");  // no notch sampled
    }
  }
  bool redirect = true;
  u32 sub = files::subscribe(&f.m, files::ChangedNav, [&] {
    if (!redirect) return;
    redirect = false;
    files::navigate(&f.m, one.str());
  });
  EXPECT_EQ(files::run_bench_report(host, s.rt, &f.m, path.c_str(), many.str(), startup), 1);
  files::unsubscribe(&f.m, sub);
  json::Value wrong;
  REQUIRE(read_bench_report(path.str(), &wrong));
  EXPECT_EQ(wrong.find("rejected").find("workload").string(), "folder");
  EXPECT_EQ(wrong.find("rejected").find("reason").string(), "missing-view");
  s.ui.unmount();
}

// The workloads' CPU check on a test clock (bench_checks::CpuWindows, #386): each frame takes a set
// time, returned as the window's frame returns its own, and charges a share of it to the process.
// A scroll notch's frame takes 1 to 10 ms in turn, a tab switch 8 ms to the bench's tab (the
// second) and 6 ms back (or tab_ms both ways), any other frame 7 ms. One accounting tick is
// 15.625 ms, as on Windows.
struct TraceLoad {
  u32 tab_cpu = 50;     // percent of each tab frame charged (the other frames: 50)
  u32 stop_wheels = 0;  // the window closes once this many notches ran (0: never)
  u32 hitch_ms = 0;     // the first pump after the warm-up tab switch takes this long (0: none)
  u32 query_us = 0;     // each CPU time query (clock()) takes this long after reading the wall time
  u32 tab_ms = 0;       // each tab frame takes this long (0: 8 ms to the bench's tab, 6 ms back)
  u32 pause_ms = 0;     // after the warm-up tab switch, the first CPU time query (the tab CPU
                        // windows' start) waits this long first, uncharged (0: none)
};
struct TraceHost : ReportHost {
  Model& m;
  TraceLoad load;
  u64 wall = 0, cpu = 0;
  u32 wheels = 0;
  bool wheeled = false, warmed = false, hitched = false, paused = false;
  void send(platform::Event e) {
    if (e.kind == platform::EventKind::Wheel) {
      wheeled = true;
      wheels++;
    }
    ReportHost::send(e);
  }
  bool alive() {
    if (warmed && !hitched) {
      wall += load.hitch_ms * 1'000'000ull;
      hitched = true;
    }
    return ReportHost::alive() && (!load.stop_wheels || wheels < load.stop_wheels);
  }
  f64 frame() {
    ReportHost::frame();
    u64 ms = 7, percent = 50;
    if (wheeled) ms = 1 + (wheels - 1) % 10;
    else if (m.tabs.len > 1) {
      ms = load.tab_ms ? load.tab_ms : m.active ? 8 : 6;
      percent = load.tab_cpu;
      if (!m.active) warmed = true;  // the warm-up switch, back to the first tab
    }
    wheeled = false;
    wall += ms * 1'000'000;
    cpu += ms * 10'000 * percent;
    return (f64)ms;
  }
  u64 wall_ns() { return wall + waited; }
  bc::Clock clock() {
    if (warmed && !paused) {
      wall += load.pause_ms * 1'000'000ull;
      paused = true;
    }
    bc::Clock c{wall_ns(), cpu};
    wall += load.query_us * 1'000ull;
    cpu += load.query_us * 1'000ull;
    return c;
  }
  u64 cpu_tick_ns() { return 15'625'000; }
};

// The whole bench on 80 rows under a TraceHost; status is what files --bench exits with, active the
// tab active after it.
static void run_traced_bench(TraceLoad load, i32* status, json::Value* doc, u32* active = nullptr) {
  TempDir root("file-workload-trace"), rows("rows", root.str());
  REQUIRE(populate_workload_rows(rows));
  Fixture f;
  files::tab_open(&f.m, rows.str());
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {640, 360}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  TraceHost host{{s}, f.m, load};
  files::Startup startup{};
  String path(root.at("out.json"));
  *status = files::run_bench_report(host, s.rt, &f.m, path.c_str(), {}, startup);
  if (active) *active = f.m.active;
  REQUIRE(read_bench_report(path.str(), doc));
}

// A tab switch trace long enough for two 500 ms CPU windows gets the windowed rule, as scroll and
// filter do (#386). 40 switches took 280 ms here, under one window, and the short-trace rule
// rejected 90% CPU: 252 ms of CPU plus a 15.625 ms tick is over 95% of 280 ms. At 94% only the
// windows accept the trace: the short-trace rule rejects all of it too (1131.8 ms of CPU plus a tick
// is over 95% of 1204 ms), while 90% passed even with one CPU sample, taken at the end.
TEST(files_workload_tab_switch_fills_cpu_windows) {
  ArenaScope scope(scratch());
  i32 status = -1;
  json::Value doc;
  run_traced_bench({.tab_cpu = 94}, &status, &doc);
  Str workload = doc.find("rejected").find("workload").string(), reason = doc.find("rejected").find("reason").string();
  EXPECTF(!doc.has("rejected"), "rejected: %.*s %.*s", (int)workload.len(), workload.ptr, (int)reason.len(), reason.ptr);
  EXPECT_EQ(status, 0);
  // 8 ms to the bench's tab and 6 ms back until 40 switches and 1.2 s: 172 (1204 ms), two windows
  // of 72 switches (504 ms) and a tail.
  const json::Value& tabs = doc.find("tab_switch");
  EXPECT_EQ(tabs.find("switches").number_or(0), 172);
  EXPECT_EQ(tabs.find("median_ms").number_or(0), 7);
  EXPECT_EQ(tabs.find("p90_ms").number_or(0), 8);
  EXPECT_EQ(tabs.find("max_ms").number_or(0), 8);
  EXPECT_EQ(tabs.find("status").string(), "done");
}

// The 1.2 s of tab switches count from the start of the CPU windows (#386). A pause between the
// warm-up switch and that start counted toward the 1.2 s but not toward the windows: with 300 ms
// there and 10 ms switches at 94% CPU, 90 switches met the 1.2 s, the windows saw 900 ms (one
// window: 846 ms of CPU plus a 15.625 ms tick is over 95% of 900 ms), and the round was rejected as
// cpu-windows-unavailable although every switch was fast.
TEST(files_workload_tab_switch_counts_from_cpu_windows) {
  ArenaScope scope(scratch());
  i32 status = -1;
  json::Value doc;
  run_traced_bench({.tab_cpu = 94, .tab_ms = 10, .pause_ms = 300}, &status, &doc);
  const json::Value& rejected = doc.find("rejected");
  Str workload = rejected.find("workload").string(), reason = rejected.find("reason").string();
  EXPECTF(!doc.has("rejected"), "rejected: %.*s %.*s, count %g", (int)workload.len(), workload.ptr, (int)reason.len(),
          reason.ptr, rejected.find("count").number_or(-1));
  EXPECT_EQ(status, 0);
  // 1.2 s after the windows' start, at 10 ms a switch: 120, two windows of 50 and a 200 ms tail.
  const json::Value& tabs = doc.find("tab_switch");
  EXPECT_EQ(tabs.find("switches").number_or(0), 120);
  EXPECT_EQ(tabs.find("median_ms").number_or(0), 10);
  EXPECT_EQ(tabs.find("status").string(), "done");
}

// The switches stop only after an out-and-back pair (#386): an even count, back on the first tab
// (the large folder's). One 2 ms pump after the warm-up made 171 enough (85 pairs and one switch
// out: 1198 ms of samples, 1200 ms with the pump), and the run ended on the bench's tab with one more
// 8 ms switch than 6 ms ones, so the median was 8.
TEST(files_workload_tab_switch_ends_on_first_tab) {
  ArenaScope scope(scratch());
  i32 status = -1;
  json::Value doc;
  u32 active = ~0u;
  run_traced_bench({.hitch_ms = 2}, &status, &doc, &active);
  EXPECT_EQ(status, 0);
  const json::Value& tabs = doc.find("tab_switch");
  EXPECT_EQ(tabs.find("switches").number_or(0), 172);
  EXPECT_EQ(tabs.find("median_ms").number_or(0), 7);
  EXPECT_EQ(active, 0u);
}

// The tab switches' samples hold no CPU time query (#386): they read the wall clock only, and the
// CPU windows' sample follows the switch's. With 10 us a query, two fell inside each sample (the
// start time's and the CPU windows' sample after the frame): median 7.020, max 8.020. The median
// averages the slowest 6 ms switch and the fastest 8 ms one, so 7 and a max of 8 leave no sample
// with a query.
TEST(files_workload_tab_switch_samples_hold_no_cpu_query) {
  ArenaScope scope(scratch());
  i32 status = -1;
  json::Value doc;
  run_traced_bench({.query_us = 10}, &status, &doc);
  EXPECT_EQ(status, 0);
  const json::Value& tabs = doc.find("tab_switch");
  EXPECT_EQ(tabs.find("switches").number_or(0), 172);
  f64 median = tabs.find("median_ms").number_or(0), max = tabs.find("max_ms").number_or(0);
  EXPECTF(median == 7 && max == 8, "median %.3f, max %.3f", median, max);
}

// A failed check stops the tab switches before their sample (#386): the rejection reports the
// switches verified before it and the first error. Here the warm-up switch's frame navigates the
// first tab elsewhere, so no switch is verified; the switches went on to 120 (1.2 s at 10 ms a
// frame) and the rejection reported all of them.
TEST(files_workload_tab_switch_stops_at_first_error) {
  ArenaScope scope(scratch());
  TempDir root("file-workload-leave"), rows("rows", root.str()), other("other", root.str());
  REQUIRE(populate_workload_rows(rows) && other.ok);
  Fixture f;
  files::tab_open(&f.m, rows.str());
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {640, 360}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  struct LeaveOnWarmUp : ReportHost {
    Model& m;
    Str elsewhere;
    bool left = false;
    f64 frame() {
      f64 ms = ReportHost::frame();
      if (!left && m.tabs.len > 1 && !m.active) {  // the warm-up switch, back to the first tab
        left = true;
        files::navigate(&m, elsewhere);
      }
      return ms;
    }
  } host{{s}, f.m, other.str()};
  files::Startup startup{};
  String path(root.at("out.json"));
  EXPECT_EQ(files::run_bench_report(host, s.rt, &f.m, path.c_str(), {}, startup), 1);
  EXPECT(host.left);
  json::Value doc;
  REQUIRE(read_bench_report(path.str(), &doc));
  const json::Value& rejected = doc.find("rejected");
  EXPECT_EQ(rejected.find("workload").string(), "tab_switch");
  EXPECT_EQ(rejected.find("reason").string(), "listing-incomplete");
  EXPECTF(json_keys(rejected).str() == "workload reason", "%s, count %g", json_keys(rejected).c_str(),
          rejected.find("count").number_or(-1));
}

// A listing that never arrives ends the case by its watchdog (#386). The bench's wait for its
// second tab moves the test clock 1 ns a pause, so its 10 s timeout took 10^10 pauses: hours, at
// the 0.7 million a second of a debug build. Here the host stops pumping once the bench opened that
// tab, and the watchdog, shortened to 1 s from then, ends the bench loop: the tab switches are
// rejected as interrupted.
TEST(files_workload_lost_listing_ends_by_watchdog) {
  ArenaScope scope(scratch());
  TempDir root("file-workload-lost"), rows("rows", root.str());
  REQUIRE(populate_workload_rows(rows));
  Fixture f;
  files::tab_open(&f.m, rows.str());
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {640, 360}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  struct LoseSecondListing : ReportHost {
    Model& m;
    bool lost = false;
    bool alive() {
      if (m.tabs.len < 2) return ReportHost::alive();
      if (!lost) {  // the bench's tab is open: no listing arrives from here on
        lost = true;
        dog.deadline = time_ns() + 1'000'000'000ull;
      }
      return dog.running();
    }
  } host{{s}, f.m};
  host.dog.expected = true;
  files::Startup startup{};
  String path(root.at("out.json"));
  EXPECT_EQ(files::run_bench_report(host, s.rt, &f.m, path.c_str(), {}, startup), 1);
  EXPECT(host.lost && host.dog.expired);
  json::Value doc;
  REQUIRE(read_bench_report(path.str(), &doc));
  const json::Value& rejected = doc.find("rejected");
  EXPECT_EQ(rejected.find("workload").string(), "tab_switch");
  EXPECT_EQ(rejected.find("reason").string(), "interrupted");
  EXPECT_EQ(json_keys(rejected).str(), "workload reason");  // no switch sampled
}

// The same trace charged in full is still rejected, every window hot (#230), and the rejection
// keeps the switches' samples (#386).
TEST(files_workload_tab_switch_hot_windows_rejected) {
  ArenaScope scope(scratch());
  i32 status = -1;
  json::Value doc;
  run_traced_bench({.tab_cpu = 100}, &status, &doc);
  EXPECT_EQ(status, 1);
  EXPECT(doc.has("filter") && !doc.has("tab_switch"));
  const json::Value& rejected = doc.find("rejected");
  EXPECT_EQ(json_keys(rejected).str(), "workload reason count median_ms p90_ms max_ms");
  EXPECT_EQ(rejected.find("workload").string(), "tab_switch");
  EXPECT_EQ(rejected.find("reason").string(), "cpu-saturated");
  EXPECT_EQ(rejected.find("count").number_or(0), 172);
  EXPECT_EQ(rejected.find("median_ms").number_or(0), 7);
  EXPECT_EQ(rejected.find("p90_ms").number_or(0), 8);
  EXPECT_EQ(rejected.find("max_ms").number_or(0), 8);
}

// A rejected scroll reports the notches it sampled (#386): the window closes after 20, the first
// 10 unsampled and the next 10 at 1 to 10 ms.
TEST(files_workload_rejected_scroll_keeps_samples) {
  ArenaScope scope(scratch());
  i32 status = -1;
  json::Value doc;
  run_traced_bench({.stop_wheels = 20}, &status, &doc);
  EXPECT_EQ(status, 1);
  EXPECT(!doc.has("scroll"));
  const json::Value& rejected = doc.find("rejected");
  EXPECT_EQ(json_keys(rejected).str(), "workload reason count median_ms p90_ms max_ms");
  EXPECT_EQ(rejected.find("workload").string(), "scroll");
  EXPECT_EQ(rejected.find("reason").string(), "interrupted");
  EXPECT_EQ(rejected.find("count").number_or(0), 10);
  EXPECT_EQ(rejected.find("median_ms").number_or(0), 5.5);
  EXPECT_EQ(rejected.find("p90_ms").number_or(0), 9);
  EXPECT_EQ(rejected.find("max_ms").number_or(0), 10);
}

static u32 count_rows(Element* el) {
  u32 n = 0;
  if (const Attr* a = find_attr(el, "data-slot"); a && a->value == "table-row") n++;
  for (Element* c = el->first; c; c = c->next) n += count_rows(c);
  return n;
}

// The rendered row showing name, or null.
static Element* row_element(Element* el, Str name) {
  if (const Attr* a = find_attr(el, "role"); a && a->value == "row") {
    String t = ui::testing::text_content(el);
    if (find(t.str(), name) >= 0) return el;
  }
  for (Element* c = el->first; c; c = c->next)
    if (Element* r = row_element(c, name)) return r;
  return nullptr;
}

static bool shot_save(ui::testing::Screen& s, Str dir, const char* name, RectI crop = {});

TEST(files_preview_folder_location_after_places_load) {
#if IW_OS_WINDOWS
  constexpr Str home = "C:\\Users\\Sample", inside = "C:\\Users\\Sample\\Documents\\Reports";
  constexpr Str relative = "Home\\Documents\\Reports", outside = "D:\\Media";
#else
  constexpr Str home = "/home/sample", inside = "/home/sample/Documents/Reports";
  constexpr Str relative = "Home/Documents/Reports", outside = "/media/library";
#endif
  constexpr Str folders[] = {inside, outside};
  for (Str folder : folders) {
    files::shots::Fixture f("grid");
    FolderView* view = files::active_view(&f.m);
    files::set_string(view->path, folder);
    ui::testing::Screen s({.viewport = {1100, 700}});
    f.mount(s);
    REQUIRE_EQ(view->selection.count, 0u);

    // The listing can appear before the places worker sends its one notification.
    files::Place& p = f.m.places.emplace();
    p.name.append("Home");
    p.path.append(home);
    f.m.places_ready = true;
    files::notify(&f.m, files::ChangedPlaces);
    s.act();
    Element* label = s.within(s.get_by_test_id("preview-pane")).get_by_text("Location");
    REQUIRE(label && label->next);
    EXPECT_EQ(ui::testing::text_content(label->next).str(), folder == inside ? relative : outside);
  }
}

TEST(files_ui_bookmarks_sidebar_controls_and_missing_target) {
  PrivateOpLoop loop;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-bookmarks");
  const char* names[] = {"docs/", "docs/readme.txt", "projects/", "projects/app.txt", "temp_dir/", "notes.txt"};
  make_files(d, names, IW_COUNT(names));
  auto& home = f.m.places.emplace();
  home.kind = fs::PlaceKind::Home;
  home.name.append("Root");
  home.path.append(d.str());
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::set_preview(&f.m, true);
  files::click_row(&f.m, f.row_of("notes.txt"), 0);
  g_ui_model = &f.m;
  ui::testing::Screen s({.viewport = {1280, 820}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;

  // Tags are completely gone from sidebar, preview pane, and filter tooltip.
  EXPECT(s.query_by_role(Role::Group, "Tags") == nullptr);
  EXPECT(s.query_by_text("Tags") == nullptr);
  Element* filter_el = s.get_by_role(Role::Textbox, "Filter");
  const Attr* filter_title = find_attr(filter_el, "title");
  EXPECT(!filter_title || find(filter_title->value, "tag:") < 0);
  // Bookmarks section starts hidden while empty.
  EXPECT(s.query_by_role(Role::Group, "Bookmarks") == nullptr);

  // Path bar bookmark toggle pins the current folder and activates the sidebar bookmark row.
  Element* toggle = s.get_by_test_id("bookmark-toggle");
  REQUIRE(toggle);
  EXPECT(find_attr(toggle, "aria-pressed")->value == "false");
  s.click(toggle);
  toggle = s.get_by_test_id("bookmark-toggle");
  EXPECT(find_attr(toggle, "aria-pressed")->value == "true");
  EXPECT(find_attr(toggle, "aria-label")->value == "Remove Bookmark");
  Element* bm_group = s.get_by_role(Role::Group, "Bookmarks");
  REQUIRE(bm_group);
  Element* root_bm = s.within(bm_group).get_by_role(Role::Button, fs::path_name(d.str()));
  REQUIRE(root_bm);
  EXPECT(find_attr(root_bm, "data-active") != nullptr);

  // Folder row context menu adds "docs" to Bookmarks; opening it again offers "Remove Bookmark".
  files::click_row(&f.m, f.row_of("docs"), 0);
  s.act();
  files::menu_open(&f.m, {320, 220}, true);
  s.act();
  s.click(s.get_by_role(Role::MenuItem, "Add to Bookmarks"));
  EXPECT(files::is_bookmarked(&f.m, d.at("docs")));
  files::menu_open(&f.m, {320, 220}, true);
  s.act();
  EXPECT(s.query_by_role(Role::MenuItem, "Remove Bookmark") != nullptr);
  files::menu_close(&f.m);
  s.act();

  // Folder background / Folder actions menu offers "Remove Bookmark" for the bookmarked current folder.
  files::menu_open(&f.m, {320, 220}, false);
  s.act();
  EXPECT(s.query_by_role(Role::MenuItem, "Remove Bookmark") != nullptr);
  files::menu_close(&f.m);
  s.act();

  // Bookmark a third folder via model/menu, then verify sidebar click navigation, active highlight,
  // and middle-click open in new background tab.
  REQUIRE(files::bookmark_add(&f.m, d.at("projects")));
  s.act();
  bm_group = s.get_by_role(Role::Group, "Bookmarks");
  Element* docs_bm = s.within(bm_group).get_by_role(Role::Button, "docs");
  REQUIRE(docs_bm);
  s.click(docs_bm);
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT(files::same_path(f.view()->path.str(), d.at("docs")));
  bm_group = s.get_by_role(Role::Group, "Bookmarks");
  EXPECT(find_attr(s.within(bm_group).get_by_role(Role::Button, "docs"), "data-active") != nullptr);
  EXPECT(find_attr(s.within(bm_group).get_by_role(Role::Button, "projects"), "data-active") == nullptr);

  // Middle-clicking a bookmark opens it in a new background tab.
  Element* proj_bm = s.within(bm_group).get_by_role(Role::Button, "projects");
  REQUIRE(proj_bm);
  s.press(proj_bm, platform::MouseButton::Middle);
  REQUIRE(wait_for([&] { return f.m.tabs.len == 2 && f.m.tabs[1]->view && f.m.tabs[1]->view->phase == files::Phase::Done; }));
  EXPECT_EQ(f.m.active, 0u);
  EXPECT(files::same_path(f.m.tabs[1]->view->path.str(), d.at("projects")));
  files::tab_close(&f.m, 1);
  s.act();

  // Sidebar bookmark context menu: Move down / Move up / Remove.
  bm_group = s.get_by_role(Role::Group, "Bookmarks");
  Element* first_bm = s.within(bm_group).get_by_role(Role::Button, fs::path_name(d.str()));
  s.press(first_bm, platform::MouseButton::Right);
  Element* move_up = s.get_by_role(Role::MenuItem, "Move up");
  Element* move_down = s.get_by_role(Role::MenuItem, "Move down");
  EXPECT(find_attr(move_up, "aria-disabled") != nullptr);
  EXPECT(find_attr(move_down, "aria-disabled") == nullptr);
  s.click(move_down);
  EXPECT(files::same_path(f.m.bookmarks[0].str(), d.at("docs")));
  EXPECT(files::same_path(f.m.bookmarks[1].str(), d.str()));

  // Right-click last bookmark ("projects"): Move down disabled, Move up moves it up.
  bm_group = s.get_by_role(Role::Group, "Bookmarks");
  proj_bm = s.within(bm_group).get_by_role(Role::Button, "projects");
  s.press(proj_bm, platform::MouseButton::Right);
  EXPECT(find_attr(s.get_by_role(Role::MenuItem, "Move down"), "aria-disabled") != nullptr);
  s.click(s.get_by_role(Role::MenuItem, "Move up"));
  EXPECT(files::same_path(f.m.bookmarks[1].str(), d.at("projects")));

  // Right-click "projects" and Remove.
  bm_group = s.get_by_role(Role::Group, "Bookmarks");
  proj_bm = s.within(bm_group).get_by_role(Role::Button, "projects");
  s.press(proj_bm, platform::MouseButton::Right);
  s.click(s.get_by_role(Role::MenuItem, "Remove"));
  EXPECT(!files::is_bookmarked(&f.m, d.at("projects")));

  // Missing/deleted bookmark target: shows a status error without crashing and preserves current folder.
  REQUIRE(files::bookmark_add(&f.m, d.at("temp_dir")));
  s.act();
  // Remove temp_dir from disk while currently inside docs/.
  remove_tree(d.at("temp_dir"));
  bm_group = s.get_by_role(Role::Group, "Bookmarks");
  Element* missing_bm = s.within(bm_group).get_by_role(Role::Button, "temp_dir");
  REQUIRE(missing_bm);
  s.click(missing_bm);
  REQUIRE(wait_for([&] { return f.m.status_error && find(f.m.status.str(), "Cannot open") >= 0; }));
  s.act();
  EXPECT(files::same_path(f.view()->path.str(), d.at("docs")));
  EXPECT(s.query_by_test_id("status-dismiss") != nullptr);

  // Command palette: Bookmark selected folder + Bookmarks group jump.
  files::navigate(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("projects"), 0);
  s.act();
#if IW_OS_MACOS
  constexpr u8 mod = platform::ModSuper;
#else
  constexpr u8 mod = platform::ModCtrl;
#endif
  s.key(platform::Key::K, mod);
  s.act();
  Element* pal = s.get_by_test_id("command-palette");
  REQUIRE(pal);
  Element* pal_in = s.within(pal).get_by_role(Role::Combobox);
  s.type(pal_in, "Bookmark selected");
  s.key(platform::Key::Enter);
  s.act();
  EXPECT(files::is_bookmarked(&f.m, d.at("projects")));

  // Reopen palette and jump to the newly bookmarked "projects" folder.
  s.key(platform::Key::K, mod);
  s.act();
  pal = s.get_by_test_id("command-palette");
  pal_in = s.within(pal).get_by_role(Role::Combobox);
  s.type(pal_in, "projects");
  s.key(platform::Key::Enter);
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT(files::same_path(f.view()->path.str(), d.at("projects")));

  s.ui.unmount();
}

// A two-texel glyph samples full ink and no ink on the same flat part of the actual label.
// The normal paint walk still emits the backgrounds, clips and opacity groups.
struct ContrastScreen : ui::testing::Screen {
  gpu::Texture probe;
  Element* target = nullptr;
  i32 x = -1, y = -1;
  u8 ink_alpha = 0;

  ContrastScreen() : Screen({.viewport = {1100, 700}, .pixels = true}) {
    on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    probe = canvas->texture_create(2, 1, gpu::TexFormat::R8);
    const u8 coverage[] = {255, 0};
    canvas->texture_update(probe, {0, 0, 2, 1}, coverage, 2);
    rt.paint_ctx.draw_text = [this](const ContentPaint& cp) {
      if (cp.el != target) return rt.draw_text(cp);
      x = (i32)floorf((cp.content.x0 + cp.content.x1) * .5f) - 1;
      y = (i32)floorf((cp.content.y0 + cp.content.y1) * .5f);
      Color ink = cp.el->style->text.color;  // faded by the group opacity, as the runtime does
      if (cp.opacity < 1) ink.a = (u8)((f32)ink.a * cp.opacity + 0.5f);
      ink_alpha = ink.a;
      cp.dl->glyph({(f32)x, (f32)y, (f32)x + 2, (f32)y + 1}, {0, 0, 2, 1}, ink, probe);
    };
  }
  ~ContrastScreen() { canvas->texture_destroy(probe); }

  struct Reading { Color ink, surface; };
  Reading read(Element* label, Str text) {
    target = label;
    if (target && target->tag != Tag::Text) {
      target = label->first;
      while (target && !(target->tag == Tag::Text && target->text == text)) target = target->next;
    }
    if (!target || target->text != text) {
      fail("no paintable label for %.*s", (int)text.len(), text.ptr);
      return {};
    }
    x = y = -1;
    rt.repaint();
    act();
    target = nullptr;
    if (x < 0 || y < 0 || x + 1 >= doc.viewport.x || y >= doc.viewport.y) {
      fail("no on-screen probe for %.*s", (int)text.len(), text.ptr);
      return {};
    }
    return {pixel(x, y), pixel(x + 1, y)};
  }

  void check(const char* name, Element* label, Str text, f64 floor = 4.5) {
    Reading r = read(label, text);
    f64 ratio = ui::style_test::contrast_ratio(r.ink, r.surface);
    if (test::verbose()) printf("  %s: #%02x%02x%02x on #%02x%02x%02x, %.6f:1\n", name,
                                r.ink.r, r.ink.g, r.ink.b, r.surface.r, r.surface.g, r.surface.b, ratio);
    EXPECTF(r.ink.a == 255 && r.surface.a == 255 && ratio >= floor, "%s: %.6f:1", name, ratio);
  }
};

TEST(files_theme_contrast_compositing) {
  ContrastScreen s;
  files::window_theme(s.rt.theme);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(+[]() {
    // Pin the historical boundary, not the current muted token: a future palette fix must not
    // invalidate this computation control. The product audit below uses no overridden swatches.
    return div("bg-[#fafafa]", txt("text-[#71717a] opacity-[0.99]", "Boundary"));
  });
  auto r = s.read(s.get_by_text("Boundary"), "Boundary");
  EXPECT_EQ(s.ink_alpha, 252);
  EXPECT_EQ(r.surface, rgb(0xfafafa));
  EXPECT_EQ(r.ink, rgb(0x73737c));
  EXPECT(ui::style_test::contrast_ratio(r.ink, r.surface) < 4.5);
  Color unquantized = mix_srgb(r.surface, rgb(0x71717a), .99f);
  EXPECT_EQ(unquantized, rgb(0x72727b));
  EXPECT(ui::style_test::contrast_ratio(unquantized, r.surface) >= 4.5);
}

TEST(files_rename_selection_contrast) {
  files::shots::Fixture f("grid");
  ui::testing::Screen s({.viewport = {1100, 700}});
  f.mount(s);
  files::click_row(&f.m, 1, 0);
  s.key(platform::Key::F2);
  auto over = [](Color top, Color surface) { return mix_srgb(surface, with_alpha(top, 1), top.a / 255.f); };
  for (u32 dark = 0; dark < 2; dark++) {
    s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    s.act();
    Element* field = s.get_by_test_id("rename-input");
    REQUIRE(field && s.doc.focus == field);
    const Style& st = *field->style;
    Color box = st.background;
    REQUIRE_EQ(box.a, 255);
    Color highlight = over(st.text.selection_bg.a ? st.text.selection_bg : platform_selection_background(true), box);
    Color ink = over(st.text.selection_fg.a ? st.text.selection_fg : platform_selection_foreground(st.text.color, true), highlight);
    f64 fill_ratio = ui::style_test::contrast_ratio(highlight, box);
    f64 text_ratio = ui::style_test::contrast_ratio(ink, highlight);
    const char* mode = dark ? "dark" : "light";
    if (test::verbose())
      printf("  %s: box #%02x%02x%02x, highlight #%02x%02x%02x, text #%02x%02x%02x: %.3f:1, %.3f:1\n",
             mode, box.r, box.g, box.b, highlight.r, highlight.g, highlight.b, ink.r, ink.g, ink.b, fill_ratio, text_ratio);
    EXPECTF(fill_ratio >= 3, "%s highlight against box: %.3f:1", mode, fill_ratio);
    EXPECTF(text_ratio >= (dark ? 3.2 : 4.5), "%s text against highlight: %.3f:1", mode, text_ratio);
  }
}

TEST(files_theme_state_contrast) {
  // One in-memory entry and a private clipboard; no listing, watcher or file operation.
  fs::Entry entry{.name_ptr = "sample", .name_len = 6, .size = 42};
  FakeHost host;
  Model m;
  files::model_init(&m, host_of(&host));
  Tab* tab = heap_new<Tab>();
  m.tabs.push(tab);
  FolderView* v = tab->view = heap_new<FolderView>();
  v->m = &m;
  v->tab = tab;
  v->path.append("fixture");
  v->phase = files::Phase::Done;
  v->items.push(&entry);
  v->view.push(0);
  v->marks.push(0);
  v->unfiltered = 1;

  for (u32 dark = 0; dark < 2; dark++) {
    ContrastScreen s;
    files::window_theme(s.rt.theme);
    s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    s.mount(files::FilesApp, files::FilesAppProps{&m, &s.rt});
    const char* mode = dark ? "dark" : "light";
    auto check = [&](const char* state, Element* label, Str text, f64 floor = 4.5) {
      char name[96];
      snprintf(name, sizeof name, "%s %s", mode, state);
      s.check(name, label, text, floor);
    };

    files::set_view_mode(&m, files::ViewMode::List);
    files::click_row(&m, 0, 0);
    files::copy_selection(&m, false);
    s.act();
    Element* list = file_list(s);
    REQUIRE(list);
    Element* row = row_element(list, entry.name());
    REQUIRE(row);
    s.hover(row);
    check("selected hovered list metadata (uncut)", s.within(row).get_by_text("42 bytes"), "42 bytes", dark ? 4.5 : 3.7);
    files::copy_selection(&m, true);
    REQUIRE(v->row_marks(0) == (files::MarkSelected | files::MarkCut));
    for (u32 grid = 0; grid < 2; grid++) {
      files::set_view_mode(&m, grid ? files::ViewMode::Grid : files::ViewMode::List);
      for (u32 selected = 0; selected < 2; selected++) {
        if (selected) files::click_row(&m, 0, 0);
        else files::click_empty(&m);
        s.act();
        REQUIRE(v->row_marks(0) == (files::MarkCut | (selected ? files::MarkSelected : 0)));
        row = grid ? s.get_by_role(ui::testing::Role::Option, entry.name()) : row_element(list, entry.name());
        REQUIRE(row);
        REQUIRE((find_attr(row, "data-state") != nullptr) == (selected != 0));
        for (u32 hover = 0; hover < 2; hover++) {
          if (hover) s.hover(row);
          else s.unhover();
          REQUIRE(((row->state & StateHover) != 0) == (hover != 0));
          char state[64];
          snprintf(state, sizeof state, "cut %s %s %s", grid ? "grid" : "list", selected ? "selected" : "unselected",
                   hover ? "hovered" : "rest");
          check(state, s.within(row).get_by_text("42 bytes"), "42 bytes", dark ? 4.5 : 3.7);
        }
      }
    }

    files::menu_open(&m, {100, 100}, true);
    s.act();
    Element* item = s.within(s.get_by_test_id("context-menu")).get_by_text("Delete");
    REQUIRE(item);
    s.focus(item);
    REQUIRE(item->state & StateFocus);
    check("focused Delete item", item, "Delete", dark ? 4.5 : 3.2);
    check("focused Del shortcut", s.within(item).get_by_text("Del"), "Del", dark ? 4.5 : 4.1);
    files::menu_close(&m);
    files::delete_selection(&m, true);  // show the confirmation; never activate it
    s.act();
    Element* confirm = s.get_by_test_id("confirm-delete");
    REQUIRE(confirm);
    s.unhover();
    check("Delete confirmation", confirm, "Delete", dark ? 4.5 : 3.5);
    s.hover(confirm);
    check("hovered Delete confirmation", confirm, "Delete", dark ? 4.5 : 3.2);
    files::close_dialog(&m);
    s.act();

    Element* button = s.get_by_role(ui::testing::Role::Button, "New folder");
    REQUIRE(button && !ui::testing::is_disabled(button));
    s.unhover();
    REQUIRE(!(button->state & (StateHover | StateActive)));
    check("New folder at rest", button, "New folder", dark ? 3.2 : 4.5);
    s.hover(button);
    REQUIRE(button->state & StateHover);
    check("New folder hovered", button, "New folder", dark ? 3.2 : 4.5);
    Rect b = s.box(button);
    s.pointer_down({(b.x0 + b.x1) * .5f, (b.y0 + b.y1) * .5f});
    REQUIRE((button->state & (StateHover | StateActive)) == (StateHover | StateActive));
    check("New folder pressed", button, "New folder", dark ? 3.2 : 4.5);
    // Unmount while pressed instead of clicking the action.
  }
}

TEST(files_primary_button_follows_theme) {
  FakeHost host;
  Model m;
  files::model_init(&m, host_of(&host));
  Tab* tab = heap_new<Tab>();
  m.tabs.push(tab);
  FolderView* v = tab->view = heap_new<FolderView>();
  v->m = &m;
  v->tab = tab;
  v->path.append("fixture");
  v->phase = files::Phase::Done;

  const ThemeRow* gold = theme_find("trench-gold");
  REQUIRE(gold);
  ContrastScreen s;
  files::window_theme(s.rt.theme, *gold);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(files::FilesApp, files::FilesAppProps{&m, &s.rt});

  Element* button = s.get_by_role(ui::testing::Role::Button, "New folder");
  REQUIRE(button && !ui::testing::is_disabled(button));
  s.unhover();
  auto rest = s.read(button, "New folder");
  s.check("gold light New folder at rest", button, "New folder");

  s.hover(button);
  REQUIRE(button->state & StateHover);
  auto hovered = s.read(button, "New folder");
  s.check("gold light New folder hovered", button, "New folder");
  EXPECT(hovered.surface != rest.surface);
  EXPECT(hovered.surface.r > hovered.surface.b);

  Rect b = s.box(button);
  s.pointer_down({(b.x0 + b.x1) * .5f, (b.y0 + b.y1) * .5f});
  REQUIRE((button->state & (StateHover | StateActive)) == (StateHover | StateActive));
  auto pressed = s.read(button, "New folder");
  s.check("gold light New folder pressed", button, "New folder");
  EXPECT(pressed.surface != hovered.surface);
  EXPECT(pressed.surface.r > pressed.surface.b);
}

static Str thumbnail_png(u32 side, u32 palette) {
  const Color sky[] = {rgb(0x54aeb9), rgb(0xbf7697), rgb(0xe4aa51)};
  Array<u8> pixels;
  pixels.resize(side * side * 4);
  for (u32 y = 0; y < side; y++)
    for (u32 x = 0; x < side; x++) {
      i32 dx = (i32)x - (i32)(side * 3 / 4), dy = (i32)y - (i32)(side / 4);
      Color c = dx * dx + dy * dy < (i32)(side * side / 90) ? rgb(0xffdb85) : sky[palette];
      if (y > side * 2 / 3 - x / 7) c = rgb(0x3c847e);
      if (y > side * 3 / 4 + x / 9) c = rgb(0x235661);
      u8* p = pixels.data + (y * side + x) * 4;
      p[0] = c.r, p[1] = c.g, p[2] = c.b, p[3] = 255;
    }
  auto png = platform::util::png_encode_rgba(scratch(), pixels.data, side, side, side * 4);
  return {(const char*)png.data, png.len};
}

static Element* thumbnail_in(Element* el, Tag tag = Tag::Img) {
  if (!el || el->tag == tag) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* found = thumbnail_in(c, tag)) return found;
  return nullptr;
}

static u32 visible_thumbnails(Element* el, Document& doc) {
  if (el->tag == Tag::Img) {
    ElementBox b = element_box(el, &doc);
    return !intersect(intersect(b.border, b.clip), {0, 0, doc.viewport.x, doc.viewport.y}).empty();
  }
  u32 n = 0;
  for (Element* c = el->first; c; c = c->next) n += visible_thumbnails(c, doc);
  return n;
}

TEST(files_ui_thumbnail_card_and_preview) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-thumbnail");
  Str dir = d.at("Studio"), path = fs::path_join(scratch(), dir, "Color study.PNG");
  REQUIRE(make_dir(dir));
  REQUIRE(write_file(path, thumbnail_png(512, 0)));
  REQUIRE(write_file(fs::path_join(scratch(), dir, "Notes.txt"), "notes"));
  files::Place& place = f.m.places.emplace();
  place.name.append("Studio");
  place.path.append(dir);
  f.m.settings.view = files::ViewMode::Grid;
  files::tab_open(&f.m, dir);
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}, .pixels = true});
  g_ui_rt = &s.rt;
  files::window_theme(s.rt.theme);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(FilesPage);
  s.act();
  ImageStats card = image_stats(&s.doc);
  REQUIRE(card.probes == 1 && card.resident == 1);
  u64 card_bytes = image_bytes(&s.doc, path);
  REQUIRE_EQ(card_bytes, 32u * 32 * 4);
  EXPECT(!thumbnail_in(s.get_by_role(ui::testing::Role::Option, "Notes.txt")));
  files::click_row(&f.m, f.row_of("Color study.PNG"), 0);
  files::set_preview(&f.m, true);
  s.act();
  EXPECT_EQ(image_stats(&s.doc).probes, card.probes);
  u64 both = image_bytes(&s.doc, path);
  REQUIRE(both > card_bytes && both < 512u * 512 * 4);
  auto check_pixels = [&](Color expected) {
    Element* tile = thumbnail_in(s.get_by_role(ui::testing::Role::Option, "Color study.PNG"));
    Element* hero = thumbnail_in(s.get_by_test_id("preview-pane"));
    REQUIRE(tile && hero);
    REQUIRE(s.box(hero).h() > s.box(tile).h() * 3);
    Element* placements[] = {tile, hero};
    for (Element* el : placements) {
      Rect b = s.box(el);
      EXPECT(s.pixel((i32)((b.x0 + b.x1) / 2), (i32)((b.y0 + b.y1) / 2)) == expected);
    }
  };
  check_pixels(rgb(0x54aeb9));
  if (const char* out = getenv("IW_FILES_THUMBNAIL_SHOTS"); out && *out)
    EXPECT(shot_save(s, cstr(out), "card-and-preview.png"));
  u32 decodes = image_stats(&s.doc).decodes;
  files::set_preview(&f.m, false);
  s.act();
  files::set_preview(&f.m, true);
  s.act();
  EXPECT_EQ(image_stats(&s.doc).decodes, decodes);
  for (u32 i = 0; i < 2; i++) { s.rt.repaint(); s.act(); }
  u64 allocs = heap_alloc_count();
  u32 hits = image_stats(&s.doc).hits;
  for (u32 i = 0; i < 8; i++) { s.rt.repaint(); s.act(); }
  u64 growth = heap_alloc_count() - allocs;
  u32 hit_delta = image_stats(&s.doc).hits - hits;
  EXPECT_EQ(growth, 0u);
  EXPECT(hit_delta >= 16);
  // Deliver watcher revisions explicitly so each key component is varied in isolation.
  fs::Change change{.kind = fs::ChangeKind::Modified, .entry = *f.view()->row(f.row_of("Color study.PNG"))};
  change.entry.modified++;
  for (u32 i = 1; i <= 2; i++) {
    Str png = thumbnail_png(i == 1 ? 512 : 160, i);
    REQUIRE(write_file(path, png));
    REQUIRE(i == 1 ? png.len() == change.entry.size : png.len() != change.entry.size);
    change.entry.size = png.len();
    files::on_change(f.view(), {&change, 1});
    s.act();
    check_pixels(i == 1 ? rgb(0xbf7697) : rgb(0xe4aa51));
    EXPECT_EQ(image_stats(&s.doc).probes, card.probes + i);
  }
  printf("  thumbnail: card %llu B, with preview %llu B, %u decodes, 8 repaints %u hits / %llu allocations, %u revision probes\n",
         (unsigned long long)card_bytes, (unsigned long long)both, decodes, hit_delta, (unsigned long long)growth,
         image_stats(&s.doc).probes - card.probes);
  // The codec suite's generated color JPEG, this time through the Files listing.
  constexpr Str jpeg_name = "Pattern.JpEg";
  auto jpeg = test_images::base420_jpg();
  REQUIRE(file_write(fs::path_join(scratch(), dir, jpeg_name), jpeg.data, jpeg.len));
  fs::Change add{.kind = fs::ChangeKind::Added, .entry = {.name_ptr = jpeg_name.ptr, .name_len = (u32)jpeg_name.len(),
                                                         .size = jpeg.len}};
  files::on_change(f.view(), {&add, 1});
  s.act();
  EXPECT(thumbnail_in(s.get_by_role(ui::testing::Role::Option, jpeg_name)));
  EXPECT(image_bytes(&s.doc, fs::path_join(scratch(), dir, jpeg_name)) > 0);
  EXPECT_EQ(image_stats(&s.doc).errors, 0u);
  s.ui.unmount();
}

TEST(files_ui_thumbnail_mixed_recycling) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-mixed");
  Str png = thumbnail_png(64, 0);
  for (u32 i = 0; i < 128; i++) {
    char name[16];
    snprintf(name, sizeof name, "%03u.%s", i, i < 64 ? "png" : "txt");
    REQUIRE(write_file(dir.at(cstr(name)), i < 64 ? png : Str("notes")));
  }
  f.m.settings.view = files::ViewMode::Grid;
  files::tab_open(&f.m, dir.str());
  REQUIRE(f.wait_listed());
  files::ListLink link;
  ui::testing::Screen s({.viewport = {1100, 700}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt, nullptr, &link});
  auto page = [&](u32 line) { link.list.scroll_to_index(line, ScrollAlign::Start); s.act(); };
  for (u32 i = 0; i < 3; i++) { page(20); page(4); }
  auto warm = image_stats(&s.doc);
  auto before = heap_alloc_count();
  for (u32 i = 0; i < 4; i++) { page(20); page(4); }
  auto growth = heap_alloc_count() - before;
  auto after = image_stats(&s.doc);
  printf("  mixed PNG/TXT: 8 warm page changes, %llu allocations, %u new decodes\n",
         (unsigned long long)growth, after.decodes - warm.decodes);
  EXPECT_EQ(growth, 0u);
  EXPECT_EQ(after.decodes, warm.decodes);
  auto* photo = thumbnail_in(s.get_by_role(ui::testing::Role::Option, "012.png"));
  REQUIRE(photo);
  Rect b = s.box(photo);
  EXPECT(s.pixel((i32)((b.x0 + b.x1) / 2), (i32)((b.y0 + b.y1) / 2)) == rgb(0x54aeb9));
  page(20);
  auto* note = s.get_by_role(ui::testing::Role::Option, "081.txt");
  REQUIRE(note);
  EXPECT(!thumbnail_in(note));
  auto* icon = thumbnail_in(note, Tag::Icon);
  EXPECT(icon && icon->icon == icons::FileText);
  s.ui.unmount();
}

// Hold jobs before dequeue, not after decoding: a scroll must return the actual reservation
// without relying on winning a race with a worker. Always resume, including on REQUIRE failure.
struct HoldThumbnailQueue {
  HoldThumbnailQueue() { iw_test_hold_image_queue_set(true); }
  ~HoldThumbnailQueue() { iw_test_hold_image_queue_set(false); }
};

TEST(files_ui_thumbnail_scroll_work) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-scroll");
  Str png = thumbnail_png(64, 0);
  constexpr u32 count = 100000;
  Array<fs::Entry> entries;
  entries.resize(count);
  char* names = arena_array<char>(scratch(), count * 16);
  auto* tab = heap_new<Tab>();
  f.m.tabs.push(tab);
  auto* v = tab->view = heap_new<FolderView>();
  tab->id = f.m.next_id++;
  v->id = f.m.next_id++;
  v->m = &f.m;
  v->tab = tab;
  v->path.append(dir.str());
  v->phase = files::Phase::Done;
  v->unfiltered = count;
  v->items.resize(count);
  v->view.resize(count);
  v->marks.resize(count);
  for (u32 i = 0; i < count; i++) {
    char* name = names + i * 16;
    u32 len = (u32)snprintf(name, 16, "Art%05u.png", i);
    entries[i] = {.name_ptr = name, .name_len = len, .size = png.len()};
    v->items[i] = &entries[i];
    v->view[i] = i;
    v->marks[i] = 0;
    if (i < 240) REQUIRE(write_file(dir.at(entries[i].name()), png));
  }
  f.m.settings.view = files::ViewMode::Grid;
  g_ui_model = &f.m;
  ui::testing::Screen s({.viewport = {1100, 700}});
  g_ui_rt = &s.rt;
  s.hold_images = true;
  s.mount(FilesPage);
  Element* list = s.get_by_role(ui::testing::Role::ListBox, "Files");
  REQUIRE(list);
  images_wait(&s.doc);  // first viewport's headers, no decode dispatched yet
  u32 cancelled, first_visible;
  {
    HoldThumbnailQueue hold;
    s.act();
    auto first = image_stats(&s.doc);
    REQUIRE(first.decodes > 0 && first.probes < 40 && first.bytes > 0);
    first_visible = visible_thumbnails(list, s.doc);
    EXPECT_EQ(first.probes, first_visible);
    EXPECT_EQ(first.decodes, first_visible);
    s.wheel(list, {0, -30});
    REQUIRE(list->scroll().y > 0 && !s.query_by_role(ui::testing::Role::Option, "Art00000.png"));
    auto scrolled = image_stats(&s.doc);
    cancelled = scrolled.cancelled - first.cancelled;
    EXPECT(cancelled >= first.decodes);
    EXPECT_EQ(scrolled.bytes, 0u);
  }
  s.hold_images = false;
  s.act();
  auto deep = image_stats(&s.doc);
  REQUIRE(deep.resident > 0 && deep.resident < 40 && deep.errors == 0);
  EXPECT_EQ(deep.resident, visible_thumbnails(list, s.doc));
  EXPECT_EQ(deep.probes, first_visible + deep.resident);
  EXPECT_EQ(image_bytes(&s.doc, dir.at("Art00000.png")), 0u);
  for (u32 pass = 0; pass < 2; pass++) {
    for (u32 i = 0; i < 8; i++) s.wheel(list, {0, -1});
    for (u32 i = 0; i < 8; i++) s.wheel(list, {0, 1});
  }
  auto warm = image_stats(&s.doc);
  f32 y = list->scroll().y;
  u64 before = heap_alloc_count();
  for (u32 i = 0; i < 8; i++) s.wheel(list, {0, -1});
  EXPECT(list->scroll().y > y);
  for (u32 i = 0; i < 8; i++) s.wheel(list, {0, 1});
  u64 growth = heap_alloc_count() - before;
  auto after = image_stats(&s.doc);
  EXPECT_EQ(growth, 0u);
  EXPECT_EQ(after.probes, warm.probes);
  EXPECT_EQ(after.decodes, warm.decodes);
  EXPECT(after.hits > warm.hits && after.sources < 100);
  images_configure(&s.doc, {.budget = 64 * 1024, .manual = true});
  s.rt.repaint();
  s.act();
  auto limited = image_stats(&s.doc);
  EXPECT(limited.bytes <= 64 * 1024 && limited.evictions > 0 && limited.errors == 0);
  printf("  thumbnail scroll: %u rows; %u first-page decodes cancelled; %u probes / %u resident after jump; "
         "16 warm wheel steps %u hits, %u probes, %u decodes, %llu allocations; 64 KiB budget: %llu B / %u evictions\n",
         count, cancelled, deep.probes, deep.resident, after.hits - warm.hits, after.probes - warm.probes,
         after.decodes - warm.decodes, (unsigned long long)growth, (unsigned long long)limited.bytes, limited.evictions);
  s.ui.unmount();
}

TEST(files_ui_rows_render_in_a_window) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-window");
  char name[64];
  for (u32 i = 0; i < 2000; i++) {
    snprintf(name, sizeof name, "item%04u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "x"));
  }
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  // Only the rows near the viewport, not 2000.
  u32 rendered = count_rows(list);
  EXPECT(rendered >= 20 && rendered <= 80);
  EXPECT(row_element(list, "item0000.txt") != nullptr);
  EXPECT(row_element(list, "item0500.txt") == nullptr);
  // The wheel scrolls; rows of the new place render in the same frame.
  for (u32 i = 0; i < 40; i++) s.wheel(list, {0, -3});
  f32 y = list->scroll().y;
  EXPECT(y > 3000);
  u32 first = (u32)(y / files::kRowH);
  snprintf(name, sizeof name, "item%04u.txt", first + 2);
  EXPECT(row_element(list, cstr(name)) != nullptr);
  EXPECT(row_element(list, "item0000.txt") == nullptr);
  EXPECT(count_rows(list) <= 80);
  EXPECT_NEAR(f.view()->scroll_y, y, 0.5);
  // Steady state: scrolling on renders rows into recycled elements, without heap allocations.
  // A first pass over those rows and back fills the glyph atlas (a cache shared by every test,
  // whose growth depends on what ran before), so the measured pass only recycles.
  for (u32 i = 0; i < 40; i++) s.wheel(list, {0, -3});
  for (u32 i = 0; i < 40; i++) s.wheel(list, {0, 3});
  EXPECT_NEAR(list->scroll().y, y, 0.5);
  u64 allocs = heap_alloc_count();
  for (u32 i = 0; i < 40; i++) s.wheel(list, {0, -3});
  EXPECT_EQ(heap_alloc_count() - allocs, 0);
  EXPECT(list->scroll().y > y + 3000);
  // End: the last row shows.
  s.key(platform::Key::End);
  EXPECT_EQ(f.view()->cursor, 1999);
  EXPECT(row_element(list, "item1999.txt") != nullptr);
  EXPECT_NEAR(list->scroll().y, scroll_max(list).y, 0.5);
  s.ui.unmount();
}

// A filter puts the matches at the top, even from deep down a long list: the list's clamp to the
// shorter content is not taken for the view's own scroll position.
TEST(files_ui_filter_from_deep_scrolls_to_the_top) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-filter-deep");
  char name[64];
  for (u32 i = 0; i < 2000; i++) {
    snprintf(name, sizeof name, "item%04u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "x"));
  }
  files::set_fuzzy(&f.m, false);
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  s.key(platform::Key::End);
  EXPECT(list->scroll().y > 1900 * files::kRowH - 700);
  files::set_filter(&f.m, "item05");
  s.act();
  EXPECT_EQ(f.view()->count(), 100);
  EXPECT(100 * files::kRowH > 3 * s.box(list).h());  // several screens: a clamp would not reach 0
  EXPECT_EQ(f.view()->scroll_y, 0.0f);
  EXPECT_EQ(list->scroll().y, 0.0f);
  EXPECT(row_element(list, "item0500.txt") != nullptr);
  s.ui.unmount();
}

// A tab's position the list clamps when the tab shows again (the window grew meanwhile): the view
// keeps the offset the list accepted, not the one it asked for.
TEST(files_ui_restored_scroll_takes_the_lists_clamp) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir other("files-ui-restore-other");
  TempDir d("files-ui-restore");
  REQUIRE(write_file(other.at("one.txt"), "x"));
  files::tab_open(&f.m, other.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 500}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  f32 small_h = s.box(list).h();
  // Rows that scroll in this window and fit in one 500 px taller.
  u32 rows = (u32)((small_h + 250) / files::kRowH);
  char name[64];
  for (u32 i = 0; i < rows; i++) {
    snprintf(name, sizeof name, "item%04u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "x"));
  }
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  s.act();
  REQUIRE_EQ(f.view()->count(), rows);
  s.key(platform::Key::End);
  f32 deep = f.view()->scroll_y;
  EXPECT(deep > 100);
  EXPECT_EQ(list->scroll().y, deep);
  u32 tab = f.m.active;
  files::tab_activate(&f.m, tab == 0 ? 1 : 0);
  s.act();
  s.resize({1100, 1000});
  s.act();
  REQUIRE(s.box(list).h() >= rows * files::kRowH);
  files::tab_activate(&f.m, tab);
  s.act();
  s.act();
  EXPECT_EQ(list->scroll().y, 0.0f);
  EXPECT_EQ(f.view()->scroll_y, 0.0f);
  s.ui.unmount();
}

// A recycled row moving between a folder and a file keeps its elements: crossing the boundary
// either way creates, destroys and allocates nothing.
TEST(files_ui_rows_recycle_between_folders_and_files) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-recycle");
  char name[64];
  for (u32 i = 0; i < 150; i++) {
    snprintf(name, sizeof name, "a%03u", i);
    REQUIRE(make_dir(d.at(cstr(name))));
  }
  for (u32 i = 0; i < 1500; i++) {
    snprintf(name, sizeof name, "item%04u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "x"));
  }
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  EXPECT(row_element(list, "a000") != nullptr);
  // Down past the last folder (row 150) and back up to the top, three times: the third round is
  // steady (the second can still cache positioned glyphs of a row first painted twice in a row).
  u32 top_elements = s.ui.memory().elements;
  for (u32 round = 0; round < 3; round++) {
    u64 allocs = heap_alloc_count();
    for (u32 i = 0; i < 100; i++) s.wheel(list, {0, -3});
    u64 n = heap_alloc_count() - allocs;
    u32 deep_elements = s.ui.memory().elements;
    EXPECT(row_element(list, "a149") == nullptr && row_element(list, "item") != nullptr);
    allocs = heap_alloc_count();
    for (u32 i = 0; i < 100; i++) s.wheel(list, {0, 3});
    n += heap_alloc_count() - allocs;
    EXPECT_EQ(list->scroll().y, 0.0f);
    EXPECT_EQ(deep_elements, top_elements);
    EXPECT_EQ(s.ui.memory().elements, top_elements);
    if (round == 2) EXPECT_EQ(n, 0);  // (row_element's text is not counted)
  }
  s.ui.unmount();
}

TEST(files_ui_newest_first_remembers_the_folder) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-folder-order");
  REQUIRE(make_dir(d.at("Drafts")));
  REQUIRE(write_file(d.at("Notes.txt"), "example"));
  f.m.settings.view = files::ViewMode::Grid;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}, .pixels = true});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  auto newest = [&] { return s.get_by_role(ui::testing::Role::Button, "Newest first"); };
  files::set_preview(&f.m, true);
  s.resize({560, 600});
  EXPECT(s.box(s.get_by_test_id("file-grid")).w() >= 216);
  EXPECT(s.box(s.get_by_role(ui::testing::Role::Textbox, "Filter")).w() >= 80);
  s.click(newest());
  EXPECT(f.view()->sort.by == fs::SortBy::Modified && f.view()->sort.descending);
  EXPECT_EQ(find_attr(newest(), "aria-pressed")->value, Str("true"));
  EXPECT(s.query_by_text("Today") != nullptr);
  files::navigate(&f.m, d.at("Drafts"));
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT(f.view()->sort.by == fs::SortBy::Name && !f.view()->sort.descending);
  EXPECT_EQ(find_attr(newest(), "aria-pressed")->value, Str("false"));
  files::go_back(&f.m);
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT_EQ(find_attr(newest(), "aria-pressed")->value, Str("true"));
  s.click(newest());
  EXPECT(f.view()->sort.by == fs::SortBy::Name && !f.view()->sort.descending);
  EXPECT_EQ(f.m.folder_sorts.len, 0u);
  s.ui.unmount();
}

TEST(files_same_folder_tabs_share_sort_during_refresh) {
  PrivateOpLoop private_loop;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-sort-tabs");
  REQUIRE(write_file(d.at("a.txt"), "a"));
  REQUIRE(write_file(d.at("b.txt"), "bbbb"));
  Tab* first = files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  String alias(d.str());
  alias.append(fs::kSeparator);
  files::tab_open(&f.m, alias.str());
  REQUIRE(f.wait_listed());
  files::refresh(&f.m);
  REQUIRE(files::active_tab(&f.m)->pending);
  files::set_sort(&f.m, fs::SortBy::Size, true);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.rows().str(), "b.txt a.txt");
  REQUIRE_EQ(first->view->count(), 2u);
  EXPECT_EQ(first->view->row(0)->name(), "b.txt");
  EXPECT_EQ(f.m.folder_sorts.len, 1u);
}

TEST(files_ui_breadcrumb_siblings) {
  using ui::testing::Role;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-siblings");
  const char* names[] = {"Design/", "Drafts/", "Notes.txt"};
  make_files(d, names, IW_COUNT(names));
  char extra[20];
  for (u32 i = 0; i < 80; i++) {
    snprintf(extra, sizeof extra, "Series%02u", i);
    REQUIRE(make_dir(d.at(cstr(extra))));
  }
  auto& place = f.m.places.emplace();
  place.name.append("Studio");
  place.path.append(d.str());
  files::tab_open(&f.m, d.at("Design"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  auto trigger = [&] { return s.get_by_role(Role::Button, "Switch folder beside Design"); };
  auto open = [&] {
    s.click(trigger());
    return wait_for([&] { s.act(); return s.query_by_role(Role::ListBox, "Sibling folders") != nullptr; });
  };
  REQUIRE(open());
  auto* choices = s.get_by_role(Role::ListBox, "Sibling folders");
  EXPECT(s.within(choices).query_all_by_role(Role::Option).len < 40);
  EXPECT(s.within(choices).query_by_role(Role::Option, "Notes.txt") == nullptr);
  EXPECT(s.within(choices).query_by_role(Role::Option, "Drafts") != nullptr);
  s.key(platform::Key::Escape);
  EXPECT(s.query_by_role(Role::ListBox, "Sibling folders") == nullptr);
  EXPECT_EQ(f.view()->path.str(), d.at("Design"));
  REQUIRE(open());
  s.key(platform::Key::Down);
  s.key(platform::Key::Enter);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), d.at("Drafts"));
  s.ui.unmount();
}

TEST(files_r1_close_filtered_sorted_tab) {
  using ui::testing::Role;
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-close-sort");
  const char* names[] = {"alpha.txt", "beta.txt"};
  make_files(d, names, IW_COUNT(names));
  f.m.settings.view = files::ViewMode::Grid;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s({.viewport = {1100, 700}});
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.type(s.get_by_role(Role::Textbox, "Filter"), "alpha");
  s.click(s.get_by_role(Role::Button, "Newest first"));
  REQUIRE_EQ(f.rows().str(), "alpha.txt");
  s.key(platform::Key::W, mod);
  REQUIRE_EQ(f.m.tabs.len, 1u);
  EXPECT_EQ(ui::testing::value(s.get_by_role(Role::Textbox, "Filter")), Str());
  EXPECT(s.query_by_role(Role::Option, "alpha.txt"));
  EXPECT(s.query_by_role(Role::Option, "beta.txt"));
  s.ui.unmount();
}

TEST(files_r1_rename_folder_sort) {
  PrivateOpLoop private_ops;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-rename-sort");
  const char* dirs[] = {"Drafts/", "Drafts/Art/", "Drafts2/"};
  make_files(d, dirs, IW_COUNT(dirs));
  files::tab_open(&f.m, d.at("Drafts2"));
  REQUIRE(f.wait_listed());
  files::set_sort(&f.m, fs::SortBy::Type, false);
  auto visit = [&](Str path) {
    files::navigate(&f.m, path);
    return f.wait_listed() && f.view()->path.str() == path;
  };
  REQUIRE(visit(d.at("Drafts")));
  files::set_sort(&f.m, fs::SortBy::Modified, true);
  REQUIRE(visit(d.at("Drafts/Art")));
  files::set_sort(&f.m, fs::SortBy::Size, true);
  REQUIRE(visit(d.str()));
  files::click_row(&f.m, f.row_of("Drafts"), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "Archive");
  files::rename_commit(&f.m);
  REQUIRE(wait_for([&] { return !f.m.ops.len && f.row_of("Archive") != kNoRow; }));
  REQUIRE(make_dir(d.at("Drafts")));
  REQUIRE(visit(d.at("Archive")));
  EXPECT(f.view()->sort.by == fs::SortBy::Modified && f.view()->sort.descending);
  REQUIRE(visit(d.at("Archive/Art")));
  EXPECT(f.view()->sort.by == fs::SortBy::Size && f.view()->sort.descending);
  REQUIRE(visit(d.at("Drafts")));
  EXPECT(f.view()->sort.by == fs::SortBy::Name && !f.view()->sort.descending);
  REQUIRE(visit(d.at("Drafts2")));
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Type);
}

// A folder renamed right after leaving one of its subfolders (#380). Leaving stops the subfolder's
// watch, but the watcher thread closes the subfolder later, and Windows refuses to rename a folder
// while something below it is open: the rename failed with "access denied" whenever the watcher
// thread came late (files_r1_rename_folder_sort then waited for a failed operation to leave the
// panel). Here the watcher thread holds what the OS hands it from before leaving until the rename
// is done (the folder used to close only after its cancelled read came back). Held, it cannot take
// the rename's pause of our watches either (#384, Windows): that wait runs out (100 ms here, 2 s in
// the library) and the rename goes on.
TEST(files_rename_folder_after_leaving_subfolder) {
  PrivateOpLoop private_ops;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-rename-left");
  const char* dirs[] = {"Drafts/", "Drafts/Art/"};
  make_files(d, dirs, IW_COUNT(dirs));
  files::tab_open(&f.m, d.at("Drafts/Art"));
  REQUIRE(f.wait_listed());
  IwTestOpWaitBound bound(100'000'000);
  fs::fs_test_watch_hold(true);
  files::navigate(&f.m, d.str());
  bool started = f.wait_listed() && f.view()->path.str() == d.str() && f.row_of("Drafts") != kNoRow;
  if (started) {
    files::click_row(&f.m, f.row_of("Drafts"), 0);
    files::rename_start(&f.m);
    files::rename_set_text(&f.m, "Archive");
    files::rename_commit(&f.m);
    started = f.m.ops.len == 1;
  }
  bool finished = started && wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; });
  fs::Error error = f.m.ops.len ? f.m.ops[0]->error : fs::Error::None;
  fs::fs_test_watch_hold(false);  // before any return: the fixture waits for the watches to go
  REQUIRE(started && finished);
  Str why = fs::error_text(error);
  EXPECTF(error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
#if IW_OS_WINDOWS
  EXPECT_EQ(bound.ran_out().pause, 1u);
#endif
  REQUIRE(!f.m.ops.len);
  EXPECT(wait_for([&] { return f.row_of("Archive") != kNoRow && f.row_of("Drafts") == kNoRow; }));
}

TEST(files_r1_dot_folder_sort) {
  ArenaScope scope(scratch());
  TempDir d("files-relative-sort");
  REQUIRE(make_dir(d.at("one")));
  REQUIRE(make_dir(d.at("two")));
  FilesTestCwd cwd;
  REQUIRE(cwd.save() && cwd.enter(d.at("one")));
  Str config = d.at("settings.txt");
  {
    Fixture f;
    files::tab_open(&f.m, ".");
    REQUIRE(f.wait_listed());
    files::set_sort(&f.m, fs::SortBy::Size, true);
    files::SavedState saved;
    saved.folder_sorts = move(f.m.folder_sorts);
    REQUIRE(files::settings_save(config, saved));
  }
  REQUIRE(cwd.enter(d.at("two")));
  Fixture f;
  files::SavedState saved;
  REQUIRE(files::settings_load(config, &saved));
  f.m.folder_sorts = move(saved.folder_sorts);
  files::tab_open(&f.m, ".");
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Name);
  files::navigate(&f.m, d.at("one"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
}

static void check_sort_alias(bool expect_unavailable = false) {
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  Str entries[] = {"\xC3\x85rt/a.txt", "\xC3\x85rt/b.txt", "settings.txt", "\xC3\xA5rt", "\xC3\x85rt"};
  OwnedOpFolder d("sort-alias", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  Str upper = d.at("\xC3\x85rt"), lower = d.at("\xC3\xA5rt");
  REQUIRE(make_dir(upper));
  if (!exists(lower)) {
#if IW_OS_WINDOWS
    return test::skip("case-insensitive directory spelling unavailable on this volume");
#else
    REQUIRE(symlink(fs::fs_dup(scratch(), upper), fs::fs_dup(scratch(), lower)) == 0);
#endif
  }
  REQUIRE(write_file(fs::path_join(scratch(), upper, "a.txt"), "a"));
  REQUIRE(write_file(fs::path_join(scratch(), upper, "b.txt"), "bbbb"));
  Str config = d.at("settings.txt");
  fs::DirectoryIdentity upper_id;
  {
    Fixture f;
    files::tab_open(&f.m, upper);
    REQUIRE(f.wait_listed());
    upper_id = fs::list_directory_identity(f.view()->listing);
    files::set_sort(&f.m, fs::SortBy::Size, true);
    files::SavedState saved;
    saved.folder_sorts = move(f.m.folder_sorts);
    REQUIRE(files::settings_save(config, saved));
  }
  Fixture f;
  files::SavedState saved;
  REQUIRE(files::settings_load(config, &saved));
  f.m.folder_sorts = move(saved.folder_sorts);
  Tab* alias = files::tab_open(&f.m, lower);
  REQUIRE(f.wait_listed());
  auto lower_id = fs::list_directory_identity(alias->view->listing);
  if (expect_unavailable) REQUIRE(!upper_id.available() && !lower_id.available());
  bool shared = upper_id.available() && upper_id == lower_id;
  EXPECT_EQ(f.rows().str(), shared ? Str("b.txt a.txt") : Str("a.txt b.txt"));
  Tab* original = files::tab_open(&f.m, upper);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.rows().str(), "b.txt a.txt");
  files::tab_open(&f.m, upper);
  files::set_sort(&f.m, fs::SortBy::Name, false);  // explicit before the first identity or batch
  REQUIRE(f.wait_listed());
  EXPECT_EQ(alias->view->row(0)->name(), "a.txt");
  EXPECT_EQ(f.m.folder_sorts.len, 0u);
  Tab* waiting = files::tab_open(&f.m, lower);
  files::set_sort(&f.m, fs::SortBy::Type, false);
  files::tab_activate(&f.m, 0);
  files::set_sort(&f.m, fs::SortBy::Size, true);  // newer than the choice awaiting an identity
  files::tab_close(&f.m, 0);
  REQUIRE(wait_for([&] { return waiting->view->phase == files::Phase::Done; }));
  EXPECT_EQ(waiting->view->sort.by, fs::SortBy::Size);
  EXPECT_EQ(waiting->view->row(0)->name(), "b.txt");
  EXPECT_EQ(original->view->sort.by, shared ? fs::SortBy::Size : fs::SortBy::Name);
}

TEST(files_native_sort_alias) { check_sort_alias(); }

#if IW_OS_WINDOWS
// This enumerator has only a search handle: exercise no-ID delivery without a network share.
struct FindListing {
  u8 previous = fs::fs_load(&fs::g_fs_win_list_method);
  FindListing() { fs::fs_store(&fs::g_fs_win_list_method, (u8)fs::kWinListFind); }
  ~FindListing() { fs::fs_store(&fs::g_fs_win_list_method, previous); }
};

TEST(files_native_sort_alias_no_identity) {
  FindListing find_listing;
  check_sort_alias(true);
}

TEST(files_native_sort_exact_fallback) {
  FindListing find_listing;
  PrivateOpLoop private_ops;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-sort-fallback");
  Str upper = d.at("Drafts"), lower = d.at("drafts");
  REQUIRE(make_dir(upper));
  if (!exists(lower)) REQUIRE(make_dir(lower));
  files::tab_open(&f.m, upper);
  REQUIRE(f.wait_listed());
  EXPECT(!fs::list_directory_identity(f.view()->listing).available());
  files::set_sort(&f.m, fs::SortBy::Size, true);
  auto visit = [&](Str path) {
    files::navigate(&f.m, path);
    return f.wait_listed() && f.view()->path.str() == path;
  };
  REQUIRE(visit(lower));
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Name);
  REQUIRE(visit(upper));
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
  REQUIRE(visit(d.str()));
  files::click_row(&f.m, f.row_of("Drafts"), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "Archive");
  files::rename_commit(&f.m);
  REQUIRE(wait_for([&] { return !f.m.ops.len && f.row_of("Archive") != kNoRow; }));
  REQUIRE(visit(d.at("Archive")));
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
  REQUIRE(make_dir(upper));
  REQUIRE(visit(upper));
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Name);
}
#endif

// Starting with an idle private queue, take the next listing's first post (the final one for
// an empty folder). Other tabs and operations can then run ahead of that delivery.
struct HeldFolderDelivery {
  Fn<void()> task;
  bool take() {
    u64 end = time_ns() + test::kWatchdogNs;
    do {
      fs::fs_lock(g_loop.lock);
      if (g_loop.tasks.len) {
        task = g_loop.tasks[0];
        g_loop.tasks.remove(0);
      }
      fs::fs_unlock(g_loop.lock);
      if (task) return true;
      yield();
    } while (time_ns() < end);
    return false;
  }
  void deliver() { if (task) { task(); task = {}; } }
  ~HeldFolderDelivery() { deliver(); }
};

TEST(files_native_sort_closed_chooser) {
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  Str entries[] = {"B/leaf", "stage", "Stage", "B"};
  OwnedOpFolder d("closed-sort", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  Str a_path = d.at("Stage"), alias = d.at("stage");
  REQUIRE(make_dir(a_path) && make_dir(d.at("B")));
  REQUIRE(write_file(d.at("B/leaf"), "nonempty"));
  if (!exists(alias)) {
#if IW_OS_WINDOWS
    if (!make_junction(alias, a_path)) return test::skip("no alternate directory spelling or junction");
#else
    REQUIRE(symlink(fs::fs_dup(scratch(), a_path), fs::fs_dup(scratch(), alias)) == 0);
#endif
  }
  Str targets[] = {alias, d.at("B")};
  for (Str b : targets) {
    for (u32 newer_first = 0; newer_first < 2; newer_first++) {
      Fixture f;
      files::tab_open(&f.m, a_path);
      HeldFolderDelivery older, newer;
      REQUIRE(older.take());
      files::set_sort(&f.m, fs::SortBy::Size, true);
      files::tab_open(&f.m, b);
      REQUIRE(newer.take());
      files::set_sort(&f.m, fs::SortBy::Type, false);
      files::tab_close(&f.m, 1);
      if (newer_first) newer.deliver();
      older.deliver();
      newer.deliver();
      REQUIRE(f.listed());
      auto a_id = fs::list_directory_identity(f.view()->listing);
      Tab* a = files::active_tab(&f.m);
      files::tab_open(&f.m, b);
      REQUIRE(f.wait_listed());
      auto b_id = fs::list_directory_identity(f.view()->listing);
      if (a_id.available() && b_id.available()) {
        EXPECT_EQ(a_id.volume, b_id.volume);
        EXPECT((a_id == b_id) == (b == alias));
      }
      bool shared = a_id.available() && a_id == b_id;
      EXPECT_EQ(a->view->sort.by, shared ? fs::SortBy::Type : fs::SortBy::Size);
      EXPECT_EQ(f.view()->sort.by, fs::SortBy::Type);
    }
  }
}

#if IW_OS_WINDOWS
TEST(files_native_sort_rename_before_delivery) {
  FindListing find_listing;
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  Str entries[] = {"Drafts", "Archive"};
  OwnedOpFolder d("pending-rename", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  REQUIRE(make_dir(d.at("Drafts")));
  Fixture f;
  files::tab_open(&f.m, d.root);
  REQUIRE(f.wait_listed());
  Tab* waiting = files::tab_open(&f.m, d.at("Drafts"));
  HeldFolderDelivery old;
  REQUIRE(old.take());
  files::set_sort(&f.m, fs::SortBy::Size, true);
  files::tab_activate(&f.m, 0);
  files::click_row(&f.m, f.row_of("Drafts"), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "Archive");
  files::rename_commit(&f.m);
  REQUIRE(wait_for([&] { return !f.m.ops.len && f.row_of("Archive") != kNoRow; }));
  REQUIRE(make_dir(d.at("Drafts")));
  REQUIRE(!waiting->view->sort_ready);
  old.deliver();
  REQUIRE(waiting->view->sort_ready && !fs::list_directory_identity(waiting->view->listing).available());
  // The tab's watch followed its folder (#384): the tab lists Archive again, and that listing takes
  // the choice made before.
  REQUIRE(wait_for([&] { return !waiting->pending && waiting->view->path.str() == d.at("Archive"); }));
  EXPECT_EQ(waiting->view->sort.by, fs::SortBy::Size);
  Str paths[] = {d.at("Archive"), d.at("Drafts")};
  for (Str path : paths) {
    files::tab_open(&f.m, path);
    REQUIRE(f.wait_listed());
    EXPECT_EQ(f.view()->sort.by, path == d.at("Archive") ? fs::SortBy::Size : fs::SortBy::Name);
  }
}

// Holds the watcher thread in the first reopen of a paused watch on path (iw_test_remote runs right
// after its folder opens again): the operation's on_done waits for that watch while the UI runs.
struct HeldWatchReopen {
  static inline fs::FsMutex lock;
  static inline fs::FsCond cond;
  static inline test::ThreadFlag entered;
  static inline bool released;
  static inline char at[1024];
  static inline usize at_len;
  explicit HeldWatchReopen(Str path) {
    entered = false;
    released = false;
    at_len = path.len() < sizeof at ? path.len() : sizeof at;
    memcpy(at, path.ptr, at_len);
    fs::fs_store(
        &iw_test_remote, +[](const char* path, unsigned long long len, bool*) {
          if (!files::same_path(Str(path, (usize)len), Str(at, at_len))) return;
          fs::fs_lock(lock);
          if (!entered) {
            entered = true;
            while (!released) fs::fs_wait(cond, lock);
          }
          fs::fs_unlock(lock);
        });
  }
  void release() {
    fs::fs_store(&iw_test_remote, decltype(iw_test_remote){});
    fs::fs_lock(lock);
    released = true;
    fs::fs_wake_all(cond);
    fs::fs_unlock(lock);
  }
  ~HeldWatchReopen() { release(); }
};

// On a folder keyed by path (a share), tabs list the renamed folder's new path before the rename's
// on_done moves its sort choices there: the tab that followed it, and a tab opened below it. They
// take the moved choices at on_done, as tabs opened there later do.
TEST(files_path_sort_rename_listed_before_done) {
  FindListing find_listing;
  PrivateOpLoop private_loop;
  IwTestOpWaitBound bound(test::kWatchdogNs);  // on_done waits for the held watch, not 2 s
  ArenaScope scope(scratch());
  Str entries[] = {"Drafts/Sub", "Drafts", "Archive/Sub", "Archive"};
  OwnedOpFolder d("follow-sort", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  REQUIRE(make_dir(d.at("Drafts")) && make_dir(d.at("Drafts/Sub")));
  Fixture f;
  files::tab_open(&f.m, d.root);
  REQUIRE(f.wait_listed());
  Tab* sub = files::tab_open(&f.m, d.at("Drafts/Sub"));
  REQUIRE(f.wait_listed());
  files::set_sort(&f.m, fs::SortBy::Type, true);
  Tab* drafts = files::tab_open(&f.m, d.at("Drafts"));
  REQUIRE(f.wait_listed());
  files::set_sort(&f.m, fs::SortBy::Size, true);
  REQUIRE(sub->view->sort.by == fs::SortBy::Type && drafts->view->sort.by == fs::SortBy::Size);
  REQUIRE(!fs::list_directory_identity(drafts->view->listing).available());
  // Paused watches reopen newest first: Drafts's follows its folder, then Sub's waits here.
  HeldWatchReopen held(d.at("Archive/Sub"));
  files::tab_activate(&f.m, 0);
  files::click_row(&f.m, f.row_of("Drafts"), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "Archive");
  files::rename_commit(&f.m);
  REQUIRE(wait_for([&] { return HeldWatchReopen::entered && !drafts->pending && drafts->view->path.str() == d.at("Archive"); }));
  Tab* opened = files::tab_open(&f.m, d.at("Archive/Sub"));
  REQUIRE(f.wait_listed());
  REQUIRE(f.m.ops.len == 1 && !f.m.ops[0]->done);  // both tabs listed before on_done
  held.release();
  REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
  REQUIRE(wait_for([&] { return !sub->pending && files::same_path(sub->view->path.str(), d.at("Archive/Sub")); }));
  EXPECT_EQ(drafts->view->sort.by, fs::SortBy::Size);
  EXPECT_EQ(opened->view->sort.by, fs::SortBy::Type);
  Str paths[] = {d.at("Archive"), d.at("Archive/Sub")};
  for (Str path : paths) {
    files::tab_open(&f.m, path);
    REQUIRE(f.wait_listed());
    EXPECT_EQ(f.view()->sort.by, path == d.at("Archive") ? fs::SortBy::Size : fs::SortBy::Type);
  }
}
#endif

// Park only the next listing at the chosen boundary. Other workers and the private UI queue run.
struct HeldFolderWorker {
  enum At { BeforeOpen, AfterRead, BeforeDone };
  static inline fs::FsMutex lock;
  static inline fs::FsCond cond;
  static inline test::ThreadFlag entered;
  static inline bool released;
  explicit HeldFolderWorker(At at) {
    entered = false;
    released = false;
    IwTestListGate* gate = at == BeforeOpen ? &iw_test_next_open : at == AfterRead ? &iw_test_next_read : &iw_test_next_done;
    fs::fs_store(gate, +[] {
      fs::fs_lock(lock);
      entered = true;
      while (!released) fs::fs_wait(cond, lock);
      fs::fs_unlock(lock);
    });
  }
  void release() {
    fs::fs_store(&iw_test_next_open, IwTestListGate{});
    fs::fs_store(&iw_test_next_read, IwTestListGate{});
    fs::fs_store(&iw_test_next_done, IwTestListGate{});
    fs::fs_lock(lock);
    released = true;
    fs::fs_wake_all(cond);
    fs::fs_unlock(lock);
  }
  ~HeldFolderWorker() { release(); }
};

static bool rename_drafts_to_archive(Fixture& f) {
  if (f.row_of("Drafts") == kNoRow || f.row_of("Archive") != kNoRow) return false;
  files::click_row(&f.m, f.row_of("Drafts"), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "Archive");
  files::rename_commit(&f.m);
  return wait_for([&] { return !f.m.ops.len && f.row_of("Archive") != kNoRow; });
}

#if IW_OS_WINDOWS
// Renames the active view's row from to to and waits for the operation to finish. error: its error
// (None once it left the panel).
static bool rename_row(Fixture& f, Str from, Str to, fs::Error* error) {
  if (f.row_of(from) == kNoRow) return false;
  files::click_row(&f.m, f.row_of(from), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, to);
  files::rename_commit(&f.m);
  if (f.m.ops.len != 1 || !wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; })) return false;
  *error = f.m.ops.len ? f.m.ops[0]->error : fs::Error::None;
  return true;
}

static bool tab_selected(const Tab* t, Str name) {
  const FolderView* v = t->view;
  for (u32 r = 0; v && r < v->count(); r++)
    if (v->row(r)->name() == name) return v->selected(r);
  return false;
}

static bool tab_listed(const Tab* t, Str path) {
  return t->view && !t->pending && t->view->phase != files::Phase::Listing && t->view->path.str() == path;
}

// Another tab shows a folder inside the folder renamed (#384). Windows refuses to rename a folder
// while something below it is open, and that tab's watch keeps its folder open: the rename pauses
// the watch, and the tab follows its folder to the new path, its selection kept.
TEST(files_rename_folder_open_in_another_tab) {
  PrivateOpLoop private_ops;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-rename-open");
  const char* names[] = {"Drafts/", "Drafts/Art/", "Drafts/Art/a.txt", "Drafts/Art/b.txt"};
  make_files(d, names, IW_COUNT(names));
  Tab* art = files::tab_open(&f.m, test_fs::join(d.at("Drafts"), "Art"));
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("b.txt"), 0);
  REQUIRE(f.selected("b.txt"));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  fs::Error error = fs::Error::Io;
  REQUIRE(rename_row(f, "Drafts", "Sketches", &error));
  Str why = fs::error_text(error);
  EXPECTF(error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  REQUIRE(!f.m.ops.len);
  Str moved = test_fs::join(d.at("Sketches"), "Art");
  EXPECT(wait_for([&] { return tab_listed(art, moved) && art->view->count() == 2; }));
  EXPECT(tab_selected(art, "b.txt"));
  EXPECT(wait_for([&] { return f.row_of("Sketches") != kNoRow && f.row_of("Drafts") == kNoRow; }));
}

// A tab still reading a folder inside the folder renamed (a slow share) keeps it open past the
// bounded wait (100 ms here, 2 s in the library): the rename fails and says which folder of ours
// is open.
TEST(files_rename_folder_read_in_another_tab) {
  PrivateOpLoop private_ops;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-rename-read");
  const char* names[] = {"Drafts/", "Drafts/Art/", "Drafts/Art/a.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  HeldFolderWorker gate(HeldFolderWorker::AfterRead);
  Tab* art = files::tab_open(&f.m, test_fs::join(d.at("Drafts"), "Art"));
  REQUIRE(wait_for([&] { return (bool)HeldFolderWorker::entered || tab_listed(art, test_fs::join(d.at("Drafts"), "Art")); }));
  REQUIRE(HeldFolderWorker::entered);
  files::tab_activate(&f.m, 0);
  fs::Error error = fs::Error::None;
  IwTestOpWaitBound bound(100'000'000);
  REQUIRE(rename_row(f, "Drafts", "Sketches", &error));
  gate.release();
  EXPECT_EQ(bound.ran_out().listings, 1u);
  EXPECT(error != fs::Error::None);
  EXPECT_EQ(f.m.status.str(), "Cannot rename Drafts: Drafts\\Art is open in another tab");
  EXPECT(exists(d.at("Drafts/Art")));
  EXPECT(wait_for([&] { return tab_listed(art, test_fs::join(d.at("Drafts"), "Art")) && art->view->count() == 1; }));
}

// Another program has a folder inside the folder renamed open: the rename tries again for a while
// (100 ms here, 2 s in the library), then fails and says so.
TEST(files_rename_folder_open_in_another_program) {
  PrivateOpLoop private_ops;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-rename-other");
  const char* names[] = {"Drafts/", "Drafts/Art/"};
  make_files(d, names, IW_COUNT(names));
  HANDLE other = CreateFileW(fs::win_path(scratch(), d.at("Drafts/Art")), FILE_LIST_DIRECTORY,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  REQUIRE(other != INVALID_HANDLE_VALUE);
  files::tab_open(&f.m, d.str());
  bool listed = f.wait_listed();
  fs::Error error = fs::Error::None;
  IwTestOpWaitBound bound(100'000'000);
  bool renamed = listed && rename_row(f, "Drafts", "Sketches", &error);
  CloseHandle(other);
  REQUIRE(renamed);
  EXPECT(error != fs::Error::None);
  EXPECT_EQ(f.m.status.str(), "Cannot rename Drafts: a file or folder in it is open in another program");
  EXPECT(exists(d.at("Drafts/Art")));
}

// A folder shown in another tab deleted with the folder above it: the tab goes to the nearest
// folder that still exists.
TEST(files_delete_folder_open_in_another_tab) {
  PrivateOpLoop private_ops;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-delete-open");
  const char* names[] = {"Drafts/", "Drafts/Art/", "Drafts/Art/a.txt"};
  make_files(d, names, IW_COUNT(names));
  Tab* art = files::tab_open(&f.m, test_fs::join(d.at("Drafts"), "Art"));
  REQUIRE(f.wait_listed());
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("Drafts"), 0);
  files::delete_selection(&f.m, true);
  REQUIRE(f.m.dialog.kind == files::DialogKind::ConfirmDelete);
  files::confirm_delete(&f.m);
  REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
  EXPECT(!f.m.ops.len);
  EXPECT(!exists(d.at("Drafts")));
  EXPECT(wait_for([&] { return tab_listed(art, d.str()); }));
}
#endif

TEST(files_native_sort_renamed_before_open) {
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  Str entries[] = {"Drafts", "Archive"};
  OwnedOpFolder d("before-open", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len() && make_dir(d.at("Drafts")));
  struct Observation {
    Fn<void(fs::Listing*, const fs::ListResult&)> forward;
    fs::DirectoryIdentity id;
  } old;
  Fixture f;
  files::tab_open(&f.m, d.at("Drafts"));
  REQUIRE(f.wait_listed());
  auto original = fs::list_directory_identity(f.view()->listing);
  if (!original.available()) return test::skip("native directory identity unavailable on this volume");
  files::navigate(&f.m, d.root);
  REQUIRE(f.wait_listed());
  HeldFolderWorker gate(HeldFolderWorker::BeforeOpen);
  files::tab_open(&f.m, d.at("Drafts"));
  REQUIRE(wait_for([] { return (bool)HeldFolderWorker::entered; }));
  auto* l = f.view()->listing;
  old.forward = l->opts.on_done;
  l->opts.on_done = [&old](fs::Listing* l, const fs::ListResult& r) {
    old.id = fs::list_directory_identity(l);
    old.forward(l, r);
  };
  files::set_sort(&f.m, fs::SortBy::Size, true);
  files::tab_close(&f.m, 1);
  REQUIRE(rename_drafts_to_archive(f));
  REQUIRE(make_dir(d.at("Drafts")));
  gate.release();
  REQUIRE(wait_for([&] { return f.m.closing_sorts.len == 0; }));

  files::tab_open(&f.m, d.at("Drafts"));
  REQUIRE(f.wait_listed());
  auto replacement = fs::list_directory_identity(f.view()->listing);
  REQUIRE(replacement.available() && replacement.volume == original.volume && replacement != original);
  EXPECT(old.id == replacement);
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Name);
  files::tab_open(&f.m, d.at("Archive"));
  REQUIRE(f.wait_listed());
  REQUIRE(fs::list_directory_identity(f.view()->listing) == original);
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
  if (exists(d.at("archive"))) {
    files::tab_open(&f.m, d.at("archive"));
    REQUIRE(f.wait_listed() && fs::list_directory_identity(f.view()->listing) == original);
    EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
  }
}

#if IW_OS_WINDOWS
TEST(files_native_sort_vacated_destination) {
  FindListing find_listing;
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  Str entries[] = {"AsideArt", "Archive/Art", "Archive", "Drafts/Art", "Drafts", "Archive2/Art", "Archive2"};
  OwnedOpFolder d("vacated-destination", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  REQUIRE(make_dir(d.at("Drafts")) && make_dir(d.at("Drafts/Art")));
  REQUIRE(make_dir(d.at("Archive")) && make_dir(d.at("Archive/Art")));
  REQUIRE(make_dir(d.at("Archive2")) && make_dir(d.at("Archive2/Art")));
  Fixture f;
  files::tab_open(&f.m, d.at("Archive2/Art"));
  REQUIRE(f.wait_listed());
  files::set_sort(&f.m, fs::SortBy::Modified, true);
  files::navigate(&f.m, d.at("Drafts/Art"));
  REQUIRE(f.wait_listed() && !fs::list_directory_identity(f.view()->listing).available());
  files::set_sort(&f.m, fs::SortBy::Size, true);
  files::navigate(&f.m, d.root);
  REQUIRE(f.wait_listed());
  HeldFolderWorker old(HeldFolderWorker::BeforeDone);
  files::tab_open(&f.m, d.at("Archive/Art"));
  REQUIRE(wait_for([] { return (bool)HeldFolderWorker::entered; }));
  files::set_sort(&f.m, fs::SortBy::Type, false);
  files::tab_close(&f.m, 1);

  fs::OsResult res;
  // An open descendant can prevent its parent from moving on Windows. Vacate it leaf first.
  REQUIRE(fs::os_rename(d.at("Archive/Art"), d.at("AsideArt"), false, &res));
  REQUIRE(fs::os_remove(d.at("Archive"), stat_of(d.at("Archive")), &res));
  REQUIRE(wait_for([&] { return f.row_of("AsideArt") != kNoRow && f.row_of("Archive") == kNoRow; }));
  REQUIRE(rename_drafts_to_archive(f));
  files::tab_open(&f.m, d.at("Archive/Art"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
  old.release();
  REQUIRE(wait_for([&] { return !f.m.closing_sorts.len; }));
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
  files::tab_close(&f.m, 1);
  files::tab_open(&f.m, d.at("Archive/Art"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
  files::navigate(&f.m, d.at("Archive2/Art"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Modified);
}

// What the user does while a renamed folder's tab already shows the new path and the rename's
// on_done still waits: picks Size, or Size then Name, on that tab; or picks Modified on a tab opened
// there that still loads, alone or followed by Size on the first tab.
enum class FollowPick { None, Size, SizeThenName, LoadingTab, LoadingTabThenSize };

// On a folder keyed by path (a share), d\Drafts (sorted by Type when source_sorted) is renamed to
// Archive. Its tab follows and lists Archive while on_done waits for the watch of a tab at Drafts\Sub,
// and the user picks then. stale_destination: Archive had Modified, picked (after Type, if any) for a
// folder deleted before the rename. Afterwards these all show expected: the tab that followed, its next
// refresh, the tab opened during the rename, and new tabs at Archive before and after a settings
// save and load.
static void check_follow_window_sort(FollowPick pick, bool source_sorted, bool stale_destination, fs::SortBy expected) {
  FindListing find_listing;
  PrivateOpLoop private_loop;
  IwTestOpWaitBound bound(test::kWatchdogNs);  // on_done waits for the held watch, not 2 s
  ArenaScope scope(scratch());
  Str entries[] = {"Drafts/Sub", "Drafts", "Archive/Sub", "Archive", "settings.txt"};
  OwnedOpFolder d("window-sort", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  REQUIRE(make_dir(d.at("Drafts")) && make_dir(d.at("Drafts/Sub")));
  Fixture f;
  files::tab_open(&f.m, d.root);
  REQUIRE(f.wait_listed());
  Tab* sub = files::tab_open(&f.m, d.at("Drafts/Sub"));
  REQUIRE(f.wait_listed());
  Tab* drafts = files::tab_open(&f.m, d.at("Drafts"));
  REQUIRE(f.wait_listed());
  REQUIRE(!fs::list_directory_identity(drafts->view->listing).available());
  if (source_sorted) files::set_sort(&f.m, fs::SortBy::Type, false);
  files::tab_activate(&f.m, 0);
  if (stale_destination) {
    REQUIRE(make_dir(d.at("Archive")));
    files::navigate(&f.m, d.at("Archive"));
    REQUIRE(f.wait_listed());
    files::set_sort(&f.m, fs::SortBy::Modified, true);
    files::go_back(&f.m);
    REQUIRE(f.wait_listed());
    fs::OsResult res;
    REQUIRE(fs::os_remove(d.at("Archive"), stat_of(d.at("Archive")), &res));
    REQUIRE(wait_for([&] { return f.row_of("Archive") == kNoRow; }));
  }
  // Paused watches reopen newest first: Drafts's follows its folder, then Sub's waits here.
  HeldWatchReopen held(d.at("Archive/Sub"));
  files::click_row(&f.m, f.row_of("Drafts"), 0);
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "Archive");
  files::rename_commit(&f.m);
  REQUIRE(wait_for([&] { return HeldWatchReopen::entered && !drafts->pending && drafts->view->path.str() == d.at("Archive"); }));
  auto activate = [&](Tab* t) {
    for (u32 i = 0; i < f.m.tabs.len; i++)
      if (f.m.tabs[i] == t) files::tab_activate(&f.m, i);
  };
  auto rename_done = [&] {
    if (f.m.ops.len != 1 || f.m.ops[0]->done) return false;  // every pick came before on_done
    held.release();
    return wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; });
  };
  Tab* loading = nullptr;
  if (pick == FollowPick::LoadingTab || pick == FollowPick::LoadingTabThenSize) {
    HeldFolderWorker gate(HeldFolderWorker::BeforeOpen);
    loading = files::tab_open(&f.m, d.at("Archive"));
    REQUIRE(wait_for([] { return (bool)HeldFolderWorker::entered; }));
    REQUIRE(!loading->view->sort_ready);
    files::set_sort(&f.m, fs::SortBy::Modified, true);
    if (pick == FollowPick::LoadingTabThenSize) {
      activate(drafts);
      files::set_sort(&f.m, fs::SortBy::Size, true);
    }
    REQUIRE(rename_done());
    gate.release();
    REQUIRE(wait_for([&] { return loading->view->sort_ready && loading->view->phase != files::Phase::Listing; }));
  } else {
    activate(drafts);
    if (pick != FollowPick::None) files::set_sort(&f.m, fs::SortBy::Size, true);
    if (pick == FollowPick::SizeThenName) files::set_sort(&f.m, fs::SortBy::Name, false);
    REQUIRE(rename_done());
  }
  REQUIRE(wait_for([&] { return !sub->pending && files::same_path(sub->view->path.str(), d.at("Archive/Sub")); }));
  EXPECT_EQ(drafts->view->sort.by, expected);
  if (loading) EXPECT_EQ(loading->view->sort.by, expected);
  activate(drafts);
  files::refresh(&f.m);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, expected);
  files::tab_open(&f.m, d.at("Archive"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, expected);
  u32 stored = expected == fs::SortBy::Name ? 0 : 1;  // Name ascending is no choice at all
  EXPECT_EQ(f.m.folder_sorts.len, stored);
  Str config = d.at("settings.txt");
  files::SavedState saved;
  saved.folder_sorts = move(f.m.folder_sorts);
  REQUIRE(files::settings_save(config, saved));
  files::SavedState loaded;
  REQUIRE(files::settings_load(config, &loaded));
  f.m.folder_sorts = move(loaded.folder_sorts);
  files::tab_open(&f.m, d.at("Archive"));
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, expected);
}

// The choice picked after the rename started wins over the one the rename moves (Type).
TEST(files_path_sort_window_pick_wins) { check_follow_window_sort(FollowPick::Size, true, false, fs::SortBy::Size); }

// Archive's choice predates the rename (its folder was deleted): the moved one replaces it.
TEST(files_path_sort_window_stale_destination) { check_follow_window_sort(FollowPick::None, true, true, fs::SortBy::Type); }

// Nothing moves: the pick alone stays, past the tab's next refresh.
TEST(files_path_sort_window_pick_survives_refresh) { check_follow_window_sort(FollowPick::Size, false, false, fs::SortBy::Size); }

// Name ascending is stored as no choice at all: it still wins over the moved Type.
TEST(files_path_sort_window_name_pick_wins) { check_follow_window_sort(FollowPick::SizeThenName, true, false, fs::SortBy::Name); }

// A tab opened at Archive during the rename keeps the choice picked while it loaded.
TEST(files_path_sort_window_loading_tab_pick) {
  check_follow_window_sort(FollowPick::LoadingTab, true, false, fs::SortBy::Modified);
}

// The later Size on the first tab beats the earlier choice of the tab that still loaded.
TEST(files_path_sort_window_pick_after_loading_tab) {
  check_follow_window_sort(FollowPick::LoadingTabThenSize, true, false, fs::SortBy::Size);
}

// Archive's choice predates the rename and none moves there: the tab that followed drops it too, like
// a new tab there (Name).
TEST(files_path_sort_window_dropped_destination) { check_follow_window_sort(FollowPick::None, false, true, fs::SortBy::Name); }
#endif

TEST(files_native_sort_shutdown_before_open) {
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  Str entries[] = {"Child"};
  OwnedOpFolder d("closed-shutdown", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len() && make_dir(d.at("Child")));
  Fixture f;
  files::tab_open(&f.m, d.root);
  REQUIRE(f.wait_listed());
  HeldFolderWorker gate(HeldFolderWorker::BeforeOpen);
  files::tab_open(&f.m, d.at("Child"));
  REQUIRE(wait_for([] { return (bool)HeldFolderWorker::entered; }));
  files::set_sort(&f.m, fs::SortBy::Type, false);
  files::tab_close(&f.m, 1);
  files::model_shutdown(&f.m);
  gate.release();
  REQUIRE(settle());
  EXPECT_EQ(f.m.folder_sorts.len, 0u);
}

TEST(files_r1_distinct_case_sensitive_folder_sorts) {
  PrivateOpLoop private_loop;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-case-sort");
#if IW_OS_WINDOWS
  HANDLE parent = CreateFileW(fs::win_path(scratch(), d.str()), FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  REQUIRE(parent != INVALID_HANDLE_VALUE);
  FILE_CASE_SENSITIVE_INFO sensitivity = {FILE_CS_FLAG_CASE_SENSITIVE_DIR};
  bool enabled = SetFileInformationByHandle(parent, FileCaseSensitiveInfo, &sensitivity, sizeof sensitivity);
  CloseHandle(parent);
  if (!enabled) return test::skip("case-sensitive directories unavailable on this test volume");
#endif
  Str upper = d.at("Stage"), lower = d.at("stage");
  REQUIRE(make_dir(upper));
  if (exists(lower)) return test::skip("case-insensitive test volume");
  REQUIRE(make_dir(lower));
  files::tab_open(&f.m, upper);
  REQUIRE(f.wait_listed());
  files::set_sort(&f.m, fs::SortBy::Size, true);
  files::navigate(&f.m, lower);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Name);
  files::set_sort(&f.m, fs::SortBy::Type, false);
  files::navigate(&f.m, upper);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Size);
}

TEST(files_r1_refresh_focused_crumb) {
  using ui::testing::Role;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-crumb-focus");
  REQUIRE(make_dir(d.at("Drafts")));
  auto& place = f.m.places.emplace();
  place.name.append("Studio");
  place.path.append(d.str());
  files::tab_open(&f.m, d.at("Drafts"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s({.viewport = {1100, 700}});
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  auto trigger = [&] { return s.get_by_role(Role::Button, "Switch folder beside Drafts"); };
  s.focus(trigger());
  s.key(platform::Key::F5);
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT_EQ(s.doc.focus, trigger());
  s.key(platform::Key::Enter);
  EXPECT_EQ(find_attr(trigger(), "aria-expanded")->value, "true");
  s.ui.unmount();
}

TEST(files_r1_open_picker_hidden_folders) {
  using ui::testing::Role;
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-hidden-siblings");
  REQUIRE(make_dir(d.at("Drafts")));
  REQUIRE(make_dir(d.at(".Archive")));
#if IW_OS_WINDOWS
  set_attrs(d.at(".Archive"), FILE_ATTRIBUTE_HIDDEN);
#endif
  auto& place = f.m.places.emplace();
  place.name.append("Studio");
  place.path.append(d.str());
  files::tab_open(&f.m, d.at("Drafts"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s({.viewport = {1100, 700}});
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.click(s.get_by_role(Role::Button, "Switch folder beside Drafts"));
  REQUIRE(wait_for([&] { s.act(); return s.query_by_role(Role::ListBox, "Sibling folders") != nullptr; }));
  auto opt = [&](Str name) { return s.within(s.get_by_role(Role::ListBox, "Sibling folders")).query_by_role(Role::Option, name); };
  EXPECT(!opt(".Archive"));
  s.key(platform::Key::H, mod);
  REQUIRE(opt(".Archive"));
  EXPECT_EQ(find_attr(opt("Drafts"), "aria-selected")->value, "true");
  s.key(platform::Key::Home);
  EXPECT_EQ(find_attr(opt(".Archive"), "aria-selected")->value, "true");
  s.key(platform::Key::H, mod);
  EXPECT(!opt(".Archive"));
  EXPECT_EQ(find_attr(opt("Drafts"), "aria-selected")->value, "true");
  s.key(platform::Key::Enter);
  REQUIRE(f.wait_listed());
  EXPECT_EQ(f.view()->path.str(), d.at("Drafts"));
  s.ui.unmount();
}

TEST(files_ui_grid_windows_and_filters_100k) {
  using ui::testing::Role;
  constexpr u32 count = 100000;
  Array<fs::Entry> entries;
  Array<char> names;
  entries.resize(count);
  names.resize(count * 16);
  Fixture f;
  f.m.settings.view = files::ViewMode::Grid;
  // An in-memory listing: the production model and grid, with no disk or timing dependency.
  Tab* t = heap_new<Tab>();
  f.m.tabs.push(t);
  FolderView* v = t->view = heap_new<FolderView>();
  v->m = &f.m;
  v->tab = t;
  v->path.append("Studio");
  v->phase = files::Phase::Done;
  v->marks.resize(count);
  for (u32 i = 0; i < count; i++) {
    char* name = names.data + 16 * i;
    int len = snprintf(name, 16, "item%05u.txt", i);
    entries[i] = {.name_ptr = name, .name_len = (u32)len};
    v->items.push(&entries[i]);
    v->view.push(i);
  }
  v->unfiltered = count;
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  auto grid = s.within(s.get_by_role(Role::ListBox, "Files"));
  EXPECT(grid.query_all_by_role(Role::Option).len < 100);
  REQUIRE(grid.query_by_role(Role::Option, "item00000.txt"));
  s.key(platform::Key::End);
  REQUIRE(grid.query_by_role(Role::Option, "item99999.txt"));
  EXPECT(!grid.query_by_role(Role::Option, "item00000.txt"));
  EXPECT(grid.query_all_by_role(Role::Option).len < 100);
  files::set_filter(&f.m, "item01234.txt");
  s.act();
  REQUIRE_EQ(v->count(), 1u);
  EXPECT(grid.query_by_role(Role::Option, "item01234.txt") != nullptr);
  s.ui.unmount();
}

// An in-memory folder of `names`, in that order, shown in the grid view as the active tab (the
// production model and grid, with no disk or timing dependency). `entries` and the names outlive
// the fixture.
static FolderView* grid_folder(Fixture& f, Array<fs::Entry>& entries, Slice<const Str> names) {
  f.m.settings.view = files::ViewMode::Grid;
  Tab* t = heap_new<Tab>();
  f.m.tabs.push(t);
  FolderView* v = t->view = heap_new<FolderView>();
  v->m = &f.m;
  v->tab = t;
  v->path.append("Studio");
  v->phase = files::Phase::Done;
  v->marks.resize((u32)names.len);
  entries.resize((u32)names.len);
  for (u32 i = 0; i < names.len; i++) {
    entries[i] = {.name_ptr = names[i].ptr, .name_len = (u32)names[i].len()};
    v->items.push(&entries[i]);
    v->view.push(i);
  }
  v->unfiltered = (u32)names.len;
  return v;
}

// The grid's column count: the cells of the line holding `card` (short lines are padded).
static u32 grid_columns(const Element* card) {
  u32 n = 0;
  for (const Element* c = card && card->parent ? card->parent->first : nullptr; c; c = c->next) n++;
  return n;
}

// The card named `name` is rendered and inside the grid's viewport.
static bool card_in_view(ui::testing::Screen& s, Element* grid, Str name) {
  Element* card = s.within(grid).query_by_role(ui::testing::Role::Option, name);
  if (!card) return false;
  Rect c = s.box(card), g = s.box(grid);
  return c.y0 >= g.y0 && c.y1 <= g.y1;
}

// The card named `name` is inside the grid's viewport and below the group heading pinned at its top.
static bool card_clear(ui::testing::Screen& s, Element* grid, Str name) {
  if (!card_in_view(s, grid, name)) return false;
  Element* pinned = nullptr;
  for (Element* c = grid->first ? grid->first->first : nullptr; c; c = c->next)
    if (const Attr* a = find_attr(c, "data-slot"); a && a->value == "virtual-list-sticky") pinned = c->first;
  return pinned && s.box(s.within(grid).get_by_role(ui::testing::Role::Option, name)).y0 >= s.box(pinned).y1;
}

// The grid's keys move its cursor in two dimensions (#385): Down and Up go a line down and up in
// the same column, Shift extends the selection, Ctrl+Space (Cmd+Space on macOS) toggles the
// cursor's card, Home and End go to the first and the last card, and a plain space types
// (type-to-select). The list under the cards does not take them to scroll.
TEST(files_ui_grid_keys_move_the_cursor) {
  using ui::testing::Role;
  const Str names[] = {"apple.txt", "banana.txt", "cherry.txt", "damson.txt", "elder.txt",   "fig.txt",   "grape.txt",
                       "kiwi.txt",  "lemon.txt",  "mango.txt",  "myfile.txt", "my file.txt", "olive.txt", "peach.txt"};
  constexpr u32 n = IW_COUNT(names);
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  Array<fs::Entry> entries;
  Fixture f;
  FolderView* v = grid_folder(f, entries, Slice<const Str>(names, n));
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* grid = s.get_by_role(Role::ListBox, "Files");
  auto cards = s.within(grid);
  u32 cols = grid_columns(cards.get_by_role(Role::Option, "apple.txt"));
  REQUIRE(cols >= 2 && cols * 2 <= n);  // several lines: Down is not Right
  s.click(cards.get_by_role(Role::Option, "apple.txt"));
  REQUIRE(s.doc.focus == grid);
  REQUIRE_EQ(v->cursor, 0u);

  // Down: the card below; Up: back.
  s.key(platform::Key::Down);
  EXPECT_EQ(v->cursor, cols);
  EXPECT(v->selected(cols) && v->selection.count == 1);
  s.key(platform::Key::Up);
  EXPECT_EQ(v->cursor, 0u);
  EXPECT(v->selected(0) && v->selection.count == 1);

  // Shift+Down extends the selection from the anchor; Ctrl+Space toggles the cursor's card.
  s.key(platform::Key::Down, platform::ModShift);
  EXPECT_EQ(v->cursor, cols);
  EXPECT_EQ(v->selection.count, cols + 1);
  s.key(platform::Key::Space, mod);
  EXPECT(!v->selected(cols));
  EXPECT_EQ(v->selection.count, cols);
  s.key(platform::Key::Space, mod);
  EXPECT(v->selected(cols));

  // End and Home: the last and the first card.
  s.key(platform::Key::End);
  EXPECT_EQ(v->cursor, n - 1);
  s.key(platform::Key::Home);
  EXPECT_EQ(v->cursor, 0u);

  // A plain space types: "my f" finds "my file.txt", not "myfile.txt". (The screen, like a
  // browser, drops the text of a key a handler prevented.)
  s.type(cards.get_by_role(Role::Option, "apple.txt"), "my f");
  EXPECT_EQ(f.name_at(v->cursor), "my file.txt");
  s.ui.unmount();
}

// In a long grid, Page Down and Page Up move the cursor by whole lines, End and Home bring the
// cursor's card into view, and Ctrl+Shift+PageDown (Cmd+Shift+PageDown on macOS) is the window's:
// it moves the tab (#385).
TEST(files_ui_grid_page_keys_keep_the_cursor_in_view) {
  using ui::testing::Role;
  constexpr u32 n = 600;
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  Array<char> text;
  Array<Str> names;
  text.resize(n * 16);
  names.resize(n);
  for (u32 i = 0; i < n; i++) {
    char* name = text.data + 16 * i;
    names[i] = Str(name, (usize)snprintf(name, 16, "item%03u.txt", i));
  }
  Array<fs::Entry> entries;
  Fixture f;
  FolderView* v = grid_folder(f, entries, Slice<const Str>(names.data, names.len));
  Tab* first = f.m.tabs[0];
  Tab* second = heap_new<Tab>();  // an empty folder, for the tab keys
  f.m.tabs.push(second);
  second->view = heap_new<FolderView>();
  second->view->m = &f.m;
  second->view->tab = second;
  second->view->path.append("Other");
  second->view->phase = files::Phase::Done;
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  REQUIRE(f.view() == v);
  Element* grid = s.get_by_role(Role::ListBox, "Files");
  u32 cols = grid_columns(s.within(grid).get_by_role(Role::Option, "item000.txt"));
  REQUIRE(cols >= 2);
  s.click(s.within(grid).get_by_role(Role::Option, "item000.txt"));
  REQUIRE(s.doc.focus == grid);
  REQUIRE_EQ(v->cursor, 0u);

  // Page Down: whole lines down, in the same column, at least two; Page Up: back.
  s.key(platform::Key::PageDown);
  u32 page = v->cursor;
  EXPECT(page >= 2 * cols && page % cols == 0);
  EXPECT(card_in_view(s, grid, f.name_at(v->cursor)));
  s.key(platform::Key::PageUp);
  EXPECT_EQ(v->cursor, 0u);

  // End: the last card, in view; Home: the first, in view.
  s.key(platform::Key::End);
  EXPECT_EQ(v->cursor, n - 1);
  EXPECT(card_in_view(s, grid, f.name_at(v->cursor)));
  s.key(platform::Key::Home);
  EXPECT_EQ(v->cursor, 0u);
  EXPECT(card_in_view(s, grid, f.name_at(v->cursor)));

  // Ctrl+Shift+PageDown moves the tab; the cursor stays.
  s.key(platform::Key::PageDown, mod | platform::ModShift);
  EXPECT(f.m.tabs[1] == first);
  EXPECT_EQ(v->cursor, 0u);
  s.ui.unmount();
}

// The grid brings the cursor's card into view clear of its group's pinned heading (#385): End to
// the first card of the last group shows that card, not only its heading, and Page Up to a line
// above the viewport puts its cards below the pinned heading, not behind it.
TEST(files_ui_grid_reveals_cards_clear_of_the_pinned_heading) {
  using ui::testing::Role;
  constexpr u32 folders = 30;
  char text[folders][16];
  Str names[folders + 1];
  for (u32 i = 0; i < folders; i++) names[i] = Str(text[i], (usize)snprintf(text[i], sizeof text[i], "folder%02u", i));
  names[folders] = "notes.txt";
  Array<fs::Entry> entries;
  Fixture f;
  FolderView* v = grid_folder(f, entries, Slice<const Str>(names, folders + 1));
  for (u32 i = 0; i < folders; i++) entries[i].flags = fs::EntryDir;
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* grid = s.get_by_role(Role::ListBox, "Files");
  s.click(s.within(grid).get_by_role(Role::Option, "folder00"));
  REQUIRE(s.doc.focus == grid);
  REQUIRE(!card_in_view(s, grid, "notes.txt"));  // the Files group is below the viewport

  // End: the file's card shows under the Files heading.
  s.key(platform::Key::End);
  REQUIRE_EQ(v->cursor, folders);
  EXPECT(card_clear(s, grid, "notes.txt"));

  // Page Up: a line of folders above the viewport comes in below the pinned Folders heading.
  s.key(platform::Key::PageUp);
  REQUIRE(v->cursor < folders);
  EXPECT(card_clear(s, grid, f.name_at(v->cursor)));
  s.ui.unmount();
}

// Every navigation key brings the cursor's card into view, also when the cursor stays (#385): Home
// on the first card, Up on the first line and End on the last card, after the wheel scrolled them away.
TEST(files_ui_grid_keys_reveal_a_cursor_that_stays) {
  using ui::testing::Role;
  constexpr u32 n = 600;
  Array<char> text;
  Array<Str> names;
  text.resize(n * 16);
  names.resize(n);
  for (u32 i = 0; i < n; i++) {
    char* name = text.data + 16 * i;
    names[i] = Str(name, (usize)snprintf(name, 16, "item%03u.txt", i));
  }
  Array<fs::Entry> entries;
  Fixture f;
  FolderView* v = grid_folder(f, entries, Slice<const Str>(names.data, names.len));
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* grid = s.get_by_role(Role::ListBox, "Files");
  s.click(s.within(grid).get_by_role(Role::Option, "item000.txt"));
  REQUIRE(s.doc.focus == grid);
  REQUIRE_EQ(v->cursor, 0u);

  s.wheel(grid, {0, -20});
  REQUIRE(!card_in_view(s, grid, "item000.txt"));
  s.key(platform::Key::Home);
  EXPECT_EQ(v->cursor, 0u);
  EXPECT(card_in_view(s, grid, "item000.txt"));

  s.wheel(grid, {0, -20});
  REQUIRE(!card_in_view(s, grid, "item000.txt"));
  s.key(platform::Key::Up);
  EXPECT_EQ(v->cursor, 0u);
  EXPECT(card_in_view(s, grid, "item000.txt"));

  s.key(platform::Key::End);
  REQUIRE_EQ(v->cursor, n - 1);
  s.wheel(grid, {0, 20});
  REQUIRE(!card_in_view(s, grid, "item599.txt"));
  s.key(platform::Key::End);
  EXPECT_EQ(v->cursor, n - 1);
  EXPECT(card_in_view(s, grid, "item599.txt"));
  s.ui.unmount();
}

// Page Down and Page Up keep the cursor's column across a short line (#385): from the last column
// of the line above a folders line holding one card, Page Down lands in the last column of a
// line of files (not the first), and Page Up comes back to the same card.
TEST(files_ui_grid_page_keys_keep_the_column) {
  using ui::testing::Role;
  constexpr u32 folders = 61, n = folders + 60;
  char text[n][16];
  Str names[n];
  for (u32 i = 0; i < folders; i++) names[i] = Str(text[i], (usize)snprintf(text[i], sizeof text[i], "folder%02u", i));
  for (u32 i = folders; i < n; i++)
    names[i] = Str(text[i], (usize)snprintf(text[i], sizeof text[i], "file%02u.txt", i - folders));
  Array<fs::Entry> entries;
  Fixture f;
  FolderView* v = grid_folder(f, entries, Slice<const Str>(names, n));
  for (u32 i = 0; i < folders; i++) entries[i].flags = fs::EntryDir;
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* grid = s.get_by_role(Role::ListBox, "Files");
  u32 cols = grid_columns(s.within(grid).get_by_role(Role::Option, "folder00"));
  REQUIRE(cols >= 2 && (folders - 1) % cols == 0);  // card 60 is alone on the last folders line
  REQUIRE(n - folders >= 10 * cols);                 // room for a page of files
  s.click(s.within(grid).get_by_role(Role::Option, "folder00"));
  REQUIRE(s.doc.focus == grid);
  files::move_cursor(&f.m, folders - 2, false, false);  // the last column, a line above card 60
  s.act();
  REQUIRE_EQ(v->cursor, folders - 2);

  s.key(platform::Key::PageDown);
  EXPECT(v->cursor > folders);
  EXPECT_EQ((v->cursor - folders) % cols, cols - 1);
  EXPECT(card_in_view(s, grid, f.name_at(v->cursor)));
  s.key(platform::Key::PageUp);
  EXPECT_EQ(v->cursor, folders - 2);
  s.ui.unmount();
}

// A Space as the platform sends it (the key, then its text) with no typing in progress neither
// types nor scrolls (#385): the cursor stays on the last card instead of going to " report.txt".
TEST(files_ui_grid_space_starts_no_prefix) {
  using ui::testing::Role;
  constexpr u32 n = 600;
  Array<char> text;
  Array<Str> names;
  text.resize(n * 16);
  names.resize(n);
  for (u32 i = 0; i < n; i++) {
    char* name = text.data + 16 * i;
    names[i] = Str(name, (usize)snprintf(name, 16, "item%03u.txt", i));
  }
  names[0] = " report.txt";
  Array<fs::Entry> entries;
  Fixture f;
  FolderView* v = grid_folder(f, entries, Slice<const Str>(names.data, names.len));
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* grid = s.get_by_role(Role::ListBox, "Files");
  s.click(s.within(grid).get_by_role(Role::Option, "item001.txt"));
  REQUIRE(s.doc.focus == grid);
  s.key(platform::Key::End);
  REQUIRE_EQ(v->cursor, n - 1);

  f32 top = grid->scroll().y;
  s.rt.input({.kind = platform::EventKind::KeyDown, .key = platform::Key::Space});
  s.act();
  s.rt.input({.kind = platform::EventKind::Text, .codepoint = ' ', .text = " "});
  s.act();
  s.rt.input({.kind = platform::EventKind::KeyUp, .key = platform::Key::Space});
  s.act();
  EXPECT_EQ(v->cursor, n - 1);
  EXPECT_EQ(grid->scroll().y, top);
  s.ui.unmount();
}

// Typing selects by name in both views whatever the modifiers its text comes with, as in text fields
// (#385): AltGr+L on a Polish layout types "ł", which Windows reports with Ctrl and Alt held. The
// space Windows sends after Ctrl+Space (the toggle) does not type.
TEST(files_ui_typing_takes_text_with_modifiers) {
  using ui::testing::Role;
  const Str names[] = {"a.txt", "b.txt", "b b.txt", "\xC5\x82\xC3\xB3" "d\xC5\xBA.txt"};  // the last: "łódź.txt"
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  for (u32 grid = 0; grid < 2; grid++) {
    Array<fs::Entry> entries;
    Fixture f;
    FolderView* v = grid_folder(f, entries, Slice<const Str>(names, IW_COUNT(names)));
    if (!grid) f.m.settings.view = files::ViewMode::List;
    g_ui_model = &f.m;
    ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
    s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    g_ui_rt = &s.rt;
    s.mount(FilesPage);
    s.act();
    Element* list = grid ? s.get_by_role(Role::ListBox, "Files") : file_list(s);
    REQUIRE(list);
    s.click(grid ? s.within(list).get_by_role(Role::Option, "a.txt") : row_element(list, "a.txt"));
    REQUIRE(s.doc.focus == list);
    REQUIRE_EQ(v->cursor, 0u);
    auto text = [&](u32 cp, Str utf8, u8 mods) {
      s.rt.input({.kind = platform::EventKind::Text, .mods = mods, .codepoint = cp, .text = utf8});
      s.act();
    };

    text(0x142, "\xC5\x82", platform::ModCtrl | platform::ModAlt);  // AltGr+L
    EXPECT_EQ(v->cursor, 3u);

    f.host.clock += 2000000000ull;  // the typing timed out
    text('b', "b", 0);
    REQUIRE_EQ(v->cursor, 1u);
    s.rt.input({.kind = platform::EventKind::KeyDown, .mods = mod, .key = platform::Key::Space});
    s.act();
    text(' ', " ", mod);
    s.rt.input({.kind = platform::EventKind::KeyUp, .mods = mod, .key = platform::Key::Space});
    s.act();
    EXPECT_EQ(v->cursor, 1u);  // not "b b.txt"
    EXPECT(!v->selected(1));   // toggled off
    s.ui.unmount();
  }
}

// With no cursor too, Ctrl+Space and Ctrl+Shift+Space end the typing in both views (#385): "z", the
// toggle 0.8 s later, then "a" 0.4 s after it searches "a" (alpha.txt), not "z a".
TEST(files_ui_toggle_without_cursor_ends_the_typing) {
  const Str names[] = {"alpha.txt"};
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  const u8 toggles[] = {(u8)mod, (u8)(mod | platform::ModShift)};
  for (u32 grid = 0; grid < 2; grid++) {
    for (u8 mods : toggles) {
      Array<fs::Entry> entries;
      Fixture f;
      FolderView* v = grid_folder(f, entries, Slice<const Str>(names, IW_COUNT(names)));
      if (!grid) f.m.settings.view = files::ViewMode::List;
      g_ui_model = &f.m;
      ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
      s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
      g_ui_rt = &s.rt;
      s.mount(FilesPage);
      s.act();
      Element* list = grid ? s.get_by_role(ui::testing::Role::ListBox, "Files") : file_list(s);
      REQUIRE(list);
      s.focus(list);
      REQUIRE(s.doc.focus == list);
      REQUIRE_EQ(v->cursor, kNoRow);
      auto text = [&](u32 cp, Str utf8, u8 with) {
        s.rt.input({.kind = platform::EventKind::Text, .mods = with, .codepoint = cp, .text = utf8});
        s.act();
      };

      text('z', "z", 0);
      REQUIRE_EQ(v->cursor, kNoRow);
      f.host.clock += 800000000ull;
      s.rt.input({.kind = platform::EventKind::KeyDown, .mods = mods, .key = platform::Key::Space});
      s.act();
      text(' ', " ", mods);
      s.rt.input({.kind = platform::EventKind::KeyUp, .mods = mods, .key = platform::Key::Space});
      s.act();
      f.host.clock += 400000000ull;
      text('a', "a", 0);
      EXPECT_EQ(v->cursor, 0u);
      EXPECT(v->selected(0));
      s.ui.unmount();
    }
  }
}

// The header: a click sorts by its column (again: the other way), its right edge resizes it.
TEST(files_ui_header_sorts_and_resizes) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-header");
  const char* names[] = {"b.txt", "a.png", "c.md"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 4);
  EXPECT_EQ(find_attr(heads[0], "aria-sort")->value, Str("ascending"));
  EXPECT_EQ(f.rows().str(), "a.png b.txt c.md");
  s.click(heads[2]);  // Type
  EXPECT_EQ(f.view()->sort.by, fs::SortBy::Type);
  EXPECT_EQ(find_attr(heads[2], "aria-sort")->value, Str("ascending"));
  EXPECT_EQ(find_attr(heads[0], "aria-sort")->value, Str("none"));
  s.click(heads[2]);
  EXPECT(f.view()->sort.descending);
  EXPECT_EQ(find_attr(heads[2], "aria-sort")->value, Str("descending"));
  // The name column fills what the others leave. Dragging Type's edge 40 px right widens Type and
  // moves the edge with the pointer: Name keeps the width it showed (and saves it).
  f32 name_w = s.box(heads[0]).w();
  EXPECT(name_w > f.m.settings.widths[0]);
  Element* grip = s.get_by_role(Role::Separator, "Resize Type");
  REQUIRE(grip);
  f32 type_w = f.m.settings.widths[(u32)files::Column::Type];
  f32 grip_x = s.box(grip).x1;
  V2 at = {(s.box(grip).x0 + s.box(grip).x1) * 0.5f, (s.box(grip).y0 + s.box(grip).y1) * 0.5f};
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 40, at.y});
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = {at.x + 40, at.y}});
  s.act();
  EXPECT_EQ(f.m.settings.widths[(u32)files::Column::Type], type_w + 40);
  EXPECT_EQ(s.box(heads[2]).w(), type_w + 40);
  EXPECT_EQ(s.box(heads[0]).w(), name_w);
  EXPECT_EQ(f.m.settings.widths[0], name_w);
  EXPECT_EQ(s.box(s.get_by_role(Role::Separator, "Resize Type")).x1, grip_x + 40);
  EXPECT(f.view()->sort.descending);  // releasing the edge did not sort
  s.ui.unmount();
}

// The width limits agree: a saved width shows as saved, a drag shows what is saved.
TEST(files_ui_column_widths_agree) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-widths");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_file(d.at("settings.txt"), "columns=320,150,48,90\n"));
  files::SavedState saved;
  REQUIRE(files::settings_load(d.at("settings.txt"), &saved));
  for (u32 c = 0; c < (u32)files::Column::Count; c++) f.m.settings.widths[c] = saved.settings.widths[c];
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  // Wide enough for Type to reach kColumnMax inside the list's visible right edge.
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {3000, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE_EQ(heads.len, 4);
  f32 type_w = f.m.settings.widths[(u32)files::Column::Type];
  EXPECT_EQ(type_w, files::kColumnMin[(u32)files::Column::Type]);
  EXPECT_EQ(s.box(heads[2]).w(), type_w);
  // Far past the maximum: the header shows what the settings keep.
  Element* grip = s.get_by_role(Role::Separator, "Resize Type");
  REQUIRE(grip);
  V2 at = {(s.box(grip).x0 + s.box(grip).x1) * 0.5f, (s.box(grip).y0 + s.box(grip).y1) * 0.5f};
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 1300, at.y});
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = {at.x + 1300, at.y}});
  s.act();
  EXPECT_EQ(f.m.settings.widths[(u32)files::Column::Type], files::kColumnMax);
  EXPECT_EQ(s.box(heads[2]).w(), files::kColumnMax);
  s.ui.unmount();
}

static V2 center_of(ui::testing::Screen& s, Element* el) {
  Rect r = s.box(el);
  return {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
}

static String tab_order(Model* m) {
  String o;
  for (files::Tab* t : m->tabs) {
    if (o.len()) o.append(' ');
    o.append(files::tab_title(t));
  }
  return o;
}

// The tabs are the window's title bar: they take input (a click activates, a middle click closes, a
// drag reorders), the bar's empty space moves the window and the window buttons are the bar's.
TEST(files_ui_tabs_in_the_title_bar) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-tabs");
  const char* names[] = {"one/", "two/", "three/"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.at("one"));
  files::tab_open(&f.m, d.at("two"));
  files::tab_open(&f.m, d.at("three"));
  REQUIRE(wait_for([&] {
    for (files::Tab* t : f.m.tabs)
      if (!t->view || t->pending) return false;
    return true;
  }));
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  using platform::HitArea;
  using ui::testing::Role;
  Array<Element*> tabs = s.get_all_by_role(Role::Tab);
  REQUIRE_EQ(tabs.len, 3);
  EXPECT_EQ(f.m.active, 2);
  EXPECT_EQ(find_attr(tabs[2], "aria-selected")->value, Str("true"));

  // The areas the window answers the system with.
  Element* close = s.get_by_role(Role::Button, "Close");
  REQUIRE(close);
  EXPECT(s.hit_area(center_of(s, close)) == HitArea::Close);
  EXPECT(s.hit_area(center_of(s, s.get_by_role(Role::Button, "Maximize"))) == HitArea::Maximize);
  EXPECT(s.hit_area(center_of(s, tabs[0])) == HitArea::Client);
  EXPECT(s.hit_area(center_of(s, s.get_by_role(Role::Button, "New tab"))) == HitArea::Client);
  Element* theme = s.get_by_role(Role::Button, "Theme");
  REQUIRE(theme);
  EXPECT(s.hit_area(center_of(s, theme)) == HitArea::Client);
  EXPECT(s.hit_area(center_of(s, s.get_by_test_id("titlebar-gap"))) == HitArea::Caption);
  EXPECT(s.hit_area({s.box(tabs[0]).x0 + 4, 2}) == HitArea::Caption);  // above the tabs
  EXPECT(s.hit_area(center_of(s, file_list(s))) == HitArea::Client);
  // The tabs and titlebar gap sit before the Theme button, which leaves the window buttons their room.
  EXPECT(s.box(s.get_by_test_id("titlebar-gap")).x1 <= s.box(theme).x0);
  EXPECT(s.box(theme).x1 <= s.box(s.get_by_role(Role::Button, "Minimize")).x0);

  // A click activates a tab.
  s.click(tabs[0]);
  EXPECT_EQ(f.m.active, 0);
  // A drag past the next tab's middle moves it there; it stays the active one and settles in its slot.
  f32 slot0 = s.box(tabs[0]).x0, slot1 = s.box(tabs[1]).x0, pitch = slot1 - slot0;
  s.drag(tabs[0], {pitch * 0.8f, 0});
  EXPECT_EQ(tab_order(&f.m).str(), "two one three");
  EXPECT_EQ(f.m.active, 1);
  s.advance(300);
  tabs = s.get_all_by_role(Role::Tab);
  EXPECT_EQ(ui::testing::text_content(tabs[1]).str(), "one");
  EXPECT_NEAR(s.box(tabs[1]).x0, slot1, 0.5);
  EXPECT_NEAR(s.box(tabs[0]).x0, slot0, 0.5);
  // Not past its middle: it slides back.
  s.drag(tabs[1], {pitch * 0.3f, 0});
  EXPECT_EQ(tab_order(&f.m).str(), "two one three");
  s.advance(300);
  EXPECT_NEAR(s.box(tabs[1]).x0, slot1, 0.5);
  // Escape during a drag puts the tab back where it was.
  V2 at = center_of(s, tabs[1]);
  s.pointer_down(at);
  s.pointer_move({at.x + pitch * 0.5f, at.y});
  s.pointer_move({at.x + pitch * 1.1f, at.y});
  EXPECT_EQ(tab_order(&f.m).str(), "two three one");
  s.key(platform::Key::Escape);
  s.pointer_up({at.x + pitch * 1.1f, at.y});
  EXPECT_EQ(tab_order(&f.m).str(), "two one three");
  // Ctrl+Shift+PageUp / PageDown move the active tab.
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::PageUp, mod | platform::ModShift);
  EXPECT_EQ(tab_order(&f.m).str(), "one two three");
  EXPECT_EQ(f.m.active, 0);
  s.key(platform::Key::PageUp, mod | platform::ModShift);  // already first
  EXPECT_EQ(tab_order(&f.m).str(), "one two three");
  // A middle click closes a tab; the close button too (the last tab has none).
  tabs = s.get_all_by_role(Role::Tab);
  s.press(tabs[2], platform::MouseButton::Middle);
  EXPECT_EQ(tab_order(&f.m).str(), "one two");
  s.click(s.get_all_by_role(Role::Button, "Close tab")[0]);
  EXPECT_EQ(tab_order(&f.m).str(), "two");
  EXPECT_EQ(s.query_all_by_role(Role::Button, "Close tab").len, 0);

  // The system's title bar: the tabs in a row of the app's, no window buttons, no areas.
  s.window_frame({.title_bar = platform::TitleBar::System, .active = true});
  EXPECT_EQ(s.get_all_by_role(Role::Tab).len, 1);
  EXPECT(s.query_by_role(Role::Button, "Close") == nullptr);
  EXPECT(s.hit_area(center_of(s, s.get_by_test_id("titlebar-gap"))) == HitArea::Client);
  s.ui.unmount();
}

// More tabs than the bar holds: they narrow to their minimum, then the strip scrolls (the wheel
// scrolls it sideways) and the active tab stays in view; the new tab button and the caption gap stay
// beside it, clear of the window buttons. A right click on a tab opens the tab menu.
TEST(files_ui_tab_strip_overflow_and_menu) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-tab-strip");
  const char* names[] = {"one/", "two/"};
  make_files(d, names, IW_COUNT(names));
  for (u32 i = 0; i < 20; i++) files::tab_open(&f.m, i % 2 ? d.at("two") : d.at("one"));
  REQUIRE(wait_for([&] {
    for (files::Tab* t : f.m.tabs)
      if (!t->view || t->pending) return false;
    return true;
  }));
  REQUIRE_EQ(f.m.tabs.len, 20);
  EXPECT_EQ(f.m.active, 19);
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  using platform::HitArea;
  using ui::testing::Role;
  Element* strip = s.get_by_role(Role::TabList);
  REQUIRE(strip);
  Array<Element*> tabs = s.get_all_by_role(Role::Tab);
  REQUIRE_EQ(tabs.len, 20);
  Rect sb = s.box(strip);
  auto shown = [&](Element* t) {
    Rect r = s.box(t);
    return r.x0 >= sb.x0 - 0.5f && r.x1 <= sb.x1 + 0.5f;
  };
  // At their minimum width, the strip scrolled to the active (last) tab, the first out of view.
  for (Element* t : tabs) EXPECT_NEAR(s.box(t).w(), 96, 0.5);
  EXPECT(shown(tabs[19]));
  EXPECT(!shown(tabs[0]));
  EXPECT(strip->scroll().x > 0);
  // The new tab button, then the caption gap, then the window buttons.
  Element* add = s.get_by_role(Role::Button, "New tab");
  Element* gap = s.get_by_test_id("titlebar-gap");
  EXPECT(sb.x1 <= s.box(add).x0 + 0.5f);
  EXPECT(s.box(add).x1 <= s.box(gap).x0 + 0.5f);
  EXPECT(s.box(gap).w() >= 48 - 0.5f);
  EXPECT(s.box(gap).x1 <= s.box(s.get_by_role(Role::Button, "Minimize")).x0 + 0.5f);
  EXPECT(s.hit_area(center_of(s, gap)) == HitArea::Caption);
  EXPECT(s.hit_area(center_of(s, tabs[19])) == HitArea::Client);

  // The wheel scrolls the strip sideways (up: towards the start); the active tab stays.
  f32 x = strip->scroll().x;
  s.wheel(tabs[19], {0, 1});
  EXPECT(strip->scroll().x < x);
  for (u32 i = 0; i < 100; i++) s.wheel(strip, {0, 1});
  EXPECT_NEAR(strip->scroll().x, 0, 0.01);
  EXPECT(shown(tabs[0]));
  EXPECT_EQ(f.m.active, 19);
  // A tab coming up scrolls into view: Ctrl+1 the first, Ctrl+9 the last.
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::Num1, mod);
  EXPECT_EQ(f.m.active, 0);
  s.key(platform::Key::Num9, mod);
  EXPECT(shown(tabs[19]));
  EXPECT(!shown(tabs[0]));

  // The tab menu. Close the tabs to the right of a shown one: it becomes the active one.
  u32 k = 0;
  while (k < 20 && !shown(tabs[k])) k++;
  REQUIRE(k > 0 && k < 19);
  s.press(tabs[k], platform::MouseButton::Right);
  Element* menu = s.get_by_test_id("context-menu");
  REQUIRE(menu);
  s.click(s.within(menu).get_by_role(Role::MenuItem, "Close tabs to the right", ui::testing::Match::Substring));
  EXPECT(s.query_by_test_id("context-menu") == nullptr);
  EXPECT_EQ(f.m.tabs.len, k + 1);
  EXPECT_EQ(f.m.active, k);
  tabs = s.get_all_by_role(Role::Tab);
  REQUIRE_EQ(tabs.len, k + 1);
  EXPECT(shown(tabs[k]));
  // Close the others: one tab, the one under the pointer, unfiltered and active.
  files::Tab* keep = f.m.tabs[k - 1];
  s.press(tabs[k - 1], platform::MouseButton::Right);
  s.click(s.within(s.get_by_test_id("context-menu")).get_by_role(Role::MenuItem, "Close other tabs",
                                                                  ui::testing::Match::Substring));
  REQUIRE_EQ(f.m.tabs.len, 1);
  EXPECT(f.m.tabs[0] == keep);
  EXPECT_EQ(f.m.active, 0);
  EXPECT_NEAR(strip->scroll().x, 0, 0.01);
  // With one tab the close items are disabled; duplicate opens a copy after it, active.
  tabs = s.get_all_by_role(Role::Tab);
  s.press(tabs[0], platform::MouseButton::Right);
  menu = s.get_by_test_id("context-menu");
  REQUIRE(menu);
  Array<Element*> closing = s.within(menu).get_all_by_role(Role::MenuItem, "Close", ui::testing::Match::Substring);
  EXPECT_EQ(closing.len, 3);
  for (Element* it : closing) {
    const Attr* a = find_attr(it, "aria-disabled");
    EXPECT(a && a->value == "true");
  }
  s.click(s.within(menu).get_by_role(Role::MenuItem, "Duplicate tab", ui::testing::Match::Substring));
  REQUIRE_EQ(f.m.tabs.len, 2);
  EXPECT_EQ(f.m.active, 1);
  EXPECT(f.m.tabs[0] == keep);
  EXPECT(files::tab_path(f.m.tabs[1]) == files::tab_path(keep));
  s.ui.unmount();
}

// A tab's title is its folder's name: a refresh replaces the folder's view (and frees its path),
// the tab bar's retained props keep their own copy.
TEST(files_ui_tab_title_survives_refresh) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-tab-refresh");
  const char* names[] = {"same/", "same/a.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.at("same"));
  files::tab_open(&f.m, d.at("same"), false);
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  for (u32 i = 0; i < 3; i++) {
    u32 old = f.view()->id;
    files::refresh(&f.m);
    REQUIRE(wait_for([&] { return f.listed() && f.view()->id != old; }));
    s.act();
    Array<Element*> tabs = s.get_all_by_role(Role::Tab);
    REQUIRE_EQ(tabs.len, 2);
    EXPECT_EQ(ui::testing::text_content(tabs[0]).str(), "same");
  }
  s.ui.unmount();
}

// The benchmark keeps tab ids across the frames it pumps: a tab closed meanwhile ends it.
TEST(files_tab_ids_across_pumps) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-tab-ids");
  const char* names[] = {"one/", "two/"};
  make_files(d, names, IW_COUNT(names));
  u32 a = files::tab_open(&f.m, d.at("one"))->id;
  u32 b = files::tab_open(&f.m, d.at("two"))->id;
  REQUIRE(wait_for([&] { return files::tab_state(&f.m, b) == files::TabState::Listed; }));
  EXPECT_EQ(f.m.active, 1);
  EXPECT(files::tab_switch_pair(&f.m, a, b));
  EXPECT_EQ(f.m.active, 0);
  EXPECT(files::tab_switch_pair(&f.m, a, b));
  EXPECT_EQ(f.m.active, 1);
  // A frame closed b (Ctrl+W): no switch, and the wait ends.
  files::tab_close(&f.m, 1);
  EXPECT(!files::tab_switch_pair(&f.m, a, b));
  EXPECT_EQ(f.m.active, 0);
  EXPECT(files::tab_state(&f.m, b) == files::TabState::Gone);
}

// The benchmark's tab switches on its own loop (a test clock and pump): a complete run, and the runs
// that measure nothing or stop, each with its status (never an empty "done").
struct BenchLoop {
  Fixture* f;
  u64 clock = 0;
  u64 frame_ns = 2'000'000;        // test time per frame
  u64 wait_ns = 1;                 // test time per wait: a real clock moves across one (#386)
  u32 alive_calls = 0, frames = 0;
  bool pump = true;                // false: the listing results never arrive
  u32 die_after = 0;               // alive() returns false once this many frames ran (0: never)
  u32 alive_limit = 0;             // alive() returns false after this many calls (0: never)
  u32 close_at = 0;                // the frame that closes the last tab (the bench's)
  CaseWatchdog* dog = nullptr;     // optional: alive() returns false once it expired
  // A completion that never comes ends in a timeout, never a hang: past this many waits the clock
  // jumps beyond any timeout.
  u32 idles = 0, max_idles = 1'000'000;
  void waited() {
    if (++idles > max_idles) clock += 1'000'000'000'000'000ull;
  }
  files::TabBenchLoop loop() {
    return {.alive =
                [this] {
                  if (pump) test_fs::pump();
                  alive_calls++;
                  return (!die_after || frames < die_after) && (!alive_limit || alive_calls <= alive_limit) &&
                         (!dog || dog->running());
                },
            .frame =
                [this] {
                  clock += frame_ns;
                  if (++frames == close_at) files::tab_close(&f->m, f->m.tabs.len - 1);
                },
            // Waiting for the listing takes real time (the workers), and wait_ns of test time.
            .idle =
                [this] {
                  if (pump) test_fs::yield();
                  clock += wait_ns;
                  waited();
                },
            .now = [this] { return clock; }};
  }
};

TEST(files_tab_switch_bench_status) {
  ArenaScope scope(scratch());
  TempDir d("files-tab-bench");
  const char* names[] = {"one/", "one/a.txt", "two/"};
  make_files(d, names, IW_COUNT(names));
  {  // No tab: nothing measured.
    Fixture f;
    BenchLoop l{&f};
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, l.loop(), &s) == files::TabBench::Missing);
    EXPECT_EQ(s.len, 0);
  }
  {  // Complete: at 2 ms a switch, 1.2 s of them (600, more than 40), each a switch and its frame
     // on the test clock.
    Fixture f;
    files::tab_open(&f.m, d.at("one"));
    BenchLoop l{&f};
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, l.loop(), &s) == files::TabBench::Done);
    EXPECT_EQ(s.len, 600);
    EXPECT_EQ(f.m.tabs.len, 2);
    for (f64 ms : s) EXPECT_NEAR(ms, 2.0, 1e-9);
  }
  {  // A shorter minimum: the count bounds it, 40 switches (80 ms).
    Fixture f;
    files::tab_open(&f.m, d.at("one"));
    BenchLoop l{&f};
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, l.loop(), &s, nullptr, {.min_ns = 50'000'000ull}) == files::TabBench::Done);
    EXPECT_EQ(s.len, 40);
  }
  {  // The folder is not there: a failure, not a run on an error page.
    Fixture f;
    files::tab_open(&f.m, d.at("one/missing"));
    BenchLoop l{&f};
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, l.loop(), &s) == files::TabBench::Failed);
    EXPECT_EQ(s.len, 0);
    EXPECT_EQ(l.frames, 0);
  }
  {  // The first tab's listing never ends, the second's does: a timeout, no frame sampled.
    Fixture f;
    u32 first = files::tab_open(&f.m, d.at("one"))->id;
    BenchLoop l{&f};
    files::TabBenchLoop loop = l.loop();
    BenchLoop* lp = &l;
    Fixture* fp = &f;
    loop.idle = [lp, fp, first] {
      test_fs::yield();
      // Still listing, as far as the bench sees (its results came: the second tab's did too).
      if (files::Tab* t = files::find_tab(&fp->m, first))
        if (t->view) t->view->phase = files::Phase::Listing;
      // The time runs out only once the second tab is listed (until then a wait moves the clock 1 ns).
      bool listed = fp->m.tabs.len == 2 && files::tab_state(&fp->m, fp->m.tabs[1]->id) == files::TabState::Listed;
      lp->clock += listed ? 1'000'000 : lp->wait_ns;
      lp->waited();
    };
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, loop, &s, nullptr, {.timeout_ns = 200'000'000ull}) == files::TabBench::Timeout);
    EXPECT_EQ(s.len, 0);
    EXPECT_EQ(l.frames, 0);
    EXPECT(files::tab_state(&f.m, f.m.tabs[1]->id) == files::TabState::Listed);
    EXPECT(l.idles < l.max_idles);
  }
  {  // The first tab (not the one the bench opened) closes while they list.
    Fixture f;
    u32 first = files::tab_open(&f.m, d.at("one"))->id;
    BenchLoop l{&f};
    l.pump = false;
    files::TabBenchLoop loop = l.loop();
    Fixture* fp = &f;
    BenchLoop* lp = &l;
    loop.idle = [fp, lp, first] {
      u32 i = files::tab_index_of(&fp->m, first);
      if (i < fp->m.tabs.len) files::tab_close(&fp->m, i);
      lp->waited();
    };
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, loop, &s) == files::TabBench::Closed);
    EXPECT_EQ(s.len, 0);
  }
  {  // A frame closes the second tab during the switches.
    Fixture f;
    files::tab_open(&f.m, d.at("one"));
    BenchLoop l{&f};
    l.close_at = 6;  // the frame after listing, the warm-up, then samples: the 4th switch's frame
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, l.loop(), &s) == files::TabBench::Closed);
    EXPECT_EQ(s.len, 3);
  }
  {  // The last switch's frame closes it: that sample does not count, the run is not done.
    Fixture f;
    files::tab_open(&f.m, d.at("one"));
    BenchLoop l{&f};
    l.close_at = 602;  // the frame after listing, the warm-up, then the 600th switch's frame
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, l.loop(), &s) == files::TabBench::Closed);
    EXPECT_EQ(s.len, 599);
  }
  {  // The window closes during the switches.
    Fixture f;
    files::tab_open(&f.m, d.at("one"));
    BenchLoop l{&f};
    l.die_after = 11;  // the frame once both listed, then ten switches
    Array<f64> s;
    EXPECT(files::tab_switch_bench(&f.m, l.loop(), &s) == files::TabBench::Interrupted);
    EXPECT_EQ(s.len, 9);
  }
}

// A clock that stands still never reaches the timeout or the minimum time, and one that barely moves
// needs over a billion switches for it: the run stops with its own status long before (#386). alive()
// returns false after 100,000 calls, so the test ends either way. One watchdog bounds the whole
// case's waits for the listings: a wait it ends moves no clock, and the run stops at the next alive().
TEST(files_tab_switch_bench_stopped_clock) {
  ArenaScope scope(scratch());
  TempDir d("files-tab-bench-clock");
  const char* names[] = {"one/", "one/a.txt"};
  make_files(d, names, IW_COUNT(names));
  CaseWatchdog dog;
  {  // The listings never arrive, and the clock stands still while the bench waits for them.
    Fixture f;
    files::tab_open(&f.m, d.at("one"));
    BenchLoop l{&f};
    l.pump = false;
    l.wait_ns = 0;
    l.alive_limit = 100'000;
    l.dog = &dog;
    Array<f64> s;
    Str st = files::tab_bench_name(files::tab_switch_bench(&f.m, l.loop(), &s));
    EXPECTF(st == "clock-stalled", "%.*s after %u calls", (int)st.len(), st.ptr, l.alive_calls);
    EXPECT(l.alive_calls < 2'000);
    EXPECT_EQ(s.len, 0);
  }
  // Both tabs listed (the bench's one wait runs until they are, so the switches need no pump), then
  // frames that take no time at all, or 1 ns.
  const u64 frame_steps[] = {0, 1};
  for (u64 frame_ns : frame_steps) {
    Fixture f;
    files::tab_open(&f.m, d.at("one"));
    REQUIRE(f.wait_listed());
    BenchLoop l{&f};
    l.pump = false;
    l.frame_ns = frame_ns;
    l.alive_limit = 100'000;
    l.dog = &dog;
    files::TabBenchLoop loop = l.loop();
    BenchLoop* lp = &l;
    Model* m = &f.m;
    loop.idle = [lp, m] {
      bool listed = lp->dog->wait([m] {
        return m->tabs.len == 2 && files::tab_state(m, m->tabs[0]->id) == files::TabState::Listed &&
               files::tab_state(m, m->tabs[1]->id) == files::TabState::Listed;
      });
      if (listed) lp->clock += lp->wait_ns;
    };
    Array<f64> s;
    Str st = files::tab_bench_name(files::tab_switch_bench(&f.m, loop, &s));
    if (!frame_ns) {
      EXPECTF(st == "clock-stalled", "%.*s after %u switches", (int)st.len(), st.ptr, s.len);
      EXPECT(s.len < 1'000);
    } else {
      // The cap: 10,000 switches, far past a real run (about 170 frames in 1.2 s), back on the first tab.
      EXPECTF(st == "switch-cap", "%.*s after %u switches", (int)st.len(), st.ptr, s.len);
      EXPECT_EQ(s.len, 10'000);
      EXPECT_EQ(f.m.active, 0);
    }
    EXPECT(l.alive_calls < 20'000);
  }
}

// Ctrl+Shift+PageUp / PageDown with a file row focused move the tab: the selection stays, and the
// move renders no file cell again (the views are as they were). Plain paging still pages.
TEST(files_ui_tab_move_keys_leave_the_list) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-tab-keys");
  char name[64];
  for (u32 i = 0; i < 200; i++) {
    snprintf(name, sizeof name, "item%03u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "x"));
  }
  files::tab_open(&f.m, d.str());
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  s.click(row_element(list, "item003.txt"));
  EXPECT(s.doc.focus == list);
  files::Tab* second = f.m.tabs[1];
  REQUIRE_EQ(f.m.active, 1);
  u32 rows = f.m.rows_seq, marks = f.m.marks_seq;
  u64 cells = files::g_cell_renders;
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::PageUp, mod | platform::ModShift);
  EXPECT(f.m.tabs[0] == second);
  EXPECT_EQ(f.m.active, 0);
  EXPECT_EQ(f.view()->cursor, f.row_of("item003.txt"));
  EXPECT_EQ(f.view()->selection.count, 1);
  EXPECT(f.selected("item003.txt"));
  EXPECT_EQ(files::g_cell_renders - cells, 0);
  EXPECT_EQ(f.m.rows_seq, rows);
  EXPECT_EQ(f.m.marks_seq, marks);
  s.key(platform::Key::PageDown, mod | platform::ModShift);
  EXPECT(f.m.tabs[1] == second);
  EXPECT(f.selected("item003.txt"));
  EXPECT_EQ(files::g_cell_renders - cells, 0);
  // PageDown alone pages the list.
  s.key(platform::Key::PageDown);
  EXPECT(f.view()->cursor > f.row_of("item003.txt") + 5);
  s.ui.unmount();
}

// The tab menu: a keyboard way in (the focused active tab, Shift+F10 or the menu key), its items on
// the keyboard, Escape gives the focus back; the menu of a tab that closes (Ctrl+W) goes with it.
// A keyboard move past the strip's edge keeps the tab in view.
TEST(files_ui_tab_menu_keyboard_and_edges) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-tab-menu-keys");
  const char* names[] = {"one/", "two/"};
  make_files(d, names, IW_COUNT(names));
  for (u32 i = 0; i < 20; i++) files::tab_open(&f.m, i % 2 ? d.at("two") : d.at("one"));
  REQUIRE(wait_for([&] {
    for (files::Tab* t : f.m.tabs)
      if (!t->view || t->pending) return false;
    return true;
  }));
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  using ui::testing::Match;
  using ui::testing::Role;
  Element* strip = s.get_by_role(Role::TabList);
  REQUIRE(strip);
  Rect sb = s.box(strip);
  auto shown = [&](Element* t) {
    Rect r = s.box(t);
    return r.x0 >= sb.x0 - 0.5f && r.x1 <= sb.x1 + 0.5f;
  };

  // Ctrl+Shift+PageDown on the last tab in view: it moves out past the edge, the strip follows.
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::Num1, mod);
  Array<Element*> tabs = s.get_all_by_role(Role::Tab);
  u32 k = 0;
  while (k + 1 < 20 && shown(tabs[k + 1])) k++;
  REQUIRE(k > 0 && k < 19);
  s.click(tabs[k]);
  EXPECT_EQ(f.m.active, k);
  f32 x = strip->scroll().x;
  s.key(platform::Key::PageDown, mod | platform::ModShift);
  EXPECT_EQ(f.m.active, k + 1);
  tabs = s.get_all_by_role(Role::Tab);
  EXPECT(find_attr(tabs[k + 1], "data-active") != nullptr);
  EXPECT(shown(tabs[k + 1]));
  EXPECT(strip->scroll().x > x);

  // The active tab takes the focus; Shift+F10 opens its menu; Down, Down, Enter: Duplicate tab.
  Element* active = tabs[k + 1];
  EXPECT_EQ(active->tab_index, 0);
  EXPECT_EQ(tabs[k]->tab_index, -2);
  s.focus(active);
  EXPECT(s.doc.focus == active);
  s.key(platform::Key::F10, platform::ModShift);
  Element* menu = s.get_by_test_id("context-menu");
  REQUIRE(menu);
  EXPECT(s.within(menu).query_by_role(Role::MenuItem, "Duplicate tab", Match::Substring) != nullptr);
  s.key(platform::Key::Down);
  s.key(platform::Key::Down);
  s.key(platform::Key::Enter);
  EXPECT(s.query_by_test_id("context-menu") == nullptr);
  EXPECT_EQ(f.m.tabs.len, 21);
  EXPECT_EQ(f.m.active, k + 2);
  // The menu key on the (new) active tab; Escape closes the menu, the focus goes back to the tab.
  tabs = s.get_all_by_role(Role::Tab);
  active = tabs[k + 2];
  s.focus(active);
  s.key(platform::Key::Menu);
  REQUIRE(s.query_by_test_id("context-menu") != nullptr);
  s.key(platform::Key::Escape);
  EXPECT(s.query_by_test_id("context-menu") == nullptr);
  EXPECT(s.doc.focus == active);

  // A tab's menu open, the window's keys wait as under a dialog: Ctrl+W leaves the tab and its
  // menu. Its tab closing takes the menu with it (no folder menu in its place).
  s.press(active, platform::MouseButton::Right);
  REQUIRE(s.query_by_test_id("context-menu") != nullptr);
  EXPECT(f.m.menu.tab_id == f.m.tabs[k + 2]->id);
  s.key(platform::Key::W, mod);
  EXPECT_EQ(f.m.tabs.len, 21);
  REQUIRE(s.query_by_test_id("context-menu") != nullptr);
  files::tab_close(&f.m, k + 2);
  s.act();
  EXPECT_EQ(f.m.tabs.len, 20);
  EXPECT(!f.m.menu.open);
  EXPECT(s.query_by_test_id("context-menu") == nullptr);
  s.ui.unmount();
}

// Ctrl+Tab while a tab has the focus: the focus moves to the tab shown, so its menu (Shift+F10)
// acts on it. A focused list keeps the focus across Ctrl+Tab.
TEST(files_ui_tab_focus_follows_activation) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-tab-focus");
  const char* names[] = {"one/", "two/", "three/"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.at("one"));
  files::tab_open(&f.m, d.at("two"));
  files::tab_open(&f.m, d.at("three"));
  REQUIRE(wait_for([&] {
    for (files::Tab* t : f.m.tabs)
      if (!t->view || t->pending) return false;
    return true;
  }));
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  using ui::testing::Match;
  using ui::testing::Role;
  Element* strip = s.get_by_role(Role::TabList);
  REQUIRE(strip);
  auto in_strip = [&](Element* el) {
    for (; el; el = el->parent)
      if (el == strip) return true;
    return false;
  };

  // The list has the focus: Ctrl+Tab keeps it there.
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::Num1, mod);
  REQUIRE(s.doc.focus && !in_strip(s.doc.focus));
  s.key(platform::Key::Tab, mod);
  EXPECT_EQ(f.m.active, 1);
  EXPECT(s.doc.focus && !in_strip(s.doc.focus));

  // Tab A focused, Ctrl+Tab to B, Shift+F10, Close other tabs: B stays.
  s.key(platform::Key::Num1, mod);
  Array<Element*> tabs = s.get_all_by_role(Role::Tab);
  s.focus(tabs[0]);
  REQUIRE(s.doc.focus == tabs[0]);
  s.key(platform::Key::Tab, mod);
  REQUIRE_EQ(f.m.active, 1);
  u32 b = f.m.tabs[1]->id;
  tabs = s.get_all_by_role(Role::Tab);
  EXPECT(s.doc.focus == tabs[1]);
  s.key(platform::Key::F10, platform::ModShift);
  Element* menu = s.get_by_test_id("context-menu");
  REQUIRE(menu);
  Element* others = s.within(menu).query_by_role(Role::MenuItem, "Close other tabs", Match::Substring);
  REQUIRE(others);
  s.click(others);
  REQUIRE_EQ(f.m.tabs.len, 1);
  EXPECT_EQ(f.m.tabs[0]->id, b);
  s.ui.unmount();
}

TEST(files_ui_clicks_keys_and_rename) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-keys");
  const char* names[] = {"docs/", "docs/inside.txt", "apple.txt", "banana.txt", "cherry.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  EXPECT(s.doc.focus == list);  // the list has the keyboard at the start
  // The app owns the selection (row_state) and it takes several rows: the grid says so.
  const Attr* multi = find_attr(s.get_by_role(ui::testing::Role::Grid, "Files"), "aria-multiselectable");
  EXPECT(multi && multi->value == Str("true"));

  // A click selects; Shift+Down extends; the rows show it.
  s.click(row_element(list, "apple.txt"));
  EXPECT(f.selected("apple.txt"));
  s.key(platform::Key::Down, platform::ModShift);
  EXPECT(f.selected("banana.txt"));
  EXPECT_EQ(f.view()->selection.count, 2);
  Element* banana = row_element(list, "banana.txt");
  EXPECT(banana && find_attr(banana, "data-state") && find_attr(banana, "data-cursor"));
  EXPECT(banana && find_attr(banana, "aria-selected")->value == Str("true"));
  EXPECT(!find_attr(row_element(list, "cherry.txt"), "data-state"));
  EXPECT(find(ui::testing::text_content(s.get_by_test_id("status-bar")).str(), "2 selected") >= 0);

  // Typing selects by name.
  Event text{.type = EventType::Text, .target = list, .text = "c"};
  s.dispatch(text);
  s.act();
  EXPECT_EQ(f.name_at(f.view()->cursor), "cherry.txt");

  // F2: an input in the row, the name without its extension selected; typing replaces it.
  s.key(platform::Key::F2);
  Element* input = s.get_by_test_id("rename-input");
  REQUIRE(input);
  EXPECT(s.doc.focus == input);
  ui::TextFieldState st = ui::text_field_state(&s.rt.text_input, input);
  EXPECT_EQ(st.selection_start, 0);
  EXPECT_EQ(st.selection_end, 6);  // "cherry"
  for (char c : Str("plum")) {
    char buf[2] = {c, 0};
    platform::Event e{.kind = platform::EventKind::Text, .codepoint = (u32)c, .text = Str(buf, 1)};
    s.rt.input(e);
  }
  s.act();
  EXPECT_EQ(f.m.rename.text.str(), "plum.txt");
  s.key(platform::Key::Enter);
  EXPECT(!f.m.rename.active);
  EXPECT(wait_for([&] { return f.row_of("plum.txt") != kNoRow; }));
  s.act();
  EXPECT(exists(d.at("plum.txt")));
  EXPECT(s.doc.focus == list);

  // Enter on a folder goes in; Backspace comes back up with the cursor on it.
  s.click(row_element(list, "docs"));
  s.key(platform::Key::Enter);
  EXPECT(f.wait_listed());
  s.act();
  EXPECT_EQ(f.view()->path.str(), d.at("docs"));
  EXPECT(row_element(list, "inside.txt") != nullptr);
  s.key(platform::Key::Backspace);
  EXPECT(f.wait_listed());
  s.act();
  EXPECT_EQ(f.view()->path.str(), d.str());
  EXPECT_EQ(f.name_at(f.view()->cursor), "docs");
  // Alt+Left: back into docs.
  s.key(platform::Key::Left, platform::ModAlt);
  EXPECT(f.wait_listed());
  s.act();
  EXPECT_EQ(f.view()->path.str(), d.at("docs"));

  // Ctrl+T: a new tab on the same folder; Ctrl+W closes it.
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::T, mod);
  EXPECT(f.wait_listed());
  s.act();
  EXPECT_EQ(f.m.tabs.len, 2);
  EXPECT_EQ(s.query_all_by_role(ui::testing::Role::Tab).len, 2);
  s.key(platform::Key::W, mod);
  EXPECT_EQ(f.m.tabs.len, 1);

  // The filter: Ctrl+F focuses it, typing filters, Escape clears it and gives the list the keyboard.
  s.key(platform::Key::Up, platform::ModAlt);
  EXPECT(f.wait_listed());
  s.act();
  s.key(platform::Key::F, mod);
  Element* filter = s.get_by_test_id("filter");
  EXPECT(s.doc.focus == filter);
  s.type(filter, "an");
  EXPECT_EQ(f.m.filter.str(), "an");
  EXPECT_EQ(f.rows().str(), "banana.txt");
  s.key(platform::Key::Escape);
  EXPECT_EQ(f.m.filter.len(), 0);
  EXPECT(s.doc.focus == list);
  s.ui.unmount();
}

TEST(files_ui_context_menu_and_delete_dialog) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-menu");
  const char* names[] = {"one.txt", "two.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);

  // A right click on a row selects it and opens its menu.
  s.press(row_element(list, "two.txt"), platform::MouseButton::Right);
  EXPECT(f.selected("two.txt"));
  Element* menu = s.get_by_test_id("context-menu");
  REQUIRE(menu);
  EXPECT(s.within(menu).query_by_role(ui::testing::Role::MenuItem, "Rename", ui::testing::Match::Substring) != nullptr);
  // Copy path: the path as text on the clipboard; the menu closes.
  s.click(s.within(menu).get_by_role(ui::testing::Role::MenuItem, "Copy path", ui::testing::Match::Substring));
  EXPECT_EQ(f.host.clip_text.str(), d.at("two.txt"));
  EXPECT(s.query_by_test_id("context-menu") == nullptr);

  // Shift+Delete: the dialog; Cancel keeps the file, Delete deletes it.
  s.focus(list);
  s.key(platform::Key::Delete, platform::ModShift);
  EXPECT(s.get_by_test_id("delete-dialog") != nullptr);
  s.click(s.get_by_role(ui::testing::Role::Button, "Cancel"));
  EXPECT(s.query_by_test_id("delete-dialog") == nullptr);
  EXPECT(exists(d.at("two.txt")));
  s.focus(list);
  s.key(platform::Key::Delete, platform::ModShift);
  s.click(s.get_by_test_id("confirm-delete"));
  EXPECT(wait_for([&] { return f.row_of("two.txt") == kNoRow; }));
  s.act();
  EXPECT(!exists(d.at("two.txt")));
  EXPECT(row_element(list, "two.txt") == nullptr);
  s.ui.unmount();
}

TEST(files_paste_clears_clipboard_status) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  TempDir d("paste-status");
  Fixture f;
  const char* names[] = {"source/", "target/", "source/report.txt", "target/report.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.at("target"));
  REQUIRE(f.wait_listed());
  files::tab_open(&f.m, d.at("source"));
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {1100, 700}});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::Home);
  s.key(platform::Key::C, mod);
  Element* bar = s.get_by_test_id("status-bar");
  REQUIRE(s.within(bar).query_by_text("Copied 1 item"));
  s.key(platform::Key::Tab, mod);
  s.key(platform::Key::V, mod);
  // The resident report holds the copy at a conflict until the test answers it.
  REQUIRE(wait_for([&] { return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done; }));
  REQUIRE(f.m.conflicts.len && !f.m.ops[0]->done);
  s.act();
  EXPECT(s.within(s.get_by_test_id("op")).query_by_text("Copying \"report.txt\" to target"));
  bar = s.get_by_test_id("status-bar");
  EXPECT(s.within(bar).query_by_text("1 item"));
  EXPECT(!s.within(bar).query_by_text("Copied 1 item"));
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  EXPECT(wait_for([&] { return !f.m.ops.len; }));
}

// The background menu: Paste is off without files on the clipboard (a click on it does nothing),
// the Undo item names the last operation and undoes it, as Ctrl+Z does.
TEST(files_ui_menu_paste_and_undo) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-undo");
  const char* names[] = {"one.txt", "two.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  using ui::testing::Match;
  using ui::testing::Role;

  files::menu_open(&f.m, {400, 400}, false);
  s.act();
  Element* menu = s.get_by_test_id("context-menu");
  REQUIRE(menu);
  Element* paste = s.within(menu).get_by_role(Role::MenuItem, "Paste", Match::Substring);
  REQUIRE(paste);
  EXPECT(find_attr(paste, "aria-disabled") != nullptr);
  // Off (pointer-events-none): a press there lands on the menu itself.
  V2 at = center_of(s, paste);
  s.pointer_down(at);
  s.pointer_up(at);
  s.act();
  EXPECT(f.m.menu.open);
  EXPECT_EQ(f.m.status.len(), 0);  // no "Nothing to paste": the item did nothing
  Element* undo = s.within(menu).get_by_role(Role::MenuItem, "Undo", Match::Substring);
  REQUIRE(undo);
  EXPECT(find_attr(undo, "aria-disabled") != nullptr);
  files::menu_close(&f.m);
  s.act();

  // A rename: the menu offers to undo it; Ctrl+Z undoes it too.
  s.click(row_element(list, "one.txt"));
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "uno.txt");
  files::rename_commit(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && f.row_of("uno.txt") != kNoRow; }));
  s.act();
  files::menu_open(&f.m, {400, 400}, false);
  s.act();
  menu = s.get_by_test_id("context-menu");
  REQUIRE(menu);
  undo = s.within(menu).get_by_role(Role::MenuItem, "Undo rename", Match::Substring);
  REQUIRE(undo);
  EXPECT(find_attr(undo, "aria-disabled") == nullptr);
  s.click(undo);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("one.txt")); }));
  s.act();
  EXPECT(s.query_by_test_id("context-menu") == nullptr);
  s.click(row_element(list, "two.txt"));
  files::rename_start(&f.m);
  files::rename_set_text(&f.m, "dos.txt");
  files::rename_commit(&f.m);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("dos.txt")); }));
  s.act();
  s.focus(list);
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::Z, mod);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("two.txt")); }));
  EXPECT(!exists(d.at("dos.txt")));
  s.ui.unmount();
}

// ---------------------------------------------------------------------------------------------
// The command palette (palette.h): Ctrl+K or Ctrl+Shift+P over the window; the app's commands and
// its pinned and recent places in one search.

#if IW_OS_MACOS
constexpr u8 kPaletteMod = platform::ModSuper;
#else
constexpr u8 kPaletteMod = platform::ModCtrl;
#endif
constexpr Str kPaletteSearch = "Search commands and places";

static Element* palette_box(ui::testing::Screen& s) { return s.query_by_test_id("command-palette"); }
static Element* palette_input(ui::testing::Screen& s) {
  Element* box = palette_box(s);
  return box ? s.within(box).query_by_role(ui::testing::Role::Combobox, kPaletteSearch) : nullptr;
}
// Ctrl+K (Cmd+K) with the list focused.
static Element* palette_open(ui::testing::Screen& s) {
  if (Element* list = file_list(s)) s.focus(list);
  s.key(platform::Key::K, kPaletteMod);
  return palette_box(s);
}
// Replaces the palette's query: Backspace over it, then typed text.
static void palette_search(ui::testing::Screen& s, Str text) {
  Element* input = palette_input(s);
  if (!input) return;
  for (usize n = ui::testing::value(input).len(); n; n--) s.key(platform::Key::Backspace);
  if (text.len()) s.type(palette_input(s), text);
}
// An option's shortcut hint, and its label (its text without the hint).
static String palette_hint(Element* option) {
  Element* hint = find_slot(option, "command-shortcut");
  return hint ? ui::testing::text_content(hint) : String();
}
static String palette_label(Element* option) {
  String text = ui::testing::text_content(option), hint = palette_hint(option);
  if (hint.len() && ends_with(text.str(), hint.str())) return String(sub(text.str(), 0, text.len() - hint.len()));
  return text;
}
// The labels of the options that show, in order, joined by '|' (group: only that group's).
static String palette_options(ui::testing::Screen& s, Str group = {}) {
  String out;
  Element* scope = palette_box(s);
  if (scope && group.len()) scope = s.within(scope).query_by_role(ui::testing::Role::Group, group);
  if (!scope) return out;
  for (Element* option : s.within(scope).query_all_by_role(ui::testing::Role::Option)) {
    if (out.len()) out.append('|');
    out.append(palette_label(option).str());
  }
  return out;
}
static Element* palette_option(ui::testing::Screen& s, Str label) {
  Element* box = palette_box(s);
  if (box)
    for (Element* option : s.within(box).query_all_by_role(ui::testing::Role::Option))
      if (palette_label(option).str() == label) return option;
  return nullptr;
}
// The highlighted option's label.
static String palette_active(ui::testing::Screen& s) {
  Element* box = palette_box(s);
  if (box)
    for (Element* option : s.within(box).query_all_by_role(ui::testing::Role::Option))
      if (const Attr* a = find_attr(option, "aria-selected"); a && a->value == "true") return palette_label(option);
  return String();
}

#if IW_DEBUG
// The render log names a component mounted with component(fn, ...) "<dynamic>", as the app mounts all
// of its own: the counter tests tell the app's renders by function.
static bool palette_render(const RenderEntry& r) {
  return r.function == (AnyFn)files::PaletteDialog || starts_with(r.component, "files::Palette");
}
static bool app_render(const RenderEntry& r) {
  static const AnyFn fns[] = {
      (AnyFn)FilesPage,          (AnyFn)files::TabBar,     (AnyFn)files::FileTab,       (AnyFn)files::Sidebar,
      (AnyFn)files::Places,      (AnyFn)files::Bookmarks,  (AnyFn)files::Recent,        (AnyFn)files::Drives,
      (AnyFn)files::FolderTree,  (AnyFn)files::Toolbar,    (AnyFn)files::PathBar,       (AnyFn)files::SiblingButton,
      (AnyFn)files::AddressField, (AnyFn)files::FilterBox, (AnyFn)files::SortButton,    (AnyFn)files::FolderBody,
      (AnyFn)files::FileList,    (AnyFn)files::FileGrid,   (AnyFn)files::RenameField,   (AnyFn)files::PreviewPane,
      (AnyFn)files::OpsPanel,    (AnyFn)files::StatusBar,  (AnyFn)files::ContextMenu,   (AnyFn)files::Dialogs,
      (AnyFn)files::TreeRow};
  for (AnyFn fn : fns)
    if (r.function == fn) return true;
  return palette_render(r) || starts_with(r.component, "files::");
}
#endif

// Ctrl+K and Ctrl+Shift+P open the palette over the list, its search focused; either again while it
// is open keeps that palette and its query. Escape closes it and gives the list the keyboard back.
TEST(files_palette_opens_once) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  REQUIRE(file_list(s));
  EXPECT(palette_box(s) == nullptr);
  Element* box = palette_open(s);
  REQUIRE(box);
  Element* input = palette_input(s);
  REQUIRE(input);
  EXPECT(s.doc.focus == input);
  s.type(input, "gr");
  s.key(platform::Key::K, kPaletteMod);
  s.key(platform::Key::P, kPaletteMod | platform::ModShift);
  EXPECT_EQ(s.query_all_by_role(Role::Combobox, kPaletteSearch).len, 1u);
  EXPECT_EQ(s.query_all_by_role(Role::ListBox, kPaletteSearch).len, 1u);
  EXPECT(palette_box(s) == box);
  REQUIRE(palette_input(s));
  EXPECT_EQ(ui::testing::value(palette_input(s)), "gr");
  EXPECT(s.doc.focus == palette_input(s));
  s.key(platform::Key::Escape);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(s.doc.focus == file_list(s));
  // Ctrl+Shift+P: a new palette, its search empty.
  s.key(platform::Key::P, kPaletteMod | platform::ModShift);
  REQUIRE(palette_input(s));
  EXPECT_EQ(ui::testing::value(palette_input(s)), "");
  EXPECT(s.doc.focus == palette_input(s));
  s.key(platform::Key::K, kPaletteMod);
  EXPECT_EQ(s.query_all_by_role(Role::Combobox, kPaletteSearch).len, 1u);
  s.key(platform::Key::Escape);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(s.doc.focus == file_list(s));
  s.ui.unmount();
}

// Commands show the shortcut that runs them in the window when they have one, in the platform's key
// names (Cmd and Option on macOS). Hints are not searched.
TEST(files_palette_shortcut_hints) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-hints");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  REQUIRE(palette_open(s));
  struct Hint {
    Str label, shortcut, mac;
  };
  const Hint hints[] = {{"New folder", "Ctrl+Shift+N", "Cmd+Shift+N"}, {"Rename", "F2", "F2"},
                        {"Copy path", "Ctrl+Shift+C", "Cmd+Shift+C"},  {"Paste", "Ctrl+V", "Cmd+V"},
                        {"Select all", "Ctrl+A", "Cmd+A"},             {"Refresh", "F5", "F5"},
                        {"Edit address", "Ctrl+L", "Cmd+L"},           {"Show hidden files", "Ctrl+H", "Cmd+H"},
                        {"Go back", "Alt+Left", "Option+Left"},        {"New tab", "Ctrl+T", "Cmd+T"},
                        {"Close tab", "Ctrl+W", "Cmd+W"},              {"Next tab", "Ctrl+Tab", "Cmd+Tab"},
                        {"Grid view", "", ""},                         {"Sort by name", "", ""}};
  for (const Hint& h : hints) {
    Element* option = palette_option(s, h.label);
    EXPECTF(option != nullptr, "no %.*s command", (int)h.label.len(), h.label.ptr);
    if (option) EXPECT_EQ(palette_hint(option).str(), files::kPaletteMac ? h.mac : h.shortcut);
  }
  palette_search(s, files::kPaletteMac ? Str("cmd") : Str("ctrl"));
  EXPECT_EQ(palette_options(s).str(), "");
  s.key(platform::Key::Escape);
  s.ui.unmount();
}

// Pinned places and the folders the tab went through are groups of their own: "dow" finds the
// pinned Downloads alone, and Enter goes there with the list focused.
TEST(files_palette_places) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-k");
  const char* names[] = {"Documents/", "Downloads/", "Work/", "notes.txt"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_file(fs::path_join(scratch(), d.at("Downloads"), "report.txt"), "report"));
  auto pin = [&](fs::PlaceKind kind, Str name, Str path) {
    auto& p = f.m.places.emplace();
    p.kind = kind;
    p.name.append(name);
    p.path.append(path);
  };
  pin(fs::PlaceKind::Home, "Home", d.str());
  pin(fs::PlaceKind::Documents, "Documents", d.at("Documents"));
  pin(fs::PlaceKind::Downloads, "Downloads", d.at("Downloads"));
  files::tab_open(&f.m, d.at("Work"));
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  REQUIRE(palette_open(s));
  EXPECT_EQ(palette_options(s, "Pinned").str(), "Home|Documents|Downloads");
  EXPECT_EQ(palette_options(s, "Recent").str(), "Work");
  palette_search(s, "dow");
  EXPECT_EQ(palette_options(s).str(), "Downloads");
  EXPECT(s.within(palette_box(s)).query_by_role(Role::Group, "Commands") == nullptr);
  EXPECT_EQ(palette_active(s).str(), "Downloads");
  s.key(platform::Key::Enter);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(wait_for([&] {
    Tab* t = files::active_tab(&f.m);
    return f.listed() && t && files::same_path(files::tab_path(t), d.at("Downloads"));
  }));
  s.act();
  REQUIRE(file_list(s));
  EXPECT(s.doc.focus == file_list(s));
  // The folder it came from is recent now, beside Work.
  REQUIRE(palette_open(s));
  palette_search(s, "wor");
  EXPECT_EQ(palette_options(s, "Recent").str(), "Work");
  s.key(platform::Key::Escape);
  s.ui.unmount();
}

// Prefix and word-start matches come first, then other matches, ties in the declared order: "nf"
// puts New folder first, "srt" finds the sort commands; case does not matter.
TEST(files_palette_ranking) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-rank");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  REQUIRE(palette_open(s));
  struct Case {
    Str query, options;
  };
  const Case cases[] = {
      {"nf", "New folder|Newest first"},
      {"NF", "New folder|Newest first"},
      {"srt", "Sort by name|Sort by date modified|Sort by size|Sort by type|Sort ascending|Sort descending"},
      {"sort by", "Sort by name|Sort by date modified|Sort by size|Sort by type"},
      {"pa", "Paste|Copy path|Show preview pane|Delete permanently|Previous tab"},
  };
  for (const Case& c : cases) {
    palette_search(s, c.query);
    String options = palette_options(s);
    EXPECTF(options.str() == c.options, "'%.*s': %s", (int)c.query.len(), c.query.ptr, options.c_str());
  }
  palette_search(s, "nf");
  EXPECT_EQ(palette_active(s).str(), "New folder");
  s.key(platform::Key::Escape);
  s.ui.unmount();
}

// Up and Down move the highlight and Enter runs it; Escape closes the palette with the list's
// selection and cursor as they were.
TEST(files_palette_keyboard) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-keys");
  const char* names[] = {"a.txt", "b.txt", "c.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  files::click_row(&f.m, f.row_of("b.txt"), 0);
  files::click_row(&f.m, f.row_of("c.txt"), files::ClickToggle);
  s.act();
  u32 cursor = f.view()->cursor;
  REQUIRE_EQ(f.view()->selection.count, 2u);
  REQUIRE(palette_open(s));
  s.key(platform::Key::Escape);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(s.doc.focus == file_list(s));
  EXPECT_EQ(f.view()->selection.count, 2u);
  EXPECT(f.selected("b.txt") && f.selected("c.txt"));
  EXPECT_EQ(f.view()->cursor, cursor);

  REQUIRE(palette_open(s));
  palette_search(s, "sort by");
  EXPECT_EQ(palette_options(s).str(), "Sort by name|Sort by date modified|Sort by size|Sort by type");
  EXPECT_EQ(palette_active(s).str(), "Sort by name");
  s.key(platform::Key::Down);
  s.key(platform::Key::Down);
  s.key(platform::Key::Up);
  EXPECT_EQ(palette_active(s).str(), "Sort by date modified");
  Element* active = palette_option(s, "Sort by date modified");
  REQUIRE(active && palette_input(s));
  const Attr* descendant = find_attr(palette_input(s), "aria-activedescendant");
  REQUIRE(descendant);
  EXPECT_EQ(descendant->value, find_attr(active, "id")->value);
  s.key(platform::Key::Enter);
  EXPECT(palette_box(s) == nullptr);
  fs::SortOptions sort = files::active_sort(&f.m);
  EXPECT(sort.by == fs::SortBy::Modified && sort.descending);
  EXPECT(s.doc.focus == file_list(s));
  EXPECT_EQ(f.view()->selection.count, 2u);
  s.ui.unmount();
}

// A command run from the palette does what its shortcut or menu does: a new folder in the folder
// shown (its inline rename focused), the address field, a sort, the grid view.
TEST(files_palette_runs_like_shortcuts) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-run");
  const char* names[] = {"a.txt", "bbbb.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
#if IW_DEBUG
  // The address field takes the path bar's place as a keyed child: no unkeyed list diagnostic.
  struct LogScope {
    decltype(iw_test_log_observer) previous = iw_test_log_observer;
    ~LogScope() { iw_test_log_observer = previous; }
  } log_scope;
  static u32 unkeyed;
  unkeyed = 0;
  iw_test_log_observer = [](const char* msg) {
    if (strstr(msg, "changed an unkeyed list")) ++unkeyed;
  };
#endif
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  Element* list = file_list(s);
  REQUIRE(list);

  // Ctrl+Shift+N, then the palette's New folder: the next free name, its rename focused.
  s.focus(list);
  s.key(platform::Key::N, kPaletteMod | platform::ModShift);
  REQUIRE(wait_for([&] { return f.m.rename.active && f.m.rename.original.str() == "New folder"; }));
  EXPECT(exists(d.at("New folder")));
  files::rename_cancel(&f.m);
  s.act();
  REQUIRE(palette_open(s));
  palette_search(s, "new folder");
  EXPECT_EQ(palette_active(s).str(), "New folder");
  s.key(platform::Key::Enter);
  EXPECT(palette_box(s) == nullptr);
  REQUIRE(wait_for([&] { return f.m.rename.active && f.m.rename.original.str() == "New folder (2)"; }));
  EXPECT(exists(d.at("New folder (2)")));
  s.act();
  Element* rename = s.query_by_test_id("rename-input");
  REQUIRE(rename);
  EXPECT(s.doc.focus == rename);
  files::rename_cancel(&f.m);
  s.act();

  // Ctrl+L, then the palette's Edit address: the path bar becomes a focused field.
  s.focus(file_list(s));
  s.key(platform::Key::L, kPaletteMod);
  REQUIRE(s.query_by_test_id("address-input"));
  EXPECT(s.doc.focus == s.query_by_test_id("address-input"));
  files::address_cancel(&f.m);
  s.act();
  REQUIRE(palette_open(s));
  palette_search(s, "edit address");
  s.key(platform::Key::Enter);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(f.m.address.active);
  REQUIRE(s.query_by_test_id("address-input"));
  EXPECT(s.doc.focus == s.query_by_test_id("address-input"));
  files::address_cancel(&f.m);
  s.act();

  // Sort by size from the palette, then from the Sort menu: the same order.
  REQUIRE(palette_open(s));
  palette_search(s, "sort by size");
  s.key(platform::Key::Enter);
  fs::SortOptions sort = files::active_sort(&f.m);
  EXPECT(sort.by == fs::SortBy::Size && sort.descending);
  files::set_sort(&f.m, fs::SortBy::Name, false);
  s.act();
  s.click(s.get_by_role(Role::Button, "Sort"));
  Element* menu = s.query_by_test_id("sort-menu");
  REQUIRE(menu);
  s.click(s.within(menu).get_by_role(Role::MenuItemRadio, "Size"));
  sort = files::active_sort(&f.m);
  EXPECT(sort.by == fs::SortBy::Size && sort.descending);

  // Grid view: as the toolbar's toggle.
  REQUIRE(palette_open(s));
  palette_search(s, "grid");
  s.key(platform::Key::Enter);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(f.m.settings.view == files::ViewMode::Grid);
  Element* grid = s.get_by_role(Role::Button, "Grid view");
  REQUIRE(grid);
  EXPECT_EQ(find_attr(grid, "aria-pressed")->value, Str("true"));
  s.ui.unmount();
#if IW_DEBUG
  EXPECT_EQ(unkeyed, 0u);
#endif
}

// The palette's Change theme opens the theme dialog with its search focused. Down previews the next
// theme on the window and Escape puts Blue back; the mode control sets the window's mode and the
// settings'; Enter commits the theme shown to the settings. Each close gives the list the keyboard.
TEST(files_theme_dialog) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-look");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  files::window_theme(s.rt.theme);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  const ThemeRow* blue = theme_find("blue");
  const ThemeRow* lime = theme_find("graphite-lime");
  REQUIRE(blue && lime && &s.rt.theme.row() == blue && f.m.settings.theme == blue);
  auto open_dialog = [&]() -> Element* {
    if (!palette_open(s)) return nullptr;
    palette_search(s, "theme");
    EXPECT_EQ(palette_active(s).str(), "Change theme");
    s.key(platform::Key::Enter);
    EXPECT(palette_box(s) == nullptr);
    return s.query_by_test_id("theme-dialog");
  };

  Element* dialog = open_dialog();
  REQUIRE(dialog);
  EXPECT_EQ(find_attr(dialog, "role")->value, Str("dialog"));
  Element* search = s.within(dialog).query_by_role(Role::Combobox, "Search themes");
  REQUIRE(search);
  EXPECT(s.doc.focus == search);
  s.key(platform::Key::Down);
  EXPECT(&s.rt.theme.row() != blue);
  EXPECT(f.m.settings.theme == blue);
  s.key(platform::Key::Escape);
  EXPECT(s.query_by_test_id("theme-dialog") == nullptr);
  EXPECT(&s.rt.theme.row() == blue && f.m.settings.theme == blue);
  EXPECT(s.doc.focus == file_list(s));

  dialog = open_dialog();
  REQUIRE(dialog);
  s.click(s.within(dialog).get_by_role(Role::Radio, "Dark"));
  EXPECT(s.rt.theme.mode() == ThemeMode::Dark && f.m.settings.mode == ThemeMode::Dark);
  search = s.within(dialog).query_by_role(Role::Combobox, "Search themes");
  REQUIRE(search);
  s.type(search, "graphite lime");
  EXPECT(&s.rt.theme.row() == lime && f.m.settings.theme == blue);
  s.key(platform::Key::Enter);
  EXPECT(s.query_by_test_id("theme-dialog") == nullptr);
  EXPECT(&s.rt.theme.row() == lime && f.m.settings.theme == lime);
  EXPECT(s.doc.focus == file_list(s));
  s.ui.unmount();
}

// The dialog's settings changes notify ChangedSettings once each, as a sort does, so what follows the
// settings (their save) sees them: Dark in the mode control is 1 call, Enter on Graphite Lime is 1. The
// mode goes first, under Blue: Graphite Lime has one mode, so under it the control is disabled. A
// preview notifies nothing, and neither does Escape after one, which puts the committed theme back.
TEST(files_theme_dialog_notifies_settings) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-theme-notify");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  files::window_theme(s.rt.theme);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  const ThemeRow* blue = theme_find("blue");
  const ThemeRow* lime = theme_find("graphite-lime");
  REQUIRE(blue && lime && f.m.settings.theme == blue);
  u32 notified = 0;
  u32 sub = files::subscribe(&f.m, files::ChangedSettings, [&] { notified++; });
  auto open_dialog = [&]() -> Element* {
    files::show_theme(&f.m);
    s.act();
    return s.query_by_test_id("theme-dialog");
  };

  Element* dialog = open_dialog();
  REQUIRE(dialog);
  s.click(s.within(dialog).get_by_role(Role::Radio, "Dark"));
  EXPECT(f.m.settings.mode == ThemeMode::Dark);
  EXPECT_EQ(notified, 1u);

  notified = 0;
  s.type(s.within(dialog).get_by_role(Role::Combobox, "Search themes"), "graphite lime");
  EXPECT(&s.rt.theme.row() == lime && f.m.settings.theme == blue);
  EXPECT_EQ(notified, 0u);
  s.key(platform::Key::Enter);
  EXPECT(s.query_by_test_id("theme-dialog") == nullptr && f.m.settings.theme == lime);
  EXPECT_EQ(notified, 1u);

  notified = 0;
  dialog = open_dialog();
  REQUIRE(dialog);
  s.key(platform::Key::Down);
  EXPECT(&s.rt.theme.row() != lime);
  s.key(platform::Key::Escape);
  EXPECT(s.query_by_test_id("theme-dialog") == nullptr);
  EXPECT(&s.rt.theme.row() == lime && f.m.settings.theme == lime);
  EXPECT_EQ(notified, 0u);
  files::unsubscribe(&f.m, sub);
  s.ui.unmount();
}

// The title bar's Theme button sits after titlebar-gap and before the window caption controls in
// custom title bar mode, stays reachable in system title bar mode, does not trigger window drag,
// and opens the theme dialog on click or keyboard activation (Tab from the active tab, Enter/Space).
TEST(files_titlebar_theme_button) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-theme-button");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  files::window_theme(s.rt.theme);
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  s.act();
  using platform::HitArea;
  using ui::testing::Role;
  auto in_titlebar = [](Element* el) {
    for (Element* p = el; p; p = p->parent)
      if (const Attr* a = find_attr(p, "data-slot"); a && a->value == "titlebar") return true;
    return false;
  };
  auto button = [&] { return s.query_by_role(Role::Button, "Theme"); };
  auto dialog = [&] { return s.query_by_test_id("theme-dialog"); };
  REQUIRE(button());
  EXPECT(in_titlebar(button()));
  EXPECT(s.within(s.get_by_role(Role::Toolbar)).query_by_role(Role::Button, "Theme") == nullptr);
  Element* gap = s.get_by_test_id("titlebar-gap");
  Element* min_btn = s.get_by_role(Role::Button, "Minimize");
  EXPECT(s.box(gap).x1 <= s.box(button()).x0);
  EXPECT(s.box(button()).x1 <= s.box(min_btn).x0);
  EXPECT(s.hit_area(center_of(s, gap)) == HitArea::Caption);
  EXPECT(s.hit_area(center_of(s, button())) == HitArea::Client);

  s.hover(button());
  s.advance(1);
  Element* tip = s.query_by_role(Role::Tooltip);
  REQUIRE(tip);
  EXPECT_EQ(ui::testing::accessible_name(tip).str(), "Theme");
  EXPECT(s.box(tip).y0 >= s.box(button()).y1);
  s.click(button());
  REQUIRE(dialog());
  EXPECT(f.m.dialog.kind == files::DialogKind::Theme);
  EXPECT(s.doc.focus == s.within(dialog()).query_by_role(Role::Combobox, "Search themes"));
  EXPECT(!s.query_by_role(Role::Tooltip));
  s.key(platform::Key::Escape);
  EXPECT(!dialog());
  EXPECT(s.doc.focus == file_list(s));

  // Keyboard access: Tab from the active tab reaches the title-bar Theme button.
  const platform::Key keys[] = {platform::Key::Enter, platform::Key::Space};
  for (platform::Key k : keys) {
    s.unhover();
    Array<Element*> tabs = s.get_all_by_role(Role::Tab);
    REQUIRE(tabs.len > 0);
    s.focus(tabs[0]);
    s.tab();
    EXPECT(s.doc.focus == button());
    s.key(k);
    EXPECT(dialog());
    s.key(platform::Key::Escape);
    EXPECT(!dialog());
  }

  // System title bar mode (--system-title-bar): Theme button stays reachable in the tab strip bar.
  s.window_frame({.title_bar = platform::TitleBar::System, .active = true});
  REQUIRE(button());
  EXPECT(in_titlebar(button()));
  EXPECT(s.query_by_role(Role::Button, "Minimize") == nullptr);
  EXPECT(s.hit_area(center_of(s, button())) == HitArea::Client);
  s.click(button());
  REQUIRE(dialog());
  s.key(platform::Key::Escape);
  EXPECT(!dialog());
  s.ui.unmount();
}

// Legacy settings files with untouched sidebar=232 migrate to the compact default (188 px), while
// explicitly resized widths (including an explicit 232 px marked sidebar_custom=1) are preserved.
TEST(files_settings_sidebar_migration) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir d("files-sidebar-migrate");
  Str path = d.at("settings.txt");

  REQUIRE(write_file(path, "sidebar=232\n"));
  files::SavedState legacy;
  REQUIRE(files::settings_load(path, &legacy));
  EXPECT_EQ(legacy.settings.sidebar, files::kDefaultSidebar);
  EXPECT(!legacy.settings.sidebar_custom);

  REQUIRE(write_file(path, "sidebar=300\n"));
  files::SavedState resized;
  REQUIRE(files::settings_load(path, &resized));
  EXPECT_EQ(resized.settings.sidebar, 300.0f);
  EXPECT(resized.settings.sidebar_custom);

  REQUIRE(write_file(path, "sidebar=232\nsidebar_custom=1\n"));
  files::SavedState explicit_legacy;
  REQUIRE(files::settings_load(path, &explicit_legacy));
  EXPECT_EQ(explicit_legacy.settings.sidebar, 232.0f);
  EXPECT(explicit_legacy.settings.sidebar_custom);

  Fixture f;
  files::set_sidebar_width(&f.m, files::kLegacyDefaultSidebar);
  EXPECT_EQ(f.m.settings.sidebar, 232.0f);
  EXPECT(f.m.settings.sidebar_custom);
  files::SavedState round_trip;
  round_trip.settings = f.m.settings;
  REQUIRE(files::settings_save(path, round_trip));
  files::SavedState loaded;
  REQUIRE(files::settings_load(path, &loaded));
  EXPECT_EQ(loaded.settings.sidebar, 232.0f);
  EXPECT(loaded.settings.sidebar_custom);

  // Leading UTF-8 BOM must not drop the first key in settings.txt.
  const u8 bom_bytes[] = {0xEF, 0xBB, 0xBF, 's', 'i', 'd', 'e', 'b', 'a', 'r', '=', '3', '1', '0', '\n',
                          'h',  'i',  'd',  'd', 'e', 'n', '=', '1', '\n'};
  REQUIRE(file_write(path, bom_bytes, sizeof(bom_bytes)));
  files::SavedState bom_state;
  REQUIRE(files::settings_load(path, &bom_state));
  EXPECT_EQ(bom_state.settings.sidebar, 310.0f);
  EXPECT(bom_state.settings.sidebar_custom);
  EXPECT(bom_state.settings.show_hidden);
}

// Compact UI scale (#2): list rows (24 px), toolbar buttons (28 px), sidebar width (188 px) and
// row height (24 px), compact tab strip (32 px bar, 26 px tabs), and + button vertical center
// aligned with the active tab center within <= 0.5 logical px in custom and system title bars.
TEST(files_compact_ui_and_new_tab_alignment) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-compact");
  const char* names[] = {"Docs/", "a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  auto& place = f.m.places.emplace();
  place.kind = fs::PlaceKind::Documents;
  place.name.append("Documents");
  place.path.append(d.at("Docs"));
  f.m.settings.view = files::ViewMode::List;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;

  EXPECT_EQ(f.m.row_h, 24.0f);
  Array<Element*> rows = s.get_all_by_role(Role::Row);
  REQUIRE(rows.len >= 2);  // header + data rows
  EXPECT_NEAR(s.box(rows[1]).h(), 24.0f, 0.5f);

  Element* toolbar = s.get_by_role(Role::Toolbar);
  Element* back = s.get_by_role(Role::Button, "Back");
  REQUIRE(toolbar && back);
  EXPECT_NEAR(s.box(toolbar).h(), 28.0f, 0.5f);
  EXPECT_NEAR(s.box(back).h(), 28.0f, 0.5f);
  EXPECT_NEAR(s.box(back).w(), 28.0f, 0.5f);

  Element* sidebar = s.get_by_role(Role::Complementary, "Sidebar");
  Element* docs = s.within(sidebar).get_by_role(Role::Button, "Documents");
  REQUIRE(sidebar && docs);
  EXPECT_NEAR(s.box(sidebar).w(), 188.0f, 0.5f);
  EXPECT_NEAR(s.box(docs).h(), 24.0f, 0.5f);

  auto check_tabs = [&] {
    Element* tab = s.get_by_role(Role::Tab);
    Element* add = s.get_by_role(Role::Button, "New tab");
    Element* bar = nullptr;
    for (Element* p = add; p; p = p->parent)
      if (const Attr* a = find_attr(p, "data-slot"); a && a->value == "titlebar") {
        bar = p;
        break;
      }
    REQUIRE(tab && add && bar);
    EXPECT_NEAR(s.box(bar).h(), 32.0f, 0.5f);
    EXPECT_NEAR(s.box(tab).h(), 26.0f, 0.5f);
    EXPECT_NEAR(center_of(s, add).y, center_of(s, tab).y, 0.5f);
    EXPECT(s.box(add).y1 <= s.box(bar).y1 - 1.0f + 0.5f);
  };
  check_tabs();
  s.window_frame({.title_bar = platform::TitleBar::System, .active = true});
  check_tabs();
  s.ui.unmount();
}

// Drives sidebar unified block (#3): header and storage bar live inside one button so hovering
// anywhere over the storage bar highlights both label and bar continuously in light and dark
// themes, clicking navigates to that volume, and middle-clicking opens it in a new tab.
TEST(files_drives_unified_hover_active_and_click) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-drives");
  const char* names[] = {"vol_a/", "vol_a/one.txt", "vol_b/", "vol_b/two.txt"};
  make_files(d, names, IW_COUNT(names));
  constexpr u64 kGB = 1024ull * 1024 * 1024;
  fs::Volume vols[] = {
      {.path = d.at("vol_a"), .label = "Alpha", .total = 500 * kGB, .free = 200 * kGB, .available = 200 * kGB},
      {.path = d.at("vol_b"), .label = "Beta", .total = 1000 * kGB, .free = 400 * kGB, .available = 400 * kGB},
  };
  files::set_volumes(&f.m, Slice<const fs::Volume>(vols, IW_COUNT(vols)));
  files::tab_open(&f.m, d.at("vol_a"));
  REQUIRE(f.wait_listed());

  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}, .pixels = true});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  files::window_theme(s.rt.theme);
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;

  auto is_descendant = [](Element* ancestor, Element* node) {
    for (Element* p = node; p; p = p->parent)
      if (p == ancestor) return true;
    return false;
  };
  auto check_theme = [&](ThemeMode mode) {
    s.rt.theme.set_mode(mode);
    s.unhover();
    s.act();

    Element* sidebar = s.get_by_role(Role::Complementary, "Sidebar");
    Element* drives = s.within(sidebar).get_by_role(Role::Group, "Drives");
    REQUIRE(drives);
    Array<Element*> btns = s.within(drives).get_all_by_role(Role::Button);
    REQUIRE_EQ(btns.len, 2u);
    Element* btn_a = btns[0];
    Element* btn_b = btns[1];
    Element* meter_a = s.within(btn_a).get_by_role(Role::Meter, "Used space");
    Element* meter_b = s.within(btn_b).get_by_role(Role::Meter, "Used space");
    Element* free_b = s.within(btn_b).get_by_text("400 GB free");
    REQUIRE(meter_a && meter_b && free_b);
    EXPECT(is_descendant(btn_b, meter_b));
    EXPECT(is_descendant(btn_b, free_b));
    // Unified drive button exposes free-space/used telemetry via aria-description and meter bounds.
    const ui::Attr* desc_b = find_attr(btn_b, "aria-description");
    REQUIRE(desc_b != nullptr);
    EXPECT_EQ(desc_b->value, "400 GB free, 60% used");
    const ui::Attr* vmin_b = find_attr(meter_b, "aria-valuemin");
    const ui::Attr* vmax_b = find_attr(meter_b, "aria-valuemax");
    const ui::Attr* vnow_b = find_attr(meter_b, "aria-valuenow");
    REQUIRE(vmin_b && vmax_b && vnow_b);
    EXPECT_EQ(vmin_b->value, "0");
    EXPECT_EQ(vmax_b->value, "100");
    EXPECT_EQ(vnow_b->value, "60");
    Rect bb = s.box(btn_b), mb = s.box(meter_b), fb = s.box(free_b);
    EXPECT(mb.y0 >= bb.y0 && mb.y1 <= bb.y1);
    EXPECT(fb.y0 >= bb.y0 && fb.y1 <= bb.y1);

    // Sample unhovered button background in both header and bar regions (left padding, clear of text/icons).
    i32 sample_x = (i32)(bb.x0 + 3);
    i32 header_y = (i32)(bb.y0 + 8);
    i32 bar_y = (i32)((mb.y0 + mb.y1) * 0.5f);
    Color idle_header = s.pixel(sample_x, header_y);
    Color idle_bar = s.pixel(sample_x, bar_y);
    EXPECT(idle_header == idle_bar);

    // Active drive has continuous active background across header and bar.
    EXPECT(find_attr(btn_a, "data-active") != nullptr);
    EXPECT(find_attr(btn_b, "data-active") == nullptr);
    Rect ba = s.box(btn_a), ma = s.box(meter_a);
    Color active_header = s.pixel((i32)(ba.x0 + 3), (i32)(ba.y0 + 8));
    Color active_bar = s.pixel((i32)(ba.x0 + 3), (i32)((ma.y0 + ma.y1) * 0.5f));
    EXPECT(active_header == active_bar);
    EXPECT(active_header != idle_header);

    // Hovering on the storage bar area hits the unified drive button and highlights the whole block.
    s.hover(meter_b);
    EXPECT((btn_b->state & StateHover) != 0);
    Color hover_header = s.pixel(sample_x, header_y);
    Color hover_bar = s.pixel(sample_x, bar_y);
    EXPECT(hover_header == hover_bar);
    EXPECT(hover_header != idle_header);
    EXPECT(hover_header == active_header);

    // Clicking on the storage bar area navigates to vol_b and switches active styling.
    s.click(meter_b);
    REQUIRE(f.wait_listed());
    s.unhover();
    s.act();
    EXPECT_EQ(f.view()->path.str(), d.at("vol_b"));
    EXPECT(find_attr(btn_b, "data-active") != nullptr);
    EXPECT(find_attr(btn_a, "data-active") == nullptr);

    // Middle-clicking on vol_a's storage bar opens it in a new background tab (matching Places).
    u32 tabs_before = f.m.tabs.len;
    u32 active_before = f.m.active;
    V2 at = center_of(s, meter_a);
    s.pointer_down(at, platform::MouseButton::Middle);
    s.pointer_up(at, platform::MouseButton::Middle);
    EXPECT_EQ(f.m.tabs.len, tabs_before + 1);
    EXPECT_EQ(f.m.active, active_before);
    EXPECT_EQ(files::tab_path(f.m.tabs[tabs_before]), d.at("vol_a"));

    // Reset back to single tab on vol_a for the next theme pass.
    files::tab_close(&f.m, tabs_before);
    files::navigate(&f.m, d.at("vol_a"));
    REQUIRE(f.wait_listed());
    s.act();
  };

  check_theme(ThemeMode::Light);
  check_theme(ThemeMode::Dark);

  // Clamped usage: free > total clamps used to 0% (never negative) and reports 0% in ARIA.
  fs::Volume clamped[] = {
      {.path = d.at("vol_a"), .label = "Over", .total = 500 * kGB, .free = 600 * kGB, .available = 600 * kGB},
  };
  files::set_volumes(&f.m, Slice<const fs::Volume>(clamped, 1));
  s.act();
  Element* drives = s.within(s.get_by_role(Role::Complementary, "Sidebar")).get_by_role(Role::Group, "Drives");
  Element* btn_over = s.within(drives).get_by_role(Role::Button);
  Element* meter_over = s.within(btn_over).get_by_role(Role::Meter, "Used space");
  const ui::Attr* desc_over = find_attr(btn_over, "aria-description");
  const ui::Attr* vnow_over = find_attr(meter_over, "aria-valuenow");
  REQUIRE(desc_over && vnow_over);
  EXPECT_EQ(desc_over->value, "600 GB free, 0% used");
  EXPECT_EQ(vnow_over->value, "0");

  s.ui.unmount();
}

// Status bar errors stay visible on the triggering event, offer an inline close button, and
// auto-dismiss on subsequent user interaction (click outside status bar, navigation, tab switch,
// selection change, Escape, or starting another command). Non-error notices auto-dismiss shortly.
TEST(files_status_bar_auto_dismiss) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-status-dismiss");
  const char* names[] = {"folder_a/", "folder_a/one.txt", "folder_a/two.txt", "folder_b/", "folder_b/three.txt"};
  make_files(d, names, IW_COUNT(names));
  f.m.host.open = [](Str) { return false; };

  auto add_place = [&](Str name, Str path) {
    auto& p = f.m.places.emplace();
    p.kind = fs::PlaceKind::Documents;
    p.name.append(name);
    p.path.append(path);
  };
  add_place("Alpha", d.at("folder_a"));
  add_place("Beta", d.at("folder_b"));
  add_place("Missing", d.at("missing_folder"));

  files::tab_open(&f.m, d.at("folder_a"));
  REQUIRE(f.wait_listed());
  files::tab_open(&f.m, d.at("folder_b"), false);
  REQUIRE(f.wait_listed());

  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;

  auto trigger_sync_error = [&] {
    Element* list = file_list(s);
    Element* row = s.within(list).get_by_text("one.txt");
    s.double_click(row);
    s.act();
    REQUIRE(f.m.status.len() > 0 && f.m.status_error);
    REQUIRE(s.query_by_test_id("status-text") != nullptr);
    REQUIRE(s.query_by_test_id("status-dismiss") != nullptr);
  };

  // 1. Triggering click on a broken/protected sidebar folder raises an error and preserves it.
  Element* sidebar = s.get_by_role(Role::Complementary, "Sidebar");
  Element* missing = s.within(sidebar).get_by_role(Role::Button, "Missing");
  s.click(missing);
  REQUIRE(wait_for([&] { return f.m.status.len() > 0 && f.m.status_error; }));
  s.act();
  Element* text = s.query_by_test_id("status-text");
  Element* close = s.query_by_test_id("status-dismiss");
  REQUIRE(text != nullptr && close != nullptr);

  // Errors stay visible over time (do not time out) and when clicking inside the status bar.
  s.advance(10000.0);
  EXPECT(f.m.status.len() > 0 && f.m.status_error);
  s.click(text);
  EXPECT(f.m.status.len() > 0 && f.m.status_error);

  // 2. Inline X button dismisses the error explicitly.
  s.click(close);
  EXPECT_EQ(f.m.status.len(), 0u);
  EXPECT(s.query_by_test_id("status-text") == nullptr);
  EXPECT(s.query_by_test_id("status-dismiss") == nullptr);

  // 3. Synchronous error on double-clicking an unopenable file is NOT cleared by the triggering click.
  trigger_sync_error();

  // 4. Subsequent click outside the status bar (even on inert chrome) dismisses the error.
  s.click(s.get_by_test_id("titlebar-gap"));
  EXPECT_EQ(f.m.status.len(), 0u);
  EXPECT(s.query_by_test_id("status-dismiss") == nullptr);

  // 5. Folder navigation dismisses the error.
  trigger_sync_error();
  files::navigate(&f.m, d.at("folder_b"));
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT_EQ(f.m.status.len(), 0u);
  files::navigate(&f.m, d.at("folder_a"));
  REQUIRE(f.wait_listed());
  s.act();

  // 6. Tab switch dismisses the error.
  trigger_sync_error();
  files::tab_activate(&f.m, 1);
  s.act();
  EXPECT_EQ(f.m.status.len(), 0u);
  files::tab_activate(&f.m, 0);
  s.act();

  // 7. Selection change via keyboard dismisses the error.
  trigger_sync_error();
  s.key(platform::Key::Down);
  EXPECT_EQ(f.m.status.len(), 0u);

  // 8. Escape dismisses status first without wiping an active filter or selection; subsequent
  // Escape presses clear the filter and then the selection.
  files::set_filter(&f.m, "one");
  s.act();
  trigger_sync_error();
  EXPECT_EQ(f.m.filter.str(), "one");
  EXPECT(f.view()->selection.count > 0);
  s.key(platform::Key::Escape);
  EXPECT_EQ(f.m.status.len(), 0u);
  EXPECT_EQ(f.m.filter.str(), "one");
  EXPECT(f.view()->selection.count > 0);
  s.key(platform::Key::Escape);
  EXPECT_EQ(f.m.filter.len(), 0u);
  EXPECT(f.view()->selection.count > 0);
  s.key(platform::Key::Escape);
  EXPECT_EQ(f.view()->selection.count, 0u);

  // Without a filter, Escape with multi-selection + status error clears only the error first.
  files::select_all(&f.m);
  REQUIRE_EQ(f.view()->selection.count, 2u);
  files::statusf(&f.m, true, "%s", "Cannot open item");
  s.act();
  REQUIRE(f.m.status.len() > 0);
  s.key(platform::Key::Escape);
  EXPECT_EQ(f.m.status.len(), 0u);
  EXPECT_EQ(f.view()->selection.count, 2u);
  s.key(platform::Key::Escape);
  EXPECT_EQ(f.view()->selection.count, 0u);

  // 9. Starting another command (Ctrl+K command palette) dismisses the error.
  trigger_sync_error();
  u32 mod = platform::ModCtrl;
#if IW_OS_MACOS
  mod = platform::ModSuper;
#endif
  s.key(platform::Key::K, mod);
  EXPECT_EQ(f.m.status.len(), 0u);
  EXPECT(s.query_by_test_id("command-palette") != nullptr);
  s.key(platform::Key::Escape);

  // 10. Non-error notices show no close button and auto-dismiss after a short duration.
  files::undo(&f.m);
  s.act();
  REQUIRE(f.m.status.len() > 0 && !f.m.status_error);
  EXPECT(s.query_by_test_id("status-text") != nullptr);
  EXPECT(s.query_by_test_id("status-dismiss") == nullptr);
  s.advance(1000.0);
  EXPECT(f.m.status.len() > 0);
  s.advance(files::kNoticeDismissMs);
  EXPECT_EQ(f.m.status.len(), 0u);
  EXPECT(s.query_by_test_id("status-text") == nullptr);

  s.ui.unmount();
}

// Once warm, a keystroke in the palette allocates nothing and renders none of the app's components
// (the list and its cells, the sidebar, the palette's own), only the Command component's.
TEST(files_palette_typing_allocates_nothing) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-warm");
  const char* names[] = {"Downloads/", "a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  auto& place = f.m.places.emplace();
  place.kind = fs::PlaceKind::Downloads;
  place.name.append("Downloads");
  place.path.append(d.at("Downloads"));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  // As ui_command_scale_warm_typing_1000: a small undo history fills within the setup rounds.
  constexpr u32 history_limit = 11;
  s.rt.text_input.options.undo_records = history_limit;
  s.mount(FilesPage);
  s.act();
  REQUIRE(palette_open(s));
  REQUIRE(palette_input(s) && s.doc.focus == palette_input(s));
  using platform::EventKind;
  using platform::Key;
  // Query helpers allocate their results: the DOM is read only after each edit's window.
  auto edit = [&](Key key, u32 cp) {
    if (!cp) {
      s.key(key);
      return;
    }
    EventResult down = s.rt.input({.kind = EventKind::KeyDown, .key = key, .time = s.clock});
    s.act();
    if (!down.prevented) {
      s.rt.input({.kind = EventKind::Text, .codepoint = cp, .time = s.clock});
      s.act();
    }
    s.rt.input({.kind = EventKind::KeyUp, .key = key, .time = s.clock});
    s.act();
  };
  struct Step {
    Key key;
    u32 cp;
    Str query;
  };
  const Step steps[] = {{Key::D, 'd', "d"},        {Key::O, 'o', "do"},      {Key::W, 'w', "dow"},
                        {Key::Backspace, 0, "do"}, {Key::Backspace, 0, "d"}, {Key::Backspace, 0, ""}};
  // Each round makes one typing and one Backspace record: the history is full after six.
  constexpr u32 fill_rounds = (history_limit + 1) / 2, warm_rounds = 4;
  u32 counts[IW_COUNT(steps)] = {};
  u64 cells = 0, warm_allocs = 0;
  for (u32 round = 0; round < fill_rounds + warm_rounds; ++round) {
    for (u32 i = 0; i < IW_COUNT(steps); ++i) {
      const Step& step = steps[i];
      if (round == fill_rounds && !i) cells = files::g_cell_renders;
      u64 allocs = heap_alloc_count();
      edit(step.key, step.cp);
      allocs = heap_alloc_count() - allocs;
      if (round >= fill_rounds) {
        warm_allocs += allocs;
        EXPECTF(allocs == 0, "warm edit to '%.*s': %llu allocations", (int)step.query.len(), step.query.ptr,
                (unsigned long long)allocs);
      }
      REQUIRE_EQ(ui::testing::value(s.doc.focus), step.query);
      u32 n = s.within(palette_box(s)).query_all_by_role(ui::testing::Role::Option).len;
      if (!round) counts[i] = n;
      else EXPECT_EQ(n, counts[i]);
      if (step.query == "dow") EXPECT_EQ(palette_options(s).str(), "Downloads");
    }
  }
  EXPECT_EQ(files::g_cell_renders - cells, 0);
  if (test::verbose())
    printf("  %u warm palette edits: %llu allocations, %llu list cells rendered\n",
           (unsigned)(warm_rounds * IW_COUNT(steps)), (unsigned long long)warm_allocs,
           (unsigned long long)(files::g_cell_renders - cells));
#if IW_DEBUG
  // What a keystroke renders, frame by frame: the Command component's parts, none of the app's.
  s.ui.set_render_logging(true);
  u32 app = 0, total = 0, dialog = 0;
  String app_names;
  auto frames = [&] {
    for (u32 i = 0; i < 100 && s.rt.pending(); i++) {
      s.rt.frame(s.canvas);
      for (const RenderEntry& r : s.ui.render_log()) {
        total++;
        if (palette_render(r)) dialog++;
        if (app_render(r)) {
          app++;
          app_names.appendf("%.*s@%s:%u ", (int)r.component.len(), r.component.ptr, r.site.file ? r.site.file : "?",
                            r.site.line);
        }
      }
    }
  };
  // The control: opening the palette again renders its dialog, so the log does tell the app's parts.
  s.key(Key::Escape);
  REQUIRE(!palette_box(s));
  s.focus(file_list(s));
  s.rt.input({.kind = EventKind::KeyDown, .mods = kPaletteMod, .key = Key::K, .time = s.clock});
  frames();
  s.rt.input({.kind = EventKind::KeyUp, .mods = kPaletteMod, .key = Key::K, .time = s.clock});
  frames();
  REQUIRE(palette_input(s) && s.doc.focus == palette_input(s));
  EXPECT(dialog > 0);
  app = total = 0;
  app_names.clear();
  for (const Step& step : steps) {
    EventResult down = s.rt.input({.kind = EventKind::KeyDown, .key = step.key, .time = s.clock});
    frames();
    if (step.cp && !down.prevented) {
      s.rt.input({.kind = EventKind::Text, .codepoint = step.cp, .time = s.clock});
      frames();
    }
    s.rt.input({.kind = EventKind::KeyUp, .key = step.key, .time = s.clock});
    frames();
  }
  s.ui.set_render_logging(false);
  EXPECTF(app == 0, "app components rendered while typing: %s", app_names.c_str());
  EXPECT(total > 0);
  if (test::verbose())
    printf("  %u keystrokes: %u component renders, %u of them the app's\n", (unsigned)IW_COUNT(steps), total, app);
#endif
  s.key(platform::Key::Escape);
  s.ui.unmount();
}

// The palette is a dialog around the Command component: a combobox that controls a listbox of
// grouped options.
TEST(files_palette_roles) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-roles");
  const char* names[] = {"a.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  Element* box = palette_open(s);
  REQUIRE(box);
  EXPECT(s.query_by_role(Role::Dialog, "Command palette") == box);
  ui::testing::Queries in = s.within(box);
  Element* combobox = in.get_by_role(Role::Combobox, kPaletteSearch);
  Element* listbox = in.get_by_role(Role::ListBox, kPaletteSearch);
  REQUIRE(combobox && listbox);
  const Attr* controls = find_attr(combobox, "aria-controls");
  REQUIRE(controls);
  EXPECT_EQ(controls->value, find_attr(listbox, "id")->value);
  EXPECT(in.get_by_role(Role::Group, "Commands") != nullptr);
  EXPECT(in.query_all_by_role(Role::Option).len > 10);
  s.key(platform::Key::Escape);
  s.ui.unmount();
}

// A command acts on what was selected when it was chosen. Here the watcher reports the selected
// a.txt gone between Enter and the palette's close: Delete does not run (b.txt took the cursor),
// and the status says why. A command chosen with nothing changing runs.
TEST(files_palette_selection_change_cancels) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-scope");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  files::click_row(&f.m, f.row_of("a.txt"), 0);
  s.act();
  REQUIRE(f.selected("a.txt"));
  REQUIRE(palette_open(s));
  palette_search(s, "delete");
  REQUIRE_EQ(palette_active(s).str(), "Delete");
  using platform::EventKind;
  s.rt.input({.kind = EventKind::KeyDown, .key = platform::Key::Enter, .time = s.clock});
  remove_tree(d.at("a.txt"));
  constexpr Str gone = "a.txt";
  fs::Change removed{.kind = fs::ChangeKind::Removed, .entry = {.name_ptr = gone.ptr, .name_len = (u32)gone.len()}};
  files::on_change(f.view(), {&removed, 1});
  s.act();
  s.rt.input({.kind = EventKind::KeyUp, .key = platform::Key::Enter, .time = s.clock});
  s.act();
  EXPECT(palette_box(s) == nullptr);
  EXPECT_EQ(f.m.ops.len, 0u);
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));  // a Delete that ran would be done here
  EXPECT(exists(d.at("b.txt")));
  EXPECTF(find(f.m.status.str(), "did not run") >= 0, "status: %s", f.m.status.c_str());
  // On macOS, FSEvents (SinceNow) can flush a stale Added("a.txt") from make_files before
  // delivering the real Removed("a.txt") from remove_tree above; wait until the removal settles.
  EXPECT(wait_for([&] { return f.rows().str() == "b.txt"; }));
  s.act();
  REQUIRE(palette_open(s));
  palette_search(s, "copy path");
  REQUIRE_EQ(palette_active(s).str(), "Copy path");
  s.key(platform::Key::Enter);
  EXPECT_EQ(f.host.clip_text.str(), d.at("b.txt"));
  s.ui.unmount();
}

// A file saved over the selected one between the choice and the run (an editor writes a temporary
// file and renames it over a.txt: the watcher reports a.txt Added) is another file: Delete does not
// run and the new a.txt stays. With a new file id, then with the same one, as on a volume without
// file ids (FAT32, network shares), where the row's replacement tells.
TEST(files_palette_replaced_file_cancels) {
  for (u32 same_id = 0; same_id < 2; same_id++) {
    Fixture f;
    ArenaScope scope(scratch());
    TempDir d("files-ui-palette-replaced");
    const char* names[] = {"a.txt", "b.txt"};
    make_files(d, names, IW_COUNT(names));
    files::tab_open(&f.m, d.str());
    REQUIRE(f.wait_listed());
    g_ui_model = &f.m;
    ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
    s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    g_ui_rt = &s.rt;
    s.mount(FilesPage);
    s.act();
    files::click_row(&f.m, f.row_of("a.txt"), 0);
    s.act();
    REQUIRE(f.selected("a.txt"));
    REQUIRE(palette_open(s));
    palette_search(s, "delete");
    REQUIRE_EQ(palette_active(s).str(), "Delete");
    using platform::EventKind;
    s.rt.input({.kind = EventKind::KeyDown, .key = platform::Key::Enter, .time = s.clock});
    REQUIRE(write_file(d.at("a.txt"), "saved"));
    fs::Entry saved = *f.view()->row(f.row_of("a.txt"));
    saved.size = 5;
    if (!same_id) saved.id++;
    fs::Change added{.kind = fs::ChangeKind::Added, .entry = saved};
    files::on_change(f.view(), {&added, 1});
    REQUIRE(f.selected("a.txt"));
    s.act();
    s.rt.input({.kind = EventKind::KeyUp, .key = platform::Key::Enter, .time = s.clock});
    s.act();
    EXPECT(palette_box(s) == nullptr);
    EXPECTF(f.m.ops.len == 0, "same id: %u", same_id);
    EXPECT(wait_for([&] { return f.m.ops.len == 0; }));  // a Delete that ran would be done here
    String text;
    EXPECTF(read_file(d.at("a.txt"), &text) && text.str() == "saved", "same id: %u", same_id);
    EXPECTF(find(f.m.status.str(), "did not run") >= 0, "status: %s", f.m.status.c_str());
    s.ui.unmount();
  }
}

// The same with one watcher batch that removes a.txt and brings a new a.txt with the same file id
// (0 for both on a volume without file ids, such as FAT32 or a network share): an editor renames
// its temporary file over a.txt. The target is the cursor row alone (Ctrl+Space took the selection
// off a.txt), and the cursor stays at its row, now the new a.txt. Delete does not run, whether the
// new a.txt comes Added, Modified or Renamed from tmp.txt.
TEST(files_palette_replaced_in_one_batch_cancels) {
  struct Case {
    fs::ChangeKind kind;
    Str old_name;
    const char* what;
  };
  const Case cases[] = {{fs::ChangeKind::Added, {}, "Removed a.txt, Added a.txt"},
                        {fs::ChangeKind::Modified, {}, "Removed a.txt, Modified a.txt"},
                        {fs::ChangeKind::Renamed, "tmp.txt", "Removed a.txt, Renamed tmp.txt -> a.txt"}};
  for (const Case& c : cases) {
    Fixture f;
    ArenaScope scope(scratch());
    TempDir d("files-ui-palette-batch");
    const char* names[] = {"a.txt", "b.txt"};
    make_files(d, names, IW_COUNT(names));
    files::tab_open(&f.m, d.str());
    REQUIRE(f.wait_listed());
    g_ui_model = &f.m;
    ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
    s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    g_ui_rt = &s.rt;
    s.mount(FilesPage);
    s.act();
    files::click_row(&f.m, f.row_of("a.txt"), 0);
    files::toggle_cursor(&f.m);
    s.act();
    REQUIRE_EQ(f.view()->selection.count, 0u);
    REQUIRE_EQ(f.view()->cursor, f.row_of("a.txt"));
    REQUIRE(palette_open(s));
    palette_search(s, "delete");
    REQUIRE_EQ(palette_active(s).str(), "Delete");
    using platform::EventKind;
    s.rt.input({.kind = EventKind::KeyDown, .key = platform::Key::Enter, .time = s.clock});
    constexpr Str name = "a.txt";
    fs::Change batch[2];
    batch[0] = {.kind = fs::ChangeKind::Removed, .entry = {.name_ptr = name.ptr, .name_len = (u32)name.len()}};
    batch[1] = {.kind = c.kind, .entry = *f.view()->row(f.row_of(name)), .old_name = c.old_name};
    files::on_change(f.view(), {batch, 2});
    REQUIRE_EQ(f.view()->cursor, f.row_of(name));
    s.act();
    s.rt.input({.kind = EventKind::KeyUp, .key = platform::Key::Enter, .time = s.clock});
    s.act();
    EXPECT(palette_box(s) == nullptr);
    EXPECTF(f.m.ops.len == 0, "%s", c.what);
    EXPECT(wait_for([&] { return f.m.ops.len == 0; }));  // a Delete that ran would be done here
    EXPECTF(exists(d.at("a.txt")), "%s", c.what);
    EXPECTF(find(f.m.status.str(), "did not run") >= 0, "%s: status: %s", c.what, f.m.status.c_str());
    s.ui.unmount();
  }
}

// Undo chosen in the palette undoes the operation it named, not a newer one alike: a copy of a, b
// and z, its a and z then deleted outside the app, and a copy of a, c and z that finishes between
// the choice and the run. Undo does not run, so c.txt stays.
TEST(files_palette_undo_newer_operation_cancels) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-undo");
  const char* names[] = {"S/", "D/", "S/a.txt", "S/b.txt", "S/c.txt", "S/z.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.at("D"));
  REQUIRE(f.wait_listed());
  auto copy = [&](Str second) {
    Str sources[] = {d.at("S/a.txt"), d.at(second), d.at("S/z.txt")};
    files::op_launch(&f.m, {.sources = {sources, IW_COUNT(sources)}, .target = d.at("D")}, "Copy");
    return wait_for([&] { return f.m.ops.len == 0; });
  };
  REQUIRE(copy("S/b.txt"));
  REQUIRE(exists(d.at("D/b.txt")));
  remove_tree(d.at("D/a.txt"));
  remove_tree(d.at("D/z.txt"));
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  REQUIRE(palette_open(s));
  palette_search(s, "undo");
  REQUIRE_EQ(palette_active(s).str(), "Undo copy");
  using platform::EventKind;
  s.rt.input({.kind = EventKind::KeyDown, .key = platform::Key::Enter, .time = s.clock});
  REQUIRE(copy("S/c.txt"));
  s.act();
  s.rt.input({.kind = EventKind::KeyUp, .key = platform::Key::Enter, .time = s.clock});
  s.act();
  EXPECT(palette_box(s) == nullptr);
  EXPECT(wait_for([&] { return f.m.ops.len == 0; }));  // an Undo that ran would be done here
  EXPECT(exists(d.at("D/c.txt")));
  EXPECT(exists(d.at("D/b.txt")));
  EXPECTF(find(f.m.status.str(), "did not run") >= 0, "status: %s", f.m.status.c_str());
  s.ui.unmount();
}

// While the palette is open the window's keys wait, also once a click on its heading moved the
// focus off the search: Backspace and Alt+Up stay in the folder. Closed, Backspace goes up.
TEST(files_palette_holds_window_keys) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-hold");
  const char* names[] = {"Sub/", "a.txt"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_file(fs::path_join(scratch(), d.at("Sub"), "y.txt"), "y"));
  files::tab_open(&f.m, d.at("Sub"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  auto shows = [&](Str path) {
    Tab* t = files::active_tab(&f.m);
    return t && !t->pending && files::same_path(files::tab_path(t), path);
  };
  REQUIRE(palette_open(s));
  Element* heading = s.within(palette_box(s)).query_by_role(Role::Group, "Commands");
  REQUIRE(heading && heading->first);
  s.click(heading->first);
  REQUIRE(palette_box(s));
  REQUIRE(s.doc.focus != palette_input(s));
  s.key(platform::Key::Backspace);
  s.key(platform::Key::Up, platform::ModAlt);
  EXPECT(shows(d.at("Sub")));
  EXPECT(palette_box(s) != nullptr);
  s.key(platform::Key::Escape);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(s.doc.focus == file_list(s));
  s.key(platform::Key::Backspace);
  EXPECT(wait_for([&] { return f.listed() && shows(d.str()); }));
  s.ui.unmount();
}

// A dialog holds the window's shortcuts as the palette does (any modal layer: Document::modal).
// With the Delete dialog open and its button focused, Ctrl+T, Backspace, Alt+Up, Alt+Left and the
// mouse's back button do nothing; once Escape closes it, Backspace goes up again.
TEST(files_dialog_holds_window_keys) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-dialog-hold");
  const char* names[] = {"Sub/", "a.txt"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_file(fs::path_join(scratch(), d.at("Sub"), "y.txt"), "y"));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, d.at("Sub"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  auto shows = [&](Str path) {
    Tab* t = files::active_tab(&f.m);
    return t && !t->pending && files::same_path(files::tab_path(t), path);
  };
  REQUIRE(shows(d.at("Sub")));
  Element* list = file_list(s);
  REQUIRE(list);
  s.click(row_element(list, "y.txt"));
  REQUIRE(f.selected("y.txt"));
  s.focus(list);
  s.key(platform::Key::Delete, platform::ModShift);
  Element* dialog = s.query_by_test_id("delete-dialog");
  REQUIRE(dialog);
  REQUIRE(s.doc.focus == s.query_by_test_id("confirm-delete"));
  u32 tabs = f.m.tabs.len;
  s.key(platform::Key::T, kPaletteMod);
  s.key(platform::Key::Backspace);
  s.key(platform::Key::Up, platform::ModAlt);
  s.key(platform::Key::Left, platform::ModAlt);
  s.press(dialog, platform::MouseButton::X1);
  s.act();
  EXPECT_EQ(f.m.tabs.len, tabs);
  EXPECT(shows(d.at("Sub")));
  EXPECT(s.query_by_test_id("delete-dialog") != nullptr);
  EXPECT(exists(fs::path_join(scratch(), d.at("Sub"), "y.txt")));
  s.key(platform::Key::Escape);
  EXPECT(s.query_by_test_id("delete-dialog") == nullptr);
  EXPECT(s.doc.focus == file_list(s));
  s.key(platform::Key::Backspace);
  EXPECT(wait_for([&] { return f.listed() && shows(d.str()); }));
  s.ui.unmount();
}

// The mouse's back and forward buttons on the palette's backdrop, or on a dialog's, keep it open
// and stay in the folder: the press dismisses nothing, so the release is still the layer's. A left
// click there closes the palette as before.
TEST(files_palette_side_buttons_keep_it_open) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-side");
  const char* names[] = {"Sub/", "a.txt"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_file(fs::path_join(scratch(), d.at("Sub"), "y.txt"), "y"));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, d.at("Sub"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  auto shows = [&](Str path) {
    Tab* t = files::active_tab(&f.m);
    return t && !t->pending && files::same_path(files::tab_path(t), path);
  };
  const platform::MouseButton sides[] = {platform::MouseButton::X1, platform::MouseButton::X2};
  const V2 backdrop = {20, 680};
  REQUIRE(palette_open(s));
  for (platform::MouseButton b : sides) {
    s.pointer_down(backdrop, b);
    s.pointer_up(backdrop, b);
    EXPECT(palette_box(s) != nullptr);
    EXPECT(shows(d.at("Sub")));
  }
  s.click_at(backdrop);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(shows(d.at("Sub")));
  Element* list = file_list(s);
  REQUIRE(list);
  s.click(row_element(list, "y.txt"));
  s.focus(list);
  s.key(platform::Key::Delete, platform::ModShift);
  REQUIRE(s.query_by_test_id("delete-dialog"));
  for (platform::MouseButton b : sides) {
    s.pointer_down(backdrop, b);
    s.pointer_up(backdrop, b);
    EXPECT(s.query_by_test_id("delete-dialog") != nullptr);
    EXPECT(shows(d.at("Sub")));
  }
  s.key(platform::Key::Escape);
  EXPECT(s.query_by_test_id("delete-dialog") == nullptr);
  EXPECT(exists(fs::path_join(scratch(), d.at("Sub"), "y.txt")));
  s.ui.unmount();
}

// A place that cannot open keeps the filter with the folder it filters; a folder that opens
// clears it, once it shows.
TEST(files_palette_failed_place_keeps_filter) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-gone");
  const char* names[] = {"Gone/", "Sub/", "a.txt", "b.png"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_file(fs::path_join(scratch(), d.at("Sub"), "c.png"), "c"));
  files::tab_open(&f.m, d.at("Gone"));
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  using ui::testing::Role;
  remove_tree(d.at("Gone"));
  files::set_filter(&f.m, ".txt");
  s.act();
  REQUIRE_EQ(f.rows().str(), "a.txt");
  REQUIRE(palette_open(s));
  palette_search(s, "gone");
  REQUIRE_EQ(palette_active(s).str(), "Gone");
  s.key(platform::Key::Enter);
  Tab* t = files::active_tab(&f.m);
  REQUIRE(t);
  EXPECT(wait_for([&] { return !t->pending; }));
  s.act();
  EXPECT(f.m.status_error);
  EXPECT(files::same_path(files::tab_path(t), d.str()));
  EXPECT_EQ(f.m.filter.str(), ".txt");
  REQUIRE(s.query_by_role(Role::Textbox, "Filter"));
  EXPECT_EQ(ui::testing::value(s.get_by_role(Role::Textbox, "Filter")), ".txt");
  EXPECT_EQ(f.rows().str(), "a.txt");
  files::navigate(&f.m, d.at("Sub"));
  EXPECT_EQ(f.m.filter.str(), ".txt");
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT_EQ(f.m.filter.str(), "");
  EXPECT_EQ(ui::testing::value(s.get_by_role(Role::Textbox, "Filter")), "");
  EXPECT_EQ(f.rows().str(), "c.png");
  s.ui.unmount();
}

// The palette asks the system whether the clipboard holds files when it opens, then only when the
// window is activated or the clipboard's change count moves: not at each render, so a folder
// listing under it asks nothing.
TEST(files_palette_paste_reads) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-paste");
  const char* names[] = {"Sub/", "a.txt"};
  make_files(d, names, IW_COUNT(names));
  for (u32 i = 0; i < 300; i++) {
    char name[24];
    snprintf(name, sizeof name, "f%03u.txt", i);
    REQUIRE(write_file(fs::path_join(scratch(), d.at("Sub"), cstr(name)), "x"));
  }
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  auto disabled = [&](Str label) {
    Element* option = palette_option(s, label);
    const Attr* a = option ? find_attr(option, "aria-disabled") : nullptr;
    return a && a->value == "true";
  };
  u32 calls = f.host.has_files_calls;
  REQUIRE(palette_open(s));
  EXPECT_EQ(f.host.has_files_calls - calls, 1u);
  EXPECT(palette_option(s, "Paste") && disabled("Paste"));
  calls = f.host.has_files_calls;
  files::navigate(&f.m, d.at("Sub"));
  REQUIRE(wait_for([&] {
    s.act();
    return f.listed();
  }));
  s.act();
  REQUIRE_EQ(f.view()->count(), 300u);
  EXPECT_EQ(f.host.has_files_calls - calls, 0u);
  // Another app copies files while the window is inactive: activation reads them.
  Str a = d.at("a.txt");
  external_clip(&f.host, {&a, 1}, false);
  calls = f.host.has_files_calls;
  s.rt.input({.kind = platform::EventKind::FocusOut, .time = s.clock});
  s.act();
  s.rt.input({.kind = platform::EventKind::FocusIn, .time = s.clock});
  s.act();
  EXPECT_EQ(f.host.has_files_calls - calls, 1u);
  EXPECT(palette_option(s, "Paste") && !disabled("Paste"));
  // The clipboard empties under it: the next model notification reads it, once per change.
  external_clip(&f.host, {}, false);
  calls = f.host.has_files_calls;
  files::notify(&f.m, files::ChangedOps);
  s.act();
  EXPECT_EQ(f.host.has_files_calls - calls, 1u);
  EXPECT(disabled("Paste"));
  files::notify(&f.m, files::ChangedOps);
  s.act();
  EXPECT_EQ(f.host.has_files_calls - calls, 1u);
  s.key(platform::Key::Escape);
  s.ui.unmount();
}

// Copying or cutting the palette's search text puts that text on the clipboard instead of the
// files: Paste turns off, read once after each copy. The screen's text clipboard stands for the
// system's here: a text write empties the files.
TEST(files_palette_paste_after_copy) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-copy");
  const char* names[] = {"a.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  auto text_write = s.rt.text_input.host.clipboard_write;
  s.rt.text_input.host.clipboard_write = [w = &text_write, h = &f.host](Str text, platform::Selection which) {
    if (which == platform::Selection::Clipboard) external_clip(h, {}, false);
    return (*w)(text, which);
  };
  s.mount(FilesPage);
  s.act();
  auto disabled = [&](Str label) {
    Element* option = palette_option(s, label);
    const Attr* a = option ? find_attr(option, "aria-disabled") : nullptr;
    return a && a->value == "true";
  };
  Str a = d.at("a.txt");
  auto files_again = [&] {
    external_clip(&f.host, {&a, 1}, false);
    s.rt.input({.kind = platform::EventKind::FocusOut, .time = s.clock});
    s.act();
    s.rt.input({.kind = platform::EventKind::FocusIn, .time = s.clock});
    s.act();
    return palette_option(s, "Paste") && !disabled("Paste");
  };
  external_clip(&f.host, {&a, 1}, false);
  REQUIRE(palette_open(s));
  REQUIRE(palette_option(s, "Paste") && !disabled("Paste"));
  palette_search(s, "paste");
  REQUIRE_EQ(palette_active(s).str(), "Paste");
  u32 calls = f.host.has_files_calls;
  s.key(platform::Key::A, kPaletteMod);
  s.key(platform::Key::C, kPaletteMod);
  EXPECT_EQ(s.clipboard.str(), "paste");
  EXPECT_EQ(f.host.has_files_calls - calls, 1u);
  EXPECT(disabled("Paste"));
#if !IW_OS_MACOS
  REQUIRE(files_again());
  calls = f.host.has_files_calls;
  s.key(platform::Key::Insert, platform::ModCtrl);
  EXPECT_EQ(f.host.has_files_calls - calls, 1u);
  EXPECT(disabled("Paste"));
#endif
  REQUIRE(files_again());
  calls = f.host.has_files_calls;
  s.key(platform::Key::X, kPaletteMod);
  EXPECT_EQ(ui::testing::value(palette_input(s)), "");
  EXPECT_EQ(f.host.has_files_calls - calls, 1u);
  EXPECT(disabled("Paste"));
  s.key(platform::Key::Escape);
  s.ui.unmount();
  s.rt.text_input.host.clipboard_write = text_write;
}

// Recent folders that share a name show their parent's: "Work (Client)" is found by "client".
TEST(files_palette_recent_duplicates) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-dupes");
  const char* names[] = {"Client/", "Other/"};
  make_files(d, names, IW_COUNT(names));
  Str client = fs::path_join(scratch(), d.at("Client"), "Work");
  Str other = fs::path_join(scratch(), d.at("Other"), "Work");
  REQUIRE(make_dir(client));
  REQUIRE(make_dir(other));
  files::tab_open(&f.m, client);
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, other);
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  REQUIRE(palette_open(s));
  EXPECT_EQ(palette_options(s, "Recent").str(), "Work (Other)|Work (Client)");
  palette_search(s, "client");
  REQUIRE_EQ(palette_options(s).str(), "Work (Client)");
  REQUIRE_EQ(palette_active(s).str(), "Work (Client)");
  s.key(platform::Key::Enter);
  EXPECT(palette_box(s) == nullptr);
  EXPECT(wait_for([&] {
    Tab* t = files::active_tab(&f.m);
    return f.listed() && t && files::same_path(files::tab_path(t), client);
  }));
  s.ui.unmount();
}

// The last tier compares whole characters: a query character of several bytes matches only the
// same character, not one that shares its first bytes. ASCII folds case as before.
TEST(files_palette_rank_code_points) {
  using ui::components::CommandRank;
  constexpr Str a_ya = "\xE3\x81\x82\xE3\x82\x84";
  EXPECT(files::palette_rank(a_ya, "\xE3\x81\x84") == CommandRank::Hidden);
  EXPECT(files::palette_rank(a_ya, "\xE3\x82\x84") == CommandRank::Third);
  EXPECT(files::palette_rank("\xC3\xA9t\xC3\xA9", "\xC3\xA9\xC3\xA9") == CommandRank::Third);
  EXPECT(files::palette_rank("New folder", "nf") == CommandRank::Second);
  EXPECT(files::palette_rank("Sort by name", "srt") == CommandRank::Third);
  EXPECT(files::palette_rank("Paste", "pa") == CommandRank::First);
  EXPECT(files::palette_rank("Paste", "PA") == CommandRank::First);
  EXPECT(files::palette_rank("Paste", "xyz") == CommandRank::Hidden);
}

// A byte that starts no valid UTF-8 character is a character of its own (one byte): the letters
// after it still match. Valid characters keep matching whole.
TEST(files_palette_rank_malformed_bytes) {
  using ui::components::CommandRank;
  EXPECT(files::palette_rank("a\xE9" "bc", "ac") == CommandRank::Third);
  EXPECT(files::palette_rank("a\xF0" "bcd", "ad") == CommandRank::Third);
  EXPECT(files::palette_rank("a\xC3\xA9" "bc", "ac") == CommandRank::Third);
  EXPECT(files::palette_rank("a\xC3\xA9" "bc", "a\xC3\xA9" "c") == CommandRank::Third);
  EXPECT(files::palette_rank("a\xC3\xA9" "bc", "a\xC3" "c") == CommandRank::Hidden);
}

// A palette never opened costs nothing: none of its components renders, at startup or while the
// filter is typed in, and it adds no listener to the document. -v prints what the filter's own
// typing allocates. In the list or the grid (view).
static void palette_closed_costs_nothing(files::ViewMode view) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-palette-closed");
  const char* names[] = {"alpha.txt", "beta.txt", "gamma.txt"};
  make_files(d, names, IW_COUNT(names));
  f.m.settings.view = view;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  // As files_palette_typing_allocates_nothing: a small undo history fills within the setup rounds.
  constexpr u32 history_limit = 11;
  s.rt.text_input.options.undo_records = history_limit;
  u32 renders = 0;
  String rendered;
  auto frames = [&] {
    for (u32 i = 0; i < 100 && s.rt.pending(); i++) {
      s.rt.frame(s.canvas);
#if IW_DEBUG
      for (const RenderEntry& r : s.ui.render_log())
        if (palette_render(r)) {
          renders++;
          rendered.appendf("%.*s@%s:%u ", (int)r.component.len(), r.component.ptr, r.site.file ? r.site.file : "?",
                           r.site.line);
        }
#endif
    }
  };
#if IW_DEBUG
  s.ui.set_render_logging(true);
#endif
  s.rt.mount(FilesPage);
  frames();
#if IW_DEBUG
  s.ui.set_render_logging(false);
#endif
  s.act();
  EXPECTF(renders == 0, "rendered at startup: %s", rendered.c_str());
  REQUIRE(s.doc.event_state);
  u32 keys = 0;
  for (const EventState::Listener& l : s.doc.event_state->listeners)
    if (l.type == EventType::KeyDown && !l.capture) keys++;
  // The window's shortcuts, and the overlays' Escape once an overlay ran.
  EXPECT_EQ(keys, 1u + (s.doc.overlay_state ? 1u : 0u));
  Element* filter = s.get_by_role(ui::testing::Role::Textbox, "Filter");
  REQUIRE(filter);
  s.focus(filter);
  REQUIRE(s.doc.focus == filter);
  using platform::EventKind;
  using platform::Key;
  constexpr Str word = "alphazzzzz";
  // Ten characters typed, then ten Backspaces: press(0) to press(19) is a round.
  auto press = [&](u32 i) {
    bool typing = i < word.len();
    Key key = typing ? (Key)((u16)Key::A + (u16)(word[i] - 'a')) : Key::Backspace;
    EventResult down = s.rt.input({.kind = EventKind::KeyDown, .key = key, .time = s.clock});
    frames();
    if (typing && !down.prevented) {
      s.rt.input({.kind = EventKind::Text, .codepoint = (u32)word[i], .time = s.clock});
      frames();
    }
    s.rt.input({.kind = EventKind::KeyUp, .key = key, .time = s.clock});
    frames();
  };
  auto round = [&] {
    for (u32 i = 0; i < 2 * word.len(); i++) press(i);
  };
  constexpr u32 fill_rounds = (history_limit + 1) / 2, warm_rounds = 2;
  for (u32 r = 0; r < fill_rounds; r++) round();
  REQUIRE_EQ(ui::testing::value(s.doc.focus), "");
  u64 allocs = heap_alloc_count();
  for (u32 r = 0; r < warm_rounds; r++) round();
  allocs = heap_alloc_count() - allocs;
  EXPECT_EQ(ui::testing::value(s.doc.focus), "");
  if (test::verbose())
    printf("  %u warm filter keystrokes in the %s, palette closed: %llu allocations\n",
           (unsigned)(warm_rounds * 2 * word.len()), view == files::ViewMode::Grid ? "grid" : "list",
           (unsigned long long)allocs);
  // The rows the filter hides leave their cells' blocks to the rows coming back, and the empty
  // folder's message stays mounted (hidden while rows show). In the grid, so do the cards that leave
  // a line that stays ("al" takes beta and gamma from alpha's line) and the pinned group heading.
  EXPECTF(allocs == 0, "%llu allocations in %u warm filter keystrokes", (unsigned long long)allocs,
          (unsigned)(warm_rounds * 2 * word.len()));
  // The message (the grid's title) is one element: hidden while rows show, shown while nothing
  // matches ("alphaz").
  auto shown = [](const Element* el) {
    for (const Element* p = el; p; p = p->parent)
      if (!p->style || p->style->layout.display == Display::None) return false;
    return el != nullptr;
  };
  Element* message = s.query_by_text("This folder is empty");
  EXPECT(message && !shown(message));
  for (u32 i = 0; i < 6; i++) press(i);
  EXPECT(s.query_by_text("No items match the filter") == message && shown(message));
  for (u32 i = 6; i < 2 * word.len(); i++) press(i);
  EXPECT(s.query_by_text("This folder is empty") == message && !shown(message));
#if IW_DEBUG
  renders = 0;
  rendered.clear();
  s.ui.set_render_logging(true);
  round();
  s.ui.set_render_logging(false);
  EXPECTF(renders == 0, "rendered while the filter was typed in: %s", rendered.c_str());
#endif
  s.ui.unmount();
}

TEST(files_palette_closed_costs_nothing) { palette_closed_costs_nothing(files::ViewMode::List); }

// The grid's twin: its empty folder message (an icon, two lines, a button) stays mounted as the
// list's. -v prints what its typing allocates.
TEST(files_palette_closed_costs_nothing_in_grid) { palette_closed_costs_nothing(files::ViewMode::Grid); }

// The hints name the platform's keys: Cmd and Option on macOS, Ctrl and Alt elsewhere.
TEST(files_palette_hint_names) {
  struct Case {
    Str hint, mac, other;
  };
  const Case cases[] = {{"Ctrl+Shift+N", "Cmd+Shift+N", "Ctrl+Shift+N"},
                        {"Alt+Left", "Option+Left", "Alt+Left"},
                        {"Alt+Enter", "Option+Enter", "Alt+Enter"},
                        {"Ctrl+Shift+PageDown", "Cmd+Shift+PageDown", "Ctrl+Shift+PageDown"},
                        {"Shift+Del", "Shift+Del", "Shift+Del"},
                        {"F2", "F2", "F2"},
                        {"", "", ""}};
  for (const Case& c : cases) {
    EXPECT_EQ(files::palette_key_hint(c.hint, true).str(), c.mac);
    EXPECT_EQ(files::palette_key_hint(c.hint, false).str(), c.other);
  }
}

// The context menus' shortcut hints name the platform's keys as the palette's do: the tab's menu,
// a row's and the folder background's.
TEST(files_ui_context_menu_hint_names) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-menu-hints");
  const char* names[] = {"one.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  // The open menu's hints, and the expected ones in the platform's names, joined by '|'.
  auto shown = [&] {
    String out;
    if (Element* menu = s.query_by_test_id("context-menu"))
      for (Element* item : s.within(menu).query_all_by_role(ui::testing::Role::MenuItem))
        if (Element* hint = find_slot(item, "context-menu-shortcut")) {
          if (out.len()) out.append('|');
          out.append(ui::testing::text_content(hint).str());
        }
    return out;
  };
  auto platform_names = [](const Str* hints, u32 n) {
    String out;
    for (u32 i = 0; i < n; i++) {
      if (out.len()) out.append('|');
      out.append(files::palette_key_hint(hints[i]).str());
    }
    return out;
  };
  files::menu_open_tab(&f.m, {200, 20}, files::active_tab(&f.m)->id);
  s.act();
  const Str tab[] = {"Ctrl+T", "Ctrl+W"};
  EXPECT_EQ(shown().str(), platform_names(tab, IW_COUNT(tab)).str());
  files::menu_close(&f.m);
  s.act();
  s.press(row_element(list, "one.txt"), platform::MouseButton::Right);
  const Str row[] = {"Enter", "Ctrl+X", "Ctrl+C", "Ctrl+Shift+C", "F2", "Del", "Alt+Enter"};
  EXPECT_EQ(shown().str(), platform_names(row, IW_COUNT(row)).str());
  files::menu_close(&f.m);
  s.act();
  files::menu_open(&f.m, {400, 400}, false);
  s.act();
  const Str background[] = {"Ctrl+V", "Ctrl+Z", "Ctrl+Shift+N", "F5", "Ctrl+H"};
  EXPECT_EQ(shown().str(), platform_names(background, IW_COUNT(background)).str());
  files::menu_close(&f.m);
  s.act();
  s.ui.unmount();
}

static files::ListLink g_link;
static Node* FilesPageLinked() {
  return files::FilesApp(files::FilesAppProps{g_ui_model, g_ui_rt, nullptr, &g_link});
}

// A press on a selected row that moves past the slop drags the whole selection out (it stays
// selected); a press on it that does not move selects that row alone on release. Drops over the
// window: a folder row takes them, the background is the folder shown, the rest refuses.
TEST(files_ui_drag_out_and_drop) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-dnd");
  const char* names[] = {"docs/", "one.txt", "two.txt", "three.txt"};
  make_files(d, names, IW_COUNT(names));
  TempDir other("files-ui-dnd-src");
  REQUIRE(write_file(other.at("x.txt"), "x"));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPageLinked);
  s.act();
  Element* list = file_list(s);
  REQUIRE(list);
  REQUIRE(g_link.list.scroller() == list);

  using namespace platform;
  constexpr u8 kAll = DropCopy | DropMove | DropLink;
  s.click(row_element(list, "one.txt"));
  files::click_row(&f.m, f.row_of("two.txt"), files::ClickToggle);
  s.act();
  // A small move stays a press; past the slop the drag starts (posted, after the dispatch).
  V2 at = center_of(s, row_element(list, "one.txt"));
  s.advance(1000);  // no double click with the click above
  s.pointer_down(at);
  s.pointer_move(at + V2{2, 1});
  test_fs::pump();
  EXPECT_EQ(f.host.drags, 0);
  s.pointer_move(at + V2{12, 6});
  EXPECT_EQ(f.host.drags, 0);
  EXPECT(wait_for([&] { return !f.m.drag_pending; }));  // the posted drag ran
  REQUIRE_EQ(f.host.drags, 1);
  EXPECT_EQ(f.host.dragged.len, 2);
  s.pointer_up(at + V2{12, 6});  // what the platform's MouseCancel ends
  s.act();
  EXPECT(f.selected("one.txt") && f.selected("two.txt"));
  files::drag_done(&f.m, DropNone, false);
  // A press on the selection without a move: that row alone, on release.
  s.advance(1000);
  s.pointer_down(at);
  EXPECT(f.selected("two.txt"));
  s.pointer_up(at);
  s.act();
  EXPECT(f.selected("one.txt") && !f.selected("two.txt"));
  EXPECT_EQ(f.host.drags, 1);

  // Another app's files over docs: a copy into it, the row shows the target.
  V2 docs = center_of(s, row_element(list, "docs"));
  auto drag = [&](EventKind k, V2 pos, u8 formats, const TransferData* data = nullptr) {
    platform::Event e{.kind = k, .pos = pos, .formats = formats, .effects = kAll, .data = data};
    u8 r = files::drop_event(&f.m, &s.doc, &g_link, e);
    s.act();
    return r;
  };
  EXPECT_EQ(drag(EventKind::DragEnter, docs, FormatFiles), DropCopy);
  EXPECT_EQ(f.m.drop_row, f.row_of("docs"));
  // Not files, or outside the list: refused, the target goes.
  EXPECT_EQ(drag(EventKind::DragOver, docs, FormatText), DropNone);
  EXPECT_EQ(f.m.drop_row, kNoRow);
  EXPECT_EQ(drag(EventKind::DragOver, {5, 5}, FormatFiles), DropNone);
  // The background below the rows: the folder shown.
  Rect box = s.box(list);
  V2 below{(box.x0 + box.x1) * 0.5f, box.y1 - 20};
  EXPECT_EQ(drag(EventKind::DragOver, below, FormatFiles), DropCopy);
  EXPECT_EQ(f.m.drop_row, kNoRow);
  EXPECT_EQ(drag(EventKind::DragOver, docs, FormatFiles), DropCopy);
  EXPECT_EQ(f.m.drop_row, f.row_of("docs"));
  EXPECT_EQ(drag(EventKind::DragLeave, docs, 0), DropNone);
  EXPECT_EQ(f.m.drop_row, kNoRow);
  Str x = other.at("x.txt");
  TransferData td;
  td.files = {&x, 1};
  EXPECT_EQ(drag(EventKind::DragOver, docs, FormatFiles), DropCopy);
  EXPECT_EQ(drag(EventKind::Drop, docs, FormatFiles, &td), DropCopy);
  EXPECT_EQ(f.m.drop_row, kNoRow);
  EXPECT(wait_for([&] { return f.m.ops.len == 0 && exists(d.at("docs/x.txt")); }));
  EXPECT(exists(other.at("x.txt")));
  s.ui.unmount();
  g_link = {};
}

// ---------------------------------------------------------------------------------------------
// IW_FILES_SHOTS optionally saves PNGs of the v1 walkthrough's private fixture. The separate
// design review also needs IW_FILES_SHOTS_DIR: a demo folder with Documents\Projects, Pictures,
// Downloads, Desktop, Music, and Documents\Projects\Q3 roadmap\Empty.

static bool shot_settle(ui::testing::Screen& s) {
  u64 start = s.clock;
  for (u32 i = 0; i < 4096; i++) {
    s.act();
    if (s.errors) return false;
    u64 due = s.rt.stats.paint.wake_at, timer;
    if (s.ui.next_timer(&timer) && (!due || timer < due)) due = timer;
    if (u64 blink = text_input_wake_at(&s.rt.text_input); blink && (!due || blink < due)) due = blink;
    if (!due) return true;
    if (due <= s.clock || due - start > 60000ull * 1000000) return true;
    s.advance((due - s.clock) * 1e-6);
  }
  return true;
}

static bool shot_save(ui::testing::Screen& s, Str dir, const char* name, RectI crop) {
  if (!shot_settle(s)) return false;
  RectI viewport{0, 0, (i32)s.doc.viewport.x, (i32)s.doc.viewport.y};
  RectI area = crop.empty() ? viewport : intersect(viewport, crop);
  if (area.empty()) return false;
  u32 w = (u32)area.w(), h = (u32)area.h();
  Array<u8> px;
  if (!s.canvas->read_pixels(area, px.push_uninit(w * h * 4))) return false;
  Slice<const u8> png = platform::util::png_encode_rgba(scratch(), px.data, w, h, w * 4);
  Str path = fs::path_join(scratch(), dir, cstr(name));
  printf("  %.*s\n", (int)path.len(), path.ptr);
  return file_write(path, png.data, png.len);
}

struct BackListing {
  ArenaScope scope{scratch()};
  PrivateOpLoop loop;
  fs::Entry entries[40];
  Fixture f;
  FolderView* v = heap_new<FolderView>();
  ui::testing::Screen s{ui::testing::ScreenOptions{.viewport = {1100, 480}}};
  Element* list = nullptr;

  explicit BackListing(bool early_last = false, f32 saved_offset = 0) {
    for (u32 i = 0; i < IW_COUNT(entries); i++) {
      u32 report = !early_last || i < 24 ? i : (i == 24 ? 39 : i - 1);
      Str name = files::arena_fmt(scratch(), "Report %02u", report);
      entries[i].name_ptr = name.ptr;
      entries[i].name_len = (u32)name.len();
    }
    auto* tab = heap_new<Tab>();
    f.m.tabs.push(tab);
    tab->pending = v;
    tab->pending_back = true;
    v->m = &f.m;
    v->tab = tab;
    v->id = f.m.next_id++;
    v->path.append("Reports");
    v->sort_ready = true;  // no listing: skip the directory identity lookup
    files::HistoryEntry saved;
    saved.scroll = saved_offset;
    saved.selected.append("Report 39");
    saved.selected.append('\0');
    saved.cursor.append("Report 39");
    files::restore_from(v, saved);
    files::on_batch(v, {entries, 25});  // Back now shows the first rows, before completion
    g_ui_model = &f.m;
    g_ui_rt = &s.rt;
    s.mount(FilesPage);
    s.act();
    list = file_list(s);
  }
  void wheel_before_frame(f32 dy) {
    Rect b = s.box(list);
    s.rt.input({.kind = platform::EventKind::Wheel, .pos = {(b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2}, .wheel = {0, dy}});
  }
  void merge() { files::on_batch(v, {entries + 25, 15}); }
  void finish() {
    files::on_done(v, {});
    s.act();
  }
  bool visible(Str name) {
    Element* el = row_element(list, name);
    if (!el) return false;
    Rect row = s.box(el), viewport = s.box(list);
    return row.h() > 0 && row.y0 >= viewport.y0 && row.y1 <= viewport.y1;
  }
};

TEST(files_back_input_between_batches) {
  enum class Input { None, End, Wheel };
  Input inputs[] = {Input::None, Input::End, Input::Wheel};
  for (Input input : inputs) {
    BackListing b;
    REQUIRE(b.list);
    if (input == Input::End) b.s.key(platform::Key::End);
    if (input == Input::Wheel) b.wheel_before_frame(-1);
    f32 offset = b.list->scroll().y;
    if (input != Input::None) REQUIRE(offset > 0);
    b.merge();
    b.finish();
    EXPECT_EQ(b.list->scroll().y, offset);
    EXPECT_EQ(b.v->scroll_y, offset);
    EXPECT_EQ(b.v->selection.count, 1u);
    if (input == Input::End) {
      EXPECT_EQ(b.v->cursor, 24u);
      EXPECT(b.v->selected(24) && !b.v->selected(39));
      EXPECT(b.visible("Report 24"));
    } else {
      EXPECT_EQ(b.v->cursor, 39u);
      EXPECT(b.v->selected(39));
      EXPECT(!b.visible("Report 39"));
    }
  }
}

TEST(files_back_cursor_only_between_batches) {
  BackListing b;
  REQUIRE(b.list);
#if IW_OS_MACOS
  b.s.key(platform::Key::End, platform::ModSuper);
#else
  b.s.key(platform::Key::End, platform::ModCtrl);
#endif
  REQUIRE_EQ(b.f.name_at(b.v->cursor), "Report 24");
  REQUIRE(b.visible("Report 24") && !b.v->selected(24));
  f32 offset = b.list->scroll().y;
  REQUIRE(offset > 0);
  b.merge();
  b.finish();
  if (test::verbose())
    printf("  Ctrl/Cmd+End: cursor %u, %u selected, Report 39 %sselected, scroll %.0f\n", b.v->cursor,
           b.v->selection.count, b.f.selected("Report 39") ? "" : "not ", b.list->scroll().y);
  EXPECT_EQ(b.f.name_at(b.v->cursor), "Report 24");
  EXPECT(b.visible("Report 24"));
  EXPECT_EQ(b.list->scroll().y, offset);
  EXPECT_EQ(b.v->scroll_y, offset);
  EXPECT_EQ(b.v->selection.count, 1u);
  EXPECT(b.f.selected("Report 39"));
}

enum class BackWheel { None, BeforeMerge, AfterMerge, AfterDone };

static void check_back_sorted_reveal(BackWheel scroll) {
  BackListing b(true);  // first batch: 00..23, 39; second: 24..38
  REQUIRE(b.list);
  b.s.key(platform::Key::End);
  REQUIRE_EQ(b.v->cursor, 24u);
  REQUIRE(b.f.selected("Report 39") && b.visible("Report 39"));
  f32 revealed = b.list->scroll().y;
  if (scroll == BackWheel::BeforeMerge) b.wheel_before_frame(1);
  b.merge();
  if (scroll == BackWheel::AfterMerge) b.wheel_before_frame(1);
  if (scroll == BackWheel::AfterDone) {
    files::on_done(b.v, {});
    b.wheel_before_frame(1);
  }
  bool wheel = scroll != BackWheel::None;
  f32 offset = b.list->scroll().y;
  if (wheel) REQUIRE(offset < revealed);
  b.s.act();
  auto check = [&] {
    EXPECT_EQ(b.v->cursor, 39u);
    EXPECT(b.f.selected("Report 39"));
    EXPECTF(b.visible("Report 39") == !wheel, "scroll %.0f, viewport %.0f, row 39 at %.0f", b.list->scroll().y,
            b.s.box(b.list).h(), 39 * files::kRowH);
    if (wheel) EXPECT_EQ(b.list->scroll().y, offset);
    EXPECT_EQ(b.v->scroll_y, b.list->scroll().y);
  };
  check();
  if (scroll != BackWheel::AfterDone) {
    b.finish();
    check();
  }
  if (test::verbose())
    printf("  End%s: Report 39 at row %u, %svisible, scroll %.0f -> %.0f\n", wheel ? " then wheel" : "",
           b.v->cursor, b.visible("Report 39") ? "" : "not ", revealed, b.list->scroll().y);
}

TEST(files_back_reveal_after_sorted_batch) { check_back_sorted_reveal(BackWheel::None); }
TEST(files_back_wheel_after_reveal) {
  check_back_sorted_reveal(BackWheel::BeforeMerge);
  check_back_sorted_reveal(BackWheel::AfterMerge);
  check_back_sorted_reveal(BackWheel::AfterDone);
}

TEST(files_back_end_after_unframed_wheel) {
  BackListing b(true);
  REQUIRE(b.list);
  b.s.key(platform::Key::End);
  REQUIRE(b.f.selected("Report 39") && b.visible("Report 39"));
  f32 first_end = b.list->scroll().y;
  b.merge();
  b.wheel_before_frame(1);
  f32 model = b.v->scroll_y, wheel = b.list->scroll().y;
  REQUIRE(wheel < first_end);
  b.s.key(platform::Key::End);  // keydown before the wheel notification or batch layout
  EXPECT(b.visible("Report 39"));
  b.finish();
  EXPECT_EQ(b.f.name_at(b.v->cursor), "Report 39");
  EXPECT(b.f.selected("Report 39") && b.visible("Report 39"));
  EXPECT_EQ(b.v->scroll_y, b.list->scroll().y);
  if (test::verbose())
    printf("  before second End: model/list %.0f/%.0f; final %.0f/%.0f, Report 39 %svisible\n",
           model, wheel, b.v->scroll_y, b.list->scroll().y, b.visible("Report 39") ? "" : "not ");
}

TEST(files_back_reveal_after_passive_anchor) {
  const bool inputs[] = {false, true};
  for (bool wheel : inputs) {
    fs::Entry extra[17]{};
    BackListing b;
    REQUIRE(b.list);
    for (u32 i = 0; i < IW_COUNT(extra); i++) {
      Str name = i < 2 ? files::arena_fmt(scratch(), "A%02u", i) : files::arena_fmt(scratch(), "Report 20x%02u", i - 2);
      extra[i].name_ptr = name.ptr;
      extra[i].name_len = (u32)name.len();
    }
    b.s.key(platform::Key::End);
    for (u32 i = 0; i < 3; i++) b.s.key(platform::Key::Up);
    REQUIRE_EQ(b.v->cursor, 21u);
    REQUIRE(b.f.selected("Report 21") && b.visible("Report 21"));
    f32 before = b.list->scroll().y;
    files::on_batch(b.v, {extra, 2});
    b.s.act();
    f32 anchored = b.list->scroll().y;
    REQUIRE_EQ(anchored, before + 2 * files::kRowH);
    REQUIRE_EQ(b.v->scroll_y, anchored);
    if (wheel) b.wheel_before_frame(1);
    f32 offset = b.list->scroll().y;
    if (wheel) REQUIRE(offset < anchored);
    files::on_batch(b.v, {extra + 2, 15});
    b.s.act();
    EXPECT_EQ(b.visible("Report 21"), !wheel);
    b.finish();
    EXPECT_EQ(b.v->cursor, 38u);
    EXPECT(b.f.selected("Report 21"));
    EXPECT_EQ(b.visible("Report 21"), !wheel);
    if (wheel) EXPECT_EQ(b.list->scroll().y, offset);
    EXPECT_EQ(b.v->scroll_y, b.list->scroll().y);
    if (test::verbose())
      printf("  Report 21: %.0f -> anchored %.0f%s -> final %.0f, %svisible\n",
             before, anchored, wheel ? " then wheel" : "", b.list->scroll().y, b.visible("Report 21") ? "" : "not ");
  }
}

TEST(files_back_uninterrupted_nonzero_offset) {
  BackListing b(false, 156);
  REQUIRE(b.list);
  REQUIRE_EQ(b.list->scroll().y, 0.0f);
  b.merge();
  b.finish();
  EXPECT_EQ(b.v->scroll_y, 156.0f);
  EXPECT_EQ(b.list->scroll().y, 156.0f);
  EXPECT_EQ(b.v->cursor, 39u);
  EXPECT(b.f.selected("Report 39") && !b.visible("Report 39"));
}

TEST(files_scope_fixture_collision) {
  ArenaScope scope(scratch());
  OwnedOpFolder parent("scope-collision", {});
  REQUIRE(parent.root.len());
  TempDir owner("scope", parent.root, 1);
  REQUIRE(owner.ok);
  REQUIRE(write_file(owner.at("marker"), "untouched"));
  {
    TempDir contender("scope", parent.root, 1);
    EXPECT(!contender.ok);
  }
  String contents;
  EXPECT(read_file(owner.at("marker"), &contents) && contents.str() == "untouched");
}

TEST(files_ui_scope_interactions) {
  using ui::testing::Role;
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("scope");
  // Suppress periodic worker updates regardless of CPU speed. Scan completion and a blocked
  // conflict are boundaries at which the UI must still receive current progress.
  struct Throttle {
    Throttle() { iw_test_op_started = [](fs::Op* op) { op->interval_ns = ~(u64)0; }; }
    ~Throttle() { iw_test_op_started = nullptr; }
  } throttle;
  Fixture f;
  const char* names[] = {"Projects/", "Archive/", "Projects/Reviews/", "Projects/Zebra.txt",
                         "Archive/Zebra.txt", "Archive/Notes.txt", "Projects/Notes.txt"};
  make_files(d, names, IW_COUNT(names));
  REQUIRE(write_size(d.at("Projects/Reviews/Agenda.txt"), 1536));
  for (u32 i = 0; i < 40; ++i) {
    char name[48];
    snprintf(name, sizeof name, "Projects/Report %02u.txt", i);
    REQUIRE(write_file(d.at(cstr(name)), "draft"));
  }
  files::tab_open(&f.m, d.at("Projects"));
  REQUIRE(f.wait_listed());
  struct { Str name, path; } places[] = {
      {"Workspace", d.str()}, {"Reviews", test_fs::join(d.at("Projects"), "Reviews")}, {"Archive", d.at("Archive")}};
  for (auto& place : places) {
    files::Place& p = f.m.places.emplace();
    p.name.append(place.name);
    p.path.append(place.path);
  }
  f.m.places_ready = true;
  g_ui_model = &f.m;
  const char* out = getenv("IW_FILES_SHOTS");
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 640}, .pixels = out && *out});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  files::window_theme(s.rt.theme);
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  s.act();
  auto capture = [&](const char* name, RectI crop = {}) {
    if (out && *out) EXPECT(shot_save(s, cstr(out), name, crop));
  };
  Element* list = file_list(s);
  REQUIRE(list);
  REQUIRE(s.doc.focus == list);
  REQUIRE(!row_element(list, "Zebra.txt"));
  for (char c : Str("ze")) {
    platform::Event e{.kind = platform::EventKind::Text, .codepoint = (u32)c, .text = Str(&c, 1)};
    s.rt.input(e);
    s.act();
  }
  REQUIRE(f.selected("Zebra.txt"));
  REQUIRE(row_element(list, "Zebra.txt"));
  f32 bottom = list->scroll().y;
  REQUIRE(bottom > 0);
  capture("type-to-select.png");
  s.key(platform::Key::Enter, platform::ModAlt);
  Element* props = s.get_by_test_id("properties-dialog");
  REQUIRE(props);
  EXPECT(s.within(props).get_by_role(Role::Heading, "Zebra.txt"));
  EXPECT(s.within(props).get_by_text(d.at("Projects")));
  EXPECT(s.within(props).query_by_text("18 bytes"));
  if (out && *out) {
    // Capture only the metadata below Location, never the host's temporary-folder path.
    Rect box = s.box(props);
    box.y0 = s.box(s.within(props).get_by_text("Size")).y0;
    REQUIRE(box.y0 >= s.box(s.within(props).get_by_text(d.at("Projects"))).y1 && !box.empty());
    capture("properties.png", rect_cover(box));
  }
  s.click(s.within(props).get_by_role(Role::Button, "Close"));
  REQUIRE(!s.query_by_test_id("properties-dialog"));
  // Scroll away from the selected file without moving the cursor. Back must restore both independently.
  s.wheel(list, {0, 3});
  f32 offset = list->scroll().y;
  REQUIRE(offset > 0 && offset < bottom);
  capture("before-navigation.png");
  auto place = [&](Str name) {
    return s.within(s.get_by_role(Role::Group, "Places")).get_by_role(Role::Button, name);
  };
  s.click(place("Reviews"));
  REQUIRE(f.wait_listed());
  s.act();
  REQUIRE_EQ(fs::path_name(f.view()->path.str()), "Reviews");
  REQUIRE_EQ(file_list(s)->scroll().y, 0.0f);
  s.press(row_element(file_list(s), "Agenda.txt"), platform::MouseButton::Right);
  s.click(s.get_by_role(Role::MenuItem, "Properties", ui::testing::Match::Substring));
  props = s.get_by_test_id("properties-dialog");
  REQUIRE(props);
  EXPECT(s.within(props).get_by_text("1.5 KB (1,536 bytes)"));
  s.click(s.within(props).get_by_role(Role::Button, "Close"));
  s.key(platform::Key::Left, platform::ModAlt);
  REQUIRE(f.wait_listed());
  s.act();
  REQUIRE(f.selected("Zebra.txt"));
  REQUIRE_EQ(f.view()->path.str(), d.at("Projects"));
  EXPECT_EQ(f.name_at(f.view()->cursor), "Zebra.txt");
  EXPECT_EQ(file_list(s)->scroll().y, offset);
  capture("back-restored.png");

  // Add Notes to the selection, then copy both into a folder with two existing names.
#if IW_OS_MACOS
  constexpr auto mod = platform::ModSuper;
#else
  constexpr auto mod = platform::ModCtrl;
#endif
  s.key(platform::Key::Home, mod);
  s.key(platform::Key::Down, mod);
  REQUIRE_EQ(f.name_at(f.view()->cursor), "Notes.txt");
  s.key(platform::Key::Space, mod);
  s.key(platform::Key::C, mod);
  REQUIRE_EQ(f.host.clip.len, 2u);
  s.click(place("Archive"));
  REQUIRE(f.wait_listed());
  s.act();
  REQUIRE_EQ(f.view()->path.str(), d.at("Archive"));
  s.key(platform::Key::V, mod);
  Element* op = s.get_by_test_id("op");
  REQUIRE(op);
  Element* progress = s.within(op).get_by_role(Role::ProgressBar);
  REQUIRE(progress);
  EXPECT(!find_attr(progress, "aria-valuenow"));
  EXPECT(find(ui::testing::text_content(op).str(), "0 of 0 items") < 0);
  EXPECT(s.within(op).get_by_role(Role::Button, "Cancel"));
  capture("copy-progress.png");
  auto prompt = [&] {
    bool ready = wait_for([&] { return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done; });
    s.act();
    return ready && f.m.conflicts.len;
  };
  REQUIRE(prompt());
  EXPECT(find(ui::testing::text_content(op).str(), "0 of 2 items, 0 bytes of 36 bytes") >= 0);
  EXPECT(find_attr(progress, "aria-valuenow") && find_attr(progress, "aria-valuenow")->value == Str("0"));
  Element* conflict = s.get_by_test_id("conflict-dialog");
  REQUIRE(conflict);
  Element* all = s.within(conflict).get_by_role(Role::Checkbox, "Do this for all conflicts");
  REQUIRE(all);
  s.click(all);
  REQUIRE(find_attr(all, "aria-checked") && find_attr(all, "aria-checked")->value == Str("true"));
  capture("conflict-apply-all.png");
  s.click(s.get_by_test_id("conflict-keep"));
  REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done || f.m.conflicts.len; }));
  REQUIRE(!f.m.ops.len && !f.m.conflicts.len);
  s.act();
  EXPECT(!s.query_by_test_id("op") && !s.query_by_test_id("conflict-dialog"));
  String content;
  EXPECT(read_file(d.at("Archive/Zebra.txt"), &content) && content.str() == "Archive/Zebra.txt");
  EXPECT(read_file(d.at("Archive/Notes.txt"), &content) && content.str() == "Archive/Notes.txt");
  EXPECT(read_file(d.at("Archive/Zebra (2).txt"), &content) && content.str() == "Projects/Zebra.txt");
  EXPECT(read_file(d.at("Archive/Notes (2).txt"), &content) && content.str() == "Projects/Notes.txt");

  // Apply-to-all belonged only to that copy. The next one can skip Notes and replace Zebra.
  s.focus(file_list(s));
  s.key(platform::Key::V, mod);
  REQUIRE(prompt());
  REQUIRE_EQ(fs::path_name(f.m.conflicts[0].target.str()), "Notes.txt");
  s.click(s.get_by_test_id("conflict-skip"));
  REQUIRE(prompt());
  REQUIRE_EQ(fs::path_name(f.m.conflicts[0].target.str()), "Zebra.txt");
  op = s.get_by_test_id("op");
  REQUIRE(op);
  EXPECT(find(ui::testing::text_content(op).str(), "1 of 2 items, 18 bytes of 36 bytes") >= 0);
  progress = s.within(op).get_by_role(Role::ProgressBar);
  REQUIRE(progress);
  EXPECT(find_attr(progress, "aria-valuenow") && find_attr(progress, "aria-valuenow")->value == Str("50"));
  s.click(s.get_by_test_id("conflict-replace"));
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  EXPECT(read_file(d.at("Archive/Notes.txt"), &content) && content.str() == "Archive/Notes.txt");
  EXPECT(read_file(d.at("Archive/Zebra.txt"), &content) && content.str() == "Projects/Zebra.txt");
  s.act();

  s.focus(file_list(s));
  s.key(platform::Key::V, mod);
  s.click(s.within(s.get_by_test_id("op")).get_by_role(Role::Button, "Cancel"));
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  EXPECT(!f.m.conflicts.len);
  EXPECT(read_file(d.at("Archive/Notes.txt"), &content) && content.str() == "Archive/Notes.txt");
  s.ui.unmount();
}

TEST(files_ui_conflict_escape_cancels) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("conflict-escape");
  Fixture f;
  const char* names[] = {"src/", "dst/", "src/a.txt", "src/b.txt", "dst/a.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  files::select_all(&f.m);
  files::copy_selection(&f.m, false);
  REQUIRE_EQ(f.host.clip.len, 2u);
  files::navigate(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());

  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 640}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();

  auto wait_prompt = [&] {
    bool ready = wait_for([&] { return f.m.conflicts.len || !f.m.ops.len || f.m.ops[0]->done; });
    s.act();
    return ready && f.m.conflicts.len;
  };

  // Escape at the conflict prompt cancels the whole operation instead of skipping a.txt and copying b.txt.
  files::paste(&f.m);
  REQUIRE(wait_prompt());
  REQUIRE_EQ(fs::path_name(f.m.conflicts[0].target.str()), "a.txt");
  REQUIRE(s.query_by_test_id("conflict-dialog") != nullptr);
  s.key(platform::Key::Escape);
  REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
  s.act();
  EXPECTF(!exists(d.at("dst/b.txt")), "Escape copied dst/b.txt (undo=%u ops=%u)", (unsigned)f.m.undo.len,
          (unsigned)f.m.ops.len);
  EXPECT(!f.m.ops.len && !f.m.conflicts.len && !f.m.undo.len);
  EXPECT(!s.query_by_test_id("conflict-dialog"));
  String content;
  EXPECT(read_file(d.at("dst/a.txt"), &content) && content.str() == "dst/a.txt");

  // Every outside press on the backdrop keeps the conflict dialog open.
  if (exists(d.at("dst/b.txt"))) {
    Str rm[] = {d.at("dst/b.txt")};
    OpState del;
    REQUIRE(test_fs::run_sync(&del, {.kind = fs::OpKind::Delete, .sources = {rm, 1}}));
  }
  files::paste(&f.m);
  REQUIRE(wait_prompt());
  Element* dlg = s.query_by_test_id("conflict-dialog");
  REQUIRE(dlg != nullptr);
  const V2 backdrop = {20, 620};
  const platform::MouseButton buttons[] = {platform::MouseButton::Left, platform::MouseButton::Right,
                                           platform::MouseButton::Middle, platform::MouseButton::X1,
                                           platform::MouseButton::X2};
  for (platform::MouseButton b : buttons) {
    s.pointer_down(backdrop, b);
    s.pointer_up(backdrop, b);
    EXPECTF(s.query_by_test_id("conflict-dialog") != nullptr && f.m.conflicts.len == 1,
            "outside press button=%d dismissed conflict dialog (conflicts=%u)", (int)b, (unsigned)f.m.conflicts.len);
  }
  if (f.m.conflicts.len) s.key(platform::Key::Escape);
  REQUIRE(wait_for([&] { return !f.m.ops.len || f.m.ops[0]->done; }));
  s.act();
  EXPECT(!f.m.ops.len && !f.m.conflicts.len && !exists(d.at("dst/b.txt")));
  s.ui.unmount();
}

TEST(files_ui_tree_geometry_full_width_and_guides) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-tree-geom");
  const char* names[] = {"root/", "root/d1/", "root/d1/d2/", "root/d1/d2/d3/", "root/d1/d2/d3/d4/"};
  make_files(d, names, IW_COUNT(names));
  fs::Volume vols[1] = {{.path = d.at("root")}};
  files::set_volumes(&f.m, {vols, 1});
  files::tab_open(&f.m, d.at("root/d1/d2/d3/d4"));
  REQUIRE(f.wait_listed());

  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();

  using ui::testing::Role;
  s.click(s.get_by_role(Role::Button, "Folders"));
  auto item = [&](Str text) -> Element* {
    for (Element* e : s.query_all_by_role(Role::TreeItem))
      if (ui::testing::text_content(e).str() == text) return e;
    return nullptr;
  };
  REQUIRE(wait_for([&] {
    s.act();
    return f.m.tree_sync_path.len() == 0 && item("d4") != nullptr;
  }));

  Element* tree = s.get_by_role(Role::Tree, "Folders");
  REQUIRE(tree);
  Rect tree_box = s.box(tree);

  Str labels[5] = {d.at("root"), "d1", "d2", "d3", "d4"};
  Element* rows[5] = {};
  Rect row_boxes[5] = {};
  f32 chev_center_x[5] = {};
  for (u32 depth = 0; depth < 5; depth++) {
    rows[depth] = item(labels[depth]);
    REQUIRE(rows[depth] && rows[depth]->first);
    row_boxes[depth] = s.box(rows[depth]);
    // Full-width row highlight extends to sidebar content left and right edges at every depth.
    EXPECT(fabsf(row_boxes[depth].x0 - tree_box.x0) <= 0.1f);
    EXPECT(fabsf(row_boxes[depth].x1 - tree_box.x1) <= 0.1f);
    Rect chev = s.box(rows[depth]->first);
    chev_center_x[depth] = (chev.x0 + chev.x1) * 0.5f;
    f32 expected_center = tree_box.x0 + (f32)(files::kTreeChevronCenterX + depth * files::kTreeIndentPx);
    EXPECT(fabsf(chev_center_x[depth] - expected_center) <= 0.1f);

    // Every ancestor vertical guide aligns directly beneath that ancestor's chevron center.
    u32 guides_found = 0;
    for (Element* c = rows[depth]->first; c; c = c->next) {
      const ui::Attr* slot = find_attr(c, "data-slot");
      if (!slot || slot->value != "tree-guide") continue;
      const ui::Attr* lvl_attr = find_attr(c, "data-level");
      REQUIRE(lvl_attr);
      u32 lvl = (u32)atoi(String(lvl_attr->value).c_str());
      REQUIRE(lvl < depth);
      Rect gbox = s.box(c);
      f32 gcenter = (gbox.x0 + gbox.x1) * 0.5f;
      EXPECT(fabsf(gcenter - chev_center_x[lvl]) <= 0.1f);
      EXPECT(fabsf(gbox.y0 - row_boxes[depth].y0) <= 0.1f);
      EXPECT(fabsf(gbox.y1 - row_boxes[depth].y1) <= 0.1f);
      guides_found++;
    }
    EXPECT_EQ(guides_found, depth);
  }

  // Hovering and clicking inside the left indented gutter hits the full-width nested row button.
  V2 gutter_pt{row_boxes[3].x0 + 3.0f, (row_boxes[3].y0 + row_boxes[3].y1) * 0.5f};
  s.pointer_move(gutter_pt);
  s.act();
  EXPECT((rows[3]->state & ui::StateHover) != 0);
  s.pointer_down(gutter_pt);
  s.pointer_up(gutter_pt);
  REQUIRE(f.wait_listed());
  s.act();
  EXPECT(files::same_path(f.view()->path.str(), d.at("root/d1/d2/d3")));
  Element* d3_row = item("d3");
  REQUIRE(d3_row && find_attr(d3_row, "data-active"));
  EXPECT(fabsf(s.box(d3_row).x0 - tree_box.x0) <= 0.1f);

  s.ui.unmount();
}

TEST(files_ui_tree_autosync_nav_tabs_and_scroll) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-tree-sync");
  const char* names[] = {"v0/", "v0/z_deep/", "v0/z_deep/mid/", "v0/z_deep/mid/leaf/", "v1/", "v1/alpha/",
                         "v1/alpha/beta/"};
  make_files(d, names, IW_COUNT(names));
  char buf[32];
  for (u32 i = 0; i < 30; i++) {
    snprintf(buf, sizeof buf, "v0/p%02u", i);
    REQUIRE(make_dir(d.at(cstr(buf))));
  }
  fs::Volume vols[2] = {{.path = d.at("v0")}, {.path = d.at("v1")}};
  files::set_volumes(&f.m, {vols, 2});

  files::tab_open(&f.m, d.at("v0/z_deep/mid/leaf"));
  REQUIRE(f.wait_listed());
  files::tab_open(&f.m, d.at("v1/alpha/beta"), false);
  REQUIRE(wait_for([&] { return files::tab_state(&f.m, f.m.tabs[1]->id) == files::TabState::Listed; }));

  // While the folder tree is closed, lazy listing stays idle.
  EXPECT(!f.m.tree_open);
  EXPECT(!f.m.tree[0].expanded && !f.m.tree[0].loaded);
  EXPECT(!f.m.tree[1].expanded && !f.m.tree[1].loaded);

  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 360}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();

  using ui::testing::Role;
  auto item = [&](Str text) -> Element* {
    for (Element* e : s.query_all_by_role(Role::TreeItem))
      if (ui::testing::text_content(e).str() == text) return e;
    return nullptr;
  };
  Element* aside = s.get_by_role(Role::Complementary, "Sidebar");
  REQUIRE(aside);
  auto in_sidebar_view = [&](Element* el) {
    Rect port = ui::element_box(aside).padding;
    Rect b = s.box(el);
    return b.y0 >= port.y0 - 0.5f && b.y1 <= port.y1 + 0.5f;
  };

  // Opening Folders expands v0 -> z_deep -> mid, highlights leaf, and scrolls it into view.
  s.click(s.get_by_role(Role::Button, "Folders"));
  REQUIRE(wait_for([&] {
    s.act();
    Element* leaf = item("leaf");
    return f.m.tree_sync_path.len() == 0 && leaf && find_attr(leaf, "data-active") != nullptr;
  }));
  EXPECT(!f.m.tree[1].loaded);  // v1 stays lazy until navigated to
  EXPECT(in_sidebar_view(item("leaf")));
  EXPECT(aside->scroll().y > 0.0f);

  // Navigating to an earlier folder updates the active node and scrolls back up into view.
  files::navigate(&f.m, d.at("v0/p00"));
  REQUIRE(f.wait_listed());
  s.act();
  Element* p00 = item("p00");
  REQUIRE(p00 && find_attr(p00, "data-active"));
  EXPECT(!find_attr(item("leaf"), "data-active"));
  EXPECT(in_sidebar_view(p00));

  // Switching tabs expands the other volume's ancestor chain, highlights beta, and scrolls to it.
  files::tab_activate(&f.m, 1);
  REQUIRE(wait_for([&] {
    s.act();
    Element* beta = item("beta");
    return f.m.tree_sync_path.len() == 0 && beta && find_attr(beta, "data-active") != nullptr;
  }));
  EXPECT(in_sidebar_view(item("beta")));

  // Switching back to tab 0 restores highlight and scrolls p00 into view.
  files::tab_activate(&f.m, 0);
  s.act();
  p00 = item("p00");
  REQUIRE(p00 && find_attr(p00, "data-active"));
  EXPECT(in_sidebar_view(p00));

  // Manual collapse is respected and not immediately undone.
  Element* v0_row = item(d.at("v0"));
  REQUIRE(v0_row && v0_row->first);
  ui::scroll_into_view(v0_row);
  s.act();
  s.click(v0_row->first);
  s.act();
  EXPECT(!f.m.tree[0].expanded);
  EXPECT(item("p00") == nullptr);

  s.ui.unmount();
}

TEST(files_ui_tree_autosync_hidden_and_folder_moved) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-tree-sync-edge");
  const char* names[] = {"v0/", "v0/.secret/", "v0/.secret/nested/", "v0/orig/", "v0/orig/leaf/"};
  make_files(d, names, IW_COUNT(names));
#if IW_OS_WINDOWS
  set_attrs(d.at("v0/.secret"), FILE_ATTRIBUTE_HIDDEN);
#endif
  fs::Volume vols[1] = {{.path = d.at("v0")}};
  files::set_volumes(&f.m, {vols, 1});

  // Start inside a hidden folder with show_hidden off.
  files::tab_open(&f.m, d.at("v0/.secret/nested"));
  REQUIRE(f.wait_listed());

  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 480}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();

  using ui::testing::Role;
  auto item = [&](Str text) -> Element* {
    for (Element* e : s.query_all_by_role(Role::TreeItem))
      if (ui::testing::text_content(e).str() == text) return e;
    return nullptr;
  };

  s.click(s.get_by_role(Role::Button, "Folders"));
  REQUIRE(wait_for([&] {
    s.act();
    return f.m.tree[0].loaded && !f.m.tree[0].loading && f.m.tree_sync_path.len() == 0;
  }));
  EXPECT(item(".secret") == nullptr);
  EXPECT(item("nested") == nullptr);

  // Enabling show_hidden re-syncs the open tree to expand and highlight the hidden active folder.
  files::set_show_hidden(&f.m, true);
  REQUIRE(wait_for([&] {
    s.act();
    Element* nested = item("nested");
    return f.m.tree_sync_path.len() == 0 && nested && find_attr(nested, "data-active") != nullptr;
  }));
  EXPECT(item(".secret") != nullptr);

  // Navigate to v0/orig/leaf, then simulate renaming/moving the ancestor folder via folder_moved.
  files::navigate(&f.m, d.at("v0/orig/leaf"));
  REQUIRE(f.wait_listed());
  REQUIRE(wait_for([&] {
    s.act();
    Element* leaf = item("leaf");
    return f.m.tree_sync_path.len() == 0 && leaf && find_attr(leaf, "data-active") != nullptr;
  }));

  REQUIRE(make_dir(d.at("v0/renamed")));
  REQUIRE(make_dir(d.at("v0/renamed/leaf")));
  files::folder_moved(&f.m, f.view(), d.at("v0/renamed/leaf"));
  REQUIRE(f.wait_listed());
  REQUIRE(wait_for([&] {
    s.act();
    Element* renamed = item("renamed");
    if (!renamed || !renamed->next) return false;
    Element* moved_leaf = renamed->next;
    return f.m.tree_sync_path.len() == 0 && ui::testing::text_content(moved_leaf).str() == "leaf" &&
           find_attr(moved_leaf, "data-active") != nullptr;
  }));

  s.ui.unmount();
}

TEST(files_ui_screenshots) {
  const char* out = getenv("IW_FILES_SHOTS");
  const char* demo = getenv("IW_FILES_SHOTS_DIR");
  if (!out || !*out || !demo || !*demo) return;
  Fixture f;
  ArenaScope scope(scratch());
  Str root = cstr(demo), dir = cstr(out);
  auto at = [&](const char* rel) { return fs::path_join(scratch(), root, cstr(rel)); };
  f.m.settings.view = files::ViewMode::Grid;
  f.m.settings.preview = true;
  struct {
    fs::PlaceKind kind;
    const char* name;
    const char* rel;
  } places[] = {{fs::PlaceKind::Home, "Home", ""},
                {fs::PlaceKind::Desktop, "Desktop", "Desktop"},
                {fs::PlaceKind::Documents, "Documents", "Documents"},
                {fs::PlaceKind::Downloads, "Downloads", "Downloads"},
                {fs::PlaceKind::Pictures, "Pictures", "Pictures"},
                {fs::PlaceKind::Music, "Music", "Music"}};
  for (auto& p : places) {
    files::Place& q = f.m.places.emplace();
    q.kind = p.kind;
    q.name.append(cstr(p.name));
    q.path.append(p.rel[0] ? at(p.rel) : root);
  }
  f.m.places_ready = true;
  constexpr u64 kGB = 1000ull * 1000 * 1000;
  fs::Volume vols[] = {
      {.path = "C:\\", .label = "System", .fs = "NTFS", .total = 512 * kGB, .free = 187 * kGB, .available = 187 * kGB},
      {.path = "D:\\", .label = "Backup", .fs = "exFAT", .total = 2000 * kGB, .free = 1240 * kGB, .available = 1240 * kGB,
       .kind = fs::VolumeKind::Removable}};
  files::set_volumes(&f.m, Slice<const fs::Volume>(vols, IW_COUNT(vols)));
  // A history for the recent places, and a second tab.
  files::tab_open(&f.m, at("Pictures"));
  REQUIRE(f.wait_listed());
  Str projects = fs::path_join(scratch(), at("Documents"), "Projects");
  Str path[] = {at("Downloads"), at("Documents"), projects};
  for (Str p : path) {
    files::navigate(&f.m, p);
    REQUIRE(f.wait_listed());
  }
  files::tab_open(&f.m, at("Downloads"));
  REQUIRE(f.wait_listed());
  files::tab_activate(&f.m, 0);
  REQUIRE(f.wait_listed());

  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1280, 820}, .pixels = true});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  files::window_theme(s.rt.theme);
  s.rt.theme.set_mode(ThemeMode::Light);
  s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
  s.mount(FilesPage);
  EXPECT(shot_save(s, dir, "main-light.png"));
  s.click(s.get_by_role(ui::testing::Role::Button, "Switch folder beside Projects"));
  REQUIRE(wait_for([&] { s.act(); return s.query_by_role(ui::testing::Role::ListBox, "Sibling folders") != nullptr; }));
  EXPECT(shot_save(s, dir, "folders-light.png"));
  s.key(platform::Key::Escape);
  u32 r = f.row_of("Sprint review.odp");
  REQUIRE(r != kNoRow);
  files::click_row(&f.m, r, 0);
  EXPECT(shot_save(s, dir, "preview-light.png"));
  s.click(s.get_by_role(ui::testing::Role::Button, "Newest first"));
  EXPECT(shot_save(s, dir, "newest-light.png"));
  s.click(s.get_by_role(ui::testing::Role::Button, "Newest first"));
  s.rt.theme.set_mode(ThemeMode::Dark);
  EXPECT(shot_save(s, dir, "main-dark.png"));
  files::set_sort(&f.m, fs::SortBy::Type, false);
  EXPECT(shot_save(s, dir, "type-dark.png"));
  files::set_sort(&f.m, fs::SortBy::Name, false);
  files::set_view_mode(&f.m, files::ViewMode::List);
  EXPECT(shot_save(s, dir, "list-dark.png"));
  s.rt.theme.set_mode(ThemeMode::Light);
  files::set_view_mode(&f.m, files::ViewMode::Grid);
  files::navigate(&f.m, fs::path_join(scratch(), fs::path_join(scratch(), projects, "Q3 roadmap"), "Empty"));
  REQUIRE(f.wait_listed());
  EXPECT(shot_save(s, dir, "empty-light.png"));
  files::go_back(&f.m);
  REQUIRE(f.wait_listed());
  s.resize({560, 600});
  EXPECT(shot_save(s, dir, "compact-light.png"));
  s.ui.unmount();
}

// The center of the capitals of a text element's first line (baseline below content box top minus
// half the capital height): window y, logical px.
static f32 cap_center_y(ui::testing::Screen& s, Element* text) {
  auto* t = text ? s.rt.text_of(text) : nullptr;
  auto* font = t && t->faces.len ? t->faces[0].font : nullptr;
  if (!t || !t->lines.len || !font || font->cap_height <= 0) {
    test::fail(__FILE__, __LINE__, "cap_center_y: no laid-out text with a capital height");
    return 0;
  }
  f32 cap = t->params.size * font->cap_height / font->upem;
  const auto& l = text->style->layout;
  return s.box(text).y0 + l.border[SideTop] + resolve(l.padding[SideTop], 0) + t->lines[0].baseline - cap * 0.5f;
}

// The text elements in el with non-empty text, in tree order (at most cap).
static u32 texts_in(Element* el, Element** out, u32 n, u32 cap) {
  for (Element* c = el->first; c; c = c->next) {
    if (c->tag == Tag::Text && !c->text.empty() && n < cap) out[n++] = c;
    n = texts_in(c, out, n, cap);
  }
  return n;
}

// Elements in el (including el) whose computed cursor differs from want.
static u32 cursor_misses(const Element* el, platform::Cursor want, const Element** first, u32* seen) {
  ++*seen;
  u32 n = cursor_for(el) != want;
  if (n && !*first) *first = el;
  for (const Element* c = el->first; c; c = c->next) n += cursor_misses(c, want, first, seen);
  return n;
}

// Breadcrumb sibling folder chevron centers on the folder name's capitals within 0.5 device px
// at both 100% and 150% scale.
TEST(files_ui_breadcrumb_chevron_centers_on_the_name) {
  using ui::testing::Role;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-chevron");
  const char* names[] = {"Projects/", "Projects/Notes.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.at("Projects"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  const f32 scales[] = {1.0f, 1.5f};
  for (f32 scale : scales) {
    ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}, .scale = scale});
    s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    g_ui_rt = &s.rt;
    s.mount(FilesPage);
    Element* name = s.get_by_role(Role::Button, "Projects");
    Element* chevron = s.get_by_role(Role::Button, "Switch folder beside Projects");
    REQUIRE(name && chevron);
    Element* text = name->first;
    REQUIRE(text && text->tag == Tag::Text);
    f32 off = ((s.box(chevron).y0 + s.box(chevron).y1) * 0.5f - cap_center_y(s, text)) * scale;
    EXPECTF(fabsf(off) <= 0.5f, "at %g: chevron center %+.2f device px from capitals center", (f64)scale, (f64)off);
    s.ui.unmount();
  }
}

// Non-editable path bar chrome shows the arrow cursor across every element; editable inputs
// (address bar, filter box, inline rename box) show the I-beam cursor.
TEST(files_ui_path_bar_shows_the_arrow) {
  using platform::Cursor;
  using ui::testing::Role;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-path-cursor");
  const char* names[] = {"a/", "a/b/", "a/b/c/", "a/b/c/d/", "a/b/c/d/Notes.txt"};
  make_files(d, names, IW_COUNT(names));
  auto& place = f.m.places.emplace();
  place.kind = fs::PlaceKind::Home;
  place.name.append("Fixtures");
  place.path.append(d.str());
  files::tab_open(&f.m, d.at("a/b/c/d"));
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  Element* bar = s.get_by_test_id("path-bar");
  REQUIRE(bar && bar->last);
  const Element* first = nullptr;
  u32 seen = 0, misses = cursor_misses(bar, Cursor::Arrow, &first, &seen);
  EXPECTF(misses == 0, "%u of %u path-bar elements show cursor %d instead of Arrow (%d), first='%s'", misses, seen,
          first ? (int)cursor_for(first) : -1, (int)Cursor::Arrow,
          first ? ui::testing::text_content(first).c_str() : "");
  auto hover = [&](Element* el, Cursor want, const char* what) {
    REQUIRE(el);
    s.pointer_move(center_of(s, el));
    EXPECTF(s.rt.cursor == want, "over %s: cursor %d, expected %d", what, (int)s.rt.cursor, (int)want);
  };
  auto in_bar = s.within(bar);
  hover(in_bar.get_by_role(Role::Button, "Fixtures")->first, Cursor::Arrow, "place name");
  hover(in_bar.get_by_role(Role::Button, "Show the full path"), Cursor::Arrow, "ellipsis");
  hover(in_bar.get_by_role(Role::Button, "d")->first, Cursor::Arrow, "folder name");
  hover(in_bar.get_by_role(Role::Button, "Switch folder beside d"), Cursor::Arrow, "folder chevron");
  hover(s.get_by_test_id("bookmark-toggle"), Cursor::Arrow, "bookmark toggle");
  hover(in_bar.get_by_role(Role::Button, "Folder actions"), Cursor::Arrow, "folder actions");
  hover(bar->last, Cursor::Arrow, "empty path area");
  s.click(bar->last);
  hover(s.get_by_test_id("address-input"), Cursor::IBeam, "address input");
  files::address_cancel(&f.m);
  s.act();
  hover(s.get_by_test_id("filter"), Cursor::IBeam, "filter input");
  files::click_row(&f.m, f.row_of("Notes.txt"), 0);
  files::rename_start(&f.m);
  s.act();
  hover(s.get_by_test_id("rename-input"), Cursor::IBeam, "rename input");
  s.ui.unmount();
}

// Grid tiles on short lines filled by kTileFiller share the exact same width and height as full
// lines across 2-column and 3-column layouts.
TEST(files_ui_grid_tiles_share_one_size) {
  using ui::testing::Role;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-tiles");
  const char* names[] = {"Projects/", "Notes.txt", "Readme.md"};
  make_files(d, names, IW_COUNT(names));
  f.m.settings.view = files::ViewMode::Grid;
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  const f32 widths[] = {850, 1100};
  for (f32 width : widths) {
    ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {width, 700}});
    s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    g_ui_rt = &s.rt;
    s.mount(FilesPage);
    Element* tiles[] = {s.get_by_role(Role::Option, "Projects"), s.get_by_role(Role::Option, "Notes.txt"),
                        s.get_by_role(Role::Option, "Readme.md")};
    REQUIRE(tiles[0] && tiles[1] && tiles[2]);
    Rect p = s.box(tiles[0]), n = s.box(tiles[1]), r = s.box(tiles[2]);
    REQUIRE(p.y1 <= n.y0 && n.y0 == r.y0);
    EXPECTF(fabsf(p.w() - n.w()) <= 0.01f && fabsf(r.w() - n.w()) <= 0.01f && p.h() == n.h() && r.h() == n.h(),
            "in %g px window: Projects %gx%g, Notes.txt %gx%g, Readme.md %gx%g", (f64)width, (f64)p.w(), (f64)p.h(),
            (f64)n.w(), (f64)n.h(), (f64)r.w(), (f64)r.h());
    s.ui.unmount();
  }
}

// Cap-trimmed list row texts (and drop-over folder highlight) and tab titles center their capitals
// within 0.5 device px at 100% and 150%, while keeping compact 24 px rows and 176x26 px tabs.
TEST(files_ui_row_and_tab_texts_center_their_capitals) {
  using ui::testing::Role;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-caps");
  const char* names[] = {"Projects/", "Notes.txt", "Quarterly reports and invoices 2026 final/"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  files::tab_open(&f.m, d.at("Quarterly reports and invoices 2026 final"));
  REQUIRE(wait_for([&] {
    for (files::Tab* t : f.m.tabs)
      if (!t->view || t->pending) return false;
    return true;
  }));
  files::tab_activate(&f.m, 0);
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  const f32 scales[] = {1.0f, 1.5f};
  for (f32 scale : scales) {
    ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}, .scale = scale});
    s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
    g_ui_rt = &s.rt;
    s.window_frame({.title_bar = platform::TitleBar::Custom, .active = true});
    s.mount(FilesPage);

    // List rows: Name, Modified, Type, Size capitals centered in 24 px rows.
    Element* grid = s.get_by_role(Role::Grid, "Files");
    REQUIRE(grid);
    auto check_row = [&](Str name, u32 want) {
      Element* row = row_element(grid, name);
      REQUIRE(row);
      Rect r = s.box(row);
      EXPECT_EQ(r.h(), files::kRowH);
      Element* texts[8];
      u32 n = texts_in(row, texts, 0, IW_COUNT(texts));
      EXPECTF(n == want, "at %g: %u texts in row %.*s", (f64)scale, n, (int)name.len(), name.ptr);
      for (u32 i = 0; i < n; i++) {
        f32 off = (cap_center_y(s, texts[i]) - (r.y0 + r.y1) * 0.5f) * scale;
        EXPECTF(fabsf(off) <= 0.5f, "at %g: capitals of '%.*s' %+.2f device px from row center", (f64)scale,
                (int)texts[i]->text.len(), texts[i]->text.ptr, (f64)off);
      }
    };
    check_row("Notes.txt", 4);
    check_row("Projects", 3);
    REQUIRE(files::drop_over(&f.m, f.row_of("Projects"), platform::DropCopy, 0));
    s.act();
    check_row("Projects", 3);
    Element* drop = row_element(grid, "Projects");
    Element* drop_texts[1];
    REQUIRE(drop && texts_in(drop, drop_texts, 0, 1) == 1 && drop_texts[0]->text == "Projects");
    auto* dt = s.rt.text_of(drop_texts[0]);
    auto* df = dt && dt->faces.len ? dt->faces[0].font : nullptr;
    REQUIRE(df && df->cap_height > 0);
    f32 cap = roundf((f32)df->cap_height * dt->params.size * scale / (f32)df->upem) / scale;
    Rect hl = s.box(drop_texts[0]), row = s.box(drop);
    f32 drop_off = ((hl.y0 + hl.y1) - (row.y0 + row.y1)) * 0.5f * scale;
    EXPECTF(fabsf(hl.h() - (cap + 10)) < 0.01f && fabsf(drop_off) <= 0.5f,
            "at %g: drop highlight %g px tall (cap %g), center %+.2f device px from row", (f64)scale, (f64)hl.h(),
            (f64)cap, (f64)drop_off);
    files::drop_leave(&f.m);
    s.act();

    // Compact tabs (176x26 px): capitals centered at rest and while dragged, long title ellipsized.
    auto check_tab = [&](Element* tab, const char* state) {
      Element* icon = tab->first;
      Element* title = icon ? icon->next : nullptr;
      REQUIRE(icon && icon->tag == Tag::Icon && title && title->tag == Tag::Text);
      Rect r = s.box(tab);
      EXPECT_EQ(r.h(), 26.0f);
      f32 off = (cap_center_y(s, title) - (r.y0 + r.y1) * 0.5f) * scale;
      EXPECTF(fabsf(off) <= 0.5f, "at %g, %s: tab '%.*s' capitals %+.2f device px from tab center", (f64)scale, state,
              (int)title->text.len(), title->text.ptr, (f64)off);
    };
    Array<Element*> tabs = s.get_all_by_role(Role::Tab);
    REQUIRE_EQ(tabs.len, 2u);
    for (Element* tab : tabs) check_tab(tab, "at rest");
    Element* long_title = tabs[1]->first ? tabs[1]->first->next : nullptr;
    REQUIRE(long_title && long_title->tag == Tag::Text);
    auto* lt = s.rt.text_of(long_title);
    REQUIRE(lt && lt->lines.len == 1);
    EXPECTF(lt->lines[0].ellipsis_at != 0xFFFFFFFF && s.box(tabs[1]).w() == 176.0f,
            "at %g: long tab title %s ellipsis in %g px tab", (f64)scale,
            lt->lines[0].ellipsis_at != 0xFFFFFFFF ? "has" : "missing", (f64)s.box(tabs[1]).w());
    Element* add = s.get_by_role(Role::Button, "New tab");
    REQUIRE(add);
    Rect tab_r = s.box(tabs[0]), add_r = s.box(add);
    f32 add_off = ((add_r.y0 + add_r.y1) - (tab_r.y0 + tab_r.y1)) * 0.5f * scale;
    EXPECTF(fabsf(add_off) <= 0.5f, "at %g: New tab button %+.2f device px from tab center", (f64)scale,
            (f64)add_off);

    V2 at = center_of(s, tabs[0]);
    s.pointer_down(at);
    s.pointer_move({at.x + 30, at.y});
    s.pointer_move({at.x + 40, at.y});
    Element* dragged = nullptr;
    for (Element* tab : s.get_all_by_role(Role::Tab))
      if (tab->style->z_index == 10) dragged = tab;
    REQUIRE(dragged);
    check_tab(dragged, "dragged");
    s.key(platform::Key::Escape);
    s.pointer_up({at.x + 40, at.y});
    s.ui.unmount();
  }
}

// Column resize stops the dragged edge at the list's visible right edge by borrowing width from the
// filling Name column down to Name's minimum, and PointerCancel restores the starting widths without
// saving changes to settings.
TEST(files_ui_column_resize_clamps_and_cancels) {
  using ui::testing::Role;
  Fixture f;
  ArenaScope scope(scratch());
  TempDir d("files-ui-col-clamp");
  const char* names[] = {"a.txt", "b.txt"};
  make_files(d, names, IW_COUNT(names));
  files::tab_open(&f.m, d.str());
  REQUIRE(f.wait_listed());
  g_ui_model = &f.m;
  ui::testing::Screen s(ui::testing::ScreenOptions{.viewport = {1100, 700}});
  s.on_error = [](const char* msg) { test::fail(__FILE__, __LINE__, "%s", msg); };
  g_ui_rt = &s.rt;
  s.mount(FilesPage);
  s.act();
  Element* list = file_list(s);
  Array<Element*> heads = s.get_all_by_role(Role::ColumnHeader);
  REQUIRE(list && heads.len == 4);
  f32 name_start = s.box(heads[0]).w();
  f32 size_start = s.box(heads[3]).w();
  f32 saved_name = f.m.settings.widths[(u32)files::Column::Name];
  f32 saved_size = f.m.settings.widths[(u32)files::Column::Size];

  // Cancel restores both columns and skips on_resize.
  Element* grip = s.get_by_role(Role::Separator, "Resize Size");
  REQUIRE(grip);
  V2 at = center_of(s, grip);
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 80, at.y});
  EXPECT(s.box(heads[3]).w() > size_start);
  EXPECT(s.box(heads[0]).w() < name_start);
  EXPECT(s.box(heads[3]).x1 <= s.box(list).x1 + 0.5f);
  s.rt.input({.kind = platform::EventKind::MouseCancel, .pos = {at.x + 80, at.y}});
  s.act();
  EXPECT_EQ(s.box(heads[3]).w(), size_start);
  EXPECT_EQ(s.box(heads[0]).w(), name_start);
  EXPECT_EQ(f.m.settings.widths[(u32)files::Column::Name], saved_name);
  EXPECT_EQ(f.m.settings.widths[(u32)files::Column::Size], saved_size);

  // Dragging far past the right edge borrows from Name down to kColumnMin[Name] and clamps at list right.
  grip = s.get_by_role(Role::Separator, "Resize Size");
  REQUIRE(grip);
  at = center_of(s, grip);
  s.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .clicks = 1, .pos = at});
  s.act();
  s.pointer_move({at.x + 2000, at.y});
  s.rt.input({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = {at.x + 2000, at.y}});
  s.act();
  EXPECT(s.box(heads[3]).x1 <= s.box(list).x1 + 0.5f);
  EXPECT_EQ(s.box(heads[0]).w(), files::kColumnMin[(u32)files::Column::Name]);
  EXPECT(s.box(heads[3]).w() > size_start);
  EXPECT_EQ(f.m.settings.widths[(u32)files::Column::Name], s.box(heads[0]).w());
  EXPECT_EQ(f.m.settings.widths[(u32)files::Column::Size], s.box(heads[3]).w());
  s.ui.unmount();
}

}  // namespace iw::test_files
