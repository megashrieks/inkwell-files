// The files app's model (see model.h).
#include "model.h"
#if IW_OS_WINDOWS
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace files {

// ---------------------------------------------------------------------------------------------
// Small helpers

static Str trim_spaces(Str s) {
  while (s.len() && (s[0] == ' ' || s[0] == '\t' || s[0] == '\r' || s[0] == '\n')) s = sub(s, 1);
  while (s.len() && (s[s.len() - 1] == ' ' || s[s.len() - 1] == '\t' || s[s.len() - 1] == '\r' || s[s.len() - 1] == '\n'))
    s = sub(s, 0, s.len() - 1);
  return s;
}

static bool is_separator(char c) {
#if IW_OS_WINDOWS
  return c == '\\' || c == '/';
#else
  return c == '/';
#endif
}

// Missing is a valid empty editing base. An empty/truncated or unreadable file isn't.
static bool tag_load(Str path, FileMap* map) {
#ifdef IW_TEST_FILES_TAG_LOAD
  IW_TEST_FILES_TAG_LOAD();
#endif
#ifdef IW_TEST_FILES_TAG_MAP
  bool mapped = IW_TEST_FILES_TAG_MAP(path, map);
#else
  bool mapped = file_map(path, map);
#endif
  if (mapped) return map->size >= 4;
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  if (GetFileAttributesW(utf8_to_wide(scratch(), path)) != INVALID_FILE_ATTRIBUTES) return false;
  DWORD error = GetLastError();
  return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
#else
  String name(path);
  struct stat st;
  return lstat(name.c_str(), &st) < 0 && errno == ENOENT;
#endif
}

void TagStore::open() const {
  readable = !file.len() || tag_load(file.str(), &snapshot.map);
  opened = true;
}

struct TagWriteLock {
#if IW_OS_WINDOWS
  HANDLE handle = INVALID_HANDLE_VALUE;
  bool acquire(const String& name) {
    ArenaScope scope(scratch());
    handle = CreateFileW(utf8_to_wide(scratch(), name.str()), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    return handle != INVALID_HANDLE_VALUE;
  }
  ~TagWriteLock() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
#else
  int fd = -1;
  bool acquire(const String& name) {
    fd = ::open(name.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    return fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0;
  }
  ~TagWriteLock() { if (fd >= 0) close(fd); }
#endif
};

// The rows are well formed, sorted and unique: a damaged index is never edited or merged into, so
// a partial reconstruction never replaces it. No map (no index yet) is a valid empty one.
static bool tag_valid(const TagSnapshot& s) {
  if (!s.map.data) return true;
  u32 n = s.count();
  if (!n && (s.map.size != 4 || s.word(0))) return false;
  Str last;
  for (u32 j = 0; j < n; j++) {
    TagRow hit = s.row(j);
    if (!hit.mask || find(hit.path, '\0') >= 0 || tag_path_compare(last, hit.path) >= 0) return false;
    last = hit.path;
  }
  return !n || s.word(n) == s.map.size;
}

// Where path is or would go in sorted (by tag_path_compare).
static u32 tag_lower(const Array<TaggedPath>& sorted, Str path) {
  u32 lo = 0, hi = sorted.len;
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (tag_path_compare(sorted[mid].path.str(), path) < 0) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

bool TagStore::set(Str path, u8 mask) {
  if (loading || !path.len() || mask > kAllTags || get(path) == mask || !readable) return false;
  if (snapshot.map.data) {
    // Validate before editing: never replace a damaged database with a partial reconstruction.
    if (!tag_valid(snapshot)) return false;
    u32 n = snapshot.count();
    edits.reserve(n);
    for (u32 j = 0; j < n; j++) {
      TagRow hit = snapshot.row(j);
      edits.push({String(hit.path), hit.mask});
    }
    baseline = snapshot.map;
    snapshot.map = {};
  }
  u32 i = lower(path);
  if (i < edits.len && !tag_path_compare(edits[i].path.str(), path)) {
    if (!mask) edits.remove(i);
    else edits[i].mask = mask;
  } else {
    edits.insert(i, TaggedPath{String(path), mask});
  }
  u32 c = tag_lower(changes, path);
  if (c < changes.len && !tag_path_compare(changes[c].path.str(), path)) changes[c].mask = mask;
  else changes.insert(c, TaggedPath{String(path), mask});
  dirty = true;
  return true;
}

// Replaces path whole: a staged copy beside it ("tags.db.1234.new") is renamed over it, so a crash
// leaves the old file or the new one, never a part of one, and a reader of the old one (another
// instance's mapping) keeps reading it. map: the new file, mapped before the rename.
static bool file_replace(Str path, const void* data, usize size, FileMap* map = nullptr) {
  String stage(path);
#if IW_OS_WINDOWS
  stage.appendf(".%lu.new", GetCurrentProcessId());
#else
  stage.appendf(".%ld.new", (long)getpid());
#endif
  bool ok = file_write(stage.str(), data, size);
  if (map) ok = ok && file_map(stage.str(), map) && map->size == size;
#if IW_OS_WINDOWS
  ArenaScope scope(scratch());
  const wchar_t* from = utf8_to_wide(scratch(), stage.str());
  ok = ok && MoveFileExW(from, utf8_to_wide(scratch(), path), MOVEFILE_REPLACE_EXISTING);
#else
  String to(path);
  ok = ok && rename(stage.c_str(), to.c_str()) == 0;
#endif
  if (!ok) {
    if (map) file_unmap(map);
#if IW_OS_WINDOWS
    DeleteFileW(from);
#else
    unlink(stage.c_str());
#endif
  }
  return ok;
}

// Publishes changes (absolute masks, 0: no tag) over the index on disk now, under its writer lock.
// merged: that index is no longer baseline (another instance saved since this one loaded or saved
// it), so its rows stay with each change over its path: A tags x.jpg Important, B tags y.jpg Work
// and saves first, A's save then writes both. Returns what failed ("is in use"), else nullptr;
// written then maps the new index.
static const char* tag_write(Str file, const FileMap& baseline, Slice<const TaggedPath> changes, FileMap* written, bool* merged) {
  String lock_name(file);
  lock_name.append(".lock");
  TagWriteLock lock;
  if (!lock.acquire(lock_name)) return "is in use";
  TagSnapshot current;
  if (!tag_load(file, &current.map)) {
    file_unmap(&current.map);
    return "cannot be read";
  }
  *merged = current.map.size != baseline.size || (current.map.size && memcmp(current.map.data, baseline.data, current.map.size));
  if (!tag_valid(current)) {
    file_unmap(&current.map);
    return "is damaged";
  }
  u32 n = current.count();
  Array<TagRow> rows;
  rows.reserve(n + (u32)changes.len);
  for (u32 i = 0, j = 0; i < n || j < changes.len;) {
    int order = i == n ? 1 : j == changes.len ? -1 : tag_path_compare(current.row(i).path, changes[j].path.str());
    if (order < 0) {
      rows.push(current.row(i++));
      continue;
    }
    const TaggedPath& c = changes[j++];
    if (c.mask) rows.push({order ? c.path.str() : current.row(i).path, c.mask});
    if (!order) i++;
  }
  u64 size = ((u64)rows.len + 1) * 4;
  for (const TagRow& r : rows) size += 1 + r.path.len();
  bool ok = size <= 0xffffffffu;
  if (ok) {
    Array<u8> bytes;
    u8* data = bytes.push_uninit((u32)size);
    auto word = [&](u32 i, u32 v) {
      for (u32 k = 0; k < 4; k++) data[(usize)i * 4 + k] = (u8)(v >> (8 * k));
    };
    word(0, rows.len);
    u32 at = (rows.len + 1) * 4;
    for (u32 i = 0; i < rows.len; i++) {
      data[at++] = rows[i].mask;
      memcpy(data + at, rows[i].path.ptr, rows[i].path.len());
      at += (u32)rows[i].path.len();
      word(i + 1, at);
    }
    // Replace, don't truncate: another instance can still be reading the old mapping.
    ok = file_replace(file, data, bytes.len, written);
  }
  file_unmap(&current.map);
  return ok ? nullptr : "cannot be written";
}

void TagStore::published(FileMap written, bool merged) {
  if (!merged) {
    file_unmap(&baseline);
    baseline = written;
    dirty = changes.len > 0;
    return;
  }
  // The rows are written's now (another instance's with ours over them); the changes made since
  // the save started go over them again.
  Array<TaggedPath> later = move(changes);
  edits.clear();
  file_unmap(&snapshot.map);
  file_unmap(&baseline);
  snapshot.map = written;
  dirty = false;
  for (const TaggedPath& c : later) set(c.path.str(), c.mask);
}

bool TagStore::save(const char** why) {
  if (!dirty || !file.len()) return true;
  FileMap written{};
  bool merged = false;
  if (const char* error = tag_write(file.str(), baseline, changes.slice(), &written, &merged)) {
    if (why) *why = error;
    return false;
  }
  changes.clear();
  published(written, merged);
  return true;
}

static String tag_folder_prefix(Str folder) {
  String prefix(folder);
  if (folder.len() && !is_separator(folder[folder.len() - 1])) prefix.append(fs::kSeparator);
  return prefix;
}

static void set_string(String& s, Str v) {
  s.clear();
  s.append(v);
}

// Lower case for the scripts file names mostly use: ASCII, Latin-1, Latin Extended-A, Greek and
// Cyrillic (what fs::compare_names folds too).
static u32 fold_cp(u32 c) {
  if (c < 0x80) return c - 'A' < 26u ? c + 32 : c;
  if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
  if (c >= 0x100 && c <= 0x17F) {
    if (c == 0x130) return 'i';
    if (c == 0x178) return 0xFF;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return (c & 1) ? c + 1 : c;
    if (c == 0x131 || c == 0x138 || c == 0x149 || c == 0x17F) return c;
    return (c & 1) ? c : c + 1;
  }
  if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 32;
  if (c >= 0x410 && c <= 0x42F) return c + 32;
  if (c >= 0x400 && c <= 0x40F) return c + 80;
  return c;
}

// Folds name into buf (at least 3 bytes per byte of name + 4); returns its length.
static usize fold_into(Str name, char* buf) {
  usize n = 0;
  for (usize i = 0; i < name.len();) {
    u8 c = (u8)name[i];
    if (c < 0x80) {
      buf[n++] = (char)(c - 'A' < 26u ? c + 32 : c);
      i++;
      continue;
    }
    u32 cp;
    i += utf8_decode(name.ptr + i, name.len() - i, &cp);
    n += utf8_encode(fold_cp(cp), buf + n);
  }
  return n;
}

Str fold_text(Arena& a, Str s) {
  char* buf = arena_array<char>(a, s.len() * 3 + 4);
  usize n = fold_into(s, buf);
  return Str(buf, n);
}

// Names are at most 255 UTF-16 units (765 UTF-8 bytes) on the systems we list; longer ones (Linux
// allows 255 bytes, which fits) are compared on their first kNameMax bytes.
constexpr usize kNameMax = 1024;

bool name_contains(Str name, Str folded) {
  if (!folded.len()) return true;
  char buf[kNameMax * 3 + 4];
  usize n = fold_into(sub(name, 0, kNameMax), buf);
  return find(Str(buf, n), folded) >= 0;
}

// Whether the code points of the folded pattern appear in the folded name in order. An ASCII
// pattern compares bytes (its bytes never match a byte of a multi-byte sequence).
static bool folded_subsequence(Str name, Str pattern) {
  usize j = 0;
  bool ascii = true;
  for (char c : pattern) ascii &= (u8)c < 0x80;
  if (ascii) {
    for (usize i = 0; i < name.len() && j < pattern.len(); i++) j += name.ptr[i] == pattern.ptr[j];
    return j >= pattern.len();
  }
  for (usize i = 0; i < name.len() && j < pattern.len();) {
    u32 a, b;
    usize na = utf8_decode(name.ptr + i, name.len() - i, &a);
    usize nb = utf8_decode(pattern.ptr + j, pattern.len() - j, &b);
    if (a == b) j += nb;
    i += na;
  }
  return j >= pattern.len();
}

bool name_subsequence(Str name, Str folded) {
  if (!folded.len()) return true;
  char buf[kNameMax * 3 + 4];
  usize n = fold_into(sub(name, 0, kNameMax), buf);
  return folded_subsequence(Str(buf, n), folded);
}

static bool name_starts_with(Str name, Str folded) {
  char buf[kNameMax * 3 + 4];
  usize n = fold_into(sub(name, 0, min(kNameMax, folded.len() + 8)), buf);
  return n >= folded.len() && memcmp(buf, folded.ptr, folded.len()) == 0;
}

// The extensions' order of fs::sort's Type sort: case does not count.
static i32 compare_extensions(Str a, Str b) {
  char x[64], y[64];
  usize nx = min<usize>(a.len(), sizeof x), ny = min<usize>(b.len(), sizeof y);
  for (usize i = 0; i < nx; i++) x[i] = (char)((u8)a[i] - 'A' < 26u ? a[i] + 32 : a[i]);
  for (usize i = 0; i < ny; i++) y[i] = (char)((u8)b[i] - 'A' < 26u ? b[i] + 32 : b[i]);
  return fs::compare_names(Str(x, nx), Str(y, ny));
}

// fs::sort's order for one pair (its comparator: folders first, the key, then the name).
static i32 entry_cmp(const fs::Entry* a, const fs::Entry* b, const fs::SortOptions& o) {
  if (o.folders_first) {
    bool da = a->is_dir(), db = b->is_dir();
    if (da != db) return da ? -1 : 1;
  }
  i32 c = 0;
  switch (o.by) {
    case fs::SortBy::Name: break;
    case fs::SortBy::Size: c = a->size < b->size ? -1 : a->size > b->size ? 1 : 0; break;
    case fs::SortBy::Modified: c = a->modified < b->modified ? -1 : a->modified > b->modified ? 1 : 0; break;
    case fs::SortBy::Created: c = a->created < b->created ? -1 : a->created > b->created ? 1 : 0; break;
    case fs::SortBy::Type: {
      Str ea = a->is_dir() ? Str() : fs::extension(a->name()), eb = b->is_dir() ? Str() : fs::extension(b->name());
      c = compare_extensions(ea, eb);
      break;
    }
  }
  if (c == 0) c = fs::compare_names(a->name(), b->name());
  return o.descending ? -c : c;
}

// ---------------------------------------------------------------------------------------------
// Notifications

u32 subscribe(Model* m, u32 bits, Fn<void()> fn) {
  u32 id = m->next_sub++;
  m->subs.push({id, bits, fn});
  return id;
}

void unsubscribe(Model* m, u32 id) {
  for (u32 i = 0; i < m->subs.len; i++)
    if (m->subs[i].id == id) {
      m->subs.remove(i);
      return;
    }
}

void notify(Model* m, u32 bits) {
  if (bits & (ChangedRows | ChangedSettings | ChangedTabs | ChangedNav)) m->rows_seq++;
  if (bits & (ChangedRows | ChangedSelection | ChangedTabs | ChangedNav)) m->marks_seq++;
  for (u32 i = 0; i < m->subs.len; i++)
    if (m->subs[i].bits & bits) m->subs[i].fn();
}

void set_status(Model* m, Str text, bool error) {
  set_string(m->status, text);
  m->status_error = text.len() && error;
  m->clipboard_notice = false;
  if (text.len()) m->status_seq++;
  notify(m, ChangedStatus);
}

void clear_status(Model* m) {
  if (!m->status.len() && !m->status_error && !m->clipboard_notice) return;
  m->status.clear();
  m->status_error = false;
  m->clipboard_notice = false;
  notify(m, ChangedStatus);
}

static void statusf(Model* m, bool error, const char* fmt, ...) IW_PRINTF(3, 4);
static void statusf(Model* m, bool error, const char* fmt, ...) {
  m->status.clear();
  va_list args;
  va_start(args, fmt);
  m->status.vappendf(fmt, args);
  va_end(args);
  m->status_error = m->status.len() && error;
  m->clipboard_notice = false;
  if (m->status.len()) m->status_seq++;
  notify(m, ChangedStatus);
}

// ---------------------------------------------------------------------------------------------
// Rows: sorting, the view, the cursor

// Rows or items a selection change or a row pass walks, and items a watcher change moves in the
// array (tests count them).
#ifndef IW_TEST_FILES_VISIT
#define IW_TEST_FILES_VISIT(n) ((void)0)
#endif
#ifndef IW_TEST_FILES_MOVES
#define IW_TEST_FILES_MOVES(n) ((void)0)
#endif

static bool entry_hidden(const Model* m, const fs::Entry* e) { return !m->settings.show_hidden && (e->flags & fs::EntryHidden); }

// Sorts the items, their marks moving with them.
static void sort_items(FolderView* v) {
  u32 n = v->items.len;
  bool marked = false;
  for (u32 i = 0; i < n && !marked; i++) marked = v->marks[i] != 0;
  if (!marked) {
    fs::sort(v->items.slice(), v->sort);
    return;
  }
  HashMap<const fs::Entry*, u8> keep;
  for (u32 i = 0; i < n; i++)
    if (v->marks[i]) keep.set(v->items[i], v->marks[i]);
  fs::sort(v->items.slice(), v->sort);
  for (u32 i = 0; i < n; i++) {
    u8* k = keep.find(v->items[i]);
    v->marks[i] = k ? *k : 0;
  }
}

// Folds the listing's names that are not folded yet (FolderView::fold_buf).
static void fold_names(FolderView* v, Slice<const fs::Entry> all) {
  if (!v->fold_at.len) v->fold_at.push(0);
  for (u32 i = v->fold_at.len - 1; i < all.len; i++) {
    Str name = sub(all[i].name(), 0, kNameMax);
    v->fold_buf.grow_for(v->fold_buf.len + (u32)name.len() * 3 + 4);
    v->fold_buf.len += (u32)fold_into(name, v->fold_buf.data + v->fold_buf.len);
    v->fold_at.push(v->fold_buf.len);
  }
}

KindGroup kind_group(const fs::Entry* e) {
  if (e->is_dir()) return KindGroup::Folders;
  ArenaScope scope(scratch());
  switch (fs::file_type(scratch(), e->name()).kind) {
    case fs::FileKind::Text:
    case fs::FileKind::Document:
    case fs::FileKind::Spreadsheet:
    case fs::FileKind::Presentation:
    case fs::FileKind::Pdf:
    case fs::FileKind::Ebook: return KindGroup::Documents;
    case fs::FileKind::Image: return KindGroup::Images;
    case fs::FileKind::Archive:
    case fs::FileKind::DiskImage: return KindGroup::Archives;
    default: return KindGroup::Other;
  }
}

// The grid under a Type sort: the rows grouped by kind (KindGroup), stable, so each group keeps
// the extension order. One pass, an extension looked up once per run of equal ones.
static void group_by_kind(FolderView* v) {
  u32 n = v->view.len;
  if (n < 2) return;
  ArenaScope scope(scratch());
  u8* group = arena_array<u8>(scratch(), n);
  u32* rows = arena_array<u32>(scratch(), n);
  u32 at[5] = {};
  Str last_ext;
  bool last_dir = false;
  u8 last = 0xff;
  for (u32 r = 0; r < n; r++) {
    const fs::Entry* e = v->items[v->view[r]];
    bool dir = e->is_dir();
    Str ext = dir ? Str() : fs::extension(e->name());
    if (last == 0xff || dir != last_dir || !(ext == last_ext)) last = (u8)kind_group(e);
    last_ext = ext;
    last_dir = dir;
    group[r] = last;
    at[last]++;
  }
  for (u32 g = 0, sum = 0; g < 5; g++) {
    u32 c = at[g];
    at[g] = sum;
    sum += c;
  }
  for (u32 r = 0; r < n; r++) rows[at[group[r]]++] = v->view[r];
  memcpy(v->view.data, rows, n * sizeof(u32));
}

// The rows: the candidates (all items when cand is null) that show and match the folded filter,
// those containing it first, then (fuzzy) those with its characters in order, each in item order.
static void filter_rows(FolderView* v, Str folded, bool fuzzy, const u8* cand) {
  Model* m = v->m;
  u32 n = v->items.len;
  IW_TEST_FILES_VISIT(n);
  v->view.clear();
  v->view.reserve(n);
  if (starts_with(folded, "tag:")) {
    u8 mask = 0;
    for (u32 t = 0; t < IW_COUNT(kTagFilters); t++)
      if (starts_with(kTagFilters[t], folded)) mask |= (u8)(1u << t);
    // Query the sparse folder index once. Never open or fetch metadata for each listing entry.
    Array<Str> names;
    if (mask && m->tags.count()) {
      String prefix = tag_folder_prefix(v->path.str());
      m->tags.under(prefix.str(), [&](TagRow hit) {
        Str name = sub(hit.path, prefix.len());
        if (!(hit.mask & mask) || !name.len()) return;
        for (char c : name) if (is_separator(c)) return;
        names.push(name);
      });
    }
    if (!cand) v->unfiltered = 0;
    for (u32 i = 0; i < n; i++) {
      if ((cand && !cand[i]) || entry_hidden(m, v->items[i])) continue;
      if (!cand) v->unfiltered++;
      Str name = v->items[i]->name();
      u32 lo = 0, hi = names.len;
      while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        if (tag_path_compare(names[mid], name) < 0) lo = mid + 1;
        else hi = mid;
      }
      if (lo < names.len && !tag_path_compare(names[lo], name)) v->view.push(i);
    }
    v->substring_rows = v->view.len;
  } else if (!folded.len()) {
    for (u32 i = 0; i < n; i++)
      if ((!cand || cand[i]) && !entry_hidden(m, v->items[i])) v->view.push(i);
    v->substring_rows = v->view.len;
    if (!cand) v->unfiltered = v->view.len;
  } else {
    if (!cand) {
      u32 shown = 0;
      for (u32 i = 0; i < n; i++) shown += !entry_hidden(m, v->items[i]);
      v->unfiltered = shown;
    }
    // Names from the listing are folded once; the watcher's entries as they are tested.
    Slice<const fs::Entry> all = v->listing ? fs::list_entries(v->listing) : Slice<const fs::Entry>{};
    fold_names(v, all);
    char buf[kNameMax * 3 + 4];
    auto name_of = [&](const fs::Entry* e) {
      if (e >= all.data && e < all.data + all.len) {
        u32 k = (u32)(e - all.data);
        return Str(v->fold_buf.data + v->fold_at[k], v->fold_at[k + 1] - v->fold_at[k]);
      }
      return Str(buf, fold_into(sub(e->name(), 0, kNameMax), buf));
    };
    ArenaScope scope(scratch());
    u8* hit = (u8*)arena_alloc_zero(scratch(), n + 1, 1);
    for (u32 i = 0; i < n; i++) {
      if ((cand && !cand[i]) || entry_hidden(m, v->items[i])) continue;
      if (find(name_of(v->items[i]), folded) >= 0) {
        hit[i] = 1;
        v->view.push(i);
      }
    }
    v->substring_rows = v->view.len;
    // One code point in order is a substring: no fuzzy rows to add.
    u32 first_cp;
    if (fuzzy && utf8_decode(folded.ptr, folded.len(), &first_cp) < folded.len())
      for (u32 i = 0; i < n; i++) {
        if (hit[i] || (cand && !cand[i]) || entry_hidden(m, v->items[i])) continue;
        if (folded_subsequence(name_of(v->items[i]), folded)) v->view.push(i);
      }
  }
  if (!folded.len() && m->settings.view == ViewMode::Grid && v->sort.by == fs::SortBy::Type) group_by_kind(v);
  set_string(v->filter_applied, folded);
  v->fuzzy_applied = fuzzy;
}

static void build_view(FolderView* v) {
  ArenaScope scope(scratch());
  Model* m = v->m;
  // A navigation that clears the filter lists its folder without it.
  Str filter = v->tab == active_tab(m) && !v->clears_filter ? fold_text(scratch(), m->filter.str()) : Str();
  filter_rows(v, filter, m->fuzzy, nullptr);
}

// Counts the selection from scratch after the rows changed: the rows that show (Selection) and the
// items selected, shown or not (FolderView::sel_items, sel_lo, sel_hi, sel_r0, sel_r1).
static void summarize(FolderView* v) {
  Selection s;
  u32 r0 = kNoRow, r1 = kNoRow, lo = kNoRow, hi = 0;
  IW_TEST_FILES_VISIT(v->view.len);
  for (u32 r = 0; r < v->view.len; r++) {
    u32 i = v->view[r];
    if (!(v->marks[i] & MarkSelected)) continue;
    const fs::Entry* e = v->items[i];
    s.count++;
    if (e->is_dir()) s.folders++;
    else s.bytes += e->size;
    if (r0 == kNoRow) r0 = r;
    r1 = r;
    lo = min(lo, i);
    hi = max(hi, i + 1);
  }
  v->selection = s;
  u32 n = s.count;
  if (v->view.len != v->items.len) {
    // Some items do not show (hidden, filtered out): they can be selected too.
    IW_TEST_FILES_VISIT(v->marks.len);
    n = 0;
    for (u32 i = 0; i < v->marks.len; i++)
      if (v->marks[i] & MarkSelected) {
        if (!n++) lo = i;
        hi = i + 1;
      }
  }
  v->sel_items = n;
  v->sel_lo = n ? lo : 0;
  v->sel_hi = n ? hi : 0;
  bool run = n && n == s.count && r1 - r0 + 1 == n;
  v->sel_r0 = run ? r0 : kNoRow;
  v->sel_r1 = run ? r1 : kNoRow;
}

// Finds the cursor's and the anchor's rows again after the rows changed. A cursor whose entry went
// away stays at its row (the row that took its place), like a list after a delete.
static void sync_rows(FolderView* v) {
  u32 old = v->cursor;
  v->cursor = v->anchor = kNoRow;
  if (v->cursor_entry || v->anchor_entry) {
    IW_TEST_FILES_VISIT(v->view.len);
    for (u32 r = 0; r < v->view.len; r++) {
      const fs::Entry* e = v->row(r);
      if (e == v->cursor_entry) v->cursor = r;
      if (e == v->anchor_entry) v->anchor = r;
    }
  }
  if (v->cursor_entry && v->cursor == kNoRow) {
    if (v->view.len && old != kNoRow) {
      v->cursor = min(old, v->view.len - 1);
      v->cursor_entry = v->row(v->cursor);
    } else {
      v->cursor_entry = nullptr;
    }
  }
  if (v->anchor == kNoRow) {
    v->anchor = v->cursor;
    v->anchor_entry = v->cursor_entry;
  }
  summarize(v);
}

static void set_cursor(FolderView* v, u32 row) {
  v->cursor = row;
  v->cursor_entry = row == kNoRow ? nullptr : v->row(row);
}

static void set_anchor(FolderView* v, u32 row) {
  v->anchor = row;
  v->anchor_entry = row == kNoRow ? nullptr : v->row(row);
}

// The selection changes below walk only the rows they change (Shift+Down at row 50,000 of 100,000
// selects one row) and keep the counts summarize makes in step.

// Selects or deselects row r.
static void mark_row(FolderView* v, u32 r, bool on) {
  IW_TEST_FILES_VISIT(1);
  u32 i = v->view[r];
  if (((v->marks[i] & MarkSelected) != 0) == on) return;
  v->marks[i] ^= MarkSelected;
  const fs::Entry* e = v->items[i];
  Selection& s = v->selection;
  if (on) {
    s.count++;
    if (e->is_dir()) s.folders++;
    else s.bytes += e->size;
    v->sel_lo = v->sel_items++ ? min(v->sel_lo, i) : i;
    v->sel_hi = max(v->sel_hi, i + 1);
  } else {
    s.count--;
    if (e->is_dir()) s.folders--;
    else s.bytes -= e->size;
    if (!--v->sel_items) v->sel_lo = v->sel_hi = 0;
  }
}

static void clear_selection(FolderView* v) {
  if (!v->sel_items) return;
  if (v->sel_r0 != kNoRow) {
    IW_TEST_FILES_VISIT(v->sel_r1 - v->sel_r0 + 1);
    for (u32 r = v->sel_r0; r <= v->sel_r1; r++) v->marks[v->view[r]] &= (u8)~MarkSelected;
  } else {
    IW_TEST_FILES_VISIT(v->sel_hi - v->sel_lo);
    for (u32 i = v->sel_lo; i < v->sel_hi; i++) v->marks[i] &= (u8)~MarkSelected;
  }
  v->selection = {};
  v->sel_items = v->sel_lo = v->sel_hi = 0;
  v->sel_r0 = v->sel_r1 = kNoRow;
}

// Selects row r alone.
static void select_only(FolderView* v, u32 r) {
  clear_selection(v);
  mark_row(v, r, true);
  v->sel_r0 = v->sel_r1 = r;
}

// Selects rows a to b alone (a Shift range). When a run of rows alone was selected, only the rows in
// one of the two ranges change: Shift+Down with rows 10 to 20 selected selects row 21.
static void select_range(FolderView* v, u32 a, u32 b) {
  if (a > b) swap(a, b);
  if (a >= v->view.len) return clear_selection(v);
  b = min(b, v->view.len - 1);
  if (v->sel_r0 == kNoRow) {
    clear_selection(v);
    for (u32 r = a; r <= b; r++) mark_row(v, r, true);
  } else {
    u32 o0 = v->sel_r0, o1 = v->sel_r1 + 1, n0 = a, n1 = b + 1;
    for (u32 r = o0; r < min(o1, n0); r++) mark_row(v, r, false);
    for (u32 r = max(o0, n1); r < o1; r++) mark_row(v, r, false);
    for (u32 r = n0; r < min(n1, o0); r++) mark_row(v, r, true);
    for (u32 r = max(n0, o1); r < n1; r++) mark_row(v, r, true);
  }
  v->sel_r0 = a;
  v->sel_r1 = b;
}

// Adds rows a to b to the selection (a Ctrl+Shift range).
static void select_rows(FolderView* v, u32 a, u32 b) {
  if (a > b) swap(a, b);
  if (a >= v->view.len) return;
  b = min(b, v->view.len - 1);
  bool none = !v->sel_items;
  u32 r0 = v->sel_r0, r1 = v->sel_r1;
  for (u32 r = a; r <= b; r++) mark_row(v, r, true);
  bool joins = r0 != kNoRow && a <= r1 + 1 && b + 1 >= r0;
  v->sel_r0 = none ? a : joins ? min(a, r0) : kNoRow;
  v->sel_r1 = none ? b : joins ? max(b, r1) : kNoRow;
}

// Selects row r or deselects it (Ctrl).
static void toggle_row(FolderView* v, u32 r) {
  bool on = !v->selected(r), none = !v->sel_items;
  u32 r0 = v->sel_r0, r1 = v->sel_r1;
  mark_row(v, r, on);
  if (on && none) r0 = r1 = r;
  else if (!v->sel_items || r0 == kNoRow) r0 = r1 = kNoRow;
  else if (on && r + 1 == r0) r0 = r;
  else if (on && r == r1 + 1) r1 = r;
  else if (!on && r == r0) r0++;
  else if (!on && r == r1) r1--;
  else r0 = r1 = kNoRow;
  v->sel_r0 = r0;
  v->sel_r1 = r1;
}

// Debug builds count the selection from scratch after each change and compare.
static void check_selection(const FolderView* v) {
#if IW_DEBUG
  const u32* view = v->view.data;
  const u8* marks = v->marks.data;
  Selection s;
  u32 n = 0, r0 = kNoRow, r1 = kNoRow;
  for (u32 r = 0; r < v->view.len; r++) {
    if (!(marks[view[r]] & MarkSelected)) continue;
    const fs::Entry* e = v->items[view[r]];
    s.count++;
    if (e->is_dir()) s.folders++;
    else s.bytes += e->size;
    if (r0 == kNoRow) r0 = r;
    r1 = r;
  }
  for (u32 i = 0; i < v->marks.len; i++)
    if (marks[i] & MarkSelected) {
      IW_CHECK(i >= v->sel_lo && i < v->sel_hi);
      n++;
    }
  IW_CHECK(s.count == v->selection.count && s.folders == v->selection.folders && s.bytes == v->selection.bytes);
  IW_CHECK(n == v->sel_items);
  if (v->sel_r0 != kNoRow) IW_CHECK(n == s.count && r0 == v->sel_r0 && r1 == v->sel_r1 && r1 - r0 + 1 == n);
#else
  (void)v;
#endif
}

void reveal_cursor(FolderView* v) {
  if (v->cursor == kNoRow) return;
  f32 h = v->m->row_h, top = (f32)v->cursor * h, list_h = max(v->m->list_h, h);
  f32 y = v->scroll_y;
  if (top < y) y = top;
  else if (top + h > y + list_h) y = top + h - list_h;
  y = max(y, 0.0f);
  if (y != v->scroll_y) {
    v->scroll_y = y;
    v->scroll_seq++;
  }
  if (v->restore.active && v->restore.viewport == RestoreViewport::FollowCursor) v->restore.follow_seq = v->scroll_seq;
}

void set_scroll(FolderView* v, f32 y) {
  v->scroll_y = max(y, 0.0f);
}

// The largest scroll offset the rows allow.
static f32 scroll_limit(const FolderView* v) { return max(0.0f, (f32)v->view.len * v->m->row_h - v->m->list_h); }

// ---------------------------------------------------------------------------------------------
// Views and listings

static void on_batch(FolderView* v, Slice<const fs::Entry> batch);
static void on_done(FolderView* v, const fs::ListResult& r);
static void on_change(FolderView* v, Slice<const fs::Change> changes);

// Preference keys stay sorted, so lookup on navigation is logarithmic.
static i32 compare_folder_paths(Str a, Str b, bool fold_case = false) {
  (void)fold_case;
  while (a.len() > 1 && is_separator(a[a.len() - 1])) a = Str(a.ptr, a.len() - 1);
  while (b.len() > 1 && is_separator(b[b.len() - 1])) b = Str(b.ptr, b.len() - 1);
  for (usize i = 0; i < min(a.len(), b.len()); i++) {
    char x = a[i], y = b[i];
    if (x == y) continue;
#if IW_OS_WINDOWS
    if (fold_case && x >= 'A' && x <= 'Z') x += 'a' - 'A';
    if (fold_case && y >= 'A' && y <= 'Z') y += 'a' - 'A';
    if (x == '/') x = '\\';
    if (y == '/') y = '\\';
#endif
    if (x != y) return (u8)x < (u8)y ? -1 : 1;
  }
  return a.len() < b.len() ? -1 : a.len() > b.len() ? 1 : 0;
}

bool same_path(Str a, Str b) { return compare_folder_paths(a, b, true) == 0; }

static u32 folder_sort_index(const Array<FolderSort>& prefs, Str key) {
  u32 lo = 0, hi = prefs.len;
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (compare_folder_paths(prefs[mid].key.str(), key) < 0) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// Name ascending: the order of a folder without a choice.
static bool default_sort(fs::SortOptions sort) { return sort.by == fs::SortBy::Name && !sort.descending; }

// keep_default: Name ascending is stored too (a choice picked while a rename runs, which its on_done
// must not replace; see sorts_moving), not removed.
static void remember_sort(Array<FolderSort>& prefs, Str key, fs::SortOptions sort, u64 sequence = 0, bool keep_default = false) {
  u32 i = folder_sort_index(prefs, key);
  bool found = i < prefs.len && compare_folder_paths(prefs[i].key.str(), key) == 0;
  if (default_sort(sort) && !keep_default) {
    if (found) prefs.remove(i);
  } else if (found) {
    prefs[i].order = sort;
    prefs[i].sequence = sequence;
  } else prefs.insert(i, FolderSort{String(key), sort, sequence});
}

// Operations that take the sort choices of the folders they move with them (rename_sort_root).
static bool moves_sorts(const OpRecord* r) {
  return r->kind == fs::OpKind::Rename || (r->undoing && r->kind == fs::OpKind::Move);
}

static bool sorts_moving(const Model* m) {
  for (const OpRecord* r : m->ops)
    if (r->op && moves_sorts(r)) return true;
  return false;
}

// Choices stored at key since a rename started (OpRecord::sort_sequence) are not the ones it replaces.
static bool picked_since(const Array<FolderSort>& prefs, Str key, u64 since) {
  u32 i = folder_sort_index(prefs, key);
  return i < prefs.len && compare_folder_paths(prefs[i].key.str(), key) == 0 && prefs[i].sequence > since;
}

static bool under_sort_root(Str path, Str root) {
  return path.len() >= root.len() && (path.len() == root.len() || is_separator(path[root.len()])) &&
         compare_folder_paths(sub(path, 0, root.len()), root) == 0;
}

template<typename F> static void each_sort_view(Model* m, F visit) {
  for (Tab* t : m->tabs) {
    if (t->view) visit(t->view);
    if (t->pending) visit(t->pending);
  }
  for (FolderView* v : m->closing_sorts) visit(v);
}

static String moved_sort_path(Str path, Str from, Str to) {
  String target(to);
  target.append(sub(path, from.len()));
  return target;
}

// A later choice under to goes with the rename, unless it was picked there since the rename started.
static void rename_newer_keys(PendingSort& choice, Str from, Str to, const Array<FolderSort>& prefs, u64 since) {
  for (u32 i = choice.newer_keys.len; i--;) {
    Str key = choice.newer_keys[i].str();
    if (under_sort_root(key, from)) choice.newer_keys[i] = moved_sort_path(key, from, to);
    else if (under_sort_root(key, to) && !picked_since(prefs, key, since)) choice.newer_keys.remove_swap(i);
  }
}

static void defer_moved_sort(FolderView* v) {
  auto& waiting = v->m->moved_sorts;
  MovedSort next{String(v->renamed_sort_path.str()), v->sort, move(v->pending_sort)};
  v->pending_sort.sequence = 0;
  for (MovedSort& w : waiting) {
    if (compare_folder_paths(w.path.str(), next.path.str()) != 0) continue;
    if (next.pending.sequence > w.pending.sequence) w = move(next);
    return;
  }
  waiting.push(move(next));
}

// Native keys survive renames; only path-keyed overrides can have an absolute path prefix. since: the
// renaming operation's OpRecord::sort_sequence.
static void rename_sort_root(Model* m, Str from, Str to, u64 since) {
  if (!from.len() || !to.len() || from == to) return;
  Array<FolderSort>& prefs = m->folder_sorts;
  for (u32 i = m->moved_sorts.len; i--;) {
    MovedSort& w = m->moved_sorts[i];
    if (under_sort_root(w.path.str(), from)) w.path = moved_sort_path(w.path.str(), from, to);
    else if (under_sort_root(w.path.str(), to)) {
      m->moved_sorts.remove_swap(i);
      continue;
    }
    rename_newer_keys(w.pending, from, to, prefs, since);
  }
  each_sort_view(m, [&](FolderView* v) {
    Str key = v->sort_key();
    rename_newer_keys(v->pending_sort, from, to, prefs, since);
    if (under_sort_root(key, from)) {
      v->renamed_sort_path = moved_sort_path(key, from, to);
      // The worker may not have opened the old spelling yet. Its eventual ID cannot bind this choice.
      if (v->pending_sort.sequence) defer_moved_sort(v);
    } else if (under_sort_root(key, to) && v->pending_sort.sequence <= since) {
      // This listing predates the incoming subtree. Its old destination choice no longer owns the
      // spelling (one picked since the rename started stays, like the stored ones below).
      v->pending_sort = {};
    }
  });
  Array<FolderSort> moved, picked;
  u32 kept = 0;
  for (u32 i = 0; i < prefs.len; i++) {
    Str path = prefs[i].key.str();
    if (under_sort_root(path, from)) {
      moved.push({moved_sort_path(path, from, to), prefs[i].order, prefs[i].sequence});
    } else if (!under_sort_root(path, to)) {
      if (kept != i) prefs[kept] = move(prefs[i]);
      kept++;
    } else if (prefs[i].sequence > since) picked.push(move(prefs[i]));
  }
  // A choice picked under to since the rename started stays there, unless one moved there is later.
  for (FolderSort& p : picked) {
    u32 at = folder_sort_index(moved, p.key.str());
    if (at == moved.len || compare_folder_paths(moved[at].key.str(), p.key.str()) != 0) moved.insert(at, move(p));
    else if (p.sequence > moved[at].sequence) moved[at] = move(p);
  }
  // Both subsequences retained their relative order; merge once, including large subtrees.
  u32 add = moved.len, end = kept + add;
  prefs.resize(end);
  while (add) {
    if (kept && compare_folder_paths(prefs[kept - 1].key.str(), moved[add - 1].key.str()) > 0)
      prefs[--end] = move(prefs[--kept]);
    else prefs[--end] = move(moved[--add]);
  }
  // Tabs may have listed the new paths before the choices moved there (a watch that followed the
  // folder, a tab opened there): they now show what a new tab there would. Only moved choices and the
  // ones picked there since the rename started remain under to; where none does, the older choice such
  // a tab took was dropped above, and it goes back to the default order.
  bool resorted = false;
  each_sort_view(m, [&](FolderView* v) {
    Str key = v->sort_key();
    if (!v->sort_ready || !under_sort_root(key, to)) return;
    u32 i = folder_sort_index(prefs, key);
    bool stored = i < prefs.len && compare_folder_paths(prefs[i].key.str(), key) == 0;
    fs::SortOptions order = stored ? prefs[i].order : fs::SortOptions{};
    if (v->sort.by == order.by && v->sort.descending == order.descending) return;
    v->sort = order;
    sort_items(v);
    build_view(v);
    sync_rows(v);
    reveal_cursor(v);
    resorted = true;
  });
  if (resorted) notify(m, ChangedRows | ChangedSelection | ChangedScroll | ChangedSettings);
}

static FolderView* view_create(Model* m, Tab* t, Str path) {
  ArenaScope scope(scratch());
  path = absolute_folder_path(scratch(), path);
  FolderView* v = heap_new<FolderView>();
  v->m = m;
  v->tab = t;
  v->id = m->next_id++;
  set_string(v->path, path);
  for (u32 i = 0; i < m->moved_sorts.len; i++) {
    MovedSort& w = m->moved_sorts[i];
    if (compare_folder_paths(w.path.str(), path) != 0) continue;
    v->sort = w.order;
    v->pending_sort = move(w.pending);
    m->moved_sorts.remove_swap(i);
    break;
  }
  v->t_start = m->host.now();
  v->listing = fs::list({.path = path,
                         .watch = true,
                         .directory_identity = true,
                         .on_batch = [v](fs::Listing*, Slice<const fs::Entry> b) { on_batch(v, b); },
                         .on_done = [v](fs::Listing*, const fs::ListResult& r) { on_done(v, r); },
                         .on_change = [v](fs::Listing*, Slice<const fs::Change> c) { on_change(v, c); }});
  return v;
}

static void view_free(FolderView* v) {
  if (v->listing) fs::list_close(v->listing);
  v->listing = nullptr;
  v->items.release();  // the entries go with the listing
  if (v->extra.base) arena_destroy(v->extra);
  heap_delete(v);
}

static void view_close(Model* m, FolderView* v) {
  if (!v) return;
  if (m->rename.active && m->rename.view_id == v->id) m->rename = Edit{};
  if (v->pending_sort.sequence && !m->shut) {
    // Its existing listing can still identify the choice. Never guess an alias or reopen the path.
    v->tab = nullptr;
    m->closing_sorts.push(v);
  } else view_free(v);
}

// The state a history entry keeps of a view.
static void save_state(const FolderView* v, HistoryEntry* h) {
  h->scroll = v->scroll_y;
  h->cursor.clear();
  if (v->cursor_entry) h->cursor.append(v->cursor_entry->name());
  h->selected.clear();
  for (u32 r = 0; r < v->view.len; r++)
    if (v->selected(r)) {
      h->selected.append(v->row(r)->name());
      h->selected.append('\0');
    }
}

static void restore_from(FolderView* v, const HistoryEntry& h) {
  v->restore.active = true;
  v->restore.scroll = h.scroll;
  set_string(v->restore.cursor, h.cursor.str());
  set_string(v->restore.selected, h.selected.str());
}

static const fs::Entry* lookup(FolderView* v, Str name);

// Applies a restore once the listing is complete: selection and cursor by name, then the scroll.
static void apply_restore(FolderView* v) {
  Restore& r = v->restore;
  if (!r.active) return;
  r.active = false;
  Str sel = r.selected.str();
  if (sel.len()) {
    HashMap<Str, u8> names;
    for (usize i = 0; i < sel.len();) {
      isize z = find(sel, '\0', i);
      usize end = z < 0 ? sel.len() : (usize)z;
      names.set(sub(sel, i, end - i), 1);
      i = end + 1;
    }
    for (u32 i = 0; i < v->items.len; i++)
      if (names.contains(v->items[i]->name())) v->marks[i] |= MarkSelected;
  }
  if (r.cursor.len()) {
    for (u32 row = 0; row < v->view.len; row++)
      if (v->row(row)->name() == r.cursor.str()) {
        set_cursor(v, row);
        set_anchor(v, row);
        break;
      }
  }
  if (r.viewport == RestoreViewport::Saved) {
    if (r.scroll >= 0) v->scroll_y = min(r.scroll, scroll_limit(v));
    else reveal_cursor(v);
    v->scroll_seq++;
  }
  summarize(v);
}

static void try_pending(FolderView* v);

static void mark_cut_view(Model* m, FolderView* v);

// The pending view replaces the shown one: history moves, the old view closes.
static void swap_in(Model* m, Tab* t);

static void navigate_failed(Model* m, Tab* t, FolderView* p);

// The folders the tree listed are listed again (the hidden-files setting changed).
static void tree_reload(Model* m);

// Adds a listing batch to the sorted items: the batch is sorted alone and merged in from the back,
// so the items sorted so far are not sorted again (a 100k-entry folder arrives in a few batches).
static void merge_batch(FolderView* v, Slice<const fs::Entry> batch) {
  u32 a = v->items.len, b = (u32)batch.len;
  if (!b) return;
  ArenaScope scope(scratch());
  const fs::Entry** add = arena_array<const fs::Entry*>(scratch(), b);
  for (u32 i = 0; i < b; i++) add[i] = &batch[i];
  const fs::SortOptions& o = v->sort;
  fs::sort({add, b}, o);
  v->items.resize(a + b);
  v->marks.resize(a + b);
  i64 i = (i64)a - 1, j = (i64)b - 1;
  for (i64 k = (i64)(a + b) - 1; j >= 0; k--) {
    if (i >= 0 && entry_cmp(v->items[(u32)i], add[j], o) > 0) {
      v->items[(u32)k] = v->items[(u32)i];
      v->marks[(u32)k] = v->marks[(u32)i];
      i--;
    } else {
      v->items[(u32)k] = add[j];
      v->marks[(u32)k] = 0;
      j--;
    }
  }
}

static void apply_folder_sort(FolderView* source, fs::SortOptions sort, u64 sequence);

// Called before the first merge (or on_done for empty folders). An unproven spelling must not
// borrow another object's preference. Nor should a first delivery undo an early user choice.
static bool resolve_folder_sort(FolderView* v) {
  if (v->sort_ready) return false;
  v->sort_ready = true;
  fs::DirectoryIdentity id = fs::list_directory_identity(v->listing);
  if (id.available() && !v->renamed_sort_path.len())
    snprintf(v->native_sort_key, sizeof v->native_sort_key, "id:%016llx%016llx%016llx",
             (unsigned long long)id.volume, (unsigned long long)id.object_high, (unsigned long long)id.object_low);
  const Array<FolderSort>& prefs = v->m->folder_sorts;
  Str key = v->sort_key();
  u64 pending = v->pending_sort.sequence;
  if (pending) {
    bool superseded = false;
    for (const String& newer : v->pending_sort.newer_keys)
      if (compare_folder_paths(newer.str(), key) == 0) {
        superseded = true;
        break;
      }
    v->pending_sort = {};
    if (!superseded) {
      apply_folder_sort(v, v->sort, pending);
      return true;
    }
    v->sort = {};
  }
  u32 pref = folder_sort_index(prefs, key);
  if (pref == prefs.len || compare_folder_paths(prefs[pref].key.str(), key) != 0 || default_sort(prefs[pref].order))
    return pending != 0;
  v->sort = prefs[pref].order;
  return true;
}

static void finish_closed_sort(FolderView* v) {
  Model* m = v->m;
  resolve_folder_sort(v);
  for (u32 i = 0; i < m->closing_sorts.len; i++)
    if (m->closing_sorts[i] == v) {
      m->closing_sorts.remove_swap(i);
      break;
    }
  view_free(v);
  notify(m, ChangedSettings | ChangedRows | ChangedSelection | ChangedScroll);
}

static void on_batch(FolderView* v, Slice<const fs::Entry> batch) {
  if (!v->tab) return finish_closed_sort(v);
  Model* m = v->m;
  bool sort_changed = resolve_folder_sort(v);
  if (!v->batches++) v->t_first = m->host.now();
  merge_batch(v, batch);
  build_view(v);
  u32 old_cursor = v->cursor;
  sync_rows(v);
  u32 changes = ChangedRows | ChangedSelection;
  if (v->cursor != old_cursor && v->restore.active && v->restore.viewport == RestoreViewport::FollowCursor) {
    reveal_cursor(v);
    changes |= ChangedScroll;
  }
  Tab* t = v->tab;
  if (t->pending == v && !v->refresh) swap_in(m, t);
  if (t->view == v || sort_changed) notify(m, changes | (sort_changed ? ChangedSettings | ChangedScroll : 0u));
}

static void on_done(FolderView* v, const fs::ListResult& r) {
  if (!v->tab) return finish_closed_sort(v);
  Model* m = v->m;
  resolve_folder_sort(v);
  v->t_done = m->host.now();
  v->phase = r.error == fs::Error::None ? Phase::Done : Phase::Failed;
  v->error = r.error;
  v->os_error = r.os_error;
  Tab* t = v->tab;
  if (t->pending == v) {
    if (v->phase == Phase::Failed && !v->items.len && (t->view || v->refresh)) {
      navigate_failed(m, t, v);
      return;
    }
    swap_in(m, t);
  }
  if (t->view != v) return;
  apply_restore(v);
  mark_cut_view(m, v);
  try_pending(v);
  if (v->phase == Phase::Failed)
    statusf(m, true, "Cannot list %.*s: %.*s", (int)v->path.len(), v->path.c_str(), (int)fs::error_text(v->error).len(),
            fs::error_text(v->error).ptr);
  notify(m, ChangedRows | ChangedSelection | ChangedScroll | ChangedNav);
}

// ---- Watcher changes

static void ensure_by_name(FolderView* v) {
  if (v->by_name_ready) return;
  v->by_name_ready = true;
  v->by_name.reserve(v->items.len + 16);
  for (const fs::Entry* e : v->items) v->by_name.set(e->name(), e);
}

// The item's index (binary search in the sort order, then a scan for safety).
static u32 index_of(FolderView* v, const fs::Entry* e) {
  const fs::SortOptions& o = v->sort;
  u32 lo = 0, hi = v->items.len;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (entry_cmp(v->items[mid], e, o) < 0) lo = mid + 1;
    else hi = mid;
  }
  for (u32 i = lo; i < v->items.len && i < lo + 4; i++)
    if (v->items[i] == e) return i;
  for (u32 i = 0; i < v->items.len; i++)
    if (v->items[i] == e) return i;
  return kNoRow;
}

// The entries the watcher reports live in FolderView::extra, which only grows: a write to a file
// whose entry is there updates that entry, any other change takes a copy. Past the bound (twice the
// listing's entries, kExtraFloor at least, kExtraCap at most) the folder is listed again, and the
// new view starts with none. Until it replaces this one, a change that does not fit the reservation
// is skipped (the new listing has it).
#ifndef IW_TEST_FILES_EXTRA_FLOOR
#define IW_TEST_FILES_EXTRA_FLOOR(bytes) (bytes)
#endif
#ifndef IW_TEST_FILES_EXTRA_RESERVE
#define IW_TEST_FILES_EXTRA_RESERVE(bytes) (bytes)
#endif
constexpr usize kExtraFloor = (usize)16 << 20, kExtraCap = (usize)128 << 20, kExtraReserve = (usize)256 << 20;

static usize extra_bound(FolderView* v) {
  usize floor = IW_TEST_FILES_EXTRA_FLOOR(kExtraFloor);
  if (v->extra.pos <= floor) return floor;
  if (!v->extra_limit) {
    usize bytes = 0;
    Slice<const fs::Entry> all = v->listing ? fs::list_entries(v->listing) : Slice<const fs::Entry>{};
    for (usize i = 0; i < all.len; i++) bytes += sizeof(fs::Entry) + all[i].name_len + 1;
    v->extra_limit = min(max(floor, 2 * bytes), kExtraCap);
  }
  return v->extra_limit;
}

// Whether a copy of e fits the reservation of FolderView::extra.
static bool extra_fits(FolderView* v, const fs::Entry& e) {
  if (!v->extra.base) arena_init(v->extra, IW_TEST_FILES_EXTRA_RESERVE(kExtraReserve));
  return align_up(v->extra.pos, alignof(fs::Entry)) + sizeof(fs::Entry) + e.name_len + 1 <= v->extra.reserved;
}

// The entry a change to entry updates where it is: the watcher's entry of its name, of its file.
static fs::Entry* in_place(FolderView* v, const fs::Entry& entry) {
  const fs::Entry** found = v->by_name.find(entry.name());
  if (!found || (*found)->id != entry.id || !v->extra.base) return nullptr;
  uintptr_t p = (uintptr_t)*found, base = (uintptr_t)v->extra.base;
  return p >= base && p < base + v->extra.pos ? (fs::Entry*)*found : nullptr;
}

static const fs::Entry* copy_entry(FolderView* v, const fs::Entry& e) {
  IW_ASSERT(extra_fits(v, e));
  fs::Entry* c = arena_new<fs::Entry>(v->extra, e);
  char* name = arena_array<char>(v->extra, (usize)e.name_len + 1);
  memcpy(name, e.name_ptr, e.name_len);
  name[e.name_len] = 0;
  c->name_ptr = name;
  return c;
}

// The changes of one delivery to the items, made by settle in one pass: the items taken out (out,
// by index), the entries put in with their marks (put, put_marks; at: an entry's slot), and the
// updates to the watcher's entries (written[j] takes writes[j]). Until then every entry keeps its
// sort key, so index_of still finds each item. 1,000 new files take one merge, not 1,000 inserts
// that each move half of 100,000 items.
struct Delivery {
  u8* out = nullptr;
  u32 first_out = kNoRow;
  const fs::Entry** put = nullptr;  // null: taken out again (a file added, then removed)
  u8* put_marks = nullptr;
  u32 puts = 0;
  HashMap<const fs::Entry*, u32> at;
  fs::Entry** written = nullptr;
  const fs::Entry** writes = nullptr;
  u32 write_count = 0;
};

// Takes e out of the items (or out of the delivery's entries put in) and reads its marks; false
// when it is in neither.
static bool take(FolderView* v, Delivery& d, const fs::Entry* e, u8* marks) {
  if (u32* slot = d.at.find(e)) {
    *marks = d.put_marks[*slot];
    d.put[*slot] = nullptr;
    d.at.remove(e);
    return true;
  }
  u32 i = index_of(v, e);
  if (i == kNoRow || d.out[i]) return false;
  d.out[i] = 1;
  d.first_out = min(d.first_out, i);
  *marks = v->marks[i];
  return true;
}

static void put(Delivery& d, const fs::Entry* e, u8 marks) {
  d.at.set(e, d.puts);
  d.put[d.puts] = e;
  d.put_marks[d.puts++] = marks;
}

// Takes the entry named name out of the items; returns its marks (0 when absent) and whether it
// was the cursor's or the anchor's.
static u8 remove_named(FolderView* v, Delivery& d, Str name, bool* was_cursor, bool* was_anchor) {
  const fs::Entry** found = v->by_name.find(name);
  if (!found) return 0;
  const fs::Entry* e = *found;
  u8 marks = 0;
  take(v, d, e, &marks);
  if (was_cursor) *was_cursor |= v->cursor_entry == e;
  if (was_anchor) *was_anchor |= v->anchor_entry == e;
  v->by_name.remove(name);
  v->replaced.remove(e);
  return marks;
}

// Puts entry in the items, in place of the one with its name if any. replaces: a Removed of this
// batch took that name out (on_change), so the entry replaces a row as well. The watcher's entry of
// the same file takes the change where it is (in_place); any other entry is copied (extra_fits).
static const fs::Entry* upsert(FolderView* v, Delivery& d, const fs::Entry& entry, u8 marks, bool cursor, bool anchor,
                               bool replaces) {
  if (fs::Entry* e = in_place(v, entry)) {
    d.written[d.write_count] = e;
    d.writes[d.write_count++] = &entry;
    v->replaced.set(e, ++v->replaced_seq);
    if (cursor) v->cursor_entry = e;
    if (anchor) v->anchor_entry = e;
    u8 had;
    if (take(v, d, e, &had)) put(d, e, marks | had);  // settle sorts it by its new key
    return e;
  }
  bool was_cursor = cursor, was_anchor = anchor;
  replaces |= v->by_name.find(entry.name()) != nullptr;
  marks |= remove_named(v, d, entry.name(), &was_cursor, &was_anchor);
  const fs::Entry* c = copy_entry(v, entry);
  put(d, c, marks);
  v->by_name.set(c->name(), c);
  if (replaces) v->replaced.set(c, ++v->replaced_seq);
  if (was_cursor) v->cursor_entry = c;
  if (was_anchor) v->anchor_entry = c;
  return c;
}

// Makes a delivery's changes to the items: the updates, then one pass that closes the gaps of the
// items taken out, then the entries put in, sorted alone and merged in from the back (as
// merge_batch does). 1,000 new files among 100,000 move each item once.
static void settle(FolderView* v, Delivery& d) {
  for (u32 j = 0; j < d.write_count; j++) {
    fs::Entry* e = d.written[j];
    const char* name = e->name_ptr;
    *e = *d.writes[j];
    e->name_ptr = name;
  }
  u32 n = v->items.len, a = n;
  if (d.first_out != kNoRow) {
    a = d.first_out;
    for (u32 i = d.first_out; i < n; i++) {
      if (d.out[i]) continue;
      IW_TEST_FILES_MOVES(1);
      v->items[a] = v->items[i];
      v->marks[a++] = v->marks[i];
    }
  }
  u32 b = 0;
  for (u32 j = 0; j < d.puts; j++)
    if (d.put[j]) d.put[b++] = d.put[j];
  const fs::SortOptions& o = v->sort;
  fs::sort({d.put, b}, o);
  v->items.resize(a + b);
  v->marks.resize(a + b);
  i64 i = (i64)a - 1, j = (i64)b - 1;
  for (i64 k = (i64)(a + b) - 1; j >= 0; k--) {
    IW_TEST_FILES_MOVES(1);
    if (i >= 0 && entry_cmp(v->items[(u32)i], d.put[j], o) > 0) {
      v->items[(u32)k] = v->items[(u32)i];
      v->marks[(u32)k] = v->marks[(u32)i];
      i--;
    } else {
      v->items[(u32)k] = d.put[j];
      v->marks[(u32)k] = d.put_marks[*d.at.find(d.put[j])];
      j--;
    }
  }
}

// The row that shows the item e, kNoRow when none does: binary searches of the rows, which hold
// item indexes in increasing order in each part filter_rows makes (the rows that contain the filter,
// then the fuzzy ones), or by kind group first in the grid under a Type sort (group_by_kind).
static u32 row_of(FolderView* v, const fs::Entry* e) {
  const fs::Entry** found = v->by_name.find(e->name());
  if (!found || *found != e) return kNoRow;
  u32 i = index_of(v, e);
  if (i == kNoRow) return kNoRow;
  if (!v->filter_applied.len() && v->m->settings.view == ViewMode::Grid && v->sort.by == fs::SortBy::Type) {
    u8 g = (u8)kind_group(e);
    u32 lo = 0, hi = v->view.len;
    while (lo < hi) {
      u32 mid = lo + (hi - lo) / 2, x = v->view[mid];
      u8 gx = (u8)kind_group(v->items[x]);
      if (gx < g || (gx == g && x < i)) lo = mid + 1;
      else hi = mid;
    }
    return lo < v->view.len && v->view[lo] == i ? lo : kNoRow;
  }
  auto search = [&](u32 lo, u32 hi) {
    u32 end = hi;
    while (lo < hi) {
      u32 mid = lo + (hi - lo) / 2;
      if (v->view[mid] < i) lo = mid + 1;
      else hi = mid;
    }
    return lo < end && v->view[lo] == i ? lo : kNoRow;
  };
  u32 r = search(0, v->substring_rows);
  return r != kNoRow ? r : search(v->substring_rows, v->view.len);
}

static const fs::Entry* lookup(FolderView* v, Str name) {
  if (v->by_name_ready) {
    const fs::Entry** e = v->by_name.find(name);
    return e ? *e : nullptr;
  }
  for (const fs::Entry* e : v->items)
    if (e->name() == name) return e;
  return nullptr;
}

// A delivery of writes to files whose watcher entries stay where they are (a log being written
// among 100,000 files sorted by name) changes no row: the entries are updated, and the selection's
// bytes take the size changes of the selected files, without a pass over the rows. False, having
// changed nothing, for any other delivery: another kind of change, the first write to a listed
// file (it takes a copy), a folder or hidden flag that changes, a write that moves the entry in the
// sort order (sorted by size, a file that grows past the next one: its row moves), or a selected
// file whose size changes while some selected items do not show (only rows count).
static bool write_in_place(FolderView* v, Slice<const fs::Change> changes) {
  u32 k = (u32)changes.len;
  if (!k) return false;
  ArenaScope scope(scratch());
  fs::Entry** at = arena_array<fs::Entry*>(scratch(), k);
  u32* index = arena_array<u32>(scratch(), k);
  for (u32 j = 0; j < k; j++) {
    const fs::Change& c = changes[j];
    if (c.kind != fs::ChangeKind::Modified) return false;
    fs::Entry* e = in_place(v, c.entry);
    if (!e || ((e->flags ^ c.entry.flags) & (fs::EntryDir | fs::EntryHidden))) return false;
    u32 i = index_of(v, e);
    if (i == kNoRow) return false;
    bool selected = v->marks[i] & MarkSelected;
    if (selected && !e->is_dir() && e->size != c.entry.size && v->selection.count != v->sel_items) return false;
    at[j] = e;
    index[j] = i;
  }
  // Written in order (one file twice: the second write wins), then each against its neighbors.
  fs::Entry* old = arena_array<fs::Entry>(scratch(), k);
  for (u32 j = 0; j < k; j++) {
    fs::Entry* e = at[j];
    old[j] = *e;
    *e = changes[j].entry;
    e->name_ptr = old[j].name_ptr;
  }
  const fs::SortOptions& o = v->sort;
  u32 n = v->items.len;
  for (u32 j = 0; j < k; j++) {
    u32 i = index[j];
    if ((i > 0 && entry_cmp(v->items[i - 1], v->items[i], o) > 0) ||
        (i + 1 < n && entry_cmp(v->items[i], v->items[i + 1], o) > 0)) {
      for (u32 r = k; r-- > 0;) *at[r] = old[r];
      return false;
    }
  }
  // Kept: every selected file shows (checked above), so the bytes count each size change. A
  // selected 100 KB log that grows to 200 KB adds 100 KB; deselected, it takes 200 KB away.
  for (u32 j = 0; j < k; j++) {
    fs::Entry* e = at[j];
    if ((v->marks[index[j]] & MarkSelected) && !e->is_dir()) v->selection.bytes += changes[j].entry.size - old[j].size;
    v->replaced.set(e, ++v->replaced_seq);
  }
  check_selection(v);
  return true;
}

// Any other delivery: its changes in order, then one pass over the items (settle) and one rebuild.
// The row at the top of the list stays where it is while rows come and go above it.
static void apply_changes(FolderView* v, Slice<const fs::Change> changes) {
  f32 h = v->m->row_h;
  const fs::Entry* top = nullptr;
  f32 top_offset = 0;
  if (v->scroll_y > 0 && v->view.len) {
    u32 r = min((u32)(v->scroll_y / h), v->view.len - 1);
    top = v->row(r);
    top_offset = v->scroll_y - (f32)r * h;
  }
  ArenaScope scope(scratch());
  u32 k = (u32)changes.len;
  Delivery d;
  d.out = (u8*)arena_alloc_zero(scratch(), v->items.len + 1, 1);
  d.put = arena_array<const fs::Entry*>(scratch(), k + 1);
  d.put_marks = arena_array<u8>(scratch(), k + 1);
  d.written = arena_array<fs::Entry*>(scratch(), k + 1);
  d.writes = arena_array<const fs::Entry*>(scratch(), k + 1);
  // The names a Removed of this batch took out. One that comes back in the same batch is a file
  // saved over the row (an editor renames its temporary file over it): a cursor that stayed at its
  // row shows the new file, which replaces the old one as an Added over a listed name does.
  HashMap<Str, u8> gone;
  for (const fs::Change& c : changes) {
    switch (c.kind) {
      case fs::ChangeKind::Added:
      case fs::ChangeKind::Modified: {
        if (!in_place(v, c.entry) && !extra_fits(v, c.entry)) break;  // listed again: the new view has it
        const fs::Entry* old = lookup(v, c.entry.name());
        const fs::Entry* now = upsert(v, d, c.entry, 0, false, false, gone.contains(c.entry.name()));
        if (top && top == old) top = now;
        break;
      }
      case fs::ChangeKind::Removed: {
        const fs::Entry* old = lookup(v, c.entry.name());
        remove_named(v, d, c.entry.name(), nullptr, nullptr);
        if (old) gone.set(c.entry.name(), 1);
        if (top && top == old) top = nullptr;
        break;
      }
      case fs::ChangeKind::Renamed: {
        if (!extra_fits(v, c.entry)) break;
        bool cursor = false, anchor = false;
        const fs::Entry* old = lookup(v, c.old_name);
        u8 marks = remove_named(v, d, c.old_name, &cursor, &anchor);
        const fs::Entry* now = upsert(v, d, c.entry, marks, cursor, anchor, gone.contains(c.entry.name()));
        if (top && top == old) top = now;
        break;
      }
      default: break;
    }
  }
  settle(v, d);
  build_view(v);
  sync_rows(v);
  u32 r = top ? row_of(v, top) : kNoRow;
  if (r != kNoRow) {
    f32 y = (f32)r * h + top_offset;
    if (y != v->scroll_y) {
      v->scroll_y = y;
      v->scroll_seq++;
    }
  }
}

static void start_refresh(Model* m, Tab* t);
static void folder_gone(Model* m, FolderView* v);
static void folder_moved(Model* m, FolderView* v, Str path);

static void on_change(FolderView* v, Slice<const fs::Change> changes) {
  Model* m = v->m;
  for (const fs::Change& c : changes) {
    if (c.kind == fs::ChangeKind::Rescan) {
      if (v->tab->view == v && !v->tab->pending) start_refresh(m, v->tab);
      else if (v->tab->view == v && !v->tab->pending->refresh) v->refresh_skipped = true;  // see navigate_failed
      return;
    }
    if (c.kind == fs::ChangeKind::Gone) {
      folder_gone(m, v);
      return;
    }
    if (c.kind == fs::ChangeKind::Moved) folder_moved(m, v, c.entry.name());
  }
  ensure_by_name(v);
  if (!write_in_place(v, changes)) apply_changes(v, changes);
  if (v->scroll_y > scroll_limit(v)) {
    v->scroll_y = scroll_limit(v);
    v->scroll_seq++;
  }
  try_pending(v);
  if (v->extra.pos > extra_bound(v) && v->tab->view == v && !v->tab->pending) start_refresh(m, v->tab);
  if (v->tab->view == v) notify(m, ChangedRows | ChangedSelection | ChangedScroll);
}

// Selects (and maybe renames) the item an operation made, once it shows. One placed over an item of
// its name may show only after the watcher reports the row replaced gone, in a batch of its own:
// that row is selected meanwhile (it passes its selection on when the item replaces it in one batch).
static void try_pending(FolderView* v) {
  if (!v->pending_name.len()) return;
  Str name = v->pending_name.str();
  for (u32 r = 0; r < v->view.len; r++) {
    const fs::Entry* e = v->row(r);
    if (e->name() != name) continue;
    if (e == v->pending_replaced) return;
    clear_selection(v);
    v->marks[v->view[r]] |= MarkSelected;
    set_cursor(v, r);
    set_anchor(v, r);
    reveal_cursor(v);
    summarize(v);
    Model* m = v->m;
    if (!v->pending_replaced && v->pending_id && e->id && e->id != v->pending_id) {
      v->pending_replaced = e;
      notify(m, ChangedSelection | ChangedScroll);
      return;
    }
    bool rename = v->pending_rename;
    v->pending_name.clear();
    v->pending_rename = false;
    v->pending_id = 0;
    v->pending_replaced = nullptr;
    if (rename && v->tab->view == v && active_view(m) == v) rename_start(m);
    notify(m, ChangedSelection | ChangedScroll);
    return;
  }
}

// ---------------------------------------------------------------------------------------------
// Tabs and navigation

static void swap_in(Model* m, Tab* t) {
  FolderView* p = t->pending;
  if (!p) return;
  FolderView* old = t->view;
  // A new navigation puts the folder left into the back history (back and forward moved the
  // history when they started; a refresh shows the same entry; a folder gone goes onto no stack).
  if (old && !p->refresh && !t->pending_back) {
    if (!old->gone) {
      HistoryEntry h;
      set_string(h.path, old->path.str());
      save_state(old, &h);
      t->back.push(move(h));
    }
    t->forward.clear();
  }
  t->view = p;
  t->pending = nullptr;
  t->pending_back = false;
  // A new folder starts unfiltered (its rows were built without the filter).
  if (p->clears_filter) {
    p->clears_filter = false;
    if (t == active_tab(m)) m->filter.clear();
  }
  view_close(m, old);
  notify(m, ChangedTabs | ChangedNav | ChangedRows | ChangedSelection | ChangedScroll | ChangedEdit);
  mark_cut_view(m, p);
}

static void discard_pending(Model* m, Tab* t) {
  if (!t->pending) return;
  view_close(m, t->pending);
  t->pending = nullptr;
  t->pending_back = false;
}

// The nearest folder above path that still exists: its parent, listed (a failure goes up again).
// False at the top.
static bool climb_from(Model* m, Tab* t, Str path) {
  Str parent = fs::path_parent(path);
  if (!parent.len() || parent == path) return false;
  String p(parent);
  navigate_tab(m, t, p.str());
  if (t->pending) t->pending->climb = true;
  return true;
}

// A navigation (or refresh) whose listing failed before any row: the shown folder stays, unless it
// is gone (deleted while this listed): then the tab goes up from it.
static void navigate_failed(Model* m, Tab* t, FolderView* p) {
  fs::Error err = p->error;
  String path(p->path.str());
  bool refreshing = p->refresh, clears = p->clears_filter;
  bool climb = p->climb;
  t->pending = nullptr;
  t->pending_back = false;
  view_close(m, p);
  bool gone = t->view && t->view->gone;
  if (refreshing && !gone) return;  // the folder shown stays as it is
  // Gone with the folder it was in (a folder above deleted): up again, to the nearest that exists.
  if (climb && err == fs::Error::NotFound && climb_from(m, t, path.str())) return;
  // A file's path: its folder, with the cursor on it.
  if (err == fs::Error::NotDir) {
    Str parent = fs::path_parent(path.str());
    if (parent.len()) {
      navigate_tab(m, t, parent);
      if (t->pending) {
        t->pending->clears_filter = clears;
        t->pending->restore.active = true;
        set_string(t->pending->restore.cursor, fs::path_name(path.str()));
        t->pending->restore.selected.append(fs::path_name(path.str()));
        t->pending->restore.selected.append('\0');
      }
      return;
    }
  }
  if (!refreshing)
    statusf(m, true, "Cannot open %.*s: %.*s", (int)path.len(), path.c_str(), (int)fs::error_text(err).len(),
            fs::error_text(err).ptr);
  if (gone && !climb && climb_from(m, t, t->view->path.str())) return;
  // A Rescan or a move of the folder shown came while this listed: it is listed again now.
  if (!gone && t->view && t->view->refresh_skipped) start_refresh(m, t);
  notify(m, ChangedNav | ChangedTabs);
}

static Tab* tab_new(Model* m) {
  Tab* t = heap_new<Tab>();
  t->id = m->next_id++;
  return t;
}

static void tab_destroy(Model* m, Tab* t) {
  discard_pending(m, t);
  view_close(m, t->view);
  t->view = nullptr;
  heap_delete(t);
}

Tab* active_tab(Model* m) { return m->tabs.len ? m->tabs[min(m->active, m->tabs.len - 1)] : nullptr; }

FolderView* active_view(Model* m) {
  Tab* t = active_tab(m);
  return t ? t->view : nullptr;
}

Tab* find_tab(Model* m, u32 id) {
  for (Tab* t : m->tabs)
    if (t->id == id) return t;
  return nullptr;
}

Str tab_path(const Tab* t) {
  if (t->view) return t->view->path.str();
  if (t->pending) return t->pending->path.str();
  return {};
}

Str tab_title(const Tab* t) { return fs::path_name(tab_path(t)); }

// Lists path for the tab, to show it at its first batch; clears_filter: the filter clears then.
static void open_in_tab(Model* m, Tab* t, Str path, bool clears_filter) {
  if (!path.len()) return;
  m->address.active = false;
  discard_pending(m, t);
  FolderView* p = view_create(m, t, path);
  p->clears_filter = clears_filter;
  t->pending = p;
  t->pending_back = false;
  if (!t->view) swap_in(m, t);  // nothing shown yet: show it as it comes
  notify(m, ChangedNav | ChangedTabs | ChangedEdit);
}

// A navigation it replaces still clears the filter when its folder shows.
void navigate_tab(Model* m, Tab* t, Str path) { open_in_tab(m, t, path, t->pending && t->pending->clears_filter); }

void navigate(Model* m, Str path) {
  clear_status(m);
  // A new folder starts unfiltered, once it shows: a navigation that fails keeps the filter.
  if (Tab* t = active_tab(m)) open_in_tab(m, t, path, true);
}

bool can_go_back(const Tab* t) { return t->back.len > 0; }
bool can_go_forward(const Tab* t) { return t->forward.len > 0; }

// Back and forward move the history at once (a second press goes further while the first listing
// runs); the pending view shows the entry's folder with its state restored.
static void go_history(Model* m, bool back) {
  Tab* t = active_tab(m);
  if (!t) return;
  Array<HistoryEntry>& from = back ? t->back : t->forward;
  Array<HistoryEntry>& to = back ? t->forward : t->back;
  if (!from.len) return;
  clear_status(m);
  // The folder being left: the shown one (a pending navigation never showed), unless it is gone.
  if (t->view) {
    HistoryEntry h;
    if (t->pending && t->pending_back) {
      // A back or forward still listing: its entry goes over, not the shown folder.
      set_string(h.path, t->pending->path.str());
      h.scroll = t->pending->restore.scroll;
      set_string(h.cursor, t->pending->restore.cursor.str());
      set_string(h.selected, t->pending->restore.selected.str());
    } else if (!t->view->gone) {
      set_string(h.path, t->view->path.str());
      save_state(t->view, &h);
      h.from_view = t->view->id;  // folder_gone takes it out if the folder goes while this lists
    }
    if (h.path.len()) to.push(move(h));
  }
  HistoryEntry e = move(from.last());
  from.pop();
  m->address.active = false;
  discard_pending(m, t);
  FolderView* p = view_create(m, t, e.path.str());
  restore_from(p, e);
  p->clears_filter = true;  // as a navigation does
  t->pending = p;
  t->pending_back = true;
  if (!t->view) swap_in(m, t);
  notify(m, ChangedNav | ChangedTabs | ChangedEdit);
}

void go_back(Model* m) { go_history(m, true); }
void go_forward(Model* m) { go_history(m, false); }

void go_up(Model* m) {
  Tab* t = active_tab(m);
  if (!t || !t->view) return;
  Str path = t->view->path.str();
  Str parent = fs::path_parent(path);
  if (!parent.len() || parent == path) return;
  String from(fs::path_name(path));
  navigate(m, parent);
  if (t->pending) {
    t->pending->restore.active = true;
    set_string(t->pending->restore.cursor, from.str());
    t->pending->restore.selected.append(from.str());
    t->pending->restore.selected.append('\0');
  }
}

static void start_refresh(Model* m, Tab* t) {
  FolderView* v = t->view;
  if (!v) return;
  v->refresh_skipped = false;
  discard_pending(m, t);
  FolderView* p = view_create(m, t, v->path.str());
  p->refresh = true;
  HistoryEntry h;
  save_state(v, &h);
  restore_from(p, h);
  t->pending = p;
}

void refresh(Model* m) {
  clear_status(m);
  if (Tab* t = active_tab(m)) start_refresh(m, t);
}

void commit_pending(Model* m, Tab* t) {
  if (t && t->pending && !t->pending->refresh) swap_in(m, t);
}

static void forget_view(Array<HistoryEntry>* stack, u32 view_id) {
  for (u32 i = 0; i < stack->len;)
    if ((*stack)[i].from_view == view_id) stack->remove(i);
    else i++;
}

// The watch saw the shown folder deleted. A navigation still listing (Back and Forward too) goes on
// and shows instead (if it fails, navigate_failed goes up from here); else the tab goes up.
static void folder_gone(Model* m, FolderView* v) {
  Tab* t = v->tab;
  if (t->view != v || v->gone) return;
  v->gone = true;
  statusf(m, false, "%.*s is gone", (int)v->path.len(), v->path.c_str());
  // The entry Back or Forward saved of it when it started comes out of the history.
  forget_view(&t->back, v->id);
  forget_view(&t->forward, v->id);
  notify(m, ChangedNav);
  if (t->pending && !t->pending->refresh) return;
  climb_from(m, t, v->path.str());
}

// An operation renamed or moved the folder v shows (or one above it), and its watch followed it to
// path: the tab shows it there, listed again (its changes went unseen meanwhile), as it was.
static void folder_moved(Model* m, FolderView* v, Str path) {
  set_string(v->path, path);
  Tab* t = v->tab;
  if (t->view == v && (!t->pending || t->pending->refresh)) start_refresh(m, t);
  else if (t->view == v) v->refresh_skipped = true;  // a navigation lists: see navigate_failed
  notify(m, ChangedNav | ChangedTabs);
}

Tab* tab_open(Model* m, Str path, bool activate) {
  bool switching = activate && m->tabs.len > 0;
  if (switching) clear_status(m);
  Tab* t = tab_new(m);
  u32 at = m->tabs.len ? min(m->active + 1, m->tabs.len) : 0;
  m->tabs.insert(at, t);
  if (activate || m->tabs.len == 1) m->active = at;
  else if (at <= m->active && m->tabs.len > 1) m->active++;
  if (activate && m->filter.len()) m->filter.clear();
  navigate_tab(m, t, path);
  notify(m, ChangedTabs | ChangedNav | ChangedRows | ChangedSelection | ChangedScroll | ChangedEdit);
  return t;
}

static void reset_active_filter(Model* m) {
  m->filter.clear();
  if (FolderView* v = active_view(m); v && v->filter_applied.len()) {
    build_view(v);
    sync_rows(v);
  }
}

void tab_close(Model* m, u32 index) {
  if (m->tabs.len <= 1 || index >= m->tabs.len) return;
  bool closing_active = m->active == index;
  if (closing_active) clear_status(m);
  Tab* t = m->tabs[index];
  m->tabs.remove(index);
  if (m->active > index || m->active >= m->tabs.len) m->active = m->active ? m->active - 1 : 0;
  // Its menu goes with it (not to another tab, nor to the folder's menu).
  if (m->menu.open && m->menu.tab_id == t->id) {
    m->menu.open = false;
    notify(m, ChangedMenu);
  }
  tab_destroy(m, t);
  m->address.active = false;
  if (closing_active) reset_active_filter(m);
  notify(m, ChangedTabs | ChangedNav | ChangedRows | ChangedSelection | ChangedScroll | ChangedEdit);
}

void tab_activate(Model* m, u32 index) {
  if (index >= m->tabs.len || index == m->active) return;
  clear_status(m);
  m->active = index;
  m->address.active = false;
  if (m->rename.active) m->rename = Edit{};
  reset_active_filter(m);
  notify(m, ChangedTabs | ChangedNav | ChangedRows | ChangedSelection | ChangedScroll | ChangedEdit);
}

void tab_cycle(Model* m, i32 step) {
  if (m->tabs.len < 2) return;
  i32 n = (i32)m->tabs.len;
  tab_activate(m, (u32)((((i32)m->active + step) % n + n) % n));
}

void tab_move(Model* m, u32 from, u32 to) {
  if (from >= m->tabs.len || to >= m->tabs.len || from == to) return;
  Tab* active = active_tab(m);
  Tab* t = m->tabs[from];
  m->tabs.remove(from);
  m->tabs.insert(to, t);
  for (u32 i = 0; i < m->tabs.len; i++)
    if (m->tabs[i] == active) m->active = i;
  notify(m, ChangedTabOrder);
}

TabState tab_state(Model* m, u32 id) {
  Tab* t = find_tab(m, id);
  if (!t) return TabState::Gone;
  if (!t->view || t->pending || t->view->phase == Phase::Listing) return TabState::Listing;
  return t->view->phase == Phase::Failed ? TabState::Failed : TabState::Listed;
}

bool tab_switch_pair(Model* m, u32 a_id, u32 b_id) {
  u32 a = m->tabs.len, b = m->tabs.len;
  for (u32 i = 0; i < m->tabs.len; i++) {
    if (m->tabs[i]->id == a_id) a = i;
    if (m->tabs[i]->id == b_id) b = i;
  }
  if (a >= m->tabs.len || b >= m->tabs.len) return false;
  tab_activate(m, m->active == a ? b : a);
  return true;
}

TabBench tab_switch_bench(Model* m, const TabBenchLoop& loop, Array<f64>* samples, TabBenchPair* pair,
                          const TabBenchRun& run) {
  Tab* first = active_tab(m);
  if (!first) return TabBench::Missing;
  u32 a = first->id;
  String path(tab_path(first));
  String parent(fs::path_parent(path.str()));
  if (!parent.len()) return TabBench::Missing;
  u32 first_view = first->view ? first->view->id : 0;
  Tab* second = tab_open(m, parent.str());
  u32 b = second->id;
  String path_b(tab_path(second));
  if (pair) *pair = {{a, b}, {first_view, second->view ? second->view->id : 0}};
  // A tab whose folder is gone goes up to the folder above (folder_gone), in the same task as its
  // failed listing when the watch found it missing: showing another folder fails the run too.
  auto elsewhere = [m](u32 id, Str at) {
    Tab* t = find_tab(m, id);
    FolderView* v = t ? (t->pending ? t->pending : t->view) : nullptr;
    return v && !same_path(v->path.str(), at);
  };
  // A clock that stops never reaches the timeout or min_ns: kStill reads in a row with the same time
  // stop the run (a real one moves across each idle and each frame).
  constexpr u32 kStill = 1000;
  u64 seen = loop.now();
  u32 still = 0;
  auto read = [&] {
    u64 now = loop.now();
    still = now == seen ? still + 1 : 0;
    seen = now;
    return now;
  };
  // Both listed (either may close meanwhile: a key, a frame).
  u64 end = seen + run.timeout_ns;
  for (;;) {
    TabState sa = tab_state(m, a), sb = tab_state(m, b);
    if (sa == TabState::Gone || sb == TabState::Gone) return TabBench::Closed;
    if (sa == TabState::Failed || sb == TabState::Failed || elsewhere(a, path.str()) || elsewhere(b, path_b.str()))
      return TabBench::Failed;
    if (sa == TabState::Listed && sb == TabState::Listed) break;
    if (!loop.alive()) return TabBench::Interrupted;
    if (read() > end) return TabBench::Timeout;
    if (still >= kStill) return TabBench::ClockStalled;
    loop.idle();
  }
  loop.frame();
  if (!find_tab(m, a) || !find_tab(m, b)) return TabBench::Closed;
  if (loop.check && !loop.check()) return TabBench::Invalid;
  // The first switch warms up (back to the first tab), unsampled; the samples' time counts from its
  // check, where the caller's CPU windows start (a pause before that counted toward min_ns but not
  // toward the windows, #386). Then out and back: the run stops only on the first tab, after a pair
  // (before switch i, i - 1 were sampled).
  u64 began = 0, last = 0;
  for (u32 i = 0;; i++) {
    if (i % 2 && i > run.switches && last - began >= run.min_ns) return TabBench::Done;
    if (i > run.max_switches) return TabBench::SwitchCap;
    if (!loop.alive()) return TabBench::Interrupted;
    u64 t = read();
    if (!tab_switch_pair(m, a, b)) return TabBench::Closed;
    loop.frame();
    last = read();
    if (still >= kStill) return TabBench::ClockStalled;
    if (!find_tab(m, a) || !find_tab(m, b)) return TabBench::Closed;  // the frame closed one
    if (loop.check && !loop.check()) return TabBench::Invalid;
    if (i) samples->push((f64)(i64)(last - t) * 1e-6);
    else began = read();
  }
}

Str tab_bench_name(TabBench s) {
  switch (s) {
    case TabBench::Done: return "done";
    case TabBench::Missing: return "missing";
    case TabBench::Timeout: return "timeout";
    case TabBench::Failed: return "failed";
    case TabBench::Closed: return "closed";
    case TabBench::Interrupted: return "interrupted";
    case TabBench::ClockStalled: return "clock-stalled";
    case TabBench::SwitchCap: return "switch-cap";
    case TabBench::Invalid: return "invalid";
  }
  return "";
}

Tab* tab_duplicate(Model* m, u32 index) {
  if (index >= m->tabs.len) return nullptr;
  String path(tab_path(m->tabs[index]));
  tab_activate(m, index);
  return tab_open(m, path.str());
}

// Closes the tabs at [from, to) but the active one (callers activate the one they keep first).
static void tab_close_range(Model* m, u32 from, u32 to) {
  Tab* keep = active_tab(m);
  to = min(to, m->tabs.len);
  if (!keep || from >= to) return;
  for (u32 i = to; i-- > from;) {
    Tab* t = m->tabs[i];
    if (t == keep) continue;
    m->tabs.remove(i);
    tab_destroy(m, t);
  }
  for (u32 i = 0; i < m->tabs.len; i++)
    if (m->tabs[i] == keep) m->active = i;
  notify(m, ChangedTabs | ChangedNav);
}

void tab_close_others(Model* m, u32 index) {
  if (index >= m->tabs.len) return;
  tab_activate(m, index);
  tab_close_range(m, 0, m->tabs.len);
}

void tab_close_right(Model* m, u32 index) {
  if (index >= m->tabs.len) return;
  if (m->active > index) tab_activate(m, index);
  tab_close_range(m, index + 1, m->tabs.len);
}

static void open_row_one(Model* m, u32 row, bool new_tab) {
  FolderView* v = active_view(m);
  if (!v || row >= v->count()) return;
  const fs::Entry* e = v->row(row);
  ArenaScope scope(scratch());
  Str path = fs::path_join(scratch(), v->path.str(), e->name());
  if (e->is_dir()) {
    String p(path);
    if (new_tab) tab_open(m, p.str(), false);
    else navigate(m, p.str());
    return;
  }
  if (!m->host.open || !m->host.open(path)) statusf(m, true, "Cannot open %.*s", (int)e->name_len, e->name_ptr);
}

void open_row(Model* m, u32 row, bool new_tab) {
  clear_status(m);
  open_row_one(m, row, new_tab);
}

void open_selection(Model* m) {
  FolderView* v = active_view(m);
  if (!v || v->cursor == kNoRow) return;
  clear_status(m);
  if (v->row(v->cursor)->is_dir() || !v->selection.count) {
    open_row_one(m, v->cursor, false);
    return;
  }
  // Files: each selected one opens (a selected folder would navigate away: only the cursor's does).
  u32 opened = 0;
  for (u32 r = 0; r < v->count() && opened < 32; r++)
    if (v->selected(r) && !v->row(r)->is_dir()) {
      open_row_one(m, r, false);
      opened++;
    }
}

// ---------------------------------------------------------------------------------------------
// Sorting, filtering, hidden files

fs::SortOptions active_sort(Model* m) {
  FolderView* v = active_view(m);
  return v ? v->sort : fs::SortOptions{};
}

static void apply_folder_sort(FolderView* source, fs::SortOptions sort, u64 sequence) {
  Model* m = source->m;
  Str key = source->sort_key();
  if (!key.len()) {
    source->sort = sort;
    return;
  }
  // Name ascending picked at a folder's path while a rename runs must outlast its on_done, which
  // replaces the choices at its new path stored before it started.
  bool keep_default = default_sort(sort) && !source->native_sort_key[0] && sorts_moving(m);
  remember_sort(m->folder_sorts, key, sort, sequence, keep_default);
  auto note_newer = [&](PendingSort& choice) {
    if (!choice.sequence || sequence <= choice.sequence) return;
    for (const String& k : choice.newer_keys)
      if (compare_folder_paths(k.str(), key) == 0) return;
    choice.newer_keys.push(String(key));
  };
  for (MovedSort& w : m->moved_sorts) note_newer(w.pending);
  each_sort_view(m, [&](FolderView* v) {
    note_newer(v->pending_sort);
    if (!v->sort_ready || compare_folder_paths(v->sort_key(), key) != 0 ||
        (v->sort.by == sort.by && v->sort.descending == sort.descending)) return;
    v->sort = sort;
    sort_items(v);
    build_view(v);
    sync_rows(v);
    reveal_cursor(v);
  });
}

static void persist_schedule(Model* m);

static void tags_changed(Model* m) {
  FolderView* v = active_view(m);
  if (v && starts_with(v->filter_applied.str(), "tag:")) {
    build_view(v);
    sync_rows(v);
    reveal_cursor(v);
  }
  if (m->tags.dirty && m->tags.file.len()) persist_schedule(m);
  notify(m, ChangedRows | ChangedSelection | ChangedScroll);
}

// A tag click while tags.db opens (TagStore::loading), or an operation's result then (tag_receipt):
// applied in order once it is open (tags_opened).
struct TagPending {
  String path;  // a click: the tag it adds there
  u32 tag = 0;
  bool receipt = false;  // a result: what apply_tag_results reads, its paths in data
  fs::OpKind kind = fs::OpKind::Copy;
  Array<String> sources;
  fs::OpResult res;
  Arena data{};
  ~TagPending() { arena_destroy(data); }
};

constexpr Str kTagsUnreadable = "Cannot edit tags: the tag index is unreadable or invalid";

void toggle_tag(Model* m, Str path, u32 tag) {
  if (!path.len() || tag >= IW_COUNT(kTagNames)) return;
  if (m->tags.loading) {
    TagPending* p = heap_new<TagPending>();
    p->path.append(path);
    p->tag = tag;
    m->tag_pending.push(p);
  } else if (!m->tags.set(path, (u8)(m->tags.get(path) ^ (1u << tag)))) {
    set_status(m, kTagsUnreadable, true);
    return;
  }
  // An edit can concern a Keep Both name not known at launch. Observe future placements,
  // never derive their destinations from the requested paths.
  for (OpRecord* r : m->ops)
    if (r->op && (r->kind == fs::OpKind::Copy || r->kind == fs::OpKind::Move || r->kind == fs::OpKind::Restore))
      fs::op_record_transfers(r->op);
  if (!m->tags.loading) tags_changed(m);
}

void set_sort(Model* m, fs::SortBy by, bool descending) {
  FolderView* v = active_view(m);
  if (!v) return;
  clear_status(m);
  fs::SortOptions sort = v->sort;
  sort.by = by;
  sort.descending = descending;
  u64 sequence = ++m->sort_sequence;
  if (!v->sort_ready) {
    v->sort = sort;
    v->pending_sort.sequence = sequence;
    v->pending_sort.newer_keys.clear();
    if (v->renamed_sort_path.len()) defer_moved_sort(v);
    notify(m, ChangedSettings);
  } else {
    bool changed = v->sort.by != by || v->sort.descending != descending;
    apply_folder_sort(v, sort, sequence);
    if (changed) notify(m, ChangedRows | ChangedSelection | ChangedScroll | ChangedSettings);
  }
}

void sort_by_column(Model* m, Column c) {
  fs::SortBy by = c == Column::Modified ? fs::SortBy::Modified
                  : c == Column::Type   ? fs::SortBy::Type
                  : c == Column::Size   ? fs::SortBy::Size
                                        : fs::SortBy::Name;
  const fs::SortOptions& s = active_sort(m);
  // Dates and sizes start with the newest and largest, like Explorer's.
  bool desc = s.by == by ? !s.descending : (by == fs::SortBy::Modified || by == fs::SortBy::Size);
  set_sort(m, by, desc);
}

void set_filter(Model* m, Str text) {
  if (m->filter.str() == text) return;
  clear_status(m);
  set_string(m->filter, text);
  // Typed while a navigation lists: it filters the folder that opens.
  if (Tab* t = active_tab(m); t && t->pending) t->pending->clears_filter = false;
  FolderView* v = active_view(m);
  if (v) {
    v->restore.active = false;
    ArenaScope scope(scratch());
    Str folded = fold_text(scratch(), text);
    Str old = v->filter_applied.str();
    if (old.len() && folded.len() > old.len() && starts_with(folded, old) && v->fuzzy_applied == m->fuzzy &&
        starts_with(folded, "tag:") == starts_with(old, "tag:")) {
      // The text grew: only the rows that matched can match.
      u32 n = v->items.len;
      u8* cand = (u8*)arena_alloc_zero(scratch(), n + 1, 1);
      for (u32 i : v->view) cand[i] = 1;
      filter_rows(v, folded, m->fuzzy, cand);
    } else {
      filter_rows(v, folded, m->fuzzy, nullptr);
    }
    sync_rows(v);
    // The best match under the cursor: the first row, at the top.
    if (folded.len() && v->view.len) {
      set_cursor(v, 0);
      set_anchor(v, 0);
    }
    if (v->scroll_y > scroll_limit(v) || folded.len()) {
      v->scroll_y = folded.len() ? 0 : scroll_limit(v);
      v->scroll_seq++;
    }
    reveal_cursor(v);
    summarize(v);
  }
  notify(m, ChangedRows | ChangedSelection | ChangedScroll | ChangedEdit);
}

void set_fuzzy(Model* m, bool on) {
  if (m->fuzzy == on) return;
  clear_status(m);
  m->fuzzy = on;
  if (FolderView* v = active_view(m)) {
    build_view(v);
    sync_rows(v);
  }
  notify(m, ChangedRows | ChangedSelection | ChangedEdit);
}

void set_show_hidden(Model* m, bool on) {
  if (m->settings.show_hidden == on) return;
  clear_status(m);
  m->settings.show_hidden = on;
  tree_reload(m);
  for (Tab* t : m->tabs) {
    FolderView* views[] = {t->view, t->pending};
    for (FolderView* v : views) {
      if (!v) continue;
      build_view(v);
      sync_rows(v);
      if (v == active_view(m)) reveal_cursor(v);
    }
  }
  notify(m, ChangedRows | ChangedSelection | ChangedScroll | ChangedSettings);
}

void set_column_width(Model* m, Column c, f32 w) {
  w = column_width(c, w);
  if (m->settings.widths[(u32)c] == w) return;
  m->settings.widths[(u32)c] = w;
  notify(m, ChangedSettings);
}

void set_sidebar_width(Model* m, f32 w) {
  w = clamp(w, 140.0f, 600.0f);
  if (m->settings.sidebar == w && m->settings.sidebar_custom) return;
  m->settings.sidebar = w;
  m->settings.sidebar_custom = true;
  notify(m, ChangedSettings);
}

void set_view_mode(Model* m, ViewMode mode) {
  if (m->settings.view == mode) return;
  clear_status(m);
  m->settings.view = mode;
  m->focus_list_seq++;
  for (Tab* t : m->tabs) {
    FolderView* views[] = {t->view, t->pending};
    for (FolderView* v : views)
      if (v && v->sort.by == fs::SortBy::Type) {
        build_view(v);
        sync_rows(v);
      }
  }
  notify(m, ChangedSettings | ChangedScroll | ChangedFocus);
}

void set_preview(Model* m, bool on) {
  if (m->settings.preview == on) return;
  clear_status(m);
  m->settings.preview = on;
  notify(m, ChangedSettings);
}

// ---------------------------------------------------------------------------------------------
// Selection and keyboard

void click_row(Model* m, u32 row, u8 mods) {
  FolderView* v = active_view(m);
  if (!v || row >= v->count()) return;
  clear_status(m);
  v->restore.active = false;
  if (mods & ClickRange) {
    u32 a = v->anchor != kNoRow ? v->anchor : (v->cursor != kNoRow ? v->cursor : row);
    if (mods & ClickToggle) select_rows(v, a, row);
    else select_range(v, a, row);
    if (v->anchor == kNoRow) set_anchor(v, a);
    set_cursor(v, row);
  } else if (mods & ClickToggle) {
    toggle_row(v, row);
    set_cursor(v, row);
    set_anchor(v, row);
  } else {
    select_only(v, row);
    set_cursor(v, row);
    set_anchor(v, row);
  }
  check_selection(v);
  notify(m, ChangedSelection);
}

void click_empty(Model* m) {
  FolderView* v = active_view(m);
  if (!v) return;
  clear_status(m);
  v->restore.active = false;
  clear_selection(v);
  check_selection(v);
  notify(m, ChangedSelection);
}

void move_cursor(Model* m, u32 row, bool extend, bool keep) {
  FolderView* v = active_view(m);
  if (!v || !v->count()) return;
  clear_status(m);
  if (v->restore.active) {
    // Keep the new cursor in view as batches arrive. Only a selection-changing move supersedes the saved names.
    v->restore.viewport = RestoreViewport::FollowCursor;
    v->restore.cursor.clear();
    if (extend || !keep) v->restore.selected.clear();
  }
  row = min(row, v->count() - 1);
  if (extend) {
    u32 a = v->anchor != kNoRow ? v->anchor : (v->cursor != kNoRow ? v->cursor : row);
    select_range(v, a, row);
    if (v->anchor == kNoRow) set_anchor(v, a);
    set_cursor(v, row);
  } else if (keep) {
    set_cursor(v, row);
  } else {
    select_only(v, row);
    set_cursor(v, row);
    set_anchor(v, row);
  }
  reveal_cursor(v);
  check_selection(v);
  notify(m, ChangedSelection | ChangedScroll);
}

void cursor_key(Model* m, CursorMove k, bool extend, bool keep) {
  FolderView* v = active_view(m);
  if (!v || !v->count()) return;
  u32 n = v->count();
  u32 page = max(1u, (u32)(m->list_h / m->row_h) - 1);
  u32 c = v->cursor, to = 0;
  if (c == kNoRow) {
    to = k == CursorMove::End ? n - 1 : 0;
  } else {
    switch (k) {
      case CursorMove::Up: to = c ? c - 1 : 0; break;
      case CursorMove::Down: to = min(c + 1, n - 1); break;
      case CursorMove::PageUp: to = c > page ? c - page : 0; break;
      case CursorMove::PageDown: to = min(c + page, n - 1); break;
      case CursorMove::Home: to = 0; break;
      case CursorMove::End: to = n - 1; break;
    }
  }
  move_cursor(m, to, extend, keep);
}

void toggle_cursor(Model* m) {
  FolderView* v = active_view(m);
  if (!v) return;
  v->typed.clear();  // Windows sends Ctrl+Space's space as text too: it ends the typing, it is not typed
  if (v->cursor == kNoRow) return;
  clear_status(m);
  v->restore.active = false;
  toggle_row(v, v->cursor);
  set_anchor(v, v->cursor);
  check_selection(v);
  notify(m, ChangedSelection);
}

void select_all(Model* m) {
  FolderView* v = active_view(m);
  if (!v) return;
  clear_status(m);
  v->restore.active = false;
  IW_TEST_FILES_VISIT(v->view.len);
  for (u32 i : v->view) v->marks[i] |= MarkSelected;
  if (v->cursor == kNoRow && v->count()) set_cursor(v, 0);
  summarize(v);
  notify(m, ChangedSelection);
}

void select_none(Model* m) { click_empty(m); }

void type_select(Model* m, Str text) {
  FolderView* v = active_view(m);
  if (!v || !v->count() || !text.len()) return;
  u64 now = m->host.now();
  if (now - v->typed_at > 1000000000ull) v->typed.clear();
  // A space starts no prefix: it is the Space key's text (the platform sends it with the key). In a
  // prefix it is part of the name ("my f").
  if (!v->typed.len() && text == " ") return;
  clear_status(m);
  v->typed_at = now;
  v->typed.append(text);
  ArenaScope scope(scratch());
  Str f = fold_text(scratch(), v->typed.str());
  // One letter typed again and again cycles through the names starting with it.
  u32 first;
  usize first_len = utf8_decode(f.ptr, f.len(), &first);
  bool same = true;
  for (usize i = 0; i < f.len();) {
    u32 cp;
    i += utf8_decode(f.ptr + i, f.len() - i, &cp);
    same &= cp == first;
  }
  Str prefix = same ? sub(f, 0, first_len) : f;
  u32 n = v->count();
  u32 start = v->cursor == kNoRow ? 0 : (same ? v->cursor + 1 : v->cursor);
  for (u32 k = 0; k < n; k++) {
    u32 r = (start + k) % n;
    if (name_starts_with(v->row(r)->name(), prefix)) {
      move_cursor(m, r, false, false);
      return;
    }
  }
}

Slice<const Str> selected_paths(Model* m, Arena& a, bool or_cursor) {
  FolderView* v = active_view(m);
  if (!v) return {};
  u32 n = v->selection.count;
  if (!n && (!or_cursor || v->cursor == kNoRow)) return {};
  Str* out = arena_array<Str>(a, max(n, 1u));
  u32 k = 0;
  if (n) {
    for (u32 r = 0; r < v->count() && k < n; r++)
      if (v->selected(r)) out[k++] = fs::path_join(a, v->path.str(), v->row(r)->name());
  } else {
    out[k++] = fs::path_join(a, v->path.str(), v->row(v->cursor)->name());
  }
  return {out, k};
}

// ---------------------------------------------------------------------------------------------
// Operations

OpRecord* find_op(Model* m, u32 op_id) {
  for (OpRecord* r : m->ops)
    if (r->id == op_id) return r;
  return nullptr;
}

static FolderView* view_of_path(Model* m, Str path) {
  for (Tab* t : m->tabs)
    if (t->view && t->view->path.str() == path) return t->view;
  return nullptr;
}

static void op_progress(Model* m, u32 id, const fs::OpProgress& p) {
  OpRecord* r = find_op(m, id);
  if (!r) return;
  r->bytes_done = p.bytes_done;
  r->bytes_total = p.bytes_total;
  r->items_done = p.items_done;
  r->items_total = p.items_total;
  r->scanning = p.scanning;
  set_string(r->current, p.current);
  notify(m, ChangedOps);
}

static void op_conflict(Model* m, u32 id, const fs::OpConflict& c) {
  if (OpRecord* r = find_op(m, id)) r->conflicted = true;
  ConflictPrompt& p = m->conflicts.emplace();
  p.changed_copy = c.changed_copy;
  p.op_id = id;
  set_string(p.source, c.source);
  set_string(p.target, c.target);
  p.source_entry = c.source_entry;
  p.target_entry = c.target_entry;
  p.source_entry.name_ptr = p.target_entry.name_ptr = nullptr;
  p.source_entry.name_len = p.target_entry.name_len = 0;
  notify(m, ChangedDialog | ChangedOps);
}

static Str op_verb(fs::OpKind k) {
  switch (k) {
    case fs::OpKind::CreateFolder: return "create";
    case fs::OpKind::Rename: return "rename";
    case fs::OpKind::Copy: return "copy";
    case fs::OpKind::Move: return "move";
    case fs::OpKind::Trash: return "move to the trash";
    case fs::OpKind::Restore: return "restore";
    case fs::OpKind::Delete: return "delete";
  }
  return "do";
}

static void mark_cut(Model* m);

static void save_leaves(UndoEntry& e, Slice<const fs::OpRemaining> leaves) {
  for (const auto& leaf : leaves) {
    UndoLeaf& copy = e.leaves.emplace();
    copy.root.append(leaf.root);
    copy.source.append(leaf.source);
    copy.entry = leaf.entry;
    for (u64 id : leaf.folders) copy.folders.push(id);
  }
}

// What undoes an operation (also one cancelled or failed midway): the items it placed whole, where
// they went and what they were then, or what went to the trash. Items skipped, failed, or put over
// or into one that was there are not undone.
static void record_undo(Model* m, const OpRecord* r, const fs::OpResult& res) {
  if (r->undoing || r->no_undo) return;
  UndoEntry e;
  e.kind = r->kind;
  e.op = r->id;
  switch (r->kind) {
    case fs::OpKind::Trash:
      for (u32 i = 0; i < res.trashed.len && i < r->sources.len; i++) {
        if (!res.trashed[i].len()) continue;
        e.from.push(String(r->sources[i].str()));
        e.to.push(String(res.trashed[i]));
      }
      break;
    case fs::OpKind::Rename:
    case fs::OpKind::CreateFolder:
    case fs::OpKind::Copy:
    case fs::OpKind::Move:
      for (const fs::OpPlaced& p : res.placed) {
        if (p.existing || (r->kind == fs::OpKind::Move && !p.leaves.len)) continue;
        save_leaves(e, p.leaves);
        e.from.push(String(p.source));
        e.to.push(String(p.path));
        e.expect.push(p.entry);
      }
      break;
    default: return;
  }
  if (!e.to.len) return;
  if (m->undo.len >= kUndoMax) m->undo.remove(0);
  m->undo.push(move(e));
}

static void retire_cut_paths(Model* m, const OpRecord* r, Slice<const Str> completed) {
  if (r->cut_gen != m->cut_gen || r->clip_seq != m->cut_seq || !completed.len || !m->cut_paths.len) return;
  // Both lists are in source order: one pass drops the moved paths.
  u32 k = 0, j = 0;
  for (u32 i = 0; i < m->cut_paths.len; i++) {
    if (j < completed.len && completed[j] == m->cut_paths[i].str()) {
      j++;
      continue;
    }
    if (k != i) m->cut_paths[k] = move(m->cut_paths[i]);
    k++;
  }
  if (k != m->cut_paths.len) {
    m->cut_paths.resize(k);
    m->cut_reduced = true;
    mark_cut(m);
    notify(m, ChangedRows);
  }
}

static void finish_undo(Model* m, OpRecord* r, const fs::OpResult& res) {
  for (u32 n = 0; n < m->undo.len; n++) {
    UndoEntry& e = m->undo[n];
    if (e.in_flight != r) continue;
    e.in_flight = nullptr;
    if (res.remaining.len || res.completed_sources.len) {
      e.leaves.clear();
      save_leaves(e, res.remaining);
    }
    u32 kept = 0, j = 0;
    for (u32 i = 0; i < e.to.len; i++) {
      if (j < res.completed_sources.len && res.completed_sources[j] == e.to[i].str()) {
        j++;
        continue;
      }
      if (kept != i) {
        e.to[kept] = move(e.to[i]);
        e.from[kept] = move(e.from[i]);
        if (e.expect.len) e.expect[kept] = e.expect[i];
      }
      kept++;
    }
    if (!kept) m->undo.remove(n);
    else {
      e.to.resize(kept);
      e.from.resize(kept);
      if (e.expect.len) e.expect.resize(kept);
    }
    return;
  }
}

static Str tag_root(Str path) {
  Str name = fs::path_name(path);  // drops trailing separators while retaining volume roots
  return name.len() ? sub(path, 0, (usize)(name.ptr - path.ptr) + name.len()) : path;
}

static Array<TaggedPath> tag_tree(const TagStore& tags, Str root) {
  root = tag_root(root);
  Array<TaggedPath> rows;
  if (u8 mask = tags.get(root)) rows.push({String(root), mask});
  String prefix = tag_folder_prefix(root);
  tags.under(prefix.str(), [&](TagRow hit) { rows.push({String(hit.path), hit.mask}); });
  return rows;
}

static bool clear_tag_tree(TagStore& tags, Str path) {
  bool changed = false;
  for (const TaggedPath& rec : tag_tree(tags, path)) changed |= tags.set(rec.path.str(), 0);
  return changed;
}

static bool below_copied_link(Str path, Slice<const Str> links) {
  for (Str link : links)
    if (path.len() > link.len() && is_separator(path[link.len()]) && !tag_path_compare(sub(path, 0, link.len()), link)) return true;
  return false;
}

static bool transfer_tag_tree(TagStore& tags, fs::OpKind kind, Str from, Str to, bool subtree, Slice<const Str> links = {}) {
  if (!from.len()) return clear_tag_tree(tags, to);
  Str source = tag_root(from), target = tag_root(to);
  if (!tag_path_compare(source, target)) return false;
  Array<TaggedPath> src = tag_tree(tags, source);
  bool changed = clear_tag_tree(tags, target);
  for (const TaggedPath& rec : src) {
    Str path = rec.path.str();
    if (kind != fs::OpKind::Copy) changed |= tags.set(path, 0);
    if (path.len() != source.len() && (!subtree || below_copied_link(path, links))) continue;
    ArenaScope scope(scratch());
    Str suffix = sub(path, source.len());
    if (suffix.len() && is_separator(suffix[0])) suffix = sub(suffix, 1);
    Str dest = suffix.len() ? fs::path_join(scratch(), target, suffix) : target;
    changed |= tags.set(dest, rec.mask);
  }
  return changed;
}

static bool tag_subtree(u32 flags) {
  return (flags & fs::EntryDir) && !(flags & (fs::EntryLink | fs::EntryJunction));
}

// The worker delivers transfers in sequence order. Only the directory itself merges its tags;
// every successful child has already applied its own receipt, even when a sibling was skipped.
// kind and sources: the operation's (OpRecord).
static bool apply_tag_results(TagStore& tags, fs::OpKind kind, const Array<String>& sources, const fs::OpResult& res) {
  if (!tags.count()) return false;
  bool changed = false;
  for (usize i = 0; i < res.transfers.len; i++) {
    const fs::OpTransfer& t = res.transfers[i];
    IW_ASSERT(!i || res.transfers[i - 1].sequence < t.sequence);
    if (t.merged_dir) {
      Str source = tag_root(t.source), target = tag_root(t.actual_destination);
      u8 mask = tags.get(source);
      if (!mask || !tag_path_compare(source, target)) continue;
      if (kind != fs::OpKind::Copy && !t.partial_move) changed |= tags.set(source, 0);
      changed |= tags.set(target, (u8)(tags.get(target) | mask));
    } else {
      changed |= transfer_tag_tree(tags, t.partial_move ? fs::OpKind::Copy : kind, t.source, t.actual_destination,
                                   !t.incomplete_dir && tag_subtree(t.flags), t.link_roots);
      if (t.partial_move)
        for (Str retired : t.partial_move->retired_roots) changed |= clear_tag_tree(tags, retired);
    }
  }
  if (kind == fs::OpKind::Rename || kind == fs::OpKind::CreateFolder)
    for (const fs::OpPlaced& p : res.placed)
      changed |= transfer_tag_tree(tags, kind, p.source, p.path, tag_subtree(p.entry.flags));
  if (kind == fs::OpKind::Trash) {
    for (u32 i = 0; i < res.trashed.len && i < sources.len; i++)
      if (res.trashed[i].len()) changed |= transfer_tag_tree(tags, kind, sources[i].str(), res.trashed[i], true);
    for (Str path : res.completed_sources) changed |= clear_tag_tree(tags, path);
  }
  if (kind == fs::OpKind::Delete && !res.cancelled && !res.failed && !res.skipped && res.error == fs::Error::None)
    for (const String& src : sources) changed |= clear_tag_tree(tags, src.str());
  return changed;
}

static bool apply_tag_results(TagStore& tags, const OpRecord& r, const fs::OpResult& res) {
  return apply_tag_results(tags, r.kind, r.sources, res);
}

// What apply_tag_results reads of an operation that ended while tags.db opened, copied: the
// result's paths live only through on_done.
static TagPending* tag_receipt(const OpRecord& r, const fs::OpResult& res) {
  TagPending* p = heap_new<TagPending>();
  p->receipt = true;
  p->kind = r.kind;
  for (const String& s : r.sources) p->sources.push(String(s.str()));
  Arena& a = p->data;
  auto path = [&](Str s) {
    if (!s.len()) return Str();
    char* c = arena_array<char>(a, s.len());
    memcpy(c, s.ptr, s.len());
    return Str(c, s.len());
  };
  auto paths = [&](Slice<const Str> list) {
    Str* out = list.len ? arena_array<Str>(a, list.len) : nullptr;
    for (usize i = 0; i < list.len; i++) out[i] = path(list[i]);
    return Slice<const Str>(out, list.len);
  };
  fs::OpResult& o = p->res;
  o.error = res.error;
  o.cancelled = res.cancelled;
  o.done = res.done, o.skipped = res.skipped, o.failed = res.failed;
  fs::OpTransfer* t = res.transfers.len ? arena_array<fs::OpTransfer>(a, res.transfers.len) : nullptr;
  for (usize i = 0; i < res.transfers.len; i++) {
    t[i] = res.transfers[i];
    t[i].source = path(t[i].source);
    t[i].actual_destination = path(t[i].actual_destination);
    t[i].link_roots = paths(t[i].link_roots);
    if (const fs::OpPartialMove* moved = t[i].partial_move)
      t[i].partial_move = arena_new<fs::OpPartialMove>(a, fs::OpPartialMove{paths(moved->retired_roots)});
  }
  o.transfers = {t, res.transfers.len};
  fs::OpPlaced* placed = res.placed.len ? arena_array<fs::OpPlaced>(a, res.placed.len) : nullptr;
  for (usize i = 0; i < res.placed.len; i++) {
    placed[i] = {};
    placed[i].source = path(res.placed[i].source);
    placed[i].path = path(res.placed[i].path);
    placed[i].entry.flags = res.placed[i].entry.flags;
  }
  o.placed = {placed, res.placed.len};
  o.trashed = paths(res.trashed);
  o.completed_sources = paths(res.completed_sources);
  return p;
}

static void release_waiters(Model* m);

// The rest of path below folder ("Drafts\Art"); the whole path when it is not below it.
static Str path_below(Str path, Str folder) {
  while (folder.len() && is_separator(folder[folder.len() - 1])) folder = Str(folder.ptr, folder.len() - 1);
  if (!folder.len() || path.len() <= folder.len() + 1 || !under_sort_root(path, folder)) return path;
  Str rest = sub(path, folder.len());
  while (rest.len() && is_separator(rest[0])) rest = sub(rest, 1);
  return rest.len() ? rest : path;
}

static void op_done(Model* m, u32 id, const fs::OpResult& res) {
  OpRecord* r = find_op(m, id);
  if (!r) return;
  r->op = nullptr;
  r->done = true;
  r->cancelled = res.cancelled;
  r->error = res.error;
  set_string(r->error_path, res.error_path);
  r->completed = res.done;
  r->skipped = res.skipped;
  r->failed = res.failed;
  r->finished_at = m->host.now();
  for (u32 i = 0; i < m->conflicts.len;) {
    if (m->conflicts[i].op_id == id) m->conflicts.remove(i);
    else i++;
  }
  bool tag_changes = false;
  if (m->tags.loading) m->tag_pending.push(tag_receipt(*r, res));
  else tag_changes = apply_tag_results(m->tags, *r, res);
  if (m->shut) return;
  if (moves_sorts(r)) {
    for (const fs::OpPlaced& p : res.placed)
      if (p.entry.is_dir() && !p.existing) rename_sort_root(m, p.source, p.path, r->sort_sequence);
    // Name ascending stays stored only while a rename could replace it (apply_folder_sort).
    if (!sorts_moving(m))
      for (u32 i = m->folder_sorts.len; i--;)
        if (default_sort(m->folder_sorts[i].order)) m->folder_sorts.remove(i);
    persist_schedule(m);
  }
  if (tag_changes) tags_changed(m);
  if (r->undoing) finish_undo(m, r, res);
  // What the operation made gets selected where it shows (the watcher brings it in).
  Str made = res.path;
  if (res.error == fs::Error::None && made.len() &&
      (r->kind == fs::OpKind::Rename || r->kind == fs::OpKind::CreateFolder || r->kind == fs::OpKind::Copy ||
       r->kind == fs::OpKind::Move)) {
    if (FolderView* v = view_of_path(m, fs::path_parent(made))) {
      set_string(v->pending_name, fs::path_name(made));
      v->pending_rename = r->kind == fs::OpKind::CreateFolder;
      v->pending_id = 0;
      v->pending_replaced = nullptr;
      for (const fs::OpPlaced& p : res.placed)
        if (p.existing && p.path == made) v->pending_id = p.entry.id;
      try_pending(v);
    }
  }
  bool quiet = !res.cancelled && res.error == fs::Error::None && !res.failed;
  record_undo(m, r, res);
  // Cut files moved where they were pasted are no longer cut (unless something was cut or copied
  // since); once all moved, the clipboard (if it still holds them) empties and the app that cut
  // them hears of it.
  String moved;
  if (r->cut_paste) {
    u32 n = r->sources.len, completed = (u32)res.completed_sources.len;
    bool mine = r->cut_gen == m->cut_gen;
    retire_cut_paths(m, r, res.completed_sources);
    if (completed == n && quiet && m->host.clipboard_cut_pasted) m->host.clipboard_cut_pasted(r->clip_seq);
    if (completed == n) moved.appendf("Moved %u item%s", n, n == 1 ? "" : "s");
    else moved.appendf("Moved %u of %u items", completed, n);
    if (res.skipped) moved.appendf(", %u skipped", res.skipped);
    if (quiet && mine) set_status(m, moved.str(), false);
  } else if (r->undoing && (quiet || res.cancelled)) {
    Str outcome = res.completed_sources.len == r->sources.len ? Str("Undone") :
                  res.done ? Str("Partially undone") : Str("Nothing undone");
    set_status(m, outcome, false);
  }
  if (!quiet && !res.cancelled) {
    Str why = fs::error_text(res.error);
    String held;
    if (res.error == fs::Error::OpenBelow && res.held.len()) {
      // A folder of ours kept it (a tab still reading it from a slow share).
      Str below = path_below(res.held, fs::path_parent(res.error_path));
      held.appendf("%.*s is open in another tab", (int)below.len(), below.ptr);
      why = held.str();
    }
    Str what = fs::path_name(res.error_path);
    if (moved.len()) moved.append("; ");
    if (r->undoing && res.done)
      statusf(m, true, "Partially undone: %.*s", (int)why.len(), why.ptr);
    else if (r->undoing && res.error == fs::Error::Busy && what.len())
      statusf(m, true, "Not undone: %.*s changed since", (int)what.len(), what.ptr);
    else if (moved.len())
      statusf(m, true, "%.*scannot move %.*s: %.*s", (int)moved.len(), moved.c_str(), (int)what.len(), what.ptr,
              (int)why.len(), why.ptr);
    else if (r->kind == fs::OpKind::Trash && res.error == fs::Error::Unsupported)
      statusf(m, true, "%u item%s could not go to the trash (Shift+Delete deletes for good)", res.failed, res.failed == 1 ? "" : "s");
    else if (what.len())
      statusf(m, true, "Cannot %.*s %.*s: %.*s", (int)op_verb(r->kind).len(), op_verb(r->kind).ptr, (int)what.len(), what.ptr,
              (int)why.len(), why.ptr);
    else
      statusf(m, true, "Cannot %.*s: %.*s", (int)op_verb(r->kind).len(), op_verb(r->kind).ptr, (int)why.len(), why.ptr);
  }
  // Finished operations leave the panel unless something went wrong.
  if (quiet || res.cancelled) {
    for (u32 i = 0; i < m->ops.len; i++)
      if (m->ops[i]->id == id) {
        heap_delete(m->ops[i]);
        m->ops.remove(i);
        break;
      }
  }
  release_waiters(m);  // the earlier operation's confirmed tags are visible before its successors launch
  refresh_volumes(m);  // free space changed
  notify(m, ChangedOps | ChangedDialog);
}

// What an operation's record keeps besides its options.
struct OpExtra {
  UndoEntry* undo = nullptr;
  bool no_undo = false;
  bool cut_paste = false;
  u64 clip_seq = 0;
  u32 cut_gen = 0;
};

static bool tagged_scope(const TagStore& tags, Str path) {
  Str root = tag_root(path);
  if (!root.len()) return false;
  if (tags.get(root)) return true;
  String prefix = tag_folder_prefix(root);
  u32 i = tags.lower(prefix.str());
  if (i == tags.count()) return false;
  Str hit = tags.row(i).path;
  return hit.len() >= prefix.len() && !tag_path_compare(sub(hit, 0, prefix.len()), prefix.str());
}

static bool needs_tag_transfers(const TagStore& tags, const fs::OpOptions& o) {
  if (o.kind != fs::OpKind::Copy && o.kind != fs::OpKind::Move && o.kind != fs::OpKind::Restore) return false;
  if (tags.loading) return true;  // its tags are not known yet
  if (!tags.count()) return false;
  // These are the requested scopes, used only to opt in. Never assign a destination from them.
  for (usize i = 0; i < o.sources.len; i++) {
    ArenaScope scope(scratch());
    if (tagged_scope(tags, o.sources[i])) return true;
    Str target = i < o.targets.len ? o.targets[i] : fs::path_join(scratch(), o.target, fs::path_name(o.sources[i]));
    if (tagged_scope(tags, target)) return true;
  }
  return false;
}

static Slice<const Str> str_slice(Arena& a, const Array<String>& list);

// Only a blocked launch must retain its borrowed undo guards, targets and journal until later.
struct QueuedOp {
  Arena data;
  fs::OpOptions options;
  ~QueuedOp() { arena_destroy(data); }

  template<typename T> Slice<T> copy(Slice<const T> s) {
    if (!s.len) return {};
    T* p = arena_array<T>(data, s.len);
    memcpy(p, s.data, s.len * sizeof(T));
    return {p, s.len};
  }
  Str path(Str s) {
    auto p = copy<char>({s.ptr, s.len()});
    return {p.data, p.len};
  }
  QueuedOp(const OpRecord& r, fs::OpOptions o) : options(o) {
    options.sources = str_slice(data, r.sources);
    options.target = r.target.str();
    auto targets = copy(o.targets);
    for (Str& s : targets) s = path(s);
    options.targets = targets;
    auto expect = copy(o.expect);
    for (auto& e : expect) e.name_ptr = nullptr, e.name_len = 0;
    options.expect = expect;
    auto pending = copy(o.pending);
    for (auto& leaf : pending) {
      leaf.root = path(leaf.root);
      leaf.source = path(leaf.source);
      leaf.folders = copy(leaf.folders);
      leaf.entry.name_ptr = nullptr;
      leaf.entry.name_len = 0;
    }
    options.pending = pending;
  }
};

OpRecord::~OpRecord() { if (queued) heap_delete(queued); }

#if IW_OS_WINDOWS
// Scheduling is lexical: normalize only the spellings accepted for a drive or share.
// Never resolve a link, query a volume, or use the user locale for filename case.
// "\\?\C:\a" and "\\.\C:\a" are "C:\a"; "\\?\UNC\server\share" and "\\.\UNC\server\share" are
// "\\server\share".
static Str scope_namespace(Str path, bool* unc) {
  *unc = path.len() >= 2 && is_separator(path[0]) && is_separator(path[1]);
  if (!*unc) return path;
  path = sub(path, 2);
  if (path.len() < 2 || (path[0] != '?' && path[0] != '.') || !is_separator(path[1])) return path;
  path = sub(path, 2);
  *unc = path.len() >= 4 && !tag_path_compare(sub(path, 0, 3), "UNC") && is_separator(path[3]);
  return *unc ? sub(path, 4) : path;
}

static Str scope_component(Str* path) {
  usize i = 0;
  while (i < path->len() && is_separator((*path)[i])) i++;
  usize j = i;
  while (j < path->len() && !is_separator((*path)[j])) j++;
  Str part = sub(*path, i, j - i);
  *path = sub(*path, j);
  return part;
}
#endif

static bool scopes_overlap(Str a, Str b) {
#if IW_OS_WINDOWS
  if (!a.len() || !b.len()) return false;
  bool a_unc, b_unc;
  a = scope_namespace(a, &a_unc);
  b = scope_namespace(b, &b_unc);
  if (a_unc != b_unc) return false;
  for (;;) {
    Str x = scope_component(&a), y = scope_component(&b);
    if (!x.len() || !y.len()) return true;
    if (!tag_path_compare(x, y)) continue;
    ArenaScope scope(scratch());
    if (CompareStringOrdinal(utf8_to_wide(scratch(), x), -1, utf8_to_wide(scratch(), y), -1, TRUE) != CSTR_EQUAL)
      return false;
  }
#else
  a = tag_root(a);
  b = tag_root(b);
  if (a.len() > b.len()) swap(a, b);
  return a.len() && !tag_path_compare(a, sub(b, 0, a.len())) &&
         (a.len() == b.len() || is_separator(a[a.len() - 1]) || is_separator(b[a.len()]));
#endif
}

static OpRecord* earlier_overlap(Model* m, const OpRecord* r) {
  for (OpRecord* other : m->ops) {
    if (other == r) break;
    if (other->done) continue;
    auto overlaps = [&](Str path) {
      for (const String& s : other->sources) if (scopes_overlap(path, s.str())) return true;
      for (const String& s : other->destination_scopes) if (scopes_overlap(path, s.str())) return true;
      return false;
    };
    for (const String& s : r->sources) if (overlaps(s.str())) return other;
    for (const String& s : r->destination_scopes) if (overlaps(s.str())) return other;
  }
  return nullptr;
}

static void start_record(Model* m, OpRecord* r, fs::OpOptions o) {
  o.record_transfers = needs_tag_transfers(m->tags, o);
  r->sort_sequence = m->sort_sequence;
  r->op = fs::op_start(o);
}

static void wait_for_record(OpRecord* r, const OpRecord* blocker) {
  if (r->waiting_for == blocker->id) return;
  r->waiting_for = blocker->id;
  set_string(r->current, "Waiting for ");
  r->current.append(blocker->title.str());
}

static void release_waiters(Model* m) {
  if (m->shut) return;
  for (OpRecord* r : m->ops) {
    if (!r->queued) continue;
    if (OpRecord* blocker = earlier_overlap(m, r)) wait_for_record(r, blocker);
    else {
      r->current.clear();
      r->waiting_for = 0;
      start_record(m, r, r->queued->options);
      heap_delete(r->queued);
      r->queued = nullptr;
    }
  }
}

static OpRecord* op_launch(Model* m, fs::OpOptions o, Str title, const OpExtra& x = {}) {
  o.record_move = o.kind == fs::OpKind::Move && !x.undo && !x.no_undo;
  OpRecord* r = heap_new<OpRecord>();
  r->id = m->next_id++;
  r->kind = o.kind;
  set_string(r->title, title);
  r->started_at = m->host.now();
  for (Str src : o.sources) r->sources.push(String(src));
  set_string(r->target, o.target);
  // Keep Both may choose any free sibling. Reserve the destination folder, including
  // for per-item undo/restore targets, without guessing the ultimately placed paths.
  if (o.targets.len) {
    for (Str target : o.targets) r->destination_scopes.emplace(fs::path_parent(target));
  } else if (o.kind == fs::OpKind::Rename && o.sources.len) {
    r->destination_scopes.emplace(fs::path_parent(o.sources[0]));
  } else if (o.target.len()) {
    r->destination_scopes.emplace(o.kind == fs::OpKind::CreateFolder ? fs::path_parent(o.target) : o.target);
  }
  if (o.kind == fs::OpKind::Copy || o.kind == fs::OpKind::Move) set_string(r->target_dir, o.target);
  r->conflicts = o.conflicts;
  r->undoing = x.undo != nullptr;
  if (x.undo) x.undo->in_flight = r;
  r->no_undo = x.no_undo;
  r->cut_paste = x.cut_paste;
  r->clip_seq = x.clip_seq;
  r->cut_gen = x.cut_gen;
  m->ops.push(r);
  u32 id = r->id;
  o.on_progress = [m, id](fs::Op*, const fs::OpProgress& p) { op_progress(m, id, p); };
  o.on_conflict = [m, id](fs::Op*, const fs::OpConflict& c) { op_conflict(m, id, c); };
  o.on_done = [m, id](fs::Op*, const fs::OpResult& res) { op_done(m, id, res); };
  if (OpRecord* blocker = earlier_overlap(m, r)) {
    r->queued = heap_new<QueuedOp>(*r, o);
    wait_for_record(r, blocker);
  } else start_record(m, r, o);
  u32 changed = ChangedOps;
  if (m->status.len() || m->status_error || m->clipboard_notice) {
    m->status.clear();
    m->status_error = false;
    m->clipboard_notice = false;
    changed |= ChangedStatus;
  }
  notify(m, changed);
  return r;
}

static Str count_label(Arena& a, Slice<const Str> paths) {
  if (paths.len == 1) {
    Str n = fs::path_name(paths[0]);
    char* s = arena_array<char>(a, n.len() + 2);
    s[0] = '"';
    memcpy(s + 1, n.ptr, n.len());
    s[n.len() + 1] = '"';
    return Str(s, n.len() + 2);
  }
  char buf[32];
  int n = snprintf(buf, sizeof buf, "%u items", (unsigned)paths.len);
  char* s = arena_array<char>(a, (usize)n);
  memcpy(s, buf, (usize)n);
  return Str(s, (usize)n);
}

void delete_selection(Model* m, bool permanent) {
  ArenaScope scope(scratch());
  Slice<const Str> paths = selected_paths(m, scratch());
  if (!paths.len) return;
  clear_status(m);
  if (permanent) {
    m->dialog = Dialog{};
    m->dialog.kind = DialogKind::ConfirmDelete;
    for (Str p : paths) m->dialog.paths.push(String(p));
    notify(m, ChangedDialog);
    return;
  }
  Str label = count_label(scratch(), paths);
  String title;
  title.appendf("Moving %.*s to the trash", (int)label.len(), label.ptr);
  op_launch(m, {.kind = fs::OpKind::Trash, .sources = paths}, title.str());
}

void confirm_delete(Model* m) {
  if (m->dialog.kind != DialogKind::ConfirmDelete) return;
  ArenaScope scope(scratch());
  u32 n = m->dialog.paths.len;
  Str* paths = arena_array<Str>(scratch(), max(n, 1u));
  for (u32 i = 0; i < n; i++) paths[i] = m->dialog.paths[i].str();
  Slice<const Str> list(paths, n);
  Str label = count_label(scratch(), list);
  String title;
  title.appendf("Deleting %.*s", (int)label.len(), label.ptr);
  op_launch(m, {.kind = fs::OpKind::Delete, .sources = list}, title.str());
  m->dialog = Dialog{};
  notify(m, ChangedDialog);
}

void rename_start(Model* m) {
  FolderView* v = active_view(m);
  if (!v || v->cursor == kNoRow) return;
  clear_status(m);
  Str name = v->row(v->cursor)->name();
  m->rename = Edit{};
  m->rename.active = true;
  set_string(m->rename.text, name);
  set_string(m->rename.original, name);
  m->rename.view_id = v->id;
  reveal_cursor(v);
  notify(m, ChangedEdit | ChangedRows | ChangedScroll);
}

void rename_set_text(Model* m, Str text) {
  if (!m->rename.active || m->rename.text.str() == text) return;
  set_string(m->rename.text, text);
  notify(m, ChangedEdit);
}

void rename_cancel(Model* m) {
  if (!m->rename.active) return;
  clear_status(m);
  m->rename = Edit{};
  notify(m, ChangedEdit | ChangedRows);
  focus_list(m);
}

void rename_commit(Model* m) {
  if (!m->rename.active) return;
  clear_status(m);
  FolderView* v = active_view(m);
  Str text = trim_spaces(m->rename.text.str());
  if (!v || v->id != m->rename.view_id || text == m->rename.original.str() || !text.len()) {
    rename_cancel(m);
    return;
  }
  for (char c : text)
    if (is_separator(c)) {
      set_status(m, "A name cannot contain a path separator", true);
      return;
    }
  if (text == "." || text == "..") {
    set_status(m, "That name is reserved", true);
    return;
  }
#if IW_OS_WINDOWS
  while (text.len() && (text[text.len() - 1] == '.' || text[text.len() - 1] == ' '))
    text = Str(text.ptr, text.len() - 1);
  if (text.len() && text == m->rename.original.str()) {
    rename_cancel(m);
    return;
  }
#endif
  if (!fs::valid_name(text)) {
    set_status(m, "That name is not valid", true);
    return;
  }
  ArenaScope scope(scratch());
  Str source = fs::path_join(scratch(), v->path.str(), m->rename.original.str());
  String title;
  title.appendf("Renaming \"%.*s\"", (int)m->rename.original.len(), m->rename.original.c_str());
  Str sources[] = {source};
  String target(text);
  set_string(v->pending_name, text);
  v->pending_rename = false;
  v->pending_id = 0;
  v->pending_replaced = nullptr;
  m->rename = Edit{};
  op_launch(m, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = target.str()}, title.str());
  notify(m, ChangedEdit | ChangedRows);
  focus_list(m);
}

void new_folder(Model* m) {
  FolderView* v = active_view(m);
  if (!v) return;
  ArenaScope scope(scratch());
  Str target = fs::path_join(scratch(), v->path.str(), "New folder");
  op_launch(m, {.kind = fs::OpKind::CreateFolder, .target = target, .conflicts = fs::Resolution::KeepBoth}, "Creating a folder");
}

static u64 clip_count(Model* m) { return m->host.clipboard_change_count ? m->host.clipboard_change_count() : 0; }

// Marks the rows of v that the cut holds in one pass: a set of the cut names whose folder is v's,
// then one lookup per row. E.g. Ctrl+A, Ctrl+X on 50,000 files costs 50,000 inserts and 50,000
// lookups, where a scan of the rows for each cut path cost 1,250,025,000 name compares.
// A listing starts with no marks, so a view is marked when it shows and when its listing completes:
// cut a.txt, then F5, Back to its folder or a new tab on it, and a.txt still looks cut.
static void mark_cut_view(Model* m, FolderView* v) {
  for (u32 i = 0; i < v->marks.len; i++) v->marks[i] &= (u8)~MarkCut;
  // Only while the clipboard holds the cut, as clipboard_check tests on focus: e.g. when another
  // app copies text while a rescan of a.txt's folder runs, the rescan shows a.txt unmarked.
  if (!v->items.len || !m->cut_paths.len || clip_count(m) != m->cut_seq) return;
  HashMap<Str, u8> names;
  for (const String& p : m->cut_paths) {
    if (fs::path_parent(p.str()) != v->path.str()) continue;
#ifdef IW_TEST_FILES_CUT_COMPARE
    IW_TEST_FILES_CUT_COMPARE();
#endif
    names.set(fs::path_name(p.str()), 1);
  }
  if (!names.len) return;
  for (u32 i = 0; i < v->items.len; i++) {
#ifdef IW_TEST_FILES_CUT_COMPARE
    IW_TEST_FILES_CUT_COMPARE();
#endif
    if (names.contains(v->items[i]->name())) v->marks[i] |= MarkCut;
  }
}

static void mark_cut(Model* m) {
  for (Tab* t : m->tabs)
    if (t->view) mark_cut_view(m, t->view);
}

static void clipboard_notice(Model* m, const char* action, usize count, const char* noun) {
  m->status.clear();
  m->status.appendf("%s %u %s%s", action, (unsigned)count, noun, count == 1 ? "" : "s");
  m->status_error = false;
  m->clipboard_notice = true;
  m->status_seq++;
  notify(m, ChangedStatus);
}

void copy_selection(Model* m, bool cut) {
  ArenaScope scope(scratch());
  Slice<const Str> paths = selected_paths(m, scratch());
  if (!paths.len) return;
  clear_status(m);
  if (!m->host.clipboard_write || !m->host.clipboard_write(paths, cut)) {
    set_status(m, "Cannot write to the clipboard", true);
    return;
  }
  m->cut_paths.clear();
  if (cut)
    for (Str p : paths) m->cut_paths.push(String(p));
  m->cut_seq = clip_count(m);
  m->cut_gen++;
  m->cut_reduced = false;
  mark_cut(m);
  clipboard_notice(m, cut ? "Cut" : "Copied", paths.len, "item");
  notify(m, ChangedRows);
}

static u32 transfer(Model* m, Slice<const Str> paths, Str target, bool move, fs::Resolution conflicts,
                    const OpExtra& x) {
  if (!paths.len || !target.len()) return 0;
  ArenaScope scope(scratch());
  Str label = count_label(scratch(), paths);
  Str where = fs::path_name(target);
  String title;
  title.appendf("%s %.*s to %.*s", move ? "Moving" : "Copying", (int)label.len(), label.ptr, (int)where.len(), where.ptr);
  OpRecord* r = op_launch(
      m, {.kind = move ? fs::OpKind::Move : fs::OpKind::Copy, .sources = paths, .target = target, .conflicts = conflicts},
      title.str(), x);
  return r->id;
}

u32 start_transfer(Model* m, Slice<const Str> paths, Str target, bool move, fs::Resolution conflicts) {
  return transfer(m, paths, target, move, conflicts, {});
}

static Slice<const Str> str_slice(Arena& a, const Array<String>& list) {
  Str* out = arena_array<Str>(a, max(list.len, 1u));
  for (u32 i = 0; i < list.len; i++) out[i] = list[i].str();
  return {out, list.len};
}

static bool read_paste(Model* m, u64 seq, Slice<const Str>* paths, bool* cut) {
  // Do not republish a partial cut: another clipboard owner could win between checking and writing.
  if (m->cut_reduced && m->host.clipboard_change_count && seq == m->cut_seq) {
    *cut = true;
    *paths = str_slice(scratch(), m->cut_paths);
    return paths->len != 0;
  }
  return m->host.clipboard_read && m->host.clipboard_read(scratch(), paths, cut) && paths->len;
}

void paste(Model* m) {
  FolderView* v = active_view(m);
  if (!v) return;
  clear_status(m);
  ArenaScope scope(scratch());
  clipboard_check(m);
  // Cut or copied, here or in another app: the clipboard says (the same paths copied elsewhere
  // after a cut here are a copy). Its change count before the read: a cut paste empties it only if
  // nothing replaced it meanwhile.
  u64 seq = clip_count(m);
  Slice<const Str> paths;
  bool cut = false;
  if (!read_paste(m, seq, &paths, &cut)) {
    set_status(m, "Nothing to paste", false);
    return;
  }
  Str target = v->path.str();
  bool same = true;
  for (Str p : paths) same &= fs::path_parent(p) == target;
  if (same && cut) {
    set_status(m, "The items are in this folder already", false);
    return;
  }
  // A copy into the folder it comes from duplicates: free names, no questions.
  transfer(m, paths, target, cut, same ? fs::Resolution::KeepBoth : fs::Resolution::Ask,
           {.cut_paste = cut, .clip_seq = seq, .cut_gen = m->cut_gen});
}

void cancel_op(Model* m, u32 op_id) {
  OpRecord* r = find_op(m, op_id);
  if (r && r->op) fs::op_cancel(r->op);
  else if (r && r->queued) op_done(m, r->id, {.error = fs::Error::Cancelled, .cancelled = true});
}

void dismiss_op(Model* m, u32 op_id) {
  for (u32 i = 0; i < m->ops.len; i++)
    if (m->ops[i]->id == op_id && m->ops[i]->done) {
      heap_delete(m->ops[i]);
      m->ops.remove(i);
      notify(m, ChangedOps);
      return;
    }
}

void resolve_conflict(Model* m, fs::Resolution res, bool all) {
  if (!m->conflicts.len) return;
  u32 id = m->conflicts[0].op_id;
  OpRecord* r = find_op(m, id);
  m->conflicts.remove(0);
  if (r && r->op) fs::op_resolve(r->op, res, all);
  if (all || res == fs::Resolution::Cancel) {
    for (u32 i = 0; i < m->conflicts.len;) {
      if (m->conflicts[i].op_id == id) m->conflicts.remove(i);
      else i++;
    }
  }
  notify(m, ChangedDialog | ChangedOps);
}

void copy_paths_text(Model* m) {
  ArenaScope scope(scratch());
  Slice<const Str> paths = selected_paths(m, scratch());
  if (!paths.len) return;
  clear_status(m);
  String text;
  for (u32 i = 0; i < paths.len; i++) {
    if (i) text.append('\n');
    text.append(paths[i]);
  }
  if (m->host.clipboard_text && m->host.clipboard_text(text.str()))
    clipboard_notice(m, "Copied", paths.len, "path");
}

void clipboard_check(Model* m) {
  if (!m->cut_paths.len || !m->host.clipboard_change_count || m->host.clipboard_change_count() == m->cut_seq) return;
  m->cut_paths.clear();
  m->cut_reduced = false;
  mark_cut(m);
  notify(m, ChangedRows);
}

// ---- Undo

static u32 next_undo(const Model* m) {
  for (u32 i = m->undo.len; i-- > 0;)
    if (!m->undo[i].in_flight) return i;
  return m->undo.len;
}

bool can_undo(const Model* m) { return next_undo(m) != m->undo.len; }

Str undo_label(const Model* m) {
  u32 i = next_undo(m);
  if (i == m->undo.len) return "Undo";
  switch (m->undo[i].kind) {
    case fs::OpKind::Copy: return "Undo copy";
    case fs::OpKind::Move: return "Undo move";
    case fs::OpKind::Rename: return "Undo rename";
    case fs::OpKind::Trash: return "Undo delete";
    case fs::OpKind::CreateFolder: return "Undo new folder";
    default: return "Undo";
  }
}

void undo(Model* m) {
  u32 i = next_undo(m);
  if (i == m->undo.len) {
    set_status(m, "Nothing to undo", false);
    return;
  }
  UndoEntry& e = m->undo[i];
  ArenaScope scope(scratch());
  Slice<const Str> to = str_slice(scratch(), e.to);
  Slice<const fs::Entry> expect(e.expect.data, e.expect.len);
  Str label = count_label(scratch(), to);
  String title;
  OpExtra x{.undo = &e};
  switch (e.kind) {
    case fs::OpKind::Trash:
      title.appendf("Restoring %.*s", (int)label.len(), label.ptr);
      op_launch(m, {.kind = fs::OpKind::Restore, .sources = to, .targets = str_slice(scratch(), e.from)}, title.str(), x);
      break;
    case fs::OpKind::Rename: {
      Str back = fs::path_name(e.from[0].str());
      title.appendf("Renaming %.*s back to \"%.*s\"", (int)label.len(), label.ptr, (int)back.len(), back.ptr);
      op_launch(m, {.kind = fs::OpKind::Rename, .sources = to, .target = back, .expect = expect, .restore_name = true},
                title.str(), x);
      break;
    }
    case fs::OpKind::Move: {
      // Back to where each came from, in one operation.
      auto* leaves = arena_array<fs::OpRemaining>(scratch(), e.leaves.len);
      for (u32 j = 0; j < e.leaves.len; j++) {
        const UndoLeaf& leaf = e.leaves[j];
        leaves[j] = {leaf.root.str(), leaf.source.str(), leaf.entry, leaf.folders.slice()};
      }
      title.appendf("Moving %.*s back", (int)label.len(), label.ptr);
      op_launch(m, {.kind = fs::OpKind::Move, .sources = to, .targets = str_slice(scratch(), e.from), .expect = expect,
                    .pending = {leaves, e.leaves.len}}, title.str(), x);
      break;
    }
    case fs::OpKind::Copy:
    case fs::OpKind::CreateFolder:
      // What the copy or the new folder made goes to the trash (it can come back from there).
      title.appendf("Moving %.*s to the trash", (int)label.len(), label.ptr);
      op_launch(m, {.kind = fs::OpKind::Trash, .sources = to, .expect = expect}, title.str(), x);
      break;
    default: break;
  }
}

// ---- Drag and drop

void drag_done(Model* m, u8 effect, bool delete_source) {
  bool own = m->drop_own;
  m->drop_own = false;
  ArenaScope scope(scratch());
  Slice<const Str> paths = str_slice(scratch(), m->dragging);
  Array<String> keep = move(m->dragging);
  m->dragging = {};
  if (m->shut || !paths.len) return;
  // The target copied a move and leaves the originals to us: they go to the trash (not for good:
  // its copy is its word). A drop on this app moved them itself.
  if (effect == platform::DropMove && delete_source && !own) {
    Str label = count_label(scratch(), paths);
    String title;
    title.appendf("Moving %.*s to the trash", (int)label.len(), label.ptr);
    op_launch(m, {.kind = fs::OpKind::Trash, .sources = paths}, title.str(), {.no_undo = true});
  }
}

void drag_out(Model* m) {
  if (m->drag_pending || m->dragging.len || !m->host.drag_files || !m->host.post) return;
  ArenaScope scope(scratch());
  Slice<const Str> paths = selected_paths(m, scratch());
  if (!paths.len) return;
  for (Str p : paths) m->dragging.push(String(p));
  m->drag_pending = true;
  m->drop_own = false;
  // Not from the event's handler: the drag runs a loop of its own, frames included.
  m->host.post([m] {
    m->drag_pending = false;
    if (m->shut || !m->dragging.len) return;
    ArenaScope scope(scratch());
    Slice<const Str> list = str_slice(scratch(), m->dragging);
    if (!m->host.drag_files(list)) m->dragging.clear();
  });
}

// The volume a path is on: the longest volume root it starts with (empty: none known).
static Str volume_of(const Model* m, Str path) {
  Str best;
  for (const VolumeInfo& v : m->volumes) {
    Str root = v.path.str();
    if (root.len() <= best.len() || root.len() > path.len()) continue;
    bool same = true;
    for (usize i = 0; i < root.len() && same; i++) {
      char a = root[i], b = path[i];
#if IW_OS_WINDOWS
      if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
      if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
#endif
      same = a == b || (is_separator(a) && is_separator(b));
    }
    // On a component boundary: /mnt/data holds /mnt/data/x, not /mnt/database.
    if (same && (root.len() == path.len() || is_separator(root[root.len() - 1]) || is_separator(path[root.len()]))) best = root;
  }
  return best;
}

// Where a drop at row goes: a folder row, else the folder shown.
static Str drop_folder(Model* m, u32 row, Arena& a) {
  FolderView* v = active_view(m);
  if (!v || v->phase == Phase::Failed) return {};
  if (row < v->count() && v->row(row)->is_dir()) return fs::path_join(a, v->path.str(), v->row(row)->name());
  return v->path.str();
}

// The drop's effect into folder: Shift moves, Ctrl copies, otherwise this app's own drags move on
// one volume (like Explorer) and others copy. Links are not made. Moving items into the folder they
// are in, or a folder into itself, does nothing.
static u8 drop_effect(Model* m, Str folder, Slice<const Str> paths, u8 effects, u8 mods) {
  using namespace platform;
  if (!folder.len() || (mods & ModAlt) || ((mods & ModShift) && (mods & ModCtrl))) return DropNone;
  u8 e = (mods & ModShift) ? DropMove : (mods & ModCtrl) ? DropCopy : 0;
  if (!e) {
    e = DropCopy;
    if (m->dragging.len) {
      Str to = volume_of(m, folder), from = volume_of(m, m->dragging[0].str());
      if (to.len() && to == from) e = DropMove;
    }
  }
  // A move the source does not allow copies instead; a copy is never made a move (the source keeps
  // its items).
  if (!(effects & e)) e = e == DropMove && (effects & DropCopy) ? DropCopy : DropNone;
  if (!e) return DropNone;
  if (!paths.len && m->dragging.len) {
    ArenaScope scope(scratch());
    return drop_effect(m, folder, str_slice(scratch(), m->dragging), effects, mods) ? e : DropNone;
  }
  bool all_here = paths.len > 0;
  for (Str p : paths) {
    if (p == folder) return DropNone;
    // A folder into its own subtree.
    if (folder.len() > p.len() && memcmp(folder.ptr, p.ptr, p.len()) == 0 && is_separator(folder[p.len()])) return DropNone;
    all_here &= fs::path_parent(p) == folder;
  }
  if (all_here && e == DropMove) return DropNone;
  return e;
}

static void set_drop_row(Model* m, u32 row) {
  FolderView* v = active_view(m);
  u32 view = v ? v->id : 0;
  if (row != kNoRow && (!v || row >= v->count() || !v->row(row)->is_dir())) row = kNoRow;
  if (m->drop_row == row && m->drop_view == view) return;
  m->drop_row = row;
  m->drop_view = view;
  notify(m, ChangedSelection);  // the rows' marks
}

u8 drop_over(Model* m, u32 row, u8 effects, u8 mods) {
  ArenaScope scope(scratch());
  u8 e = drop_effect(m, drop_folder(m, row, scratch()), {}, effects, mods);
  set_drop_row(m, e ? row : kNoRow);
  return e;
}

u8 drop(Model* m, u32 row, Slice<const Str> paths, u8 effects, u8 mods) {
  ArenaScope scope(scratch());
  String folder(drop_folder(m, row, scratch()));
  u8 e = paths.len ? drop_effect(m, folder.str(), paths, effects, mods) : 0;
  drop_leave(m);
  if (!e) return platform::DropNone;
  bool same = true;
  for (Str p : paths) same &= fs::path_parent(p) == folder.str();
  if (m->dragging.len) m->drop_own = true;
  // A copy into the folder the items are in duplicates them, as a paste does.
  start_transfer(m, paths, folder.str(), e == platform::DropMove,
                 same ? fs::Resolution::KeepBoth : fs::Resolution::Ask);
  return e;
}

void drop_leave(Model* m) { set_drop_row(m, kNoRow); }

// ---- Properties: a folder's contents, counted by listing its subfolders a few at a time.

constexpr u32 kCountListings = 4;

static void count_finished(Model* m) {
  m->dialog.props.counting = m->count_running.len || m->count_queue.len;
}

static void count_stop(Model* m) {
  for (CountListing& c : m->count_running) fs::list_close(c.listing);
  m->count_running.clear();
  m->count_queue.clear();
  m->dialog.props.counting = false;
}

static void count_next(Model* m);

static CountListing* count_find(Model* m, fs::Listing* l) {
  for (CountListing& c : m->count_running)
    if (c.listing == l) return &c;
  return nullptr;
}

static void count_batch(Model* m, fs::Listing* l, Slice<const fs::Entry> batch) {
  CountListing* c = count_find(m, l);
  if (!c) return;
  PropertiesInfo& p = m->dialog.props;
  ArenaScope scope(scratch());
  for (const fs::Entry& e : batch) {
    if (e.is_dir()) {
      p.folders++;
      if (!(e.flags & (fs::EntryLink | fs::EntryJunction))) m->count_queue.push(String(fs::path_join(scratch(), c->dir.str(), e.name())));
    } else {
      p.files++;
      p.bytes += e.size;
    }
  }
  notify(m, ChangedDialog);
}

static void count_done(Model* m, fs::Listing* l, const fs::ListResult& r) {
  for (u32 i = 0; i < m->count_running.len; i++)
    if (m->count_running[i].listing == l) {
      fs::list_close(l);
      m->count_running.remove(i);
      break;
    }
  if (r.error != fs::Error::None) m->dialog.props.errors++;
  count_next(m);
  count_finished(m);
  notify(m, ChangedDialog);
}

static void count_next(Model* m) {
  while (m->count_running.len < kCountListings && m->count_queue.len) {
    CountListing& c = m->count_running.emplace();
    c.dir = move(m->count_queue.last());
    m->count_queue.pop();
    c.listing = fs::list({.path = c.dir.str(),
                          .details = true,
                          .interval_ms = 100,
                          .on_batch = [m](fs::Listing* l, Slice<const fs::Entry> b) { count_batch(m, l, b); },
                          .on_done = [m](fs::Listing* l, const fs::ListResult& r) { count_done(m, l, r); }});
  }
}

void show_properties(Model* m) {
  FolderView* v = active_view(m);
  if (!v || v->cursor == kNoRow) return;
  clear_status(m);
  const fs::Entry* e = v->row(v->cursor);
  count_stop(m);
  m->dialog = Dialog{};
  m->dialog.kind = DialogKind::Properties;
  PropertiesInfo& p = m->dialog.props;
  ArenaScope scope(scratch());
  set_string(p.path, fs::path_join(scratch(), v->path.str(), e->name()));
  p.entry = *e;
  p.entry.name_ptr = nullptr;
  p.entry.name_len = 0;
  p.folder = e->is_dir();
  if (p.folder && !(e->flags & (fs::EntryLink | fs::EntryJunction))) {
    m->count_queue.push(String(p.path.str()));
    count_next(m);
    count_finished(m);
  }
  notify(m, ChangedDialog);
}

void show_theme(Model* m) {
  clear_status(m);
  count_stop(m);
  m->dialog = Dialog{};
  m->dialog.kind = DialogKind::Theme;
  notify(m, ChangedDialog);
}

void close_dialog(Model* m) {
  if (m->dialog.kind == DialogKind::None) return;
  count_stop(m);
  m->dialog = Dialog{};
  notify(m, ChangedDialog);
  focus_list(m);
}

void menu_open(Model* m, V2 pos, bool on_row) {
  clear_status(m);
  clipboard_check(m);
  m->menu.open = true;
  m->menu.pos = pos;
  m->menu.on_row = on_row;
  m->menu.tab_id = 0;
  m->menu.can_paste = !on_row && m->host.clipboard_has_files && m->host.clipboard_has_files();
  notify(m, ChangedMenu);
}

void menu_open_tab(Model* m, V2 pos, u32 tab_id) {
  clear_status(m);
  m->menu.open = true;
  m->menu.pos = pos;
  m->menu.on_row = false;
  m->menu.tab_id = tab_id;
  notify(m, ChangedMenu);
}

void menu_close(Model* m) {
  if (!m->menu.open) return;
  m->menu.open = false;
  notify(m, ChangedMenu);
}

void focus_list(Model* m) {
  m->focus_list_seq++;
  notify(m, ChangedFocus);
}

void focus_filter(Model* m) {
  m->focus_filter_seq++;
  notify(m, ChangedFocus);
}

// ---------------------------------------------------------------------------------------------
// Address field

void address_start(Model* m) {
  clear_status(m);
  FolderView* v = active_view(m);
  m->address.active = true;
  set_string(m->address.text, v ? v->path.str() : Str());
  set_string(m->address.original, m->address.text.str());
  notify(m, ChangedEdit);
}

void address_set_text(Model* m, Str text) {
  if (m->address.text.str() == text) return;
  set_string(m->address.text, text);
  notify(m, ChangedEdit);
}

void address_cancel(Model* m) {
  if (!m->address.active) return;
  clear_status(m);
  m->address = Edit{};
  notify(m, ChangedEdit);
  focus_list(m);
}

static bool path_absolute(Str p) {
#if IW_OS_WINDOWS
  if (p.len() >= 2 && ((p[0] | 0x20) >= 'a' && (p[0] | 0x20) <= 'z') && p[1] == ':') return true;
  return p.len() >= 2 && is_separator(p[0]) && is_separator(p[1]);  // \\server\share
#else
  return p.len() && p[0] == '/';
#endif
}

// An absolute path with native separators, without ".", ".." and empty components or a separator
// at the end (but a root's). Empty when it climbs above its root.
static Str normalize_path(Arena& a, Str p) {
  // The root: "C:\", "\\server\share\" (Windows), "/".
  usize root_len = 0;
  char* out = arena_array<char>(a, p.len() + 4);
  usize n = 0;
#if IW_OS_WINDOWS
  if (p.len() >= 2 && p[1] == ':') {
    out[n++] = (char)(p[0] >= 'a' && p[0] <= 'z' ? p[0] - 32 : p[0]);
    out[n++] = ':';
    out[n++] = '\\';
    root_len = 2;
  } else {
    // \\server\share
    usize i = 2, parts = 0;
    out[n++] = '\\';
    out[n++] = '\\';
    while (i < p.len() && parts < 2) {
      usize s = i;
      while (i < p.len() && !is_separator(p[i])) i++;
      if (i > s) {
        if (parts) out[n++] = '\\';
        memcpy(out + n, p.ptr + s, i - s);
        n += i - s;
        parts++;
      }
      while (i < p.len() && is_separator(p[i])) i++;
    }
    if (parts < 2) return {};
    out[n++] = '\\';
    root_len = i;
  }
#else
  out[n++] = '/';
  root_len = 1;
#endif
  usize root_out = n;
  for (usize i = root_len; i < p.len();) {
    while (i < p.len() && is_separator(p[i])) i++;
    usize s = i;
    while (i < p.len() && !is_separator(p[i])) i++;
    Str part = sub(p, s, i - s);
    if (!part.len() || part == ".") continue;
    if (part == "..") {
      if (n == root_out) return {};
      n--;  // the separator after the last component
      while (n > root_out && out[n - 1] != fs::kSeparator) n--;
      continue;
    }
    if (n > root_out && out[n - 1] != fs::kSeparator) out[n++] = fs::kSeparator;
    memcpy(out + n, part.ptr, part.len());
    n += part.len();
    out[n++] = fs::kSeparator;
  }
  if (n > root_out && out[n - 1] == fs::kSeparator) n--;
  return Str(out, n);
}

void address_commit(Model* m) {
  if (!m->address.active) return;
  clear_status(m);
  ArenaScope scope(scratch());
  Str text = trim_spaces(m->address.text.str());
  if (text.len() >= 2 && text[0] == '"' && text[text.len() - 1] == '"') text = sub(text, 1, text.len() - 2);
  {
    char* copy = arena_array<char>(scratch(), text.len() + 1);
    memcpy(copy, text.ptr, text.len());
    text = Str(copy, text.len());
  }
  m->address = Edit{};
  focus_list(m);
  if (!text.len()) {
    notify(m, ChangedEdit);
    return;
  }
  FolderView* v = active_view(m);
  Str path = text;
  if (text[0] == '~' && (text.len() == 1 || is_separator(text[1]))) {
    Str home = platform::known_folder(scratch(), platform::Folder::Home);
    path = fs::path_join(scratch(), home, sub(text, min<usize>(2, text.len())));
  } else if (!path_absolute(text)) {
    if (!v) {
      notify(m, ChangedEdit);
      return;
    }
    path = fs::path_join(scratch(), v->path.str(), text);
  }
#if IW_OS_WINDOWS
  if (path.len() == 2 && path[1] == ':') path = fs::path_join(scratch(), path, "");
#endif
  Str norm = normalize_path(scratch(), path);
  if (!norm.len()) {
    statusf(m, true, "Not a path: %.*s", (int)text.len(), text.ptr);
    notify(m, ChangedEdit);
    return;
  }
  String target(norm);
  navigate(m, target.str());
  notify(m, ChangedEdit);
}

// ---------------------------------------------------------------------------------------------
// Sidebar

// The places, read on a thread (Windows' known folders load shell32). The model forgets the job
// when it shuts down first: the job then cleans up after itself.
struct PlacesJob {
  Model* m = nullptr;  // UI thread only
  Fn<void(Fn<void()>)> post;
  Thread* thread = nullptr;
  Arena arena{};
  Slice<const fs::Place> places;
};

static void places_ready(PlacesJob* job) {
  thread_join(job->thread);
  Model* m = job->m;
  if (!m) {
    arena_destroy(job->arena);
    heap_delete(job);
    return;
  }
  m->places_job = nullptr;
  m->places.clear();
  for (const fs::Place& p : job->places) {
    Place& q = m->places.emplace();
    q.kind = p.kind;
    set_string(q.name, p.name);
    set_string(q.path, p.path);
  }
  m->places_ready = true;
  arena_destroy(job->arena);
  heap_delete(job);
  notify(m, ChangedPlaces);
}

// Copies the subtree at old[i] into out (new indices), parent the new parent. A listing in flight
// knows its node by index: it is closed and the node collapses.
static u32 tree_copy(Array<TreeNode>& old, u32 i, i32 parent, Array<TreeNode>& out) {
  u32 at = out.len;
  Array<u32> kids = move(old[i].children);
  TreeNode& n = out.emplace();
  n = move(old[i]);
  old[i].listing = nullptr;
  n.parent = parent;
  if (n.listing) {
    fs::list_close(n.listing);
    n.listing = nullptr;
    n.loading = false;
    n.expanded = false;
  }
  Array<u32> mapped;
  for (u32 k : kids) mapped.push(tree_copy(old, k, (i32)at, out));
  out[at].children = move(mapped);
  return at;
}

void set_volumes(Model* m, Slice<const fs::Volume> vols) {
  if (m->shut) return;
  m->volumes.clear();
  for (const fs::Volume& v : vols) {
    VolumeInfo& o = m->volumes.emplace();
    set_string(o.path, v.path);
    set_string(o.label, v.label);
    set_string(o.fs, v.fs);
    o.total = v.total;
    o.free = v.available ? v.available : v.free;
    o.kind = v.kind;
    o.flags = v.flags;
  }
  m->volumes_ready = true;
  // The tree's roots: the volumes, in their order. A root whose volume stays keeps its subtree.
  bool same = true;
  u32 roots = 0;
  for (const TreeNode& n : m->tree)
    if (n.parent < 0) same &= roots < m->volumes.len && n.path.str() == m->volumes[roots++].path.str();
  if (!same || roots != m->volumes.len) {
    Array<TreeNode> old = move(m->tree);
    m->tree = {};
    m->tree_free.clear();
    for (const VolumeInfo& v : m->volumes) {
      u32 found = old.len;
      for (u32 i = 0; i < old.len && found == old.len; i++)
        if (old[i].parent < 0 && old[i].path.str() == v.path.str()) found = i;
      if (found < old.len) {
        old[found].parent = -2;  // taken
        tree_copy(old, found, -1, m->tree);
      } else {
        TreeNode& n = m->tree.emplace();
        set_string(n.path, v.path.str());
        set_string(n.name, v.path.str());
        n.serial = ++m->tree_serial;
      }
    }
    // The volumes that went: their listings stop.
    for (TreeNode& n : old)
      if (n.listing) fs::list_close(n.listing);
    notify(m, ChangedTree);
  }
  notify(m, ChangedVolumes);
}

void refresh_volumes(Model* m) {
  if (m->shut) return;
  fs::volumes([m](Slice<const fs::Volume> vols) { set_volumes(m, vols); });
}

void load_sidebar(Model* m) {
  if (!m->places_job && m->host.post) {
    PlacesJob* job = heap_new<PlacesJob>();
    job->m = m;
    job->post = m->host.post;
    m->places_job = job;
    job->thread = thread_start(
        [job] {
          job->places = fs::places(job->arena);
          job->post([job] { places_ready(job); });
        },
        "places");
  }
  refresh_volumes(m);
  if (!m->volume_watch && m->host.post) m->volume_watch = fs::watch_volumes([m] { refresh_volumes(m); });
}

// A node for a new folder of the tree: one a folder gone left (tree_free), else a new one.
static u32 tree_node_new(Model* m) {
  u32 k = m->tree.len;
  if (!m->tree_free.len) {
    m->tree.emplace();
  } else {
    k = m->tree_free.last();
    m->tree_free.pop();
    m->tree[k] = TreeNode{};
  }
  m->tree[k].serial = ++m->tree_serial;
  return k;
}

// A folder gone from the tree, with what was below it: their listings stop, their nodes are free.
static void tree_drop(Model* m, u32 node) {
  TreeNode& t = m->tree[node];
  if (t.listing) fs::list_close(t.listing);
  Array<u32> kids = move(t.children);
  i32 parent = t.parent;
  t = TreeNode{};
  t.parent = parent;  // not a root
  m->tree_free.push(node);
  for (u32 c : kids) tree_drop(m, c);
}

// A node's subfolders, listed (again): the children it had keep their nodes by name (and what is
// open below them), new names get nodes, and the folders gone leave the tree.
static void tree_listed(Model* m, u32 node, fs::Listing* l, bool done) {
  if (node >= m->tree.len || m->tree[node].listing != l) return;
  if (!done) return;
  // Every subfolder, in name order.
  Slice<const fs::Entry> all = fs::list_entries(l);
  ArenaScope scope(scratch());
  const fs::Entry** dirs = arena_array<const fs::Entry*>(scratch(), max<usize>(all.len, 1));
  u32 n = 0;
  for (const fs::Entry& e : all)
    if (e.is_dir() && !entry_hidden(m, &e)) dirs[n++] = &e;
  fs::sort({dirs, n}, {.by = fs::SortBy::Name});
  // The children listed again keep their nodes; the others go first, so new names take their nodes.
  HashMap<Str, u32> had;
  for (u32 k : m->tree[node].children) had.set(m->tree[k].name.str(), k);
  u32* kept = arena_array<u32>(scratch(), max<usize>(n, 1));
  for (u32 i = 0; i < n; i++) {
    u32* k = had.find(dirs[i]->name());
    kept[i] = k ? *k : ~0u;
    if (k) had.remove(dirs[i]->name());
  }
  Array<u32> gone;
  had.each([&](Str, u32 k) { gone.push(k); });
  for (u32 k : gone) tree_drop(m, k);
  u32 depth = m->tree[node].depth + 1;
  String parent_path(m->tree[node].path.str());
  Array<u32> kids;
  kids.reserve(n);
  for (u32 i = 0; i < n; i++) {
    u32 c = kept[i];
    if (c != ~0u) {
      // One listed with no subfolders may have some now: it gets its chevron back.
      TreeNode& o = m->tree[c];
      if (o.loaded && !o.loading && !o.children.len) o.loaded = o.expanded = false;
    } else {
      c = tree_node_new(m);
      TreeNode& o = m->tree[c];
      set_string(o.path, fs::path_join(scratch(), parent_path.str(), dirs[i]->name()));
      set_string(o.name, dirs[i]->name());
      o.parent = (i32)node;
      o.depth = depth;
    }
    kids.push(c);
  }
  TreeNode& t = m->tree[node];
  t.children = move(kids);
  t.loaded = true;
  t.loading = false;
  t.listing = nullptr;
  fs::list_close(l);
  notify(m, ChangedTree);
}

// Lists the node's subfolders (again) unless a listing of them runs; tree_listed merges them in.
static void tree_list(Model* m, u32 node) {
  TreeNode& t = m->tree[node];
  if (t.loading) return;
  t.loading = true;
  t.listing = fs::list({.path = t.path.str(),
                        .details = false,
                        .interval_ms = 1000,
                        .on_done = [m, node = (u64)node](fs::Listing* l, const fs::ListResult&) { tree_listed(m, (u32)node, l, true); }});
}

static void tree_reload(Model* m) {
  for (u32 i = 0; i < m->tree.len; i++)
    if (m->tree[i].loaded) tree_list(m, i);
}

void tree_toggle(Model* m, u32 node, u32 serial) {
  // A free node (serial 0) or another folder's: the caller's row is older than the listing that
  // dropped its folder. Opening a free node would list an empty path and leak what hangs off it.
  if (node >= m->tree.len || m->tree[node].serial != serial) return;
  TreeNode& t = m->tree[node];
  t.expanded = !t.expanded;
  // Its subfolders may have changed since it was listed: every expand lists them again.
  if (t.expanded) tree_list(m, node);
  notify(m, ChangedTree);
}

// ---------------------------------------------------------------------------------------------
// The tag index, opened on a worker

// tags.db mapped on a worker (tags_open_start). The model forgets the job when it goes first (a
// share that stopped answering): the job then cleans up after itself.
struct TagOpen {
  Model* m = nullptr;  // UI thread only
  Fn<void(Fn<void()>)> post;
  Thread* thread = nullptr;
  String file;
  FileMap map{};
  bool readable = false;
};

// The index is open: what waited for it applies in order (a.txt tagged, then moved: tagged where it
// went). Every tag showed off meanwhile, so a click adds its tag: on c.txt, Important already,
// Important stays.
static void tags_opened(TagOpen* job) {
  thread_join(job->thread);
  Model* m = job->m;
  if (!m) {
    file_unmap(&job->map);
    heap_delete(job);
    return;
  }
  m->tag_open = nullptr;
  TagStore& t = m->tags;
  t.snapshot.map = job->map;
  t.readable = job->readable;
  t.opened = true;
  t.loading = false;
  heap_delete(job);
  for (TagPending* p : m->tag_pending) {
    if (p->receipt) {
      apply_tag_results(t, p->kind, p->sources, p->res);
    } else {
      u8 had = t.get(p->path.str()), mask = (u8)(had | (1u << p->tag));
      if (mask != had && !t.set(p->path.str(), mask) && !m->shut) set_status(m, kTagsUnreadable, true);
    }
    heap_delete(p);
  }
  m->tag_pending.clear();
  if (!m->shut) tags_changed(m);
}

void tags_open_start(Model* m) {
  TagStore& t = m->tags;
  if (!t.file.len() || t.opened || t.loading || !m->host.post) return;
  TagOpen* job = heap_new<TagOpen>();
  job->m = m;
  job->post = m->host.post;
  job->file.append(t.file.str());
  t.loading = true;
  m->tag_open = job;
  job->thread = thread_start(
      [job] {
        job->readable = tag_load(job->file.str(), &job->map);
        job->post([job] { tags_opened(job); });
      },
      "files-tags");
}

// ---------------------------------------------------------------------------------------------
// Lifetime

void model_init(Model* m, const Host& host, const Settings& s) {
  m->host = host;
  m->settings = s;
}

static void persist_join(Model* m);

void model_shutdown(Model* m) {
  if (m->shut) return;
  m->shut = true;
  // The folder the settings keep: the exit's save comes once the tabs below are gone.
  if (FolderView* v = active_view(m)) set_string(m->persist.folder, v->path.str());
  if (m->places_job) m->places_job->m = nullptr;
  m->places_job = nullptr;
  for (Tab* t : m->tabs) tab_destroy(m, t);
  m->tabs.clear();
  for (FolderView* v : m->closing_sorts) view_free(v);
  m->closing_sorts.clear();
  m->moved_sorts.clear();
  for (TreeNode& n : m->tree)
    if (n.listing) {
      fs::list_close(n.listing);
      n.listing = nullptr;
    }
  count_stop(m);
  for (OpRecord* r : m->ops)
    if (r->op) fs::op_cancel(r->op);
  if (m->volume_watch) fs::unwatch_volumes(m->volume_watch);
  m->volume_watch = nullptr;
}

Model::~Model() {
  model_shutdown(this);
  persist_join(this);  // a save still on its worker would otherwise end on a freed model
  // tags.db still opening (a share that stopped answering): never wait for it here.
  if (tag_open) tag_open->m = nullptr;
  for (TagPending* p : tag_pending) heap_delete(p);
  for (OpRecord* r : ops) heap_delete(r);
  ops.clear();
}

// ---------------------------------------------------------------------------------------------
// Settings

static bool parse_i64(Str s, i64* out) {
  s = trim_spaces(s);
  if (!s.len()) return false;
  bool neg = s[0] == '-';
  usize i = neg ? 1 : 0;
  if (i >= s.len()) return false;
  i64 v = 0;
  for (; i < s.len(); i++) {
    if (s[i] < '0' || s[i] > '9') return false;
    v = v * 10 + (s[i] - '0');
  }
  *out = neg ? -v : v;
  return true;
}

// Splits s at commas into up to n integers; returns how many parsed.
static u32 parse_list(Str s, i64* out, u32 n) {
  u32 k = 0;
  usize i = 0;
  while (k < n && i <= s.len()) {
    isize c = find(s, ',', i);
    usize end = c < 0 ? s.len() : (usize)c;
    if (!parse_i64(sub(s, i, end - i), &out[k])) break;
    k++;
    i = end + 1;
    if (c < 0) break;
  }
  return k;
}

static int hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

static Str percent_decode(Arena& a, Str s) {
  if (!s.len()) return {};
  char* out = arena_array<char>(a, s.len() + 1);
  if (find(s, '%') < 0) {
    memcpy(out, s.ptr, s.len());
    out[s.len()] = 0;
    return Str(out, s.len());
  }
  usize o = 0;
  for (usize i = 0; i < s.len(); i++) {
    int hi, lo;
    if (s[i] == '%' && i + 2 < s.len() && (hi = hex_digit(s[i + 1])) >= 0 && (lo = hex_digit(s[i + 2])) >= 0) {
      out[o++] = (char)(hi * 16 + lo);
      i += 2;
    } else {
      out[o++] = s[i];
    }
  }
  out[o] = 0;
  return Str(out, o);
}

bool settings_load(Str path, SavedState* out) {
  Array<u8> data;
  if (!file_read(path, &data)) return false;
  bool has_sidebar = false;
  f32 sidebar_val = kDefaultSidebar;
  bool has_sidebar_custom = false;
  bool sidebar_custom_val = false;
  Str text((const char*)data.data, data.len);
  for (usize i = 0; i < text.len();) {
    isize nl = find(text, '\n', i);
    usize end = nl < 0 ? text.len() : (usize)nl;
    Str line = trim_spaces(sub(text, i, end - i));
    i = end + 1;
    isize eq = find(line, '=');
    if (eq <= 0) continue;
    Str key = trim_spaces(sub(line, 0, (usize)eq)), val = trim_spaces(sub(line, (usize)eq + 1));
    i64 v[4];
    if (key == "folder") {
      ArenaScope scope(scratch());
      Str folder = percent_decode(scratch(), val);
      if (find(folder, '\0') < 0) set_string(out->folder, folder);
    } else if (key == "folder_sort") {
      if (val.len() < 5 || val[1] != ',' || val[3] != ',' || val[0] < '0' || val[0] > '0' + (int)fs::SortBy::Type ||
          (val[2] != '0' && val[2] != '1')) continue;
      ArenaScope scope(scratch());
      Str folder = percent_decode(scratch(), sub(val, 4));
      if (find(folder, '\0') < 0)
        remember_sort(out->folder_sorts, folder, {.by = (fs::SortBy)(val[0] - '0'), .descending = val[2] == '1'});
    } else if (key == "columns") {
      u32 n = parse_list(val, v, 4);
      for (u32 c = 0; c < n; c++) out->settings.widths[c] = column_width((Column)c, (f32)v[c]);
    } else if (key == "hidden") {
      if (parse_i64(val, v)) out->settings.show_hidden = v[0] != 0;
    } else if (key == "sidebar") {
      if (parse_i64(val, v)) {
        sidebar_val = clamp((f32)v[0], 140.0f, 600.0f);
        has_sidebar = true;
      }
    } else if (key == "sidebar_custom") {
      if (parse_i64(val, v)) {
        sidebar_custom_val = v[0] != 0;
        has_sidebar_custom = true;
      }
    } else if (key == "view") {
      if (val == "grid") out->settings.view = ViewMode::Grid;
      else if (val == "list") out->settings.view = ViewMode::List;
    } else if (key == "preview") {
      if (parse_i64(val, v)) out->settings.preview = v[0] != 0;
    } else if (key == "theme") {
      if (const ui::ThemeRow* row = ui::theme_find(val)) out->settings.theme = row;  // else the default
    } else if (key == "mode") {
      ui::theme_mode_parse(val, &out->settings.mode);
    } else if (key == "window") {
      if (parse_list(val, v, 4) == 4 && v[2] >= 200 && v[3] >= 150) {
        for (u32 k = 0; k < 4; k++) out->window[k] = (i32)v[k];
        out->window_valid = true;
      }
    } else if (key == "size") {
      if (parse_list(val, v, 2) == 2 && v[0] >= 200 && v[1] >= 150 && v[0] <= 16384 && v[1] <= 16384) {
        out->size[0] = (i32)v[0];
        out->size[1] = (i32)v[1];
      }
    } else if (key == "maximized") {
      if (parse_i64(val, v)) out->maximized = v[0] != 0;
    }
  }
  if (has_sidebar) {
    // Untouched settings from earlier builds wrote sidebar=232 without sidebar_custom; migrate
    // those to the compact default while preserving explicitly resized widths.
    bool custom = has_sidebar_custom ? sidebar_custom_val
                                     : (sidebar_val != kLegacyDefaultSidebar && sidebar_val != kDefaultSidebar);
    out->settings.sidebar_custom = custom;
    out->settings.sidebar = (!custom && sidebar_val == kLegacyDefaultSidebar) ? kDefaultSidebar : sidebar_val;
  } else if (has_sidebar_custom) {
    out->settings.sidebar_custom = sidebar_custom_val;
  }
  return true;
}

// A settings value occupies one trimmed line. Preserve whitespace and literal percent escapes.
static void append_folder_line(String& out, Str path) {
  for (char c : path) {
    if ((u8)c <= ' ' || c == '%') out.appendf("%%%02X", (unsigned)(u8)c);
    else out.append(c);
  }
  out.append('\n');
}

static String settings_text(const SavedState& s) {
  String o("folder=");
  append_folder_line(o, s.folder.str());
  for (const FolderSort& pref : s.folder_sorts) {
    if (default_sort(pref.order)) continue;  // kept only while a rename ran (apply_folder_sort)
    o.appendf("folder_sort=%d,%d,", (int)pref.order.by, pref.order.descending ? 1 : 0);
    append_folder_line(o, pref.key.str());
  }
  o.appendf("columns=%d,%d,%d,%d\n", (int)s.settings.widths[0], (int)s.settings.widths[1], (int)s.settings.widths[2],
            (int)s.settings.widths[3]);
  o.appendf("hidden=%d\n", s.settings.show_hidden ? 1 : 0);
  o.appendf("sidebar=%d\n", (int)s.settings.sidebar);
  if (s.settings.sidebar_custom) o.append("sidebar_custom=1\n");
  o.appendf("view=%s\n", s.settings.view == ViewMode::Grid ? "grid" : "list");
  o.appendf("preview=%d\n", s.settings.preview ? 1 : 0);
  if (s.settings.theme) o.appendf("theme=%s\n", s.settings.theme->id);
  Str mode = ui::theme_mode_name(s.settings.mode);
  o.appendf("mode=%.*s\n", (int)mode.len(), mode.ptr);
  if (s.window_valid) o.appendf("window=%d,%d,%d,%d\n", s.window[0], s.window[1], s.window[2], s.window[3]);
  o.appendf("maximized=%d\n", s.maximized ? 1 : 0);
  if (s.size[0] && s.size[1]) o.appendf("size=%d,%d\n", s.size[0], s.size[1]);
  return o;
}

bool settings_save(Str path, const SavedState& s) {
  String o = settings_text(s);
  return file_replace(path, o.str().ptr, o.len());
}

// ---------------------------------------------------------------------------------------------
// Saving while the app runs

static constexpr u64 kSaveDelayNs = 1000000000ull;

// One save on its worker: the settings' text and the tag changes, taken on the UI thread. When
// persist_join takes its result first, the posted save_done only frees it.
struct SaveJob {
  Model* m = nullptr;  // UI thread only
  Fn<void(Fn<void()>)> post;
  Thread* thread = nullptr;
  String settings_file, text;  // text empty: the settings are not written
  bool settings_ok = false;
  String tags_file;            // empty: the tags are not written
  FileMap baseline{};          // the index the changes were made over (the store's, taken)
  Array<TaggedPath> changes;   // the store's, taken
  const char* tags_error = nullptr;
  bool merged = false;
  FileMap written{};
};

// The settings' text now. shown: the folder is the active tab's when there is one (kept for the
// saves after the tabs are gone); else the one loaded or kept.
static String persist_text(Model* m, bool shown = true) {
  Persist& p = m->persist;
  if (FolderView* v = shown ? active_view(m) : nullptr) set_string(p.folder, v->path.str());
  SavedState s;
  s.settings = m->settings;
  s.folder.append(p.folder.str());
  for (u32 k = 0; k < 4; k++) s.window[k] = p.window[k];
  s.window_valid = p.window_valid;
  s.maximized = p.maximized;
  s.size[0] = p.size[0], s.size[1] = p.size[1];
  s.folder_sorts = move(m->folder_sorts);  // lent, not copied
  String text = settings_text(s);
  m->folder_sorts = move(s.folder_sorts);
  return text;
}

static void persist_fire(Model* m);

// The next save comes kSaveDelayNs after the last change: each change moves it, and at most one
// task waits for it. Nothing waits once it has run.
static void persist_schedule(Model* m) {
  Persist& p = m->persist;
  if (!p.started || m->shut || !m->host.post_after) return;
  p.due = m->host.now() + kSaveDelayNs;
  if (p.armed) return;
  p.armed = true;
  m->host.post_after(kSaveDelayNs, [m] { persist_fire(m); });
}

// The status line for a save that failed ("" when none): the tags' when both failed. settings_file:
// the settings could not be written there. tags_why: what failed for the tags ("is in use").
static String save_error(Str settings_file, const char* tags_why) {
  String error;
  if (tags_why) error.appendf("Cannot save tags: the tag index %s; the edits are kept for the next save", tags_why);
  else if (settings_file.len())
    error.appendf("Cannot save the settings: %.*s cannot be written", (int)settings_file.len(), settings_file.ptr);
  return error;
}

// What a save that ended changed in the model. Returns the status line's error ("" when none).
static String persist_apply(Model* m, SaveJob* job) {
  Persist& p = m->persist;
  bool settings_failed = job->text.len() && !job->settings_ok;
  if (job->text.len() && job->settings_ok) p.written = move(job->text);
  if (job->tags_file.len()) {
    TagStore& t = m->tags;
    if (!job->tags_error) {
      t.published(job->written, job->merged);
      job->written = {};
      if (job->merged && !m->shut) tags_changed(m);  // the other instance's tags show
    } else {
      // The edits stay over the same index for the next save; a change made since wins its path.
      file_unmap(&t.baseline);
      t.baseline = job->baseline;
      job->baseline = {};
      for (TaggedPath& c : job->changes) {
        u32 i = tag_lower(t.changes, c.path.str());
        if (i == t.changes.len || tag_path_compare(t.changes[i].path.str(), c.path.str())) t.changes.insert(i, move(c));
      }
      t.dirty = true;
    }
  }
  return save_error(settings_failed ? job->settings_file.str() : Str(), job->tags_error);
}

// The status line says a save failed until one succeeds (unless another message replaced it).
static void persist_report(Model* m, Str error) {
  Persist& p = m->persist;
  if (m->shut) return;
  if (error.len()) {
    set_string(p.error, error);
    set_status(m, error, true);
  } else if (p.error.len()) {
    if (m->status.str() == p.error.str()) set_status(m, "", false);
    p.error.clear();
  }
}

static void persist_begin(Model* m);

static void save_done(SaveJob* job) {
  if (job->thread) thread_join(job->thread);
  if (Model* m = job->m) {
    m->persist.job = nullptr;
    job->m = nullptr;
    String error = persist_apply(m, job);
    persist_report(m, error.str());
    if (m->persist.again && !m->shut) {
      m->persist.again = false;
      persist_begin(m);
    }
  }
  file_unmap(&job->baseline);
  file_unmap(&job->written);
  heap_delete(job);
}

// Takes what changed (the settings' text unless it is the one written, the tag changes) and
// writes it on a worker.
static void persist_begin(Model* m) {
  Persist& p = m->persist;
  TagStore& t = m->tags;
  String text;
  if (p.settings_file.len()) {
    text = persist_text(m);
    if (text.str() == p.written.str()) text.clear();
  }
  bool tags = t.dirty && t.file.len();
  if (!text.len() && !tags) return;
  SaveJob* job = heap_new<SaveJob>();
  job->m = m;
  job->post = m->host.post;
  if (text.len()) {
    job->settings_file.append(p.settings_file.str());
    job->text = move(text);
  }
  if (tags) {
    job->tags_file.append(t.file.str());
    job->baseline = t.baseline;
    t.baseline = {};
    job->changes = move(t.changes);
    t.dirty = false;
  }
  p.job = job;
  job->thread = thread_start(
      [job] {
        if (job->text.len()) job->settings_ok = file_replace(job->settings_file.str(), job->text.str().ptr, job->text.len());
        if (job->tags_file.len())
          job->tags_error = tag_write(job->tags_file.str(), job->baseline, job->changes.slice(), &job->written, &job->merged);
        job->post([job] { save_done(job); });
      },
      "files-save");
}

static void persist_fire(Model* m) {
  Persist& p = m->persist;
  p.armed = false;
  if (m->shut) return;
  u64 now = m->host.now();
  if (now < p.due) {
    p.armed = true;
    m->host.post_after(p.due - now, [m] { persist_fire(m); });
  } else if (p.job) {
    p.again = true;
  } else {
    persist_begin(m);
  }
}

// The save on its worker ends here and its result applies now; save_done then only frees it.
static void persist_join(Model* m) {
  SaveJob* job = m->persist.job;
  if (!job) return;
  thread_join(job->thread);
  job->thread = nullptr;
  job->m = nullptr;
  m->persist.job = nullptr;
  persist_apply(m, job);
}

void persist_start(Model* m, Str settings_file, const SavedState& loaded) {
  Persist& p = m->persist;
  set_string(p.settings_file, settings_file);
  for (u32 k = 0; k < 4; k++) p.window[k] = loaded.window[k];
  p.window_valid = loaded.window_valid;
  p.maximized = loaded.maximized;
  p.size[0] = loaded.size[0], p.size[1] = loaded.size[1];
  set_string(p.folder, loaded.folder.str());
  if (settings_file.len()) {
    p.written = persist_text(m, false);
    subscribe(m, ChangedNav | ChangedTabs | ChangedSettings, [m] { persist_schedule(m); });
  }
  p.started = true;
  if ((settings_file.len() && persist_text(m).str() != p.written.str()) || (m->tags.dirty && m->tags.file.len()))
    persist_schedule(m);
}

bool persist_now(Model* m) {
  persist_join(m);
  Persist& p = m->persist;
  p.again = false;
  bool settings_failed = false;
  if (p.settings_file.len()) {
    String text = persist_text(m);
    if (text.str() != p.written.str()) {
      if (file_replace(p.settings_file.str(), text.str().ptr, text.len())) p.written = move(text);
      else settings_failed = true;
    }
  }
  const char* why = nullptr;
  // Still opening (a share slow to answer): the clicks and results waiting for it stay unsaved.
  if (m->tags.loading && m->tag_pending.len) why = "is still opening";
  else m->tags.save(&why);
  String error = save_error(settings_failed ? p.settings_file.str() : Str(), why);
  persist_report(m, error.str());
  return !error.len();
}

// ---------------------------------------------------------------------------------------------
// Formatting

static Str arena_fmt(Arena& a, const char* fmt, ...) IW_PRINTF(2, 3);
static Str arena_fmt(Arena& a, const char* fmt, ...) {
  char buf[128];
  va_list args;
  va_start(args, fmt);
  int n = vsnprintf(buf, sizeof buf, fmt, args);
  va_end(args);
  if (n < 0) return {};
  usize len = min<usize>((usize)n, sizeof buf - 1);
  char* s = arena_array<char>(a, len + 1);
  memcpy(s, buf, len + 1);
  return Str(s, len);
}

Str format_size(Arena& a, u64 bytes) {
  if (bytes < 1024) return bytes == 1 ? Str("1 byte") : arena_fmt(a, "%llu bytes", (unsigned long long)bytes);
  static const char* const units[] = {"KB", "MB", "GB", "TB", "PB"};
  f64 v = (f64)bytes / 1024.0;
  u32 u = 0;
  while (v >= 1024.0 && u + 1 < IW_COUNT(units)) {
    v /= 1024.0;
    u++;
  }
  if (v < 10) return arena_fmt(a, "%.1f %s", v, units[u]);
  return arena_fmt(a, "%.0f %s", v, units[u]);
}

Str format_time(Arena& a, i64 unix_ns) {
  if (!unix_ns) return {};
  fs::LocalTime t = fs::local_time(unix_ns);
  return arena_fmt(a, "%04d-%02u-%02u %02u:%02u", t.year, t.month, t.day, t.hour, t.minute);
}

Str format_count(Arena& a, u64 n) {
  char digits[32];
  int len = snprintf(digits, sizeof digits, "%llu", (unsigned long long)n);
  char out[48];
  usize k = 0;
  for (int i = 0; i < len; i++) {
    if (i && (len - i) % 3 == 0) out[k++] = ',';
    out[k++] = digits[i];
  }
  char* s = arena_array<char>(a, k);
  memcpy(s, out, k);
  return Str(s, k);
}

}  // namespace files
