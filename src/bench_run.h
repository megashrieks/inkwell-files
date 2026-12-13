#pragma once
#include "bench_checks.h"
#include "format/json.h"
#include "gpu/surface.h"

namespace files {

using namespace iw::ui;

struct Startup {
  u64 process = 0, main = 0;
  u64 listed_first = 0, listed_done = 0;  // the initial folder's first batch, its end
  u64 shown = 0;                          // the first frame on the window
  u32 rows_at_show = 0;
  platform::MemoryUsage mem_shown;
};

static f64 ms_between(u64 a, u64 b) { return (f64)(i64)(b - a) * 1e-6; }

struct Samples {
  Array<f64> v;
  f64 median() const {
    if (!v.len) return 0;
    ArenaScope scope(scratch());
    f64* s = arena_array<f64>(scratch(), v.len);
    memcpy(s, v.data, v.len * sizeof(f64));
    for (u32 i = 1; i < v.len; i++) {
      f64 x = s[i];
      u32 j = i;
      for (; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
      s[j] = x;
    }
    return v.len % 2 ? s[v.len / 2] : (s[v.len / 2 - 1] + s[v.len / 2]) * 0.5;
  }
  f64 p90() const {
    if (!v.len) return 0;
    ArenaScope scope(scratch());
    f64* s = arena_array<f64>(scratch(), v.len);
    memcpy(s, v.data, v.len * sizeof(f64));
    for (u32 i = 1; i < v.len; i++) {
      f64 x = s[i];
      u32 j = i;
      for (; j > 0 && s[j - 1] > x; j--) s[j] = s[j - 1];
      s[j] = x;
    }
    return s[(u32)ceil(0.9 * (f64)v.len) - 1];
  }
  f64 max() const {
    f64 m = 0;
    for (f64 x : v) m = x > m ? x : m;
    return m;
  }
};

static void write_folder_report(String& o, Str path, const FolderView& v, f64 first_ms, f64 all_ms) {
  o.append("{\"path\": ");
  iw::json::write_string(o, path);
  o.appendf(", \"rows\": %u, \"first_rows_ms\": %.3f, \"all_rows_ms\": %.3f, \"batches\": %u, \"listing_ms\": %.3f}",
            v.count(), first_ms, all_ms, v.batches, ms_between(v.t_start, v.t_done));
}

template<typename Host>
static i32 run_bench_workloads(Host& b, Runtime& rt, Model* m, const char* out_path, Str bench_folder, Startup& su) {
  b.settle();
  const u64 tick_ns = b.cpu_tick_ns();
  String o;
  o.append("{\n");
  // A rejected workload still reports what it sampled before (#386), unless the backend changed
  // under it: those samples span two backends.
  auto reject = [&](const char* workload, const char* reason, const Samples* samples = nullptr) {
    if (b.backend_changed) {
      workload = "frame";
      reason = "backend-changed";
      samples = nullptr;
    }
    o.appendf("  \"rejected\": {\"workload\": \"%s\", \"reason\": \"%s\"", workload, reason);
    if (samples && samples->v.len)
      o.appendf(", \"count\": %u, \"median_ms\": %.3f, \"p90_ms\": %.3f, \"max_ms\": %.3f", samples->v.len,
                samples->median(), samples->p90(), samples->max());
    o.append("}\n}\n");
    if (!file_write(cstr(out_path), o.str().ptr, o.len())) log_info("files: cannot write %s", out_path);
    return 1;
  };
  o.appendf("  \"startup_ms\": {\"process_to_main\": %.3f, \"main_to_first_batch\": %.3f, \"process_to_shown\": %.3f, "
            "\"rows_at_show\": %u},\n",
            ms_between(su.process, su.main), su.listed_first ? ms_between(su.main, su.listed_first) : -1.0,
            ms_between(su.process, su.shown), su.rows_at_show);
  auto mb = [](u64 bytes) { return (f64)bytes / (1 << 20); };
  o.appendf("  \"shown_mb\": {\"private\": %.2f, \"private_ws\": %.2f, \"working_set\": %.2f},\n",
            mb(su.mem_shown.private_bytes), mb(su.mem_shown.private_working_set), mb(su.mem_shown.working_set));

  // A large folder: navigate, time to the first rows on screen and to all rows.
  u32 view_id = 0;
  {
    u64 t0;
    {
      ArenaScope scope(scratch());
      Str requested = absolute_folder_path(scratch(), bench_folder);
      if (bench_folder.len() && !requested.len()) return reject("folder", "missing-view");
      t0 = time_ns();
      if (requested.len()) navigate(m, requested);
      Tab* tab = active_tab(m);
      FolderView* target = tab && tab->pending ? tab->pending : active_view(m);
      if (!target || (requested.len() && target->path.str() != requested)) return reject("folder", "missing-view");
      view_id = target->id;
    }
    f64 first_ms = 0;
    const char* err = bench_checks::await_listing(m, view_id,
        [&](auto ready, f64 seconds) { return b.wait(ready, seconds); },
        [&] { b.frame(); first_ms = ms_since(t0); });
    if (err) return reject("folder", err);
    b.frame();
    f64 all_ms = ms_since(t0);
    if (!bench_checks::listed(active_tab(m), view_id)) return reject("folder", "missing-view");
    FolderView* v = active_view(m);
    if (bench_folder.len()) {
      o.append("  \"folder\": ");
      write_folder_report(o, bench_folder, *v, first_ms, all_ms);
      o.append(",\n");
    }
  }

  // Scrolling: wheel notches through the rows, a frame each.
  Samples scroll;
  {
    Element* list = bench_checks::scroller(rt.doc.root);
    if (!list) return reject("scroll", "missing-list");
    auto center = [&](Element* el) {
      Rect r = element_box(el, &rt.doc).border;
      return V2{(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
    };
    b.send({.kind = platform::EventKind::MouseMove, .pos = center(list)});
    b.settle();
    f32 notch = -1;
    bench_checks::CpuWindows cpu;
    for (u32 i = 0; i < 600; i++) {
      if (!b.alive()) return reject("scroll", "interrupted", &scroll);
      if (i == 10) cpu.begin(b.clock());
      f64 ms = 0;
      const char* err = bench_checks::scroll_frame(m, view_id, rt, notch, [&](Element* el, f32 dy) {
        b.send({.kind = platform::EventKind::Wheel, .pos = center(el), .wheel = {0, dy}});
        ms = b.frame();
      });
      if (err) return reject("scroll", err, &scroll);
      if (i >= 10) { scroll.v.push(ms); cpu.sample(b.clock()); }
    }
    if (const char* err = cpu.complete(scroll.v.len, 590, tick_ns)) return reject("scroll", err, &scroll);
  }
  o.appendf("  \"scroll\": {\"frames\": %u, \"median_ms\": %.3f, \"p90_ms\": %.3f, \"max_ms\": %.3f},\n", scroll.v.len,
            scroll.median(), scroll.p90(), scroll.max());

  // Filter keystrokes: typing a few letters and deleting them, each keystroke a frame.
  Samples filter;
  {
    // Count the expected results on the verified listing before either clock starts.
    constexpr auto& steps = bench_checks::kFilterSteps;
    u32 expected_rows[IW_COUNT(steps)];
    if (!bench_checks::listed(active_tab(m), view_id)) return reject("filter", "interrupted");
    for (u32 i = 0; i < IW_COUNT(steps); i++) {
      u32 prior = 0;
      while (prior < i && steps[prior] != steps[i]) prior++;
      expected_rows[i] = prior < i ? expected_rows[prior] : bench_checks::matching_rows(*m, *active_view(m), steps[i]);
    }
    bench_checks::CpuWindows cpu;
    Str previous;
    for (u32 round = 0; round < 6; round++) {
      for (u32 i = 0; i < IW_COUNT(expected_rows); i++) {
        if (!b.alive() || !bench_checks::listed(active_tab(m), view_id) || m->filter.str() != previous ||
            active_view(m)->filter_applied.str() != previous) return reject("filter", "interrupted", &filter);
        Str requested = steps[i];
        u64 frame = rt.stats.frame;
        if (round == 1 && !i) cpu.begin(b.clock());
        u64 t = time_ns();
        set_filter(m, requested);
        b.frame();
        f64 ms = ms_since(t);
        if (!bench_checks::listed(active_tab(m), view_id)) return reject("filter", "interrupted", &filter);
        if (const char* err = bench_checks::filter_step(*m, active_view(m), requested, expected_rows[i], frame, rt.stats))
          return reject("filter", err, &filter);
        previous = requested;
        if (round) { filter.v.push(ms); cpu.sample(b.clock()); }
      }
    }
    if (const char* err = cpu.complete(filter.v.len, 50, tick_ns)) return reject("filter", err, &filter);
  }
  o.appendf("  \"filter\": {\"keystrokes\": %u, \"median_ms\": %.3f, \"p90_ms\": %.3f, \"max_ms\": %.3f},\n", filter.v.len,
            filter.median(), filter.p90(), filter.max());

  // Tab switches: a second tab on a small folder (the first one's parent), then back and forth, a
  // frame each (the large folder's rows come back from its tab, nothing is listed again), at least
  // 40 and for at least 1.2 s on the CPU check's clock, so they fill two of its 500 ms windows
  // (TabBenchRun's defaults, #386). "status" tells a complete run ("done") from one that measured
  // nothing or stopped (model.h, TabBench).
  Samples tabs;
  struct {
    bench_checks::CpuWindows cpu;
    TabBenchPair pair{};
    u32 frames = 0;
    u64 drawn = 0;  // rt.stats.frame before the last frame
    const char* error = nullptr;
  } tab_run;
  constexpr TabBenchRun tab_options{};
  TabBench tabs_status = tab_switch_bench(
      m,
      {.alive = [&b] { return b.alive(); },
       .frame = [&] {
         tab_run.drawn = rt.stats.frame;
         b.frame();
       },
       .idle =
           [&] {
             if (rt.pending()) b.frame();
             else b.pause();
           },
       .now = [&b] { return b.wall_ns(); },
       // After each frame, outside the switches' samples (a CPU time query is slow, #386): the frame
       // shows its switch (both tabs keep their listed views, the expected one is active and, after
       // the warm-up, the frame was rendered), then the CPU windows' sample. The first error stops
       // the run.
       .check = [&] {
         u32 n = tab_run.frames++;
         tab_run.error = bench_checks::tab_step(m, tab_run.pair, (n + 1) % 2);
         if (!tab_run.error && n >= 2 && (rt.stats.frame == tab_run.drawn || !rt.stats.rendered))
           tab_run.error = "no-frame";
         if (tab_run.error) return false;
         if (n >= 2) tab_run.cpu.sample(b.clock());
         if (n == 1) tab_run.cpu.begin(b.clock());  // setup and warm-up complete (the 1.2 s count from here)
         return true;
       }},
      &tabs.v, &tab_run.pair, tab_options);
  Str st = tab_bench_name(tabs_status);
  if (tabs_status != TabBench::Done)
    return reject("tab_switch", tabs_status == TabBench::Invalid && tab_run.error ? tab_run.error : st.ptr, &tabs);
  if (const char* err = tab_run.cpu.complete(tabs.v.len, tab_options.switches, tick_ns))
    return reject("tab_switch", err, &tabs);
  o.appendf("  \"tab_switch\": {\"switches\": %u, \"median_ms\": %.3f, \"p90_ms\": %.3f, \"max_ms\": %.3f, \"status\": \"%.*s\"},\n",
            tabs.v.len, tabs.median(), tabs.p90(), tabs.max(), (int)st.len(), st.ptr);
  bool idle = b.idle();
  if (b.backend_changed) return reject("frame", "backend-changed");
  platform::MemoryUsage end = b.memory();
  o.appendf("  \"end_mb\": {\"private\": %.2f, \"private_ws\": %.2f, \"working_set\": %.2f, \"peak_working_set\": %.2f},\n",
            mb(end.private_bytes), mb(end.private_working_set), mb(end.working_set), mb(end.peak_working_set));
  MemoryStats ms = rt.ui.memory();
  o.appendf("  \"document\": {\"elements\": %u, \"components\": %u},\n", ms.elements, ms.components);
  o.appendf("  \"idle\": %s\n}\n", idle ? "true" : "false");
  bool ok = file_write(cstr(out_path), o.str().ptr, o.len());
  if (!ok) log_info("files: cannot write %s", out_path);
  return ok && idle ? 0 : 1;
}

// Window frames can replace the backend from inside a message pump, not just inside Host::frame.
template<typename Host>
i32 run_bench_report(Host& b, Runtime& rt, Model* m, const char* out_path, Str bench_folder, Startup& su) {
  auto* surface = b.current_surface();
  auto redraw = surface->options.changed;
  surface->options.changed = [&b, &redraw] {
    b.backend_changed = true;
    if (redraw) redraw();
  };
  gpu::surface_set_vsync(surface, false);
  i32 status = run_bench_workloads(b, rt, m, out_path, bench_folder, su);
  if (b.current_surface() == surface) surface->options.changed = redraw;  // a pump may have closed the window
  return status;
}

}  // namespace files
