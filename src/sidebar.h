#pragma once
// The sidebar, in sections: Pinned (the places: Home, Desktop, Documents...), Bookmarks (user-pinned
// folders), Recent (the folders the tab went through), Locations (drives with their used space),
// and Folders (a tree whose folders are listed each time they are expanded; the section starts
// collapsed). The tree shows every drive and 2,000 folders below them at most: a drive with 2,500
// subfolders shows 2,000, then "500 more folders".
#include "chrome.h"

namespace files {

constexpr Str kSideItem =
    "flex h-6 w-full min-w-0 shrink-0 cursor-default items-center gap-2 rounded-none px-2 text-left text-xs "
    "text-sidebar-foreground outline-none transition-colors hover:bg-primary-text/10 hover:text-primary-text "
    "focus-visible:ring-1 focus-visible:ring-ring data-[active]:bg-primary-text/10 data-[active]:font-medium "
    "data-[active]:text-primary-text [&_svg]:size-3.5 [&_svg]:shrink-0 [&_svg]:text-muted-foreground "
    "hover:[&_svg]:text-primary-text data-[active]:[&_svg]:text-primary-text";
constexpr Str kDriveItem =
    "group/drive flex w-full min-w-0 shrink-0 cursor-default flex-col gap-1 rounded-none px-2 py-1.5 text-left text-xs "
    "text-sidebar-foreground outline-none transition-colors hover:bg-primary-text/10 hover:text-primary-text "
    "focus-visible:ring-1 focus-visible:ring-ring data-[active]:bg-primary-text/10 data-[active]:font-medium "
    "data-[active]:text-primary-text [&_svg]:size-3.5 [&_svg]:shrink-0 [&_svg]:text-muted-foreground "
    "hover:[&_svg]:text-primary-text data-[active]:[&_svg]:text-primary-text";
constexpr Str kSideHeading = "flex h-6 items-center px-2 text-[11px] font-semibold text-muted-foreground";

inline Node* side_section(Ui& ui, Str title, Str label, Node* body) {
  return ui.div("flex flex-col gap-0.5", ui.div(kSideHeading, title), body)->role("group")->aria("label", label);
}

inline Node* Places(Ui& ui) {
  Model* m = use_model(ui, ChangedPlaces | ChangedNav | ChangedTabs);
  if (!m->places.len) return nullptr;
  FolderView* v = active_view(m);
  Str here = v ? v->path.str() : Str();
  return side_section(ui, "Pinned", "Places",
                      ui.map(m->places, [&](const Place& p) {
                        Str path = p.path.str();
                        Model* mm = m;
                        Node* n = ui.el(Tag::Button, kSideItem, ui.icon("", place_icon(p.kind)),
                                        ui.text("truncate", p.name.str()))
                                      ->tab_index(-1)
                                      ->key(path)
                                      ->on_click([mm, path] {
                                        String target(path);
                                        navigate(mm, target.str());
                                        focus_list(mm);
                                      })
                                      ->on_pointer_up([mm, path](Event& e) {
                                        if (e.button == platform::MouseButton::Middle) tab_open(mm, String(path).str(), false);
                                      });
                        if (same_path(path, here)) n->data("active", Str());
                        return n;
                      }));
}

// The folders the active tab came through, newest first, each once (not the one shown).
inline Node* Recent(Ui& ui) {
  Model* m = use_model(ui, ChangedNav | ChangedTabs);
  Tab* t = active_tab(m);
  if (!t || !t->back.len) return nullptr;
  Str here = tab_path(t);
  constexpr u32 kMax = 4;
  Str paths[kMax];
  u32 n = 0;
  for (u32 i = t->back.len; i-- > 0 && n < kMax;) {
    Str p = t->back[i].path.str();
    bool seen = same_path(p, here);
    for (u32 k = 0; k < n && !seen; k++) seen = same_path(paths[k], p);
    if (!seen && p.len()) paths[n++] = ui.str(p);
  }
  if (!n) return nullptr;
  Node** items = ui.alloc<Node*>(n);
  for (u32 i = 0; i < n; i++) {
    Str path = paths[i];
    Str name = fs::path_name(path);
    items[i] = ui.el(Tag::Button, kSideItem, ui.icon("", icons::Clock), ui.text("truncate", name.len() ? name : path))
                   ->tab_index(-1)
                   ->key(path)
                   ->attr("title", path)
                   ->on_click([m, path] {
                     String target(path);
                     navigate(m, target.str());
                     focus_list(m);
                   });
  }
  return side_section(ui, "Recent", "Recent", ui.div("flex flex-col gap-0.5", Slice<Node*>(items, n)));
}

inline Node* Drives(Ui& ui) {
  Model* m = use_model(ui, ChangedVolumes | ChangedNav | ChangedTabs);
  if (!m->volumes.len) return nullptr;
  FolderView* v = active_view(m);
  Str here = v ? v->path.str() : Str();
  return side_section(
      ui, "Locations", "Drives", ui.map(m->volumes, [&](const VolumeInfo& vol) {
        ArenaScope scope(scratch());
        Str path = vol.path.str();
        Str label = vol.label.len() ? ui.fmt("%.*s (%.*s)", (int)vol.label.len(), vol.label.c_str(),
                                              (int)min<usize>(path.len(), 2), path.ptr)
                                     : path;
        f64 used = vol.total ? clamp(1.0 - (f64)vol.free / (f64)vol.total, 0.0, 1.0) : 0.0;
        Str free = format_size(scratch(), vol.free);
        Model* mm = m;
        Node* header = ui.div("flex w-full min-w-0 items-center gap-2", ui.icon("", volume_icon(vol)),
                              ui.text("truncate", label));
        Node* fill = ui.div("h-full w-(--used) bg-primary data-[full]:bg-destructive")
                         ->var("--used", ui.fmt("%.1f%%", used * 100.0));
        if (used > 0.9) fill->data("full", Str());
        Node* bar = vol.total
                        ? ui.div("flex w-full min-w-0 items-center gap-2 pl-[22px]",
                                 ui.div("h-1 min-w-0 flex-1 overflow-hidden bg-muted "
                                        "group-hover/drive:bg-primary-text/20 group-data-[active]/drive:bg-primary-text/20",
                                        fill)
                                     ->role("meter")
                                     ->aria("label", "Used space")
                                     ->aria("valuemin", "0")
                                     ->aria("valuemax", "100")
                                     ->aria("valuenow", ui.fmt("%d", (int)(used * 100.0))),
                                 ui.text("shrink-0 text-[11px] leading-3.5 font-normal text-muted-foreground tabular-nums "
                                         "group-hover/drive:text-primary-text/80 group-data-[active]/drive:text-primary-text/80",
                                         ui.fmt("%.*s free", (int)free.len(), free.ptr)))
                        : nullptr;
        Node* item = ui.el(Tag::Button, kDriveItem, header, bar)
                         ->key(path)
                         ->aria("label", label)
                         ->tab_index(-1)
                         ->on_click([mm, path] {
                           String target(path);
                           navigate(mm, target.str());
                           focus_list(mm);
                         })
                         ->on_pointer_up([mm, path](Event& e) {
                           if (e.button == platform::MouseButton::Middle) tab_open(mm, String(path).str(), false);
                         });
        if (vol.total)
          item->aria("description", ui.fmt("%.*s free, %d%% used", (int)free.len(), free.ptr, (int)(used * 100.0)));
        if (same_path(path, here)) item->data("active", Str());
        return item;
      }));
}

// A line of the tree: a folder's row, or the row that stands for the subfolders the budget left out.
struct TreeLine {
  u32 node = 0;
  u32 more = 0;  // 0: node's row; else how many of node's subfolders are left out (shown after the others)
};

// The tree's lines, depth first: the node, then the subfolders of an expanded one while the budget
// lasts, each taking one row of it. Where it runs out, one line counts the subfolders left out: with
// 2,000 rows left, a folder with 2,500 subfolders shows 2,000 of them, then "500 more folders".
inline void tree_visible(const Model* m, u32 node, Array<TreeLine>* out, u32* budget) {
  out->push({node, 0});
  const TreeNode& t = m->tree[node];
  if (!t.expanded) return;
  u32 i = 0;
  for (; i < t.children.len && *budget; i++) {
    (*budget)--;
    tree_visible(m, t.children[i], out, budget);
  }
  if (i < t.children.len) out->push({node, t.children.len - i});
}

#ifdef IW_FILES_COUNT_CELLS
// The tree's rows rendered so far: the tests count what a navigation renders again.
inline u64 g_tree_row_renders = 0;
#endif

// A folder's row. Its props are scalars, so a render of the tree renders again only the rows that
// changed: going from one folder to another renders their two rows, not the 2,000 others.
struct TreeRowProps {
  Model* m = nullptr;
  u32 node = 0;
  u32 serial = 0;  // the folder the node holds (TreeNode::serial)
  u32 depth = 0;
  bool expanded = false;
  bool leaf = false;    // listed, with no subfolders: no chevron
  bool active = false;  // the active tab's folder
  u8 unused = 0;
  bool operator==(const TreeRowProps&) const = default;
};

constexpr u32 kTreeBasePadPx = 8;
constexpr u32 kTreeChevronPx = 16;  // size-4
constexpr u32 kTreeIndentPx = 12;
constexpr u32 kTreeChevronCenterX = kTreeBasePadPx + kTreeChevronPx / 2;  // 16 px from row left edge
constexpr u32 kTreeMaxGuides = 32;

constexpr Str kTreeRow =
    "relative flex h-6 w-full min-w-0 shrink-0 cursor-default items-center gap-1.5 rounded-none pr-2 pl-(--tree-pad) "
    "text-left text-xs text-sidebar-foreground outline-none transition-colors hover:bg-primary-text/10 "
    "hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring data-[active]:bg-primary-text/10 "
    "data-[active]:font-medium data-[active]:text-primary-text [&_svg]:size-3.5 [&_svg]:shrink-0 "
    "[&_svg]:text-muted-foreground hover:[&_svg]:text-primary-text data-[active]:[&_svg]:text-primary-text";

// Vertical guide lines aligned directly beneath each ancestor level's chevron center.
inline Slice<Node*> tree_guides(Ui& ui, u32 depth) {
  u32 count = min(depth, kTreeMaxGuides);
  if (!count) return {};
  Node** out = ui.alloc<Node*>(count);
  for (u32 lvl = 0; lvl < count; lvl++) {
    f32 left = (f32)(kTreeChevronCenterX + lvl * kTreeIndentPx) - 0.5f;
    out[lvl] = ui.el(Tag::Span, "pointer-events-none absolute inset-y-0 left-(--tree-guide) w-px bg-sidebar-border")
                   ->var("--tree-guide", ui.fmt("%.1fpx", left))
                   ->data("slot", "tree-guide")
                   ->data("level", ui.fmt("%u", lvl))
                   ->aria("hidden", "true");
  }
  return {out, count};
}

inline Node* TreeRow(Ui& ui, const TreeRowProps& p) {
  Model* m = p.m;
  if (p.node >= m->tree.len) return nullptr;
#ifdef IW_FILES_COUNT_CELLS
  g_tree_row_renders++;
#endif
  const TreeNode& t = m->tree[p.node];
  // A click may come after a listing dropped this folder, before the next render: its node is then
  // free, or another folder's (b deleted and c made: c in b's node). tree_toggle checks the serial.
  u64 id = p.node, serial = p.serial;
  Node* chevron = ui.el(Tag::Span,
                        "inline-flex size-4 shrink-0 items-center justify-center rounded-none text-muted-foreground "
                        "hover:bg-primary-text/10 hover:text-primary-text data-[leaf]:invisible [&_svg]:size-3.5 [&_svg]:transition-transform "
                        "data-[expanded]:[&_svg]:rotate-90",
                        ui.icon("", icons::ChevronRight))
                      ->aria("label", p.expanded ? Str("Collapse") : Str("Expand"))
                      ->on_click([m, id, serial](Event& e) {
                        e.stop_propagation();
                        tree_toggle(m, (u32)id, (u32)serial);
                      });
  if (p.expanded) chevron->data("expanded", Str());
  if (p.leaf) chevron->data("leaf", Str());
  Str path = ui.str(t.path.str());  // the click comes later: the row's copy, kept until it renders again
  Node* row = ui.el(Tag::Button, kTreeRow, chevron, ui.icon("", p.expanded ? icons::FolderOpen : icons::Folder),
                    ui.text("truncate", t.name.str()), tree_guides(ui, p.depth))
                  ->var("--tree-pad", ui.fmt("%upx", kTreeBasePadPx + p.depth * kTreeIndentPx))
                  ->tab_index(-1)
                  ->role("treeitem")
                  ->data("depth", ui.fmt("%u", p.depth))
                  ->on_click([m, path] {
                    String target(path);
                    navigate(m, target.str());
                    focus_list(m);
                  })
                  ->on_pointer_up([m, path](Event& e) {
                    if (e.button == platform::MouseButton::Middle) tab_open(m, String(path).str(), false);
                  })
                  ->on_double_click([m, id, serial] { tree_toggle(m, (u32)id, (u32)serial); });
  if (!p.leaf) row->aria("expanded", p.expanded ? Str("true") : Str("false"));
  if (p.active) row->data("active", Str());
  return row;
}

inline Node* FolderTree(Ui& ui) {
  Model* m = use_model(ui, ChangedTree | ChangedNav | ChangedTabs);
  Ref<Element*> tree_ref = ui.use_ref<Element*>(nullptr);
  Ref<u32> revealed_seq = ui.use_ref(0u);
  u32 reveal_seq = m->tree_open ? m->tree_reveal_seq : 0u;
  u32 active_serial = 0;

  Node* result = nullptr;
  if (m->tree.len) {
    Node* heading = ui.el(Tag::Button,
                          "flex h-6 w-full items-center gap-1 rounded-none px-2 text-left text-[11px] font-semibold text-muted-foreground "
                          "outline-none transition-colors hover:text-foreground focus-visible:ring-1 "
                          "focus-visible:ring-ring [&_svg]:size-3.5 [&_svg]:transition-transform "
                          "data-[expanded]:[&_svg]:rotate-90",
                          ui.text("flex-1", "Folders"), ui.icon("", icons::ChevronRight))
                        ->aria("expanded", m->tree_open ? Str("true") : Str("false"))
                        ->tab_index(-1)
                        ->on_click([m] { tree_set_open(m, !m->tree_open); });
    if (m->tree_open) heading->data("expanded", Str());
    if (!m->tree_open) {
      result = ui.div("flex flex-col gap-0.5", heading)->role("group")->aria("label", "Folders");
    } else {
      FolderView* v = active_view(m);
      Str here = v ? v->path.str() : Str();
      // Every root shows; the folders below them share 2,000 rows. A root with 2,500 subfolders
      // shows 2,000, then "500 more folders" (it opens the root, whose list shows them all), then
      // the next root.
      constexpr u32 kTreeBudget = 2000;
      u32 budget = kTreeBudget;
      Array<TreeLine> lines;  // a render's worth: freed at the end of it
      for (u32 i = 0; i < m->tree.len; i++)
        if (m->tree[i].parent < 0) tree_visible(m, i, &lines, &budget);
      Node** rows = ui.alloc<Node*>(max<u32>(lines.len, 1));
      for (u32 i = 0; i < lines.len; i++) {
        const TreeLine& l = lines[i];
        const TreeNode& t = m->tree[l.node];
        if (!l.more) {
          bool active = same_path(t.path.str(), here);
          if (active) active_serial = t.serial;
          rows[i] = ui.c(TreeRow, TreeRowProps{.m = m,
                                               .node = l.node,
                                               .serial = t.serial,
                                               .depth = t.depth,
                                               .expanded = t.expanded,
                                               .leaf = t.loaded && !t.children.len,
                                               .active = active})
                        ->key((u64)t.serial);
          continue;
        }
        Model* mm = m;
        Str path = ui.str(t.path.str());
        u32 more_depth = t.depth + 1;
        rows[i] = ui.el(Tag::Button, kTreeRow,
                        ui.el(Tag::Span, "inline-flex size-4 shrink-0 items-center justify-center text-muted-foreground",
                              ui.icon("", icons::Ellipsis)),
                        ui.text("truncate", ui.fmt("%u more folder%s", l.more, l.more == 1 ? "" : "s")),
                        tree_guides(ui, more_depth))
                      ->var("--tree-pad", ui.fmt("%upx", kTreeBasePadPx + more_depth * kTreeIndentPx))
                      ->tab_index(-1)
                      ->role("treeitem")
                      ->data("depth", ui.fmt("%u", more_depth))
                      ->on_click([mm, path] {
                        String target(path);
                        navigate(mm, target.str());
                        focus_list(mm);
                      })
                      ->key(((u64)1 << 32) | t.serial);
      }
      result = ui.div("flex flex-col gap-0.5", heading,
                      ui.div("flex flex-col", Slice<Node*>(rows, lines.len))
                          ->role("tree")
                          ->aria("label", "Folders")
                          ->ref(tree_ref))
                   ->role("group")
                   ->aria("label", "Folders");
    }
  }

  ui.use_layout_effect(
      [tree_ref, revealed_seq, reveal_seq, active_serial] {
        if (!active_serial || !reveal_seq || revealed_seq.get() == reveal_seq) return;
        Element* container = tree_ref.get();
        if (!container) return;
        for (Element* el = container->first; el; el = el->next) {
          if (find_attr(el, "data-active")) {
            scroll_into_view(el);
            revealed_seq.get() = reveal_seq;
            break;
          }
        }
      },
      reveal_seq, active_serial);
  return result;
}

inline Node* Bookmarks(Ui& ui) {
  Model* m = use_model(ui, ChangedBookmarks | ChangedNav | ChangedTabs);
  if (!m->bookmarks.len) return nullptr;
  FolderView* v = active_view(m);
  Str here = v ? v->path.str() : Str();
  return side_section(
      ui, "Bookmarks", "Bookmarks",
      ui.map(m->bookmarks, [&](const String& bm) {
        Str path = ui.str(bm.str());
        Str name = fs::path_name(path);
        Str label = name.len() ? name : path;
        Model* mm = m;
        Node* n = ui.el(Tag::Button, kSideItem, ui.icon("", icons::Bookmark), ui.text("truncate", label))
                      ->tab_index(-1)
                      ->key(path)
                      ->attr("title", path)
                      ->on_click([mm, path] {
                        String target(path);
                        navigate(mm, target.str());
                        focus_list(mm);
                      })
                      ->on_pointer_up([mm, path](Event& e) {
                        if (e.button == platform::MouseButton::Middle) tab_open(mm, String(path).str(), false);
                      })
                      ->on(EventType::ContextMenu,
                           [mm, path](Event& e) {
                             e.prevent_default();
                             e.stop_propagation();
                             String target(path);
                             menu_open_bookmark(mm, e.pos, target.str());
                           })
                      ->on_key_down([mm, path](Event& e) {
                        bool shift = e.mods & platform::ModShift;
                        if (e.prevented || !(e.key == platform::Key::Menu || (e.key == platform::Key::F10 && shift)))
                          return;
                        e.prevent_default();
                        Rect box = element_box(e.current, nullptr).border;
                        String target(path);
                        menu_open_bookmark(mm, {box.x0 + 12, box.y1}, target.str());
                      });
        if (same_path(path, here)) n->data("active", Str());
        return n;
      }));
}

inline Node* Sidebar(Ui& ui) {
  Model* m = use_model(ui, ChangedSettings);
  return ui.el(Tag::Aside,
               "flex w-36 shrink-0 flex-col gap-2.5 overflow-x-hidden overflow-y-auto border-r border-sidebar-border "
               "bg-sidebar px-1.5 py-2 text-sidebar-foreground sm:w-40 md:w-(--sidebar-w) md:px-2",
               ui.c(Places), ui.c(Bookmarks), ui.c(Recent), ui.c(Drives), ui.c(FolderTree))
      ->var("--sidebar-w", ui.fmt("%dpx", (int)m->settings.sidebar))
      ->aria("label", "Sidebar");
}

}  // namespace files
