#pragma once
// The files app's state, as plain structs the UI reads and headless tests drive: tabs, each with
// its navigation history and the folder it shows; a folder's listing, sorted and filtered, with
// its selection, cursor and scroll position, kept up to date by its watcher; file operations in
// flight with their progress and conflicts; the dialogs they ask for; the sidebar's places,
// volumes and folder tree; and the settings that persist.
//
// Data flow: the UI calls the model's functions from its handlers (navigate, select, sort, filter,
// start operations); the file system layer (platform/fs.h) answers on the UI thread with listing
// batches, changes and operation results, which the model applies. Every change ends with
// notify(bits): components subscribed to those bits render again (use_model in ui.h), the rest of
// the tree is not touched. Nothing here knows about elements, so the tests run it without a window.
//
// Rows: a folder view keeps the entries of its listing (pointers into the listing's memory, plus
// copies of the entries its watcher reported) sorted in `items`, with a mark byte per item
// (selected, cut). `view` lists the items that show (hidden files and the filter applied), in
// order: row r of the list is items[view[r]]. Selection marks stay on items the filter hides, but
// what operations act on and the status bar counts are the selected rows that show.
//
// Costs: a 100k entry folder is about 1.3 MB of row bookkeeping on top of the listing's entries;
// the listing is sorted as its batches arrive (fs::sort), a filter keystroke scans the names once
// (only the rows of the previous filter when the text grew), a watcher change is a binary search
// and a move of the arrays. Scrolling and moving the selection allocate nothing.
#include "base/base.h"
#include "platform/fs.h"
#include "platform/platform.h"
#include "ui/runtime.h"  // the settings' theme and mode (ui::ThemeRow, ui::ThemeMode)

namespace files {

using namespace iw;
using iw::Rect;  // Disambiguate from macOS MacTypes.h global ::Rect in unity test builds.

constexpr u32 kNoRow = 0xFFFFFFFF;

// What changed: components re-render on the bits they subscribed to.
enum Changed : u32 {
  ChangedTabs = 1u << 0,       // the tab list, the active tab, a tab's title
  ChangedNav = 1u << 1,        // a tab's folder or history (path bar, back and forward)
  ChangedRows = 1u << 2,       // a view's rows: listing batches, sorting, filtering, watcher changes
  ChangedSelection = 1u << 3,  // selection and cursor
  ChangedScroll = 1u << 4,     // the model asks the list to scroll (scroll_seq)
  ChangedPlaces = 1u << 5,
  ChangedVolumes = 1u << 6,
  ChangedTree = 1u << 7,
  ChangedOps = 1u << 8,        // operations and their progress
  ChangedDialog = 1u << 9,
  ChangedEdit = 1u << 10,      // the address field, the filter, an inline rename
  ChangedSettings = 1u << 11,  // columns, sort, hidden files, theme and mode
  ChangedStatus = 1u << 12,    // the status message
  ChangedMenu = 1u << 13,      // the context menu
  ChangedFocus = 1u << 14,     // the list or the filter should take the keyboard focus
  ChangedTabOrder = 1u << 15,  // the tabs' order only (a move): the views and their rows are as they were
  ChangedBookmarks = 1u << 16, // the sidebar's bookmarks
  ChangedAll = 0xFFFFFFFFu,
};

// What the model needs from the world outside the file system layer: the platform's in the app,
// fakes in tests.
struct Host {
  // Runs task on the UI thread soon (platform::post).
  Fn<void(Fn<void()>)> post;
  // The clock (time_ns).
  Fn<u64()> now;
  // Runs task once on the UI thread about delay_ns from now (the window's timers). Unset: the
  // settings are saved only by persist_now.
  Fn<void(u64 delay_ns, Fn<void()> task)> post_after;
  // Opens a file with its default app (no waiting). False: nothing could be started.
  Fn<bool(Str path)> open;
  // The clipboard's file list: written for copy and cut (cut: the paste moves), read for paste
  // (cut: the files were cut, here or in a file manager).
  Fn<bool(Slice<const Str> paths, bool cut)> clipboard_write;
  Fn<bool(Arena& a, Slice<const Str>* paths, bool* cut)> clipboard_read;
  // Whether the clipboard offers files (Paste enabled), without reading them.
  Fn<bool()> clipboard_has_files;
  // A number that changes whenever the clipboard does, in any app.
  Fn<u64()> clipboard_change_count;
  // Cut files were pasted and moved: the app that cut them stops showing them cut, and the
  // clipboard empties if it is still at change_count (read before the paste).
  Fn<void(u64 change_count)> clipboard_cut_pasted;
  // Plain text to the clipboard (copy path).
  Fn<bool(Str text)> clipboard_text;
  // Drags paths out of the window (the pressed button carries it); once it ends the host calls
  // drag_done with what the target did. Called outside event dispatch (from a posted task).
  // False: no drag started (no drag_done).
  Fn<bool(Slice<const Str> paths)> drag_files;
};
// The platform's services: platform::post, time_ns, open_url with a file URI, the clipboard's file
// list with its cut or copy effect (Windows: the shell's Preferred DropEffect, so Explorer moves
// what was cut here and the app moves what Explorer cut; X11: gnome-copied-files). drag_files is
// the window's (platform_drag in files.cpp, set once the window exists).
Host platform_host();

// Columns of the details view.
enum class Column : u8 { Name, Modified, Type, Size, Count };

// Column width limits (logical px): one set for the table's columns, dragging, and saved settings.
constexpr f32 kColumnMin[(u32)Column::Count] = {120, 60, 60, 50};
constexpr f32 kColumnMax = 1200;
inline f32 column_width(Column c, f32 w) { return clamp(w, kColumnMin[(u32)c], kColumnMax); }
// The details view's row height (logical px; Model::row_h).
constexpr f32 kRowH = 24;

// How the folder shows: cards grouped by recency or kind, or the details list.
enum class ViewMode : u8 { List, Grid };

// The grid's groups under a Type sort, in their order: its rows are these groups one after the
// other (by extension within each), the list's stay in extension order.
enum class KindGroup : u8 { Folders, Documents, Images, Archives, Other };
KindGroup kind_group(const fs::Entry* e);

struct FolderSort {
  String key;  // volume-qualified native ID, or the exact absolute folder spelling when unavailable
  fs::SortOptions order;
  u64 sequence = 0;  // Model::sort_sequence of the choice (0: loaded from settings, older than any rename)
};

struct PendingSort {
  u64 sequence = 0;
  Array<String> newer_keys;  // later choices made before this listing could identify its folder
};

struct MovedSort {
  String path;  // only a new listing at the confirmed destination can supply this choice's identity
  fs::SortOptions order;
  PendingSort pending;
};

// The theme when the settings name none, or one this build lacks ("theme=bleu").
constexpr Str kDefaultTheme = "blue";
constexpr f32 kDefaultSidebar = 188;
constexpr f32 kLegacyDefaultSidebar = 232;

struct Settings {
  bool show_hidden = false;
  f32 widths[(u32)Column::Count] = {320, 150, 160, 90};  // logical px (Name: its minimum, it fills)
  f32 sidebar = kDefaultSidebar;
  bool sidebar_custom = false;  // true when explicitly resized (preserves user's width on upgrade)
  ViewMode view = ViewMode::List;
  bool preview = false;  // the preview pane beside the items
  // The window's look, chosen in the theme dialog: a theme saved by its id ("theme=graphite-lime"),
  // and the mode ("mode=dark").
  const ui::ThemeRow* theme = ui::theme_find(kDefaultTheme);
  ui::ThemeMode mode = ui::ThemeMode::System;
};

// Mark bits of an item.
enum Mark : u8 {
  MarkSelected = 1,
  MarkCut = 2,  // cut to the clipboard: only the file icon fades
};

enum class Phase : u8 { Listing, Done, Failed };

struct Selection {
  u32 count = 0;  // selected rows that show
  u32 folders = 0;
  u64 bytes = 0;  // their files' sizes
};

enum class RestoreViewport : u8 { Saved, FollowCursor, Manual };

// What a history entry brings back once the folder is listed again.
struct Restore {
  bool active = false;
  RestoreViewport viewport = RestoreViewport::Saved;
  u32 follow_seq = 0;  // the latest FollowCursor request; a scroll before its layout pass can supersede it
  f32 scroll = -1;  // no saved offset (Up or a file address): reveal the named row
  String cursor;    // the cursor row's name
  String selected;  // selected names, each followed by a 0 byte
};

struct Tab;
struct Model;
struct PlacesJob;

// One folder as a tab shows it.
struct FolderView {
  Model* m = nullptr;
  Tab* tab = nullptr;
  u32 id = 0;           // unique per view (row keys, scroll requests)
  String path;          // absolute, native separators
  fs::SortOptions sort;
  char native_sort_key[3 + 3 * 16 + 1] = {};  // "id:" + three hexadecimal u64s; never an absolute path
  String renamed_sort_path;  // fallback spelling if a confirmed rename moved this listing's folder
  bool sort_ready = false;
  PendingSort pending_sort;
  Str sort_key() const {
    if (native_sort_key[0]) return Str(native_sort_key, sizeof native_sort_key - 1);
    return renamed_sort_path.len() ? renamed_sort_path.str() : path.str();
  }
  fs::Listing* listing = nullptr;
  Phase phase = Phase::Listing;
  fs::Error error = fs::Error::None;
  u32 os_error = 0;
  bool refresh = false;  // lists a folder the tab shows again: replaces the old view once done
  bool climb = false;    // goes up from a folder gone: not found, it goes up again
  bool gone = false;     // its watch saw the folder deleted: it goes onto no history stack
  bool refresh_skipped = false;  // a Rescan or a move came while a navigation listed: if it fails, list again
  bool clears_filter = false;  // a navigation: the filter clears when it shows (kept if it fails)
  u64 t_start = 0, t_first = 0, t_done = 0;  // time_ns: list(), the first batch, the end
  u32 batches = 0;

  Arena extra{};                           // entries the watcher reported, with their names
  usize extra_limit = 0;                   // its bound (on_change), once past the floor; 0: not known yet
  Array<const fs::Entry*> items;           // every entry, in the sort order
  Array<u8> marks;                         // Mark bits, parallel to items
  Array<u32> view;                         // the rows: indices into items, in order
  HashMap<Str, const fs::Entry*> by_name;  // built with the first watcher change
  bool by_name_ready = false;
  // The rows whose entry a watcher change replaced (a file saved over one shown, a write), each
  // with replaced_seq as it was then: the palette tells the replaced file from the one it was
  // chosen for, also on volumes without file ids.
  HashMap<const fs::Entry*, u32> replaced;
  u32 replaced_seq = 0;
  String filter_applied;                   // the folded filter `view` was built with
  bool fuzzy_applied = false;
  u32 substring_rows = 0;                  // rows from view[0] that contain the filter (the rest: fuzzy)
  u32 unfiltered = 0;                      // rows without the filter (hidden files left out)
  // The listing's names folded the way the filter compares (fold_text), each once: built at the
  // first filter keystroke and extended as batches come. Entry i of the listing (list_entries) has
  // fold_buf[fold_at[i], fold_at[i + 1]); entries the watcher reported are folded when tested.
  Array<char> fold_buf;
  Array<u32> fold_at;

  // The cursor (focused row) and the anchor of Shift ranges, as entries (they survive sorting,
  // filtering and changes) and as rows (kNoRow: none), kept in step by the model.
  const fs::Entry* cursor_entry = nullptr;
  const fs::Entry* anchor_entry = nullptr;
  u32 cursor = kNoRow, anchor = kNoRow;
  Selection selection;
  // What a selection change needs to walk only the rows it changes (summarize counts them again
  // once the rows change): the items selected, shown or not, all within items [sel_lo, sel_hi);
  // and the rows sel_r0 to sel_r1 when the selected items are exactly those rows (else kNoRow).
  u32 sel_items = 0, sel_lo = 0, sel_hi = 0;
  u32 sel_r0 = kNoRow, sel_r1 = kNoRow;

  // Scrolling: the list reports the user's scrolling in scroll_y; the model changes it to keep the
  // cursor in view, to restore a position, or to keep the rows in view in place when others come
  // and go above them, and then bumps scroll_seq so the list applies it.
  f32 scroll_y = 0;
  u32 scroll_seq = 0;

  Restore restore;
  // Select this name once it shows up (a new folder, a renamed or pasted item); rename: start an
  // inline rename of it too.
  String pending_name;
  bool pending_rename = false;
  // An item placed over one of its name: its file id (0: none, or unknown). The watcher may report
  // the item replaced gone in a batch of its own (#7): a row of the name with another id is that
  // one, selected meanwhile (pending_replaced, only compared), and the next entry of the name gets
  // selected once it shows.
  u64 pending_id = 0;
  const fs::Entry* pending_replaced = nullptr;

  // Type-to-select.
  String typed;
  u64 typed_at = 0;

  u32 count() const { return view.len; }
  const fs::Entry* row(u32 r) const { return items[view[r]]; }
  u8 row_marks(u32 r) const { return marks[view[r]]; }
  bool selected(u32 r) const { return (marks[view[r]] & MarkSelected) != 0; }
};

struct HistoryEntry {
  String path;
  f32 scroll = 0;
  String cursor;
  String selected;  // names, each followed by a 0 byte
  u32 from_view = 0;  // the id of the shown view Back or Forward saved it from (else 0)
};

struct Tab {
  u32 id = 0;
  FolderView* view = nullptr;     // what the tab shows
  FolderView* pending = nullptr;  // a navigation being listed: replaces view at its first batch
  bool pending_back = false;      // pending came from back or forward (no new history entry)
  Array<HistoryEntry> back, forward;
};

struct QueuedOp;

// A file operation waiting, in flight, or finished (the panel shows a failed result until dismissed).
struct OpRecord {
  u32 id = 0;
  fs::Op* op = nullptr;  // null while waiting or once done
  QueuedOp* queued = nullptr;
  u32 waiting_for = 0;
  Array<String> destination_scopes;
  ~OpRecord();
  fs::OpKind kind = fs::OpKind::Copy;
  String title;          // "Copying 3 items to Documents"
  String current;        // the source being worked on
  u64 bytes_done = 0, bytes_total = 0;
  u32 items_done = 0, items_total = 0;
  bool scanning = false;
  bool done = false;
  bool cancelled = false;
  fs::Error error = fs::Error::None;
  String error_path;
  u32 completed = 0, skipped = 0, failed = 0;
  u64 started_at = 0, finished_at = 0;
  // Model::sort_sequence when it started: a rename leaves the sort choices picked at its new path
  // since then (rename_sort_root).
  u64 sort_sequence = 0;
  String target_dir;     // Copy, Move: where the items go (they get selected there)
  Array<String> sources;
  String target;         // CreateFolder: the folder; Rename: the new name
  fs::Resolution conflicts = fs::Resolution::Ask;
  bool conflicted = false;
  bool undoing = false;  // the operation undoes another one (it is not undone itself)
  bool no_undo = false;  // nothing to undo (a drag's sources trashed once another app copied them)
  // A paste of cut files: once moved, the clipboard hears of it (Host::clipboard_cut_pasted), and
  // while nothing was cut or copied since (Model::cut_gen) they are no longer shown as cut.
  bool cut_paste = false;
  u64 clip_seq = 0;
  u32 cut_gen = 0;
};

// An operation that can be undone (Ctrl+Z): the items it made or moved, and where they were.
struct UndoLeaf {
  String root, source;
  fs::Entry entry;
  Array<u64> folders;
};

struct UndoEntry {
  fs::OpKind kind = fs::OpKind::Copy;  // what was done
  u32 op = 0;                     // the OpRecord::id of the operation that did it
  OpRecord* in_flight = nullptr;  // stays in history order, unavailable until its undo finishes
  Array<String> from;  // Move, Rename, Trash: the original paths
  Array<String> to;    // where they are now: Move, Copy, CreateFolder, Rename: the new paths; Trash: trashed
  // Move, Copy, CreateFolder, Rename: each item as placed (fs::OpPlaced::entry). Undo leaves an item
  // that changed since (replaced, written, a folder with entries added) where it is.
  Array<fs::Entry> expect;
  Array<UndoLeaf> leaves;
};

// A target in the way of an operation that asks (Resolution::Ask).
struct ConflictPrompt {
  bool changed_copy = false;
  u32 op_id = 0;
  String source, target;
  fs::Entry source_entry, target_entry;  // sizes and times (their names are not kept)
};

enum class DialogKind : u8 { None, ConfirmDelete, Properties, Theme };

struct PropertiesInfo {
  String path;
  fs::Entry entry;  // its name is not kept
  bool folder = false;
  // Folders: their contents, counted by listing every subfolder on workers (links not followed).
  bool counting = false;
  u64 bytes = 0;
  u32 files = 0, folders = 0;
  u32 errors = 0;  // subfolders that could not be listed
};

// A listing of the properties' count in flight.
struct CountListing {
  fs::Listing* listing = nullptr;
  String dir;
};

struct Dialog {
  DialogKind kind = DialogKind::None;
  Array<String> paths;   // ConfirmDelete: what goes for good
  PropertiesInfo props;  // Properties
};

struct Place {
  fs::PlaceKind kind = fs::PlaceKind::Home;
  String name, path;
};

struct VolumeInfo {
  String path, label, fs;
  u64 total = 0, free = 0;
  fs::VolumeKind kind = fs::VolumeKind::Unknown;
  u8 flags = 0;
};

// A folder in the sidebar's tree: its subfolders are listed each time it is expanded (the rows it
// had stay until the listing is done).
struct TreeNode {
  String path, name;
  i32 parent = -1;  // -1: a root (a volume); a free node (Model::tree_free) keeps one, never -1
  u32 depth = 0;
  u32 serial = 0;  // the folder it holds, a new value for each (its row's key, memo and toggle): 0 when free
  bool expanded = false;
  bool loaded = false;
  bool loading = false;
  fs::Listing* listing = nullptr;
  Array<u32> children;  // node indices, in name order
};

// The text of an inline rename (F2) or of the address field.
struct Edit {
  bool active = false;
  String text;
  String original;  // the name being renamed, the path shown
  u32 view_id = 0;  // rename: the view whose cursor row it renames
};

// The context menu: where it opened, and whether over a tab (its id), a sidebar bookmark, a row or
// the folder's background.
struct MenuState {
  bool open = false;
  V2 pos;
  bool on_row = false;
  u32 tab_id = 0;  // 0: not over a tab
  String bookmark_path;  // non-empty: over a sidebar bookmark
  bool can_paste = false;  // the clipboard offered files when it opened
};

struct Subscriber {
  u32 id = 0;
  u32 bits = 0;
  Fn<void()> fn;
};

struct SaveJob;

// The saves while the app runs (persist_start): about a second after the last change to the
// settings, one save at a time on a worker.
struct Persist {
  String settings_file;  // empty: no settings file
  // Where the window is, for the settings (SavedState's fields): the app updates them on close
  // and when the session ends.
  i32 window[4] = {0, 0, 0, 0};
  bool window_valid = false;
  bool maximized = false;
  i32 size[2] = {0, 0};
  String folder;   // the last folder shown, saved once no tab shows one (after model_shutdown)
  String written;  // the settings' text as last written (or loaded): the same text is not written again
  String error;    // the status line a failed save showed, cleared by the next good save
  u64 due = 0;     // host.now time of the next save: each change moves it
  bool armed = false;    // a post_after task is pending
  bool again = false;    // a change came while the save ran: one more save when it ends
  bool started = false;
  SaveJob* job = nullptr;  // the save on its worker
};

struct Model {
  Host host;
  Settings settings;
  Persist persist;
  Array<FolderSort> folder_sorts;
  Array<String> bookmarks;
  Array<MovedSort> moved_sorts;
  u64 sort_sequence = 0;
  Array<FolderView*> closing_sorts;  // closed before a user choice received its listing identity
  Array<Tab*> tabs;
  u32 active = 0;
  u32 next_id = 1;
  // Set by the capture fixtures (--screenshot), which never touch the file system: a sibling folder
  // popup offers fixture_folders (sorted, folders first) instead of listing the parent folder.
  bool fixture = false;
  Slice<const fs::Entry* const> fixture_folders;

  // The list's geometry, from the UI: rows are row_h tall in a viewport list_h tall.
  f32 row_h = kRowH;
  f32 list_h = 600;
  // Bumped by notify: the rows the list shows (rows, sorting, settings, the tab) and their marks
  // (selection, cursor, cut). The list's row versions: it renders rows again only when they change.
  u32 rows_seq = 0;
  u32 marks_seq = 0;

  // The filter the active tab's view applies.
  String filter;
  bool fuzzy = true;

  Edit address;  // the path bar as a text field
  Edit rename;   // an inline rename of a row
  MenuState menu;
  // Focus requests to the UI (ChangedFocus): the list takes the focus when an edit ends, the
  // filter on Ctrl+F.
  u32 focus_list_seq = 0;
  u32 focus_filter_seq = 0;

  Array<OpRecord*> ops;
  Array<ConflictPrompt> conflicts;
  Dialog dialog;
  // The properties dialog's count: folders still to list, and the listings running (a few at a
  // time, so a large tree holds little memory).
  Array<String> count_queue;
  Array<CountListing> count_running;

  Array<Place> places;
  bool places_ready = false;
  PlacesJob* places_job = nullptr;  // reading the places
  Array<VolumeInfo> volumes;
  bool volumes_ready = false;
  fs::VolumeWatch* volume_watch = nullptr;
  Array<TreeNode> tree;
  Array<u32> tree_free;  // the nodes of folders gone from the tree, for new ones
  u32 tree_serial = 0;   // the last TreeNode::serial given
  bool tree_open = false;
  String tree_sync_path;      // target folder whose ancestor chain is expanding in the tree
  u32 tree_sync_relisted = 0; // serial of a cached ancestor refreshed once during sync
  u32 tree_reveal_seq = 0;    // bumps on open/navigation/tab switch so the active row scrolls into view

  Array<String> cut_paths;  // file icons stay faded until pasted or the clipboard changes
  u64 cut_seq = 0;          // the clipboard's change count once they were cut
  u32 cut_gen = 0;          // counts cuts and copies: a paste started before the last one leaves it be
  bool cut_reduced = false; // cut_paths is the remaining payload for cut_seq, even when empty
  Array<UndoEntry> undo;    // the last operations, newest last (at most kUndoMax)
  // A drag out of the list (drag_out): its paths, while the drag runs, and where it started (a drop
  // into the same folder does nothing).
  Array<String> dragging;
  bool drag_pending = false;  // posted, not started yet
  bool drop_own = false;      // it was dropped on this app (which moved the items itself)
  // The folder row a drag hovers (drop_over): drawn as an open folder; kNoRow: the folder itself.
  u32 drop_row = 0xFFFFFFFFu;
  u32 drop_view = 0;

  String status;  // the last error or notice ("Cannot open X: access denied")
  u64 status_seq = 0;
  bool status_error = false;
  bool clipboard_notice = false;  // a successful clipboard write, superseded by the next file operation

  Array<Subscriber> subs;
  u32 next_sub = 1;
  bool shut = false;

  Model() = default;
  Model(const Model&) = delete;
  Model& operator=(const Model&) = delete;
  ~Model();
};

// ---------------------------------------------------------------------------------------------
// Lifetime and notifications

void model_init(Model* m, const Host& host, const Settings& s = {});
// Closes every listing, watcher and tree listing and cancels the operations (their on_done still
// comes: pump until fs::idle() before exiting).
void model_shutdown(Model* m);
// fn runs whenever notify gets one of bits. Returns the id for unsubscribe.
u32 subscribe(Model* m, u32 bits, Fn<void()> fn);
void unsubscribe(Model* m, u32 id);
void notify(Model* m, u32 bits);
// A status message (error: shown in red) until the next one.
void set_status(Model* m, Str text, bool error);
void clear_status(Model* m);

// ---------------------------------------------------------------------------------------------
// Tabs and navigation

Tab* active_tab(Model* m);
FolderView* active_view(Model* m);
fs::SortOptions active_sort(Model* m);
bool same_path(Str a, Str b);
// Anchor a relative launch argument to this process's working directory before storing it.
Str absolute_folder_path(Arena& a, Str path);
Tab* find_tab(Model* m, u32 id);
// For code that keeps tab ids across event pumps (files --bench): what tab id shows (Listing: also
// while a navigation lists), and a switch to whichever of tabs a_id and b_id is not active (false,
// nothing done: one of them closed).
enum class TabState : u8 { Gone, Listing, Listed, Failed };
TabState tab_state(Model* m, u32 id);
bool tab_switch_pair(Model* m, u32 a_id, u32 b_id);

// The benchmark's tab switches (files --bench): a second tab on the active folder's parent, both
// listed, then switches back and forth, a frame each, each sample the switch and its frame (ms by
// loop.now). The loop is the window's (the tests drive it with their own clock and pump).
struct TabBenchLoop {
  Fn<bool()> alive;  // pumps the events; false: the window closed
  Fn<void()> frame;  // runs a frame
  Fn<void()> idle;   // nothing to do yet (waits a little)
  Fn<u64()> now;     // wall ns, cheap: each sample is the time between two reads
  Fn<bool()> check;  // optional, after the first frame and each switch's: false stops the run there
                     // (Invalid), before that switch's sample
};
// How long the switches run: at least `switches` samples AND at least min_ns of them by loop.now
// (from the unsampled warm-up switch's loop.check, where the bench's CPU windows start), so a fast
// machine still fills two of the bench's 500 ms CPU windows (#386), and an even count: the run ends
// after an out-and-back pair, back on the first tab. timeout_ns bounds the wait for both tabs to
// list, and max_switches the samples of a clock that barely moves (SwitchCap): a real switch takes a
// frame (40 took 280 ms, so about 170 fill 1.2 s), while 10,000 fill it only at 0.12 ms or less each.
//   tab_switch_bench(m, loop, &samples);                               // the bench: 40 and 1.2 s
//   tab_switch_bench(m, loop, &samples, nullptr, {.min_ns = 0});      // exactly 40
struct TabBenchRun {
  u32 switches = 40;
  u64 min_ns = 1'200'000'000ull;
  u64 timeout_ns = 10'000'000'000ull;
  u32 max_switches = 10'000;
};
enum class TabBench : u8 {
  Done,          // every switch sampled
  Missing,       // no active tab, or its folder has no parent: nothing measured
  Timeout,       // the two tabs were not listed in time
  Failed,        // a tab's folder could not be listed, or is gone (the tab went up to the folder above)
  Closed,        // one of the tabs closed (before or during the switches; a sample only counts if
                 // both are still there after its frame)
  Interrupted,   // the window closed
  ClockStalled,  // loop.now() returned the same time 1000 times in a row (a real clock moves across
                 // each idle and each frame): it would never reach the timeout or min_ns
  SwitchCap,     // max_switches sampled and min_ns still not reached
  Invalid,       // loop.check() failed: the samples are the switches checked before it
};
struct TabBenchPair { u32 tab[2], view[2]; };
TabBench tab_switch_bench(Model* m, const TabBenchLoop& loop, Array<f64>* samples, TabBenchPair* pair = nullptr,
                          const TabBenchRun& run = {});
Str tab_bench_name(TabBench s);  // "done", "missing"...
// A new tab showing path, after the active one (activate: made active). Returns it.
Tab* tab_open(Model* m, Str path, bool activate = true);
void tab_close(Model* m, u32 index);  // the last tab stays
void tab_activate(Model* m, u32 index);
void tab_cycle(Model* m, i32 step);   // Ctrl+Tab, Ctrl+Shift+Tab
// Moves the tab at index from to index to (dragged in the strip, Ctrl+Shift+PageUp/PageDown); the
// active tab stays active.
void tab_move(Model* m, u32 from, u32 to);
// The tab menu's actions: a copy of the tab at index (its folder, after it, made active); closing
// every tab but the one at index (it becomes active), or the tabs after it.
Tab* tab_duplicate(Model* m, u32 index);
void tab_close_others(Model* m, u32 index);
void tab_close_right(Model* m, u32 index);
// The tab's title: its folder's name ("C:\" for a root).
Str tab_title(const Tab* t);
// What the tab shows or is about to show.
Str tab_path(const Tab* t);

// Goes to path in the active tab; the current folder goes into the back history. The old rows show
// until the new folder's first batch is in (no blank frame), or until it fails (then the old folder
// stays and the status says why). The filter clears when the new folder shows; a navigation that
// fails keeps it, with the folder it filters.
void navigate(Model* m, Str path);
void navigate_tab(Model* m, Tab* t, Str path);
bool can_go_back(const Tab* t);
bool can_go_forward(const Tab* t);
void go_back(Model* m);
void go_forward(Model* m);
// The parent folder, with the cursor on the folder we came from.
void go_up(Model* m);
// Lists the active folder again, keeping selection, cursor and scroll.
void refresh(Model* m);
// A pending navigation has shown nothing for a while (a slow volume): show it, empty, now.
void commit_pending(Model* m, Tab* t);

// Opens a row: a folder navigates (new_tab: in a new tab), a file opens with its default app.
void open_row(Model* m, u32 row, bool new_tab = false);
// Enter: a folder under the cursor navigates; selected files open with their apps.
void open_selection(Model* m);

// ---------------------------------------------------------------------------------------------
// Sorting, filtering, hidden files

void set_sort(Model* m, fs::SortBy by, bool descending);
// A click on a column header: sorts by it, or flips the direction when it already does.
void sort_by_column(Model* m, Column c);
void set_filter(Model* m, Str text);
void set_fuzzy(Model* m, bool on);
void set_show_hidden(Model* m, bool on);
void set_column_width(Model* m, Column c, f32 w);
void set_sidebar_width(Model* m, f32 w);
void set_view_mode(Model* m, ViewMode mode);
void set_preview(Model* m, bool on);

// The filter text folded the way the matchers compare (lower case: ASCII, Latin-1, Latin
// Extended-A, Greek, Cyrillic), allocated from a.
Str fold_text(Arena& a, Str s);
// Whether name contains the folded pattern (case-insensitive), and whether its characters appear
// in name in order (fuzzy).
bool name_contains(Str name, Str folded);
bool name_subsequence(Str name, Str folded);

// ---------------------------------------------------------------------------------------------
// Selection and keyboard

enum ClickMods : u8 { ClickToggle = 1, ClickRange = 2 };
// A press on a row: selects it alone, toggles it (ClickToggle: Ctrl or Cmd), selects the range from
// the anchor (ClickRange: Shift; with ClickToggle: adds the range). The cursor moves there.
void click_row(Model* m, u32 row, u8 mods);
// A press below the rows: clears the selection.
void click_empty(Model* m);
// Moves the cursor to row (clamped) and into view: extend selects the range from the anchor, keep
// leaves the selection as it is (Ctrl+arrows), otherwise the row is selected alone.
void move_cursor(Model* m, u32 row, bool extend, bool keep);
enum class CursorMove : u8 { Up, Down, PageUp, PageDown, Home, End };
void cursor_key(Model* m, CursorMove k, bool extend, bool keep);
void toggle_cursor(Model* m);  // Ctrl+Space; it ends type-to-select's typing
void select_all(Model* m);
void select_none(Model* m);
// Type-to-select: text typed within a second of the last extends the prefix; the next row (from
// the cursor, wrapping) whose name starts with it gets the cursor and is selected alone. Typing
// the same letter again cycles through the names starting with it. A space starts no prefix.
void type_select(Model* m, Str text);
// The selected rows that show, as paths, in order (or_cursor: the cursor's when none is).
Slice<const Str> selected_paths(Model* m, Arena& a, bool or_cursor = true);
// Scrolls the least that shows the cursor row (like scroll_into_view).
void reveal_cursor(FolderView* v);
// Records the list's accepted offset, including passive anchoring, without changing who controls the viewport.
void set_scroll(FolderView* v, f32 y);

// ---------------------------------------------------------------------------------------------
// Operations

// Delete: the selected rows (or the cursor's) to the trash; permanent (Shift+Delete) asks first
// (the dialog). Items the trash cannot take stay, and the status says so.
void delete_selection(Model* m, bool permanent);
void confirm_delete(Model* m);  // the dialog's Delete button
// F2: renames the cursor row inline.
void rename_start(Model* m);
void rename_set_text(Model* m, Str text);
// Enter: renames (an unchanged name just ends the edit; empty names and names with a separator are
// refused with a status message).
void rename_commit(Model* m);
void rename_cancel(Model* m);
// Ctrl+Shift+N: a folder named "New folder" (or the next free "New folder (2)"), then an inline
// rename of it once it shows.
void new_folder(Model* m);
// Ctrl+C / Ctrl+X: the selection's paths to the clipboard (cut: the paste moves them).
void copy_selection(Model* m, bool cut);
// Ctrl+V: the clipboard's files into the active folder, copied or (after a cut) moved. Items pasted
// into the folder they come from get free names ("name (2).ext").
void paste(Model* m);
// Copies or moves paths into the folder target; conflicts as given (Ask: the conflict dialog).
// Returns the operation's id.
u32 start_transfer(Model* m, Slice<const Str> paths, Str target, bool move, fs::Resolution conflicts = fs::Resolution::Ask);
void cancel_op(Model* m, u32 op_id);
void dismiss_op(Model* m, u32 op_id);  // takes a finished operation off the panel
OpRecord* find_op(Model* m, u32 op_id);
// The conflict dialog's answer to the first prompt (all: the same for the rest of its operation).
void resolve_conflict(Model* m, fs::Resolution r, bool all);
// Copies the paths of the selection (or the cursor's row) as text, one per line.
void copy_paths_text(Model* m);
// The clipboard may have changed in another app (the window got the focus back): items cut here
// stop showing cut once it no longer holds them.
void clipboard_check(Model* m);

// Undo (Ctrl+Z): the last operation that finished whole, reversed: a trash restored, a rename
// renamed back, a move moved back, a copy or a new folder moved to the trash. Operations that
// asked about a conflict or skipped items are not undone (what they left is not known).
constexpr u32 kUndoMax = 32;
bool can_undo(const Model* m);
Str undo_label(const Model* m);  // "Undo move", "Undo rename"...
void undo(Model* m);

// Drag and drop. drag_out: the selection is dragged out of the window (Host::drag_files, posted: the
// press that started it ends first). A drop target answers drop_over with the effect a drop at row
// (kNoRow: the folder's background; a folder row: into it) would have (shift: move, ctrl: copy,
// own drags on one volume move), and drop runs it: a copy or a move into that folder (conflicts:
// the dialog). drop_leave: the drag went.
void drag_out(Model* m);
// The drag out ended: effect is what the target did (platform::DropEffect); delete_source: it
// copied a move and leaves the originals to us (they go to the trash).
void drag_done(Model* m, u8 effect, bool delete_source);
u8 drop_over(Model* m, u32 row, u8 effects, u8 mods);
u8 drop(Model* m, u32 row, Slice<const Str> paths, u8 effects, u8 mods);
void drop_leave(Model* m);
// Properties of the cursor row (a folder's contents are counted on workers).
void show_properties(Model* m);
// The theme dialog (the palette's Change theme): the window previews the highlighted theme, and
// the one committed goes to settings.theme.
void show_theme(Model* m);
void close_dialog(Model* m);

// The context menu at pos (window logical px): over a row (its actions) or the background.
void menu_open(Model* m, V2 pos, bool on_row);
// The tab menu at pos: new, duplicate, close, close the others, close the ones to the right.
void menu_open_tab(Model* m, V2 pos, u32 tab_id);
// The sidebar bookmark menu at pos: open, open in new tab, reorder, remove.
void menu_open_bookmark(Model* m, V2 pos, Str path);
void menu_close(Model* m);
// Asks the UI to move the keyboard focus to the list, or to the filter.
void focus_list(Model* m);
void focus_filter(Model* m);

// ---------------------------------------------------------------------------------------------
// Address field

void address_start(Model* m);  // Ctrl+L: the path bar becomes a field with the current path
void address_set_text(Model* m, Str text);
// Enter: an absolute path, one relative to the current folder ("..", "sub\dir") or "~" (Home):
// goes there; a file's path goes to its folder with the cursor on it.
void address_commit(Model* m);
void address_cancel(Model* m);

// ---------------------------------------------------------------------------------------------
// Sidebar

// Places (on a worker: Windows' known folders load shell32) and volumes (fs::volumes, on a
// worker), then the tree's roots.
// Volumes are watched from then on (fs::watch_volumes): a drive that comes or goes shows in the
// sidebar and the tree.
void load_sidebar(Model* m);
void refresh_volumes(Model* m);
// The volumes are vols: the sidebar's drives, and the tree's roots (kept with their expanded
// subtrees when their volume stays).
void set_volumes(Model* m, Slice<const fs::Volume> vols);
// Expands or collapses a tree node. Each expansion lists its subfolders again and merges them in
// by name: the children that stay keep their nodes, open or not. serial is the folder the caller
// saw in the node (TreeNode::serial): a row drawn before a listing changed the tree may name a node
// that is free now, or another folder's (b's row, b deleted and c made, c in b's node), and then
// nothing toggles.
void tree_toggle(Model* m, u32 node, u32 serial);
// Opens or closes the sidebar Folders tree section; opening syncs the active folder into view.
void tree_set_open(Model* m, bool open);

// Bookmarks: user-pinned folders shown in the sidebar and persisted in settings.txt.
i32 bookmark_index(const Model* m, Str path);
bool is_bookmarked(const Model* m, Str path);
bool bookmark_add(Model* m, Str path);
bool bookmark_remove(Model* m, Str path);
bool bookmark_toggle(Model* m, Str path);
bool bookmark_move(Model* m, u32 from, u32 to);

// ---------------------------------------------------------------------------------------------
// Settings: key=value lines.

struct SavedState {
  Settings settings;
  Array<FolderSort> folder_sorts;
  Array<String> bookmarks;
  String folder;
  // Windows: the window's normal frame (x, y, width, height in workspace px, platform::window_placement)
  // and whether it was maximized. Every platform: the client area's size (logical px; 0: none saved).
  i32 window[4] = {0, 0, 0, 0};
  bool window_valid = false;
  bool maximized = false;
  i32 size[2] = {0, 0};
};
bool settings_load(Str path, SavedState* out);
bool settings_save(Str path, const SavedState& s);

// Saves while the app runs. From now on a change to the settings, bookmarks or the folder shown
// is written about a second after the last one (Host::post_after), on a worker. A settings text
// equal to loaded's (settings_file empty: none) is not written. Settings that fail to save stay
// for the next save, and the status line says so.
void persist_start(Model* m, Str settings_file, const SavedState& loaded);
// Saves now, on this thread (the session ends, the app exits), after the save running on its
// worker, if any. False: something could not be written (the status line says what, while the
// model runs).
bool persist_now(Model* m);

// ---------------------------------------------------------------------------------------------
// Formatting (columns, status bar)

// "12.3 MB" (1024 based, like Explorer), "0 bytes", "1 byte".
Str format_size(Arena& a, u64 bytes);
// "2026-12-06 12:26" in local time; empty for 0.
Str format_time(Arena& a, i64 unix_ns);
// "1,234".
Str format_count(Arena& a, u64 n);

}  // namespace files
