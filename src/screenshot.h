#pragma once
// Files' debug --screenshot: synthetic folder views on the shared headless capture (capture_common.h),
// also exercised directly by the tests. No window system, settings, listings, watchers or user profile.
#include "files_app.h"
#include "capture_common.h"

namespace files::shots {

// A completed in-memory listing of /Fixtures ("empty": no entries), beside the folders Archive and
// Shared. Not tab_open: that starts a real listing and watcher. The model frees the tab and its view
// (model_shutdown); a sibling popup shows fixture folders instead of listing (Model::fixture).
// "palette": the list with pinned places under /Fixtures and the command palette open on "dow".
// "theme": the list with the theme dialog open on "lime", which previews Graphite Lime.
struct Fixture {
  static constexpr fs::Entry kEntries[] = {{"Projects", 8, fs::EntryDir}, {"Notes", 5, 0, 2048}, {"Readme", 6, 0, 512}};
  static constexpr fs::Entry kFolders[] = {{"Archive", 7, fs::EntryDir}, {"Fixtures", 8, fs::EntryDir}, {"Shared", 6, fs::EntryDir}};
  static constexpr const fs::Entry* kFolderOrder[] = {&kFolders[0], &kFolders[1], &kFolders[2]};
  Model m;
  ListLink link;
  bool palette = false, theme = false;

  explicit Fixture(Str route) {
    m.fixture = true;
    m.fixture_folders = {kFolderOrder, 3};
    palette = route == "palette";
    theme = route == "theme";
    m.settings.view = route == "list" || palette || theme ? ViewMode::List : ViewMode::Grid;
    m.settings.preview = route == "grid";
    Tab* tab = heap_new<Tab>();
    m.tabs.push(tab);
    tab->id = m.next_id++;
    FolderView* v = tab->view = heap_new<FolderView>();
    v->m = &m;
    v->tab = tab;
    v->id = m.next_id++;
    v->phase = Phase::Done;
    v->path.append("/Fixtures");
    if (route != "empty") {
      for (const auto& e : kEntries) {
        v->view.push(v->items.len);
        v->items.push(&e);
        v->marks.push(0);
      }
      v->substring_rows = v->unfiltered = v->count();
    }
    if (palette) {
      struct Pin {
        fs::PlaceKind kind;
        Str name, path;
      };
      static constexpr Pin kPins[] = {{fs::PlaceKind::Home, "Home", "/Fixtures"},
                                      {fs::PlaceKind::Desktop, "Desktop", "/Fixtures/Desktop"},
                                      {fs::PlaceKind::Documents, "Documents", "/Fixtures/Documents"},
                                      {fs::PlaceKind::Downloads, "Downloads", "/Fixtures/Downloads"}};
      for (const Pin& pin : kPins) {
        Place& place = m.places.emplace();
        place.kind = pin.kind;
        place.name.append(pin.name);
        place.path.append(pin.path);
      }
    }
  }
  // The window's look as Files gives it: the settings' theme (Blue unless --theme set another) and
  // square corners. The mode is the capture's (--mode, light unless dark).
  void mount(testing::Screen& s) {
    window_theme(s.rt.theme, *m.settings.theme);
    s.mount(FilesApp, FilesAppProps{&m, &s.rt, nullptr, &link});
    if (theme) {
      show_theme(&m);
      s.act();
      type(s, "lime");  // into the dialog's search, which has the focus
    }
    if (!palette) return;
#if IW_OS_MACOS
    s.key(platform::Key::K, platform::ModSuper);
#else
    s.key(platform::Key::K, platform::ModCtrl);
#endif
    type(s, "dow");
  }
  static void type(testing::Screen& s, const char* text) {
    for (const char* c = text; *c; c++) {
      s.rt.input({.kind = platform::EventKind::Text, .codepoint = (u32)*c, .time = s.clock});
      s.act();
    }
  }
};

inline int command(Slice<const char* const> args, String& err,
                   iw::ui::capture::Output save = iw::ui::capture::write_png) {
  if (args.len < 2 || !*args[1] || starts_with(cstr(args[1]), "--")) {
    err.append("usage: files --screenshot list|grid|empty|palette|theme OUT.png [options]");
    return 2;
  }
  Str route = cstr(args[0]);
  if (starts_with(route, "/")) route = sub(route, 1);
  if (route != "list" && route != "grid" && route != "empty" && route != "palette" && route != "theme") {
    err.append("unknown Files fixture; choose list, grid, empty, palette or theme (not a folder path)");
    return 2;
  }
  iw::ui::capture::Options o;
  if (!iw::ui::capture::parse(o, {args.data + 2, args.len - 2}, err)) return 2;
#if IW_OS_LINUX
  // Linux system discovery also scans per-user font directories. Use only a system face.
  struct Fonts {
    text::FontCollection* collection = text::fonts_create();
    ~Fonts() { text::fonts_destroy(collection); }
  } fonts;
  if (!text::fonts_add(fonts.collection, text::Generic::Sans, false,
                       "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf")) {
    err.append("Files capture requires system DejaVu Sans at /usr/share/fonts/truetype/dejavu");
    return 1;
  }
  o.fonts = fonts.collection;
#endif

  Fixture f(route);
  if (o.theme) f.m.settings.theme = o.theme;  // mount applies the settings' theme
  String path("/");
  path.append(route);
  return iw::ui::capture::capture_and_save("Files", path.str(), cstr(args[1]), o, err, save,
                                           [&](testing::Screen& s) { f.mount(s); });
}

}  // namespace files::shots
