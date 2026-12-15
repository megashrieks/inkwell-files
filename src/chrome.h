#pragma once
// The window's chrome around the folder: the tab bar, the header (the path as a breadcrumb title that
// turns into an address field, the new folder button, then the toolbar: back, forward, up, the
// search, sorting, the grid and list views, the preview pane, refresh), the operations panel and the
// status bar.
#include "file_list.h"
#include "ui/gesture.h"

namespace files {

constexpr Str kIconButton =
    "inline-flex size-7 shrink-0 items-center justify-center rounded-none text-muted-foreground transition-colors "
    "outline-none hover:bg-primary-text/10 hover:text-primary-text active:bg-primary-text/15 focus-visible:ring-1 focus-visible:ring-ring "
    "disabled:pointer-events-none disabled:opacity-40 [&_svg]:size-3.5";
constexpr Str kTitleBarIconButton =
    "inline-flex size-6 shrink-0 items-center justify-center rounded-none text-muted-foreground transition-colors "
    "outline-none hover:bg-primary-text/10 hover:text-primary-text active:bg-primary-text/15 focus-visible:ring-1 focus-visible:ring-ring "
    "disabled:pointer-events-none disabled:opacity-40 [&_svg]:size-3.5";

// ---------------------------------------------------------------------------------------------
// Tabs, in the window's title bar (the system's title bar: a row above the toolbar). The tabs, the
// new tab button and the close buttons take input; the rest of the bar moves the window (a double
// click maximizes it). A tab dragged sideways takes its place among the others. The tabs narrow to
// their minimum, then the strip scrolls (the wheel scrolls it sideways) and the active tab stays in
// view (also after a keyboard move); the new tab button and a stretch of caption stay beside them. A
// right click opens the tab menu (overlays.h); on the keyboard, the active tab takes the focus
// (Tab) and Shift+F10 or the menu key open it.

constexpr f32 kTabGap = 4;  // gap-1 between the tabs

// -mb-px lays the tab's last px on the bar's border and pb-px keeps the content off it, so the
// icon and the title center between the tab's 1 px top border and the bar's border: on the tab's
// center.
constexpr Str kTab =
    "group/tab relative -mb-px flex h-[26px] w-44 min-w-24 shrink cursor-default items-center gap-1.5 rounded-none border "
    "border-b-0 border-transparent px-2 pb-px text-xs text-muted-foreground outline-none select-none translate-x-(--x) "
    "transition-transform duration-150 ease-out hover:bg-background/60 focus-visible:ring-1 "
    "focus-visible:ring-ring data-[active]:border-border "
    "data-[active]:bg-background data-[active]:text-foreground";
// While dragged: above its neighbors, following the pointer.
constexpr Str kTabDragged =
    "group/tab relative z-10 -mb-px flex h-[26px] w-44 min-w-24 shrink cursor-default items-center gap-1.5 rounded-none border "
    "border-b-0 border-border bg-background px-2 pb-px text-xs text-foreground shadow-sm select-none translate-x-(--x)";
constexpr Str kTabClose =
    "ml-auto inline-flex size-4 shrink-0 items-center justify-center rounded-none text-muted-foreground opacity-0 "
    "group-hover/tab:opacity-100 group-data-[active]/tab:opacity-100 hover:bg-primary-text/10 hover:text-primary-text "
    "[&_svg]:size-3";
// The title clips across only and is trimmed to its capitals, so the tab's items-center centers
// the capitals, not the full line box.
constexpr Str kTabTitle = "min-w-0 overflow-x-clip text-ellipsis whitespace-nowrap text-box-trim-both text-box-edge-cap";
// The new tab button sits in a box like a tab's (on the bar's border, its content between a 1 px
// top edge and that border), so it centers on the tabs' icons and titles while staying inside the
// bar.
constexpr Str kTabAddBox = "-mb-px flex h-[26px] shrink-0 items-center py-px";

inline u32 tab_index_of(Model* m, u32 id) {
  for (u32 k = 0; k < m->tabs.len; k++)
    if (m->tabs[k]->id == id) return k;
  return m->tabs.len;
}

// Whether a press on el is on a tab's close button (it closes; it does not drag the tab).
inline bool on_tab_close(const Element* el) {
  for (; el; el = el->parent) {
    if (const Attr* a = find_attr(el, "data-slot"); a && a->value == "tab-close") return true;
    if (const Attr* a = find_attr(el, "role"); a && a->value == "tab") return false;
  }
  return false;
}

struct FileTabProps {
  Model* m = nullptr;
  Str title;  // in the tab bar's render region (a refresh frees the folder view it comes from)
  u32 id = 0;
  bool active = false;
  bool closable = false;
  u16 index = 0;  // its place in the strip (a move reveals it)
  bool operator==(const FileTabProps&) const = default;
};

inline Node* FileTab(Ui& ui, const FileTabProps& p) {
  Model* m = p.m;
  u32 id = p.id;
  Ref<Element*> self = ui.use_ref<Element*>(nullptr);
  // The drag: the tab's index at the press, and its offset from its slot (the tabs move under it).
  Ref<u32> from = ui.use_ref(0u);
  StateHandle<f32> shift = ui.use_state(0.f);
  Drag drag = use_drag(
      ui, {.axis = DragAxis::X,
           .disabled = !p.closable,  // a single tab stays where it is
           .accept = [](const Event& e) { return !on_tab_close(e.target); },
           .on_start = [m, id, from](const DragInfo&) { from.set(tab_index_of(m, id)); },
           .on_move =
               [m, id, from, shift](const DragInfo& d) {
                 u32 k = tab_index_of(m, id), n = m->tabs.len;
                 if (k >= n) return;
                 f32 pitch = d.box.w() + kTabGap;
                 i32 to = clamp((i32)from.get() + (i32)floorf(d.offset.x / pitch + 0.5f), 0, (i32)n - 1);
                 if ((u32)to != k) tab_move(m, k, (u32)to);
                 f32 x = d.offset.x - (f32)(to - (i32)from.get()) * pitch;
                 if (to == 0) x = max(x, 0.f);
                 if (to == (i32)n - 1) x = min(x, 0.f);
                 shift.set(x);
               },
           .on_end =
               [m, id, from, shift](const DragInfo& d) {
                 if (d.cancelled) tab_move(m, tab_index_of(m, id), from.get());
                 shift.set(0);
               }});
  // Coming up (a click, a key, a new tab) or moved (Ctrl+Shift+PageUp, a drag that ended): into the
  // strip's view. When the strip had the keyboard (another tab focused, then Ctrl+Tab), the focus
  // follows, so the tab menu's keys act on the tab shown; a focused list or field keeps it.
  Document* doc = ui.document();
  ui.use_layout_effect(
      [self, doc, active = p.active, dragging = drag.dragging] {
        Element* el = self.get();
        if (!active || !el) return;
        if (doc->focus && doc->focus != el && el->parent) {
          for (Element* f = doc->focus; f; f = f->parent)
            if (f == el->parent) {
              focus(doc, el, doc->focus_visible);
              break;
            }
        }
        if (!dragging) scroll_into_view(el);
      },
      p.active, p.index, drag.dragging);
  Node* close = p.closable ? ui.el(Tag::Button, kTabClose, ui.icon("", icons::X))
                                 ->aria("label", "Close tab")
                                 ->data("slot", "tab-close")
                                 ->tab_index(-1)
                                 ->on_click([m, id](Event& e) {
                                   e.stop_propagation();
                                   tab_close(m, tab_index_of(m, id));
                                 })
                           : nullptr;
  Node* n = ui.div(drag.dragging ? kTabDragged : kTab, ui.icon("size-3.5 shrink-0 text-amber-400 fill-amber-400/25", icons::Folder),
                   ui.text(kTabTitle, p.title), close)
                ->role("tab")
                ->aria("selected", p.active ? Str("true") : Str("false"))
                ->tab_index(p.active ? 0 : -1)
                ->var("--x", ui.fmt("%gpx", (f64)shift.get()))
                ->on_pointer_down([m, id](Event& e) {
                  if (e.button == platform::MouseButton::Left) tab_activate(m, tab_index_of(m, id));
                })
                ->on_pointer_up([m, id](Event& e) {
                  if (e.button == platform::MouseButton::Middle) tab_close(m, tab_index_of(m, id));
                })
                ->on_context_menu([m, id](Event& e) {
                  e.prevent_default();
                  menu_open_tab(m, e.pos, id);
                })
                ->on_key_down([m, id](Event& e) {
                  bool shift = e.mods & platform::ModShift;
                  if (e.prevented || !(e.key == platform::Key::Menu || (e.key == platform::Key::F10 && shift))) return;
                  e.prevent_default();
                  Rect box = element_box(e.current, nullptr).border;
                  menu_open_tab(m, {box.x0 + 12, box.y1}, id);
                })
                ->ref(self);
  if (p.active) n->data("active", Str());
  return drag.bind(n);
}

// The title bar: the tab strip, new-tab button, drag gap, and Theme button (before the window
// caption controls). The Theme button opens the theme dialog, as the palette's "Change theme"
// does; it is a Tab stop, stays reachable with --system-title-bar, and does not drag the window.
inline Node* TabBar(Ui& ui) {
  Model* m = use_model(ui, ChangedTabs | ChangedTabOrder | ChangedNav);
  Node** tabs = ui.alloc<Node*>(m->tabs.len);
  for (u32 i = 0; i < m->tabs.len; i++) {
    Tab* t = m->tabs[i];
    Str title = tab_title(t);
    tabs[i] = ui.c(FileTab, FileTabProps{.m = m,
                                         .title = title.len() ? ui.str(title) : Str("New tab"),
                                         .id = t->id,
                                         .active = i == m->active,
                                         .closable = m->tabs.len > 1,
                                         .index = (u16)min(i, 0xFFFFu)})
                  ->key((u64)t->id);
  }
  Node* add = ui.el(Tag::Button, kTitleBarIconButton, ui.icon("", icons::Plus))
                  ->aria("label", "New tab")
                  ->tab_index(-1)
                  ->on_click([m] {
                    Tab* t = active_tab(m);
                    String p(t ? tab_path(t) : Str());
                    tab_open(m, p.str());
                  });
  Node* theme = Tooltip(ui, {},
                        TooltipTrigger(ui, {},
                                       ui.el(Tag::Button, kTitleBarIconButton, ui.icon("", icons::Palette))
                                           ->aria("label", "Theme")
                                           ->on_click([m] { show_theme(m); })),
                        TooltipContent(ui, {.side = SideBottom}, ui.el(Tag::P, "", "Theme")));
  return TitleBar(ui, {.classes = "h-8 items-end gap-1 bg-muted/60 ps-2"},
                  ui.div("-mb-px flex min-w-0 shrink items-end gap-1 overflow-x-auto overflow-y-hidden pb-px scrollbar-none",
                         Slice<Node*>(tabs, m->tabs.len))
                      ->role("tablist")
                      ->on(EventType::Wheel,
                           [](Event& e) {
                             // The wheel's turn scrolls the strip sideways (a sideways one does by itself).
                             Element* el = e.current;
                             if (e.delta.x == 0 && scroll_to(el, {el->scroll().x + e.delta.y, el->scroll().y}))
                               e.prevent_default();
                           }),
                  ui.div(kTabAddBox, add),
                  ui.div("h-full min-w-12 flex-1")->test_id("titlebar-gap"),
                  ui.div("flex h-full shrink-0 items-center pe-1", theme));
}

// ---------------------------------------------------------------------------------------------
// The path bar: the folder's components as buttons; a click beside them (or Ctrl+L) edits the path.

struct Crumb {
  Str label;
  Str path;
  bool operator==(const Crumb&) const = default;
};

struct SiblingPopupProps {
  Model* m;
  Str path;
  Ref<Element*> trigger;
  StateHandle<bool> open;
};

struct SiblingFolders {
  Model* m = nullptr;
  StateHandle<bool> open;
  String parent, current;
  Array<const fs::Entry*> folders;  // borrowed until the popup closes its listing
  fs::Listing* listed = nullptr;
  bool ready = false;  // listed, or a fixture's folders (Model::fixture)
  bool hidden = false;
  u32 revision = 0, highlight = kNoIndex;

  void refilter(u32 cursor) {
    const fs::Entry* keep = cursor < folders.len ? folders[cursor] : nullptr;
    hidden = m->settings.show_hidden;
    folders.clear();
    u32 current_row = kNoIndex;
    highlight = kNoIndex;
    for (const fs::Entry* e : listed ? fs::list_sorted(listed) : m->fixture_folders) {
      if (!e->is_dir()) break;
      if ((e->flags & fs::EntryHidden) && !hidden) continue;
      if (e == keep) highlight = folders.len;
      if (e->name() == current.str()) current_row = folders.len;
      folders.push(e);
    }
    if (highlight == kNoIndex) highlight = current_row != kNoIndex || !folders.len ? current_row : 0;
    revision++;
  }

  void choose(u32 i) {
    if (i >= folders.len) return;
    ArenaScope scope(scratch());
    Str target = fs::path_join(scratch(), parent.str(), folders[i]->name());
    open.set(false);
    FolderView* view = active_view(m);
    if (!view || view->path.str() != target) navigate(m, target);
    focus_list(m);
  }
};

// List only on demand. Sorting runs on the listing worker; only the visible options mount.
inline Node* SiblingPopup(Ui& ui, const SiblingPopupProps& p) {
  Model* m = use_model(ui, ChangedSettings);
  auto* data = ui.use_ref(SiblingFolders{}).ptr();
  if (!data->m) {
    data->m = p.m;
    data->open = p.open;
    data->parent.append(fs::path_parent(p.path));
    data->current.append(fs::path_name(p.path));
  }
  auto phase = ui.use_state(Phase::Listing);
  auto selection = use_selection(ui, {.multiple = false});
  auto list = use_virtual_list(ui);
  auto content = ui.use_ref<Element*>(nullptr);
  ov::Layer* layer = ov::use_dismissable_layer(ui, content, {
      .on_interact_outside = [trigger = p.trigger](Event& e) {
        if (inside(e.target, trigger.get())) e.prevent_default();
      },
      .on_dismiss = [open = p.open] { open.set(false); }});
  ov::use_focus_scope(ui, content, {.trapped = true, .return_focus = p.trigger});
  ui.use_effect([data, phase] {
    fs::Listing* listing = nullptr;
    if (data->m->fixture) {
      data->ready = true;
      phase.set(Phase::Done);
    } else {
      listing = fs::list({
          .path = data->parent.str(), .details = false,
          .on_done = [data, phase](fs::Listing* l, const fs::ListResult& result) {
            data->listed = l;
            data->ready = true;
            phase.set(result.error == fs::Error::None ? Phase::Done : Phase::Failed);
          },
          .sorted = true});
    }
    return [listing] {
      if (listing) fs::list_close(listing);
    };
  });
  if (data->ready && (!data->revision || data->hidden != m->settings.show_hidden))
    data->refilter(selection.get().cursor);
  ui.use_layout_effect([data, list, selection] {
    selection.update([&](ui::Selection& s) {
      if (data->highlight != kNoIndex) s.select(data->highlight);
      else s.clamp(0);
    });
    if (list.scroller()) {
      if (selection.get().cursor != kNoIndex) list.scroll_to_index(selection.get().cursor);
      list.focus();
    }
  }, data->revision);
  Node* options = nullptr;
  if (data->folders.len) {
    options = VirtualList(ui, {
        .count = data->folders.len,
        .row = [data](Ui& ui, u32 i) {
          return ui.div("flex h-7 items-center gap-2 rounded-none px-2 text-sm "
                        "data-[state=selected]:bg-primary-text/10 data-[state=selected]:text-primary-text "
                        "hover:bg-primary-text/10 hover:text-primary-text [&_svg]:size-4", ui.icon("", icons::Folder),
                        ui.text("truncate", data->folders[i]->name()))
              ->on_click([data, i](Event& e) { e.stop_propagation(); data->choose(i); });
        },
        .row_height = 28, .version = data->revision, .classes = "h-(--choices-h) outline-none", .handle = list, .selection = selection,
        .label = [data](u32 i) { return data->folders[i]->name(); },
        .on_activate = [data](u32 i) { data->choose(i); }, .aria_label = "Sibling folders"})->key("folder-choices");
  } else {
    Str message = phase.get() == Phase::Listing ? Str("Loading folders...") :
                  phase.get() == Phase::Failed ? Str("Cannot list folders") : Str("No folders");
    options = ui.text("px-2 py-1 text-sm text-muted-foreground", message);
  }
  Node* body = ui.div("w-56 rounded-none border border-border bg-popover p-1 text-popover-foreground shadow-lg outline-none", options)
                   ->var("--choices-h", ui.fmt("%upx", min(8u, data->folders.len) * 28))
                   ->tab_index(-1)->ref(content);
  return ov::Portal(ui, {.slot = "sibling-folders"},
                    ov::layer_scope(ui, layer, ov::AnchoredContent(ui,
                        {.anchor = p.trigger, .align = ov::AnchoredAlign::Start, .side_offset = 4}, body)));
}

inline Node* SiblingButton(Ui& ui, const Crumb& crumb) {
  auto open = ui.use_state(false);
  auto trigger = ui.use_ref<Element*>(nullptr);
  Node* button = ui.el(Tag::Button, "inline-flex size-5 shrink-0 items-center justify-center rounded-none text-muted-foreground "
                      "outline-none hover:bg-primary-text/10 hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring [&_svg]:size-3.5",
                      ui.icon("", icons::ChevronDown))
                     ->aria("label", ui.fmt("Switch folder beside %.*s", (int)crumb.label.len(), crumb.label.ptr))
                     ->aria("haspopup", "listbox")->aria("expanded", open.get() ? Str("true") : Str("false"))
                     ->ref(trigger)->on_click([open](Event& e) { e.stop_propagation(); open.set(!open.get()); });
  Model* m = ui.use_context(kAppCtx).m;
  return ui.fragment(button, open.get() ? ui.c(SiblingPopup, SiblingPopupProps{m, crumb.path, trigger, open}) : nullptr);
}

// The components of path, each with the path up to it ("C:\", "Users", "me").
inline u32 path_crumbs(Ui& ui, Str path, Crumb* out, u32 cap) {
  if (!cap) return 0;
  auto is_sep = [](char c) {
#if IW_OS_WINDOWS
    return c == '\\' || c == '/';
#else
    return c == '/';
#endif
  };
  u32 n = 0;
  usize i = 0;
#if IW_OS_WINDOWS
  if (path.len() >= 2 && path[1] == ':') {
    i = path.len() > 2 && is_sep(path[2]) ? 3 : 2;
    out[n++] = {ui.str(sub(path, 0, 2)), ui.str(sub(path, 0, i))};
  } else if (path.len() >= 2 && is_sep(path[0]) && is_sep(path[1])) {
    // \\server\share
    usize k = 2, parts = 0;
    while (k < path.len() && parts < 2) {
      while (k < path.len() && !is_sep(path[k])) k++;
      parts++;
      if (parts < 2 && k < path.len()) k++;
    }
    out[n++] = {ui.str(sub(path, 0, k)), ui.str(sub(path, 0, k))};
    i = k < path.len() ? k + 1 : k;
  } else if (path.len() && is_sep(path[0])) {
    Str root = ui.str(sub(path, 0, 1));
    out[n++] = {root, root};
    i = 1;
  }
#else
  if (path.len() && path[0] == '/') {
    out[n++] = {"/", "/"};
    i = 1;
  }
#endif
  while (i < path.len() && n < cap) {
    usize s = i;
    while (i < path.len() && !is_sep(path[i])) i++;
    if (i > s) out[n++] = {ui.str(sub(path, s, i - s)), ui.str(sub(path, 0, i))};
    i++;
  }
  return n;
}

inline Node* AddressField(Ui& ui) {
  Model* m = use_model(ui, ChangedEdit);
  Ref<Element*> input = ui.use_ref<Element*>(nullptr);
  Runtime* rt = ui.use_context(kAppCtx).rt;
  Document* doc = ui.document();
  ui.use_layout_effect([input, rt, doc] {
    Element* el = input.get();
    if (!el) return;
    focus(doc, el, true);
    if (rt) text_field_select(&rt->text_input, el, 0, (u32)el->text.len());
  });
  return ui.el(Tag::Input,
               "h-7 w-full min-w-0 rounded-none border border-ring bg-background px-2 text-xs outline-none ring-1 "
               "ring-ring selection:bg-selection selection:text-selection-foreground")
      ->attr("type", "text")
      ->aria("label", "Address")
      ->value(m->address.text.str())
      ->ref(input)
      ->test_id("address-input")
      ->on_input([m](Event& e) { address_set_text(m, e.text); })
      ->on_key_down([m](Event& e) {
        if (e.key == platform::Key::Enter) {
          e.prevent_default();
          address_commit(m);
        } else if (e.key == platform::Key::Escape) {
          e.prevent_default();
          address_cancel(m);
        }
      })
      ->on_blur([m] {
        if (m->address.active) {
          m->address = Edit{};
          notify(m, ChangedEdit);
        }
      });
}

// ---------------------------------------------------------------------------------------------
// The page title: the folder's path as a breadcrumb, its first segment the place it is in (Home,
// Documents) or its drive, in the accent color. A long path keeps its first and last two segments.
// The chevrons list sibling folders, the last button opens folder actions, and the space beside
// the segments (or Ctrl+L) edits the path.
inline Node* PathBar(Ui& ui) {
  Model* m = use_model(ui, ChangedNav | ChangedTabs | ChangedEdit | ChangedPlaces | ChangedBookmarks);
  // Keyed: the field takes the crumbs' place in the bar's children.
  if (m->address.active) return ui.div("flex h-7 min-w-0 flex-1 items-center", ui.c(AddressField)->key("address"));
  Tab* t = active_tab(m);
  Str path = t ? tab_path(t) : Str();
  Crumb crumbs[128];
  u32 n = path_crumbs(ui, path, crumbs, IW_COUNT(crumbs));
  // The deepest place the path is in.
  i32 place = -1;
  Str place_name;
  for (const Place& p : m->places)
    for (u32 i = 0; i < n; i++)
      if ((i32)i > place && same_path(crumbs[i].path, p.path.str())) {
        place = (i32)i;
        place_name = ui.str(p.name.str());
      }
  u32 first = place < 0 ? 0 : (u32)place;
  if (n) crumbs[first].label = place < 0 ? crumbs[first].label : place_name;
  // Shown: the first segment, then the rest, or "..." and the last two.
  u32 shown[4], count = 0;
  bool gap = false;
  if (n) {
    shown[count++] = first;
    u32 rest = n - first - 1;
    if (rest > 3) {
      gap = true;
      shown[count++] = n - 2;
      shown[count++] = n - 1;
    } else {
      for (u32 i = first + 1; i < n; i++) shown[count++] = i;
    }
  }
  Node** kids = ui.alloc<Node*>(count * 3 + 5);
  u64 page = t ? hash_combine(t->id, hash_of(path)) : 0;
  u32 k = 0;
  auto separator = [&] { return ui.el(Tag::Span, "shrink-0 px-0.5 text-base leading-6 font-light text-muted-foreground", "/"); };
  for (u32 s = 0; s < count; s++) {
    u32 i = shown[s];
    if (s) kids[k++] = separator();
    if (s == 1 && gap) {
      kids[k++] = ui.el(Tag::Button,
                        "inline-flex h-7 shrink-0 items-center rounded-none px-1 text-base leading-6 text-muted-foreground "
                        "outline-none hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring",
                        "...")
                      ->aria("label", "Show the full path")
                      ->tab_index(-1)
                      ->on_click([m](Event& e) {
                        e.stop_propagation();
                        address_start(m);
                      });
      kids[k++] = separator();
    }
    Str target = crumbs[i].path;
    bool last = s + 1 == count;
    Str classes = s == 0 ? Str("inline-flex h-7 min-w-0 shrink-0 items-center rounded-none px-1 text-base leading-6 font-semibold "
                               "text-primary-text outline-none hover:underline focus-visible:ring-1 focus-visible:ring-ring")
                  : last ? Str("inline-flex h-7 min-w-0 shrink items-center rounded-none px-1 text-base leading-6 text-foreground "
                               "outline-none hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring")
                         : Str("inline-flex h-7 min-w-0 shrink items-center rounded-none px-1 text-base leading-6 "
                               "text-muted-foreground outline-none hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring");
    // Trim breadcrumb labels to their capitals and clip horizontally only, so items-center aligns
    // each label's capitals with its sibling chevron.
    constexpr Str kCrumbText =
        "min-w-0 overflow-x-clip text-ellipsis whitespace-nowrap text-box-trim-both text-box-edge-cap";
    Node* crumb = ui.el(Tag::Button, classes, ui.text(kCrumbText, crumbs[i].label))
                      ->tab_index(-1)
                      ->on_click([m, target](Event& e) {
                        e.stop_propagation();
                        String p(target);
                        navigate(m, p.str());
                        focus_list(m);
                      });
    if (last) crumb->data("last", Str())->aria("current", "page");
    if (fs::path_parent(target).len())
      crumb = ui.div(s == 0 ? Str("flex min-w-0 shrink-0 items-center") : Str("flex min-w-0 shrink items-center"), crumb,
                     ui.c(SiblingButton, crumbs[i])->key(hash_combine(page, hash_of(target))));
    kids[k++] = crumb;
  }
  if (count) {
    bool bookmarked = is_bookmarked(m, path);
    Str bm_path = ui.str(path);
    Node* bm_btn =
        ui.el(Tag::Button,
              "ml-0.5 inline-flex size-6 shrink-0 items-center justify-center rounded-none text-muted-foreground "
              "outline-none hover:bg-primary-text/10 hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring "
              "data-[active]:text-primary-text [&_svg]:size-3.5",
              ui.icon(bookmarked ? Str("fill-current") : Str(), icons::Bookmark))
            ->aria("label", bookmarked ? Str("Remove Bookmark") : Str("Add to Bookmarks"))
            ->aria("pressed", bookmarked ? Str("true") : Str("false"))
            ->attr("title", bookmarked ? Str("Remove Bookmark") : Str("Add to Bookmarks"))
            ->test_id("bookmark-toggle")
            ->tab_index(-1)
            ->on_click([m, bm_path](Event& e) {
              e.stop_propagation();
              String target(bm_path);
              bookmark_toggle(m, target.str());
            });
    if (bookmarked) bm_btn->data("active", Str());
    kids[k++] = bm_btn;
    kids[k++] = ui.el(Tag::Button,
                      "ml-0.5 inline-flex size-6 shrink-0 items-center justify-center rounded-none text-muted-foreground "
                      "outline-none hover:bg-primary-text/10 hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring [&_svg]:size-3.5",
                      ui.icon("", icons::Ellipsis))
                    ->aria("label", "Folder actions")
                    ->tab_index(-1)
                    ->on_click([m](Event& e) {
                      e.stop_propagation();
                      Rect box = element_box(e.current, nullptr).border;
                      menu_open(m, {box.x0, box.y1 + 4}, false);
                    });
  }
  return ui.div("flex h-7 min-w-0 flex-1 items-center overflow-hidden", Slice<Node*>(kids, k),
                ui.div("h-full min-w-6 flex-1"))
      ->role("navigation")
      ->aria("label", "Path")
      ->test_id("path-bar")
      ->on_click([m] { address_start(m); });
}

// ---------------------------------------------------------------------------------------------
// The search: the folder's rows whose names contain the text (then, fuzzy, those with its letters
// in order). Plain text with a leading icon until hovered or focused.

inline Node* FilterBox(Ui& ui) {
  Model* m = use_model(ui, ChangedEdit | ChangedFocus | ChangedTabs | ChangedNav | ChangedPlaces);
  Ref<Element*> input = ui.use_ref<Element*>(nullptr);
  Document* doc = ui.document();
  u32 seq = m->focus_filter_seq;
  Runtime* rt = ui.use_context(kAppCtx).rt;
  ui.use_layout_effect(
      [input, doc, seq, rt] {
        Element* el = input.get();
        if (!seq || !el) return;
        focus(doc, el, true);
        if (rt) text_field_select(&rt->text_input, el, 0, (u32)el->text.len());
      },
      seq);
  bool on = m->filter.len() > 0;
  FolderView* v = active_view(m);
  Str name = v ? fs::path_name(v->path.str()) : Str();
  if (v)
    for (const Place& p : m->places)
      if (same_path(p.path.str(), v->path.str())) name = p.name.str();
  Str placeholder = name.len() ? ui.fmt("Search %.*s", (int)min<usize>(name.len(), 40), name.ptr) : Str("Search");
  return ui.div("relative flex w-64 min-w-0 shrink items-center",
                ui.icon("pointer-events-none absolute left-2 size-3.5 text-muted-foreground", icons::Search),
                ui.el(Tag::Input,
                      "h-7 w-full min-w-0 rounded-none border border-transparent bg-transparent pr-6 pl-7 text-xs "
                      "transition-[color,border-color,box-shadow] outline-none placeholder:text-muted-foreground "
                      "hover:border-input focus-visible:border-ring focus-visible:bg-card focus-visible:ring-1 "
                      "focus-visible:ring-ring selection:bg-selection selection:text-selection-foreground")
                    ->attr("type", "text")
                    ->placeholder(placeholder)
                    ->aria("label", "Filter")
                    ->attr("title", "Search file and folder names")
                    ->value(m->filter.str())
                    ->ref(input)
                    ->test_id("filter")
                    ->on_input([m](Event& e) { set_filter(m, e.text); })
                    ->on_key_down([m](Event& e) {
                      using platform::Key;
                      if (e.key == Key::Escape) {
                        e.prevent_default();
                        clear_status(m);
                        set_filter(m, "");
                        focus_list(m);
                      } else if (e.key == Key::Down || e.key == Key::Enter) {
                        e.prevent_default();
                        FolderView* v = active_view(m);
                        if (v && v->count() && v->cursor == kNoRow) move_cursor(m, 0, false, false);
                        if (e.key == Key::Enter && v && v->count()) open_selection(m);
                        else focus_list(m);
                      }
                    }),
                on ? ui.el(Tag::Button,
                           "absolute right-1 inline-flex size-5 items-center justify-center rounded-none text-muted-foreground "
                           "hover:bg-primary-text/10 hover:text-primary-text [&_svg]:size-3",
                           ui.icon("", icons::X))
                         ->aria("label", "Clear filter")
                         ->tab_index(-1)
                         ->on_click([m] {
                           set_filter(m, "");
                           focus_list(m);
                         })
                   : nullptr);
}

// ---------------------------------------------------------------------------------------------
// Sorting: a button showing the order, and its menu.

inline Str sort_name(fs::SortBy by) {
  switch (by) {
    case fs::SortBy::Name: return "Name";
    case fs::SortBy::Size: return "Size";
    case fs::SortBy::Modified: return "Modified";
    case fs::SortBy::Created: return "Created";
    case fs::SortBy::Type: return "Type";
  }
  return "Name";
}

constexpr Str kSortMenuW = "w-52";
constexpr Str kGhostButton =
    "inline-flex h-7 shrink-0 items-center gap-1 rounded-none px-2 text-xs font-medium text-muted-foreground "
    "outline-none transition-colors hover:bg-primary-text/10 hover:text-primary-text active:bg-primary-text/15 "
    "focus-visible:ring-1 focus-visible:ring-ring data-[state=open]:bg-primary-text/10 data-[state=open]:text-primary-text "
    "[&_svg]:size-3.5 [&_svg]:shrink-0";

inline Node* SortButton(Ui& ui) {
  Model* m = use_model(ui, ChangedSettings | ChangedTabs | ChangedNav);
  StateHandle<bool> open = ui.use_state(false);
  Ref<Element*> trigger = ui.use_ref<Element*>(nullptr);
  Ref<Element*> content = ui.use_ref<Element*>(nullptr);
  Document* doc = ui.document();
  bool is_open = open.get();
  ov::Layer* layer = ov::use_dismissable_layer(ui, content, {.open = is_open, .modal = false, .on_dismiss = [open] {
                                                               open.set(false);
                                                             }});
  ov::use_focus_scope(ui, content, {.active = is_open, .trapped = true, .initial_focus = content});
  const fs::SortOptions& s = active_sort(m);
  Node* button = ui.el(Tag::Button, kGhostButton,
                       ui.icon("", s.descending ? icons::ArrowDownWideNarrow : icons::ArrowUpNarrowWide),
                       ui.text("", sort_name(s.by)), ui.icon("size-3.5! opacity-70", icons::ChevronDown))
                     ->aria("label", "Sort")
                     ->aria("haspopup", "menu")
                     ->aria("expanded", is_open ? Str("true") : Str("false"))
                     ->data("state", is_open ? Str("open") : Str("closed"))
                     ->ref(trigger)
                     ->on_click([open] { open.set(!open.get()); });
  if (!is_open) return button;
  Ui* u = &ui;
  auto keys = [doc, content, u](Event& e) {
    if (e.type == EventType::KeyDown && e.key == platform::Key::Tab) {
      e.prevent_default();
      return;
    }
    ov::menu_key(doc, content.get(), e, u->now());
  };
  auto item = [&](Str label, bool checked, fs::SortBy by, bool descending) {
    Model* mm = m;
    u64 packed = (u64)by | ((u64)descending << 8);
    return ui.div(kMenuItem, ui.icon(checked ? Str("text-primary-text") : Str("invisible"), icons::Check), label)
        ->role("menuitemradio")
        ->aria("checked", checked ? Str("true") : Str("false"))
        ->tab_index(-1)
        ->on_click([mm, open, packed] {
          open.set(false);
          set_sort(mm, (fs::SortBy)(packed & 0xFF), (packed >> 8) != 0);
        })
        ->on_pointer_enter([doc](Event& e) { focus(doc, e.current, false); });
  };
  auto by = [&](Str label, fs::SortBy b) {
    bool desc = b == s.by ? s.descending : b != fs::SortBy::Name && b != fs::SortBy::Type;
    return item(label, s.by == b, b, desc);
  };
  Node* menu = ui.div(class_literals::joined<kMenuContent, kSortMenuW>,
                      ui.div("px-2 py-1 text-[10px] font-semibold tracking-wide text-muted-foreground uppercase", "Sort by"),
                      by("Name", fs::SortBy::Name), by("Date modified", fs::SortBy::Modified), by("Size", fs::SortBy::Size),
                      by("Type", fs::SortBy::Type), ui.div(kMenuSeparator)->role("separator"),
                      item("Ascending", !s.descending, s.by, false), item("Descending", s.descending, s.by, true))
                   ->ref(content)
                   ->tab_index(-1)
                   ->role("menu")
                   ->data("state", "open")
                   ->on(EventType::KeyDown, keys)
                   ->on(EventType::Text, keys)
                   ->test_id("sort-menu");
  return ui.fragment(button, ov::Portal(ui, {.slot = "sort-menu-portal"},
                                        ov::layer_scope(ui, layer,
                                                        ov::AnchoredContent(ui,
                                                                            {.anchor = trigger,
                                                                             .side = SideBottom,
                                                                             .align = ov::AnchoredAlign::End,
                                                                             .side_offset = 4,
                                                                             .name = "context-menu"},
                                                                            menu))));
}

// ---------------------------------------------------------------------------------------------
// The header: the breadcrumb title and the new folder button, then the toolbar (history, search,
// sorting, the grid and list views, the preview pane, refresh).

constexpr Str kToolbarToggleGroup =
    "inline-flex shrink-0 items-center overflow-hidden rounded-none border border-border bg-card "
    "[&>*:not(:first-child)]:border-l";
constexpr Str kToggleButton =
    "inline-flex size-[26px] shrink-0 items-center justify-center rounded-none text-muted-foreground outline-none "
    "transition-colors hover:bg-primary-text/10 hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring "
    "data-[state=on]:bg-primary-text/15 data-[state=on]:text-primary-text [&_svg]:size-3.5";

inline Node* Toolbar(Ui& ui) {
  Model* m = use_model(ui, ChangedNav | ChangedTabs | ChangedSettings);
  Tab* t = active_tab(m);
  bool back = t && can_go_back(t), fwd = t && can_go_forward(t);
  FolderView* v = active_view(m);
  bool up = v && fs::path_parent(v->path.str()).len();
  auto button = [&](IconId icon, Str label, bool enabled, Fn<void()> fn) {
    Node* n = ui.el(Tag::Button, kIconButton, ui.icon("", icon))->aria("label", label)->tab_index(-1)->on_click(fn);
    if (!enabled) n->disabled();
    return n;
  };
  auto toggle = [&](IconId icon, Str label, bool on, Fn<void()> fn) {
    return ui.el(Tag::Button, kToggleButton, ui.icon("", icon))
        ->aria("label", label)
        ->aria("pressed", on ? Str("true") : Str("false"))
        ->data("state", on ? Str("on") : Str("off"))
        ->on_click(fn);
  };
  bool grid = m->settings.view == ViewMode::Grid, preview = m->settings.preview;
  bool newest = v && v->sort.by == fs::SortBy::Modified && v->sort.descending;
  Node* divider = ui.div("mx-1 h-4 w-px shrink-0 bg-border");
  Node* title = ui.div(
      "flex h-7 min-w-0 items-center gap-2", ui.c(PathBar),
      ui.el(Tag::Button,
            "inline-flex h-7 shrink-0 items-center justify-center gap-1.5 rounded-none bg-primary px-2.5 text-xs font-semibold "
            "text-primary-foreground outline-none transition-colors "
            "hover:bg-[color-mix(in_srgb,var(--primary),black_10%)] active:bg-[color-mix(in_srgb,var(--primary),black_20%)] "
            "focus-visible:ring-1 focus-visible:ring-ring [&_svg]:size-3.5",
            ui.icon("", icons::FolderPlus), "New folder")
          ->attr("title", "New folder (Ctrl+Shift+N)")
          ->tab_index(-1)
          ->on_click([m] { new_folder(m); }));
  Node* navigation =
      ui.div("flex h-7 min-w-0 flex-1 basis-52 items-center gap-0.5", button(icons::ArrowLeft, "Back", back, [m] { go_back(m); }),
             button(icons::ArrowRight, "Forward", fwd, [m] { go_forward(m); }),
             button(icons::ArrowUp, "Up", up, [m] { go_up(m); }), divider, ui.c(FilterBox));
  Node* actions =
      ui.div("ml-auto flex h-7 shrink-0 items-center gap-0.5",
             toggle(icons::Clock, "Newest first", newest, [m] {
               auto sort = active_sort(m);
               bool on = sort.by == fs::SortBy::Modified && sort.descending;
               set_sort(m, on ? fs::SortBy::Name : fs::SortBy::Modified, !on);
             })->attr("title", "Newest first"),
             ui.c(SortButton), ui.div("mx-1 h-4 w-px shrink-0 bg-border"),
             ui.div(kToolbarToggleGroup,
                    toggle(icons::LayoutGrid, "Grid view", grid, [m] { set_view_mode(m, ViewMode::Grid); }),
                    toggle(icons::List, "List view", !grid, [m] { set_view_mode(m, ViewMode::List); }))
                 ->role("group")
                 ->aria("label", "View"),
             ui.div("w-1 shrink-0"),
             ui.div(kToolbarToggleGroup,
                    toggle(icons::PanelRight, "Preview pane", preview, [m] { set_preview(m, !m->settings.preview); })),
             button(icons::RefreshCw, "Refresh", v != nullptr, [m] { refresh(m); }));
  Node* tools = ui.div("flex min-w-0 flex-wrap items-center gap-1", navigation, actions)->role("toolbar");
  return ui.el(Tag::Header, "flex shrink-0 flex-col gap-1.5 border-b px-3 pt-2.5 pb-2 lg:px-5", title, tools);
}


// ---------------------------------------------------------------------------------------------
// Operations in flight (copy, move, delete...) with their progress, and the ones that failed.

inline Node* OpsPanel(Ui& ui) {
  Model* m = use_model(ui, ChangedOps);
  if (!m->ops.len) return nullptr;
  Node** items = ui.alloc<Node*>(m->ops.len);
  for (u32 i = 0; i < m->ops.len; i++) {
    OpRecord* r = m->ops[i];
    u32 id = r->id;
    bool known_total = !r->scanning && (r->bytes_total || r->items_total);
    f64 frac = r->bytes_total ? (f64)r->bytes_done / (f64)r->bytes_total
               : r->items_total ? (f64)r->items_done / (f64)r->items_total
                                : 0.0;
    frac = clamp(frac, 0.0, 1.0);
    ArenaScope scope(scratch());
    Str detail;
    if (r->done) {
      Str why = fs::error_text(r->error);
      detail = r->error_path.len()
                   ? ui.fmt("Failed: %.*s (%.*s)", (int)fs::path_name(r->error_path.str()).len(),
                            fs::path_name(r->error_path.str()).ptr, (int)why.len(), why.ptr)
                   : ui.fmt("Failed: %.*s", (int)why.len(), why.ptr);
    } else if (r->waiting_for) {
      detail = r->current.str();
    } else if (r->scanning) {
      detail = ui.fmt("Counting... %u items", r->items_total);
    } else if (!known_total) {
      detail = "Starting...";
    } else {
      Str done = format_size(scratch(), r->bytes_done), total = format_size(scratch(), r->bytes_total);
      detail = ui.fmt("%u of %u items, %.*s of %.*s", r->items_done, r->items_total, (int)done.len(), done.ptr, (int)total.len(),
                      total.ptr);
    }
    Node* progress = nullptr;
    if (!r->done) {
      progress = ui.div("relative h-1.5 w-full overflow-hidden bg-primary/15",
                        ui.div("h-full w-(--progress) bg-primary transition-[width]")
                            ->var("--progress", ui.fmt("%.1f%%", frac * 100.0)))
                     ->role("progressbar");
      if (known_total) progress->aria("valuenow", ui.fmt("%d", (int)(frac * 100.0)));
    }
    items[i] =
        ui.div("flex items-center gap-3",
               ui.div("flex min-w-0 flex-1 flex-col gap-1",
                      ui.div("flex items-baseline gap-2", ui.text("truncate text-xs font-medium", r->title.str()),
                             ui.text("ml-auto shrink-0 text-xs text-muted-foreground tabular-nums", detail)),
                      progress),
               ui.el(Tag::Button, kIconButton, ui.icon("", icons::X))
                   ->aria("label", r->done ? Str("Dismiss") : Str("Cancel"))
                   ->on_click([m, id] {
                     OpRecord* rec = find_op(m, id);
                     if (rec && rec->done) dismiss_op(m, id);
                     else cancel_op(m, id);
                   }))
            ->key((u64)id)
            ->test_id("op");
  }
  return ui.div("flex max-h-48 shrink-0 flex-col gap-1.5 overflow-y-auto border-t bg-card px-4 py-1.5", Slice<Node*>(items, m->ops.len))
      ->role("region")
      ->aria("label", "Operations");
}

// ---------------------------------------------------------------------------------------------
// Status bar: items, the selection and its size, free space, the last message.

constexpr f64 kNoticeDismissMs = 4000.0;

inline Node* StatusBar(Ui& ui) {
  Model* m = use_model(ui, ChangedRows | ChangedSelection | ChangedStatus | ChangedVolumes | ChangedTabs | ChangedNav);
  u64 seq = m->status_seq;
  bool notice = m->status.len() > 0 && !m->status_error;
  Ui* u = &ui;
  ui.use_effect(
      [m, u, seq, notice]() -> Fn<void()> {
        if (!notice) return nullptr;
        TimerId tid = u->set_timeout(
            [m, seq] {
              if (m->status_seq == seq && !m->status_error) clear_status(m);
            },
            kNoticeDismissMs);
        return [u, tid] { u->clear_timer(tid); };
      },
      seq, notice);
  FolderView* v = active_view(m);
  ArenaScope scope(scratch());
  Str items, selection, space, timing;
  if (v) {
    u32 n = v->count();
    if (m->filter.len() && v->unfiltered != n)
      items = ui.fmt("%.*s of %.*s items", (int)format_count(scratch(), n).len(), format_count(scratch(), n).ptr,
                     (int)format_count(scratch(), v->unfiltered).len(), format_count(scratch(), v->unfiltered).ptr);
    else
      items = ui.fmt("%.*s item%s", (int)format_count(scratch(), n).len(), format_count(scratch(), n).ptr, n == 1 ? "" : "s");
    if (v->selection.count) {
      Str size = format_size(scratch(), v->selection.bytes);
      selection = v->selection.count == v->selection.folders
                      ? ui.fmt("%u selected", v->selection.count)
                      : ui.fmt("%u selected, %.*s", v->selection.count, (int)size.len(), size.ptr);
    }
    // The volume holding the folder: the longest root that starts its path.
    const VolumeInfo* best = nullptr;
    for (const VolumeInfo& vol : m->volumes) {
      Str root = vol.path.str();
      bool match = root.len() <= v->path.len();
#if IW_OS_WINDOWS
      for (usize i = 0; match && i < root.len(); i++) {
        char a = root[i], b = v->path.str()[i];
        match = (a | 0x20) == (b | 0x20) || (a == '\\' && b == '/') || (a == '/' && b == '\\');
      }
#else
      match = match && starts_with(v->path.str(), root);
#endif
      if (match && (!best || root.len() > best->path.len())) best = &vol;
    }
    if (best && best->total) {
      Str f = format_size(scratch(), best->free);
      space = ui.fmt("%.*s free", (int)f.len(), f.ptr);
    }
    if (v->t_done) timing = ui.fmt("listed in %.0f ms", (f64)(v->t_done - v->t_start) * 1e-6);
  }
  Node* status_node = nullptr;
  if (m->status.len()) {
    if (m->status_error) {
      status_node = ui.div(
          "flex min-w-0 items-center gap-1",
          ui.text("truncate text-destructive", m->status.str())->test_id("status-text"),
          ui.el(Tag::Button,
                "inline-flex size-4 shrink-0 items-center justify-center rounded-none text-destructive/75 "
                "outline-none transition-colors hover:bg-destructive/15 hover:text-destructive "
                "focus-visible:ring-1 focus-visible:ring-ring [&_svg]:size-3",
                ui.icon("", icons::X))
              ->aria("label", "Dismiss error")
              ->tab_index(-1)
              ->test_id("status-dismiss")
              ->on_click([m] { clear_status(m); }));
    } else {
      status_node = ui.text("truncate text-foreground", m->status.str())->test_id("status-text");
    }
  }
  return ui.div("flex h-6 shrink-0 items-center gap-3 border-t bg-background px-4 text-xs text-muted-foreground",
                ui.text("tabular-nums", items), selection.len() ? ui.text("tabular-nums", selection) : nullptr, status_node,
                ui.div("flex-1"), timing.len() ? ui.text("tabular-nums", timing) : nullptr,
                space.len() ? ui.text("tabular-nums", space) : nullptr)
      ->role("status")
      ->test_id("status-bar");
}

}  // namespace files
