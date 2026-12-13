// Inkwell Files: a fast native file manager built with the Inkwell UI library.
//
//   files [options] [folder]   Opens folder (else the last one, else Home) in a window: tabs, the
//                              sidebar (places, drives, folders), the path bar, the filter, the
//                              grouped cards or details list, the preview pane and the status bar.
//                              Keyboard first: arrows, Enter, Backspace,
//                              F2, Delete, Ctrl+C/X/V, Ctrl+T/W/Tab, Alt+Left/Right/Up, Ctrl+L, Ctrl+F,
//                              Ctrl+K the command palette.
//   --theme ID                 This run's theme, over the saved one and not saved: an id such as
//                              blue or graphite-lime (the palette's Change theme picks and saves one)
//   --mode light|dark|system   This run's mode, over the saved one and not saved
//   --system-title-bar         The system's title bar (the tabs in a row below it), not the app's
//   -h, --help                 Show usage and exit
//   -v, --version              Show version and exit
//
// Dev/debug builds (IW_DEV=1 / IW_DEBUG=1) also support --bench, --bench-folder, --fresh, --cpu,
// and --screenshot list|grid|empty|palette|theme OUT.png [options].
//
// Startup: the initial folder is listed on a worker before the window exists (fs::list), and the
// first frame (drawn by the CPU rasterizer while the GPU starts) waits for its rows a little, so the
// window appears with the folder in it. Nothing on the UI thread touches the disk: listings,
// watchers, operations, volumes and places run on workers (platform/fs.h). An idle window runs no
// frames and uses no CPU.
//
// Settings (the last folder, window size, per-folder sort, columns, hidden files, view, theme and
// mode) live in <Config>/inkwell-files/settings.txt, written on a worker about a second after a
// change, and on exit (the window's place: when it closes). The separate tags.db is a sparse,
// path-keyed app index, mapped on a worker at start (no tags show until it is open) and saved the
// same way; tags never write streams or sidecars into the browsed folder. When the session ends
// (log off, restart) both are written on the UI thread, before the process ends.
#include "base/base.h"
#include "ui/app_window.h"

#ifndef IW_DEV
#define IW_DEV IW_DEBUG
#endif
#ifndef IW_APP_VERSION
#define IW_APP_VERSION "0.1.0-dev"
#endif

#include "files_app.h"
#if IW_DEV
#include "bench_run.h"
#endif
#include "theme_flags.h"
#if IW_DEBUG
#include "screenshot.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#if IW_DEBUG && IW_OS_WINDOWS
#include <corecrt_startup.h>
#endif

namespace files {

namespace pf = iw::platform;

// ---------------------------------------------------------------------------------------------
// The platform's services

// A file URL for path: Windows "file:///C:/a%20b/c.txt" ("file://server/share/x" for UNC paths),
// elsewhere "file:///home/a%20b". ASCII that URLs reserve is escaped; other bytes are escaped too,
// except on Windows, where the shell reads escapes in the ANSI code page: there UTF-8 stays as it is.
static Str file_url(Arena& a, Str path) {
  char* out = arena_array<char>(a, path.len() * 3 + 16);
  usize n = 0;
  auto put = [&](Str s) {
    memcpy(out + n, s.ptr, s.len());
    n += s.len();
  };
#if IW_OS_WINDOWS
  bool unc = path.len() >= 2 && (path[0] == '\\' || path[0] == '/') && (path[1] == '\\' || path[1] == '/');
  put(unc ? Str("file:") : Str("file:///"));
#else
  put("file://");
#endif
  static const char hex[] = "0123456789ABCDEF";
  for (char ch : path) {
    u8 c = (u8)ch;
#if IW_OS_WINDOWS
    if (c == '\\') c = '/';
    bool keep = c >= 0x80;
#else
    bool keep = false;
#endif
    keep |= (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~' || c == '/' || c == ':';
    if (keep) {
      out[n++] = (char)c;
    } else {
      out[n++] = '%';
      out[n++] = hex[c >> 4];
      out[n++] = hex[c & 15];
    }
  }
  return Str(out, n);
}

Host platform_host() {
  Host h;
  h.post = [](Fn<void()> task) { pf::post(task); };
  h.now = [] { return time_ns(); };
  h.open = [](Str path) {
    ArenaScope scope(scratch());
    return pf::open_url(file_url(scratch(), path));
  };
  h.clipboard_write = [](Slice<const Str> paths, bool cut) {
    pf::TransferData d;
    d.files = paths;
    d.files_effect = cut ? pf::DropMove : pf::DropCopy;
    return pf::clipboard_write(d);
  };
  h.clipboard_read = [](Arena& a, Slice<const Str>* paths, bool* cut) {
    pf::TransferData d;
    if (!pf::clipboard_read(a, &d, pf::FormatFiles)) return false;
    *paths = d.files;
    *cut = d.files_effect == pf::DropMove;
    return d.files.len > 0;
  };
  h.clipboard_has_files = [] { return (pf::clipboard_formats() & pf::FormatFiles) != 0; };
  h.clipboard_change_count = [] { return pf::clipboard_change_count(); };
  h.clipboard_cut_pasted = [](u64 seq) { pf::clipboard_cut_pasted(seq); };
  h.clipboard_text = [](Str text) {
    pf::TransferData d;
    d.text = text;
    return pf::clipboard_write(d);
  };
  return h;
}

// Host::drag_files for the app's window: the press that started the drag ends in the UI first (the
// drag takes the button: no release comes), then the platform drags the files.
static Fn<bool(Slice<const Str>)> platform_drag(AppWindow* app, Model* m) {
  return [app, m](Slice<const Str> paths) {
    if (!app->window) return false;
    app->on_event(app->window, {.kind = pf::EventKind::MouseCancel});
    pf::DragDesc d;
    d.data.files = paths;
    d.effects = pf::DropCopy | pf::DropMove | pf::DropLink;
    return pf::drag_start(app->window, d, [m](const pf::DragResult& r) { drag_done(m, (u8)r.effect, r.delete_source); });
  };
}

// ---------------------------------------------------------------------------------------------
// Settings

static Str settings_dir(Arena& a) {
  Str config = pf::known_folder(a, pf::Folder::Config);
  return config.len() ? fs::path_join(a, config, "inkwell-files") : Str();
}

static Str settings_path(Arena& a) {
  Str dir = settings_dir(a);
  return dir.len() ? fs::path_join(a, dir, "settings.txt") : Str();
}

// The folder the settings go to, made on a worker if it is missing (done long before exit).
static void settings_prepare() {
  ArenaScope scope(scratch());
  Str dir = settings_dir(scratch());
  if (dir.len()) fs::op_start({.kind = fs::OpKind::CreateFolder, .target = dir, .conflicts = fs::Resolution::Skip});
}

// Where the window is, for the settings' next save (read while the window still exists): its
// normal frame and maximized state, and its size when it is not maximized.
static void capture_placement(AppWindow* app, Model* m) {
  if (!app->window) return;
  Persist& p = m->persist;
  RectI frame;
  bool max = false;
  if (pf::window_placement(app->window, &frame, &max) && !frame.empty()) {
    p.window[0] = frame.x0, p.window[1] = frame.y0, p.window[2] = frame.w(), p.window[3] = frame.h();
    p.window_valid = true;
    p.maximized = max;
  }
  if (!max) {
    f32 scale = pf::window_scale(app->window);
    V2i px = pf::window_size_px(app->window);
    p.size[0] = (i32)((f32)px.x / scale + 0.5f), p.size[1] = (i32)((f32)px.y / scale + 0.5f);
  }
}

void files_sleep_ms(u32 ms);  // defined with the platform layer (end of the file)

static void print_usage(FILE* out) {
  fprintf(out,
          "Usage: files [options] [folder]\n"
          "\n"
          "Options:\n"
          "  --theme ID                Override the theme for this session (e.g. blue, graphite-lime)\n"
          "  --mode light|dark|system  Override the color mode for this session\n"
          "  --system-title-bar        Use the operating system title bar\n"
          "  -h, --help                Show this help message and exit\n"
          "  -v, --version             Show version information and exit\n");
}

#if IW_DEV
// ---------------------------------------------------------------------------------------------
// Benchmark

struct Bench {
  AppWindow* app;
  bool backend_changed = false;

  gpu::Surface* current_surface() const { return app->surface; }
  void send(pf::Event e) {
    e.time = time_ns();
    app->on_event(app->window, e);
  }
  // A frame as the window runs it, the GPU drained; returns its total ms (runtime and GPU finish).
  // A close answered during the frame (a message while a render thread waits) takes the surface.
  f64 frame() {
    if (backend_changed) return 0;
    u64 t = time_ns();
    if (!app->surface) return 0;
    gpu::Backend* b = app->surface->backend;
    app->rt.frame(b);
    if (!app->surface) return ms_since(t);
    if (!bench_checks::finish_frame(app->surface, b, gpu::surface_check)) backend_changed = true;
    return ms_since(t);
  }
  void settle() {
    for (u32 i = 0; i < 16 && !backend_changed && app->rt.pending(); i++) frame();
  }
  bool alive() {
    if (backend_changed) return false;
    return pf::pump() && app->window && !backend_changed;
  }
  // Runs the loop until done() (posted listing results arrive through pump), at most `seconds`.
  template<typename F> bool wait(F&& done, f64 seconds) {
    u64 end = time_ns() + (u64)(seconds * 1e9);
    while (!done()) {
      if (!alive() || time_ns() > end) return false;
      if (app->rt.pending()) frame();
      else files_sleep_ms(1);
    }
    return true;
  }
  static u64 cpu_ns();
  static u64 cpu_tick_ns();
  // The tab switches' clock, and the CPU windows' (a process CPU time query: slow, so never inside a
  // timed sample, #386).
  static u64 wall_ns() { return time_ns(); }
  static bench_checks::Clock clock() { return {time_ns(), cpu_ns()}; }
  bool idle() {
    // Idle: no frame is asked for once the scrollbars faded.
    u64 until = time_ns() + 2 * kScrollbarHideNs;
    while (time_ns() < until && alive() && (app->rt.pending() || app->rt.wake_at())) {
      u64 at = app->rt.wake_at();
      if (app->rt.pending() || (at && at <= time_ns())) frame();
    }
    return !app->rt.pending() && app->rt.wake_at() == 0;
  }
  pf::MemoryUsage memory() { return pf::memory_usage(); }
  void pause() { files_sleep_ms(1); }
};

static i32 run_bench(AppWindow* app, Model* m, const char* out_path, Str bench_folder, Startup& su) {
  Bench b{app};
  i32 status = run_bench_report(b, app->rt, m, out_path, bench_folder, su);
  if (app->window) app->close();
  return status;
}
#endif

}  // namespace files

int main(int argc, char** argv) {
  using namespace iw;
  using namespace files;
#if IW_DEBUG
  if (argc > 1 && strcmp(argv[1], "--screenshot") == 0) {
    String err;
    Slice<const char* const> args{argv + 2, (usize)argc - 2};
#if IW_OS_WINDOWS
    // Only the ASCII mode flag is safe to inspect in main's code-page argv.
    if (_configure_wide_argv(_crt_argv_unexpanded_arguments) || !__wargv || __argc < 2) {
      fprintf(stderr, "files --screenshot: cannot read the Unicode command line\n");
      return 2;
    }
    ArenaScope scope(scratch());
    Array<const char*> utf8;
    for (int i = 2; i < __argc; i++)
      utf8.push(utf16_to_utf8(scratch(), (const u16*)__wargv[i], wcslen(__wargv[i])).ptr);
    args = utf8.slice();
#endif
    int rc = shots::command(args, err);
    if (rc) fprintf(stderr, "files --screenshot: %s\n", err.c_str());
    return rc;
  }
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--screenshot") == 0) {
      fprintf(stderr,
              "files: --screenshot must come first; use files --screenshot list|grid|empty|palette|theme OUT.png [options]\n");
      return 2;
    }
  }
#endif
#if IW_DEV
  Startup su;
  su.main = time_ns();
  su.process = pf::process_start_time_ns();
  const char* bench = nullptr;
  const char* bench_folder = nullptr;
  bool cpu_only = false, fresh = false;
#endif
  const char* folder_arg = nullptr;
  bool system_title_bar = false;
  // This run's look (--theme, --mode): over the settings' and not saved.
  const ThemeRow* theme_flag = nullptr;
  ThemeMode mode_flag = ThemeMode::System;
  bool has_mode = false;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
      print_usage(stdout);
      fflush(stdout);
      return 0;
    } else if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--version") == 0) {
      fprintf(stdout, "Inkwell Files %s\n", IW_APP_VERSION);
      fflush(stdout);
      return 0;
    }
#if IW_DEV
    else if (strcmp(argv[i], "--bench") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "files: --bench requires an output path\n");
        fflush(stderr);
        return 2;
      }
      bench = argv[++i];
    } else if (strcmp(argv[i], "--fresh") == 0) {
      fresh = true;
    } else if (strcmp(argv[i], "--bench-folder") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "files: --bench-folder requires a folder path\n");
        fflush(stderr);
        return 2;
      }
      bench_folder = argv[++i];
    } else if (strcmp(argv[i], "--cpu") == 0) {
      cpu_only = true;
    }
#endif
    else if (strcmp(argv[i], "--system-title-bar") == 0) {
      system_title_bar = true;
    } else if (strcmp(argv[i], "--theme") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "files: --theme requires a value\n");
        fflush(stderr);
        return 2;
      }
      Str v = cstr(argv[++i]);
      theme_flag = theme_find(v);
      if (!theme_flag) {
        String err;
        flags::unknown_theme(v, err);
        fprintf(stderr, "files: %s\n", err.c_str());
        fflush(stderr);
        return 2;
      }
    } else if (strcmp(argv[i], "--mode") == 0) {
      if (i + 1 >= argc) {
        fprintf(stderr, "files: --mode requires a value\n");
        fflush(stderr);
        return 2;
      }
      Str v = cstr(argv[++i]);
      has_mode = theme_mode_parse(v, &mode_flag);
      if (!has_mode) {
        fprintf(stderr, "files: unknown mode \"%s\" (use --mode light, dark or system)\n", v.ptr);
        fflush(stderr);
        return 2;
      }
    } else if (strcmp(argv[i], "--") == 0) {
      if (i + 1 < argc) folder_arg = argv[++i];
      break;
    } else if (argv[i][0] == '-' && argv[i][1] != '\0') {
      fprintf(stderr, "files: unknown option: %s\n", argv[i]);
      print_usage(stderr);
      fflush(stderr);
      return 2;
    } else {
      folder_arg = argv[i];
    }
  }
#if IW_DEV
  // Set only by the executable capture tests: a capture that missed the dispatch above must not
  // start the window, read the settings or list a folder.
  if (getenv("IW_FILES_CAPTURE_ONLY_V1")) {
    fprintf(stderr, "files: capture-only mode refused interactive startup; use --screenshot ROUTE OUT.png\n");
    fflush(stderr);
    return 3;
  }
#endif

  if (!pf::init()) IW_PANIC("platform init failed");

  // The settings, and the folder to show: listed on a worker right away, while the window and the
  // GPU start.
  SavedState saved;
  String settings_file, tags_file;
  // The app's defaults (the settings file overrides them): the grid and the preview pane, by name.
#if IW_DEV
  // Benchmarks keep the model's (the list) so their numbers compare across builds.
  if (!bench) {
    saved.settings.view = ViewMode::Grid;
    saved.settings.preview = true;
  }
#else
  saved.settings.view = ViewMode::Grid;
  saved.settings.preview = true;
#endif
  {
    ArenaScope scope(scratch());
#if IW_DEV
    // Benchmarks (--bench, --fresh) neither read nor write them: every run starts the same.
    Str sp = bench || fresh ? Str() : settings_path(scratch());
#else
    Str sp = settings_path(scratch());
#endif
    settings_file.append(sp);
    if (sp.len()) {
      settings_load(sp, &saved);
      tags_file.append(fs::path_join(scratch(), fs::path_parent(sp), "tags.db"));
    }
  }
  Model* m = heap_new<Model>();
  model_init(m, platform_host(), saved.settings);
  m->folder_sorts = move(saved.folder_sorts);
  m->tags.file = move(tags_file);
  // tags.db is mapped on a worker: a share that stopped answering never holds the first frame.
  tags_open_start(m);
  String start;
  if (folder_arg) start.append(cstr(folder_arg));
  else if (saved.folder.len()) start.append(saved.folder.str());
  else {
    ArenaScope scope(scratch());
    start.append(pf::known_folder(scratch(), pf::Folder::Home));
  }
  tab_open(m, start.str());

  AppWindow* app = heap_new<AppWindow>();
  // The look before the window exists, so it clears to the theme's background until its first
  // frame (Graphite Lime: #191A1B, not a white flash).
  app->rt.set_system_theme(pf::system_theme());
  window_theme(app->rt.theme, theme_flag ? *theme_flag : *m->settings.theme);
  app->rt.theme.set_mode(has_mode ? mode_flag : m->settings.mode);
  gpu::SurfaceOptions so;
#if IW_DEV
  so.gpu = cpu_only ? gpu::SurfaceGpu::None : gpu::SurfaceGpu::Auto;
  so.auto_attach = !bench;
#else
  so.gpu = gpu::SurfaceGpu::Auto;
  so.auto_attach = true;
#endif
  // The window as it was: its frame and maximized state (Windows), its size elsewhere.
  pf::WindowDesc desc = {.title = "Files", .width = 1280, .height = 800, .min_width = 560, .min_height = 360,
                         .background = window_background(app->rt.theme),
                         .title_bar = system_title_bar ? pf::TitleBar::System : pf::TitleBar::Auto};
  if (saved.size[0] >= 200 && saved.size[1] >= 150) desc.width = saved.size[0], desc.height = saved.size[1];
  if (saved.window_valid) {
    desc.placement = {saved.window[0], saved.window[1], saved.window[0] + saved.window[2], saved.window[1] + saved.window[3]};
    desc.maximized = saved.maximized;
  }
  if (!app->open(desc, so)) IW_PANIC("cannot create the window");
  ListLink* link = heap_new<ListLink>();
  app->rt.mount(FilesApp, FilesAppProps{m, &app->rt, app->window, link});
  m->host.drag_files = platform_drag(app, m);
  // Window events the model hears: a resize shows more or fewer rows. Closing: where the window
  // was, for the next start (read while the window still exists). The session ending (log off,
  // restart for updates): the process ends soon after the handler returns, so the settings and the
  // tags are written in it.
  app->on_event_first = [m, app, link](const pf::Event& e) {
    if (e.kind == pf::EventKind::Resize || e.kind == pf::EventKind::Scale) notify(m, ChangedRows);
    // Back from another app: what was cut here may no longer be on the clipboard.
    if (e.kind == pf::EventKind::FocusIn) clipboard_check(m);
    if (e.kind == pf::EventKind::DragEnter || e.kind == pf::EventKind::DragOver || e.kind == pf::EventKind::DragLeave ||
        e.kind == pf::EventKind::Drop) {
      u8 effect = drop_event(m, &app->rt.doc, link, e);
      if (e.kind != pf::EventKind::DragLeave) pf::window_set_drop_effect(app->window, (pf::DropEffect)effect);
      return true;
    }
    if (e.kind == pf::EventKind::Close) capture_placement(app, m);
    if (e.kind == pf::EventKind::EndSession) {
      capture_placement(app, m);
      if (!persist_now(m)) log_info("Files: the settings or the tags could not be saved as the session ended");
    }
    return false;
  };

  // The first frame shows rows: wait for the listing a little (its first batch comes in a few
  // milliseconds; a slow volume does not hold the window back for long).
  {
    u64 until = time_ns() + 150 * 1000000ull;
    for (;;) {
      pf::pump();
      FolderView* v = active_view(m);
#if IW_DEV
      if (v && v->batches && !su.listed_first) su.listed_first = v->t_first;
#endif
      if (!v || v->phase != Phase::Listing || time_ns() > until) break;
      // The listing is still running after its first batch: show those rows after a short while.
      if (v->batches && time_ns() > v->t_first + 30 * 1000000ull) break;
      files_sleep_ms(0);
    }
  }
  load_sidebar(m);
#if IW_DEV
  pf::ShowTiming show;
  app->show(&show);
  if (!bench) pf::window_set_drop_target(app->window, true);
  su.shown = show.shown;
  su.mem_shown = pf::memory_usage();
  if (FolderView* v = active_view(m)) su.rows_at_show = v->count();
#else
  app->show();
  pf::window_set_drop_target(app->window, true);
#endif
  if (settings_file.len()) {
    settings_prepare();
    // From now on a change is saved about a second after the last one (the window's timers).
    m->host.post_after = [app](u64 delay_ns, Fn<void()> task) { app->rt.ui.set_timeout(task, (f64)delay_ns / 1e6); };
    persist_start(m, settings_file.str(), saved);
  }

  i32 code = 0;
#if IW_DEV
  if (bench) {
    if (app->surface->threaded) gpu::surface_join(app->surface);
    gpu::surface_attach(app->surface);
    app->rt.frame(app->surface->backend);
    if (app->surface) app->surface->backend->finish();  // (closed during the frame: no surface)
    code = run_bench(app, m, bench, bench_folder ? cstr(bench_folder) : Str(), su);
  } else {
    code = pf::run();
  }
#else
  code = pf::run();
#endif

  model_shutdown(m);
  // The listings and operations cancelled above still report (their on_done): let them. tags.db
  // still opening gets as long, so the tags those operations moved are saved.
  {
    u64 until = time_ns() + 2000 * 1000000ull;
    while ((!fs::idle() || m->tags.loading) && time_ns() < until) {
      pf::pump();
      files_sleep_ms(1);
    }
  }
  // What the next start restores (the folder last shown, the window), and the tags, which the
  // operations above can have moved.
  if (!persist_now(m)) log_info("Files: the settings or the tags could not be saved");
  heap_delete(app);
  heap_delete(link);
  heap_delete(m);
  return code;
}

// The app's implementation files; the library links in separately. model.cpp (the tag index's
// atomic replacement) and folder_path.cpp include windows.h on Windows: last, so it stays out of the
// code above.
#include "model.cpp"
#include "folder_path.cpp"
#if IW_OS_WINDOWS
void files::files_sleep_ms(u32 ms) { Sleep(ms); }
#if IW_DEV
iw::u64 files::Bench::cpu_tick_ns() {
  // Process times use 100 ns units, but accounting advances on system clock ticks.
  DWORD adjustment, increment;
  BOOL disabled;
  return GetSystemTimeAdjustment(&adjustment, &increment, &disabled) && increment
             ? (u64)increment * 100 : 0;
}
iw::u64 files::Bench::cpu_ns() {
  FILETIME created, exited, kernel, user;
  if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return UINT64_MAX;
  auto ticks = [](FILETIME t) { return ((u64)t.dwHighDateTime << 32) | t.dwLowDateTime; };
  return (ticks(kernel) + ticks(user)) * 100;
}
#endif
#else
#include <time.h>
void files::files_sleep_ms(u32 ms) {
  struct timespec ts = {0, (long)ms * 1000000};
  nanosleep(&ts, nullptr);
}
#if IW_DEV
iw::u64 files::Bench::cpu_tick_ns() {
  struct timespec ts;
  if (clock_getres(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return 0;
  return (u64)ts.tv_sec * 1000000000 + (u64)ts.tv_nsec;
}
iw::u64 files::Bench::cpu_ns() {
  struct timespec ts;
  if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) != 0) return UINT64_MAX;
  return (u64)ts.tv_sec * 1000000000 + (u64)ts.tv_nsec;
}
#endif
#endif
