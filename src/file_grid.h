#pragma once
// The grid view and the preview pane.
//
// The grid: the active tab's folder as cards in groups (folders, then the files; sorted by date,
// the files by recency: today, this week, earlier), each group under a sticky header. A
// VirtualList of lines (a group's header, or a line of up to `cols` cards), so a 100k-entry folder
// renders the lines near the viewport only. The groups are ranges of the sorted rows, found by
// binary search (O(log n) per render, nothing stored per row); cols follows the width.
//
// The model owns the selection, the cursor and the scroll requests as for the list (file_list.h):
// presses, keys and typing are handled on the grid's parent, a card mapped to its row by its
// data-row. The arrows move in two dimensions (Up and Down to the same column of the next line,
// across groups), Home and End to the ends; the other keys are the list's (list_key). The grid
// keeps the cursor in view itself (every navigation key reveals it, moved or not): the model's
// scroll offsets are the list's rows. The grid's VirtualList takes no keys (keyboard = false): they
// reach grid_key instead of scrolling the lines.
//
// The preview pane: the selected item (its kind, name, a property grid, the dates), a summary of a
// multiple selection, or the folder's.
#include "chrome.h"
#include "ui/images.h"

namespace files {

enum class GridGroupKind : u8 { Folders, Today, Week, Earlier, Files, Matches, Documents, Images, Archives, Other };

struct GridGroup {
  u32 start = 0, count = 0;
  GridGroupKind kind = GridGroupKind::Files;
};

// The lines of the grid: each group's header, then its cards `cols` to a line.
struct GridLayout {
  Model* m = nullptr;
  u32 cols = 1, groups = 0, lines = 0;
  GridGroup g[5];
  u32 first[5] = {};  // each group's header line
  Recency rc;
};

constexpr f32 kTileGap = 8, kTileMin = 196, kGridPadX = 16;

inline u32 grid_tile_lines(const GridLayout& l, u32 i) { return (l.g[i].count + l.cols - 1) / l.cols; }

inline u32 grid_group_of_row(const GridLayout& l, u32 r) {
  for (u32 i = 0; i < l.groups; i++)
    if (r < l.g[i].start + l.g[i].count) return i;
  return l.groups ? l.groups - 1 : 0;
}

inline u32 grid_group_of_line(const GridLayout& l, u32 line) {
  for (u32 i = l.groups; i-- > 0;)
    if (line >= l.first[i]) return i;
  return 0;
}

inline u32 grid_line_of_row(const GridLayout& l, u32 r) {
  u32 i = grid_group_of_row(l, r);
  return l.first[i] + 1 + (r - l.g[i].start) / l.cols;
}

// The first index in [lo, hi) where pred turns false (pred: true, then false).
template<typename P> u32 grid_partition(u32 lo, u32 hi, P pred) {
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (pred(mid)) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

inline u8 grid_recency(const fs::Entry* e, const Recency& rc) {
  return e->modified >= rc.today ? 0 : e->modified >= rc.week ? 1 : 2;
}

inline void grid_build(GridLayout& l, const FolderView* v, u32 cols, const Recency& rc) {
  l.cols = max(cols, 1u);
  l.groups = 0;
  l.lines = 0;
  l.rc = rc;
  u32 n = v ? v->count() : 0;
  if (!n) return;
  const fs::SortOptions& sort = v->sort;
  auto add = [&](u32 start, u32 end, GridGroupKind kind) {
    if (end <= start) return;
    l.g[l.groups++] = {start, end - start, kind};
  };
  if (v->filter_applied.len()) {
    add(0, n, GridGroupKind::Matches);
  } else {
    u32 files = sort.folders_first || sort.by == fs::SortBy::Type ? grid_partition(0, n, [v](u32 r) { return v->row(r)->is_dir(); }) : 0;
    add(0, files, GridGroupKind::Folders);
    if (sort.by == fs::SortBy::Modified) {
      if (sort.descending) {
        u32 a = grid_partition(files, n, [v, &rc](u32 r) { return grid_recency(v->row(r), rc) < 1; });
        u32 b = grid_partition(a, n, [v, &rc](u32 r) { return grid_recency(v->row(r), rc) < 2; });
        add(files, a, GridGroupKind::Today);
        add(a, b, GridGroupKind::Week);
        add(b, n, GridGroupKind::Earlier);
      } else {
        u32 a = grid_partition(files, n, [v, &rc](u32 r) { return grid_recency(v->row(r), rc) > 1; });
        u32 b = grid_partition(a, n, [v, &rc](u32 r) { return grid_recency(v->row(r), rc) > 0; });
        add(files, a, GridGroupKind::Earlier);
        add(a, b, GridGroupKind::Week);
        add(b, n, GridGroupKind::Today);
      }
    } else if (sort.by == fs::SortBy::Type) {  // the model grouped the rows by kind (group_by_kind)
      const GridGroupKind kinds[] = {GridGroupKind::Documents, GridGroupKind::Images, GridGroupKind::Archives};
      u32 at = files;
      for (u32 k = 0; k < IW_COUNT(kinds); k++) {
        KindGroup up_to = (KindGroup)((u32)KindGroup::Documents + k);
        u32 end = grid_partition(at, n, [v, up_to](u32 r) { return kind_group(v->row(r)) <= up_to; });
        add(at, end, kinds[k]);
        at = end;
      }
      add(at, n, GridGroupKind::Other);
    } else {
      add(files, n, GridGroupKind::Files);
    }
  }
  for (u32 i = 0; i < l.groups; i++) {
    l.first[i] = l.lines;
    l.lines += 1 + grid_tile_lines(l, i);
  }
}

// The row `lines` lines up (dir < 0) or down from r, across groups, in r's column (the last card of
// a shorter destination line; shorter lines on the way do not change the column). The move stops at
// the first or the last line.
inline u32 grid_step(const GridLayout& l, u32 r, i32 dir, u32 lines = 1) {
  u32 i = grid_group_of_row(l, r);
  u32 at = r - l.g[i].start, line = at / l.cols, col = at % l.cols;
  for (; lines; lines--) {
    if (dir > 0) {
      if (line + 1 < grid_tile_lines(l, i)) line++;
      else if (i + 1 < l.groups) i++, line = 0;
      else break;
    } else {
      if (line) line--;
      else if (i) i--, line = grid_tile_lines(l, i) - 1;
      else break;
    }
  }
  const GridGroup& g = l.g[i];
  return g.start + min(line * l.cols + col, g.count - 1);
}

inline Str grid_group_label(GridGroupKind k) {
  switch (k) {
    case GridGroupKind::Folders: return "Folders";
    case GridGroupKind::Today: return "Today";
    case GridGroupKind::Week: return "Earlier this week";
    case GridGroupKind::Earlier: return "Earlier";
    case GridGroupKind::Files: return "Files";
    case GridGroupKind::Matches: return "Matches";
    case GridGroupKind::Documents: return "Documents";
    case GridGroupKind::Images: return "Images";
    case GridGroupKind::Archives: return "Archives";
    case GridGroupKind::Other: return "Other";
  }
  return "Files";
}

inline Str grid_group_dot(GridGroupKind k) {
  switch (k) {
    case GridGroupKind::Folders: return "size-2 shrink-0 rounded-full bg-primary";
    case GridGroupKind::Today: return "size-2 shrink-0 rounded-full bg-emerald-500";
    case GridGroupKind::Week: return "size-2 shrink-0 rounded-full bg-amber-500";
    case GridGroupKind::Earlier: return "size-2 shrink-0 rounded-full bg-zinc-400";
    case GridGroupKind::Files: return "size-2 shrink-0 rounded-full bg-zinc-400";
    case GridGroupKind::Matches: return "size-2 shrink-0 rounded-full bg-primary";
    case GridGroupKind::Documents: return "size-2 shrink-0 rounded-full bg-sky-500";
    case GridGroupKind::Images: return "size-2 shrink-0 rounded-full bg-emerald-500";
    case GridGroupKind::Archives: return "size-2 shrink-0 rounded-full bg-amber-500";
    case GridGroupKind::Other: return "size-2 shrink-0 rounded-full bg-zinc-400";
  }
  return "size-2 shrink-0 rounded-full bg-zinc-400";
}

// The row of the card an element is in, kNoRow when it is in none (a header, the space between).
inline u32 grid_row_of(const Element* el, const Element* stop) {
  for (; el && el != stop; el = el->parent)
    if (const Attr* a = find_attr(el, "data-row")) {
      u32 r = 0;
      for (char c : a->value) r = r * 10 + (u32)(c - '0');
      return r;
    }
  return kNoRow;
}

inline u32 grid_pointer_row(VirtualListHandle list, const Event& e) {
  Element* sc = list.scroller();
  if (!sc || is_text_control(e.target) || !inside(e.target, sc)) return kOutside;
  return grid_row_of(e.target, sc);
}

// ---------------------------------------------------------------------------------------------
// Cards

constexpr Str kTile =
    "relative flex h-[78px] min-w-0 flex-1 basis-0 cursor-default flex-col justify-between rounded-none border border-border "
    "bg-card p-2.5 text-card-foreground select-none transition-colors hover:border-primary-text/50 data-[tagged]:py-1.5 "
    "data-[state=selected]:border-primary-text data-[state=selected]:bg-primary-text/10 data-[cursor]:ring-1 "
    "data-[cursor]:ring-ring data-[drop]:border-primary-text data-[drop]:ring-1 data-[drop]:ring-primary-text";
constexpr Str kTileIcon = "flex size-7 shrink-0 items-center justify-center rounded-none [&_svg]:size-3.5";
constexpr Str kPill =
    "inline-flex h-4 shrink-0 items-center rounded-none border border-border px-1 text-[10px] leading-none font-medium";
constexpr Str kPillMuted = "text-muted-foreground";

// "PDF" for "report.pdf": the extension upper-cased, for a pill.
inline Str ext_label(Ui& ui, Str ext) {
  usize n = min<usize>(ext.len(), 12);
  char* s = ui.alloc<char>(n ? n : 1);
  for (usize i = 0; i < n; i++) s[i] = (ext[i] >= 'a' && ext[i] <= 'z') ? (char)(ext[i] - 32) : ext[i];
  return Str(s, n);
}

constexpr Str kTagBadge =
    "min-w-0 truncate rounded-none border border-border px-1 text-[11px] leading-4 font-medium focus-visible:ring-1 focus-visible:ring-ring";
constexpr Str kTagTints[] = {"bg-red-500/10 text-red-700 dark:text-red-300", "bg-sky-500/10 text-sky-700 dark:text-sky-300",
                             "bg-teal-500/10 text-teal-700 dark:text-teal-300"};
constexpr auto kTagBadges = class_literals::variants<kTagBadge, kTagTints>();

inline Node* tag_pills(Ui& ui, Model* m, u8 mask, Node* extension, bool edit) {
  Node** kids = ui.alloc<Node*>(IW_COUNT(kTagNames) + 1);
  u32 n = 0;
  if (extension) kids[n++] = extension;
  for (u32 t = 0; t < IW_COUNT(kTagNames); t++) {
    bool on = (mask & (1u << t)) != 0;
    if (!edit && !on) continue;
    Str cls = on ? kTagBadges[t] : class_literals::joined<kTagBadge, kPillMuted>;
    Node* pill = ui.el(edit ? Tag::Button : Tag::Span, cls, kTagNames[t])->attr("title", kTagNames[t]);
    if (edit)
      pill->aria("pressed", on ? Str("true") : Str("false"))
          ->aria("label", ui.fmt("Toggle %.*s tag", (int)kTagNames[t].len(), kTagNames[t].ptr))
          ->on_click([m, tag = t] {
            FolderView* v = active_view(m);
            if (!v || v->selection.count != 1 || v->cursor >= v->count() || !v->selected(v->cursor)) return;
            ArenaScope scope(scratch());
            toggle_tag(m, fs::path_join(scratch(), v->path.str(), v->row(v->cursor)->name()), tag);
          });
    kids[n++] = pill;
  }
  return ui.div(edit ? Str("flex min-w-0 flex-1 flex-wrap items-center gap-1") : Str("flex min-w-0 items-center gap-1"),
                Slice<Node*>(kids, n));
}

inline Node* file_art(Ui& ui, const FolderView* v, const fs::Entry* e, const KindTint& tint, bool preview, bool cut = false) {
  if (e && !(e->flags & (fs::EntryDir | fs::EntrySpecial | fs::EntryLink | fs::EntryJunction | fs::EntryOffline)) &&
      (!(e->flags & fs::EntryReparse) || (e->flags & fs::EntryLocalReparse))) {
    Str ext = fs::extension(e->name());
    Str label = ext.len() == 3 || ext.len() == 4 ? ext_label(ui, ext) : Str();
    if (label == "PNG" || label == "JPG" || label == "JPEG") {
      Str path = ui.str(fs::path_join(scratch(), v->path.str(), e->name()));
      return img(ui, preview ? Str("size-full object-contain") : cut ? Str("size-7 rounded-none object-cover opacity-50") : Str("size-7 rounded-none object-cover"), path)
          ->data("src-version", ui.fmt("%llu:%lld", (unsigned long long)e->size, (long long)e->modified));
    }
  }
  return ui.icon(preview ? Str("stroke-[1.5]") : cut ? kCutIcon : Str(), tint.icon);
}

inline Node* grid_tile(Ui& ui, const GridLayout& l, const FolderView* v, u32 r) {
  Model* m = l.m;
  const fs::Entry* e = v->row(r);
  bool dir = e->is_dir();
  u8 marks = v->row_marks(r);
  bool drop = dir && m->drop_row == r && m->drop_view == v->id;
  bool renaming = m->rename.active && m->rename.view_id == v->id && r == v->cursor;
  ArenaScope scope(scratch());
  fs::FileType type = fs::file_type(scratch(), e->name(), dir);
  KindTint tint = kind_tint(dir ? fs::FileKind::Folder : type.kind);
  if (drop) tint.icon = icons::FolderOpen;
  Str ext = dir ? Str() : fs::extension(e->name());
  Str when = short_time(ui, e->modified, l.rc);
  Str size = dir ? Str() : format_size(scratch(), e->size);
  Str pill_classes = ui.fmt("%.*s %.*s", (int)kPill.len(), kPill.ptr, (int)tint.text.len(), tint.text.ptr);
  Node* extension = ext.len() ? ui.el(Tag::Span, pill_classes, ext_label(ui, ext)) : nullptr;
  u8 tags = m->tags.count() ? m->tags.get(fs::path_join(scratch(), v->path.str(), e->name())) : 0;
  Node* tile = ui.div(
      kTile,
      ui.div("flex min-w-0 items-center gap-2", ui.div(ui.fmt("%.*s %.*s", (int)kTileIcon.len(), kTileIcon.ptr,
                                                              (int)tint.tile.len(), tint.tile.ptr),
                                                      file_art(ui, v, e, tint, false, (marks & MarkCut) != 0)),
             ui.div("flex min-w-0 flex-1 flex-col",
                    renaming ? ui.c(RenameField, RenameProps{m})->key(1)
                             : ui.text("truncate text-xs leading-4 font-medium", e->name()),
                    ui.text("truncate text-[11px] leading-3.5 text-muted-foreground", ui.str(type.name)))),
      tags ? tag_pills(ui, m, tags, extension, false) : nullptr,
      ui.div("flex min-w-0 items-center gap-1.5 text-[11px] text-muted-foreground", tags ? nullptr : extension,
             ui.text("min-w-0 truncate tabular-nums", ui.str(when)), ui.div("flex-1"),
             size.len() ? ui.text("shrink-0 tabular-nums", ui.str(size)) : nullptr));
  tile->data("row", ui.fmt("%u", r))
      ->role("option")
      ->aria("selected", (marks & MarkSelected) ? Str("true") : Str("false"))
      ->aria("label", ui.str(e->name()));
  if (marks & MarkSelected) tile->data("state", "selected");
  if (r == v->cursor) tile->data("cursor", Str());
  if (marks & MarkCut) tile->data("cut", Str());
  if (drop) tile->data("drop", Str());
  if (tags) tile->data("tagged", Str());
  return tile;
}

inline Node* grid_line(Ui& ui, const GridLayout& l, u32 line) {
  FolderView* v = active_view(l.m);
  if (!v || !l.groups) return ui.div("h-px");
  u32 i = grid_group_of_line(l, line);
  const GridGroup& g = l.g[i];
  if (line == l.first[i]) {
    ArenaScope scope(scratch());
    return ui.div("flex items-center gap-1.5 bg-background px-4 pt-3 pb-1.5", ui.div(grid_group_dot(g.kind)),
                  ui.text("text-xs leading-4 font-semibold", grid_group_label(g.kind)),
                  ui.text("text-[11px] text-muted-foreground tabular-nums", ui.str(format_count(scratch(), g.count))))
        ->role("heading");
  }
  u32 from = g.start + (line - l.first[i] - 1) * l.cols, to = min(from + l.cols, g.start + g.count);
  Node** kids = ui.alloc<Node*>(l.cols);
  u32 k = 0;
  for (u32 r = from; r < to; r++) kids[k++] = grid_tile(ui, l, v, r);
  while (k < l.cols) kids[k++] = ui.div("min-w-0 flex-1 basis-0");
  return ui.div("flex gap-2 px-4 pb-2", Slice<Node*>(kids, k))->role("presentation");
}

// The keys of the focused grid: the arrows, Page Up and Page Down in two dimensions, Home, End, the
// menu key; the rest as the list's. Every move brings the cursor's card into view, also when the
// cursor stays (Home on the first card after the wheel scrolled it away).
inline void grid_key(Model* m, VirtualListHandle list, const GridLayout& l, Event& e) {
  using platform::Key;
  if (is_text_control(e.target) || e.prevented) return;
  bool ctrl = cmd_down(e.mods), shift = e.mods & platform::ModShift, alt = e.mods & platform::ModAlt;
  FolderView* v = active_view(m);
  if (alt || !v || !v->count() || !l.groups) return list_key(m, list, e);
  u32 c = v->cursor, n = v->count(), to = 0;
  switch (e.key) {
    case Key::Left: to = c == kNoRow || !c ? 0 : c - 1; break;
    case Key::Right: to = c == kNoRow ? 0 : min(c + 1, n - 1); break;
    case Key::Up:
    case Key::Down: to = c == kNoRow ? 0 : grid_step(l, c, e.key == Key::Up ? -1 : 1); break;
    case Key::PageUp:
    case Key::PageDown: {
      if (ctrl && shift) return;  // the window's: moves the tab
      u32 lines = max(1u, (u32)(list.viewport_height() / (78 + kTileGap)));
      to = c == kNoRow ? 0 : grid_step(l, c, e.key == Key::PageUp ? -1 : 1, lines);
      break;
    }
    case Key::Home: to = 0; break;
    case Key::End: to = n - 1; break;
    case Key::Menu:
    case Key::F10: {
      if (e.key == Key::F10 && !shift) return;
      Element* scroller = list.scroller();
      if (!scroller) return;
      Rect box = element_box(scroller, nullptr).border;
      V2 at = {box.x0 + 48, box.y0 + 8};
      if (c != kNoRow) {
        u32 line = grid_line_of_row(l, c), col = (c - l.g[grid_group_of_row(l, c)].start) % l.cols;
        f32 w = (box.x1 - box.x0 - 2 * kGridPadX - kTileGap * (f32)(l.cols - 1)) / (f32)l.cols;
        at = {box.x0 + kGridPadX + (w + kTileGap) * (f32)col + 40,
              box.y0 + (f32)(list.row_offset(line) - list.scroll_offset()) + 39};
      }
      at.y = clamp(at.y, box.y0, box.y1);
      menu_open(m, at, c != kNoRow);
      e.prevent_default();
      return;
    }
    default: return list_key(m, list, e);
  }
  move_cursor(m, to, shift, ctrl);
  list.scroll_to_index(grid_line_of_row(l, to), ScrollAlign::Nearest);
  e.prevent_default();
}

// The empty grid: a folder with nothing in it, no matches, an error. FileGrid keeps it mounted,
// hidden while cards show or the folder is being listed.
inline Node* grid_empty(Ui& ui, Model* m, const FolderView* v) {
  Str title, line;
  IconId icon = icons::FolderOpen;
  bool create = false;
  if (v->phase == Phase::Failed) {
    title = ui.fmt("Cannot list this folder: %.*s", (int)fs::error_text(v->error).len(), fs::error_text(v->error).ptr);
    line = "Check that it still exists and that you can open it.";
    icon = icons::FolderClosed;
  } else if (m->filter.len()) {
    title = "No items match the filter";
    line = "Try fewer letters, or clear the search.";
    icon = icons::FolderSearch;
  } else {
    title = "This folder is empty";
    line = "Drop files here, paste with Ctrl+V, or start with a folder.";
    create = true;
  }
  return ui.div("pointer-events-none absolute inset-0 flex flex-col items-center justify-center gap-1.5 px-6 pb-16",
                ui.div("mb-3 flex size-14 items-center justify-center rounded-none border border-border bg-card text-primary-text "
                       "[&_svg]:size-6",
                       ui.icon("", icon)),
                ui.text("text-base font-semibold", title),
                ui.text("max-w-96 text-center text-sm text-muted-foreground", line),
                create ? ui.el(Tag::Button,
                               "pointer-events-auto mt-4 inline-flex h-8 items-center gap-2 rounded-none border border-input bg-background px-3 "
                               "text-sm font-semibold outline-none transition-colors hover:border-primary-text hover:bg-primary-text/10 "
                               "hover:text-primary-text active:bg-primary-text/15 focus-visible:ring-1 focus-visible:ring-ring [&_svg]:size-4",
                               ui.icon("", icons::FolderPlus), "New folder")
                             ->tab_index(-1)
                             ->on_click([m] { new_folder(m); })
                       : nullptr)
      ->test_id("empty-state");
}

// What the grid applied: the view and its scroll request, the cursor it last brought into view.
struct GridApplied {
  u32 view = 0, seq = 0, cursor = kNoRow, cols = 0;
};

inline Node* FileGrid(Ui& ui) {
  Model* m = use_model(ui, ChangedRows | ChangedSelection | ChangedScroll | ChangedSettings | ChangedEdit | ChangedTabs |
                               ChangedNav | ChangedFocus);
  FolderView* v = active_view(m);
  VirtualListHandle list = use_virtual_list(ui);
  StateHandle<u32> cols = ui.use_state(0u);
  Ref<GridLayout> layout = ui.use_ref(GridLayout{});
  Ref<GridApplied> applied = ui.use_ref(GridApplied{});
  Ref<RowPress> press = ui.use_ref(RowPress{});
  Ref<Element*> box = ui.use_ref<Element*>(nullptr);
  Document* doc = ui.document();
  ListLink* link = ui.use_context(kAppCtx).link;
  ui.use_layout_effect(
      [link, list] {
        if (link) {
          link->list = list;
          link->grid = true;
        }
      },
      (u64)(uintptr_t)link);
  // The columns that fit the width.
  ui.use_layout_effect([box, cols] {
    Element* el = box.get();
    if (!el) return;
    auto fit = [cols](Element* e) {
      f32 w = e->rect.w() - 2 * kGridPadX + kTileGap;
      u32 c = max(1u, (u32)(w / (kTileMin + kTileGap)));
      if (c != cols.get()) cols.set(c);
    };
    fit(el);
    layout_observe(el, fit);
  });
  GridLayout& l = layout.get();
  l.m = m;
  Recency rc = recency_now();
  grid_build(l, v, cols.get() ? cols.get() : 3, rc);
  u32 n = v ? v->count() : 0;

  // The cursor in view (the model's scroll requests are the list's): on a move, a view shown, a
  // width change; a request without a cursor (a filter, a folder opened) goes to the top.
  u32 view_id = v ? v->id : 0, seq = v ? v->scroll_seq : 0, cursor = v ? v->cursor : kNoRow;
  ui.use_layout_effect(
      [m, list, layout, applied] {
        FolderView* fv = active_view(m);
        if (!fv || !list.scroller()) return;
        const GridLayout& gl = layout.get();
        GridApplied a = applied.get();
        bool fresh = a.view != fv->id, request = fresh || a.seq != fv->scroll_seq;
        if (fv->cursor != kNoRow && fv->cursor < fv->count() && gl.groups) {
          // The card's line (the list keeps it clear of its group's pinned heading).
          if (fresh || fv->cursor != a.cursor || gl.cols != a.cols || request)
            list.scroll_to_index(grid_line_of_row(gl, fv->cursor), ScrollAlign::Nearest);
        } else if (request) {
          list.scroll_to_offset(0);
        }
        applied.set({fv->id, fv->scroll_seq, fv->cursor, gl.cols});
      },
      view_id, seq, cursor, l.cols);
  u32 focus_seq = m->focus_list_seq;
  ui.use_layout_effect(
      [list, focus_seq] {
        if (focus_seq) list.focus();
      },
      focus_seq);

  bool renaming = m->rename.active && v && m->rename.view_id == v->id;
  u64 version = hash_combine(hash_combine(m->rows_seq, view_id), m->marks_seq);
  version = hash_combine(version, ((u64)l.cols << 32) | (u64)cursor);
  version = hash_combine(version, renaming ? (u64)v->cursor + 1 : 0);
  version = hash_combine(version, ((u64)m->drop_view << 32) | (u64)m->drop_row);
  version = hash_combine(version, (u64)(rc.today / 1000000000ll));

  Node* grid = VirtualList(ui, {.count = l.lines,
                                .keyboard = false,
                                .row = [layout](Ui& ui, u32 i) { return grid_line(ui, layout.get(), i); },
                                .key =
                                    [layout](u32 i) -> u64 {
                                      const GridLayout& gl = layout.get();
                                      FolderView* fv = active_view(gl.m);
                                      if (!fv || !gl.groups) return i;
                                      u32 g = grid_group_of_line(gl, i);
                                      if (i == gl.first[g]) return 0x100 + (u64)gl.g[g].kind;
                                      u32 r = gl.g[g].start + (i - gl.first[g] - 1) * gl.cols;
                                      return r < fv->count() ? (u64)(uintptr_t)fv->row(r) : i;
                                    },
                                .estimate = 86,
                                .overscan = 0,
                                .padding_top = 4,
                                .padding_bottom = 16,
                                .version = version,
                                .classes = "min-h-0 flex-1 outline-none",
                                .handle = list,
                                .group_header =
                                    [layout](u32 i) -> u32 {
                                      const GridLayout& gl = layout.get();
                                      return gl.groups ? gl.first[grid_group_of_line(gl, i)] : kNoIndex;
                                    },
                                .role = "listbox",
                                .aria_label = "Files"});

  // The empty folder's message stays mounted, hidden while cards show: a filter that matches
  // nothing, then something again, mounts and unmounts nothing.
  Node* empty = v ? grid_empty(ui, m, v) : nullptr;
  if (v && (n || v->phase == Phase::Listing)) empty->attr("hidden", "");
  return ui.div("relative flex min-h-0 min-w-0 flex-1 flex-col", grid, empty)
      ->ref(box)
      ->test_id("file-grid")
      ->on_pointer_down([m, list, press](Event& e) {
        u32 r = grid_pointer_row(list, e);
        if (r == kOutside) return;
        bool left = e.button == platform::MouseButton::Left, right = e.button == platform::MouseButton::Right;
        press.set({});
        if (r == kNoRow) {
          if (left || right) click_empty(m);
        } else if (left) {
          u8 mods = (cmd_down(e.mods) ? ClickToggle : 0) | ((e.mods & platform::ModShift) ? ClickRange : 0);
          FolderView* fv = active_view(m);
          bool deferred = !mods && fv && r < fv->count() && fv->selected(r) && fv->selection.count > 1;
          if (!deferred) click_row(m, r, mods);
          fv = active_view(m);
          press.set({e.pos, r, fv && r < fv->count() && fv->selected(r), deferred});
        } else if (right) {
          FolderView* fv = active_view(m);
          if (fv && r < fv->count() && !fv->selected(r)) click_row(m, r, 0);
        }
      })
      ->on_double_click([m, list](Event& e) {
        u32 r = grid_pointer_row(list, e);
        if (e.button == platform::MouseButton::Left && r != kOutside && r != kNoRow) open_row(m, r);
      })
      ->on(EventType::PointerMove,
           [m, press, doc](Event& e) {
             RowPress p = press.get();
             V2 d = e.pos - p.pos;
             if (!p.armed || d.x * d.x + d.y * d.y <= kDragSlop * kDragSlop) return;
             press.set({});
             consume_press(doc);
             drag_out(m);
           })
      ->on(EventType::PointerCancel, [press](Event&) { press.set({}); })
      ->on_pointer_up([m, list, press](Event& e) {
        if (e.button == platform::MouseButton::Left) {
          RowPress p = press.get();
          press.set({});
          if (p.deferred) click_row(m, p.row, 0);
          return;
        }
        if (e.button != platform::MouseButton::Middle) return;
        u32 r = grid_pointer_row(list, e);
        FolderView* fv = active_view(m);
        if (fv && r != kOutside && r < fv->count() && fv->row(r)->is_dir()) open_row(m, r, true);
      })
      ->on(EventType::ContextMenu,
           [m, list](Event& e) {
             u32 r = grid_pointer_row(list, e);
             if (r == kOutside) return;
             e.stop_propagation();
             menu_open(m, e.pos, r != kNoRow);
           })
      ->on_key_down([m, list, layout](Event& e) {
        if (e.target == list.scroller()) grid_key(m, list, layout.get(), e);
      })
      ->on_text([m, list](Event& e) {
        if (e.target == list.scroller()) list_text(m, e);
      });
}

// ---------------------------------------------------------------------------------------------
// The preview pane

struct PropRow {
  Str label, value;
  Node* editor = nullptr;
};

inline Node* prop_grid(Ui& ui, Slice<const PropRow> rows) {
  Node** kids = ui.alloc<Node*>(rows.len);
  u32 k = 0;
  for (const PropRow& r : rows)
    if (r.value.len() || r.editor)
      kids[k++] = ui.div("flex min-w-0 items-baseline gap-2 text-xs leading-4",
                         ui.text("w-14 shrink-0 text-muted-foreground lg:w-20", r.label),
                         r.editor ? r.editor : ui.text("min-w-0 flex-1 truncate tabular-nums", r.value)->attr("title", r.value));
  return ui.div("flex flex-col gap-1.5", Slice<Node*>(kids, k));
}

// A section with a heading that folds it.
inline Node* pane_section(Ui& ui, Str title, bool open, Fn<void()> toggle, Node* body) {
  return ui.div("flex flex-col gap-2 border-t pt-3",
                ui.el(Tag::Button,
                      "flex w-full items-center gap-1.5 text-[11px] font-semibold tracking-wide text-muted-foreground "
                      "uppercase outline-none hover:text-foreground focus-visible:text-foreground [&_svg]:size-3.5",
                      ui.icon("", open ? icons::ChevronDown : icons::ChevronRight), title)
                    ->aria("expanded", open ? Str("true") : Str("false"))
                    ->tab_index(-1)
                    ->on_click(toggle),
                open ? body : nullptr)
      ->role("group")
      ->aria("label", title);
}

inline Node* PreviewPane(Ui& ui) {
  Model* m = use_model(ui, ChangedRows | ChangedSelection | ChangedTabs | ChangedNav | ChangedSettings | ChangedPlaces);
  StateHandle<u32> folded = ui.use_state(0u);  // bit 0: details, bit 1: activity
  if (!m->settings.preview) return nullptr;
  FolderView* v = active_view(m);
  Recency rc = recency_now();
  ArenaScope scope(scratch());
  u32 n = v ? v->count() : 0;
  const fs::Entry* e = nullptr;
  if (v && v->selection.count == 1 && v->cursor != kNoRow && v->cursor < n && v->selected(v->cursor)) e = v->row(v->cursor);

  Str kind_label, title, subtitle;
  KindTint tint;
  Node* pills = nullptr;
  PropRow details[6] = {}, activity[3] = {};
  if (e) {
    bool dir = e->is_dir();
    fs::FileType type = fs::file_type(scratch(), e->name(), dir);
    tint = kind_tint(dir ? fs::FileKind::Folder : type.kind);
    kind_label = dir ? Str("Folder") : ui.str(type.name);
    title = ui.str(e->name());
    Str ext = dir ? Str() : fs::extension(e->name());
    Str pill = ui.fmt("%.*s %.*s", (int)kPill.len(), kPill.ptr, (int)tint.text.len(), tint.text.ptr);
    pills = ui.div("flex flex-wrap items-center gap-1.5",
                   ext.len() ? ui.el(Tag::Span, pill, ext_label(ui, ext)) : nullptr,
                   (e->flags & fs::EntryHidden) ? ui.el(Tag::Span, class_literals::joined<kPill, kPillMuted>, "Hidden") : nullptr,
                   (e->flags & fs::EntryReadonly) ? ui.el(Tag::Span, class_literals::joined<kPill, kPillMuted>, "Read only")
                                                  : nullptr,
                   (v->row_marks(v->cursor) & MarkCut) ? ui.el(Tag::Span, class_literals::joined<kPill, kPillMuted>, "Cut")
                                                       : nullptr);
    Str size = dir ? Str() : format_size(scratch(), e->size);
    Str bytes = dir || e->size < 1024 ? Str() : format_count(scratch(), e->size);
    details[0] = {"Kind", kind_label};
    details[1] = {"Size", dir ? Str() : bytes.len() ? ui.fmt("%.*s (%.*s bytes)", (int)size.len(), size.ptr, (int)bytes.len(), bytes.ptr)
                                                  : ui.str(size)};
    details[2] = {"Location", place_relative(ui, m->places, v->path.str())};
    u8 tags = m->tags.get(fs::path_join(scratch(), v->path.str(), e->name()));
    details[3] = {"Tags", {}, tag_pills(ui, m, tags, nullptr, true)};
    activity[0] = {"Modified", e->modified ? ui.str(format_time(scratch(), e->modified)) : Str()};
    activity[1] = {"Created", e->created ? ui.str(format_time(scratch(), e->created)) : Str()};
    activity[2] = {"Opened", e->accessed ? ui.str(format_time(scratch(), e->accessed)) : Str()};
    subtitle = short_time(ui, e->modified, rc);
  } else if (v && v->selection.count > 1) {
    tint = kind_tint(fs::FileKind::Folder);
    tint.icon = icons::Files;
    kind_label = "Selection";
    title = ui.fmt("%u items", v->selection.count);
    u32 files = v->selection.count - v->selection.folders;
    details[0] = {"Folders", v->selection.folders ? ui.str(format_count(scratch(), v->selection.folders)) : Str("None")};
    details[1] = {"Files", files ? ui.str(format_count(scratch(), files)) : Str("None")};
    details[2] = {"Size", files ? ui.str(format_size(scratch(), v->selection.bytes)) : Str()};
    details[3] = {"Location", place_relative(ui, m->places, v->path.str())};
    subtitle = "Selected together";
  } else if (v) {
    tint = kind_tint(fs::FileKind::Folder);
    kind_label = "This folder";
    Str name = fs::path_name(v->path.str());
    for (const Place& p : m->places)
      if (same_path(p.path.str(), v->path.str())) name = p.name.str();
    title = name.len() ? ui.str(name) : ui.str(v->path.str());
    details[0] = {"Items", v->phase == Phase::Listing ? Str("Counting...") : ui.str(format_count(scratch(), n))};
    details[1] = {"Location", place_relative(ui, m->places, v->path.str())};
    subtitle = "Select an item to see its details";
  }
  u32 f = folded.get();
  Node* head = ui.div(
      "flex items-center gap-2",
      ui.div("flex min-w-0 flex-1 items-center gap-1.5 text-xs font-medium text-primary-text [&_svg]:size-3.5",
             ui.icon("", tint.icon), ui.text("truncate", kind_label)),
      ui.el(Tag::Button, kIconButton, ui.icon("", icons::X))
          ->aria("label", "Hide preview")
          ->tab_index(-1)
          ->on_click([m] { set_preview(m, false); }));
  Node* hero = ui.div(ui.fmt("flex h-28 shrink-0 items-center justify-center rounded-none border border-border %.*s [&_svg]:size-10",
                             (int)tint.tile.len(), tint.tile.ptr),
                      file_art(ui, v, e, tint, true));
  Node* name = ui.div("flex flex-col gap-1", ui.text("text-base leading-5 font-semibold break-words", title),
                      subtitle.len() ? ui.text("text-xs text-muted-foreground", subtitle) : nullptr, pills);
  bool has_activity = activity[0].value.len() || activity[1].value.len() || activity[2].value.len();
  return ui.el(Tag::Aside, "flex w-40 shrink-0 flex-col gap-3 overflow-y-auto border-l bg-background px-3 py-3 "
                           "sm:w-44 lg:w-72 lg:px-4",
               head, hero, name,
               pane_section(ui, "Details", !(f & 1), [folded] { folded.set(folded.get() ^ 1u); },
                            prop_grid(ui, Slice<const PropRow>(details, IW_COUNT(details)))),
               has_activity ? pane_section(ui, "Activity", !(f & 2), [folded] { folded.set(folded.get() ^ 2u); },
                                           prop_grid(ui, Slice<const PropRow>(activity, IW_COUNT(activity))))
                            : nullptr)
      ->role("complementary")
      ->aria("label", "Preview")
      ->test_id("preview-pane");
}

// The folder's items: the grid or the list (Settings::view).
inline Node* FolderBody(Ui& ui) {
  Model* m = use_model(ui, ChangedSettings);
  return m->settings.view == ViewMode::Grid ? ui.c(FileGrid)->key(2) : ui.c(FileList)->key(1);
}

}  // namespace files
