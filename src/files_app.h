#pragma once
// The files app: the root component. The model (model.h) holds the state; the components read it
// through the app context and render again on the model's notifications (use_model). The app
// (files.cpp) mounts it in a window; the tests mount it headlessly on a Screen.
//
//   +-------------------------------------------------------------------------+
//   | tabs (the title bar)                                      _  []  X      |
//   | sidebar  | Place / path / folder (address on a click)      [new folder] |
//   |  pinned  | back forward up  search       sort  grid list  preview       |
//   |  recent  | grid (grouped cards) or list (details)       | preview pane  |
//   |  drives  |                                              |  kind, name   |
//   |  folders |                                              |  properties   |
//   |          | operations in flight                         |  activity     |
//   |          | status bar                                                   |
//   +-------------------------------------------------------------------------+
//
// The window takes the theme of the settings (Blue unless one was chosen) with square corners: the
// app's root and its window's (kWindowRoot) set [--radius:0px], and the colors are the theme's rows.
// Breadcrumb chevrons list sibling folders (type to select, Enter to open). Newest first switches
// the current folder between Modified descending and Name ascending. Non-default orders use the
// directory's volume and native object ID when available; the exact-path fallback follows
// directory renames performed here, including descendants.
//
// Window shortcuts (a document listener): Ctrl+T new tab, Ctrl+W close it, Ctrl+Tab and
// Ctrl+Shift+Tab cycle, Ctrl+Shift+PageUp / PageDown move it, Ctrl+1..9 pick one, Alt+Left /
// Alt+Right / Alt+Up back, forward and up (and the mouse's back and forward buttons), F5 refresh,
// Ctrl+L / Alt+D / F4 the address field, Ctrl+F the filter, Ctrl+H hidden files, Ctrl+Shift+N a new
// folder, Ctrl+K / Ctrl+Shift+P the command palette (palette.h). While a modal layer is open (the
// palette, a dialog, a menu: Document::modal) the others wait, the mouse's buttons too.
// The list's own keys are in file_list.h (list_key), the grid's in file_grid.h (grid_key).
#include "file_grid.h"
#include "overlays.h"
#include "palette.h"

namespace files {

struct FilesAppProps {
  Model* m = nullptr;
  Runtime* rt = nullptr;
  platform::Window* window = nullptr;
  ListLink* link = nullptr;  // set to the file list (drops)
  bool operator==(const FilesAppProps&) const = default;
};

inline void window_key(Model* m, Document* doc, const PaletteProps& palette, Event& e) {
  using platform::Key;
  if (e.prevented || palette_key(m, palette, e) || doc->modal) return;
  bool ctrl = cmd_down(e.mods), shift = e.mods & platform::ModShift, alt = e.mods & platform::ModAlt;
  bool editing = is_text_control(doc->focus);
  if (ctrl && !alt && e.key == Key::T) {
    Tab* t = active_tab(m);
    String p(t ? tab_path(t) : Str());
    tab_open(m, p.str());
  } else if (ctrl && !alt && e.key == Key::W) {
    tab_close(m, m->active);
  } else if (ctrl && e.key == Key::Tab) {
    tab_cycle(m, shift ? -1 : 1);
  } else if (ctrl && shift && !alt && (e.key == Key::PageUp || e.key == Key::PageDown)) {
    u32 to = e.key == Key::PageUp ? (m->active ? m->active - 1 : 0) : m->active + 1;
    if (to < m->tabs.len) tab_move(m, m->active, to);
  } else if (ctrl && !alt && !shift && e.key >= Key::Num1 && e.key <= Key::Num9) {
    u32 i = (u32)e.key - (u32)Key::Num1;
    tab_activate(m, e.key == Key::Num9 ? (m->tabs.len ? m->tabs.len - 1 : 0) : i);
  } else if (alt && !ctrl && e.key == Key::Left && !editing) {
    go_back(m);
  } else if (alt && !ctrl && e.key == Key::Right && !editing) {
    go_forward(m);
  } else if (alt && !ctrl && e.key == Key::Up) {
    go_up(m);
  } else if (e.key == Key::F5 || (ctrl && !alt && e.key == Key::R)) {
    refresh(m);
  } else if ((ctrl && !alt && e.key == Key::L) || (alt && !ctrl && e.key == Key::D) || e.key == Key::F4) {
    address_start(m);
  } else if (ctrl && !alt && e.key == Key::F) {
    focus_filter(m);
  } else if (ctrl && !alt && e.key == Key::H) {
    set_show_hidden(m, !m->settings.show_hidden);
  } else if (ctrl && shift && !alt && e.key == Key::N) {
    new_folder(m);
  } else if (ctrl && !shift && !alt && e.key == Key::Z && !editing) {
    undo(m);
  } else if (!editing && !ctrl && !alt && e.key == Key::Backspace) {
    go_up(m);
  } else if (!ctrl && !alt && !shift && e.key == Key::Escape && m->status.len()) {
    clear_status(m);
  } else {
    return;
  }
  e.prevent_default();
}

constexpr Str kAppRoot =
    "flex h-screen flex-col overflow-hidden bg-background text-sm text-foreground select-none [--radius:0px]";

inline Node* FilesApp(Ui& ui, const FilesAppProps& p) {
  Model* m = p.m;
  Document* doc = ui.document();
  PaletteProps palette = use_palette(ui, m);
  ui.use_effect([m, doc, palette] {
    u32 keys =
        add_document_listener(doc, EventType::KeyDown, [m, doc, palette](Event& e) { window_key(m, doc, palette, e); });
    // Dismiss status bar messages on any subsequent click outside the status bar. Capture phase
    // runs before target click handlers so an error raised by the current click stays visible.
    u32 dismiss = add_document_listener(
        doc, EventType::PointerDown,
        [m](Event& e) {
          if (!m->status.len()) return;
          for (Element* el = e.target; el; el = el->parent)
            if (const Attr* a = find_attr(el, "data-testid"); a && a->value == "status-bar") return;
          clear_status(m);
        },
        true);
    // The mouse's back and forward buttons (on release, like browsers).
    u32 buttons = add_document_listener(doc, EventType::PointerUp, [m, doc, open = palette.open](Event& e) {
      if (e.prevented || open.get() || doc->modal) return;
      if (e.button == platform::MouseButton::X1) go_back(m);
      else if (e.button == platform::MouseButton::X2) go_forward(m);
      else return;
      e.prevent_default();
    });
    // The list has the keyboard at the start.
    focus_list(m);
    return [doc, keys, dismiss, buttons] {
      remove_document_listener(doc, keys);
      remove_document_listener(doc, dismiss);
      remove_document_listener(doc, buttons);
    };
  });
  return ui.provide(kAppCtx, AppCtx{p.m, p.rt, p.window, p.link},
                    ui.div(kAppRoot, ui.c(TabBar),
                           ui.div("flex min-h-0 flex-1", ui.c(Sidebar),
                                  ui.el(Tag::Main, "flex min-w-0 flex-1 flex-col bg-background", ui.c(Toolbar),
                                        ui.div("flex min-h-0 flex-1",
                                               ui.div("flex min-w-0 flex-1 flex-col", ui.c(FolderBody), ui.c(OpsPanel)),
                                               ui.c(PreviewPane)),
                                        ui.c(StatusBar))),
                           ui.c(ContextMenu), ui.c(Dialogs),
                           palette.open.get() ? ui.c(PaletteDialog, palette) : nullptr)
                        ->test_id("files-app"));
}

}  // namespace files
