// Headless check of the modeling pipeline: BlockSmith.exe --selftest <folder>
// Writes selftest.txt (results) plus test STL/OBJ/project files into <folder>.
#include <windows.h>

#include <cstdio>
#include <string>

#include "doc.h"
#include "library.h"

static FILE* gOut;
static int gFails = 0;
static void Check(bool ok, const char* what) {
  fprintf(gOut, "%s  %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) gFails++;
}

int RunSelfTest(const std::wstring& dir) {
  CreateDirectoryW(dir.c_str(), nullptr);
  gOut = _wfopen((dir + L"\\selftest.txt").c_str(), L"w");
  if (!gOut) return 2;

  // every primitive builds a closed solid
  for (int t = 0; t < (int)ShapeType::COUNT; t++) {
    if (t == (int)ShapeType::Group || t == (int)ShapeType::Imported) continue;
    Object o = MakeShape((ShapeType)t);
    auto g = GetGeom(o);
    char buf[128];
    snprintf(buf, sizeof buf, "shape %-11s solid, %zu tris, size %.1f x %.1f x %.1f", GetShapeInfo(o.type).id,
             g->tris.size() / 3, o.scale.x, o.scale.y, o.scale.z);
    Check(g->solidOk && !g->tris.empty(), buf);
  }

  // 30 mm cube with a 10 mm cylinder hole through it
  Object box = MakeShape(ShapeType::Box);
  box.scale = {30, 30, 30};
  Object hole = MakeShape(ShapeType::Cylinder);
  hole.hole = true;
  hole.scale = {10, 10, 40};
  hole.pos = {0, 0, -5};
  std::vector<Object> parts{box, hole};
  Object group;
  std::string err;
  Check(GroupObjects(parts, group, err), "group box + cylinder hole");
  auto gg = GetGeom(group);
  double vol = gg->man.Volume();
  double expect = 30.0 * 30 * 30 - 3.14159265 * 5 * 5 * 30;
  char buf[160];
  snprintf(buf, sizeof buf, "hole cut volume %.0f mm3 (expected ~%.0f)", vol, expect);
  Check(fabs(vol - expect) / expect < 0.01, buf);
  Check(gg->man.Genus() == 1, "result has one through-hole (genus 1)");

  // multicolor group: red box + blue cylinder keep their own colors
  {
    Object a = MakeShape(ShapeType::Box), b = MakeShape(ShapeType::Cylinder);
    a.scale = {20, 20, 10};
    b.scale = {10, 10, 10};
    b.pos = {15, 0, 0};
    a.color[0] = 1, a.color[1] = 0, a.color[2] = 0;
    b.color[0] = 0, b.color[1] = 0, b.color[2] = 1;
    std::vector<Object> mp{a, b};
    Object mg;
    Check(GroupObjects(mp, mg, err, true) && mg.multicolor, "multicolor group");
    auto mgg = GetGeom(mg);
    int red = 0, blue = 0;
    for (size_t i = 0; i + 2 < mgg->triColor.size(); i += 3) {
      if (mgg->triColor[i] > 0.9f && mgg->triColor[i + 2] < 0.1f) red++;
      if (mgg->triColor[i + 2] > 0.9f && mgg->triColor[i] < 0.1f) blue++;
    }
    snprintf(buf, sizeof buf, "multicolor triangles keep colors (red %d, blue %d)", red, blue);
    Check(red > 0 && blue > 0 && mgg->triColor.size() == mgg->tris.size(), buf);
    std::vector<Object> sc{mg};
    std::vector<Object> rb;
    Check(SceneFromString(SceneToString(sc, Json()), rb, nullptr) && rb[0].multicolor, "multicolor flag saved");
    Object hid = a;
    hid.hidden = true, hid.locked = true;
    std::vector<Object> sc2{hid};
    Check(SceneFromString(SceneToString(sc2, Json()), rb, nullptr) && rb[0].hidden && rb[0].locked,
          "hidden/locked flags saved");
  }

  // transformed + mirrored group still valid; ungroup round-trips
  group.rot = {0, 0, 30};
  group.scale = {-1, 1, 1};
  V3 mn, mx;
  WorldBounds(group, mn, mx);
  Check(fabs(mn.z) < 1e-3, "group sits on the workplane");
  auto kids = UngroupObject(group);
  Check(kids.size() == 2 && kids[1].hole, "ungroup returns solid + hole");

  // save / load round trip
  std::vector<Object> scene{group, MakeShape(ShapeType::Text)};
  std::string s = SceneToString(scene, Json());
  std::vector<Object> back;
  Check(SceneFromString(s, back, nullptr) && back.size() == 2 && back[0].children.size() == 2,
        "project save/load round trip");
  Check(WriteFileBytes(dir + L"\\test.bsm", s), "write project file");

  // STL + OBJ export, then re-import the STL
  std::vector<Object*> list{&scene[0]};
  std::string msg;
  bool ok;
  ok = ExportMesh(list, dir + L"\\cube_with_hole.stl", false, msg);
  Check(ok, ("export STL: " + msg).c_str());
  ok = ExportMesh(list, dir + L"\\cube_with_hole.obj", true, msg);
  Check(ok, ("export OBJ: " + msg).c_str());
  Object imp;
  ok = ImportMesh(dir + L"\\cube_with_hole.stl", imp, err);
  auto ig = ok ? GetGeom(imp) : nullptr;
  Check(ok && ig->solidOk, "re-import exported STL as closed solid");
  if (ig) {
    snprintf(buf, sizeof buf, "re-imported size %.2f x %.2f x %.2f mm", imp.scale.x, imp.scale.y, imp.scale.z);
    Check(fabs(imp.scale.z - 30) < 0.01, buf);
  }

  // text with holes in letters (A, B, O)
  Object txt = MakeShape(ShapeType::Text);
  txt.params.text = "ABO 123";
  InvalidateGeom(txt);
  auto tg = GetGeom(txt);
  size_t pieces = tg->man.Decompose().size();
  snprintf(buf, sizeof buf, "text 'ABO 123' solid, %zu separate letters (expected 6)", pieces);
  Check(tg->solidOk && pieces == 6, buf);

  // split into parts: separate pieces come apart; a fused table splits into its top and four legs
  {
    using manifold::Manifold;
    Manifold two = Manifold::Cube({10, 10, 10}) + Manifold::Cube({10, 10, 10}).Translate({20, 0, 0});
    int how = 0;
    auto p2 = BreakApart(two, how);
    Check(how == 1 && p2.size() == 2, "two separate cubes split into 2 parts");
    Manifold table = Manifold::Cube({100, 60, 4}).Translate({0, 0, 70});
    for (float x : {5.f, 89.f})
      for (float y : {5.f, 49.f}) table = table + Manifold::Cube({6, 6, 70}).Translate({x, y, 0});
    double v = table.Volume();
    auto parts = BreakApart(table, how);
    double sum = 0, biggest = parts.empty() ? 0 : parts[0].Volume();
    for (auto& q : parts) sum += q.Volume();
    snprintf(buf, sizeof buf, "fused table splits into %zu parts (want 5: top + 4 legs), volume kept %.1f / %.1f, top %.0f",
             parts.size(), sum, v, biggest);
    Check(how == 2 && parts.size() == 5 && fabs(sum - v) < v * 1e-3 && fabs(biggest - 100 * 60 * 4) < 50, buf);
    Manifold box = Manifold::Cube({20, 20, 20});
    BreakApart(box, how);
    Check(how == 0, "a plain box is left as one piece");
    Object like = MakeShape(ShapeType::Box);
    Object leg = ObjectFromSolid(parts.back(), like, "leg");
    manifold::Box lb = WorldSolid(leg).BoundingBox(), pb = parts.back().BoundingBox();
    bool placed = GetGeom(leg)->solidOk && manifold::la::length(lb.min - pb.min) < 0.01 && manifold::la::length(lb.max - pb.max) < 0.01;
    Check(placed, "a split part becomes a shape in the right place");
  }

  // basic shape fitting: split parts come back as editable boxes, wedges, cylinders...
  {
    using manifold::Manifold;
    Manifold table = Manifold::Cube({100, 60, 4}).Translate({0, 0, 70});
    for (float x : {5.f, 89.f})
      for (float y : {5.f, 49.f}) table = table + Manifold::Cube({6, 6, 70}).Translate({x, y, 0});
    int how = 0, boxes = 0;
    Object like = MakeShape(ShapeType::Box);
    for (auto& part : BreakApart(table, how)) {
      Object f;
      if (FitBasicShape(part, like, f) && f.type == ShapeType::Box) boxes++;
    }
    snprintf(buf, sizeof buf, "table parts fit as basic shapes: %d of 5 are boxes", boxes);
    Check(boxes == 5, buf);
    struct T { ShapeType t; V3 rot; const char* n; } tests[] = {
        {ShapeType::Wedge, {0, 0, 90}, "turned wedge (triangle)"},
        {ShapeType::Cylinder, {90, 0, 0}, "cylinder lying on its side"},
        {ShapeType::Cone, {180, 0, 0}, "upside-down cone"},
        {ShapeType::Roof, {0, 0, 0}, "roof"},
        {ShapeType::Pyramid, {0, 0, 0}, "pyramid"},
        {ShapeType::Box, {0, 0, 30}, "box turned 30 degrees"},
    };
    for (auto& tc : tests) {
      Object src = MakeShape(tc.t);
      if (tc.t == ShapeType::Cylinder || tc.t == ShapeType::Cone) src.params.sides = 64, InvalidateGeom(src);
      src.scale = {30, 18, 12};
      src.rot = tc.rot;
      src.pos = {10, -5, 20};
      Object f;
      double err = 1;
      bool ok = FitBasicShape(WorldSolid(src), src, f, &err) && f.type == tc.t;
      snprintf(buf, sizeof buf, "%s is recognized (%s, %.2f%% off)", tc.n, ok ? GetShapeInfo(f.type).label : "no match",
               err * 100);
      Check(ok, buf);
    }
    Object torus = MakeShape(ShapeType::Torus);
    Object f;
    Check(!FitBasicShape(WorldSolid(torus), torus, f), "a torus is not mistaken for a basic shape");
  }

  // a flat T plate with two screw holes: 2 boxes, the bar a box with 2 cylinder holes
  {
    using manifold::Manifold;
    Manifold bar = Manifold::Cube({120, 25, 5}), stem = Manifold::Cube({30, 120, 5}).Translate({45, 25, 0});
    Manifold hole = Manifold::Cylinder(7, 2.5, 2.5, 64).Translate({0, 0, -1});
    Manifold plate = (bar + stem) - hole.Translate({12, 12.5, 0}) - hole.Translate({108, 12.5, 0});
    int how = 0;
    auto parts = BreakApart(plate, how);
    Object like = MakeShape(ShapeType::Box);
    int boxes = 0, withHoles = 0;
    double sum = 0;
    for (auto& part : parts) {
      sum += part.Volume();
      Object f;
      if (!FitPart(part, like, f)) continue;
      if (f.type == ShapeType::Box) boxes++;
      if (f.type == ShapeType::Group && f.children.size() == 3 && f.children[0].type == ShapeType::Box &&
          f.children[1].hole && f.children[1].type == ShapeType::Cylinder)
        withHoles++;
    }
    snprintf(buf, sizeof buf, "T plate splits into %zu parts: %d box, %d box with 2 cylinder holes (volume %.1f / %.1f)",
             parts.size(), boxes, withHoles, sum, plate.Volume());
    Check(how == 2 && parts.size() == 2 && boxes == 1 && withHoles == 1 && fabs(sum - plate.Volume()) < 1, buf);
    // the scenes before and after a split must save and load (that is what undo uses)
    {
      Object T = ObjectFromSolid(plate, like, "T plate");
      std::vector<Object> before{T}, after;
      for (size_t i = 0; i < parts.size(); i++) {
        Object f;
        if (FitPart(parts[i], like, f)) after.push_back(f);
        else after.push_back(ObjectFromSolid(parts[i], like, "part"));
      }
      std::string s0 = SceneToString(before, Json()), s1 = SceneToString(after, Json());
      std::vector<Object> r0, r1;
      bool ok0 = SceneFromString(s0, r0, nullptr) && r0.size() == 1 && GetGeom(r0[0])->solidOk;
      bool ok1 = SceneFromString(s1, r1, nullptr) && r1.size() == after.size();
      bool same1 = ok1 && SceneToString(r1, Json()) == s1;
      size_t bad = s1.find("nan"), bad2 = s1.find("inf");
      snprintf(buf, sizeof buf, "split scenes reload for undo: before %s, after %s, after stable %s, nan/inf %s",
               ok0 ? "ok" : "FAILS", ok1 ? "ok" : "FAILS", same1 ? "yes" : "no",
               bad == std::string::npos && bad2 == std::string::npos ? "none" : "FOUND");
      Check(ok0 && ok1 && same1 && bad == std::string::npos && bad2 == std::string::npos, buf);
    }
    {
      std::vector<size_t> DebugSplitUndo(std::vector<Object> scene);
      Object T = ObjectFromSolid(plate, like, "T plate");
      Object D = MakeShape(ShapeType::Sketch);  // a drawn shape that splits too
      auto c = DebugSplitUndo({T});
      snprintf(buf, sizeof buf, "Split then Undo / Redo / Undo: shape counts %zu -> %zu -> %zu -> %zu -> %zu (want 1 2 1 2 1)",
               c[0], c[1], c[2], c[3], c[4]);
      Check(c == std::vector<size_t>({1, 2, 1, 2, 1}), buf);
      (void)D;
      int how2 = 0;
      std::string vols;
      for (auto& q : BreakApart(WorldSolid(T), how2)) {
        char vb[48];
        manifold::Box qb = q.BoundingBox();
        snprintf(vb, sizeof vb, " %.1f (%.2fx%.2fx%.2f)", q.Volume(), qb.Size().x, qb.Size().y, qb.Size().z);
        vols += vb;
      }
      Check(true, ("info: T rebuilt from mesh splits into:" + vols).c_str());
      // a T built as a group of two boxes and two hole cylinders
      Object b1 = MakeShape(ShapeType::Box), b2 = MakeShape(ShapeType::Box), h1 = MakeShape(ShapeType::Cylinder), h2 = h1;
      b1.scale = {120, 25, 5}, b1.pos = {60, 12.5f, 0};
      b2.scale = {30, 120, 5}, b2.pos = {60, 85, 0};
      h1.scale = {5, 5, 7}, h1.pos = {12, 12.5f, -1}, h1.hole = true;
      h2.id = NewId(), h2.scale = {5, 5, 7}, h2.pos = {108, 12.5f, -1}, h2.hole = true;
      std::vector<Object> kids{b1, b2, h1, h2};
      Object G;
      std::string ge;
      GroupObjects(kids, G, ge);
      auto c2 = DebugSplitUndo({G});
      snprintf(buf, sizeof buf, "grouped T: Split then Undo / Redo / Undo: %zu -> %zu -> %zu -> %zu -> %zu", c2[0], c2[1], c2[2],
               c2[3], c2[4]);
      Check(c2[1] == 2 && c2[2] == 1 && c2[3] == 2 && c2[4] == 1, buf);
    }
    Manifold L = Manifold::Cube({60, 10, 40}) + Manifold::Cube({10, 50, 40});
    parts = BreakApart(L, how);
    snprintf(buf, sizeof buf, "L-shaped block splits into %zu parts (want 2)", parts.size());
    Check(parts.size() == 2, buf);
  }

  // drawn shapes: a closed outline fills, an open line becomes a wall, and both survive save / load
  {
    std::vector<std::vector<float>> polys;
    std::vector<std::pair<float, float>> sq = {{0, 0}, {30, 0}, {30, 20}, {0, 20}};
    bool okC = SketchOutline(sq, true, 2, polys);
    Object c = MakeShape(ShapeType::Sketch);
    c.params.outline = polys;
    c.scale = {30, 20, 10};
    InvalidateGeom(c);
    double vc = GetGeom(c)->man.Volume() * 30 * 20 * 10;
    snprintf(buf, sizeof buf, "drawn closed 30x20 outline, 10 high: %.0f mm3 (want 6000)", vc);
    Check(okC && GetGeom(c)->solidOk && fabs(vc - 6000) < 30, buf);

    std::vector<std::pair<float, float>> line = {{0, 0}, {40, 0}, {40, 30}};
    bool okL = SketchOutline(line, false, 2, polys);
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    for (auto& pl : polys)
      for (size_t i = 0; i + 1 < pl.size(); i += 2)
        x0 = std::min(x0, pl[i]), x1 = std::max(x1, pl[i]), y0 = std::min(y0, pl[i + 1]), y1 = std::max(y1, pl[i + 1]);
    Object w = MakeShape(ShapeType::Sketch);
    w.params.outline = polys;
    w.scale = {x1 - x0, y1 - y0, 10};
    InvalidateGeom(w);
    double vw = GetGeom(w)->man.Volume() * (x1 - x0) * (y1 - y0) * 10;
    snprintf(buf, sizeof buf, "drawn open line 70 mm long, 2 mm thick, 10 high: %.0f mm3 (about 1400)", vw);
    Check(okL && GetGeom(w)->solidOk && vw > 1300 && vw < 1500, buf);

    std::vector<Object> one{w};
    std::string json = SceneToString(one, Json());
    std::vector<Object> back;
    bool okS = SceneFromString(json, back, nullptr) && back.size() == 1 && back[0].params.outline == w.params.outline &&
               GetGeom(back[0])->solidOk;
    Check(okS, "drawn shape saves and loads with its outline");
  }

  // threads: an M6 bolt thread screwed into an M6 nut doesn't collide, but the threads interlock
  {
    auto world = [](Object& o) {
      manifold::mat3x4 t;
      M4 m = o.Matrix();
      for (int c = 0; c < 4; c++)
        for (int r = 0; r < 3; r++) t[c][r] = m.at(r, c);
      return GetGeom(o)->man.Transform(t);
    };
    Object bolt = MakeShape(ShapeType::Thread);
    bolt.params.pitch = 1.0f;
    bolt.params.ratio = 0.55f / 6;
    bolt.scale = {6, 6, 25};
    InvalidateGeom(bolt);
    Object hole = MakeShape(ShapeType::Thread);  // the nut's internal thread, 0.4 mm oversize
    hole.params.pitch = 1.0f;
    hole.params.ratio = 0.55f / 6.4f;
    hole.scale = {6.4f, 6.4f, 7};
    hole.pos = {0, 0, 9};  // whole number of pitches above the bolt's start: threads in phase
    InvalidateGeom(hole);
    Object nutBody = MakeShape(ShapeType::Prism);
    nutBody.params.sides = 6;
    nutBody.scale = {10, 11.55f, 5};
    nutBody.pos = {0, 0, 10};
    InvalidateGeom(nutBody);
    manifold::Manifold nut = world(nutBody) - world(hole);
    double clash = (world(bolt) ^ nut).Volume();
    snprintf(buf, sizeof buf, "M6 bolt in M6 nut: %.3f mm3 overlap (should be ~0), %zu bolt triangles", clash,
             GetGeom(bolt)->tris.size() / 3);
    Check(GetGeom(bolt)->solidOk && nut.Status() == manifold::Manifold::Error::NoError && clash < 0.05, buf);
    // threads interlock: a plain 6 mm rod would hit the nut's thread crests
    Object rod = MakeShape(ShapeType::Cylinder);
    rod.scale = {6, 6, 25};
    double rodClash = (world(rod) ^ nut).Volume();
    snprintf(buf, sizeof buf, "nut thread grips: a plain 6 mm rod would overlap %.1f mm3", rodClash);
    Check(rodClash > 5, buf);
    // stretching the rod keeps the pitch
    bolt.scale.z = 50;
    snprintf(buf, sizeof buf, "longer rod keeps 1 mm pitch (%.1f turns over 50 mm)", ThreadTurns(bolt));
    Check(fabs(ThreadTurns(bolt) - 50) < 0.01f && GetGeom(bolt)->turns == 50, buf);
  }

  // every built-in library part builds a closed solid (or hole) that sits on the workplane
  {
    int total = 0, bad = 0;
    for (auto& cat : BuiltinLibrary()) {
      for (auto& it : cat.items) {
        total++;
        Object o;
        std::string e;
        V3 a, b;
        bool ok = MakeLibraryObject(it, o, e) && GetGeom(o)->solidOk && WorldBounds(o, a, b) && fabs(a.z) < 0.05;
        if (!ok) {
          bad++;
          snprintf(buf, sizeof buf, "library part '%s / %s' (min z %.2f)", cat.name.c_str(), it.name.c_str(), a.z);
          Check(false, buf);
        }
      }
    }
    snprintf(buf, sizeof buf, "%d built-in library parts in %zu categories build solids (%d bad)", total,
             BuiltinLibrary().size(), bad);
    Check(bad == 0 && total > 100, buf);

    // user library: folder, save selection, import a mesh, read both back
    _wputenv_s(L"BLOCKSMITH_DATA", (dir + L"\\libtest").c_str());
    CreateDirectoryW((dir + L"\\libtest").c_str(), nullptr);
    std::string e;
    CreateLibraryFolder("Test Parts", e);
    std::wstring fdir = LibraryRoot() + L"\\Test Parts";
    {  // start from an empty folder
      WIN32_FIND_DATAW fd;
      HANDLE fh = FindFirstFileW((fdir + L"\\*").c_str(), &fd);
      if (fh != INVALID_HANDLE_VALUE) {
        do {
          if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) DeleteFileW((fdir + L"\\" + fd.cFileName).c_str());
        } while (FindNextFileW(fh, &fd));
        FindClose(fh);
      }
    }
    std::vector<Object> two{MakeShape(ShapeType::Box), MakeShape(ShapeType::Sphere)};
    two[1].pos = {30, 0, 0};
    Check(SaveToLibrary(two, fdir, "two shapes", e), "save selection to a library folder");
    Check(ImportIntoLibrary({dir + L"\\cube_with_hole.stl"}, fdir, e) == 1, "import an STL into a library folder");
    LibCategory* tc = nullptr;
    auto cats = ScanUserFolders();
    for (auto& c : cats)
      if (c.name == "Test Parts") tc = &c;
    Check(tc && tc->items.size() == 2, "library folder lists both shapes");
    int good = 0;
    if (tc)
      for (auto& it : tc->items) {
        Object o;
        V3 a, b;
        if (MakeLibraryObject(it, o, e) && GetGeom(o)->solidOk && WorldBounds(o, a, b)) good++;
      }
    Check(good == 2, "library shapes load back as solids");
    ToggleFavorite("b:Hardware/Hex nut M3");
    Check(IsFavorite("b:Hardware/Hex nut M3"), "favorite saved");
    ToggleFavorite("b:Hardware/Hex nut M3");
  }

  fprintf(gOut, "\n%s (%d failed)\n", gFails ? "SOME TESTS FAILED" : "ALL TESTS PASSED", gFails);
  fclose(gOut);
  return gFails ? 1 : 0;
}
