#pragma once
// The Files app's sparse tag index. Listing entries carry no tag data. A read-only mapping
// resolves virtualized cards (or a folder prefix for a tag search) without decoding the store.
// Paths, not volume-local file IDs (which can be unavailable), are the keys. No user folder is
// modified. Copies, moves and renames inside the app follow confirmed operation results; changes
// made outside the app do not retarget an annotation. A save writes this instance's changes since
// its last save over the index on disk then, under a per-index writer lock, and replaces it
// atomically: two instances that both tag and save keep each other's tags.
#include "base/base.h"

namespace files {
using namespace iw;

constexpr Str kTagNames[] = {"Important", "Work", "Personal"};
constexpr Str kTagFilters[] = {"tag:important", "tag:work", "tag:personal"};
constexpr u8 kAllTags = (1u << IW_COUNT(kTagNames)) - 1;

inline int tag_path_compare(Str a, Str b) {
  for (usize i = 0; i < min(a.len(), b.len()); i++) {
    u8 x = (u8)a[i], y = (u8)b[i];
#if IW_OS_WINDOWS
    if (x == '/') x = '\\';
    if (y == '/') y = '\\';
    if (x >= 'A' && x <= 'Z') x += 32;
    if (y >= 'A' && y <= 'Z') y += 32;
#endif
    if (x != y) return (int)x - y;
  }
  return a.len() == b.len() ? 0 : a.len() < b.len() ? -1 : 1;
}

struct TagRow {
  Str path;
  u8 mask = 0;
};

struct TaggedPath {
  String path;
  u8 mask = 0;
};

// Little-endian count, one absolute end offset per sorted record, then [mask, raw path bytes].
// Bounds are checked at the point of use; opening the index doesn't walk its pages.
struct TagSnapshot {
  FileMap map;
  u32 word(u32 i) const {
    const u8* b = map.data + (usize)i * 4;
    return b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
  }
  u32 count() const {
    if (map.size < 4 || map.size > 0xffffffffu) return 0;
    u32 n = word(0);
    return n <= (map.size - 4) / 6 ? n : 0;
  }
  TagRow row(u32 i) const {
    u32 n = count();
    if (i >= n) return {};
    u32 header = (n + 1) * 4, a = i ? word(i) : header, b = word(i + 1);
    if (a < header || b > map.size || b <= a || b - a < 2) return {};
    u8 mask = map.data[a];
    if (!mask || mask > kAllTags) return {};
    return {Str((const char*)map.data + a + 1, b - a - 1), mask};
  }
};

struct TagStore {
  String file;  // configured once before use; empty for an in-memory session
  mutable TagSnapshot snapshot;
  FileMap baseline;  // pinned immutable version once the first edit materializes the rows
  mutable bool opened = false, readable = true;
  Array<TaggedPath> edits;
  // What set() changed since the last save (sorted, absolute masks, 0: removed): a save writes these
  // over the index on disk then, which another instance may have saved since.
  Array<TaggedPath> changes;
  bool dirty = false;
  // tags.db is opening on a worker (tags_open_start in model.h): until it is open the store reads
  // as empty and set() changes nothing. Without that worker the store opens on its first read, on
  // the calling thread.
  bool loading = false;

  ~TagStore() {
    file_unmap(&snapshot.map);
    file_unmap(&baseline);
  }
  void open() const;
  u32 count() const {
    if (loading) return 0;
    if (!opened) open();
    return snapshot.map.data ? snapshot.count() : edits.len;
  }
  TagRow row(u32 i) const {
    return snapshot.map.data ? snapshot.row(i) : TagRow{edits[i].path.str(), edits[i].mask};
  }
  u32 lower(Str path) const {
    u32 lo = 0, hi = count();
    while (lo < hi) {
      u32 mid = lo + (hi - lo) / 2;
      if (tag_path_compare(row(mid).path, path) < 0) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }
  u8 get(Str path) const {
#ifdef IW_TEST_FILES_TAG_READ
    IW_TEST_FILES_TAG_READ();
#endif
    u32 i = lower(path);
    if (i == count()) return 0;
    TagRow hit = row(i);
    return !tag_path_compare(hit.path, path) ? hit.mask : 0;
  }
  // The range under a folder, with its trailing separator already in prefix.
  template<typename F> void under(Str prefix, F visit) const {
    u32 n = count();
    for (u32 i = lower(prefix); i < n; i++) {
      TagRow hit = row(i);
      if (hit.path.len() < prefix.len() || tag_path_compare(sub(hit.path, 0, prefix.len()), prefix)) break;
      visit(hit);
    }
  }
  bool set(Str path, u8 mask);
  // Writes the changes over the index on disk under its writer lock (a staged copy replaces it):
  // when another instance saved since, both instances' tags stay and a path both changed keeps this
  // save's. False: nothing was written and the changes stay for the next save; why then says what
  // failed ("is in use", "cannot be read", "is damaged", "cannot be written").
  bool save(const char** why = nullptr);
  // A save (save(), or the app's on a worker, with changes taken) wrote written. merged: it holds
  // another instance's rows too, so they replace the edits and the changes since go over them.
  void published(FileMap written, bool merged);
};

}  // namespace files
