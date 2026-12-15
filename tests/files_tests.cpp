// Standalone test runner for Inkwell Files.
// Pulls the Inkwell test harness and hooks from <INKWELL_DIR>/tests/ and compiles the Files
// test suites against src/inkwell_debug.cpp with test hooks enabled.
#include "test_hooks.h"
#include "test.h"

#include <stdio.h>
#include <stdlib.h>

// Counting and injection hooks declared in test_hooks.h.
thread_local unsigned long long iw_test_line_segment_visits;
thread_local unsigned iw_test_native_face_lookups;
#ifdef _WIN32
thread_local unsigned iw_test_native_files_released, iw_test_native_loader_refs;
#endif
thread_local unsigned long long iw_test_anim_deadline_walks;
thread_local unsigned iw_test_gutter_width_checks, iw_test_gutter_row_inspections;
thread_local const void* iw_test_layout_row_parent;
thread_local unsigned iw_test_layout_row_visits;
thread_local unsigned iw_test_query_width_settlements;
thread_local unsigned long long iw_test_ink_lines;
thread_local unsigned long long iw_test_positioned_admissions;
thread_local unsigned long long iw_test_paint_update_visits;
thread_local unsigned long long iw_test_paint_frames;
thread_local unsigned long long iw_test_scrollbar_parts;
thread_local unsigned iw_test_glyph_mappings;
thread_local unsigned iw_test_scroll_move_bars;
thread_local unsigned iw_test_fade_group_visits;
thread_local unsigned iw_test_group_policy_visits;
thread_local unsigned iw_test_paint_index_bounds;
thread_local unsigned iw_test_paint_child_contributions;
thread_local unsigned long long iw_test_ellipse_pixels, iw_test_ellipse_steps;
thread_local unsigned long long iw_test_clear_slots;
thread_local unsigned long long iw_test_hit_walks;
thread_local unsigned iw_test_hit_checks, iw_test_hit_stores;
thread_local unsigned long long iw_test_shown_slots;
thread_local const void* iw_test_shown_map;
thread_local unsigned iw_test_edit_probes;
thread_local unsigned long long iw_test_command_candidates, iw_test_command_byte_comparisons;
thread_local unsigned iw_test_owns_ids;
thread_local unsigned iw_test_library_node_misuses;
thread_local unsigned long long iw_test_utf8_decodes;
thread_local unsigned iw_test_style_memo_probes, iw_test_style_memo_entries;
thread_local unsigned long long iw_test_dir_auto_visits;
thread_local unsigned iw_test_chart_mask_builds;
thread_local unsigned iw_test_chart_slot_reserves;
thread_local unsigned long long iw_test_chart_path_points, iw_test_chart_sample_copies;
thread_local unsigned long long iw_test_chart_compared;
thread_local const void* iw_test_chart_expected_model;
thread_local unsigned iw_test_chart_current_picks, iw_test_chart_superseded_picks;
thread_local unsigned iw_test_motion_visibility, iw_test_runtime_wake_arms;
thread_local unsigned long long iw_test_paint_slot_grows;
thread_local unsigned long long iw_test_popup_visits;
thread_local unsigned iw_test_table_segment_visits;
thread_local unsigned iw_test_table_bg_checks[2], iw_test_edge_scan, iw_test_edge_clear;
thread_local unsigned iw_test_table_layout_paths;
thread_local unsigned iw_test_box_collections[2];
thread_local unsigned iw_test_table_paint_walks;
thread_local unsigned iw_test_run_route_build_steps;
thread_local unsigned iw_test_run_anchor_steps;
thread_local unsigned iw_test_grid_skip_notes;
thread_local unsigned iw_test_edge_owner_probes;
thread_local unsigned iw_test_editability_visits;
thread_local unsigned long long iw_test_selection_order_steps;
thread_local unsigned long long iw_test_static_selection_paints;
thread_local unsigned long long iw_test_color_glyph_checks;
thread_local unsigned long long iw_test_color_plot_checks;
thread_local unsigned long long iw_test_positioned_probe_writes;
thread_local unsigned iw_test_history_trims;
thread_local int iw_test_refuse_mask = -1;
thread_local unsigned long long iw_test_colr_readback_bytes;
void (*iw_test_profile_after_count)(unsigned long long count);
void (*iw_test_profile_writing)();
void (*iw_test_op_started)(iw::fs::Op*);
void (*iw_test_op_waits_for_watch)();
IwTestOpWaits iw_test_op_waits;
void (*iw_test_file_id)(void*, void*);
void (*iw_test_volume_device)(void*, wchar_t*, unsigned long long);
void (*iw_test_remote)(const char*, unsigned long long, bool*);
void (*iw_test_pause_lookup)(const char*, unsigned long long);
void (*iw_test_op_refused_below)(iw::fs::Op*, const char*, unsigned long long);
void (*iw_test_op_recheck)(iw::fs::Op*);
void (*iw_test_op_refused_sleep)(iw::fs::Op*);
unsigned long long iw_test_op_refused_wait_ns;
void (*iw_test_guarded_trash)(iw::fs::Op*);
bool iw_test_empty_volumes;
IwTestListGate iw_test_next_open, iw_test_next_read, iw_test_next_done;
bool iw_test_hold_image_queue;
thread_local unsigned long long iw_test_image_plan_visits;
unsigned iw_test_d3d11_fail_uploads, iw_test_d3d11_fail_presents, iw_test_d3d11_presents;
bool (*iw_test_fs_save_written)();
bool iw_test_fs_faccessat_eperm;
thread_local unsigned long long iw_test_texture_recovery_polls;
#if IW_DEBUG
thread_local void (*iw_test_log_observer)(const char*);
#endif

namespace iw::test_base {
void pool_waiting_for_helper() {}
}  // namespace iw::test_base

#if IW_ASAN
extern "C" const char* __asan_default_options() { return "detect_stack_use_after_return=1"; }
#endif

namespace iw::test {

namespace {

Case* g_first = nullptr;
Case* g_last = nullptr;
Case* g_current = nullptr;
u32 g_failures = 0;
bool g_verbose = false;
bool g_skipped = false;
Mutex g_failure_lock;
String g_failure_summary;

void on_panic(const char* msg) {
  if (!g_current) return;
  char record[4096];
  snprintf(record, sizeof record, "FAIL %s: %s\n", g_current->name, msg);
  fputs(record, stderr);
}

bool selected(const Case& c, int argc, char** argv) {
  bool filtered = false;
  for (int i = 1; i < argc; i++) {
    if (argv[i][0] == '-') continue;
    filtered = true;
    if (find(cstr(c.name), cstr(argv[i])) >= 0) return true;
  }
  return !filtered;
}

int run(int argc, char** argv) {
  bool verbose = false;
  for (int i = 1; i < argc; i++)
    if (strcmp(argv[i], "-v") == 0) verbose = true;
  g_verbose = verbose;
  set_panic_hook(on_panic);
  u32 passed = 0, failed = 0, skipped = 0, filtered = 0;
  u64 t_all = time_ns();
  for (Case* c = g_first; c; c = c->next) {
    if (!selected(*c, argc, argv)) {
      filtered++;
      continue;
    }
    g_current = c;
    g_failures = 0;
    g_skipped = false;
    u64 t0 = time_ns();
    c->fn();
    f64 ms = ms_since(t0);
    if (scratch().pos != 0) {
      fail(c->file, c->line, "scratch arena not released (%zu bytes still allocated)", scratch().pos);
      arena_reset(scratch(), 0);
    }
    if (g_failures) failed++;
    else if (g_skipped) skipped++;
    else passed++;
    if (verbose && !g_failures && !g_skipped) printf("ok   %8.2f ms  %s\n", ms, c->name);
    g_current = nullptr;
  }
  fputs(g_failure_summary.c_str(), stdout);
  if (filtered) printf("%u filtered out\n", filtered);
  printf("%u passed, %u failed, %u skipped (%.1f ms)\n", passed, failed, skipped, ms_since(t_all));
  fflush(stdout);
  return failed ? 1 : 0;
}

}  // namespace

Register::Register(Case* c) {
  (g_last ? g_last->next : g_first) = c;
  g_last = c;
}

bool verbose() { return g_verbose; }

void skip(const char* why) {
  g_skipped = true;
  printf("SKIP %s: %s\n", g_current->name, why);
}

void fail(const char* file, int line, const char* fmt, ...) {
  char msg[4096];
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg, sizeof msg, fmt, args);
  va_end(args);
  MutexLock lock(g_failure_lock);
  const char* name = g_current ? g_current->name : "?";
  printf("%s:%d: %s: %s\n", file, line, name, msg);
  String record;
  record.appendf("FAIL %s: %s:%d %.*s\n", name, file, line, (int)strcspn(msg, "\r\n"), msg);
  g_failure_summary.append(record.str());
  g_failures++;
}

bool check_near(const char* file, int line, const char* ea, const char* eb, double a, double b, double eps) {
  if (fabs(a - b) <= eps) return true;
  fail(file, line, "expected %s == %s within %g\n    left:  %.9g\n    right: %.9g", ea, eb, eps, a, b);
  return false;
}

void show(String& o, bool v) { o.append(v ? Str("true") : Str("false")); }
void show(String& o, char v) {
  if (v >= 0x20 && v < 0x7F) o.appendf("'%c'", v);
  else o.appendf("'\\x%02x'", (unsigned)(u8)v);
}
void show(String& o, int v) { o.appendf("%d", v); }
void show(String& o, unsigned v) { o.appendf("%u", v); }
void show(String& o, long v) { o.appendf("%ld", v); }
void show(String& o, unsigned long v) { o.appendf("%lu", v); }
void show(String& o, long long v) { o.appendf("%lld", v); }
void show(String& o, unsigned long long v) { o.appendf("%llu", v); }
void show(String& o, double v) { o.appendf("%.9g", v); }
void show(String& o, const char* v) {
  if (v) show(o, cstr(v));
  else o.append("null");
}
void show(String& o, const void* v) {
  if (v) o.appendf("%p", v);
  else o.append("null");
}
void show(String& o, decltype(nullptr)) { o.append("null"); }
void show(String& o, Str v) {
  usize n = min<usize>(v.len(), 200);
  o.append('"');
  for (usize i = 0; i < n; i++) {
    u8 c = (u8)v.ptr[i];
    if (c == '"' || c == '\\') {
      o.append('\\');
      o.append((char)c);
    } else if (c >= 0x20 && c < 0x7F) {
      o.append((char)c);
    } else {
      o.appendf("\\x%02x", (unsigned)c);
    }
  }
  o.append('"');
  if (v.len() > n) o.appendf("... (%zu bytes)", v.len());
}
void show(String& o, V2 v) { o.appendf("(%g, %g)", (f64)v.x, (f64)v.y); }
void show(String& o, Rect r) { o.appendf("[%g, %g, %g, %g]", (f64)r.x0, (f64)r.y0, (f64)r.x1, (f64)r.y1); }
void show(String& o, RectI r) { o.appendf("[%d, %d, %d, %d]", r.x0, r.y0, r.x1, r.y1); }
void show(String& o, Color c) {
  o.appendf("#%02x%02x%02x%02x", (unsigned)c.r, (unsigned)c.g, (unsigned)c.b, (unsigned)c.a);
}

}  // namespace iw::test

int main(int argc, char** argv) { return iw::test::run(argc, argv); }

#define IW_FILES_TESTS_BEFORE_PLATFORM "../tests/files_tests_body.inc"
#include "../src/inkwell_debug.cpp"
