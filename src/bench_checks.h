#pragma once
#include "model.h"
#include "ui/runtime.h"

namespace files::bench_checks {

template<typename Surface, typename Backend, typename Check>
bool finish_frame(Surface* surface, Backend* submitted, Check check) {
  check(surface);
  auto* current = surface->backend;
  if (current != submitted) return false;
  current->finish();
  return true;
}

inline ui::Element* scroller(ui::Element* el, bool in_grid = false) {
  if (!el) return nullptr;
  if (const ui::Attr* role = ui::find_attr(el, "role"); role && role->value == "grid") {
    const ui::Attr* name = ui::find_attr(el, "aria-label");
    in_grid = name && name->value == "Files";
  }
  if (in_grid) {
    if (const ui::Attr* slot = ui::find_attr(el, "data-slot"); slot && slot->value == "virtual-list") return el;
  }
  for (ui::Element* c = el->first; c; c = c->next)
    if (ui::Element* found = scroller(c, in_grid)) return found;
  return nullptr;
}

// Keep the wheel moving in both directions. Small ranges can be crossed in a single notch.
inline f32 wheel(f32 offset, f32 limit, f32 previous) {
  if (offset <= limit * 0.1f) return -1;
  if (offset >= limit * 0.9f) return 1;
  return previous;
}

inline const char* scroll_step(u64 before, const ui::FrameStats& after, f32 old_y, f32 new_y, f32 notch) {
  if (!((old_y - new_y) * notch > 0)) return "unchanged-scroll";
  if (after.frame == before || !after.rendered) return "no-frame";
  return nullptr;
}

// The scripted terms are already folded. Scan all names, not the model's incremental candidates.
inline u32 matching_rows(const Model& m, const FolderView& v, Str requested) {
  u32 matches = 0;
  for (const fs::Entry* entry : v.items) {
    if (!m.settings.show_hidden && (entry->flags & fs::EntryHidden)) continue;
    matches += m.fuzzy ? name_subsequence(entry->name(), requested) : name_contains(entry->name(), requested);
  }
  return matches;
}

inline const char* filter_step(const Model& m, const FolderView* v, Str requested, u32 expected_rows,
                               u64 before, const ui::FrameStats& after) {
  if (after.frame == before || !after.rendered) return "no-frame";
  if (!v || m.filter.str() != requested || v->filter_applied.str() != requested) return "filter-not-applied";
  return v->count() == expected_rows ? nullptr : "wrong-filter-count";
}

inline bool listed(const Tab* t, u32 view_id) {
  return t && !t->pending && t->view && t->view->id == view_id && t->view->phase == Phase::Done;
}

template<typename Drive>
const char* scroll_frame(Model* m, u32 id, ui::Runtime& rt, f32& notch, Drive drive) {
  if (!listed(active_tab(m), id)) return "interrupted";
  ui::Element* list = scroller(rt.doc.root);
  if (!list) return "missing-list";
  f32 y = active_view(m)->scroll_y;
  notch = wheel(list->scroll().y, ui::scroll_max(list).y, notch);
  u64 before = rt.stats.frame;
  drive(list, notch);
  if (!listed(active_tab(m), id)) return "interrupted";
  return scroll_step(before, rt.stats, y, active_view(m)->scroll_y, notch);
}

// The pump (and either frame) can replace the active tab or its view.
template<typename Wait, typename First>
const char* await_listing(Model* m, u32 id, Wait wait, First first_frame) {
  auto current = [&]() -> FolderView* {
    FolderView* v = active_view(m);
    return v && v->id == id ? v : nullptr;
  };
  bool first = wait([&] {
    if (FolderView* v = current()) return v->count() || v->phase != Phase::Listing;
    Tab* t = active_tab(m);
    return !t || !t->pending || t->pending->id != id;
  }, 30);
  if (!first || !current() || !current()->count()) return "no-first-rows";
  first_frame();
  bool done = wait([&] { return !current() || current()->phase != Phase::Listing; }, 60);
  return done && listed(active_tab(m), id) ? nullptr : "listing-incomplete";
}

inline const char* tab_step(Model* m, const TabBenchPair& pair, u32 expected) {
  for (u32 i = 0; i < 2; i++)
    if (!listed(find_tab(m, pair.tab[i]), pair.view[i])) return "listing-incomplete";
  return active_tab(m)->id == pair.tab[expected] ? nullptr : "unchanged-tab";
}

struct Clock {
  u64 wall, cpu;
};

struct CpuWindows {
  Clock origin{}, start{}, last{};
  u32 windows = 0;
  bool all_hot = true, valid = true;

  void begin(Clock now) { origin = start = last = now; }
  void sample(Clock end) {
    valid &= last.cpu != UINT64_MAX && end.cpu != UINT64_MAX && end.cpu >= last.cpu && end.wall >= last.wall;
    last = end;
    // A window spans many process accounting ticks (up to ~16 ms on Windows).
    if (!valid || end.wall - start.wall < 500'000'000) return;
    all_hot &= (f64)(end.cpu - start.cpu) > 0.95 * (f64)(end.wall - start.wall);
    windows++;
    start = end;
  }
  // samples: the workload's, each taken with one sample(); fewer than min_samples is a cut-short run.
  const char* complete(u32 samples, u32 min_samples, u64 tick_ns) const {
    if (!samples || samples < min_samples) return "missing-samples";
    if (!valid || last.wall <= origin.wall) return "clock-unavailable";
    if (windows < 2) {
      if (!tick_ns) return "clock-unavailable";
      // Up to one incomplete tick is unreported. Only accept provably cool short traces.
      return (f64)(last.cpu - origin.cpu) + (f64)(tick_ns - 1) > 0.95 * (f64)(last.wall - origin.wall)
                 ? "cpu-windows-unavailable" : nullptr;
    }
    if (!all_hot || last.wall == start.wall) return all_hot ? "cpu-saturated" : nullptr;
    if (!tick_ns) return "clock-unavailable";
    const u64 wall = last.wall - start.wall, cpu = last.cpu - start.cpu;
    // All full windows were hot. If every whole tail tick was charged, the fraction
    // left over is not evidence that the core became idle.
    if (cpu >= wall - wall % tick_ns) return "cpu-saturated";
    return (f64)cpu > 0.95 * (f64)wall ? "cpu-saturated" : nullptr;
  }
};

// Edits can legitimately leave the same rows, for example "pr" and "pro" both match none.
inline constexpr Str kFilterSteps[] = {"p", "pr", "pro", "pr", "p", "", "i", "in", "i", ""};

}  // namespace files::bench_checks
