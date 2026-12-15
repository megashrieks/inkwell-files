#pragma once
// The details view: the active tab's folder in a VirtualTable (ui/virtual_list.h) of sortable
// columns (icon and name, date modified, type, size). Only the rows near the viewport exist, so a
// 100k-entry folder renders about as many rows as a 30-entry one; rows are memoized and render again
// when the model's rows change (rows_seq) or when their own marks do (row_state over marks_seq).
//
// The model owns the selection, the cursor and the scroll position: the table draws the marks
// (row_state) and the input is handled here, on the table's parent (presses, keys, typing), with
// the target mapped to its row by VirtualListHandle::index_of. The name column fills the width the
// others leave; dragging a column's right edge resizes it (Settings::widths).
//
// Drag and drop: a press on a row that moves past kDragSlop drags the selection out of the window
// (drag_out; a press on a row of a multiple selection selects it alone only on release, so the
// whole selection can be dragged). Drops reach the window, not the tree: files.cpp hands them to
// drop_event, which finds the row under the pointer through the list's handle (ListLink).
#include "ui/virtual_list.h"
#include "ui_common.h"

namespace files {

// Merged into the table component's row, cell and header classes.
constexpr Str kRowClasses =
    "rounded-none border-0 text-xs transition-none cursor-default select-none hover:bg-accent/50 "
    "data-[state=selected]:bg-primary-text/10 data-[state=selected]:hover:bg-primary-text/15 "
    "data-[cursor]:ring-1 data-[cursor]:ring-inset "
    "data-[cursor]:ring-ring";
constexpr Str kHeadClasses = "h-7 text-xs font-semibold text-muted-foreground hover:text-foreground";
constexpr Str kNameCell = "flex items-center gap-1.5 py-0 text-xs";
constexpr Str kInfoCell = "flex items-center py-0 text-xs text-muted-foreground tabular-nums";
constexpr Str kSizeCell = "flex items-center justify-end py-0 text-xs text-muted-foreground tabular-nums";
// Cell texts clip across only and are trimmed to their capitals, so the cells' items-center centers
// the capitals in the row, not the line box.
constexpr Str kCellText = "min-w-0 overflow-x-clip text-ellipsis whitespace-nowrap text-box-trim-both text-box-edge-cap";
constexpr Str kCutIcon = "opacity-50";
// A folder a drag hovers: the highlight spans the capitals and 5 px above and below.
constexpr Str kDropText =
    "min-w-0 overflow-x-clip text-ellipsis whitespace-nowrap text-box-trim-both text-box-edge-cap py-[5px] rounded-none "
    "bg-primary-text/15 ring-1 ring-primary-text/60";
constexpr u32 kRowStateCut = kRowStateApp, kRowStateDrop = kRowStateApp << 1;
constexpr f32 kDragSlop = 4;  // px a press moves before it drags

inline bool cmd_down(u8 mods) {
#if IW_OS_MACOS
  return mods & platform::ModSuper;
#else
  return mods & platform::ModCtrl;
#endif
}

// ---------------------------------------------------------------------------------------------
// Inline rename (F2): an input in place of the name, the name without its extension selected.

struct RenameProps {
  Model* m = nullptr;
  bool operator==(const RenameProps&) const = default;
};

inline Node* RenameField(Ui& ui, const RenameProps& p) {
  Model* m = use_model(ui, ChangedEdit);
  Runtime* rt = ui.use_context(kAppCtx).rt;
  Ref<Element*> input = ui.use_ref<Element*>(nullptr);
  Document* doc = ui.document();
  ui.use_layout_effect([input, rt, doc, m] {
    Element* el = input.get();
    if (!el) return;
    focus(doc, el, true);
    Str name = m->rename.original.str();
    usize stem = name.len();
    if (isize dot = name.len() ? (isize)name.len() - 1 : -1; dot > 0) {
      while (dot > 0 && name[(usize)dot] != '.') dot--;
      if (dot > 0) stem = (usize)dot;
    }
    if (rt) text_field_select(&rt->text_input, el, 0, (u32)stem);
  });
  (void)p;
  // cursor-text: the row or tile around it has cursor-default, which an input inherits.
  return ui.el(Tag::Input,
               "h-[20px] w-full min-w-0 cursor-text rounded-none border border-ring bg-background px-1 text-xs outline-none "
               "selection:bg-primary selection:text-primary-foreground")
      ->attr("type", "text")
      ->aria("label", "New name")
      ->value(m->rename.text.str())
      ->ref(input)
      ->test_id("rename-input")
      ->on_input([m](Event& e) { rename_set_text(m, e.text); })
      ->on_key_down([m](Event& e) {
        if (e.key == platform::Key::Enter) {
          e.prevent_default();
          rename_commit(m);
        } else if (e.key == platform::Key::Escape) {
          e.prevent_default();
          rename_cancel(m);
        }
      })
      ->on_blur([m] { rename_commit(m); });
}

// ---------------------------------------------------------------------------------------------
// The list

// The keys of the focused list (arrows, Enter, Backspace, F2, Delete, clipboard, select all).
inline void list_key(Model* m, VirtualListHandle list, Event& e) {
  using platform::Key;
  if (is_text_control(e.target) || e.prevented) return;
  bool ctrl = cmd_down(e.mods), shift = e.mods & platform::ModShift, alt = e.mods & platform::ModAlt;
  // Alt combinations are the window's (Alt+Left, Alt+Up), but Alt+Enter (properties).
  if (alt && e.key != Key::Enter && e.key != Key::KpEnter) return;
  // Ctrl+Shift+PageUp / PageDown move the tab (the window's): not a selection.
  if (ctrl && shift && (e.key == Key::PageUp || e.key == Key::PageDown)) return;
  m->list_h = list.viewport_height();
  switch (e.key) {
    case Key::Up: cursor_key(m, CursorMove::Up, shift, ctrl); break;
    case Key::Down: cursor_key(m, CursorMove::Down, shift, ctrl); break;
    case Key::PageUp: cursor_key(m, CursorMove::PageUp, shift, ctrl); break;
    case Key::PageDown: cursor_key(m, CursorMove::PageDown, shift, ctrl); break;
    case Key::Home: cursor_key(m, CursorMove::Home, shift, ctrl); break;
    case Key::End: cursor_key(m, CursorMove::End, shift, ctrl); break;
    case Key::Enter:
    case Key::KpEnter:
      if (alt) show_properties(m);
      else open_selection(m);
      break;
    case Key::Backspace: go_up(m); break;
    case Key::F2: rename_start(m); break;
    case Key::Delete: delete_selection(m, shift); break;
    case Key::A:
      if (!ctrl) return;
      select_all(m);
      break;
    case Key::C:
      if (!ctrl) return;
      if (shift) copy_paths_text(m);
      else copy_selection(m, false);
      break;
    case Key::X:
      if (!ctrl) return;
      copy_selection(m, true);
      break;
    case Key::V:
      if (!ctrl) return;
      paste(m);
      break;
    case Key::Space:
      if (!ctrl) return;  // a plain space types (type-to-select)
      toggle_cursor(m);
      break;
    case Key::Escape:
      if (m->status.len()) clear_status(m);
      else if (m->filter.len()) set_filter(m, "");
      else select_none(m);
      break;
    case Key::Menu:
    case Key::F10: {
      if (e.key == Key::F10 && !shift) return;
      FolderView* v = active_view(m);
      Element* scroller = list.scroller();
      if (!v || !scroller) return;
      Rect box = element_box(scroller, nullptr).border;
      f32 y = v->cursor == kNoRow ? box.y0 + 8
                                  : box.y0 + (f32)(list.row_offset(v->cursor) - list.scroll_offset()) + kRowH * 0.5f;
      menu_open(m, {box.x0 + 48, clamp(y, box.y0, box.y1)}, v->cursor != kNoRow);
      break;
    }
    default: return;
  }
  e.prevent_default();
}

// Typing selects by name (type_select), in both views. A Text event types whatever its modifiers,
// as in text fields: Windows reports AltGr as Ctrl+Alt, and the platforms send control characters
// as keys only. Windows also sends Ctrl+Space's space: the toggle empties the prefix, and a space
// starts none.
inline void list_text(Model* m, Event& e) {
  type_select(m, e.text);
  e.prevent_default();
}

inline bool inside(const Element* el, const Element* ancestor) {
  for (; el; el = el->parent)
    if (el == ancestor) return true;
  return false;
}

// The row a pointer event is on: kNoRow below the rows, kOutside outside them (the header, an
// input in a row).
constexpr u32 kOutside = kNoRow - 1;
inline u32 pointer_row(VirtualListHandle list, const Event& e) {
  Element* sc = list.scroller();
  if (!sc || is_text_control(e.target) || !inside(e.target, sc)) return kOutside;
  u32 r = list.index_of(e.target);
  return r == kNoIndex ? kNoRow : r;
}

inline Node* name_cell(Ui& ui, Model* m, const FolderView* v, u32 r, bool cut) {
  const fs::Entry* e = v->row(r);
  bool dir = e->is_dir();
  bool drop = dir && m->drop_row == r && m->drop_view == v->id;
  ArenaScope scope(scratch());
  KindIcon ki = kind_icon(dir ? fs::FileKind::Folder : fs::file_type(scratch(), e->name(), dir).kind);
  if (drop) ki.icon = icons::FolderOpen;
  bool renaming = m->rename.active && m->rename.view_id == v->id && r == v->cursor;
  Node* icon = ui.icon(cut ? Str(ui.fmt("%.*s %.*s", (int)ki.classes.len(), ki.classes.ptr, (int)kCutIcon.len(), kCutIcon.ptr))
                           : ki.classes,
                       ki.icon);
  return ui.fragment(icon, renaming ? ui.c(RenameField, RenameProps{m})->key(1)
                                    : ui.text(drop ? kDropText : kCellText, e->name()));
}

#ifdef IW_FILES_COUNT_CELLS
// Cells rendered so far: the tests (test_files.cpp defines it) count what a change renders again.
inline u64 g_cell_renders = 0;
#endif

inline Node* file_cell(Ui& ui, Model* m, u32 r, u32 c) {
#ifdef IW_FILES_COUNT_CELLS
  g_cell_renders++;
#endif
  FolderView* v = active_view(m);
  if (!v || r >= v->count()) return nullptr;
  const fs::Entry* e = v->row(r);
  switch ((Column)c) {
    case Column::Name: return name_cell(ui, m, v, r, v->row_marks(r) & MarkCut);
    case Column::Modified: {
      ArenaScope scope(scratch());
      return ui.text(kCellText, ui.str(format_time(scratch(), e->modified)));
    }
    case Column::Type: return ui.text(kCellText, fs::system_type_name(e->name(), e->is_dir()));
    case Column::Size: {
      // Folders keep an empty text element: a recycled row moving between a file and a folder
      // creates and destroys nothing.
      if (e->is_dir()) return ui.text(kCellText, Str());
      ArenaScope scope(scratch());
      return ui.text(kCellText, ui.str(format_size(scratch(), e->size)));
    }
    default: return nullptr;
  }
}

// The columns (Settings::widths, within kColumnMin..kColumnMax): the table adopts a width the
// model gives it (a saved one on load, the accepted one after a drag).
struct FileColumns {
  TableColumn c[(u32)Column::Count];
};

inline FileColumns file_columns(const Settings& s) {
  const f32* w = s.widths;
  FileColumns fc;
  fc.c[(u32)Column::Name] = {.title = "Name", .width = w[0], .sortable = true, .fill = true,
                             .cell_classes = kNameCell, .head_classes = kHeadClasses};
  fc.c[(u32)Column::Modified] = {.title = "Date modified", .width = w[1], .sortable = true,
                                 .cell_classes = kInfoCell, .head_classes = kHeadClasses};
  fc.c[(u32)Column::Type] = {.title = "Type", .width = w[2], .sortable = true,
                             .cell_classes = kInfoCell, .head_classes = kHeadClasses};
  fc.c[(u32)Column::Size] = {.title = "Size", .width = w[3], .sortable = true, .align_end = true,
                             .cell_classes = kSizeCell, .head_classes = kHeadClasses};
  for (u32 c = 0; c < (u32)Column::Count; c++) {
    fc.c[c].min_width = kColumnMin[c];
    fc.c[c].max_width = kColumnMax;
  }
  return fc;
}

inline u32 sort_column(const fs::SortOptions& s) {
  switch (s.by) {
    case fs::SortBy::Name: return (u32)Column::Name;
    case fs::SortBy::Modified: return (u32)Column::Modified;
    case fs::SortBy::Type: return (u32)Column::Type;
    case fs::SortBy::Size: return (u32)Column::Size;
    default: return kNoIndex;
  }
}

// The row under a window point for a drop: kNoRow on the list's background, kOutside elsewhere.
inline u32 row_at(Document* doc, const ListLink* link, V2 pos) {
  Element* sc = link ? link->list.scroller() : nullptr;
  if (!sc) return kOutside;
  Element* el = hit_test(doc, pos).el;
  if (!el || !inside(el, sc)) return kOutside;
  if (link->grid) {
    for (; el && el != sc; el = el->parent)
      if (const Attr* a = find_attr(el, "data-row")) {
        u32 row = 0;
        for (char c : a->value) row = row * 10 + (u32)(c - '0');
        return row;
      }
    return kNoRow;
  }
  u32 r = link->list.index_of(el);
  return r == kNoIndex ? kNoRow : r;
}

// A drag over the window (DragEnter, DragOver, DragLeave, Drop): what a drop does there, the
// platform::DropEffect to answer with (platform::window_set_drop_effect). Drops go into the folder
// shown or the folder row under the pointer; elsewhere in the window they are refused.
inline u8 drop_event(Model* m, Document* doc, const ListLink* link, const platform::Event& e) {
  using K = platform::EventKind;
  if (e.kind != K::DragEnter && e.kind != K::DragOver && e.kind != K::Drop) {
    if (e.kind == K::DragLeave) drop_leave(m);
    return platform::DropNone;
  }
  u32 r = row_at(doc, link, e.pos);
  if (r == kOutside || !(e.formats & platform::FormatFiles)) {
    drop_leave(m);
    return platform::DropNone;
  }
  if (e.kind != K::Drop) return drop_over(m, r, e.effects, e.mods);
  return e.data ? drop(m, r, e.data->files, e.effects, e.mods) : (drop_leave(m), (u8)platform::DropNone);
}

// A press on a row, until it drags or is released.
struct RowPress {
  V2 pos;
  u32 row = kNoRow;
  bool armed = false;     // moving past kDragSlop drags the selection
  bool deferred = false;  // a press on a selected row of several: selects it alone on release
};

// The scroll request (view, scroll_seq) the list has: its offsets are that view's from then on.
struct AppliedScroll {
  u32 view = 0, seq = 0;
  f32 dom_y = 0;

  // Read the accepted virtual offset, not a prior tab's offset or one preceding a pending model request.
  void read_offset(Model* m, VirtualListHandle list) {
    FolderView* fv = active_view(m);
    if (!fv || view != fv->id || seq != fv->scroll_seq || !list.scroller()) return;
    m->list_h = list.viewport_height();
    dom_y = list.scroller()->scroll().y;
    set_scroll(fv, (f32)list.scroll_offset());
  }
};

inline Node* FileList(Ui& ui) {
  Model* m = use_model(ui, ChangedRows | ChangedSelection | ChangedScroll | ChangedSettings | ChangedEdit | ChangedTabs |
                               ChangedNav | ChangedFocus);
  FolderView* v = active_view(m);
  VirtualListHandle list = use_virtual_list(ui);
  Ref<FileColumns> columns = ui.use_ref(file_columns(m->settings));
  for (u32 c = 0; c < (u32)Column::Count; c++) columns.get().c[c].width = m->settings.widths[c];
  Ref<AppliedScroll> applied = ui.use_ref(AppliedScroll{});
  Ref<RowPress> press = ui.use_ref(RowPress{});
  Document* doc = ui.document();
  ListLink* link = ui.use_context(kAppCtx).link;
  ui.use_layout_effect(
      [link, list] {
        if (link) {
          link->list = list;
          link->grid = false;
        }
      },
      (u64)(uintptr_t)link);
  u32 n = v ? v->count() : 0;
  m->row_h = kRowH;

  // The model moves the scroll (cursor into view, a restored position, a filter at the top): apply
  // it after layout.
  u32 view_id = v ? v->id : 0, seq = v ? v->scroll_seq : 0;
  ui.use_layout_effect(
      [m, list, applied] {
        FolderView* fv = active_view(m);
        if (!fv || !list.scroller()) return;
        m->list_h = list.viewport_height();
        AppliedScroll a = applied.get();
        if ((a.view != fv->id || a.seq != fv->scroll_seq) && (f32)list.scroll_offset() != fv->scroll_y)
          list.scroll_to_offset(fv->scroll_y);
        applied.set({fv->id, fv->scroll_seq, list.scroller()->scroll().y});
        // The offset the list accepted (clamped to its rows): a clamp to the offset it had already
        // tells on_scroll nothing.
        fv->scroll_y = (f32)list.scroll_offset();  // layout acknowledgement, not user input
      },
      view_id, seq);
  // Focus requests (an edit ended, Escape in the filter).
  u32 focus_seq = m->focus_list_seq;
  ui.use_layout_effect(
      [list, focus_seq] {
        if (focus_seq) list.focus();
      },
      focus_seq);

  bool renaming = m->rename.active && v && m->rename.view_id == v->id;
  u64 version = hash_combine(hash_combine(m->rows_seq, view_id), renaming ? (u64)v->cursor + 1 : 0);
  const fs::SortOptions& sort = active_sort(m);

  // The message stays mounted, hidden while rows show: a filter that matches nothing, then
  // something again, mounts and unmounts nothing.
  Node* empty = nullptr;
  if (v) {
    Str text = v->phase == Phase::Listing  ? Str()
               : v->phase == Phase::Failed ? ui.fmt("Cannot list this folder: %.*s", (int)fs::error_text(v->error).len(),
                                                    fs::error_text(v->error).ptr)
               : m->filter.len()          ? Str("No items match the filter")
                                           : Str("This folder is empty");
    empty = ui.text("pointer-events-none absolute inset-x-0 top-12 text-center text-sm text-muted-foreground", text);
    if (n || !text.len()) empty->attr("hidden", "");
  }

  Node* table = VirtualTable(
      ui, {.columns = Slice<const TableColumn>(columns.get().c, (u32)Column::Count),
           .count = n,
           .row_height = kRowH,
           .cell = [m](Ui& ui, u32 r, u32 c) { return file_cell(ui, m, r, c); },
           .key =
               [m](u32 r) -> u64 {
                 FolderView* fv = active_view(m);
                 return fv && r < fv->count() ? (u64)(uintptr_t)fv->row(r) : r;
               },
           .version = version,
           .row_state =
               [m](u32 r) -> u32 {
                 FolderView* fv = active_view(m);
                 if (!fv || r >= fv->count()) return 0;
                 u8 marks = fv->row_marks(r);
                 return ((marks & MarkSelected) ? kRowStateSelected : 0u) | (r == fv->cursor ? kRowStateCursor : 0u) |
                        ((marks & MarkCut) ? kRowStateCut : 0u) |
                        (r == m->drop_row && fv->id == m->drop_view ? kRowStateDrop : 0u);
               },
           .row_state_version = m->marks_seq,
           .handle = list,
           .sort_column = sort_column(sort),
           .sort_direction = sort.descending ? SortDirection::Descending : SortDirection::Ascending,
           .multiple = true,
           .on_sort = [m](u32 c) { sort_by_column(m, (Column)c); },
           .on_resize = [m](u32 c, f32 w) { set_column_width(m, (Column)c, w); },
           .on_scroll = [m, list, applied] { applied.get().read_offset(m, list); },
           .classes = "min-h-0 flex-1 px-1",
           .row_classes = kRowClasses,
           .aria_label = "Files"});

  return ui.div("relative flex min-h-0 min-w-0 flex-1 flex-col", table, empty)
      ->on(EventType::Scroll, [m, list, applied](Event& e) {
        FolderView* fv = active_view(m);
        if (!fv || e.target != list.scroller()) return;
        AppliedScroll& a = applied.get();
        if (a.view != fv->id || a.dom_y == e.target->scroll().y) return;
        if (a.seq != fv->scroll_seq) {
          // A batch can request a reveal and even finish before layout. The later user scroll wins.
          if (fv->restore.viewport != RestoreViewport::FollowCursor || fv->restore.follow_seq != fv->scroll_seq) return;
          a.seq = fv->scroll_seq;
        } else if (!fv->restore.active) {
          return;
        }
        // Only a vertical Scroll event takes the viewport. The list also reports passive anchoring via on_scroll.
        a.dom_y = e.target->scroll().y;
        fv->restore.viewport = RestoreViewport::Manual;
      }, true)
      ->on_pointer_down([m, list, press](Event& e) {
        u32 r = pointer_row(list, e);
        if (r == kOutside) return;
        bool left = e.button == platform::MouseButton::Left, right = e.button == platform::MouseButton::Right;
        press.set({});
        if (r == kNoRow) {
          if (left || right) click_empty(m);  // a press below the rows clears the selection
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
        u32 r = pointer_row(list, e);
        if (e.button == platform::MouseButton::Left && r != kOutside && r != kNoRow) open_row(m, r);
      })
      ->on(EventType::PointerMove, [m, press, doc](Event& e) {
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
          if (p.deferred) click_row(m, p.row, 0);  // a press on the selection that did not drag
          return;
        }
        if (e.button != platform::MouseButton::Middle) return;
        u32 r = pointer_row(list, e);
        FolderView* fv = active_view(m);
        if (fv && r != kOutside && r < fv->count() && fv->row(r)->is_dir()) open_row(m, r, true);
      })
      ->on(EventType::ContextMenu,
           [m, list](Event& e) {
             u32 r = pointer_row(list, e);
             if (r == kOutside) return;
             e.stop_propagation();
             menu_open(m, e.pos, r != kNoRow);
           })
      ->on_key_down([m, list, applied](Event& e) {
        if (e.target != list.scroller()) return;
        // Input can follow a wheel event before the queued offset notification.
        applied.get().read_offset(m, list);
        list_key(m, list, e);
      })
      ->on_text([m, list, applied](Event& e) {
        if (e.target != list.scroller()) return;
        applied.get().read_offset(m, list);
        list_text(m, e);
      });
}

}  // namespace files
