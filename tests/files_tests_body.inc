// Included by src/inkwell_debug.cpp (via tests/files_tests.cpp) right after platform/fs.cpp
// and right before OS windowing backends (keeping Xlib macros out of Files tests).

#if !IW_OS_WINDOWS
#include <fcntl.h>
#include <sched.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

void iw_test_hold_image_queue_set(bool hold) {
  auto& p = iw::ui::images_detail::img_pool();
  iw::MutexLock lock(p.mu);
  iw_test_hold_image_queue = hold;
  if (!hold) iw::cond_wake_all(&p.work);
}

IwTestFsPost iw_test_fs_get_post() { return iw::fs::fs_load(&iw::fs::g_fs_test_post); }

namespace iw::test_images {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"
static const u8 kImg_base420_jpg[] = {
#embed "data/images/base420.jpg"
};
#pragma clang diagnostic pop
Slice<const u8> base420_jpg() { return {kImg_base420_jpg, sizeof kImg_base420_jpg}; }
}  // namespace iw::test_images

namespace iw::ui::style_test {
f64 contrast_ratio(Color text, Color surface) {
  auto luminance = [](Color c) {
    auto channel = [](u8 v) {
      f64 s = v / 255.;
      return s <= .04045 ? s / 12.92 : pow((s + .055) / 1.055, 2.4);
    };
    return .2126 * channel(c.r) + .7152 * channel(c.g) + .0722 * channel(c.b);
  };
  f64 bg = luminance(surface), fg = luminance(text);
  return (max(bg, fg) + .05) / (min(bg, fg) + .05);
}
}  // namespace iw::ui::style_test

namespace iw::test_platform {
bool platform_ready(bool skip_without_display = true) {
  static int state = 0;  // 0: not tried, 1: ready, 2: unavailable
  if (!state) state = platform::init() ? 1 : 2;
  if (state == 2 && skip_without_display) test::skip("platform initialization unavailable: no display");
  return state == 1;
}
}  // namespace iw::test_platform

namespace iw::test_fs {

static struct {
  bool ready;
  bool platform;
  fs::FsMutex lock;
  Array<Fn<void()>> tasks;
  Array<Fn<void()>> running;
} g_loop;

static void queue_post(Fn<void()> task) {
  fs::fs_lock(g_loop.lock);
  g_loop.tasks.push(task);
  fs::fs_unlock(g_loop.lock);
}

static void loop_init() {
  if (g_loop.ready) return;
  g_loop.ready = true;
  g_loop.platform = iw::test_platform::platform_ready(false);
  if (!g_loop.platform) fs::test_set_post(queue_post);
}

static void pump() {
  if (g_loop.platform) {
    platform::pump();
    return;
  }
  fs::fs_lock(g_loop.lock);
  swap(g_loop.tasks, g_loop.running);
  fs::fs_unlock(g_loop.lock);
  for (Fn<void()>& t : g_loop.running) t();
  g_loop.running.clear();
}

static void yield() {
#if IW_OS_WINDOWS
  SwitchToThread();
#else
  sched_yield();
#endif
}

template<typename F> static bool wait_for(F&& done, u64 timeout_ns = test::kWatchdogNs) {
  u64 end = time_ns() + timeout_ns;
  for (;;) {
    pump();
    if (done()) return true;
    if (time_ns() > end) return false;
    yield();
  }
}

static bool settle() { return wait_for([] { return fs::idle(); }); }

struct PrivateOpLoop {
  bool ready = g_loop.ready, platform = g_loop.platform;
  decltype(fs::g_fs_test_post) post = fs::fs_load(&fs::g_fs_test_post);
  PrivateOpLoop() {
    g_loop.ready = true;
    g_loop.platform = false;
    fs::test_set_post(queue_post);
    fs::fs_store(&iw_test_empty_volumes, true);
  }
  ~PrivateOpLoop() {
    IW_CHECK(settle());
    fs::fs_store(&iw_test_empty_volumes, false);
    fs::test_set_post(post);
    g_loop.ready = ready;
    g_loop.platform = platform;
  }
};

struct DirList {
  Arena entries{}, names{};
  Slice<const fs::Entry> all;
  fs::OsResult res;
  explicit DirList(Str path, bool details = true) {
    ArenaScope scope(scratch());
    fs::DirReader r;
    r.cap = 64 << 10;
    r.buf = (u8*)arena_alloc(scratch(), r.cap, 16);
    r.details = details;
    fs::EntrySink sink = {.entries = &entries, .names = &names};
    if (fs::dir_open(&r, path, &res)) {
      while (fs::dir_read(&r, sink, &res)) {
      }
      fs::dir_close(&r);
    }
    all = {(const fs::Entry*)entries.base, sink.count};
  }
  ~DirList() {
    arena_destroy(entries);
    arena_destroy(names);
  }
  const fs::Entry* find(Str name) const {
    for (const fs::Entry& e : all)
      if (e.name() == name) return &e;
    return nullptr;
  }
};

static Str join(Str a, Str b) { return fs::path_join(scratch(), a, b); }

static bool exists(Str path) {
  fs::Entry e;
  fs::OsResult r;
  ArenaScope scope(scratch());
  return fs::os_stat(scratch(), path, &e, &r);
}

static fs::Entry stat_of(Str path) {
  fs::Entry e;
  fs::OsResult r;
  fs::os_stat(scratch(), path, &e, &r);
  return e;
}

static bool make_dir(Str path) {
  fs::OsResult r;
  return fs::os_create_dir(path, &r);
}

struct OwnedOpFolder {
  Str root;
  Slice<const Str> entries;
  OwnedOpFolder(const char* tag, Slice<const Str> names) : entries(names) {
    Str base = platform::known_folder(scratch(), platform::Folder::Temp);
    if (!base.len()) return;
    String name;
    name.appendf("iw-op-%s-%llu", tag, (unsigned long long)time_ns());
    Str path = join(base, name.str());
    if (make_dir(path)) root = path;
  }
  Str at(Str name) const { return join(root, name); }
  ~OwnedOpFolder() {
    if (!root.len()) return;
    fs::Entry entry;
    fs::OsResult res;
    for (Str name : entries) {
      Str path = at(name);
      if (fs::os_stat(scratch(), path, &entry, &res)) fs::os_remove(path, entry, &res);
    }
    if (fs::os_stat(scratch(), root, &entry, &res)) fs::os_remove(root, entry, &res);
  }
};

static bool write_file(Str path, Str data, bool append = false) {
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  HANDLE h = CreateFileW(fs::win_path(scratch(), path), append ? FILE_APPEND_DATA : GENERIC_WRITE,
                         FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, append ? OPEN_ALWAYS : CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD put = 0;
  bool ok = !data.len() || (WriteFile(h, data.ptr, (DWORD)data.len(), &put, nullptr) && put == data.len());
  CloseHandle(h);
  return ok;
#else
  int fd = open(fs::fs_dup(scratch(), path), O_WRONLY | O_CREAT | O_CLOEXEC | (append ? O_APPEND : O_TRUNC), 0644);
  if (fd < 0) return false;
  bool ok = !data.len() || write(fd, data.ptr, data.len()) == (ssize_t)data.len();
  close(fd);
  return ok;
#endif
}

[[maybe_unused]] static bool write_size(Str path, usize size) {
  ArenaScope scope(scratch());
  char* buf = (char*)arena_alloc(scratch(), size + 1, 16);
  for (usize i = 0; i < size; i++) buf[i] = (char)('a' + i % 26);
  return write_file(path, Str(buf, size));
}

static bool read_file(Str path, String* out) {
  out->clear();
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  HANDLE h = CreateFileW(fs::win_path(scratch(), path), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  char buf[4096];
  DWORD got = 0;
  while (ReadFile(h, buf, sizeof buf, &got, nullptr) && got) out->append(Str(buf, got));
  CloseHandle(h);
#else
  int fd = open(fs::fs_dup(scratch(), path), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  char buf[4096];
  ssize_t got;
  while ((got = read(fd, buf, sizeof buf)) > 0) out->append(Str(buf, (usize)got));
  close(fd);
#endif
  return true;
}

[[maybe_unused]] static String text_of(Str path) {
  String s;
  if (!read_file(path, &s)) s.append("<missing>");
  return s;
}

static void remove_tree(Str path, const fs::Entry& e) {
  IW_CHECK(find(path, "iw-fs-") >= 0);
  if (e.is_dir() && !(e.flags & (fs::EntryLink | fs::EntryJunction))) {
    ArenaScope scope(scratch());
    DirList d(path, false);
    for (const fs::Entry& c : d.all) remove_tree(join(path, c.name()), c);
  }
  fs::OsResult r;
#if IW_OS_WINDOWS
  if (e.flags & fs::EntryReadonly) SetFileAttributesW(fs::win_path(scratch(), path), FILE_ATTRIBUTE_NORMAL);
#endif
  fs::os_remove(path, e, &r);
}

static void remove_tree(Str path) {
  ArenaScope scope(scratch());
  fs::Entry e;
  fs::OsResult r;
  if (fs::os_stat(scratch(), path, &e, &r)) remove_tree(path, e);
}

struct TempDir {
  String path;
  bool ok = false;
  static u32 next_suffix() {
    static u32 counter = 0;
    return ++counter;
  }
  explicit TempDir(const char* tag, Str base = {}, u32 suffix = next_suffix()) {
    ArenaScope scope(scratch());
    bool system = !base.len();
    if (system) base = platform::known_folder(scratch(), platform::Folder::Temp);
    IW_CHECK(base.len());
#if IW_OS_WINDOWS
    u32 pid = GetCurrentProcessId();
#else
    u32 pid = (u32)getpid();
#endif
    path.appendf("%.*s%ciw-fs-%s-%u-%u", (int)base.len(), base.ptr, fs::kSeparator, tag, pid, suffix);
    ok = make_dir(path.str());
    if (system) IW_CHECK(ok);
  }
  ~TempDir() {
    if (ok) remove_tree(path.str());
  }
  Str str() const { return path.str(); }
  Str at(Str name) const { return join(path.str(), name); }
};

#if IW_OS_WINDOWS
[[maybe_unused]] static void set_attrs(Str path, DWORD add) {
  ArenaScope scope(scratch());
  wchar_t* w = fs::win_path(scratch(), path);
  SetFileAttributesW(w, (GetFileAttributesW(w) & ~(DWORD)FILE_ATTRIBUTE_NORMAL) | add);
}

static bool make_junction(Str link, Str target) {
  ArenaScope scope(scratch());
  if (!make_dir(link)) return false;
  wchar_t* t = fs::win_path(scratch(), target);
  usize n = wcslen(t) - 4;
  const wchar_t* plain = t + 4;
  usize sub_bytes = (n + 4) * 2, print_bytes = n * 2;
  usize data_len = 8 + sub_bytes + 2 + print_bytes + 2;
  u8* buf = (u8*)arena_alloc_zero(scratch(), 8 + data_len, 8);
  u32 tag = IO_REPARSE_TAG_MOUNT_POINT;
  u16 dl = (u16)data_len, so = 0, sl = (u16)sub_bytes, po = (u16)(sub_bytes + 2), pl = (u16)print_bytes;
  memcpy(buf, &tag, 4);
  memcpy(buf + 4, &dl, 2);
  memcpy(buf + 8, &so, 2);
  memcpy(buf + 10, &sl, 2);
  memcpy(buf + 12, &po, 2);
  memcpy(buf + 14, &pl, 2);
  wchar_t* names = (wchar_t*)(buf + 16);
  memcpy(names, L"\\??\\", 8);
  memcpy(names + 4, plain, n * 2);
  memcpy(names + n + 5, plain, n * 2);
  fs::OsResult r;
  return fs::win_set_reparse(fs::win_path(scratch(), link), buf, (DWORD)(8 + data_len), &r);
}

[[maybe_unused]] static bool make_symlink(Str link, Str target, bool dir) {
  ArenaScope scope(scratch());
  wchar_t* t = fs::win_path(scratch(), target);
  return CreateSymbolicLinkW(fs::win_path(scratch(), link), t + 4,
                             SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE | (dir ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0));
}
#else
static bool make_symlink(Str link, Str target, bool) {
  ArenaScope scope(scratch());
  return symlink(fs::fs_dup(scratch(), target), fs::fs_dup(scratch(), link)) == 0;
}
#endif

[[maybe_unused]] static bool make_hardlink(Str link, Str target) {
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  return CreateHardLinkW(fs::win_path(scratch(), link), fs::win_path(scratch(), target), nullptr);
#else
  return ::link(fs::fs_dup(scratch(), target), fs::fs_dup(scratch(), link)) == 0;
#endif
}

[[maybe_unused]] static bool make_dir_link(Str link, Str target) {
#if IW_OS_WINDOWS
  return make_junction(link, target);
#else
  return make_symlink(link, target, true);
#endif
}

[[maybe_unused]] static bool is_dir_link(const fs::Entry& e) {
  return e.is_dir() && (e.flags & (fs::EntryLink | fs::EntryJunction));
}

#if IW_OS_LINUX
struct ModeGuard {
  String path;
  mode_t restore;
  ~ModeGuard() {
    if (path.len()) chmod(path.c_str(), restore);
  }
};
#endif

struct SavedTransfer {
  String source, destination;
  u32 flags, sequence;
  bool merged_dir;
};

struct SavedLeaf {
  String root, source;
  fs::Entry entry;
  Array<u64> folders;
};

struct OpState {
  bool done = false;
  fs::OpResult result;
  String path;
  Array<String> trashed;
  Array<String> completed_sources;
  Array<String> placed_from, placed_to;
  Array<String> renamed_from, renamed_to;
  Array<SavedTransfer> transfers;
  Array<fs::Entry> placed;
  Array<u8> placed_existing;
  Array<SavedLeaf> placed_leaves;
  Array<SavedLeaf> remaining;
  u32 progress_calls = 0;
  u64 last_bytes = 0, last_total = 0;
  u32 last_items = 0;
  bool monotonic = true;
  u32 conflicts = 0;
  fs::Resolution answer = fs::Resolution::Skip;
  bool answer_all = false;
  bool cancel_on_progress = false;
  bool cancel_on_bytes = false;
  fs::Op* op = nullptr;
};

[[maybe_unused]] static fs::Op* run_op(OpState* st, fs::OpOptions o) {
  o.on_progress = [st](fs::Op* op, const fs::OpProgress& p) {
    st->progress_calls++;
    if (p.bytes_done < st->last_bytes || p.items_done < st->last_items) st->monotonic = false;
    st->last_bytes = p.bytes_done;
    st->last_total = p.bytes_total;
    st->last_items = p.items_done;
    if ((st->cancel_on_progress && p.items_done > 0) || (st->cancel_on_bytes && p.bytes_done > 0)) fs::op_cancel(op);
  };
  if (!o.on_conflict)
    o.on_conflict = [st](fs::Op* op, const fs::OpConflict& c) {
      st->conflicts++;
      IW_CHECK(c.source.len() && c.target.len() && c.target_entry.name_len);
      fs::op_resolve(op, st->answer, st->answer_all);
    };
  o.on_done = [st](fs::Op*, const fs::OpResult& r) {
    st->done = true;
    st->result = r;
    st->result.error_path = {};
    st->path.append(r.path);
    st->result.path = {};
    for (Str t : r.trashed) st->trashed.emplace().append(t);
    st->result.trashed = {};
    for (Str source : r.completed_sources) st->completed_sources.emplace().append(source);
    st->result.completed_sources = {};
    for (const fs::OpPlaced& p : r.placed) {
      st->placed_from.emplace().append(p.source);
      st->placed_to.emplace().append(p.path);
      st->placed.push(p.entry);
      st->placed_existing.push(p.existing);
      for (const fs::OpRemaining& leaf : p.leaves) {
        SavedLeaf& s = st->placed_leaves.emplace();
        s.root.append(leaf.root);
        s.source.append(leaf.source);
        s.entry = leaf.entry;
        for (u64 id : leaf.folders) s.folders.push(id);
      }
    }
    st->result.placed = {};
    for (const fs::OpRemaining& leaf : r.remaining) {
      SavedLeaf& s = st->remaining.emplace();
      s.root.append(leaf.root);
      s.source.append(leaf.source);
      s.entry = leaf.entry;
      for (u64 id : leaf.folders) s.folders.push(id);
    }
    st->result.remaining = {};
    for (const auto& [source, destination] : r.renamed_children) {
      st->renamed_from.emplace().append(source);
      st->renamed_to.emplace().append(destination);
    }
    st->result.renamed_children = {};
    for (const fs::OpTransfer& t : r.transfers)
      st->transfers.push({String(t.source), String(t.actual_destination), t.flags, t.sequence, t.merged_dir});
    st->result.transfers = {};
  };
  st->op = fs::op_start(o);
  return st->op;
}

[[maybe_unused]] static bool run_sync(OpState* st, const fs::OpOptions& o) {
  run_op(st, o);
  return wait_for([&] { return st->done; });
}

struct BareOp {
  fs::Op op;
  BareOp() { op.read_buf = (u8*)heap_alloc(fs::kOpReadBuffer); }
  ~BareOp() {
    arena_destroy(op.arena);
    arena_destroy(op.walk);
    arena_destroy(op.moved_names);
    heap_free(op.read_buf);
  }
};

}  // namespace iw::test_fs

#ifdef small
#undef small
#endif

#include "test_files.cpp"
#include "test_files_thumbnail_demand.cpp"
