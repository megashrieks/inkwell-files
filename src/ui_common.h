#pragma once
// The files app's components: shared pieces. The model (model.h) holds the state; components read
// it through the app context and subscribe to the parts they show (use_model), so a change renders
// only the components that show it. Class strings are utility class constants.
#include "model.h"
#include "base/date.h"
#include "ui/components/components.h"
#include "ui/icons.h"
#include "ui/overlay.h"
#include "ui/runtime.h"
#include "ui/theme.h"
#include "ui/virtual_list.h"

namespace files {

using namespace iw::ui;
using namespace iw::ui::components;
namespace ov = iw::ui::overlay;

// What every component reaches: the model, and the runtime (text fields, the document). The
// window is null in headless tests.
// The file list's handle, for what reaches the list from outside the tree (drops: files.cpp maps
// their position to a row with it). FileList and FileGrid set it.
struct ListLink {
  VirtualListHandle list;
  bool grid = false;  // the grid view's lines: rows are its cards (data-row)
};

struct AppCtx {
  Model* m = nullptr;
  Runtime* rt = nullptr;
  platform::Window* window = nullptr;
  ListLink* link = nullptr;
  bool operator==(const AppCtx&) const = default;
};
inline const Context<AppCtx> kAppCtx{};

// The model, and a render of the calling component whenever the model notifies one of bits.
inline Model* use_model(Ui& ui, u32 bits, Site site = Site()) {
  HookScope scope(ui, site);
  Model* m = ui.use_context(kAppCtx).m;
  StateHandle<u32> tick = ui.use_state(0u);
  ui.use_effect(
      [m, tick, bits] {
        u32 id = subscribe(m, bits, [tick] { tick.set(tick.get() + 1); });
        return [m, id] { unsubscribe(m, id); };
      },
      bits);
  return m;
}

// The icon of an entry by its kind, and its color.
struct KindIcon {
  IconId icon;
  Str classes;
};

inline KindIcon kind_icon(fs::FileKind k) {
  switch (k) {
    case fs::FileKind::Folder: return {icons::Folder, "size-3.5 shrink-0 text-amber-400 fill-amber-400/25"};
    case fs::FileKind::Text: return {icons::FileText, "size-3.5 shrink-0 text-muted-foreground"};
    case fs::FileKind::Document: return {icons::FileText, "size-3.5 shrink-0 text-blue-400"};
    case fs::FileKind::Spreadsheet: return {icons::FileSpreadsheet, "size-3.5 shrink-0 text-green-500"};
    case fs::FileKind::Presentation: return {icons::Presentation, "size-3.5 shrink-0 text-orange-400"};
    case fs::FileKind::Pdf: return {icons::FileText, "size-3.5 shrink-0 text-red-400"};
    case fs::FileKind::Image: return {icons::FileImage, "size-3.5 shrink-0 text-emerald-400"};
    case fs::FileKind::Audio: return {icons::FileMusic, "size-3.5 shrink-0 text-fuchsia-400"};
    case fs::FileKind::Video: return {icons::FileVideoCamera, "size-3.5 shrink-0 text-rose-400"};
    case fs::FileKind::Archive: return {icons::FileArchive, "size-3.5 shrink-0 text-orange-300"};
    case fs::FileKind::DiskImage: return {icons::Disc, "size-3.5 shrink-0 text-slate-400"};
    case fs::FileKind::Code: return {icons::FileCode, "size-3.5 shrink-0 text-sky-400"};
    case fs::FileKind::Executable: return {icons::AppWindow, "size-3.5 shrink-0 text-indigo-400"};
    case fs::FileKind::Library: return {icons::FileCog, "size-3.5 shrink-0 text-slate-400"};
    case fs::FileKind::Font: return {icons::FileType, "size-3.5 shrink-0 text-violet-400"};
    case fs::FileKind::Shortcut: return {icons::FileSymlink, "size-3.5 shrink-0 text-muted-foreground"};
    case fs::FileKind::Ebook: return {icons::Book, "size-3.5 shrink-0 text-teal-400"};
    case fs::FileKind::File: break;
  }
  return {icons::File, "size-3.5 shrink-0 text-muted-foreground"};
}

// The window's root classes (Theme::set_root_classes): the theme's surface and text, and square
// corners (radius is not in the palettes).
constexpr Str kWindowRoot = "bg-background text-foreground [--radius:0px]";

// Files' look on a window: its root classes and a theme (the settings' one, else Blue). The mode
// stays the caller's.
inline void window_theme(Theme& t, const ThemeRow& row = *theme_find(kDefaultTheme)) {
  t.set_root_classes(kWindowRoot);
  t.set_row(row);
}

// The color a window clears to until its first frame: the theme's background in the mode that
// shows, so a dark theme does not flash white (Graphite Lime: #191A1B, Blue in Light mode: #FAFAFA).
inline Color window_background(const Theme& t) {
  const ThemeRow& r = t.row();
  Slice<const u32> colors = theme_palette(t.dark(r) ? r.dark : r.light);
  return rgb(colors.len ? colors[0] : 0xFFFFFF);
}

// A kind's look on cards and in the preview: its icon, a tinted square behind it, a text color.
struct KindTint {
  IconId icon;
  Str tile;  // the square's background and the icon's color
  Str text;  // the kind's accent as text (pills)
};

inline KindTint kind_tint(fs::FileKind k) {
  switch (k) {
    case fs::FileKind::Folder: return {icons::Folder, "bg-primary-text/10 text-primary-text", "text-primary-text"};
    case fs::FileKind::Text: return {icons::FileText, "bg-zinc-500/10 text-zinc-500", "text-zinc-600 dark:text-zinc-300"};
    case fs::FileKind::Document: return {icons::FileText, "bg-sky-500/10 text-sky-600 dark:text-sky-400", "text-sky-700 dark:text-sky-300"};
    case fs::FileKind::Spreadsheet:
      return {icons::FileSpreadsheet, "bg-emerald-500/10 text-emerald-600 dark:text-emerald-400", "text-emerald-700 dark:text-emerald-300"};
    case fs::FileKind::Presentation:
      return {icons::Presentation, "bg-orange-500/10 text-orange-600 dark:text-orange-400", "text-orange-700 dark:text-orange-300"};
    case fs::FileKind::Pdf: return {icons::FileText, "bg-red-500/10 text-red-600 dark:text-red-400", "text-red-700 dark:text-red-300"};
    case fs::FileKind::Image:
      return {icons::FileImage, "bg-teal-500/10 text-teal-600 dark:text-teal-400", "text-teal-700 dark:text-teal-300"};
    case fs::FileKind::Audio:
      return {icons::FileMusic, "bg-fuchsia-500/10 text-fuchsia-600 dark:text-fuchsia-400", "text-fuchsia-700 dark:text-fuchsia-300"};
    case fs::FileKind::Video:
      return {icons::FileVideoCamera, "bg-rose-500/10 text-rose-600 dark:text-rose-400", "text-rose-700 dark:text-rose-300"};
    case fs::FileKind::Archive:
      return {icons::FileArchive, "bg-amber-500/10 text-amber-600 dark:text-amber-400", "text-amber-700 dark:text-amber-300"};
    case fs::FileKind::DiskImage: return {icons::Disc, "bg-slate-500/10 text-slate-600 dark:text-slate-400", "text-slate-700 dark:text-slate-300"};
    case fs::FileKind::Code:
      return {icons::FileCode, "bg-violet-500/10 text-violet-600 dark:text-violet-400", "text-violet-700 dark:text-violet-300"};
    case fs::FileKind::Executable:
      return {icons::AppWindow, "bg-indigo-500/10 text-indigo-600 dark:text-indigo-400", "text-indigo-700 dark:text-indigo-300"};
    case fs::FileKind::Library: return {icons::FileCog, "bg-slate-500/10 text-slate-600 dark:text-slate-400", "text-slate-700 dark:text-slate-300"};
    case fs::FileKind::Font: return {icons::FileType, "bg-purple-500/10 text-purple-600 dark:text-purple-400", "text-purple-700 dark:text-purple-300"};
    case fs::FileKind::Shortcut: return {icons::FileSymlink, "bg-zinc-500/10 text-zinc-500", "text-zinc-600 dark:text-zinc-300"};
    case fs::FileKind::Ebook: return {icons::Book, "bg-cyan-500/10 text-cyan-600 dark:text-cyan-400", "text-cyan-700 dark:text-cyan-300"};
    case fs::FileKind::File: break;
  }
  return {icons::File, "bg-zinc-500/10 text-zinc-500", "text-zinc-600 dark:text-zinc-300"};
}

inline fs::FileKind entry_kind(const fs::Entry* e) {
  if (e->is_dir()) return fs::FileKind::Folder;
  ArenaScope scope(scratch());
  return fs::file_type(scratch(), e->name(), false).kind;
}

// Today's and this week's starts (local time, weeks from Monday) as unix ns: the recency groups and
// the short times.
struct Recency {
  i64 now = 0, today = 0, yesterday = 0, week = 0;
};

inline Recency recency_now() {
  Recency r;
  r.now = (i64)time(nullptr) * 1000000000ll;
  fs::LocalTime t = fs::local_time(r.now);
  constexpr i64 kDay = 86400ll * 1000000000ll;
  r.today = r.now - ((i64)t.hour * 3600 + (i64)t.minute * 60 + (i64)t.second) * 1000000000ll;
  r.yesterday = r.today - kDay;
  r.week = r.today - (i64)((t.weekday + 6) % 7) * kDay;
  return r;
}

// "Today 14:05", "Yesterday 09:12", "Mon 18:40", "Mar 4", "Mar 4, 2023".
inline Str short_time(Ui& ui, i64 unix_ns, const Recency& rc) {
  if (!unix_ns) return {};
  static const char* const kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  static const char* const kDays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  fs::LocalTime t = fs::local_time(unix_ns);
  if (unix_ns >= rc.today) return ui.fmt("Today %02u:%02u", t.hour, t.minute);
  if (unix_ns >= rc.yesterday) return ui.fmt("Yesterday %02u:%02u", t.hour, t.minute);
  if (unix_ns >= rc.week) return ui.fmt("%s %02u:%02u", kDays[t.weekday % 7], t.hour, t.minute);
  fs::LocalTime n = fs::local_time(rc.now);
  const char* mon = kMonths[(t.month + 11) % 12];
  if (t.year == n.year) return ui.fmt("%s %u", mon, t.day);
  return ui.fmt("%s %u, %d", mon, t.day, t.year);
}

// "Documents\Projects" for a folder under the Documents place: the deepest place's name and the
// rest of the path, or the path itself outside every place.
inline Str place_relative(Ui& ui, const Array<Place>& places, Str path) {
  const Place* best = nullptr;
  for (const Place& p : places) {
    Str pp = p.path.str();
    if (!pp.len() || pp.len() > path.len() || (best && pp.len() <= best->path.str().len())) continue;
    char next = pp.len() < path.len() ? path[pp.len()] : '\\', last = pp[pp.len() - 1];
    bool edge = next == '\\' || next == '/' || last == '\\' || last == '/';
    if (edge && same_path(Str(path.ptr, pp.len()), pp)) best = &p;
  }
  if (!best) return path;
  usize skip = best->path.str().len();
  Str name = best->name.str(), rest = Str(path.ptr + skip, path.len() - skip);
  if (rest.len() && rest[0] != '\\' && rest[0] != '/')
    return ui.fmt("%.*s%c%.*s", (int)name.len(), name.ptr, fs::kSeparator, (int)rest.len(), rest.ptr);
  return ui.fmt("%.*s%.*s", (int)name.len(), name.ptr, (int)rest.len(), rest.ptr);
}

inline IconId volume_icon(const VolumeInfo& v) {
  switch (v.kind) {
    case fs::VolumeKind::Removable: return icons::Usb;
    case fs::VolumeKind::Network: return icons::Network;
    case fs::VolumeKind::Optical: return icons::Disc;
    default: return icons::HardDrive;
  }
}

inline IconId place_icon(fs::PlaceKind k) {
  switch (k) {
    case fs::PlaceKind::Home: return icons::House;
    case fs::PlaceKind::Desktop: return icons::Monitor;
    case fs::PlaceKind::Documents: return icons::FileText;
    case fs::PlaceKind::Downloads: return icons::Download;
    case fs::PlaceKind::Pictures: return icons::Image;
    case fs::PlaceKind::Music: return icons::FileMusic;
    case fs::PlaceKind::Videos: return icons::Video;
  }
  return icons::Folder;
}

// A copy of what formatting put in scratch, in the render region.
template<typename F> Str render_str(Ui& ui, F&& f) {
  ArenaScope scope(scratch());
  return ui.str(f(scratch()));
}

inline bool is_text_control(const Element* el) { return el && (el->tag == Tag::Input || el->tag == Tag::TextArea); }

// inkwell ui overlay classes (dialog, dropdown menu, context menu).
constexpr Str kDialogOverlay =
    "fixed inset-0 z-50 bg-black/40 data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0";
constexpr Str kDialogContent =
    "fixed top-[50%] left-[50%] z-50 grid w-full max-w-[calc(100%-2rem)] translate-x-[-50%] translate-y-[-50%] gap-4 "
    "rounded-none border border-border bg-background p-6 text-sm shadow-lg duration-200 outline-none data-[state=closed]:animate-out "
    "data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 data-[state=open]:animate-in "
    "data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95 sm:max-w-lg";
constexpr Str kDialogHeader = "flex flex-col gap-2 text-center sm:text-start";
constexpr Str kDialogFooter = "flex flex-col-reverse gap-2 sm:flex-row sm:justify-end";
constexpr Str kDialogTitle = "text-lg leading-none font-semibold";
constexpr Str kDialogDescription = "text-sm text-muted-foreground";
constexpr Str kMenuContent =
    "z-50 max-h-(--ui-context-menu-content-available-height) min-w-[8rem] "
    "origin-(--ui-context-menu-content-transform-origin) overflow-x-hidden overflow-y-auto rounded-none border "
    "border-border bg-popover p-1 text-popover-foreground shadow-lg data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
    "data-[state=closed]:zoom-out-95 data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
constexpr Str kMenuItem =
    "relative flex cursor-default items-center gap-2 rounded-none px-2 py-1.5 text-sm outline-hidden select-none "
    "focus:bg-primary-text/10 focus:text-primary-text data-[disabled]:pointer-events-none data-[disabled]:opacity-50 "
    "data-[inset]:pl-8 data-[variant=destructive]:text-destructive data-[variant=destructive]:focus:bg-destructive/10 "
    "data-[variant=destructive]:focus:text-destructive "
    "[&_svg]:pointer-events-none [&_svg]:shrink-0 [&_svg:not([class*='size-'])]:size-4 "
    "[&_svg:not([class*='text-'])]:text-muted-foreground data-[variant=destructive]:*:[svg]:text-destructive!";
constexpr Str kMenuWide = "w-60";
constexpr Str kMenuContentWide = class_literals::joined<kMenuContent, kMenuWide>;
constexpr Str kMenuSeparator = "-mx-1 my-1 h-px bg-border";
constexpr Str kMenuShortcut = "ml-auto text-xs tracking-widest text-muted-foreground";

}  // namespace files
