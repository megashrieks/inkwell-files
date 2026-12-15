#pragma once
// Overlays: the context menu (rows, the folder's background, the tabs), and the dialogs: permanent
// delete confirmation, properties, the theme picker, and the conflict prompt of copies and moves
// (replace, skip, keep both, for all). Built from ui/overlay.h with the inkwell ui classes of the
// context menu, the dialog and the alert dialog.
#include "sidebar.h"

namespace files {

// ---------------------------------------------------------------------------------------------
// Context menu

#if IW_OS_MACOS
constexpr bool kPaletteMac = true;
#else
constexpr bool kPaletteMac = false;
#endif

// A shortcut hint in the platform's key names (the context menu's, the palette's): hints are
// written with Ctrl and Alt, which are Cmd and Option on macOS (the window reads Cmd as cmd_down does).
struct PaletteHint {
  char text[31] = {};
  u8 len = 0;
  constexpr Str str() const { return Str(text, len); }
};
constexpr PaletteHint palette_key_hint(Str hint, bool mac = kPaletteMac) {
  PaletteHint out;
  auto put = [&out](Str s) {
    for (usize i = 0; i < s.len() && out.len < sizeof out.text; i++) out.text[out.len++] = s[i];
  };
  auto is = [](Str s, Str word) {
    if (s.len() != word.len()) return false;
    for (usize i = 0; i < s.len(); i++)
      if (s[i] != word[i]) return false;
    return true;
  };
  for (usize at = 0; at < hint.len();) {
    usize end = at;
    while (end < hint.len() && hint[end] != '+') end++;
    Str key(hint.ptr + at, end - at);
    if (mac && is(key, "Ctrl")) key = "Cmd";
    else if (mac && is(key, "Alt")) key = "Option";
    put(key);
    if (end < hint.len()) put("+");
    at = end + 1;
  }
  return out;
}

// A menu row's hint in the platform's key names, kept with the render.
inline Str menu_key_hint(Ui& ui, Str hint) {
  if constexpr (kPaletteMac) return ui.str(palette_key_hint(hint).str());
  else return hint;
}

// The app's layers (the menu, the dialogs, the palette) stay open on a press of the mouse's back or
// forward button outside them: closed on the press, they would let its release go back or forward
// (FilesApp ignores those buttons while a layer is open).
inline void keep_for_side_buttons(Event& e) {
  if (e.button == platform::MouseButton::X1 || e.button == platform::MouseButton::X2) e.prevent_default();
}

// Alert-style dialogs stay open on every outside press or focus change, as AlertDialog does.
inline void keep_open(Event& e) { e.prevent_default(); }

inline Node* ContextMenu(Ui& ui) {
  Model* m = use_model(ui, ChangedMenu | ChangedSelection | ChangedTabs | ChangedTabOrder | ChangedBookmarks);
  Ref<Element*> content = ui.use_ref<Element*>(nullptr);
  Document* doc = ui.document();
  bool open = m->menu.open;
  auto close = [m] { menu_close(m); };
  ov::Layer* layer = ov::use_dismissable_layer(
      ui, content, {.open = open, .modal = true, .on_pointer_down_outside = keep_for_side_buttons, .on_dismiss = close});
  ov::use_focus_scope(ui, content, {.active = open, .trapped = true, .initial_focus = content});
  if (!open) return nullptr;
  Ui* u = &ui;
  auto keys = [doc, content, u](Event& e) {
    if (e.type == EventType::KeyDown && e.key == platform::Key::Tab) {
      e.prevent_default();
      return;
    }
    ov::menu_key(doc, content.get(), e, u->now());
  };
  FolderView* v = active_view(m);
  bool on_row = m->menu.on_row && v && v->cursor != kNoRow;
  bool folder = on_row && v->row(v->cursor)->is_dir();
  auto item = [&](Str label, IconId icon, Str shortcut, Fn<void()> fn, bool destructive = false,
                  bool disabled = false) {
    Model* mm = m;
    Fn<void()>* cb = ui.alloc<Fn<void()>>(1);  // callbacks capture 32 bytes: point at a copy
    *cb = fn;
    Node* hint = shortcut.len() ? ui.el(Tag::Span, kMenuShortcut, menu_key_hint(ui, shortcut))
                                      ->data("slot", "context-menu-shortcut")
                                : nullptr;
    Node* n = ui.div(kMenuItem, ui.icon("", icon), label, hint)
                  ->role("menuitem")
                  ->tab_index(-1)
                  ->data("slot", "context-menu-item")
                  ->data("variant", destructive ? Str("destructive") : Str("default"))
                  ->on_click([mm, cb, disabled] {
                    if (disabled) return;
                    menu_close(mm);
                    (*cb)();
                  })
                  ->on_pointer_enter([doc](Event& e) { focus(doc, e.current, false); })
                  ->on_pointer_leave([doc, content] { focus(doc, content.get(), false); });
    if (disabled) n->data("disabled", Str())->aria("disabled", "true");
    return n;
  };
  auto separator = [&] { return ui.div(kMenuSeparator)->role("separator")->data("slot", "context-menu-separator"); };
  Node* items = nullptr;
  u32 tab = m->menu.tab_id ? tab_index_of(m, m->menu.tab_id) : m->tabs.len;
  if (m->menu.bookmark_path.len()) {
    i32 idx = bookmark_index(m, m->menu.bookmark_path.str());
    if (idx < 0) return nullptr;
    Str bm_path = ui.str(m->menu.bookmark_path.str());
    u32 count = m->bookmarks.len;
    items = ui.fragment(
        item("Open", icons::FolderOpen, "", [m, bm_path] {
          String target(bm_path);
          navigate(m, target.str());
          focus_list(m);
        }),
        item("Open in new tab", icons::Plus, "", [m, bm_path] {
          String target(bm_path);
          tab_open(m, target.str(), false);
        }),
        separator(),
        item("Move up", icons::ArrowUp, "", [m, idx] { bookmark_move(m, (u32)idx, (u32)idx - 1); }, false, idx == 0),
        item("Move down", icons::ArrowDown, "", [m, idx] { bookmark_move(m, (u32)idx, (u32)idx + 1); }, false,
             (u32)idx + 1 >= count),
        separator(),
        item("Remove", icons::Trash2, "", [m, bm_path] {
          String target(bm_path);
          bookmark_remove(m, target.str());
        }, true));
  } else if (m->menu.tab_id && tab >= m->tabs.len) {
    return nullptr;  // its tab closed (tab_close closes the menu too)
  } else if (tab < m->tabs.len) {
    u32 id = m->menu.tab_id;
    u32 n = m->tabs.len;
    items = ui.fragment(
        item("New tab", icons::Plus, "Ctrl+T", [m] {
          Tab* t = active_tab(m);
          String p(t ? tab_path(t) : Str());
          tab_open(m, p.str());
        }),
        item("Duplicate tab", icons::Copy, "", [m, id] { tab_duplicate(m, tab_index_of(m, id)); }),
        separator(),
        item("Close tab", icons::X, "Ctrl+W", [m, id] { tab_close(m, tab_index_of(m, id)); }, false, n < 2),
        item("Close other tabs", icons::SquareX, "", [m, id] { tab_close_others(m, tab_index_of(m, id)); },
             false, n < 2),
        item("Close tabs to the right", icons::ChevronsRight, "",
             [m, id] { tab_close_right(m, tab_index_of(m, id)); }, false, tab + 1 >= n));
  } else if (on_row) {
    Str row_path;
    bool row_bookmarked = false;
    if (folder) {
      ArenaScope scope(scratch());
      row_path = ui.str(fs::path_join(scratch(), v->path.str(), v->row(v->cursor)->name()));
      row_bookmarked = is_bookmarked(m, row_path);
    }
    items = ui.fragment(
        item("Open", folder ? icons::FolderOpen : icons::ExternalLink, "Enter", [m] { open_selection(m); }),
        folder ? item("Open in new tab", icons::Plus, "", [m] {
          FolderView* fv = active_view(m);
          if (fv && fv->cursor != kNoRow) open_row(m, fv->cursor, true);
        })
               : nullptr,
        folder ? item(row_bookmarked ? Str("Remove Bookmark") : Str("Add to Bookmarks"), icons::Bookmark, "",
                      [m, row_path] {
                        String target(row_path);
                        bookmark_toggle(m, target.str());
                      })
               : nullptr,
        separator(), item("Cut", icons::Scissors, "Ctrl+X", [m] { copy_selection(m, true); }),
        item("Copy", icons::Copy, "Ctrl+C", [m] { copy_selection(m, false); }),
        item("Copy path", icons::Clipboard, "Ctrl+Shift+C", [m] { copy_paths_text(m); }), separator(),
        item("Rename", icons::Pencil, "F2", [m] { rename_start(m); }),
        item("Delete", icons::Trash2, "Del", [m] { delete_selection(m, false); }, true), separator(),
        item("Properties", icons::Info, "Alt+Enter", [m] { show_properties(m); }));
  } else {
    bool here_bookmarked = v && is_bookmarked(m, v->path.str());
    Str here_path = v ? ui.str(v->path.str()) : Str();
    items = ui.fragment(
        item("Paste", icons::ClipboardPaste, "Ctrl+V", [m] { paste(m); }, false, !m->menu.can_paste),
        item(undo_label(m), icons::Undo2, "Ctrl+Z", [m] { undo(m); }, false, !can_undo(m)),
        item("New folder", icons::FolderPlus, "Ctrl+Shift+N", [m] { new_folder(m); }),
        v ? item(here_bookmarked ? Str("Remove Bookmark") : Str("Add to Bookmarks"), icons::Bookmark, "",
                 [m, here_path] {
                   String target(here_path);
                   bookmark_toggle(m, target.str());
                 })
          : nullptr,
        separator(),
        item("Refresh", icons::RefreshCw, "F5", [m] { refresh(m); }),
        item(m->settings.show_hidden ? Str("Hide hidden files") : Str("Show hidden files"),
             m->settings.show_hidden ? icons::EyeOff : icons::Eye, "Ctrl+H",
             [m] { set_show_hidden(m, !m->settings.show_hidden); }));
  }
  Node* menu = ui.div(kMenuContentWide, items)
                   ->ref(content)
                   ->tab_index(-1)
                   ->role("menu")
                   ->data("slot", "context-menu-content")
                   ->data("state", "open")
                   ->on(EventType::KeyDown, keys)
                   ->on(EventType::Text, keys)
                   ->test_id("context-menu");
  V2 at = m->menu.pos;
  return ov::Portal(
      ui, {.slot = "context-menu-portal"},
      ov::layer_scope(ui, layer,
                      ui.c(ov::AnchoredContent,
                           ov::AnchoredProps{.virtual_anchor = true,
                                           .anchor_rect = {at.x, at.y, at.x, at.y},
                                           .side = SideRight,
                                           .align = ov::AnchoredAlign::Start,
                                           .side_offset = 2,
                                           .name = "context-menu"},
                           menu)));
}

// ---------------------------------------------------------------------------------------------
// Dialogs

constexpr Str kAlertContent =
    "fixed top-[50%] left-[50%] z-50 grid w-full max-w-[calc(100%-2rem)] translate-x-[-50%] translate-y-[-50%] gap-4 "
    "rounded-none border border-border bg-card p-6 text-sm shadow-lg duration-200 data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
    "data-[state=closed]:zoom-out-95 data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95 "
    "sm:max-w-lg";

inline Node* DeleteDialog(Ui& ui) {
  Model* m = use_model(ui, ChangedDialog);
  if (m->dialog.kind != DialogKind::ConfirmDelete || !m->dialog.paths.len) return nullptr;
  Ref<Element*> confirm = ui.use_ref<Element*>(nullptr);
  u32 n = m->dialog.paths.len;
  Str what = n == 1 ? ui.fmt("\"%.*s\"", (int)fs::path_name(m->dialog.paths[0].str()).len(),
                             fs::path_name(m->dialog.paths[0].str()).ptr)
                    : ui.fmt("these %u items", n);
  Str title = ui.use_id(), description = ui.use_id();
  auto cancel = [m] { close_dialog(m); };
  Node* box =
      ui.div(kAlertContent,
             ui.div(kDialogHeader,
                    ui.el(Tag::H2, kDialogTitle, "Delete permanently?")->attr("id", title)->data("slot", "alert-dialog-title"),
                    ui.el(Tag::P, kDialogDescription,
                          ui.fmt("%.*s will be deleted for good: it does not go to the trash.", (int)what.len(), what.ptr))
                        ->attr("id", description)
                        ->data("slot", "alert-dialog-description"))
                 ->data("slot", "alert-dialog-header"),
             ui.div(kDialogFooter, Button(ui, {.variant = ButtonVariant::Outline, .on_click = cancel}, "Cancel"),
                    Button(ui, {.variant = ButtonVariant::Destructive, .on_click = [m] { confirm_delete(m); }}, "Delete")
                        ->ref(confirm)
                        ->test_id("confirm-delete"))
                 ->data("slot", "alert-dialog-footer"))
          ->role("alertdialog")
          ->aria("labelledby", title)
          ->aria("describedby", description)
          ->data("slot", "alert-dialog-content")
          ->test_id("delete-dialog");
  return ui.c(ov::Modal,
              ov::ModalProps{.backdrop = kDialogOverlay,
                             .backdrop_slot = "alert-dialog-overlay",
                             .portal = {.slot = "alert-dialog-portal"},
                             .layer = {.on_pointer_down_outside = keep_for_side_buttons, .on_dismiss = cancel},
                             .focus = {.initial_focus = confirm}},
              box);
}

inline Node* PropertyRow(Ui& ui, Str label, Str value) {
  return ui.div("grid grid-cols-[7rem_1fr] gap-2 text-sm", ui.text("text-muted-foreground", label),
                ui.text("min-w-0 break-all", value));
}

inline Node* PropertiesDialog(Ui& ui) {
  Model* m = use_model(ui, ChangedDialog);
  if (m->dialog.kind != DialogKind::Properties) return nullptr;
  const PropertiesInfo& p = m->dialog.props;
  ArenaScope scope(scratch());
  Str name = fs::path_name(p.path.str());
  Str type = fs::system_type_name(name, p.folder);
  Str size;
  if (p.folder) {
    Str bytes = format_size(scratch(), p.bytes);
    size = ui.fmt("%.*s in %u files, %u folders%s", (int)bytes.len(), bytes.ptr, p.files, p.folders, p.counting ? "..." : "");
  } else if (p.entry.size < 1024) {
    size = ui.str(format_size(scratch(), p.entry.size));
  } else {
    Str bytes = format_size(scratch(), p.entry.size);
    Str count = format_count(scratch(), p.entry.size);
    size = ui.fmt("%.*s (%.*s bytes)", (int)bytes.len(), bytes.ptr, (int)count.len(), count.ptr);
  }
  String attrs;
  if (p.entry.flags & fs::EntryReadonly) attrs.append("read-only, ");
  if (p.entry.flags & fs::EntryHidden) attrs.append("hidden, ");
  if (p.entry.flags & fs::EntrySystem) attrs.append("system, ");
  if (p.entry.flags & fs::EntryLink) attrs.append("link, ");
  if (p.entry.flags & fs::EntryJunction) attrs.append("junction, ");
  if (p.entry.flags & fs::EntryOffline) attrs.append("online only, ");
  Str attr_text = attrs.len() > 2 ? ui.str(sub(attrs.str(), 0, attrs.len() - 2)) : Str("none");
  Str title = ui.use_id();
  auto close = [m] { close_dialog(m); };
  Node* box = ui.div(kDialogContent,
                     ui.div(kDialogHeader, ui.el(Tag::H2, kDialogTitle, name)->attr("id", title)->data("slot", "dialog-title"))
                         ->data("slot", "dialog-header"),
                     ui.div("grid gap-2", PropertyRow(ui, "Type", type), PropertyRow(ui, "Location", fs::path_parent(p.path.str())),
                            PropertyRow(ui, "Size", size),
                            p.folder && p.errors ? PropertyRow(ui, "Unreadable", ui.fmt("%u folders", p.errors)) : nullptr,
                            PropertyRow(ui, "Created", ui.str(format_time(scratch(), p.entry.created))),
                            PropertyRow(ui, "Modified", ui.str(format_time(scratch(), p.entry.modified))),
                            PropertyRow(ui, "Accessed", ui.str(format_time(scratch(), p.entry.accessed))),
                            PropertyRow(ui, "Attributes", attr_text)),
                     ui.div(kDialogFooter, Button(ui, {.on_click = close}, "Close"))->data("slot", "dialog-footer"))
                  ->role("dialog")
                  ->aria("labelledby", title)
                  ->data("slot", "dialog-content")
                  ->test_id("properties-dialog");
  return ui.c(ov::Modal,
              ov::ModalProps{.backdrop = kDialogOverlay,
                             .backdrop_slot = "dialog-overlay",
                             .portal = {.slot = "dialog-portal"},
                             .layer = {.on_pointer_down_outside = keep_for_side_buttons, .on_dismiss = close}},
              box);
}

// The first conflict waiting for an answer: the existing item and the one coming, and what to do.
inline Node* ConflictDialog(Ui& ui) {
  Model* m = use_model(ui, ChangedDialog);
  if (!m->conflicts.len) return nullptr;
  const ConflictPrompt& c = m->conflicts[0];
  StateHandle<bool> all = ui.use_state(false);
  ArenaScope scope(scratch());
  Str name = fs::path_name(c.target.str());
  auto side = [&](Str label, const fs::Entry& e, Str path) {
    Str size = e.is_dir() ? Str("folder") : ui.str(format_size(scratch(), e.size));
    Str folder = fs::path_name(fs::path_parent(path));
    return ui.div("flex min-w-0 flex-col gap-0.5 rounded-none border border-border p-3", ui.text("text-xs font-medium text-muted-foreground", label),
                  ui.text("truncate text-sm", folder)->attr("title", fs::path_parent(path)),
                  ui.text("text-xs text-muted-foreground tabular-nums",
                          ui.fmt("%.*s, modified %.*s", (int)size.len(), size.ptr, (int)format_time(scratch(), e.modified).len(),
                                 format_time(scratch(), e.modified).ptr)));
  };
  bool apply_all = all.get();
  auto answer = [m, all](fs::Resolution r) {
    bool a = all.get();
    all.set(false);
    resolve_conflict(m, r, a);
  };
  using R = fs::Resolution;
  u32 more = 0;
  for (u32 i = 1; i < m->conflicts.len; i++) more += m->conflicts[i].op_id == c.op_id;
  Str title = ui.use_id();
  Node* box =
      c.changed_copy ?
      ui.div(kAlertContent,
             ui.div(kDialogHeader,
                    ui.el(Tag::H2, kDialogTitle, ui.fmt("\"%.*s\" has changed", (int)name.len(), name.ptr))->attr("id", title),
                    ui.el(Tag::P, kDialogDescription, "This folder changed after it was copied. Move it and its edits to the trash?")),
             ui.div(kDialogFooter,
                    Button(ui, {.on_click = [m] { resolve_conflict(m, fs::Resolution::Skip, false); }}, "Keep folder")
                        ->test_id("conflict-skip"),
                    Button(ui, {.variant = ButtonVariant::Outline,
                                .on_click = [m] { resolve_conflict(m, fs::Resolution::Replace, false); }}, "Move to trash")
                        ->test_id("conflict-replace"))) :
      ui.div(kAlertContent,
             ui.div(kDialogHeader,
                    ui.el(Tag::H2, kDialogTitle, ui.fmt("\"%.*s\" exists already", (int)name.len(), name.ptr))->attr("id", title),
                    ui.el(Tag::P, kDialogDescription, "Replace the item in the destination, skip this one, or keep both?")),
             ui.div("grid grid-cols-2 gap-3", side("From", c.source_entry, c.source.str()),
                    side("Already in", c.target_entry, c.target.str())),
             ui.el(Tag::Label, "flex items-center gap-2 text-sm",
                   Checkbox(ui, {.checked = apply_all, .label = "Do this for all conflicts", .on_change = [all](bool on) { all.set(on); }}),
                   "Do this for all conflicts"),
             ui.div(kDialogFooter,
                    Button(ui, {.variant = ButtonVariant::Ghost, .on_click = [answer] { answer(R::Cancel); }}, "Cancel")
                        ->test_id("conflict-cancel"),
                    Button(ui, {.variant = ButtonVariant::Outline, .on_click = [answer] { answer(R::Skip); }}, "Skip")
                        ->test_id("conflict-skip"),
                    Button(ui, {.variant = ButtonVariant::Outline, .on_click = [answer] { answer(R::KeepBoth); }}, "Keep both")
                        ->test_id("conflict-keep"),
                    Button(ui, {.on_click = [answer] { answer(R::Replace); }}, "Replace")->test_id("conflict-replace")));
  box->role("alertdialog")->aria("labelledby", title)->test_id("conflict-dialog");
  (void)more;
  return ui.c(ov::Modal,
              ov::ModalProps{.backdrop = kDialogOverlay,
                             .backdrop_slot = "alert-dialog-overlay",
                             .portal = {.slot = "alert-dialog-portal"},
                             .layer = {.on_pointer_down_outside = keep_open,
                                       .on_focus_outside = keep_open,
                                       .on_interact_outside = keep_open,
                                       .on_dismiss = [m, all] {
                                         all.set(false);
                                         resolve_conflict(m, fs::Resolution::Cancel, false);
                                       }}},
              box);
}

// The theme dialog (the palette's Change theme): the theme picker, which previews the highlighted
// theme on the whole window. Enter or a click commits it to the settings and closes; Escape, or a
// click outside, puts the committed theme back and closes. The mode control applies at once. A
// commit and a mode change notify ChangedSettings, as a sort does; a preview notifies nothing.
inline Node* ThemeDialog(Ui& ui) {
  Model* m = use_model(ui, ChangedDialog);
  if (m->dialog.kind != DialogKind::Theme) return nullptr;
  Str title = ui.use_id();
  auto close = [m] { close_dialog(m); };
  Node* box = ui.div(kDialogContent,
                     ui.div(kDialogHeader, ui.el(Tag::H2, kDialogTitle, "Theme")->attr("id", title)->data("slot", "dialog-title"))
                         ->data("slot", "dialog-header"),
                     ThemePicker(ui, {.on_value_change =
                                          [m](const ThemeRow& row) {
                                            m->settings.theme = &row;
                                            notify(m, ChangedSettings);
                                            close_dialog(m);
                                          },
                                      .on_mode_change =
                                          [m](ThemeMode mode) {
                                            m->settings.mode = mode;
                                            notify(m, ChangedSettings);
                                          }}))
                  ->role("dialog")
                  ->aria("labelledby", title)
                  ->data("slot", "dialog-content")
                  ->test_id("theme-dialog");
  return ui.c(ov::Modal,
              ov::ModalProps{.backdrop = kDialogOverlay,
                             .backdrop_slot = "dialog-overlay",
                             .portal = {.slot = "dialog-portal"},
                             .layer = {.on_pointer_down_outside = keep_for_side_buttons, .on_dismiss = close}},
              box);
}

inline Node* Dialogs(Ui& ui) {
  Model* m = use_model(ui, ChangedDialog);
  if (m->conflicts.len) return ui.c(ConflictDialog)->key((u64)1);
  switch (m->dialog.kind) {
    case DialogKind::ConfirmDelete: return ui.c(DeleteDialog)->key((u64)2);
    case DialogKind::Properties: return ui.c(PropertiesDialog)->key((u64)3);
    case DialogKind::Theme: return ui.c(ThemeDialog)->key((u64)4);
    case DialogKind::None: break;
  }
  return nullptr;
}

}  // namespace files
