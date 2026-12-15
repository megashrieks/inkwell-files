#pragma once
// The command palette: Ctrl+K or Ctrl+Shift+P (Cmd on macOS) opens one search over the app's
// commands (each with the shortcut that runs it, in the platform's key names), the pinned places
// and the recent folders, built on the Command component. Up, Down, Enter and Escape work as in
// Command; Escape gives the focus back to what had it (the list). FilesApp keeps its state
// (use_palette) and mounts it only while it is open: the window's key handler opens it and holds
// the window's other keys while it is open (palette_key). A command runs once the palette has
// closed, so what the command focuses (an inline rename, the address field, the filter) keeps the
// focus, and only if what it acts on is what it was when chosen (palette_scope).
#include "overlays.h"

namespace files {

enum class PaletteAct : u8 {
  None,
  NewFolder,
  Open,
  OpenInNewTab,
  Rename,
  Cut,
  Copy,
  CopyPath,
  Paste,
  Delete,
  DeletePermanently,
  SelectAll,
  Properties,
  Undo,
  GridView,
  ListView,
  TogglePreview,
  ToggleHidden,
  ChangeTheme,
  SortBy,
  SortAscending,
  SortDescending,
  NewestFirst,
  Back,
  Forward,
  Up,
  Refresh,
  EditAddress,
  Filter,
  BookmarkFolder,
  BookmarkSelected,
  NewTab,
  DuplicateTab,
  CloseTab,
  CloseOtherTabs,
  CloseTabsRight,
  NextTab,
  PreviousTab,
  MoveTabLeft,
  MoveTabRight,
  Place,
};

// A command: its label, the window's or the list's shortcut for it (shown, not searched) and what
// it runs.
struct PaletteCommand {
  Str label, hint;
  PaletteAct act;
  u8 arg = 0;
};

constexpr PaletteCommand kPaletteCommands[] = {
    {"New folder", "Ctrl+Shift+N", PaletteAct::NewFolder},
    {"Open", "Enter", PaletteAct::Open},
    {"Open in new tab", "", PaletteAct::OpenInNewTab},
    {"Rename", "F2", PaletteAct::Rename},
    {"Cut", "Ctrl+X", PaletteAct::Cut},
    {"Copy", "Ctrl+C", PaletteAct::Copy},
    {"Copy path", "Ctrl+Shift+C", PaletteAct::CopyPath},
    {"Paste", "Ctrl+V", PaletteAct::Paste},
    {"Delete", "Del", PaletteAct::Delete},
    {"Delete permanently", "Shift+Del", PaletteAct::DeletePermanently},
    {"Select all", "Ctrl+A", PaletteAct::SelectAll},
    {"Properties", "Alt+Enter", PaletteAct::Properties},
    {"Undo", "Ctrl+Z", PaletteAct::Undo},
    {"Grid view", "", PaletteAct::GridView},
    {"List view", "", PaletteAct::ListView},
    {"Show preview pane", "", PaletteAct::TogglePreview},
    {"Show hidden files", "Ctrl+H", PaletteAct::ToggleHidden},
    {"Change theme", "", PaletteAct::ChangeTheme},
    {"Sort by name", "", PaletteAct::SortBy, (u8)fs::SortBy::Name},
    {"Sort by date modified", "", PaletteAct::SortBy, (u8)fs::SortBy::Modified},
    {"Sort by size", "", PaletteAct::SortBy, (u8)fs::SortBy::Size},
    {"Sort by type", "", PaletteAct::SortBy, (u8)fs::SortBy::Type},
    {"Sort ascending", "", PaletteAct::SortAscending},
    {"Sort descending", "", PaletteAct::SortDescending},
    {"Newest first", "", PaletteAct::NewestFirst},
    {"Go back", "Alt+Left", PaletteAct::Back},
    {"Go forward", "Alt+Right", PaletteAct::Forward},
    {"Go up", "Alt+Up", PaletteAct::Up},
    {"Refresh", "F5", PaletteAct::Refresh},
    {"Edit address", "Ctrl+L", PaletteAct::EditAddress},
    {"Filter files", "Ctrl+F", PaletteAct::Filter},
    {"Add to Bookmarks", "", PaletteAct::BookmarkFolder},
    {"Bookmark selected folder", "", PaletteAct::BookmarkSelected},
    {"New tab", "Ctrl+T", PaletteAct::NewTab},
    {"Duplicate tab", "", PaletteAct::DuplicateTab},
    {"Close tab", "Ctrl+W", PaletteAct::CloseTab},
    {"Close other tabs", "", PaletteAct::CloseOtherTabs},
    {"Close tabs to the right", "", PaletteAct::CloseTabsRight},
    {"Next tab", "Ctrl+Tab", PaletteAct::NextTab},
    {"Previous tab", "Ctrl+Shift+Tab", PaletteAct::PreviousTab},
    {"Move tab left", "Ctrl+Shift+PageUp", PaletteAct::MoveTabLeft},
    {"Move tab right", "Ctrl+Shift+PageDown", PaletteAct::MoveTabRight},
};

// The commands' hints as shown, made at compile time.
struct PaletteHints {
  PaletteHint at[IW_COUNT(kPaletteCommands)];
};
constexpr PaletteHints palette_hints() {
  PaletteHints out;
  for (usize i = 0; i < IW_COUNT(kPaletteCommands); i++) out.at[i] = palette_key_hint(kPaletteCommands[i].hint);
  return out;
}
inline constexpr PaletteHints kPaletteHints = palette_hints();

// Runs a command as its shortcut, toolbar button or menu item does. place: the folder of a Place.
inline void palette_run(Model* m, PaletteAct act, u32 arg, Str place) {
  FolderView* v = active_view(m);
  Tab* t = active_tab(m);
  switch (act) {
    case PaletteAct::None: break;
    case PaletteAct::NewFolder: new_folder(m); break;
    case PaletteAct::Open: open_selection(m); break;
    case PaletteAct::OpenInNewTab:
      if (v && v->cursor != kNoRow) open_row(m, v->cursor, true);
      break;
    case PaletteAct::Rename: rename_start(m); break;
    case PaletteAct::Cut: copy_selection(m, true); break;
    case PaletteAct::Copy: copy_selection(m, false); break;
    case PaletteAct::CopyPath: copy_paths_text(m); break;
    case PaletteAct::Paste: paste(m); break;
    case PaletteAct::Delete: delete_selection(m, false); break;
    case PaletteAct::DeletePermanently: delete_selection(m, true); break;
    case PaletteAct::SelectAll: select_all(m); break;
    case PaletteAct::Properties: show_properties(m); break;
    case PaletteAct::Undo: undo(m); break;
    case PaletteAct::GridView: set_view_mode(m, ViewMode::Grid); break;
    case PaletteAct::ListView: set_view_mode(m, ViewMode::List); break;
    case PaletteAct::TogglePreview: set_preview(m, !m->settings.preview); break;
    case PaletteAct::ToggleHidden: set_show_hidden(m, !m->settings.show_hidden); break;
    case PaletteAct::ChangeTheme: show_theme(m); break;
    case PaletteAct::SortBy: {
      // As the Sort menu: the current key keeps its direction, a new one starts newest or largest
      // first (names and types A to Z).
      fs::SortOptions s = active_sort(m);
      fs::SortBy by = (fs::SortBy)arg;
      set_sort(m, by, by == s.by ? s.descending : by != fs::SortBy::Name && by != fs::SortBy::Type);
      break;
    }
    case PaletteAct::SortAscending: set_sort(m, active_sort(m).by, false); break;
    case PaletteAct::SortDescending: set_sort(m, active_sort(m).by, true); break;
    case PaletteAct::NewestFirst: {
      fs::SortOptions s = active_sort(m);
      bool on = s.by == fs::SortBy::Modified && s.descending;
      set_sort(m, on ? fs::SortBy::Name : fs::SortBy::Modified, !on);
      break;
    }
    case PaletteAct::Back: go_back(m); break;
    case PaletteAct::Forward: go_forward(m); break;
    case PaletteAct::Up: go_up(m); break;
    case PaletteAct::Refresh: refresh(m); break;
    case PaletteAct::EditAddress: address_start(m); break;
    case PaletteAct::Filter: focus_filter(m); break;
    case PaletteAct::BookmarkFolder:
      if (v) bookmark_toggle(m, v->path.str());
      break;
    case PaletteAct::BookmarkSelected:
      if (v && v->selection.count == 1 && v->cursor < v->count() && v->selected(v->cursor) &&
          v->row(v->cursor)->is_dir()) {
        ArenaScope scope(scratch());
        bookmark_toggle(m, fs::path_join(scratch(), v->path.str(), v->row(v->cursor)->name()));
      }
      break;
    case PaletteAct::NewTab: {
      String p(t ? tab_path(t) : Str());
      tab_open(m, p.str());
      break;
    }
    case PaletteAct::DuplicateTab: tab_duplicate(m, m->active); break;
    case PaletteAct::CloseTab: tab_close(m, m->active); break;
    case PaletteAct::CloseOtherTabs: tab_close_others(m, m->active); break;
    case PaletteAct::CloseTabsRight: tab_close_right(m, m->active); break;
    case PaletteAct::NextTab: tab_cycle(m, 1); break;
    case PaletteAct::PreviousTab: tab_cycle(m, -1); break;
    case PaletteAct::MoveTabLeft:
      if (m->active) tab_move(m, m->active, m->active - 1);
      break;
    case PaletteAct::MoveTabRight:
      if (m->active + 1 < m->tabs.len) tab_move(m, m->active, m->active + 1);
      break;
    case PaletteAct::Place:
      if (place.len()) {
        navigate(m, place);
        focus_list(m);
      }
      break;
  }
}

// ---------------------------------------------------------------------------------------------
// Ranking (CommandProps::rank): First for a prefix of the label; Second when the query runs along
// word starts ("nf": New folder, "cp": Copy path); Third for another substring, or for a word
// start that begins the rest of the query in order ("srt": Sort by name, by whole characters);
// Hidden otherwise. ASCII folds case, a space matches any separator; ties keep the declared order.
// Allocation-free.

inline bool palette_alnum(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (u8)c >= 0x80;
}
inline char palette_fold(char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; }
inline bool palette_char_match(char l, char q) { return q == ' ' ? !palette_alnum(l) : palette_fold(l) == palette_fold(q); }
// A word starts after a separator, or at an upper case letter after a lower case one.
inline bool palette_word_start(Str s, usize i) {
  if (!palette_alnum(s[i])) return false;
  if (i == 0 || !palette_alnum(s[i - 1])) return true;
  return s[i] >= 'A' && s[i] <= 'Z' && s[i - 1] >= 'a' && s[i - 1] <= 'z';
}
// The bytes of the UTF-8 character at s[i]: a byte that starts no valid character (a lead byte
// without its continuation bytes, an overlong form, a stray continuation byte) counts as one.
inline usize palette_char_len(Str s, usize i) {
  u32 cp;
  return utf8_decode(s.ptr + i, s.len() - i, &cp);
}
// ASCII characters compare as palette_char_match does, others byte for byte.
inline bool palette_chars_match(Str l, usize li, usize ln, Str q, usize qi, usize qn) {
  if (ln == 1 && qn == 1) return palette_char_match(l[li], q[qi]);
  return ln == qn && !memcmp(l.ptr + li, q.ptr + qi, ln);
}

inline CommandRank palette_rank(Str label, Str q) {
  usize skip = 0;
  while (skip < q.len() && q[skip] == ' ') skip++;
  q = sub(q, skip);
  usize qn = q.len(), ln = label.len();
  if (!qn) return CommandRank::First;
  if (qn > ln) return CommandRank::Hidden;
  usize i = 0;
  while (i < qn && palette_char_match(label[i], q[i])) i++;
  if (i == qn) return CommandRank::First;
  if (qn < 64) {
    // Bit b of reach: the first b query characters match runs of the label that each begin at a
    // word start. run: those whose last run ends at the previous character.
    u64 reach = 1, run = 0;
    for (usize j = 0; j < ln; j++) {
      u64 match = 0;
      for (usize b = 0; b < qn; b++)
        if (palette_char_match(label[j], q[b])) match |= (u64)1 << b;
      u64 from = palette_word_start(label, j) ? reach : run;
      run = (from & match) << 1;
      reach |= run;
    }
    if (reach & ((u64)1 << qn)) return CommandRank::Second;
  }
  for (usize at = 1; at + qn <= ln; at++) {
    usize k = 0;
    while (k < qn && palette_char_match(label[at + k], q[k])) k++;
    if (k == qn) return CommandRank::Third;
  }
  // Whole characters from here: a query character of several bytes matches only the same one.
  usize q0 = palette_char_len(q, 0);
  for (usize j = 0; j < ln;) {
    usize lj = palette_char_len(label, j);
    if (!palette_word_start(label, j) || !palette_chars_match(label, j, lj, q, 0, q0)) {
      j += lj;
      continue;
    }
    usize k = q0;
    for (usize x = j + lj; x < ln && k < qn;) {
      usize lx = palette_char_len(label, x), qk = palette_char_len(q, k);
      if (palette_chars_match(label, x, lx, q, k, qk)) k += qk;
      x += lx;
    }
    return k == qn ? CommandRank::Third : CommandRank::Hidden;
  }
  return CommandRank::Hidden;
}

// ---------------------------------------------------------------------------------------------
// The palette

// What a command acts on, checked when it runs (the palette runs it once it has closed): the
// selection and the cursor row, the folder shown, the active tab, the operation Undo reverts, or
// nothing (the settings).
enum class PaletteScope : u8 { None, Selection, Folder, Tab, Undo };

constexpr PaletteScope palette_scope_kind(PaletteAct act) {
  switch (act) {
    case PaletteAct::Open:
    case PaletteAct::OpenInNewTab:
    case PaletteAct::Rename:
    case PaletteAct::Cut:
    case PaletteAct::Copy:
    case PaletteAct::CopyPath:
    case PaletteAct::Delete:
    case PaletteAct::DeletePermanently:
    case PaletteAct::Properties:
    case PaletteAct::BookmarkSelected: return PaletteScope::Selection;
    case PaletteAct::NewFolder:
    case PaletteAct::Paste:
    case PaletteAct::SelectAll:
    case PaletteAct::Refresh:
    case PaletteAct::SortBy:
    case PaletteAct::SortAscending:
    case PaletteAct::SortDescending:
    case PaletteAct::NewestFirst:
    case PaletteAct::Back:
    case PaletteAct::Forward:
    case PaletteAct::Up:
    case PaletteAct::BookmarkFolder:
    case PaletteAct::NewTab:
    case PaletteAct::DuplicateTab: return PaletteScope::Folder;
    case PaletteAct::EditAddress:
    case PaletteAct::Filter:
    case PaletteAct::CloseTab:
    case PaletteAct::CloseOtherTabs:
    case PaletteAct::CloseTabsRight:
    case PaletteAct::NextTab:
    case PaletteAct::PreviousTab:
    case PaletteAct::MoveTabLeft:
    case PaletteAct::MoveTabRight:
    case PaletteAct::Place: return PaletteScope::Tab;
    case PaletteAct::Undo: return PaletteScope::Undo;
    default: return PaletteScope::None;
  }
}

// A row as the commands that act on it know it: its name, its file id (0 where the volume has
// none) and its replacement by a watcher change (FolderView::replaced).
inline u64 palette_row_print(const FolderView* v, const fs::Entry* e) {
  const u32* replaced = v->replaced.find(e);
  return hash_combine(hash_combine(hash_of(e->name()), hash_of(e->id)), hash_of(replaced ? *replaced : 0u));
}

// A fingerprint of what act acts on, by content: the tab's id and place, the folder's path, the
// cursor row and the selected rows (in any order) as palette_row_print knows them, Undo's
// operation. Taken when an option is chosen and again before it runs; a command whose fingerprint
// changed does not run (a watcher removed the selected file or saved another over it, a folder
// being listed replaced the one shown). Rows that come or go around the selection change nothing.
inline u64 palette_scope(Model* m, PaletteAct act) {
  PaletteScope kind = palette_scope_kind(act);
  if (kind == PaletteScope::None) return 0;
  if (kind == PaletteScope::Undo) {
    for (u32 i = m->undo.len; i-- > 0;) {
      const UndoEntry& e = m->undo[i];
      if (e.in_flight) continue;
      u64 h = hash_combine(hash_of((u32)e.kind), hash_of(e.from.len));
      h = hash_combine(hash_combine(h, hash_of(e.to.len)), hash_of(e.op));  // the operation itself
      if (e.from.len) h = hash_combine(h, hash_of(e.from[0].str()));
      if (e.to.len) h = hash_combine(hash_combine(h, hash_of(e.to[0].str())), hash_of(e.to.last().str()));
      return h;
    }
    return 1;
  }
  Tab* t = active_tab(m);
  u64 h = hash_combine(hash_combine(hash_of(t ? t->id : 0u), hash_of(m->active)), hash_of(m->tabs.len));
  if (kind == PaletteScope::Tab) return h;
  FolderView* v = active_view(m);
  h = hash_combine(h, v ? hash_of(v->path.str()) : 0);
  if (kind == PaletteScope::Folder || !v) return h;
  // A refresh lists the folder anew and its rows' replacements are not known: the view tells.
  h = hash_combine(h, hash_of(v->id));
  u64 rows = 0;
  for (u32 r = 0; r < v->count(); r++)
    if (v->selected(r)) rows += palette_row_print(v, v->row(r));
  h = hash_combine(hash_combine(h, rows), hash_of(v->selection.count));
  return hash_combine(h, v->cursor < v->count() ? palette_row_print(v, v->row(v->cursor)) : 0);
}

// What an option runs: a command, or a place (path and label: in the render region).
struct PaletteTarget {
  PaletteAct act;
  u8 arg;
  Str path;
  Str label;
};

// A folder's name, or its path for a root ("C:\").
inline Str palette_folder_name(Str path) {
  Str name = fs::path_name(path);
  return name.len() ? name : path;
}

// The option chosen, run by use_palette once the palette has closed.
struct PaletteRun {
  PaletteAct act = PaletteAct::None;
  u32 arg = 0;
  String place;
  String label;
  u64 scope = 0;         // palette_scope when chosen
  bool refocus = false;  // it opened over the address field: the list takes the keyboard back
};

// The palette's state, kept by FilesApp (use_palette): open, and the option chosen.
struct PaletteProps {
  StateHandle<bool> open;
  Ref<PaletteRun> run;
};

// Ctrl+K or Ctrl+Shift+P (Cmd on macOS).
inline bool palette_shortcut(const Event& e) {
  if (!cmd_down(e.mods) || (e.mods & platform::ModAlt)) return false;
  bool shift = e.mods & platform::ModShift;
  return (e.key == platform::Key::K && !shift) || (e.key == platform::Key::P && shift);
}

// The undo command's label ("Undo move"), empty with nothing to undo. A state of its own that
// follows the operations, so their progress renders nothing else.
inline Str palette_use_undo(Ui& ui, Model* m, Site site = Site()) {
  HookScope scope(ui, site);
  StateHandle<Str> label = ui.use_state(can_undo(m) ? undo_label(m) : Str());
  ui.use_effect([m, label] {
    u64 id = subscribe(m, ChangedOps, [m, label] { label.set(can_undo(m) ? undo_label(m) : Str()); });
    return [m, id] { unsubscribe(m, (u32)id); };
  });
  return label.get();
}

// The clipboard as Paste sees it: its change count (0: the host has none) and whether it offers
// files.
struct PaletteClip {
  u64 seq = 0;
  bool files = false;
  bool operator==(const PaletteClip&) const = default;
};
inline PaletteClip palette_clip_read(Model* m) {
  PaletteClip c;
  if (m->host.clipboard_change_count) c.seq = m->host.clipboard_change_count();
  c.files = m->host.clipboard_has_files && m->host.clipboard_has_files();
  return c;
}

// Whether Paste has files to paste: read when the palette opens, then when the window is activated
// (on_event, for the palette's FocusOut and FocusIn: the focus went to or came from nothing), after
// the search field copies or cuts its text (on_event, for its KeyDown: the clipboard then holds the
// text; read in an effect, once the field has written it), and at an operation's notification if
// the clipboard's change count moved (a paste of cut files emptied it). Never at a render, so a
// folder listed under the palette asks the system nothing. Without a change count (X11 without
// XFixes) every copy, opening and activation read it.
struct PalettePaste {
  bool can;
  Fn<void(Event&)> on_event;
};
// A key with which a text field copies or cuts its selection (text_input.cpp).
inline bool palette_copy_key(const Event& e) {
  using platform::Key;
  bool ctrl = e.mods & platform::ModCtrl, shift = e.mods & platform::ModShift, alt = e.mods & platform::ModAlt;
  if (cmd_down(e.mods) && !alt && (e.key == Key::C || e.key == Key::X)) return true;
  if constexpr (kPaletteMac) return false;
  else return (e.key == Key::Insert && ctrl && !shift) || (e.key == Key::Delete && shift && !ctrl);
}
inline PalettePaste palette_use_paste(Ui& ui, Model* m, Site site = Site()) {
  HookScope scope(ui, site);
  StateHandle<PaletteClip> clip = ui.use_state_with([m] { return palette_clip_read(m); });
  StateHandle<u64> copies = ui.use_state((u64)0);
  Ref<bool> away = ui.use_ref(false);
  ui.use_effect([m, clip] {
    u64 id = subscribe(m, ChangedOps, [m, clip] {
      if (m->host.clipboard_change_count && m->host.clipboard_change_count() != clip.get().seq)
        clip.set(palette_clip_read(m));
    });
    return [m, id] { unsubscribe(m, (u32)id); };
  });
  ui.use_effect(
      [m, clip, n = copies.get()] {
        if (n && (!m->host.clipboard_change_count || m->host.clipboard_change_count() != clip.get().seq))
          clip.set(palette_clip_read(m));
      },
      copies.get());
  return {clip.get().files, [m, clip, away, copies](Event& e) {
            if (e.type == EventType::KeyDown) {
              if (palette_copy_key(e)) copies.set(copies.get() + 1);
              return;
            }
            bool* gone = away.ptr();
            if (e.related || !gone) return;
            if (e.type == EventType::FocusOut) {
              *gone = true;
            } else if (*gone) {
              *gone = false;
              clip.set(palette_clip_read(m));
            }
          }};
}

constexpr Str kPaletteBox =
    "fixed top-[12%] left-[50%] z-50 w-full max-w-[calc(100%-2rem)] translate-x-[-50%] shadow-lg sm:max-w-xl";

// Folders of the same name show where they are, searched with it: "Work (Client)", or the whole
// parent path when the parents' names are the same too.
inline void palette_disambiguate(Ui& ui, CommandItem* items, PaletteTarget* targets, u32 first, u32 end) {
  for (u32 k = first; k < end; k++) {
    Str name = palette_folder_name(targets[k].path), parent = fs::path_parent(targets[k].path);
    Str above = palette_folder_name(parent);
    bool twin = false, cousin = false;
    for (u32 j = first; j < end; j++) {
      if (j == k || palette_folder_name(targets[j].path) != name) continue;
      twin = true;
      cousin = cousin || palette_folder_name(fs::path_parent(targets[j].path)) == above;
    }
    if (!twin || !parent.len()) continue;
    Str where = cousin || !above.len() ? parent : above;
    targets[k].label = items[k].label =
        ui.fmt("%.*s (%.*s)", (int)name.len(), name.ptr, (int)where.len(), where.ptr);
  }
}

inline Node* PaletteDialog(Ui& ui, const PaletteProps& p) {
  Model* m = use_model(ui, ChangedSettings | ChangedTabs | ChangedTabOrder | ChangedNav | ChangedRows |
                               ChangedSelection | ChangedPlaces | ChangedBookmarks);
  Str undo_text = palette_use_undo(ui, m);
  PalettePaste paste = palette_use_paste(ui, m);
  Tab* t = active_tab(m);
  FolderView* v = active_view(m);
  bool row = v && v->cursor != kNoRow && v->cursor < v->count();
  bool picked = v && (v->selection.count || row);
  bool single = row && v->selection.count == 1 && v->selected(v->cursor);
  u32 tabs = m->tabs.len;
  constexpr u32 kRecent = 4;
  u32 cap = (u32)IW_COUNT(kPaletteCommands) + m->places.len + m->bookmarks.len + kRecent;
  CommandItem* items = ui.alloc<CommandItem>(cap);
  PaletteTarget* targets = ui.alloc<PaletteTarget>(cap);
  u32 n = 0;
  for (u32 ci = 0; ci < IW_COUNT(kPaletteCommands); ci++) {
    const PaletteCommand& c = kPaletteCommands[ci];
    bool on = true;
    Str label = c.label;
    switch (c.act) {
      case PaletteAct::NewFolder:
      case PaletteAct::SelectAll:
      case PaletteAct::Refresh:
      case PaletteAct::SortBy:
      case PaletteAct::SortAscending:
      case PaletteAct::SortDescending:
      case PaletteAct::NewestFirst: on = v != nullptr; break;
      case PaletteAct::Open:
      case PaletteAct::Rename:
      case PaletteAct::Properties: on = row; break;
      case PaletteAct::OpenInNewTab: on = row && v->row(v->cursor)->is_dir(); break;
      case PaletteAct::Cut:
      case PaletteAct::Copy:
      case PaletteAct::CopyPath:
      case PaletteAct::Delete:
      case PaletteAct::DeletePermanently: on = picked; break;
      case PaletteAct::Paste: on = paste.can; break;
      case PaletteAct::Undo:
        on = undo_text.len() != 0;
        if (on) label = undo_text;
        break;
      case PaletteAct::TogglePreview:
        if (m->settings.preview) label = "Hide preview pane";
        break;
      case PaletteAct::ToggleHidden:
        if (m->settings.show_hidden) label = "Hide hidden files";
        break;
      case PaletteAct::Back: on = t && can_go_back(t); break;
      case PaletteAct::Forward: on = t && can_go_forward(t); break;
      case PaletteAct::Up: on = v && fs::path_parent(v->path.str()).len(); break;
      case PaletteAct::BookmarkFolder:
        on = v != nullptr;
        if (v && is_bookmarked(m, v->path.str())) label = "Remove Bookmark";
        break;
      case PaletteAct::BookmarkSelected: {
        bool dir = single && v->row(v->cursor)->is_dir();
        on = dir;
        if (dir) {
          ArenaScope scope(scratch());
          if (is_bookmarked(m, fs::path_join(scratch(), v->path.str(), v->row(v->cursor)->name())))
            label = "Remove selected folder from Bookmarks";
        }
        break;
      }
      case PaletteAct::DuplicateTab: on = t != nullptr; break;
      case PaletteAct::CloseTab:
      case PaletteAct::CloseOtherTabs:
      case PaletteAct::NextTab:
      case PaletteAct::PreviousTab: on = tabs >= 2; break;
      case PaletteAct::CloseTabsRight:
      case PaletteAct::MoveTabRight: on = m->active + 1 < tabs; break;
      case PaletteAct::MoveTabLeft: on = m->active > 0; break;
      default: break;
    }
    items[n] = {.label = label, .group = "Commands", .shortcut = kPaletteHints.at[ci].str(), .disabled = !on};
    targets[n] = {c.act, c.arg, Str(), label};
    n++;
  }
  // The places as the sidebar lists them: pinned, bookmarks, then the folders the tab came through
  // (newest first, each once, not the one shown).
  for (const Place& place : m->places) {
    Str path = place.path.str();
    if (!path.len()) continue;
    path = ui.str(path);
    Str name = place.name.len() ? ui.str(place.name.str()) : path;
    items[n] = {name, "Pinned"};
    targets[n] = {PaletteAct::Place, 0, path, name};
    n++;
  }
  if (m->bookmarks.len) {
    u32 first = n;
    for (const String& bm : m->bookmarks) {
      Str path = bm.str();
      if (!path.len()) continue;
      path = ui.str(path);
      Str name = palette_folder_name(path);
      items[n] = {name, "Bookmarks"};
      targets[n] = {PaletteAct::Place, 0, path, name};
      n++;
    }
    palette_disambiguate(ui, items, targets, first, n);
  }
  if (t) {
    Str here = tab_path(t);
    u32 first = n;
    for (u32 i = t->back.len; i-- > 0 && n - first < kRecent;) {
      Str path = t->back[i].path.str();
      bool seen = !path.len() || same_path(path, here);
      for (u32 k = first; k < n && !seen; k++) seen = same_path(targets[k].path, path);
      if (seen) continue;
      path = ui.str(path);
      Str name = palette_folder_name(path);
      items[n] = {name, "Recent"};
      targets[n] = {PaletteAct::Place, 0, path, name};
      n++;
    }
    palette_disambiguate(ui, items, targets, first, n);
  }
  Node* command = Command(ui, {.items = {items, n},
                               .placeholder = "Search commands and places",
                               .empty = "No matching commands or places",
                               .on_select = [m, open = p.open, run = p.run, targets](u32 i) {
                                 PaletteRun* r = run.ptr();
                                 if (!r || !open.alive() || !open.get()) return;
                                 const PaletteTarget& to = targets[i];
                                 r->act = to.act;
                                 r->arg = to.arg;
                                 r->place.clear();
                                 r->place.append(to.path);
                                 r->label.clear();
                                 r->label.append(to.label);
                                 r->scope = palette_scope(m, to.act);
                                 open.set(false);
                               },
                               .rank = palette_rank});
  Node* box = ui.div(kPaletteBox, command)
                  ->role("dialog")
                  ->aria("label", "Command palette")
                  ->data("slot", "command-palette")
                  ->test_id("command-palette")
                  ->on(EventType::FocusOut, paste.on_event)
                  ->on(EventType::FocusIn, paste.on_event)
                  ->on(EventType::KeyDown, paste.on_event);
  return ui.c(ov::Modal,
              ov::ModalProps{.backdrop = "fixed inset-0 z-50 bg-black/40",
                             .backdrop_slot = "command-palette-overlay",
                             .portal = {.slot = "command-palette-portal"},
                             .layer = {.on_escape_key_down =
                                           [](Event& e) {
                                             TextField* field = e.target ? e.target->text_field() : nullptr;
                                             if (field && field->ime.active) e.prevent_default();
                                           },
                                       .on_pointer_down_outside = keep_for_side_buttons,
                                       .on_dismiss = [open = p.open] {
                                         if (open.alive()) open.set(false);
                                       }}},
              box);
}

// Why a chosen option did not run: what it acts on changed before it could (palette_scope).
inline void palette_cancelled(Model* m, const PaletteRun& job) {
  Str what = "the tab";
  switch (palette_scope_kind(job.act)) {
    case PaletteScope::Selection: what = "the selection"; break;
    case PaletteScope::Folder: what = "the folder"; break;
    case PaletteScope::Undo: what = "the last operation"; break;
    default: break;
  }
  Str label = job.label.str();
  String text;
  if (job.act == PaletteAct::Place) text.appendf("Did not open %.*s: ", (int)label.len(), label.ptr);
  else text.appendf("%.*s did not run: ", (int)label.len(), label.ptr);
  text.appendf("%.*s changed", (int)what.len(), what.ptr);
  set_status(m, text.str(), false);
}

// The palette's state, for FilesApp, which mounts PaletteDialog only while it is open. Its effect
// runs the option chosen once the palette has closed, so what the command focuses (an inline
// rename, the address field, the filter) keeps the focus, and only if what it acts on is what it
// was when chosen.
inline PaletteProps use_palette(Ui& ui, Model* m, Site site = Site()) {
  HookScope scope(ui, site);
  StateHandle<bool> open = ui.use_state(false);
  Ref<PaletteRun> run = ui.use_ref(PaletteRun{});
  bool is_open = open.get();
  ui.use_effect(
      [m, run, closed = !is_open] {
        PaletteRun* r = run.ptr();
        if (!closed || !r) return;
        PaletteRun job = move(*r);
        *r = PaletteRun{};
        u32 filter = m->focus_filter_seq;
        if (job.act != PaletteAct::None) {
          if (palette_scope(m, job.act) == job.scope) palette_run(m, job.act, job.arg, job.place.str());
          else palette_cancelled(m, job);
        }
        if (job.refocus && !m->address.active && !m->rename.active && m->focus_filter_seq == filter) focus_list(m);
      },
      is_open);
  return {open, run};
}

// The palette's part of the window's key handler (window_key): true when the key is the
// palette's. Closed, Ctrl+K or Ctrl+Shift+P opens it, except over another overlay, a dialog or an
// inline rename; over the address field, it cancels the edit. Open, every key is: the window's
// shortcuts wait until it closes, also once a click moved the focus off its search.
inline bool palette_key(Model* m, const PaletteProps& p, Event& e) {
  if (p.open.get()) {
    if (palette_shortcut(e)) e.prevent_default();
    return true;
  }
  if (!palette_shortcut(e)) return false;
  for (const Element* el = e.target; el; el = el->parent)
    if (find_attr(el, "data-overlay-layer")) return true;
  if (m->dialog.kind != DialogKind::None || m->conflicts.len || m->menu.open || m->rename.active) return true;
  e.prevent_default();
  if (m->address.active) {
    address_cancel(m);
    if (PaletteRun* r = p.run.ptr()) r->refocus = true;
  }
  clear_status(m);
  p.open.set(true);
  return true;
}

}  // namespace files
