// Included after the Files fixture and the image worker implementation.
namespace iw::test_files {

static void thumbnail_scale_upload(bool return_to_1x) {
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-scale");
  Str path = dir.at("art.png");
  REQUIRE(write_file(path, thumbnail_png(64, 0)));
  ui::testing::Screen s({.viewport = {80, 80}, .pixels = true});
  s.mount(+[](Ui& ui, const Str& path) {
    return img(ui, "block size-8", path)->data("src-version", "1");
  }, path);
  constexpr u64 card_bytes = 32 * 32 * 4, full_bytes = 64 * 64 * 4;
  auto warm = image_stats(&s.doc);
  REQUIRE(warm.bytes == card_bytes && warm.uploads == 1 && warm.resident == 1);
  REQUIRE(s.pixel(24, 8) == rgb(0xffdb85));
  s.hold_images = true;
  s.resize({80, 80}, 2);
  images_wait(&s.doc);  // the large decode is ready; no frame has uploaded it
  auto held = image_stats(&s.doc);
  REQUIRE(held.in_flight == 0 && held.entries == 2 && held.resident == 1 && held.uploads == warm.uploads);
  REQUIRE(held.bytes == card_bytes + full_bytes);
  if (return_to_1x) s.resize({80, 80}, 1);
  s.load_images();
  auto done = image_stats(&s.doc);
  EXPECT_EQ(done.uploads - warm.uploads, return_to_1x ? 0u : 1u);
  EXPECT_EQ(done.resident, return_to_1x ? 1u : 2u);
  EXPECT_EQ(done.bytes, return_to_1x ? card_bytes : card_bytes + full_bytes);
  EXPECT_EQ(done.decodes, held.decodes);
  EXPECT(s.pixel(16, 16) == rgb(0x54aeb9));
  EXPECT(s.pixel(return_to_1x ? 24 : 54, return_to_1x ? 8 : 16) == rgb(0xffdb85));
}

TEST(files_ui_thumbnail_scale_obsolete) { thumbnail_scale_upload(true); }
TEST(files_ui_thumbnail_scale_still_demanded) { thumbnail_scale_upload(false); }

enum class ThumbnailFitScene { PlainOnly, PlainOffscreen, PlainRemoved, PlainEmpty, SmallCard, FullCard };

struct ThumbnailFitProps {
  Str card, plain;
  StateHandle<ThumbnailFitScene>* scene;
  ThumbnailFitScene initial;
};

static Node* ThumbnailFitPair(Ui& ui, const ThumbnailFitProps& p) {
  using Scene = ThumbnailFitScene;
  auto scene = ui.use_state(p.initial);
  *p.scene = scene;
  Scene mode = scene.get();
  Str size = mode == Scene::SmallCard ? Str("absolute left-0 top-0 size-8") : Str("absolute left-0 top-0 size-16");
  Node* card = mode == Scene::PlainOnly ? nullptr : img(ui, size, p.card, "card")->key("card")->data("src-version", "1");
  Str classes = "absolute left-32 top-0 size-16 object-contain";
  if (mode == Scene::PlainOffscreen) classes = "absolute left-80 top-0 size-16 object-contain";
  if (mode == Scene::PlainEmpty) classes = "absolute left-32 top-0 size-16 p-8 object-contain";
  return ui.div("relative h-20", card, mode == Scene::PlainRemoved ? nullptr : img(ui, classes, p.plain, "plain")->key("plain"));
}

static void thumbnail_fit_delivery(ThumbnailFitScene last) {
  using Scene = ThumbnailFitScene;
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-fit");
  StateHandle<Scene> scene;
  ThumbnailFitProps p{dir.at("card.png"), dir.at("plain.png"), &scene, Scene::PlainOnly};
  REQUIRE(write_file(p.card, thumbnail_png(64, 0)) && write_file(p.plain, thumbnail_png(64, 1)));
  bool visited_empty = false;
  ui::testing::Screen s({.viewport = {256, 96}, .pixels = true});
  images_configure(&s.doc, {.budget = 16384, .manual = true});
  s.mount(ThumbnailFitPair, p);
  REQUIRE_EQ(image_bytes(&s.doc, p.plain), 16384u);
  REQUIRE(s.pixel(128 + 16, 16) == rgb(0xbf7697));
  s.hold_images = true;
  scene.set(Scene::PlainOffscreen);
  s.act();
  images_wait(&s.doc);  // card header
  s.act();
  images_wait(&s.doc);  // full card ready, plain evicted
  auto held = image_stats(&s.doc);
  REQUIRE(held.in_flight == 0 && held.resident == 0 && held.entries == 1 && held.bytes == 16384);
  REQUIRE_EQ(image_bytes(&s.doc, p.card), 16384u);
  s.rt.paint_ctx.draw_image = [&](const ContentPaint& cp) {
    if (cp.box.x0 == 128 && cp.box.w() == 64 && cp.box.h() == 64 && cp.content.w() == 0 && cp.content.h() == 0)
      visited_empty = true;
    images_draw(&s.doc, cp);
  };
  scene.set(last);
  s.load_images();
  EXPECT_EQ(visited_empty, last == Scene::PlainEmpty);
  auto done = image_stats(&s.doc);
  Color edge = s.pixel(54, 16);
  printf("  %s sibling: +%u decodes, +%u uploads, %llu B card / %llu B plain, edge #%02x%02x%02x\n",
         last == Scene::PlainRemoved ? "removed" : "empty-fit", done.decodes - held.decodes, done.uploads - held.uploads,
         (unsigned long long)image_bytes(&s.doc, p.card), (unsigned long long)image_bytes(&s.doc, p.plain), edge.r, edge.g, edge.b);
  EXPECT_EQ(done.decodes, held.decodes);
  EXPECT_EQ(done.uploads - held.uploads, 1u);
  EXPECT_EQ(done.resident, 1u);
  EXPECT_EQ(done.bytes, 16384u);
  EXPECT_EQ(image_bytes(&s.doc, p.card), 16384u);
  EXPECT_EQ(image_bytes(&s.doc, p.plain), 0u);
  EXPECT(edge == rgb(0xffdb85));
  s.rt.repaint();
  s.act();
  EXPECT(s.pixel(54, 16) == rgb(0xffdb85));
  if (last == Scene::PlainEmpty)
    if (const char* out = getenv("IW_FILES_THUMBNAIL_SHOTS"); out && *out)
      EXPECT(shot_save(s, cstr(out), "empty-fit.png"));
}

TEST(files_ui_thumbnail_fit_removed_sibling) { thumbnail_fit_delivery(ThumbnailFitScene::PlainRemoved); }
TEST(files_ui_thumbnail_fit_empty_sibling) { thumbnail_fit_delivery(ThumbnailFitScene::PlainEmpty); }

TEST(files_ui_thumbnail_fit_undamaged_sibling) {
  using Scene = ThumbnailFitScene;
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-fit-shared");
  StateHandle<Scene> scene;
  ThumbnailFitProps p{dir.at("card.png"), dir.at("plain.png"), &scene, Scene::SmallCard};
  REQUIRE(write_file(p.card, thumbnail_png(64, 0)) && write_file(p.plain, thumbnail_png(64, 1)));
  u32 plain_visits = 0;
  Element* plain = nullptr;
  ui::testing::Screen s({.viewport = {256, 96}, .pixels = true});
  images_configure(&s.doc, {.budget = 16384, .manual = true});
  s.mount(ThumbnailFitPair, p);
  REQUIRE_EQ(image_bytes(&s.doc, p.card), 1024u);
  REQUIRE_EQ(image_bytes(&s.doc, p.plain), 4096u);
  plain = s.get_by_role(ui::testing::Role::Img, "plain");
  REQUIRE(plain);
  s.hold_images = true;
  scene.set(Scene::FullCard);
  s.act();
  images_wait(&s.doc);
  auto held = image_stats(&s.doc);
  REQUIRE_EQ(held.in_flight, 0u);
  REQUIRE_EQ(held.entries, held.resident + 1);
  s.rt.paint_ctx.draw_image = [&](const ContentPaint& cp) {
    if (cp.el == plain) plain_visits++;
    images_draw(&s.doc, cp);
  };
  s.load_images();
  auto done = image_stats(&s.doc);
  EXPECT_EQ(plain_visits, 0u);
  EXPECT_EQ(done.decodes, held.decodes);
  EXPECT_EQ(done.uploads - held.uploads, 1u);
  EXPECT_EQ(image_bytes(&s.doc, p.plain), 4096u);
  EXPECT(s.pixel(54, 16) == rgb(0xbfcb99));
  EXPECT(s.pixel(128 + 16, 16) == rgb(0xbf7697));
}

TEST(files_ui_thumbnail_ready_shared_preview) {
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-ready-preview");
  Str path = dir.at("art.png");
  REQUIRE(write_file(path, thumbnail_png(64, 0)));
  struct Props { Str path; StateHandle<bool>* preview; };
  const u64 budgets[] = {20480, 16384};
  for (u64 budget : budgets) {
    ui::testing::Screen s({.viewport = {80, 80}, .pixels = true});
    StateHandle<bool> preview;
    s.mount(+[](Ui& ui, const Props& p) {
      auto open = ui.use_state(false);
      *p.preview = open;
      auto art = [&](Str classes) { return img(ui, classes, p.path)->data("src-version", "1"); };
      return ui.div("flex", art(open.get() ? Str("block size-4") : Str("block size-8")),
                    open.get() ? art("block size-8") : nullptr);
    }, Props{path, &preview});
    REQUIRE_EQ(image_stats(&s.doc).bytes, 4096u);
    s.hold_images = true;
    s.resize({80, 80}, 2);
    images_wait(&s.doc);
    REQUIRE_EQ(image_stats(&s.doc).bytes, 20480u);
    // At 2x the resized card now wants 32 px and the new preview wants the ready 64 px.
    // Under the smaller budget their assignments must be 16 and 32 px instead.
    preview.set(true);
    images_configure(&s.doc, {.budget = budget, .manual = true});
    s.act();
    bool full = budget == 20480;
    EXPECT_EQ(image_stats(&s.doc).uploads, full ? 2u : 1u);
    s.load_images();
    auto done = image_stats(&s.doc);
    EXPECT_EQ(done.uploads, 2u);
    EXPECT_EQ(done.decodes, full ? 2u : 3u);
    EXPECT_EQ(done.resident, 2u);
    EXPECT_EQ(done.bytes, full ? 20480u : 5120u);
    EXPECT(s.pixel(16, 16) == rgb(0x54aeb9));
    EXPECT(s.pixel(32 + 48, 16) == rgb(0xffdb85));
  }
}

TEST(files_ui_thumbnail_ready_mixed_with_ordinary_image) {
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-ready-mixed");
  struct Paths { Str thumb, plain; } paths{dir.at("thumb.png"), dir.at("plain.png")};
  REQUIRE(write_file(paths.thumb, thumbnail_png(64, 0)));
  REQUIRE(write_file(paths.plain, thumbnail_png(64, 1)));
  ui::testing::Screen s({.viewport = {80, 80}, .pixels = true});
  s.mount(+[](Ui& ui, const Paths& p) {
    return ui.div("flex", img(ui, "size-8", p.thumb)->data("src-version", "1"), img(ui, "size-8", p.plain));
  }, paths);
  s.hold_images = true;
  s.resize({80, 80}, 2);
  images_wait(&s.doc);
  auto held = image_stats(&s.doc);
  REQUIRE(held.entries == 4 && held.resident == 2 && held.uploads == 2);
  images_configure(&s.doc, {.budget = 40960, .manual = true});
  s.resize({80, 80}, 1);
  s.load_images();
  EXPECT_EQ(image_stats(&s.doc).uploads - held.uploads, 1u);
  EXPECT_EQ(image_bytes(&s.doc, paths.thumb), 4096u);
  EXPECT_EQ(image_bytes(&s.doc, paths.plain), 20480u);
  EXPECT(s.pixel(16, 16) == rgb(0x54aeb9));
  EXPECT(s.pixel(48, 16) == rgb(0xbf7697));
}

TEST(files_ui_thumbnail_deferred_admission) {
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-admission");
  Str path = dir.at("art.png");
  REQUIRE(write_file(path, thumbnail_png(64, 0)));
  ui::testing::Screen s({.viewport = {80, 80}, .scale = 2, .pixels = true});
  images_configure(&s.doc, {.budget = 64 * 64 * 4, .manual = true});
  s.hold_images = true;
  s.mount(+[](Ui& ui, const Str& path) {
    return img(ui, "block size-8", path)->data("src-version", "1");
  }, path);
  images_wait(&s.doc);
  {
    HoldThumbnailQueue hold;
    s.act();
    REQUIRE_EQ(image_stats(&s.doc).bytes, 64u * 64 * 4);
    s.resize({80, 80}, 1);
    auto st = image_stats(&s.doc);
    EXPECT_EQ(st.cancelled, 1u);
    EXPECT_EQ(st.bytes, 32u * 32 * 4);
  }
  s.load_images();  // no new input or forced repaint
  EXPECT_EQ(image_stats(&s.doc).uploads, 1u);
  EXPECT(s.pixel(16, 16) == rgb(0x54aeb9));
}

TEST(files_ui_thumbnail_replaced_preview_upload) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-selection");
  REQUIRE(write_file(dir.at("A.png"), thumbnail_png(256, 0)));
  REQUIRE(write_file(dir.at("B.png"), thumbnail_png(256, 1)));
  f.m.settings.view = files::ViewMode::Grid;
  files::tab_open(&f.m, dir.str());
  REQUIRE(f.wait_listed());
  ui::testing::Screen s({.viewport = {1100, 700}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  u32 uploads = image_stats(&s.doc).uploads;
  REQUIRE_EQ(uploads, 2u);
  s.hold_images = true;
  files::click_row(&f.m, f.row_of("A.png"), 0);
  files::set_preview(&f.m, true);
  s.act();
  files::click_row(&f.m, f.row_of("B.png"), 0);
  images_wait(&s.doc);  // completion applied against A's old tree, as at production frame start
  REQUIRE(image_bytes(&s.doc, dir.at("A.png")) > 4096);
  s.act();  // reconcile B, then upload
  EXPECT_EQ(image_stats(&s.doc).uploads, uploads);
  EXPECT_EQ(image_bytes(&s.doc, dir.at("A.png")), 4096u);
  s.load_images();
  EXPECT_EQ(image_stats(&s.doc).uploads - uploads, 1u);
  auto* hero = thumbnail_in(s.get_by_test_id("preview-pane"));
  REQUIRE(hero);
  Rect b = s.box(hero);
  EXPECT(s.pixel((i32)((b.x0 + b.x1) / 2), (i32)((b.y0 + b.y1) / 2)) == rgb(0xbf7697));
  s.ui.unmount();
}

struct ThumbnailPlannerProps {
  Str folder;
  u32 count;
  StateHandle<i32>* selected;
};

static Node* ThumbnailPlanner(Ui& ui, const ThumbnailPlannerProps& p) {
  auto selected = ui.use_state(-1);
  *p.selected = selected;
  auto art = [&](u32 i) {
    return img(ui, "block size-2", ui.fmt("%.*s%c%03u.png", (int)p.folder.len(), p.folder.ptr, fs::kSeparator, i))
        ->data("src-version", "1");
  };
  if (selected.get() >= 0) return ui.div("flex", art((u32)selected.get()));
  Node** kids = ui.alloc<Node*>(p.count);
  for (u32 i = 0; i < p.count; i++) kids[i] = art(i);
  return ui.div("flex flex-wrap content-start", Slice<Node*>(kids, p.count));
}

TEST(files_ui_thumbnail_planner_work) {
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-planner");
  Str png = thumbnail_png(8, 0);
  for (u32 i = 0; i < 512; i++) {
    char name[16];
    snprintf(name, sizeof name, "%03u.png", i);
    REQUIRE(write_file(dir.at(cstr(name)), png));
  }
  u64 visits[2] = {};
  for (u32 pass = 0; pass < 2; pass++) {
    ui::testing::Screen s({.viewport = {256, 160}});
    StateHandle<i32> selected;
    u32 count = pass ? 512 : 32;
    s.mount(ThumbnailPlanner, ThumbnailPlannerProps{dir.str(), count, &selected});
    REQUIRE_EQ(image_stats(&s.doc).resident, count);
    selected.set(0);
    s.act();
    auto warm = image_stats(&s.doc);
    auto before = iw_test_image_plan_visits;
    selected.set(1);
    s.act();
    visits[pass] = iw_test_image_plan_visits - before;
    auto after = image_stats(&s.doc);
    EXPECT(after.hits > warm.hits && after.decodes == warm.decodes && after.probes == warm.probes);
  }
  printf("  warm row replacement planner visits: 32 resident = %llu, 512 resident = %llu\n",
         (unsigned long long)visits[0], (unsigned long long)visits[1]);
  EXPECT(visits[1] <= visits[0] + 1);
}

#if IW_OS_WINDOWS
TEST(files_ui_thumbnail_long_path) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-long-path");
  Str path = dir.str();
  while (path.len() < 320) {
    path = fs::path_join(scratch(), path, "Long but ordinary folder");
    REQUIRE(make_dir(path));
  }
  Str file = fs::path_join(scratch(), path, "Landscape.png");
  REQUIRE(write_file(file, thumbnail_png(256, 0)));
  f.m.settings.view = files::ViewMode::Grid;
  f.m.settings.preview = true;
  files::tab_open(&f.m, dir.str());
  REQUIRE(f.wait_listed());
  files::navigate(&f.m, path);
  REQUIRE(f.wait_listed() && f.row_of("Landscape.png") != kNoRow);
  files::click_row(&f.m, f.row_of("Landscape.png"), 0);
  ui::testing::Screen s({.viewport = {1100, 700}, .pixels = true});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  auto st = image_stats(&s.doc);
  printf("  listed path: %zu characters, %u resident levels, %u errors\n", file.len(), st.resident, st.errors);
  EXPECT(st.resident == 2 && st.errors == 0);
  Element* placements[] = {s.get_by_role(ui::testing::Role::Option, "Landscape.png"), s.get_by_test_id("preview-pane")};
  for (Element* e : placements) {
    auto* a = thumbnail_in(e);
    REQUIRE(a);
    Rect b = s.box(a);
    EXPECT(s.pixel((i32)((b.x0 + b.x1) / 2), (i32)((b.y0 + b.y1) / 2)) == rgb(0x54aeb9));
  }
  s.ui.unmount();
}

TEST(files_ui_thumbnail_local_reparse_policy) {
  Fixture f;
  ArenaScope scope(scratch());
  TempDir dir("thumbnail-eligibility");
  REQUIRE(write_file(dir.at("Art.png"), thumbnail_png(64, 0)));
  f.m.settings.view = files::ViewMode::Grid;
  files::tab_open(&f.m, dir.str());
  REQUIRE(f.wait_listed());
  REQUIRE(f.row_of("Art.png") != kNoRow);
  fs::Change change{.kind = fs::ChangeKind::Modified, .entry = *f.view()->row(f.row_of("Art.png"))};
  auto set = [&](DWORD attrs, DWORD tag) {
    change.entry.flags = fs::win_flags(FILE_ATTRIBUTE_REPARSE_POINT | attrs, tag);
    files::on_change(f.view(), {&change, 1});
  };
  // Only metadata is simulated: the private source is an ordinary generated file throughout.
  set(FILE_ATTRIBUTE_OFFLINE, IO_REPARSE_TAG_DEDUP);
  ui::testing::Screen s({.viewport = {1100, 700}});
  s.mount(files::FilesApp, files::FilesAppProps{&f.m, &s.rt});
  const struct { DWORD attrs, tag; } excluded[] = {
      {FILE_ATTRIBUTE_RECALL_ON_OPEN, IO_REPARSE_TAG_DEDUP}, {FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS, IO_REPARSE_TAG_DEDUP},
      {0, IO_REPARSE_TAG_MOUNT_POINT}, {0, IO_REPARSE_TAG_SYMLINK}, {0, 0}, {FILE_ATTRIBUTE_DIRECTORY, IO_REPARSE_TAG_DEDUP}};
  EXPECT_EQ(image_stats(&s.doc).probes, 0u);
  for (auto x : excluded) {
    set(x.attrs, x.tag);
    s.act();
    EXPECT(!thumbnail_in(s.get_by_role(ui::testing::Role::Option, "Art.png")));
    EXPECT_EQ(image_stats(&s.doc).probes, 0u);
  }
  set(0, IO_REPARSE_TAG_DEDUP);
  s.act();
  EXPECT_EQ(image_stats(&s.doc).resident, 1u);
  s.ui.unmount();
}
#endif

}  // namespace iw::test_files
