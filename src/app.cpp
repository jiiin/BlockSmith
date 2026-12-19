// BlockSmith - editor UI and interaction.
#include "app.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <map>
#include <unordered_map>
#include <cmath>
#include <cstring>

#include "imgui.h"
#include "ImGuizmo.h"
#include "doc.h"
#include "library.h"
#include "gl.h"
#include "imgui_impl_opengl3.h"
#include "imgui_impl_win32.h"
#include "imgui_internal.h"
#include "render.h"
#include "update.h"
#include "version.h"

static const float kPI = 3.14159265f;

// ------------------------------------------------------------------ state
static HWND gHwnd;
static float gS = 1;  // DPI scale
static Renderer R;
static Camera cam;
static std::vector<Object> objs;
static std::vector<uint64_t> sel;
static std::vector<std::string> undoStack;
static int undoPos = -1;
static std::wstring filePath;
static bool dirty = false;
static float snapStep = 1.0f;
static bool snapOn = true;
static float planeW = 200, planeD = 200;
static std::string clipboard;
static std::string toastText;
static double toastUntil = 0;
static bool lockRatio = false;
static double autosaveAt = 0;
static ImFont* fontBold = nullptr;
static ImFont* fontSmall = nullptr;

enum class EditMode { Handles, Move, Rotate, Scale };
static EditMode editMode = EditMode::Handles;
enum class Tool { Select, Workplane, Ruler, Note, Measure, Sketch };
static Tool tool = Tool::Select;
static bool cruiseOn = true;
static bool alignMode = false;
static uint64_t alignAnchor = 0;

// workplane (rigid frame); identity = the main grid
static M4 wp, wpInv;
static bool wpCustom = false;

// ruler
static bool rulerOn = false;
static M4 rulerF, rulerInv;

// notes
struct Note {
  V3 pos;
  std::string text;
};
static std::vector<Note> notes;
static bool showNotes = true;
// draw-your-own-shape tool
enum class SketchMode { Freehand, Points, Curve };
static SketchMode sketchMode = SketchMode::Freehand;
static std::vector<std::pair<float, float>> sketchPts;  // workplane coordinates, mm
static bool sketchHoverOk = false;
static std::pair<float, float> sketchHover;
static float sketchHeight = 10, sketchThick = 2;
static bool sketchSmooth = true;
static void StartSketch(SketchMode m);
static void SketchPanel();
// screen rectangles of UI pieces the tutorial points at
static std::map<std::string, std::pair<ImVec2, ImVec2>> uiMarks;
static void MarkItem(const char* key, bool extend = false) {
  ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
  auto it = uiMarks.find(key);
  if (extend && it != uiMarks.end()) {
    a = {std::min(a.x, it->second.first.x), std::min(a.y, it->second.first.y)};
    b = {std::max(b.x, it->second.second.x), std::max(b.y, it->second.second.y)};
  }
  uiMarks[key] = {a, b};
}
static void StartTutorial();
static bool openAbout = false, updManual = false, updDialog = false;
static void OpenUrl(const char* url) { ShellExecuteA(nullptr, "open", url, nullptr, nullptr, SW_SHOWNORMAL); }
static void CheckForUpdatesNow() {
  updManual = true;
  UpdateCheck();
}
static int measureStage = 0;  // measure tool: 0 pick first point, 1 pick second, 2 showing result
static bool showPlateMarks = true;  // mm numbers along the workplane edges
static int editNote = -1;

// viewport (pixels, top-left origin)
static float vpX, vpY, vpW, vpH;
static M4 gView, gProj, gVP;

// interaction
enum class Drag { None, Orbit, Pan, Move, Marquee, Handle, Ruler, Sketch };
static Drag drag = Drag::None;
static ImVec2 dragStartMouse;
static bool dragMoved = false;
static V3 dragStartPt;
static float dragZ0 = 0;
static V3 dragMn0, dragMx0;  // selection bounds when a move drag starts
static int cruiseFace = -1;  // -1 none, 0..2 axis of the face being snapped to
static std::vector<std::pair<uint64_t, M4>> dragOrig;
static bool placing = false;
static Object placingBase, placingObj;
static bool gizmoWasUsing = false;
static M4 pivot, pivotStart;
static std::vector<std::pair<uint64_t, M4>> pivotOrig;

// on-shape handles
enum HandleId { H_C0, H_C1, H_C2, H_C3, H_E0, H_E1, H_E2, H_E3, H_TOP, H_LIFT, H_RZ, H_RX, H_RY, H_COUNT };
struct HFrame {
  M4 F, Finv;  // rigid frame
  V3 lo, hi;   // box in frame coordinates (mm)
  bool valid = false;
};
static HFrame hf;            // current selection frame
static HFrame hfStart;       // at drag start
static int hotHandle = -1;   // hovered
static int dragHandle = -1;  // being dragged
static V3 grabOffset;
static V3 dragHit0;
static float liveAngle = 0;
static bool fineRing = false;  // rotating on the inner (1 degree) ring
static ImVec2 handleScreen[H_COUNT];
static bool handleVisible[H_COUNT];
static std::vector<ImVec2> rotArc[3];

// on-shape number editing
static int editDim = -1;  // 0..2 size, 3 elevation, 4..5 ruler X/Y, 6..7 ruler Z bottom/top, 8 ruler height
static bool editFocus = false;
static char editBuf[32];

// align dots
static int alignHot = -1;  // axis*3 + mode

// duplicate-and-repeat
static std::vector<uint64_t> dupIds;
static M4 dupSrc;
static bool dupActive = false;

static const float kPalette[][3] = {
    {0.90f, 0.30f, 0.24f}, {0.96f, 0.62f, 0.15f}, {0.98f, 0.82f, 0.18f}, {0.16f, 0.68f, 0.38f},
    {0.10f, 0.74f, 0.61f}, {0.20f, 0.60f, 0.86f}, {0.25f, 0.35f, 0.80f}, {0.55f, 0.35f, 0.80f},
    {0.91f, 0.36f, 0.62f}, {0.55f, 0.36f, 0.25f}, {0.20f, 0.22f, 0.25f}, {0.95f, 0.95f, 0.95f},
};

// ------------------------------------------------------------------ helpers
static void Toast(const std::string& s, double secs = 3.5) {
  toastText = s;
  toastUntil = ImGui::GetTime() + secs;
}

static std::string Utf8(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}

static bool IsSel(uint64_t id) { return std::find(sel.begin(), sel.end(), id) != sel.end(); }

static Object* Find(uint64_t id) {
  for (auto& o : objs)
    if (o.id == id) return &o;
  return nullptr;
}

static std::vector<Object*> Selected() {
  std::vector<Object*> r;
  for (auto& o : objs)
    if (IsSel(o.id)) r.push_back(&o);
  return r;
}

static bool AnyLocked() {
  for (auto* o : Selected())
    if (o->locked) return true;
  return false;
}

static bool CheckUnlocked() {
  if (!AnyLocked()) return true;
  Toast("Locked shapes can't be changed. Unlock them first (Ctrl+L).");
  return false;
}

static float Snap(float v) {
  if (!snapOn || snapStep <= 0) return v;
  return std::round(v / snapStep) * snapStep;
}

static void ReassignIds(Object& o) {
  o.id = NewId();
  for (auto& c : o.children) ReassignIds(c);
}

static void UpdateTitle() {
  std::wstring name = filePath.empty() ? L"Untitled" : filePath.substr(filePath.find_last_of(L"\\/") + 1);
  std::wstring t = name + (dirty ? L" *" : L"") + L" - BlockSmith 3D";
  SetWindowTextW(gHwnd, t.c_str());
}

static Json Settings() {
  Json s = Json::object();
  s["snap"] = (double)snapStep;
  s["snapOn"] = snapOn;
  s["planeW"] = (double)planeW;
  s["planeD"] = (double)planeD;
  s["plateMarks"] = showPlateMarks;
  Json arr = Json::array();
  for (auto& n : notes) {
    Json j = Json::object();
    Json p = Json::array();
    p.a = {Json(n.pos.x), Json(n.pos.y), Json(n.pos.z)};
    j["pos"] = p;
    j["text"] = n.text;
    arr.a.push_back(j);
  }
  s["notes"] = arr;
  return s;
}
static void ApplySettings(const Json& s) {
  notes.clear();
  if (s.type != Json::Obj) return;
  snapStep = (float)s.num("snap", snapStep);
  snapOn = s.boolean("snapOn", snapOn);
  planeW = (float)s.num("planeW", planeW);
  planeD = (float)s.num("planeD", planeD);
  showPlateMarks = s.boolean("plateMarks", showPlateMarks);
  for (auto& j : s["notes"].a) {
    Note n;
    const Json& p = j["pos"];
    if (p.type == Json::Arr && p.a.size() == 3) n.pos = {(float)p.a[0].n, (float)p.a[1].n, (float)p.a[2].n};
    n.text = j.str("text", "");
    notes.push_back(n);
  }
}

static std::wstring AutosavePath() {
  PWSTR base = nullptr;
  std::wstring p;
  if (const wchar_t* dev = _wgetenv(L"BLOCKSMITH_DATA")) return std::wstring(dev) + L"\\autosave.bsm";
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) {
    p = std::wstring(base) + L"\\BlockSmith";
    CoTaskMemFree(base);
    CreateDirectoryW(p.c_str(), nullptr);
    p += L"\\autosave.bsm";
  }
  return p;
}

// App-wide preferences (not stored in design files): %LOCALAPPDATA%\BlockSmith\prefs.json
static bool prefCheckUpdates = false;  // off until the user agrees (installer or first start)
static bool prefUpdatesAsked = false;   // has the user been asked?
static bool askUpdates = false;         // show the question this run
static std::string prefSkipVersion;
static std::wstring PrefsPath() {
  std::wstring ap = AutosavePath();
  size_t s = ap.find_last_of(L"\\/");
  return s == std::wstring::npos ? L"" : ap.substr(0, s) + L"\\prefs.json";
}
static void LoadPrefs() {
  std::string data;
  Json j;
  if (!ReadFileBytes(PrefsPath(), data) || !Json::parse(data, j)) return;
  prefUpdatesAsked = j.has("checkUpdates");
  prefCheckUpdates = j.boolean("checkUpdates", false);
  prefSkipVersion = j.str("skipVersion", "");
}
static void SavePrefs() {
  Json j = Json::object();
  j["checkUpdates"] = prefCheckUpdates;
  j["skipVersion"] = prefSkipVersion;
  std::wstring p = PrefsPath();
  if (!p.empty()) WriteFileBytes(p, j.dump());
}

static void MarkDirty() {
  dirty = true;
  autosaveAt = ImGui::GetTime() + 1.5;
  UpdateTitle();
}

static void Commit() {
  std::string s = SceneToString(objs, Json());
  if (undoPos >= 0 && undoStack[undoPos] == s) return;
  undoStack.resize(undoPos + 1);
  undoStack.push_back(s);
  if (undoStack.size() > 200) undoStack.erase(undoStack.begin());
  undoPos = (int)undoStack.size() - 1;
  if (undoStack.size() > 1) dirty = true;
  autosaveAt = ImGui::GetTime() + 1.5;
  TrimGeomCache();
  UpdateTitle();
}

static void ResetHistory() {
  undoStack.clear();
  undoPos = -1;
  Commit();
  dirty = false;
  UpdateTitle();
}

static void RestoreSnapshot(const std::string& s) {
  std::vector<uint64_t> keep = sel;
  std::vector<Object> loaded;
  if (!SceneFromString(s, loaded, nullptr)) return;
  objs = std::move(loaded);
  sel.clear();
  for (auto id : keep)
    if (Find(id)) sel.push_back(id);
  dirty = true;
  dupActive = false;
  editDim = -1;
  UpdateTitle();
}

static void Undo() {
  if (undoPos > 0) RestoreSnapshot(undoStack[--undoPos]);
}
static void Redo() {
  if (undoPos + 1 < (int)undoStack.size()) RestoreSnapshot(undoStack[++undoPos]);
}

// ------------------------------------------------------------------ geometry queries
// Bounds of the given objects' vertices in frame F (F maps frame -> world).
static bool BoundsIn(const std::vector<Object*>& list, const M4& Finv, V3& mn, V3& mx) {
  bool first = true;
  for (Object* o : list) {
    auto g = GetGeom(*o);
    M4 m = Finv * o->Matrix();
    for (size_t i = 0; i < g->verts.size(); i += 3) {
      V3 p = m.Point({g->verts[i], g->verts[i + 1], g->verts[i + 2]});
      if (first) mn = mx = p, first = false;
      mn = Min3(mn, p);
      mx = Max3(mx, p);
    }
  }
  return !first;
}

static bool SelectionBounds(V3& mn, V3& mx, bool all = false) {
  std::vector<Object*> list;
  for (auto& o : objs)
    if ((all || IsSel(o.id)) && !o.hidden) list.push_back(&o);
  return BoundsIn(list, M4(), mn, mx);
}

static bool ToScreen(const V3& p, ImVec2& out) {
  const M4& m = gVP;
  float x = m.at(0, 0) * p.x + m.at(0, 1) * p.y + m.at(0, 2) * p.z + m.at(0, 3);
  float y = m.at(1, 0) * p.x + m.at(1, 1) * p.y + m.at(1, 2) * p.z + m.at(1, 3);
  float w = m.at(3, 0) * p.x + m.at(3, 1) * p.y + m.at(3, 2) * p.z + m.at(3, 3);
  if (w <= 1e-4f) return false;
  out = {vpX + (x / w * 0.5f + 0.5f) * vpW, vpY + (0.5f - y / w * 0.5f) * vpH};
  return true;
}

static void MouseRay(ImVec2 m, V3& o, V3& d) {
  float x = (m.x - vpX) / vpW * 2 - 1, y = 1 - (m.y - vpY) / vpH * 2;
  M4 inv = gVP.Inverse();
  V3 a = inv.Point({x, y, -1}), b = inv.Point({x, y, 1});
  o = a;
  d = b - a;
}

static bool RayPlane(const V3& o, const V3& d, const V3& n, const V3& p0, V3& hit) {
  float den = Dot(n, d);
  if (fabsf(den) < 1e-9f) return false;
  float t = Dot(n, p0 - o) / den;
  if (t < 0) return false;
  hit = o + d * t;
  return true;
}

static V3 WpNormal() { return Norm(wp.Col(2)); }
static V3 WpOrigin() { return wp.Col(3); }

// Ray-cast against visible shapes. Returns index into objs or -1.
static int Pick(ImVec2 m, V3* hitPt = nullptr, V3* hitN = nullptr, bool skipSelected = false) {
  V3 ro, rd;
  MouseRay(m, ro, rd);
  int best = -1;
  float bestT = 1e30f;
  V3 bestN;
  for (int i = 0; i < (int)objs.size(); i++) {
    Object& o = objs[i];
    if (o.hidden || (skipSelected && IsSel(o.id))) continue;
    auto g = GetGeom(o);
    if (g->tris.empty()) continue;
    M4 inv = o.Matrix().Inverse();
    V3 lo = inv.Point(ro), ld = inv.Dir(rd);
    float t0 = 0, t1 = bestT;
    bool miss = false;
    for (int k = 0; k < 3 && !miss; k++) {
      float inv_d = 1.0f / (fabsf(ld[k]) < 1e-12f ? 1e-12f : ld[k]);
      float ta = (g->bmin[k] - lo[k]) * inv_d, tb = (g->bmax[k] - lo[k]) * inv_d;
      if (ta > tb) std::swap(ta, tb);
      t0 = std::max(t0, ta);
      t1 = std::min(t1, tb);
      if (t0 > t1) miss = true;
    }
    if (miss) continue;
    const float* v = g->verts.data();
    for (size_t t = 0; t < g->tris.size(); t += 3) {
      const float* a = v + g->tris[t] * 3;
      const float* b = v + g->tris[t + 1] * 3;
      const float* c = v + g->tris[t + 2] * 3;
      V3 A{a[0], a[1], a[2]}, e1 = V3{b[0], b[1], b[2]} - A, e2 = V3{c[0], c[1], c[2]} - A;
      V3 p = Cross(ld, e2);
      float det = Dot(e1, p);
      if (fabsf(det) < 1e-14f) continue;
      float id = 1.0f / det;
      V3 s = lo - A;
      float u = Dot(s, p) * id;
      if (u < 0 || u > 1) continue;
      V3 q = Cross(s, e1);
      float w = Dot(ld, q) * id;
      if (w < 0 || u + w > 1) continue;
      float tt = Dot(e2, q) * id;
      if (tt > 1e-6f && tt < bestT) {
        bestT = tt, best = i;
        V3 n = Cross(e1, e2);  // to world: inverse-transpose
        bestN = Norm(V3{inv.at(0, 0) * n.x + inv.at(1, 0) * n.y + inv.at(2, 0) * n.z,
                        inv.at(0, 1) * n.x + inv.at(1, 1) * n.y + inv.at(2, 1) * n.z,
                        inv.at(0, 2) * n.x + inv.at(1, 2) * n.y + inv.at(2, 2) * n.z});
      }
    }
  }
  if (best >= 0) {
    if (hitPt) *hitPt = ro + rd * bestT;
    if (Dot(bestN, rd) > 0) bestN = -bestN;
    if (hitN) *hitN = bestN;
  }
  return best;
}

// Point under the mouse on the workplane, snapped in workplane coordinates.
static bool WorkplanePoint(ImVec2 m, V3& world, bool snap = true) {
  V3 ro, rd, hit;
  MouseRay(m, ro, rd);
  if (!RayPlane(ro, rd, WpNormal(), WpOrigin(), hit)) return false;
  V3 l = wpInv.Point(hit);
  if (snap) l.x = Snap(l.x), l.y = Snap(l.y);
  l.z = 0;
  world = wp.Point(l);
  return true;
}

static M4 FrameFromNormal(const V3& n, const V3& origin) {
  V3 ref = fabsf(n.x) < 0.9f ? V3{1, 0, 0} : V3{0, 1, 0};
  V3 x = Norm(ref - n * Dot(ref, n));
  V3 y = Cross(n, x);
  return M4::FromAxes(x, y, n, origin);
}

static void SetWorkplane(const M4& f, bool custom) {
  wp = f;
  wpInv = f.Inverse();
  wpCustom = custom;
}

// ------------------------------------------------------------------ camera
static void FitView(bool all = true) {
  V3 mn, mx;
  V3 pmn{-planeW / 2, -planeD / 2, 0}, pmx{planeW / 2, planeD / 2, 10};
  if (!SelectionBounds(mn, mx, all)) {
    mn = pmn, mx = pmx;
  } else if (all) {
    mn = Min3(mn, pmn), mx = Max3(mx, pmx);
  }
  V3 c = (mn + mx) * 0.5f;
  float r = std::max(Len(mx - mn) * 0.5f, 10.0f);
  cam.target = c;
  cam.dist = r / sinf(cam.fov / 2) * 1.05f;
}

static void SetView(float yaw, float pitch) {
  cam.yaw = yaw;
  cam.pitch = pitch;
  FitView(true);
}

// ------------------------------------------------------------------ operations
static void SelectOnly(uint64_t id) {
  sel.clear();
  sel.push_back(id);
}

std::string LibraryView();
static void SaveSelectionToLibrary();

static void PlaceAt(Object& o, const V3& world) {
  // put the shape's base on the workplane at `world`
  M4 base = o.Matrix();
  base.m[12] = base.m[13] = base.m[14] = 0;
  M4 f = wp;
  f.m[12] = world.x, f.m[13] = world.y, f.m[14] = world.z;
  o.SetMatrix(f * base);
}

static V3 FreeSpot(const Object& o) {
  V3 l = wpInv.Point(cam.target);
  if (!wpCustom) {
    l.x = std::clamp(Snap(l.x), -planeW / 2, planeW / 2);
    l.y = std::clamp(Snap(l.y), -planeD / 2, planeD / 2);
  } else {
    l = {0, 0, 0};
  }
  l.z = 0;
  for (int tries = 0; tries < 30; tries++) {
    V3 w = wp.Point(l);
    bool clash = false;
    for (auto& e : objs)
      if (!e.hidden && Len(e.pos - w) < 0.5f) clash = true;
    if (!clash) break;
    l.x += std::max(5.0f, fabsf(o.scale.x) + 5);
  }
  return wp.Point(l);
}

static void AddObject(Object o) {
  objs.push_back(std::move(o));
  SelectOnly(objs.back().id);
  Commit();
}

static void DeleteSelected() {
  if (sel.empty() || !CheckUnlocked()) return;
  objs.erase(std::remove_if(objs.begin(), objs.end(), [](const Object& o) { return IsSel(o.id); }), objs.end());
  sel.clear();
  Commit();
}

static void CopySelected() {
  Json arr = Json::array();
  for (auto* o : Selected()) arr.a.push_back(ObjectToJson(*o));
  if (arr.a.empty()) return;
  clipboard = arr.dump();
  char buf[64];
  snprintf(buf, sizeof buf, "Copied %zu shape%s", arr.a.size(), arr.a.size() > 1 ? "s" : "");
  Toast(buf, 1.5);
}

static void Paste() {
  Json arr;
  if (clipboard.empty() || !Json::parse(clipboard, arr) || arr.type != Json::Arr) return;
  sel.clear();
  for (auto& j : arr.a) {
    Object o = ObjectFromJson(j);
    ReassignIds(o);
    o.pos.x += 10, o.pos.y += 10;
    o.locked = false;
    sel.push_back(o.id);
    objs.push_back(std::move(o));
  }
  Commit();
}

static void Duplicate() {
  auto s = Selected();
  if (s.empty()) return;
  M4 delta;
  if (dupActive && dupIds.size() == sel.size() && std::is_permutation(dupIds.begin(), dupIds.end(), sel.begin()))
    delta = s[0]->Matrix() * dupSrc.Inverse();
  dupSrc = s[0]->Matrix();
  std::vector<Object> copies;
  for (auto* o : s) {
    Object c = *o;
    ReassignIds(c);
    c.locked = false;
    c.SetMatrix(delta * o->Matrix());
    copies.push_back(std::move(c));
  }
  sel.clear();
  for (auto& c : copies) {
    sel.push_back(c.id);
    objs.push_back(std::move(c));
  }
  dupIds = sel;
  dupActive = true;
  Commit();
}

static void GroupSelected(bool multicolor = false) {
  if (!CheckUnlocked()) return;
  std::vector<Object> group;
  size_t insertAt = objs.size();
  for (size_t i = 0; i < objs.size(); i++)
    if (IsSel(objs[i].id)) {
      group.push_back(objs[i]);
      insertAt = std::min(insertAt, i);
    }
  Object g;
  std::string err;
  if (!GroupObjects(group, g, err, multicolor)) {
    Toast(err);
    return;
  }
  objs.erase(std::remove_if(objs.begin(), objs.end(), [](const Object& o) { return IsSel(o.id); }), objs.end());
  insertAt = std::min(insertAt, objs.size());
  uint64_t id = g.id;
  objs.insert(objs.begin() + insertAt, std::move(g));
  SelectOnly(id);
  alignMode = false;
  Commit();
}

// Split into parts: cut each selected shape into its pieces (separate pieces, or parts that meet at
// sharp inward corners, like a table's legs under its top). Each part becomes its own shape.
// "Box", or "Box with 2 holes" for a fitted group
static std::string PartLabel(const Object& o) {
  if (o.type != ShapeType::Group || o.children.empty()) return GetShapeInfo(o.type).label;
  int holes = 0;
  for (auto& c : o.children) holes += c.hole;
  std::string s = GetShapeInfo(o.children[0].type).label;
  return s + " with " + std::to_string(holes) + (holes == 1 ? " hole" : " holes");
}

static void SplitIntoParts() {
  if (sel.empty() || !CheckUnlocked()) return;
  std::vector<Object> made;
  std::vector<uint64_t> gone;
  int unsplit = 0, tooDetailed = 0, notSolid = 0, basic = 0;
  bool cut = false;
  for (auto* o : Selected()) {
    manifold::Manifold m = WorldSolid(*o);
    if (m.IsEmpty()) {
      notSolid++;
      continue;
    }
    int how = 0;
    auto parts = BreakApart(m, how);
    if (how == -1) tooDetailed++;
    if (parts.size() < 2) {
      // one piece: an imported mesh that is really a basic shape still becomes that shape
      Object fit;
      if (o->type == ShapeType::Imported && FitPart(m, *o, fit)) {
        fit.name = PartLabel(fit);
        made.push_back(fit);
        gone.push_back(o->id);
        basic++;
      } else {
        unsplit++;
      }
      continue;
    }
    cut |= how == 2;
    for (size_t i = 0; i < parts.size(); i++) {
      Object fit;
      std::string nm = o->name + " part " + std::to_string(i + 1);
      if (FitPart(parts[i], *o, fit)) {  // a box, cylinder, wedge... (with holes) that stays editable
        fit.name = nm + " (" + PartLabel(fit) + ")";
        made.push_back(fit);
        basic++;
      } else {
        made.push_back(ObjectFromSolid(parts[i], *o, nm));
      }
    }
    gone.push_back(o->id);
  }
  if (made.empty()) {
    Toast(notSolid ? "This shape has gaps in its surface, so it can't be split."
          : tooDetailed ? "This shape is too detailed to split into sensible parts."
                        : "Nothing to split: this is already one simple piece.",
          3);
    return;
  }
  objs.erase(std::remove_if(objs.begin(), objs.end(),
                            [&](const Object& o) { return std::find(gone.begin(), gone.end(), o.id) != gone.end(); }),
             objs.end());
  sel.clear();
  for (auto& o : made) {
    sel.push_back(o.id);
    objs.push_back(std::move(o));
  }
  Commit();
  char buf[240];
  if (sel.size() == 1)
    snprintf(buf, sizeof buf, "Turned into a %s you can resize and edit.", PartLabel(objs.back()).c_str());
  else if (basic == (int)sel.size())
    snprintf(buf, sizeof buf, "Split into %zu basic shapes%s. Click one to move or resize it; ungroup one with holes to edit them.",
             sel.size(), cut ? " at the inside corners" : "");
  else
    snprintf(buf, sizeof buf, "Split into %zu parts: %d basic shapes, %zu custom pieces.", sel.size(), basic,
             sel.size() - basic);
  strncat_s(buf, "  (Ctrl+Z to undo)", _TRUNCATE);
  Toast(buf, 3.5);
}

static void UngroupSelected() {
  if (!CheckUnlocked()) return;
  std::vector<uint64_t> newSel;
  bool any = false;
  for (size_t i = 0; i < objs.size(); i++) {
    if (!IsSel(objs[i].id) || objs[i].type != ShapeType::Group) continue;
    auto kids = UngroupObject(objs[i]);
    objs.erase(objs.begin() + i);
    for (auto& k : kids) newSel.push_back(k.id);
    objs.insert(objs.begin() + i, kids.begin(), kids.end());
    i += kids.size() - 1;
    any = true;
  }
  if (!any) {
    Toast("Select a group to ungroup.");
    return;
  }
  sel = newSel;
  Commit();
}

static void SetHole(bool hole) {
  if (!CheckUnlocked()) return;
  for (auto* o : Selected()) o->hole = hole;
  Commit();
}

static void HideSelected() {
  if (sel.empty()) return;
  for (auto* o : Selected()) o->hidden = true;
  size_t n = sel.size();
  sel.clear();
  Commit();
  char buf[96];
  snprintf(buf, sizeof buf, "Hid %zu shape%s. Show all: Ctrl+Shift+H", n, n > 1 ? "s" : "");
  Toast(buf);
}

static void ShowAll() {
  int n = 0;
  for (auto& o : objs)
    if (o.hidden) o.hidden = false, n++;
  if (n) Commit();
}

static void ToggleLock() {
  auto s = Selected();
  if (s.empty()) return;
  bool lock = !std::all_of(s.begin(), s.end(), [](Object* o) { return o->locked; });
  for (auto* o : s) o->locked = lock;
  Commit();
  Toast(lock ? "Locked" : "Unlocked", 1.5);
}

static void DropToPlane() {
  if (!CheckUnlocked()) return;
  for (auto* o : Selected()) {
    V3 mn, mx;
    std::vector<Object*> one{o};
    if (BoundsIn(one, wpInv, mn, mx)) o->SetMatrix(M4::Translate(WpNormal() * -mn.z) * o->Matrix());
  }
  Commit();
}

static void Mirror(int axis) {
  if (!CheckUnlocked()) return;
  for (auto* o : Selected()) {
    V3 mn0, mx0, mn1, mx1;
    WorldBounds(*o, mn0, mx0);
    o->scale[axis] = -o->scale[axis];
    WorldBounds(*o, mn1, mx1);
    o->pos += (mn0 + mx0) * 0.5f - (mn1 + mx1) * 0.5f;
  }
  Commit();
}

// Shift of each selected shape for an alignment, in world space.
static std::vector<std::pair<Object*, V3>> AlignShifts(int axis, int mode) {
  std::vector<std::pair<Object*, V3>> out;
  auto s = Selected();
  if (s.size() < 2) return out;
  std::vector<Object*> ref = s;
  if (Object* a = Find(alignAnchor); a && IsSel(a->id)) ref = {a};
  V3 mn, mx;
  if (!BoundsIn(ref, wpInv, mn, mx)) return out;
  float target = mode == 0 ? mn[axis] : mode == 2 ? mx[axis] : (mn[axis] + mx[axis]) / 2;
  V3 ax = Norm(wp.Col(axis));
  for (auto* o : s) {
    V3 a, b;
    std::vector<Object*> one{o};
    BoundsIn(one, wpInv, a, b);
    float cur = mode == 0 ? a[axis] : mode == 2 ? b[axis] : (a[axis] + b[axis]) / 2;
    out.push_back({o, ax * (target - cur)});
  }
  return out;
}

static void Align(int axis, int mode) {
  if (!CheckUnlocked()) return;
  for (auto& [o, d] : AlignShifts(axis, mode)) o->pos += d;
  Commit();
}

static void Nudge(V3 d) {
  if (!CheckUnlocked()) return;
  for (auto* o : Selected()) o->pos += d;
  Commit();
}

// ------------------------------------------------------------------ files
static std::wstring FileDialog(bool save, const wchar_t* filter, const wchar_t* defExt, const std::wstring& initial = L"") {
  wchar_t buf[4096] = {0};
  if (!initial.empty()) wcsncpy_s(buf, initial.c_str(), _TRUNCATE);
  OPENFILENAMEW ofn = {sizeof ofn};
  ofn.hwndOwner = gHwnd;
  ofn.lpstrFilter = filter;
  ofn.lpstrFile = buf;
  ofn.nMaxFile = 4096;
  ofn.lpstrDefExt = defExt;
  ofn.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
  BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
  ImGui::GetIO().ClearInputKeys();
  ImGui::GetIO().ClearInputMouse();
  return ok ? std::wstring(buf) : std::wstring();
}

static const wchar_t* kProjFilter = L"BlockSmith project (*.bsm)\0*.bsm\0All files (*.*)\0*.*\0";

static bool SaveTo(const std::wstring& path) {
  if (!WriteFileBytes(path, SceneToString(objs, Settings()))) {
    MessageBoxW(gHwnd, L"Could not save the file.", L"BlockSmith", MB_ICONERROR);
    return false;
  }
  filePath = path;
  dirty = false;
  UpdateTitle();
  Toast("Saved");
  return true;
}

static bool Save(bool saveAs) {
  if (filePath.empty() || saveAs) {
    std::wstring p = FileDialog(true, kProjFilter, L"bsm", filePath.empty() ? L"MyDesign.bsm" : filePath);
    if (p.empty()) return false;
    return SaveTo(p);
  }
  return SaveTo(filePath);
}

static bool MaybeSaveChanges() {
  if (!dirty || (objs.empty() && notes.empty())) return true;
  int r = MessageBoxW(gHwnd, L"Save changes to your design?", L"BlockSmith", MB_YESNOCANCEL | MB_ICONQUESTION);
  if (r == IDCANCEL) return false;
  if (r == IDYES) return Save(false);
  return true;
}

static bool LoadFrom(const std::wstring& path, bool asProject) {
  std::string data;
  Json extra;
  std::vector<Object> loaded;
  if (!ReadFileBytes(path, data) || !SceneFromString(data, loaded, &extra)) {
    if (asProject) MessageBoxW(gHwnd, L"This file could not be opened.", L"BlockSmith", MB_ICONERROR);
    return false;
  }
  objs = std::move(loaded);
  ApplySettings(extra);
  sel.clear();
  SetWorkplane(M4(), false);
  rulerOn = false;
  return true;
}

static void NewDesign() {
  if (!MaybeSaveChanges()) return;
  objs.clear();
  notes.clear();
  sel.clear();
  filePath.clear();
  SetWorkplane(M4(), false);
  rulerOn = false;
  ResetHistory();
  SetView(-1.15f, 0.62f);
}

static void OpenDesign(std::wstring path = L"") {
  if (!MaybeSaveChanges()) return;
  if (path.empty()) path = FileDialog(false, kProjFilter, L"bsm");
  if (path.empty()) return;
  if (LoadFrom(path, true)) {
    filePath = path;
    ResetHistory();
    FitView(true);
  }
}

static void ImportMeshFile(std::wstring path = L"") {
  if (path.empty())
    path = FileDialog(false, L"3D meshes (*.stl;*.obj)\0*.stl;*.obj\0All files (*.*)\0*.*\0", L"stl");
  if (path.empty()) return;
  Object o;
  std::string err;
  if (!ImportMesh(path, o, err)) {
    MessageBoxA(gHwnd, err.c_str(), "Import", MB_ICONWARNING);
    return;
  }
  if (!err.empty()) Toast(err, 6);
  PlaceAt(o, FreeSpot(o));
  AddObject(std::move(o));
  FitView(true);
}

static void ExportFile(bool asObj) {
  std::vector<Object*> list = Selected();
  bool onlySel = !list.empty();
  if (!onlySel)
    for (auto& o : objs) list.push_back(&o);
  if (list.empty()) {
    Toast("Add some shapes first.");
    return;
  }
  std::wstring base = filePath.empty() ? L"MyDesign" : filePath.substr(filePath.find_last_of(L"\\/") + 1);
  if (base.size() > 4 && base.substr(base.size() - 4) == L".bsm") base = base.substr(0, base.size() - 4);
  std::wstring p = asObj ? FileDialog(true, L"OBJ mesh (*.obj)\0*.obj\0", L"obj", base + L".obj")
                         : FileDialog(true, L"STL for 3D printing (*.stl)\0*.stl\0", L"stl", base + L".stl");
  if (p.empty()) return;
  SetCursor(LoadCursor(nullptr, IDC_WAIT));
  std::string msg;
  bool ok = ExportMesh(list, p, asObj, msg);
  if (ok && onlySel) msg = "Selected shapes: " + msg;
  if (ok) Toast(msg, 5);
  else MessageBoxA(gHwnd, msg.c_str(), "Export", MB_ICONWARNING);
}

// ------------------------------------------------------------------ UI pieces
static bool ToolButton(const char* label, const char* tip, bool enabled = true, bool active = false) {
  if (!enabled) ImGui::BeginDisabled();
  if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  bool r = ImGui::Button(label);
  if (active) ImGui::PopStyleColor();
  if (!enabled) ImGui::EndDisabled();
  if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayShort))
    ImGui::SetTooltip("%s", tip);
  ImGui::SameLine();
  return r;
}

// small arrow button that opens a popup
static bool DropArrow(const char* id, bool enabled = true) {
  ImGui::SameLine(0, 1);
  if (!enabled) ImGui::BeginDisabled();
  bool r = ImGui::ArrowButton(id, ImGuiDir_Down);
  if (!enabled) ImGui::EndDisabled();
  ImGui::SameLine();
  return r;
}

static void Separator() {
  ImGui::SameLine(0, 6 * gS);
  ImVec2 p = ImGui::GetCursorScreenPos();
  float h = ImGui::GetFrameHeight();
  ImGui::GetWindowDrawList()->AddLine({p.x, p.y + 4 * gS}, {p.x, p.y + h - 4 * gS}, IM_COL32(0, 0, 0, 40), 1);
  ImGui::Dummy({1, h});
  ImGui::SameLine(0, 6 * gS);
}

static void SetTool(Tool t) {
  tool = (tool == t) ? Tool::Select : t;
  if (tool == Tool::Workplane) Toast("Click a face to put the workplane on it, or empty space to reset it", 4);
  if (tool == Tool::Ruler) {
    if (rulerOn) {
      rulerOn = false;
      tool = Tool::Select;
    } else {
      Toast("Click where the ruler should start", 3);
    }
  }
  if (tool == Tool::Note) Toast("Click where to pin the note", 3);
  if (tool == Tool::Measure) measureStage = 0, Toast("Click the first point to measure from", 2.5);
}

static void ToggleAlign() {
  if (sel.size() < 2) {
    Toast("Select two or more shapes to align them.");
    alignMode = false;
    return;
  }
  alignMode = !alignMode;
  alignAnchor = 0;
  if (alignMode) Toast("Click a dot to line shapes up. Click a shape first to align to it.", 4);
}

static void MenuBar() {
  if (!ImGui::BeginMainMenuBar()) return;
  bool hasSel = !sel.empty();
  bool fileOpen = ImGui::BeginMenu("File");
  MarkItem("file");
  if (fileOpen) {
    if (ImGui::MenuItem("New design", "Ctrl+N")) NewDesign();
    if (ImGui::MenuItem("Open...", "Ctrl+O")) OpenDesign();
    if (ImGui::MenuItem("Save", "Ctrl+S")) Save(false);
    if (ImGui::MenuItem("Save as...", "Ctrl+Shift+S")) Save(true);
    ImGui::Separator();
    if (ImGui::MenuItem("Import STL / OBJ...", "Ctrl+I")) ImportMeshFile();
    if (ImGui::MenuItem("Save selection to my library...", nullptr, false, !sel.empty())) SaveSelectionToLibrary();
    if (ImGui::MenuItem("Export STL...", "Ctrl+E")) ExportFile(false);
    if (ImGui::MenuItem("Export OBJ...")) ExportFile(true);
    ImGui::Separator();
    if (ImGui::MenuItem("Exit", "Alt+F4")) PostMessageW(gHwnd, WM_CLOSE, 0, 0);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Edit")) {
    if (ImGui::MenuItem("Undo", "Ctrl+Z", false, undoPos > 0)) Undo();
    if (ImGui::MenuItem("Redo", "Ctrl+Y", false, undoPos + 1 < (int)undoStack.size())) Redo();
    ImGui::Separator();
    if (ImGui::MenuItem("Cut", "Ctrl+X", false, hasSel)) CopySelected(), DeleteSelected();
    if (ImGui::MenuItem("Copy", "Ctrl+C", false, hasSel)) CopySelected();
    if (ImGui::MenuItem("Paste", "Ctrl+V", false, !clipboard.empty())) Paste();
    if (ImGui::MenuItem("Duplicate (repeats last move)", "Ctrl+D", false, hasSel)) Duplicate();
    if (ImGui::MenuItem("Delete", "Del", false, hasSel)) DeleteSelected();
    ImGui::Separator();
    if (ImGui::MenuItem("Select all", "Ctrl+A")) {
      sel.clear();
      for (auto& o : objs)
        if (!o.hidden) sel.push_back(o.id);
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Lock / unlock", "Ctrl+L", false, hasSel)) ToggleLock();
    if (ImGui::MenuItem("Hide", "Ctrl+H", false, hasSel)) HideSelected();
    if (ImGui::MenuItem("Show all", "Ctrl+Shift+H")) ShowAll();
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Arrange")) {
    if (ImGui::MenuItem("Group", "Ctrl+G", false, sel.size() > 1)) GroupSelected(false);
    if (ImGui::MenuItem("Group (keep colors)", nullptr, false, sel.size() > 1)) GroupSelected(true);
    if (ImGui::MenuItem("Ungroup", "Ctrl+Shift+G", false, hasSel)) UngroupSelected();
    if (ImGui::MenuItem("Split into parts", nullptr, false, hasSel)) SplitIntoParts();
    ImGui::Separator();
    if (ImGui::MenuItem("Align", "L", alignMode, sel.size() > 1)) ToggleAlign();
    if (ImGui::BeginMenu("Mirror", hasSel)) {
      if (ImGui::MenuItem("Left / right (X)")) Mirror(0);
      if (ImGui::MenuItem("Front / back (Y)")) Mirror(1);
      if (ImGui::MenuItem("Up / down (Z)")) Mirror(2);
      ImGui::EndMenu();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Make solid", nullptr, false, hasSel)) SetHole(false);
    if (ImGui::MenuItem("Make hole", "H", false, hasSel)) SetHole(true);
    if (ImGui::MenuItem("Drop to workplane", "D", false, hasSel)) DropToPlane();
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("View")) {
    if (ImGui::MenuItem("Home view", "Home")) SetView(-1.15f, 0.62f);
    if (ImGui::MenuItem("Fit all", "F")) FitView(true);
    if (ImGui::MenuItem("Top", "Num 7")) SetView(-1.5708f, 1.5707f);
    if (ImGui::MenuItem("Front", "Num 1")) SetView(-1.5708f, 0.0f);
    if (ImGui::MenuItem("Right", "Num 3")) SetView(0.0f, 0.0f);
    ImGui::Separator();
    ImGui::MenuItem("Orthographic", "O", &cam.ortho);
    ImGui::Separator();
    ImGui::MenuItem("Show notes", nullptr, &showNotes);
    ImGui::MenuItem("Show mm markings on the workplane edges", nullptr, &showPlateMarks);
    if (ImGui::BeginMenu("Workplane size")) {
      struct P { const char* n; float w, d; } presets[] = {
          {"150 x 150 mm", 150, 150}, {"180 x 180 mm (small printers)", 180, 180}, {"200 x 200 mm", 200, 200},
          {"220 x 220 mm", 220, 220}, {"256 x 256 mm", 256, 256}, {"300 x 300 mm", 300, 300}};
      for (auto& p : presets)
        if (ImGui::MenuItem(p.n, nullptr, planeW == p.w && planeD == p.d)) planeW = p.w, planeD = p.d;
      ImGui::EndMenu();
    }
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu("Help")) {
    if (ImGui::MenuItem("Show tutorial")) StartTutorial();
    ImGui::Separator();
    if (ImGui::MenuItem("Check for updates...")) CheckForUpdatesNow();
    if (ImGui::MenuItem("Check for updates automatically", nullptr, &prefCheckUpdates)) {
      prefUpdatesAsked = true;
      SavePrefs();
      if (prefCheckUpdates) UpdateCheck();
    }
    if (ImGui::MenuItem("Privacy")) OpenUrl(BS_WEBSITE "privacy.html");
    ImGui::Separator();
    if (ImGui::MenuItem("Donate to support BlockSmith")) OpenUrl(BS_DONATE_URL);
    if (ImGui::MenuItem("BlockSmith website")) OpenUrl(BS_WEBSITE);
    if (ImGui::MenuItem("Report a problem or suggest an idea")) OpenUrl(BS_ISSUES);
    if (ImGui::MenuItem("About BlockSmith 3D")) openAbout = true;
    ImGui::Separator();
    ImGui::TextDisabled("Mouse");
    ImGui::BulletText("Drag a shape: move it    Alt+drag: copy and move");
    ImGui::BulletText("White squares: resize (follows Keep proportions; Shift = the opposite)");
    ImGui::BulletText("Top square: height    Black dot: lift    Curved arrows: rotate");
    ImGui::BulletText("Click a dimension number on the shape to type a size");
    ImGui::BulletText("Right-drag: orbit    Middle-drag / Shift+Right: pan    Wheel: zoom");
    ImGui::TextDisabled("Keys");
    ImGui::BulletText("L align   M mirror   T measure   R ruler   N note   C snap / overlap");
    ImGui::BulletText("H hole   D drop   F fit   Ctrl+L lock   Ctrl+H hide   Ctrl+Shift+H show all");
    ImGui::BulletText("Arrows: nudge   Ctrl+Up/Down: raise/lower   Shift: x10");
    ImGui::BulletText("Ctrl+G group, Ctrl+Shift+G ungroup, Ctrl+D duplicate & repeat");
    ImGui::EndMenu();
  }
  ImGui::EndMainMenuBar();
}


static void DrawHeart(ImDrawList* dl, ImVec2 c, float s, ImU32 col) {
  float r = s * 0.28f;
  dl->AddCircleFilled({c.x - r * 0.95f, c.y - r * 0.45f}, r, col, 16);
  dl->AddCircleFilled({c.x + r * 0.95f, c.y - r * 0.45f}, r, col, 16);
  dl->AddTriangleFilled({c.x - r * 1.92f, c.y - r * 0.2f}, {c.x + r * 1.92f, c.y - r * 0.2f}, {c.x, c.y + s * 0.5f}, col);
}

// A button with a little heart in front of the label.
static bool HeartButton(const char* label, const char* id, bool filled) {
  float hs = ImGui::GetFontSize() * 0.95f;
  ImVec2 ts = ImGui::CalcTextSize(label);
  ImVec2 pad = ImGui::GetStyle().FramePadding;
  ImVec2 size{pad.x * 2 + hs + 6 * gS + ts.x, pad.y * 2 + ts.y};
  if (filled) {
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(232, 110, 40, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(245, 130, 60, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(210, 95, 30, 255));
  } else {
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(255, 240, 230, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(255, 226, 208, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(252, 210, 185, 255));
  }
  ImGui::PushStyleColor(ImGuiCol_Text, filled ? IM_COL32(255, 255, 255, 255) : IM_COL32(190, 80, 20, 255));
  ImVec2 p = ImGui::GetCursorScreenPos();
  bool r = ImGui::Button(id, size);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  DrawHeart(dl, {p.x + pad.x + hs / 2, p.y + size.y / 2 + hs * 0.05f}, hs,
            filled ? IM_COL32(255, 255, 255, 255) : IM_COL32(225, 80, 70, 255));
  dl->AddText({p.x + pad.x + hs + 6 * gS, p.y + pad.y}, ImGui::GetColorU32(ImGuiCol_Text), label);
  ImGui::PopStyleColor(4);
  return r;
}

// Right end of the toolbar: update notice and Donate.
static void ToolbarRight() {
  bool showUpd = UpdateGetState() == UpdState::Available || UpdateGetState() == UpdState::Downloading ||
                 UpdateGetState() == UpdState::DownloadFailed;
  std::string updLabel;
  if (showUpd) {
    UpdInfo in = UpdateGetInfo();
    if (in.version == prefSkipVersion && !updDialog) showUpd = false;
    updLabel = "Update to " + in.version + "##upd";
  }
  ImVec2 pad = ImGui::GetStyle().FramePadding;
  float donateW = pad.x * 2 + ImGui::GetFontSize() * 0.95f + 6 * gS + ImGui::CalcTextSize("Donate").x;
  float updW = showUpd ? ImGui::CalcTextSize(updLabel.c_str(), nullptr, true).x + pad.x * 2 + 8 * gS : 0;
  float x = ImGui::GetWindowWidth() - 10 * gS - donateW - updW;
  ImGui::SameLine();
  if (ImGui::GetCursorPosX() > x) return;  // window too narrow
  ImGui::SetCursorPosX(x);
  if (showUpd) {
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(24, 120, 220, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(40, 140, 240, 255));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
    if (ImGui::Button(updLabel.c_str())) updDialog = true;
    ImGui::PopStyleColor(3);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("A new version of BlockSmith is ready to install");
    ImGui::SameLine(0, 8 * gS);
  }
  if (HeartButton("Donate", "##donate", false)) OpenUrl(BS_DONATE_URL);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
    ImGui::SetTooltip("BlockSmith is free. If it's useful to you, a donation helps keep it going.");
}

static void Toolbar(float y, float h) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({vp->Pos.x, y});
  ImGui::SetNextWindowSize({vp->Size.x, h});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {8 * gS, 6 * gS});
  ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(255, 255, 255, 255));
  ImGui::Begin("##toolbar", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar);
  bool hasSel = !sel.empty();
  if (ToolButton("Undo", "Undo (Ctrl+Z)", undoPos > 0)) Undo();
  if (ToolButton("Redo", "Redo (Ctrl+Y)", undoPos + 1 < (int)undoStack.size())) Redo();
  Separator();
  if (ToolButton("Duplicate", "Duplicate (Ctrl+D)\nMove the copy, then press again to repeat the step.", hasSel))
    Duplicate();
  if (ToolButton("Delete", "Delete (Del)", hasSel)) DeleteSelected();
  Separator();

  if (ToolButton("Group", "Combine shapes; holes cut the solids (Ctrl+G)", sel.size() > 1)) GroupSelected(false);
  MarkItem("group");
  if (DropArrow("##groupmenu", sel.size() > 1)) ImGui::OpenPopup("groupmenu");
  if (ImGui::BeginPopup("groupmenu")) {
    if (ImGui::MenuItem("Group: one color", "Ctrl+G")) GroupSelected(false);
    if (ImGui::MenuItem("Group: keep each color (multicolor)")) GroupSelected(true);
    ImGui::EndPopup();
  }
  if (ToolButton("Ungroup", "Undo a group you made: get back the shapes that went into it (Ctrl+Shift+G)", hasSel))
    UngroupSelected();
  MarkItem("group", true);
  if (ToolButton("Split into parts",
                 "Cut a shape into basic shapes (boxes, cylinders, wedges, cones...), for example an imported\n"
                 "table into a box for its top and one for each leg. Parts that match no basic shape stay custom pieces.\n"
                 "Pieces that don't touch always come apart. A single fused piece is cut where parts\n"
                 "meet at sharp inside corners, which is a best guess on complicated models.",
                 hasSel))
    SplitIntoParts();
  MarkItem("split");
  if (ToolButton("Align", "Line up shapes with dots (L)", sel.size() > 1, alignMode)) ToggleAlign();
  if (ToolButton("Mirror", "Flip the selection (M)", hasSel)) ImGui::OpenPopup("mirrormenu");
  if (ImGui::BeginPopup("mirrormenu")) {
    if (ImGui::MenuItem("Left / right (X)")) Mirror(0);
    if (ImGui::MenuItem("Front / back (Y)")) Mirror(1);
    if (ImGui::MenuItem("Up / down (Z)")) Mirror(2);
    ImGui::EndPopup();
  }
  if (ToolButton("Draw", "Draw your own shape on the workplane: freehand, points or a curve", true, tool == Tool::Sketch))
    tool == Tool::Sketch ? (void)(tool = Tool::Select, sketchPts.clear()) : StartSketch(sketchMode);
  if (DropArrow("##drawmenu")) ImGui::OpenPopup("drawmenu");
  if (ImGui::BeginPopup("drawmenu")) {
    if (ImGui::MenuItem("Freehand")) StartSketch(SketchMode::Freehand);
    if (ImGui::MenuItem("Points (straight sides)")) StartSketch(SketchMode::Points);
    if (ImGui::MenuItem("Curve")) StartSketch(SketchMode::Curve);
    ImGui::EndPopup();
  }
  if (ToolButton("Measure", "Measure (T): click two points to see the distance.\nThe pointer snaps to corners, edge midpoints, edges and faces.", true, tool == Tool::Measure))
    SetTool(Tool::Measure);
  if (ToolButton("Ruler", "Ruler (R): measure and type distances from a point", true, rulerOn || tool == Tool::Ruler))
    SetTool(Tool::Ruler);
  if (ToolButton("Notes", "Pin a note on the design (N)", true, tool == Tool::Note)) SetTool(Tool::Note);
  Separator();
  ImGui::Checkbox("Snap", &snapOn);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Snap to the grid");
  ImGui::SameLine();
  ImGui::SetNextItemWidth(76 * gS);
  const float steps[] = {0.1f, 0.25f, 0.5f, 1, 2, 5, 10};
  char cur[16];
  snprintf(cur, sizeof cur, "%g mm", snapStep);
  if (ImGui::BeginCombo("##snap", cur)) {
    for (float s : steps) {
      char b[16];
      snprintf(b, sizeof b, "%g mm", s);
      if (ImGui::Selectable(b, s == snapStep)) snapStep = s, snapOn = true;
    }
    ImGui::EndCombo();
  }
  ToolbarRight();
  ImGui::End();
  ImGui::PopStyleColor();
  ImGui::PopStyleVar();
}

// ------------------------------------------------------------------ shapes library panel
static std::string libView = "b:Basic Shapes";  // "fav", "b:<category>", "u:<folder>"
static std::vector<LibCategory> userCats;
static double userScanAt = 0;
static char libSearch[64] = "";
static int thumbBudget = 0;
static bool libPending = false;  // thumbnails still to render
enum class LibDlg { None, NewFolder, RenameFolder, RenameItem, SaveSelection };
static LibDlg libDlg = LibDlg::None;
static std::wstring libDlgPath;
static char libDlgName[128];
static int libDlgFolder = 0;
static bool libDlgOpen = false;

static void RescanUser() {
  userCats = ScanUserFolders();
  userScanAt = ImGui::GetTime() + 5;
}

static LibCategory* UserCat(const std::string& name) {
  for (auto& c : userCats)
    if (c.name == name) return &c;
  return nullptr;
}

static void PlaceItemAt(Object& o, const V3& w) {
  V3 mn, mx;
  if (!WorldBounds(o, mn, mx)) {
    o.pos = w;
    return;
  }
  o.pos += w - V3{(mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z};
}

static std::vector<std::wstring> OpenFilesDialog(const wchar_t* filter) {
  std::vector<wchar_t> buf(32768, 0);
  OPENFILENAMEW ofn = {sizeof ofn};
  ofn.hwndOwner = gHwnd;
  ofn.lpstrFilter = filter;
  ofn.lpstrFile = buf.data();
  ofn.nMaxFile = (DWORD)buf.size();
  ofn.Flags = OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_EXPLORER;
  BOOL ok = GetOpenFileNameW(&ofn);
  ImGui::GetIO().ClearInputKeys();
  ImGui::GetIO().ClearInputMouse();
  std::vector<std::wstring> out;
  if (!ok) return out;
  std::wstring first = buf.data();
  const wchar_t* p = buf.data() + first.size() + 1;
  if (!*p) return {first};
  while (*p) {
    out.push_back(first + L"\\" + p);
    p += wcslen(p) + 1;
  }
  return out;
}

static void ImportToFolder(const std::wstring& dir) {
  auto files = OpenFilesDialog(L"Shapes (*.stl;*.obj;*.bsm)\0*.stl;*.obj;*.bsm\0All files (*.*)\0*.*\0");
  if (files.empty()) return;
  std::string err;
  int n = ImportIntoLibrary(files, dir, err);
  RescanUser();
  char buf[160];
  snprintf(buf, sizeof buf, "Added %d file%s to the library%s%s", n, n == 1 ? "" : "s", err.empty() ? "" : ". ",
           err.c_str());
  Toast(buf, 4);
}

static void OpenLibDialog(LibDlg d, const std::wstring& path = L"", const std::string& name = "") {
  libDlg = d;
  libDlgPath = path;
  strncpy_s(libDlgName, name.c_str(), _TRUNCATE);
  libDlgOpen = true;
  libDlgFolder = 0;
  if (LibraryView().rfind("u:", 0) == 0)
    for (int i = 0; i < (int)userCats.size(); i++)
      if ("u:" + userCats[i].name == LibraryView()) libDlgFolder = i;
}

static void SaveSelectionToLibrary() {
  if (sel.empty()) {
    Toast("Select the shapes you want to keep in your library first.");
    return;
  }
  RescanUser();
  std::string name = Selected().size() == 1 ? Selected()[0]->name : "My design";
  OpenLibDialog(LibDlg::SaveSelection, L"", name);
}

static void LibDialogs() {
  if (libDlgOpen) {
    ImGui::OpenPopup("Library##dlg");
    libDlgOpen = false;
  }
  ImGui::SetNextWindowSize({340 * gS, 0});
  if (!ImGui::BeginPopupModal("Library##dlg", nullptr, ImGuiWindowFlags_NoResize)) return;
  const char* title = libDlg == LibDlg::NewFolder      ? "New folder"
                      : libDlg == LibDlg::RenameFolder ? "Rename folder"
                      : libDlg == LibDlg::RenameItem   ? "Rename shape"
                                                       : "Save selection to your library";
  if (fontBold) ImGui::PushFont(fontBold);
  ImGui::TextUnformatted(title);
  if (fontBold) ImGui::PopFont();
  ImGui::Spacing();
  if (libDlg == LibDlg::SaveSelection && !userCats.empty()) {
    ImGui::TextUnformatted("Folder");
    ImGui::SetNextItemWidth(-1);
    libDlgFolder = std::clamp(libDlgFolder, 0, (int)userCats.size() - 1);
    if (ImGui::BeginCombo("##folder", userCats[libDlgFolder].name.c_str())) {
      for (int i = 0; i < (int)userCats.size(); i++)
        if (ImGui::Selectable(userCats[i].name.c_str(), i == libDlgFolder)) libDlgFolder = i;
      ImGui::EndCombo();
    }
  }
  ImGui::TextUnformatted("Name");
  ImGui::SetNextItemWidth(-1);
  if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
  bool enter = ImGui::InputText("##name", libDlgName, sizeof libDlgName,
                                ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
  ImGui::Spacing();
  float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
  bool ok = ImGui::Button("OK", {bw, 0}) || enter;
  ImGui::SameLine();
  bool cancel = ImGui::Button("Cancel", {bw, 0}) || ImGui::IsKeyPressed(ImGuiKey_Escape);
  if (ok) {
    std::string err;
    bool done = false;
    switch (libDlg) {
      case LibDlg::NewFolder:
        done = CreateLibraryFolder(libDlgName, err);
        if (done) libView = "u:" + std::string(libDlgName);
        break;
      case LibDlg::RenameFolder:
      case LibDlg::RenameItem:
        done = RenameLibraryPath(libDlgPath, libDlgName, err);
        if (done && libDlg == LibDlg::RenameFolder) libView = "u:" + std::string(libDlgName);
        break;
      case LibDlg::SaveSelection: {
        std::vector<Object> s;
        for (auto* o : Selected()) s.push_back(*o);
        if (userCats.empty()) RescanUser();
        done = !userCats.empty() && SaveToLibrary(s, userCats[libDlgFolder].dir, libDlgName, err);
        if (done) {
          libView = "u:" + userCats[libDlgFolder].name;
          Toast("Saved to your library: " + userCats[libDlgFolder].name, 3);
        }
        break;
      }
      default:
        break;
    }
    RescanUser();
    if (done) ImGui::CloseCurrentPopup();
    else Toast(err.empty() ? "That didn't work." : err, 4);
  }
  if (cancel) ImGui::CloseCurrentPopup();
  ImGui::EndPopup();
}

static void AddLibItem(const LibItem& it) {
  Object o;
  std::string err;
  if (!MakeLibraryObject(it, o, err)) {
    Toast(err, 4);
    return;
  }
  if (!err.empty()) Toast(err, 5);
  PlaceItemAt(o, FreeSpot(o));
  AddObject(std::move(o));
}

static void ItemGrid(const std::vector<const LibItem*>& items, LibCategory* folder) {
  int cols = 2;
  float cell = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (cols - 1)) / cols;
  float img = cell - 12 * gS;
  for (int i = 0; i < (int)items.size(); i++) {
    const LibItem& it = *items[i];
    if (i % cols) ImGui::SameLine();
    ImGui::PushID(it.key.c_str());
    ImGui::BeginGroup();
    std::string tkey = it.key + "#" + std::to_string(it.stamp);
    // only render thumbnails that are on screen, a few per frame
    bool visible = ImGui::IsRectVisible({cell, img * 0.8f});
    unsigned tex = R.ThumbnailOf(tkey, nullptr, false);
    if (!tex && visible) {
      if (thumbBudget > 0) {
        thumbBudget--;
        Object o;
        std::string err;
        if (!MakeLibraryObject(it, o, err)) o.type = ShapeType::Imported;  // empty picture
        tex = R.ThumbnailOf(tkey, &o, true);
      } else {
        libPending = true;
      }
    }
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(244, 246, 250, 255));
    if (tex)
      ImGui::ImageButton("##b", (ImTextureID)(intptr_t)tex, {img, img * 0.8f}, {0.1f, 0.9f}, {0.9f, 0.1f});
    else
      ImGui::Button("...", {img + ImGui::GetStyle().FramePadding.x * 2, img * 0.8f + ImGui::GetStyle().FramePadding.y * 2});
    ImGui::PopStyleColor();
    bool clicked = ImGui::IsItemDeactivated() && ImGui::IsItemHovered() && !placing;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) && !placing)
      ImGui::SetTooltip("%s\nClick to add, drag to place. Right-click for more.", it.name.c_str());
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6 * gS) && !placing) {
      std::string err;
      if (MakeLibraryObject(it, placingBase, err)) {
        placing = true;
        placingObj = placingBase;
      }
    }
    if (clicked) AddLibItem(it);
    if (ImGui::BeginPopupContextItem("##ctx")) {
      if (ImGui::MenuItem("Add to design")) AddLibItem(it);
      bool fav = IsFavorite(it.key);
      if (ImGui::MenuItem(fav ? "Remove from Favorites" : "Add to Favorites")) ToggleFavorite(it.key);
      if (!it.path.empty()) {
        ImGui::Separator();
        if (ImGui::MenuItem("Rename...")) OpenLibDialog(LibDlg::RenameItem, it.path, it.name);
        if (ImGui::MenuItem("Show in Explorer")) {
          std::wstring args = L"/select,\"" + it.path + L"\"";
          ShellExecuteW(gHwnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
        }
        if (ImGui::MenuItem("Delete")) {
          std::wstring q = L"Move '" + Widen(it.name) + L"' to the Recycle Bin?";
          if (MessageBoxW(gHwnd, q.c_str(), L"BlockSmith", MB_YESNO | MB_ICONQUESTION) == IDYES) {
            if (RecyclePath(it.path)) Toast("Moved to the Recycle Bin", 2.5);
            if (IsFavorite(it.key)) ToggleFavorite(it.key);
            RescanUser();
          }
        }
      }
      ImGui::EndPopup();
    }
    // label, clipped to the cell
    std::string label = it.name;
    while (label.size() > 3 && ImGui::CalcTextSize(label.c_str()).x > cell) label = label.substr(0, label.size() - 4) + "..";
    float tw = ImGui::CalcTextSize(label.c_str()).x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, (cell - tw) / 2));
    if (IsFavorite(it.key)) ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(200, 130, 0, 255));
    ImGui::TextUnformatted(label.c_str());
    if (IsFavorite(it.key)) ImGui::PopStyleColor();
    ImGui::EndGroup();
    ImGui::PopID();
  }
  (void)folder;
}

std::string LibraryView() { return libView; }

static void ShapesPanel(float x, float y, float w, float h) {
  ImGui::SetNextWindowPos({x, y});
  ImGui::SetNextWindowSize({w, h});
  ImGui::Begin("##shapes", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  thumbBudget = 4;
  libPending = false;
  if (ImGui::GetTime() > userScanAt) RescanUser();
  const auto& lib = BuiltinLibrary();

  if (fontBold) ImGui::PushFont(fontBold);
  ImGui::Text("Draw your own");
  if (fontBold) ImGui::PopFont();
  {
    float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
    const char* names[] = {"Freehand", "Points", "Curve"};
    const char* tips[] = {"Draw with the mouse, then it becomes a solid you can make taller",
                          "Click corners to make a shape with straight sides", "Click points for a smooth curved shape"};
    for (int i = 0; i < 3; i++) {
      bool on = tool == Tool::Sketch && (int)sketchMode == i;
      if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.43f, 0.90f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
      if (ImGui::Button(names[i], {bw, 0})) on ? (void)(tool = Tool::Select, sketchPts.clear()) : StartSketch((SketchMode)i);
      MarkItem("draw", i > 0);
      if (on) ImGui::PopStyleColor(2);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", tips[i]);
      if (i < 2) ImGui::SameLine();
    }
  }
  ImGui::Spacing();
  if (fontBold) ImGui::PushFont(fontBold);
  ImGui::Text("Shapes Library");
  if (fontBold) ImGui::PopFont();
  uiMarks["library"] = {ImGui::GetCursorScreenPos(), {ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - 4 * gS,
                                                      ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - 4 * gS}};

  // category picker
  auto viewLabel = [&]() -> std::string {
    if (libView == "fav") return "Favorites";
    if (libView.rfind("b:", 0) == 0) return libView.substr(2);
    if (libView.rfind("u:", 0) == 0) return "Your: " + libView.substr(2);
    return "?";
  };
  if (libView.rfind("u:", 0) == 0 && !UserCat(libView.substr(2))) libView = "b:Basic Shapes";
  ImGui::SetNextItemWidth(-1);
  if (ImGui::BeginCombo("##cat", viewLabel().c_str(), ImGuiComboFlags_HeightLargest)) {
    ImGui::TextDisabled("Your Creations");
    for (auto& c : userCats) {
      char lbl[200];
      snprintf(lbl, sizeof lbl, "   %s  (%zu)", c.name.c_str(), c.items.size());
      if (ImGui::Selectable(lbl, libView == "u:" + c.name)) libView = "u:" + c.name;
    }
    if (ImGui::Selectable("   + New folder...")) OpenLibDialog(LibDlg::NewFolder);
    char favLbl[64];
    snprintf(favLbl, sizeof favLbl, "   Favorites  (%zu)", Favorites().size());
    if (ImGui::Selectable(favLbl, libView == "fav")) libView = "fav";
    ImGui::Separator();
    ImGui::TextDisabled("Built-in");
    for (auto& c : lib) {
      char lbl[200];
      snprintf(lbl, sizeof lbl, "   %s  (%zu)", c.name.c_str(), c.items.size());
      if (ImGui::Selectable(lbl, libView == "b:" + c.name)) libView = "b:" + c.name;
    }
    ImGui::EndCombo();
  }
  ImGui::SetNextItemWidth(-1);
  ImGui::InputTextWithHint("##search", "Search all shapes...", libSearch, sizeof libSearch);

  LibCategory* folder = libView.rfind("u:", 0) == 0 ? UserCat(libView.substr(2)) : nullptr;
  bool searching = libSearch[0] != 0;
  if (folder && !searching) {
    float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2 - ImGui::GetFrameHeight()) / 2;
    if (ImGui::Button("Import...", {bw, 0})) ImportToFolder(folder->dir);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Copy STL / OBJ files into this folder");
    ImGui::SameLine();
    if (ImGui::Button("Save selected", {bw, 0})) SaveSelectionToLibrary();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
      ImGui::SetTooltip("Keep the selected shapes in this folder so you can reuse them");
    ImGui::SameLine();
    if (ImGui::Button("...", {ImGui::GetFrameHeight(), 0})) ImGui::OpenPopup("foldermenu");
    if (ImGui::BeginPopup("foldermenu")) {
      if (ImGui::MenuItem("New folder...")) OpenLibDialog(LibDlg::NewFolder);
      if (ImGui::MenuItem("Rename folder...")) OpenLibDialog(LibDlg::RenameFolder, folder->dir, folder->name);
      if (ImGui::MenuItem("Open in Explorer"))
        ShellExecuteW(gHwnd, L"open", folder->dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
      if (ImGui::MenuItem("Refresh")) RescanUser();
      ImGui::Separator();
      if (ImGui::MenuItem("Delete folder...")) {
        wchar_t q[512];
        swprintf(q, 512, L"Move the folder '%s' and its %zu shape(s) to the Recycle Bin?", Widen(folder->name).c_str(),
                 folder->items.size());
        if (MessageBoxW(gHwnd, q, L"BlockSmith", MB_YESNO | MB_ICONQUESTION) == IDYES) {
          if (RecyclePath(folder->dir)) Toast("Folder moved to the Recycle Bin", 2.5);
          RescanUser();
          libView = "b:Basic Shapes";
        }
      }
      ImGui::EndPopup();
    }
  }
  ImGui::Separator();

  ImGui::BeginChild("##items", {0, 0}, ImGuiChildFlags_None);
  folder = libView.rfind("u:", 0) == 0 ? UserCat(libView.substr(2)) : nullptr;  // may have been rescanned
  std::vector<const LibItem*> items;
  if (searching) {
    std::string q = libSearch;
    std::transform(q.begin(), q.end(), q.begin(), ::tolower);
    auto match = [&](const LibItem& it) {
      std::string n = it.name;
      std::transform(n.begin(), n.end(), n.begin(), ::tolower);
      return n.find(q) != std::string::npos;
    };
    for (auto& c : userCats)
      for (auto& it : c.items)
        if (match(it)) items.push_back(&it);
    for (auto& c : lib)
      for (auto& it : c.items)
        if (match(it)) items.push_back(&it);
    if (items.empty()) ImGui::TextDisabled("No shapes match.");
  } else if (libView == "fav") {
    for (auto& k : Favorites()) {
      for (auto& c : userCats)
        for (auto& it : c.items)
          if (it.key == k) items.push_back(&it);
      for (auto& c : lib)
        for (auto& it : c.items)
          if (it.key == k) items.push_back(&it);
    }
    if (items.empty()) {
      ImGui::PushTextWrapPos(0);
      ImGui::TextDisabled("No favorites yet. Right-click any shape and choose Add to Favorites.");
      ImGui::PopTextWrapPos();
    }
  } else if (folder) {
    for (auto& it : folder->items) items.push_back(&it);
    if (items.empty()) {
      ImGui::PushTextWrapPos(0);
      ImGui::TextDisabled("This folder is empty. Import STL / OBJ files, or select shapes in your design and press "
                          "Save selected.");
      ImGui::PopTextWrapPos();
    }
  } else {
    for (auto& c : lib)
      if (libView == "b:" + c.name)
        for (auto& it : c.items) items.push_back(&it);
  }
  ItemGrid(items, folder);
  ImGui::EndChild();
  LibDialogs();
  ImGui::End();
}

static bool Track(bool& commit) {
  if (ImGui::IsItemDeactivatedAfterEdit()) commit = true;
  return true;
}

static bool AxisRow(const char* id, float v[3], float speed, const char* fmt, const char* l0, const char* l1,
                    const char* l2, bool& commit, float minV = -100000, float maxV = 100000) {
  bool changed = false;
  ImGui::PushID(id);
  float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
  const char* labels[3] = {l0, l1, l2};
  const ImU32 cols[3] = {IM_COL32(220, 70, 70, 255), IM_COL32(60, 160, 80, 255), IM_COL32(60, 110, 220, 255)};
  for (int k = 0; k < 3; k++) {
    if (k) ImGui::SameLine();
    ImGui::PushID(k);
    ImGui::BeginGroup();
    ImGui::PushStyleColor(ImGuiCol_Text, cols[k]);
    ImGui::TextUnformatted(labels[k]);
    ImGui::PopStyleColor();
    ImGui::SetNextItemWidth(w);
    if (ImGui::DragFloat("##v", &v[k], speed, minV, maxV, fmt)) changed = true;
    Track(commit);
    ImGui::EndGroup();
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

static void Header(const char* t) {
  ImGui::Spacing();
  if (fontBold) ImGui::PushFont(fontBold);
  ImGui::TextUnformatted(t);
  if (fontBold) ImGui::PopFont();
}

static void ColorSwatches(std::vector<Object*>& s, bool& commit) {
  int perRow = 6;
  float sz = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (perRow - 1)) / perRow;
  for (int i = 0; i < 12; i++) {
    if (i % perRow) ImGui::SameLine();
    ImGui::PushID(i);
    ImVec4 c(kPalette[i][0], kPalette[i][1], kPalette[i][2], 1);
    if (ImGui::ColorButton("##c", c, ImGuiColorEditFlags_NoTooltip, {sz, sz * 0.7f})) {
      for (auto* o : s) memcpy(o->color, kPalette[i], sizeof o->color);
      commit = true;
    }
    ImGui::PopID();
  }
  float col[3];
  memcpy(col, s[0]->color, sizeof col);
  ImGui::SetNextItemWidth(-1);
  if (ImGui::ColorEdit3("##custom", col, ImGuiColorEditFlags_DisplayHex))
    for (auto* o : s) memcpy(o->color, col, sizeof col);
  Track(commit);
}

static void Inspector(float x, float y, float w, float h) {
  ImGui::SetNextWindowPos({x, y});
  ImGui::SetNextWindowSize({w, h});
  ImGui::Begin("##inspector", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  bool commit = false;
  // Snap / overlap switch: what happens when a dragged shape meets another one
  {
    ImGui::TextUnformatted("Dragging onto another shape");
    float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
    auto seg = [&](const char* label, bool on, const char* tip) {
      ImGui::PushStyleColor(ImGuiCol_Button, on ? ImVec4(0.08f, 0.43f, 0.90f, 1) : ImGui::GetStyleColorVec4(ImGuiCol_Button));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                            on ? ImVec4(0.12f, 0.50f, 0.95f, 1) : ImGui::GetStyleColorVec4(ImGuiCol_ButtonHovered));
      ImGui::PushStyleColor(ImGuiCol_Text, on ? ImVec4(1, 1, 1, 1) : ImGui::GetStyleColorVec4(ImGuiCol_Text));
      bool hit = ImGui::Button(label, {bw, 0});
      ImGui::PopStyleColor(3);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
      return hit;
    };
    if (seg("Snap to surface", cruiseOn, "The dragged shape sits flat against the top or side of the shape under it (C)"))
      cruiseOn = true;
    ImGui::SameLine();
    if (seg("Overlap", !cruiseOn, "The dragged shape can pass into other shapes (C)")) cruiseOn = false;
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
  }
  if (tool == Tool::Sketch) {
    SketchPanel();
    ImGui::End();
    return;
  }
  auto s = Selected();
  if (s.empty()) {
    Header("Workplane");
    ImGui::TextDisabled("Select a shape to edit it.");
    ImGui::Spacing();
    ImGui::Text("Size (mm)");
    float pw[2] = {planeW, planeD};
    ImGui::SetNextItemWidth(-1);
    if (ImGui::DragFloat2("##plane", pw, 1, 50, 1000, "%.0f")) planeW = pw[0], planeD = pw[1];
    {
      const float sizes[] = {150, 180, 200, 220, 256, 300};
      float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
      for (int i = 0; i < 6; i++) {
        char b[32];
        snprintf(b, sizeof b, "%.0f x %.0f", sizes[i], sizes[i]);
        bool on = planeW == sizes[i] && planeD == sizes[i];
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.43f, 0.90f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        if (ImGui::Button(b, {bw, 0})) planeW = planeD = sizes[i];
        if (on) ImGui::PopStyleColor(2);
        if (i % 3 != 2) ImGui::SameLine();
      }
    }
    ImGui::Checkbox("Show mm markings on the edges", &showPlateMarks);
    if (wpCustom && ImGui::Button("Reset workplane", {-1, 0})) SetWorkplane(M4(), false);
    ImGui::Spacing();
    Header("Getting started");
    ImGui::PushTextWrapPos(0);
    ImGui::TextWrapped("1. Drag shapes from the left onto the workplane.");
    ImGui::TextWrapped("2. Drag the white squares to resize, the top square for height, the black dot to lift and "
                       "the curved arrows to rotate. Click a number to type an exact size.");
    ImGui::TextWrapped("3. Make a shape a Hole, select it with a solid, and press Group to cut.");
    ImGui::TextWrapped("4. Choose File > Export STL (Ctrl+E) and open the file in your slicer.");
    ImGui::Spacing();
    ImGui::TextDisabled("Right-drag: orbit\nMiddle-drag: pan\nWheel: zoom");
    ImGui::PopTextWrapPos();
    ImGui::End();
    return;
  }

  Object& o = *s[0];
  bool locked = AnyLocked();
  if (s.size() == 1) {
    char name[128];
    strncpy_s(name, o.name.c_str(), _TRUNCATE);
    if (fontBold) ImGui::PushFont(fontBold);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##name", name, sizeof name)) o.name = name;
    Track(commit);
    if (fontBold) ImGui::PopFont();
    if (o.type == ShapeType::Group) ImGui::TextDisabled("Group of %zu shapes", o.children.size());
    if (o.type == ShapeType::Imported && !GetGeom(o)->solidOk)
      ImGui::TextColored({0.8f, 0.4f, 0.1f, 1}, "Open mesh: can't be grouped");
  } else {
    Header("Selection");
    ImGui::Text("%zu shapes selected", s.size());
  }
  bool lk = locked;
  if (ImGui::Checkbox("Locked", &lk)) ToggleLock();
  ImGui::SameLine();
  if (ImGui::Button("Hide")) {
    HideSelected();
    ImGui::End();
    return;
  }
  if (locked) ImGui::BeginDisabled();

  ImGui::Spacing();
  bool allHole = std::all_of(s.begin(), s.end(), [](Object* p) { return p->hole; });
  bool allSolid = std::none_of(s.begin(), s.end(), [](Object* p) { return p->hole; });
  float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
  auto modeBtn = [&](const char* l, bool on) {
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
    bool r = ImGui::Button(l, {half, 0});
    if (on) ImGui::PopStyleColor();
    return r;
  };
  if (modeBtn("Solid", allSolid)) SetHole(false);
  ImGui::SameLine();
  if (modeBtn("Hole", allHole)) SetHole(true);

  std::vector<Object*> solids;
  for (auto* p : s)
    if (!p->hole) solids.push_back(p);
  if (!solids.empty()) {
    Header("Color");
    ColorSwatches(solids, commit);
  }
  if (s.size() == 1 && o.type == ShapeType::Group) {
    bool mc = o.multicolor;
    if (ImGui::Checkbox("Keep each part's color (multicolor)", &mc)) {
      o.multicolor = mc;
      InvalidateGeom(o);
      commit = true;
    }
  }

  if (s.size() == 1) {
    V3 ls = LocalSize(o);
    for (int k = 0; k < 3; k++)
      if (ls[k] < 1e-6f) ls[k] = 1e-6f;
    Header("Size (mm)");
    float d[3] = {fabsf(o.scale.x) * ls.x, fabsf(o.scale.y) * ls.y, fabsf(o.scale.z) * ls.z};
    float before[3] = {d[0], d[1], d[2]};
    if (AxisRow("size", d, 0.1f, "%.2f", "Width", "Depth", "Height", commit, 0.01f, 10000)) {
      int changedAxis = -1;
      for (int k = 0; k < 3; k++)
        if (d[k] != before[k]) changedAxis = k;
      if (lockRatio && changedAxis >= 0 && before[changedAxis] > 0) {
        float r = d[changedAxis] / before[changedAxis];
        for (int k = 0; k < 3; k++) d[k] = before[k] * r;
      }
      for (int k = 0; k < 3; k++) o.scale[k] = copysignf(std::max(d[k], 0.01f) / ls[k], o.scale[k]);
    }
    ImGui::Checkbox("Keep proportions", &lockRatio);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Applies to the size boxes and to dragging the white handles.\nHold Shift while dragging a handle to do the opposite.");

    Header("Position (mm)");
    float p[3] = {o.pos.x, o.pos.y, o.pos.z};
    if (AxisRow("pos", p, 0.1f, "%.2f", "X", "Y", "Z (up)", commit)) o.pos = {p[0], p[1], p[2]};

    Header("Rotation (degrees)");
    float r[3] = {o.rot.x, o.rot.y, o.rot.z};
    if (AxisRow("rot", r, 0.5f, "%.1f", "X", "Y", "Z", commit, -360, 360)) o.rot = {r[0], r[1], r[2]};

    const ShapeInfo& info = GetShapeInfo(o.type);
    if (info.hasSides || info.hasRatio || info.hasPoints || info.hasText) {
      Header("Shape");
      bool rebuild = false;
      ImGui::PushItemWidth(-1);
      if (info.hasText) {
        char txt[256];
        strncpy_s(txt, o.params.text.c_str(), _TRUNCATE);
        ImGui::TextUnformatted("Text");
        if (ImGui::InputTextMultiline("##txt", txt, sizeof txt, {-1, ImGui::GetTextLineHeight() * 3.2f})) {
          o.params.text = txt;
          rebuild = true;
        }
        Track(commit);
        ImGui::TextUnformatted("Font");
        auto& fonts = FontNames();
        if (ImGui::BeginCombo("##font", fonts[std::clamp(o.params.font, 0, (int)fonts.size() - 1)].c_str())) {
          for (int i = 0; i < (int)fonts.size(); i++)
            if (ImGui::Selectable(fonts[i].c_str(), i == o.params.font)) o.params.font = i, rebuild = true, commit = true;
          ImGui::EndCombo();
        }
      }
      if (info.hasSides) {
        ImGui::TextUnformatted(o.type == ShapeType::Prism ? "Sides" : "Smoothness (segments)");
        if (ImGui::SliderInt("##sides", &o.params.sides, 3, o.type == ShapeType::Prism ? 24 : 128)) rebuild = true;
        Track(commit);
      }
      if (info.hasPoints) {
        ImGui::TextUnformatted(o.type == ShapeType::Gear ? "Teeth" : "Points");
        if (ImGui::SliderInt("##pts", &o.params.points, o.type == ShapeType::Gear ? 6 : 3,
                             o.type == ShapeType::Gear ? 60 : 20))
          rebuild = true;
        Track(commit);
      }
      if (o.type == ShapeType::Thread) {
        ImGui::TextUnformatted("Pitch (mm per turn)");
        if (ImGui::DragFloat("##pitch", &o.params.pitch, 0.01f, 0.2f, 10.f, "%.2f")) o.params.pitch = std::max(0.2f, o.params.pitch);
        Track(commit);
        ImGui::TextDisabled("%.1f turns. Common: M3 0.5, M4 0.7, M5 0.8, M6 1.0, M8 1.25", ThreadTurns(o));
      }
      if (info.hasRatio) {
        ImGui::TextUnformatted(info.ratioLabel);
        if (ImGui::SliderFloat("##ratio", &o.params.ratio, o.type == ShapeType::Cone ? 0.0f : 0.02f, 0.98f, "%.2f"))
          rebuild = true;
        Track(commit);
      }
      ImGui::PopItemWidth();
      if (rebuild) {
        auto old = GetGeom(o)->natural;
        InvalidateGeom(o);
        auto nw = GetGeom(o)->natural;
        for (int k = 0; k < 3; k++)
          if (old[k] > 1e-9) o.scale[k] *= (float)(nw[k] / old[k]);
      }
    }
  }

  if (ImGui::Button("Save to my library...", {-1, 0})) SaveSelectionToLibrary();
  if (locked) ImGui::EndDisabled();
  if (commit) Commit();
  ImGui::End();
}

static void StatusBar(float y, float h) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos({vp->Pos.x, y});
  ImGui::SetNextWindowSize({vp->Size.x, h});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * gS, 3 * gS});
  ImGui::Begin("##status", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_NoBringToFrontOnFocus);
  size_t tris = 0;
  int hidden = 0;
  for (auto& o : objs) tris += GetGeom(o)->tris.size() / 3, hidden += o.hidden;
  if (fontSmall) ImGui::PushFont(fontSmall);
  ImGui::TextDisabled("%zu shapes (%d hidden)  |  %zu triangles  |  %zu selected  |  Workplane %.0f x %.0f mm%s",
                      objs.size(), hidden, tris, sel.size(), planeW, planeD, wpCustom ? " (on a face)" : "");
  ImGui::SameLine();
  const char* hint = "Right-drag orbit  -  Middle-drag pan  -  Wheel zoom  -  Alt+drag copy";
  if (placing) hint = "Release over the workplane to place, Esc to cancel";
  else if (tool == Tool::Ruler) hint = "Click to place the ruler";
  else if (rulerOn && drag == Drag::None) hint = "Ruler: drag the dot to move it, the blue arrow to raise or lower it";
  else if (tool == Tool::Note) hint = "Click to pin a note";
  else if (tool == Tool::Sketch)
    hint = sketchMode == SketchMode::Freehand ? "Draw: hold the left button and draw, Esc to stop"
                                               : "Draw: click points, click the first point to close, double-click to end a line";
  else if (tool == Tool::Measure)
    hint = measureStage == 0 ? "Measure: click a first point (click Measure again to finish)" : "Measure: click the second point";
  else if (alignMode) hint = "Click a dot to align. Click a shape to align to it. Esc to finish";
  ImGui::SetCursorPosX(ImGui::GetWindowWidth() - ImGui::CalcTextSize(hint).x - 12 * gS);
  ImGui::TextDisabled("%s", hint);
  if (fontSmall) ImGui::PopFont();
  ImGui::End();
  ImGui::PopStyleVar();
}

// ------------------------------------------------------------------ on-shape handles
static HFrame ComputeFrame() {
  HFrame f;
  auto s = Selected();
  if (s.empty()) return f;
  if (s.size() == 1) {
    Object& o = *s[0];
    auto g = GetGeom(o);
    if (g->verts.empty()) return f;
    M4 m = o.Matrix();
    V3 c0 = m.Col(0), c1 = m.Col(1), c2 = m.Col(2);
    V3 sc{Len(c0), Len(c1), Len(c2)};
    for (int k = 0; k < 3; k++)
      if (sc[k] < 1e-9f) return f;
    f.F = M4::FromAxes(c0 * (1 / sc.x), c1 * (1 / sc.y), c2 * (1 / sc.z), m.Col(3));
    f.lo = {g->bmin.x * sc.x, g->bmin.y * sc.y, g->bmin.z * sc.z};
    f.hi = {g->bmax.x * sc.x, g->bmax.y * sc.y, g->bmax.z * sc.z};
  } else {
    f.F = wp;
    if (!BoundsIn(s, wpInv, f.lo, f.hi)) return f;
  }
  f.Finv = f.F.Inverse();
  f.valid = true;
  return f;
}

static V3 HPoint(const HFrame& f, float x, float y, float z) { return f.F.Point({x, y, z}); }

static V3 HandleLocal(const HFrame& f, int h) {
  V3 lo = f.lo, hi = f.hi;
  float cx = (lo.x + hi.x) / 2, cy = (lo.y + hi.y) / 2;
  switch (h) {
    case H_C0: return {lo.x, lo.y, lo.z};
    case H_C1: return {hi.x, lo.y, lo.z};
    case H_C2: return {hi.x, hi.y, lo.z};
    case H_C3: return {lo.x, hi.y, lo.z};
    case H_E0: return {cx, lo.y, lo.z};
    case H_E1: return {hi.x, cy, lo.z};
    case H_E2: return {cx, hi.y, lo.z};
    case H_E3: return {lo.x, cy, lo.z};
    case H_TOP: return {cx, cy, hi.z};
  }
  return {cx, cy, hi.z};
}

// in-plane basis for rotation ring k (0 = around frame Z, 1 = X, 2 = Y)
static void RingBasis(const HFrame& f, int k, V3& axis, V3& e1, V3& e2) {
  int ai = k == 0 ? 2 : k == 1 ? 0 : 1;
  axis = Norm(f.F.Col(ai));
  e1 = Norm(f.F.Col((ai + 1) % 3));
  e2 = Cross(axis, e1);
}

static V3 FrameCenter(const HFrame& f) { return HPoint(f, (f.lo.x + f.hi.x) / 2, (f.lo.y + f.hi.y) / 2, (f.lo.z + f.hi.z) / 2); }

static float RingRadius(const HFrame& f, int k) {
  V3 d = f.hi - f.lo;
  float a = k == 0 ? std::hypot(d.x, d.y) : k == 1 ? std::hypot(d.y, d.z) : std::hypot(d.x, d.z);
  return a * 0.5f + std::max(4.0f, a * 0.12f);
}

static float RingInner(const HFrame& f, int k) { return RingRadius(f, k) * 1.05f; }
static float RingOuter(const HFrame& f, int k) { return RingRadius(f, k) * 1.55f; }

static void ComputeHandles() {
  for (int i = 0; i < H_COUNT; i++) handleVisible[i] = false;
  for (auto& a : rotArc) a.clear();
  if (!hf.valid) return;
  for (int h = 0; h <= H_TOP; h++) handleVisible[h] = ToScreen(HPoint(hf, HandleLocal(hf, h).x, HandleLocal(hf, h).y,
                                                                         HandleLocal(hf, h).z),
                                                                  handleScreen[h]);
  // lift: a fixed distance above the top handle, along the projected up direction
  V3 top = HPoint(hf, (hf.lo.x + hf.hi.x) / 2, (hf.lo.y + hf.hi.y) / 2, hf.hi.z);
  ImVec2 a, b;
  if (ToScreen(top, a) && ToScreen(top + WpNormal() * 1.0f, b)) {
    ImVec2 d{b.x - a.x, b.y - a.y};
    float l = std::sqrt(d.x * d.x + d.y * d.y);
    if (l < 1e-3f) d = {0, -1}, l = 1;
    handleScreen[H_LIFT] = {a.x + d.x / l * 34 * gS, a.y + d.y / l * 34 * gS};
    handleVisible[H_LIFT] = true;
  }
  // rotation arrows: short arcs on each ring, on the side facing the camera
  V3 c = FrameCenter(hf), eye = cam.Eye();
  for (int k = 0; k < 3; k++) {
    V3 axis, e1, e2;
    RingBasis(hf, k, axis, e1, e2);
    float r = RingRadius(hf, k);
    V3 toEye = eye - c;
    V3 inPlane = toEye - axis * Dot(toEye, axis);
    if (k != 0) inPlane = inPlane + WpNormal() * (Len(toEye) * 0.6f);  // X/Y arrows sit up top
    inPlane = inPlane - axis * Dot(inPlane, axis);
    float phi = atan2f(Dot(inPlane, e2), Dot(inPlane, e1)) + (k == 0 ? 0.7f : k == 1 ? -0.35f : 0.35f);
    for (int i = 0; i <= 12; i++) {
      float t = phi + (i - 6) * (0.42f / 6);
      ImVec2 p;
      if (!ToScreen(c + (e1 * cosf(t) + e2 * sinf(t)) * r, p)) {
        rotArc[k].clear();
        break;
      }
      rotArc[k].push_back(p);
    }
    handleVisible[H_RZ + k] = rotArc[k].size() > 1;
  }
}

static float DistToPolyline(ImVec2 m, const std::vector<ImVec2>& pl) {
  float best = 1e9f;
  for (size_t i = 0; i + 1 < pl.size(); i++) {
    ImVec2 a = pl[i], b = pl[i + 1];
    float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    float t = l2 > 0 ? std::clamp(((m.x - a.x) * dx + (m.y - a.y) * dy) / l2, 0.f, 1.f) : 0;
    float px = a.x + dx * t - m.x, py = a.y + dy * t - m.y;
    best = std::min(best, std::sqrt(px * px + py * py));
  }
  return best;
}

static int HitHandle(ImVec2 m) {
  if (!hf.valid || AnyLocked() || editMode != EditMode::Handles || alignMode || tool == Tool::Measure || tool == Tool::Sketch)
    return -1;
  int best = -1;
  float bd = 11 * gS;
  for (int h = 0; h <= H_LIFT; h++) {
    if (!handleVisible[h]) continue;
    float dx = m.x - handleScreen[h].x, dy = m.y - handleScreen[h].y, d = std::sqrt(dx * dx + dy * dy);
    if (d < bd) bd = d, best = h;
  }
  if (best >= 0) return best;
  for (int k = 0; k < 3; k++)
    if (handleVisible[H_RZ + k] && DistToPolyline(m, rotArc[k]) < 9 * gS) return H_RZ + k;
  return -1;
}

static void DrawArrowHead(ImDrawList* dl, ImVec2 tip, ImVec2 from, ImU32 col, float s) {
  float dx = tip.x - from.x, dy = tip.y - from.y, l = std::sqrt(dx * dx + dy * dy);
  if (l < 1e-3f) return;
  dx /= l, dy /= l;
  dl->AddTriangleFilled(tip, {tip.x - dx * s - dy * s * 0.55f, tip.y - dy * s + dx * s * 0.55f},
                        {tip.x - dx * s + dy * s * 0.55f, tip.y - dy * s - dx * s * 0.55f}, col);
}

static void DashedLine(ImDrawList* dl, ImVec2 a, ImVec2 b, ImU32 col, float th = 1.2f) {
  float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
  if (l < 1) return;
  float dash = 6 * gS, gap = 4 * gS;
  for (float t = 0; t < l; t += dash + gap) {
    float t2 = std::min(t + dash, l);
    dl->AddLine({a.x + dx * t / l, a.y + dy * t / l}, {a.x + dx * t2 / l, a.y + dy * t2 / l}, col, th);
  }
}

static void DrawHandles(ImDrawList* dl) {
  if (!hf.valid) return;
  bool lockedSel = AnyLocked();
  ImU32 dark = IM_COL32(35, 40, 48, 255), hot = IM_COL32(230, 50, 40, 255);
  // dashed footprint
  ImVec2 c[4];
  bool ok = true;
  for (int i = 0; i < 4; i++) ok &= handleVisible[i], c[i] = handleScreen[i];
  if (ok)
    for (int i = 0; i < 4; i++) DashedLine(dl, c[i], c[(i + 1) % 4], IM_COL32(30, 35, 45, 170));
  if (lockedSel) {
    if (handleVisible[H_TOP]) {
      ImVec2 p = handleScreen[H_TOP];
      dl->AddRectFilled({p.x - 26 * gS, p.y - 30 * gS}, {p.x + 26 * gS, p.y - 12 * gS}, IM_COL32(40, 45, 55, 220),
                        4 * gS);
      dl->AddText({p.x - 20 * gS, p.y - 29 * gS}, IM_COL32(255, 255, 255, 255), "Locked");
    }
    return;
  }
  if (editMode != EditMode::Handles || alignMode) return;
  int active = dragHandle >= 0 ? dragHandle : hotHandle;
  auto square = [&](int h, float r, bool white) {
    if (!handleVisible[h]) return;
    ImVec2 p = handleScreen[h];
    ImU32 fill = h == active ? hot : white ? IM_COL32(255, 255, 255, 255) : dark;
    dl->AddRectFilled({p.x - r, p.y - r}, {p.x + r, p.y + r}, fill);
    dl->AddRect({p.x - r, p.y - r}, {p.x + r, p.y + r}, dark, 0, 0, 1.5f * gS);
  };
  for (int h = H_E0; h <= H_E3; h++) square(h, 3.5f * gS, false);
  for (int h = H_C0; h <= H_C3; h++) square(h, 5.5f * gS, true);
  square(H_TOP, 5.5f * gS, true);
  if (handleVisible[H_LIFT] && handleVisible[H_TOP]) {
    ImVec2 p = handleScreen[H_LIFT], t = handleScreen[H_TOP];
    dl->AddLine(t, p, IM_COL32(35, 40, 48, 120), 1);
    // small cone pointing up
    float dx = p.x - t.x, dy = p.y - t.y, l = std::sqrt(dx * dx + dy * dy);
    dx /= l, dy /= l;
    ImU32 col = active == H_LIFT ? hot : dark;
    float s = 7 * gS;
    dl->AddTriangleFilled({p.x + dx * s, p.y + dy * s}, {p.x - dy * s * 0.7f, p.y + dx * s * 0.7f},
                          {p.x + dy * s * 0.7f, p.y - dx * s * 0.7f}, col);
    dl->AddCircleFilled(p, 3.5f * gS, col);
  }
  for (int k = 0; k < 3; k++) {
    if (!handleVisible[H_RZ + k] || (dragHandle >= H_RZ && dragHandle != H_RZ + k)) continue;
    auto& pl = rotArc[k];
    ImU32 col = active == H_RZ + k ? hot : dark;
    dl->AddPolyline(pl.data(), (int)pl.size(), col, 0, 2.2f * gS);
    DrawArrowHead(dl, pl.back(), pl[pl.size() - 2], col, 8 * gS);
    DrawArrowHead(dl, pl.front(), pl[1], col, 8 * gS);
  }
  // two-ring protractor while rotating: outer ring snaps to 15 degrees, inner ring to 1 degree
  if (dragHandle >= H_RZ) {
    int k = dragHandle - H_RZ;
    V3 axis, e1, e2;
    RingBasis(hfStart, k, axis, e1, e2);
    V3 cc = FrameCenter(hfStart);
    float rIn = RingInner(hfStart, k), rOut = RingOuter(hfStart, k);
    ImU32 idle = IM_COL32(40, 60, 90, 120), act = IM_COL32(20, 110, 230, 255);
    auto P = [&](float t, float r) { return cc + (e1 * cosf(t) + e2 * sinf(t)) * r; };
    auto ring = [&](float r, float band, int ticks, int major, bool on) {
      ImU32 col = on ? act : idle;
      std::vector<ImVec2> pts, pts2;
      for (int i = 0; i <= 120; i++) {
        float t = i * 2 * kPI / 120;
        ImVec2 a, b;
        if (ToScreen(P(t, r), a)) pts.push_back(a);
        if (ToScreen(P(t, r - band), b)) pts2.push_back(b);
      }
      dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, on ? 2.2f : 1.2f);
      dl->AddPolyline(pts2.data(), (int)pts2.size(), col, 0, 1.0f);
      for (int i = 0; i < ticks; i++) {
        float t = i * 2 * kPI / ticks;
        float len = (i % major == 0) ? band : band * 0.45f;
        ImVec2 a, b;
        if (ToScreen(P(t, r), a) && ToScreen(P(t, r - len), b)) dl->AddLine(a, b, col, 1);
      }
    };
    ring(rOut, (rOut - rIn) * 0.35f, 24, 6, !fineRing);  // 15 degree ticks, bold every 90
    ring(rIn, (rOut - rIn) * 0.25f, 72, 6, fineRing);    // 5 degree ticks, bold every 30
    // degree labels on the outer ring
    for (int deg = 0; deg < 360; deg += 45) {
      ImVec2 p;
      if (!ToScreen(P(deg * kPI / 180, rOut + (rOut - rIn) * 0.35f), p)) continue;
      char b[8];
      snprintf(b, sizeof b, "%d", deg > 180 ? deg - 360 : deg);
      ImVec2 ts = ImGui::CalcTextSize(b);
      dl->AddText({p.x - ts.x / 2, p.y - ts.y / 2}, idle, b);
    }
    // start and current direction, plus the swept wedge
    V3 v0 = dragHit0 - cc;
    v0 = v0 - axis * Dot(v0, axis);
    float t0 = atan2f(Dot(v0, e2), Dot(v0, e1));
    float t1 = t0 + liveAngle * kPI / 180;
    ImVec2 cs, a0, a1;
    if (ToScreen(cc, cs)) {
      std::vector<ImVec2> wedge{cs};
      int n = std::max(2, (int)fabsf(liveAngle / 3));
      for (int i = 0; i <= n; i++) {
        ImVec2 q;
        if (ToScreen(P(t0 + (t1 - t0) * i / n, rIn * 0.9f), q)) wedge.push_back(q);
      }
      if (wedge.size() > 2) dl->AddConvexPolyFilled(wedge.data(), (int)wedge.size(), IM_COL32(20, 110, 230, 40));
      if (ToScreen(P(t0, rOut), a0)) dl->AddLine(cs, a0, IM_COL32(40, 60, 90, 150), 1);
      if (ToScreen(P(t1, rOut), a1)) dl->AddLine(cs, a1, act, 2);
      char buf[48];
      snprintf(buf, sizeof buf, "%.0f\xC2\xB0  %s", liveAngle, fineRing ? "(1\xC2\xB0 steps)" : "(15\xC2\xB0 steps)");
      ImVec2 ts = ImGui::CalcTextSize(buf);
      dl->AddRectFilled({cs.x - ts.x / 2 - 6, cs.y - ts.y / 2 - 3}, {cs.x + ts.x / 2 + 6, cs.y + ts.y / 2 + 3},
                        IM_COL32(255, 255, 255, 235), 4);
      dl->AddText({cs.x - ts.x / 2, cs.y - ts.y / 2}, dark, buf);
    }
  }
}

static void StartHandleDrag(int h, ImVec2 m) {
  if (!CheckUnlocked()) return;
  drag = Drag::Handle;
  dragHandle = h;
  dragMoved = false;
  dragStartMouse = m;
  hfStart = hf;
  dragOrig.clear();
  for (auto* o : Selected()) dragOrig.push_back({o->id, o->Matrix()});
  V3 ro, rd;
  MouseRay(m, ro, rd);
  if (h <= H_E3) {
    V3 Fo = hf.Finv.Point(ro), Fd = hf.Finv.Dir(rd);
    float t = fabsf(Fd.z) > 1e-9f ? (hf.lo.z - Fo.z) / Fd.z : 0;
    V3 hp = Fo + Fd * t;
    grabOffset = HandleLocal(hf, h) - hp;
  } else if (h == H_TOP || h == H_LIFT) {
    V3 u = h == H_TOP ? Norm(hf.F.Col(2)) : WpNormal();
    V3 p0 = HPoint(hf, (hf.lo.x + hf.hi.x) / 2, (hf.lo.y + hf.hi.y) / 2, hf.hi.z);
    V3 vd = Norm(rd);
    V3 n = Norm(Cross(u, Cross(vd, u)));
    V3 hit;
    dragHit0 = RayPlane(ro, rd, n, p0, hit) ? hit : p0;
  } else {
    V3 axis, e1, e2;
    RingBasis(hf, h - H_RZ, axis, e1, e2);
    V3 hit;
    dragHit0 = RayPlane(ro, rd, axis, FrameCenter(hf), hit) ? hit : FrameCenter(hf);
  }
  liveAngle = 0;
}

// Maps old frame box to new frame box and applies to the dragged shapes.
static void ApplyBox(const V3& nlo, const V3& nhi) {
  const HFrame& f = hfStart;
  V3 s, t;
  for (int k = 0; k < 3; k++) {
    float old = f.hi[k] - f.lo[k];
    s[k] = old > 1e-9f ? (nhi[k] - nlo[k]) / old : 1;
    t[k] = nlo[k] - f.lo[k] * s[k];
  }
  M4 A = M4::Translate(t) * M4::Scale(s);
  M4 W = f.F * A * f.Finv;
  for (auto& [id, m0] : dragOrig)
    if (Object* o = Find(id)) o->SetMatrix(W * m0);
}

static void UpdateHandleDrag(ImVec2 m) {
  ImGuiIO& io = ImGui::GetIO();
  if (fabsf(m.x - dragStartMouse.x) + fabsf(m.y - dragStartMouse.y) > 2) dragMoved = true;
  if (!dragMoved) return;
  const HFrame& f = hfStart;
  V3 ro, rd;
  MouseRay(m, ro, rd);
  int h = dragHandle;
  const float minSize = 0.1f;
  if (h <= H_E3) {
    V3 Fo = f.Finv.Point(ro), Fd = f.Finv.Dir(rd);
    if (fabsf(Fd.z) < 1e-9f) return;
    float t = (f.lo.z - Fo.z) / Fd.z;
    if (t < 0) return;
    V3 hp = Fo + Fd * t + grabOffset;
    V3 nlo = f.lo, nhi = f.hi;
    // which sides move: x side (-1 lo, +1 hi, 0 none), y side
    int sx = 0, sy = 0;
    switch (h) {
      case H_C0: sx = -1, sy = -1; break;
      case H_C1: sx = 1, sy = -1; break;
      case H_C2: sx = 1, sy = 1; break;
      case H_C3: sx = -1, sy = 1; break;
      case H_E0: sy = -1; break;
      case H_E1: sx = 1; break;
      case H_E2: sy = 1; break;
      case H_E3: sx = -1; break;
    }
    auto side = [&](int k, int sgn) {
      if (sgn > 0) nhi[k] = f.lo[k] + std::max(minSize, Snap(hp[k] - f.lo[k]));
      if (sgn < 0) nlo[k] = f.hi[k] - std::max(minSize, Snap(f.hi[k] - hp[k]));
    };
    side(0, sx);
    side(1, sy);
    if (lockRatio != io.KeyShift) {  // keep proportions (Shift flips the setting for this drag)
      float r = 1;
      if (sx && sy) r = std::max((nhi.x - nlo.x) / (f.hi.x - f.lo.x), (nhi.y - nlo.y) / (f.hi.y - f.lo.y));
      else if (sx) r = (nhi.x - nlo.x) / (f.hi.x - f.lo.x);
      else r = (nhi.y - nlo.y) / (f.hi.y - f.lo.y);
      for (int k = 0; k < 3; k++) {
        float size = (f.hi[k] - f.lo[k]) * r;
        int sgn = k == 0 ? sx : k == 1 ? sy : 1;
        if (sgn > 0) nlo[k] = f.lo[k], nhi[k] = f.lo[k] + size;
        else if (sgn < 0) nhi[k] = f.hi[k], nlo[k] = f.hi[k] - size;
        else {
          float c = (f.lo[k] + f.hi[k]) / 2;
          nlo[k] = c - size / 2, nhi[k] = c + size / 2;
        }
      }
    }
    ApplyBox(nlo, nhi);
  } else if (h == H_TOP || h == H_LIFT) {
    V3 u = h == H_TOP ? Norm(f.F.Col(2)) : WpNormal();
    V3 n = Norm(Cross(u, Cross(Norm(rd), u)));
    V3 hit;
    if (!RayPlane(ro, rd, n, dragHit0, hit)) return;
    float delta = Dot(hit - dragHit0, u);
    if (h == H_TOP) {
      V3 nlo = f.lo, nhi = f.hi;
      float size = std::max(minSize, Snap(f.hi.z - f.lo.z + delta));
      nhi.z = f.lo.z + size;
      if (lockRatio != io.KeyShift) {
        float r = size / (f.hi.z - f.lo.z);
        for (int k = 0; k < 2; k++) {
          float c = (f.lo[k] + f.hi[k]) / 2, sz = (f.hi[k] - f.lo[k]) * r;
          nlo[k] = c - sz / 2, nhi[k] = c + sz / 2;
        }
      }
      ApplyBox(nlo, nhi);
    } else {
      // snap the resulting elevation, not just the step
      std::vector<Object*> list;
      for (auto& [id, m0] : dragOrig)
        if (Object* o = Find(id)) list.push_back(o);
      float d = Snap(delta);
      for (auto& [id, m0] : dragOrig)
        if (Object* o = Find(id)) o->SetMatrix(M4::Translate(u * d) * m0);
    }
  } else {
    int k = h - H_RZ;
    V3 axis, e1, e2;
    RingBasis(f, k, axis, e1, e2);
    V3 c = FrameCenter(f), hit;
    if (!RayPlane(ro, rd, axis, c, hit)) return;
    V3 v0 = dragHit0 - c, v1 = hit - c;
    float ang = atan2f(Dot(axis, Cross(v0, v1)), Dot(v0, v1)) * 180 / kPI;
    // mouse inside the middle of the two rings -> 1 degree steps, outside -> 15 degree steps
    float dist = Len(v1 - axis * Dot(v1, axis));
    fineRing = dist < (RingInner(f, k) + RingOuter(f, k)) * 0.5f;
    if (!io.KeyAlt) {
      float step = fineRing ? 1.f : 15.f;
      ang = std::round(ang / step) * step;
    }
    liveAngle = ang;
    M4 Rm = M4::Translate(c) * M4::Rotation(axis, ang * kPI / 180) * M4::Translate(-c);
    for (auto& [id, m0] : dragOrig)
      if (Object* o = Find(id)) o->SetMatrix(Rm * m0);
  }
}

// ------------------------------------------------------------------ dimension labels
static bool NumberLabel(int id, ImVec2 at, float value, bool editable, const char* prefix = nullptr) {
  // returns true when a new value was entered (in editBuf)
  ImGui::PushID(id + 1000);
  bool applied = false;
  char txt[48];
  snprintf(txt, sizeof txt, "%s%.2f", prefix ? prefix : "", value);
  if (editDim == id) {
    float w = 70 * gS;
    ImGui::SetCursorScreenPos({at.x - w / 2, at.y - ImGui::GetFrameHeight() / 2});
    ImGui::SetNextItemWidth(w);
    if (editFocus) {
      ImGui::SetKeyboardFocusHere();
      editFocus = false;
    }
    ImGui::InputText("##e", editBuf, sizeof editBuf, ImGuiInputTextFlags_CharsDecimal | ImGuiInputTextFlags_AutoSelectAll);
    if (ImGui::IsItemDeactivated()) {
      if (!ImGui::IsKeyPressed(ImGuiKey_Escape)) applied = true;
      editDim = -1;
    }
  } else {
    ImVec2 ts = ImGui::CalcTextSize(txt);
    ImVec2 pad{7 * gS, 3 * gS};
    ImGui::SetCursorScreenPos({at.x - ts.x / 2 - pad.x, at.y - ts.y / 2 - pad.y});
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(255, 255, 255, 240));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(225, 238, 255, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(200, 225, 255, 255));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, pad);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    if (!editable) ImGui::BeginDisabled();
    if (ImGui::Button(txt) && editable) {
      editDim = id;
      editFocus = true;
      snprintf(editBuf, sizeof editBuf, "%.2f", value);
    }
    if (!editable) ImGui::EndDisabled();
    if (editable && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Click to type a value");
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
  }
  ImGui::PopID();
  return applied;
}

// Draws a dimension line between world points p0,p1, offset away from `away`. Returns label position.
static bool DimLine(ImDrawList* dl, const V3& p0, const V3& p1, const V3& away, ImVec2& labelAt) {
  ImVec2 a, b, c;
  if (!ToScreen(p0, a) || !ToScreen(p1, b) || !ToScreen(away, c)) return false;
  float dx = b.x - a.x, dy = b.y - a.y, l = std::sqrt(dx * dx + dy * dy);
  if (l < 24 * gS) return false;
  ImVec2 n{-dy / l, dx / l};
  ImVec2 mid{(a.x + b.x) / 2, (a.y + b.y) / 2};
  if ((mid.x - c.x) * n.x + (mid.y - c.y) * n.y < 0) n = {-n.x, -n.y};
  float off = 26 * gS;
  ImU32 col = IM_COL32(30, 35, 45, 230);
  ImVec2 a2{a.x + n.x * off, a.y + n.y * off}, b2{b.x + n.x * off, b.y + n.y * off};
  dl->AddLine({a.x + n.x * 4 * gS, a.y + n.y * 4 * gS}, {a.x + n.x * (off + 6 * gS), a.y + n.y * (off + 6 * gS)}, col, 1);
  dl->AddLine({b.x + n.x * 4 * gS, b.y + n.y * 4 * gS}, {b.x + n.x * (off + 6 * gS), b.y + n.y * (off + 6 * gS)}, col, 1);
  dl->AddLine(a2, b2, col, 1.3f);
  DrawArrowHead(dl, a2, b2, col, 8 * gS);
  DrawArrowHead(dl, b2, a2, col, 8 * gS);
  labelAt = {(a2.x + b2.x) / 2 + n.x * 14 * gS, (a2.y + b2.y) / 2 + n.y * 14 * gS};
  return true;
}

static void ResizeTo(int axis, float size) {
  if (!hf.valid || size <= 0.01f || !CheckUnlocked()) return;
  hfStart = hf;
  dragOrig.clear();
  for (auto* o : Selected()) dragOrig.push_back({o->id, o->Matrix()});
  V3 nlo = hf.lo, nhi = hf.hi;
  float r = size / std::max(1e-6f, hf.hi[axis] - hf.lo[axis]);
  for (int k = 0; k < 3; k++) {
    if (k != axis && !lockRatio) continue;
    float sz = (hf.hi[k] - hf.lo[k]) * (k == axis ? 1 : r);
    if (k == axis) sz = size;
    if (k == 2) {
      nhi.z = hf.lo.z + sz;  // grow upward from the base
    } else {
      float c = (hf.lo[k] + hf.hi[k]) / 2;
      nlo[k] = c - sz / 2, nhi[k] = c + sz / 2;
    }
  }
  ApplyBox(nlo, nhi);
  Commit();
}

static void Dimensions(ImDrawList* dl) {
  if (!hf.valid || alignMode || placing) return;
  if (editMode != EditMode::Handles && dragHandle < 0) return;
  if (dragHandle >= H_RZ) return;
  bool editable = !AnyLocked() && drag == Drag::None;
  const HFrame& f = hf;
  V3 eye = cam.Eye();
  // choose the edges nearest to the camera
  float cy[2] = {f.lo.y, f.hi.y}, cx[2] = {f.lo.x, f.hi.x};
  float mx = (f.lo.x + f.hi.x) / 2, my = (f.lo.y + f.hi.y) / 2;
  float yE = Len(HPoint(f, mx, cy[0], f.lo.z) - eye) < Len(HPoint(f, mx, cy[1], f.lo.z) - eye) ? cy[0] : cy[1];
  float xE = Len(HPoint(f, cx[0], my, f.lo.z) - eye) < Len(HPoint(f, cx[1], my, f.lo.z) - eye) ? cx[0] : cx[1];
  V3 center = FrameCenter(f);
  V3 size = f.hi - f.lo;
  ImVec2 at;
  bool showW = dragHandle < 0 || dragHandle <= H_E3, showH = dragHandle < 0 || dragHandle == H_TOP;
  if (showW && DimLine(dl, HPoint(f, f.lo.x, yE, f.lo.z), HPoint(f, f.hi.x, yE, f.lo.z), center, at) &&
      NumberLabel(0, at, size.x, editable))
    ResizeTo(0, (float)atof(editBuf));
  if (showW && DimLine(dl, HPoint(f, xE, f.lo.y, f.lo.z), HPoint(f, xE, f.hi.y, f.lo.z), center, at) &&
      NumberLabel(1, at, size.y, editable))
    ResizeTo(1, (float)atof(editBuf));
  if (showH) {
    // vertical edge at the corner nearest the camera, label pushed sideways
    V3 base = HPoint(f, xE, yE, f.lo.z);
    V3 side = base + (base - center) * 2.0f;
    if (DimLine(dl, base, HPoint(f, xE, yE, f.hi.z), side, at) && NumberLabel(2, at, size.z, editable))
      ResizeTo(2, (float)atof(editBuf));
  }
  // elevation above the workplane
  std::vector<Object*> s = Selected();
  V3 wmn, wmx;
  if (BoundsIn(s, wpInv, wmn, wmx) && (fabsf(wmn.z) > 0.005f || dragHandle == H_LIFT || hotHandle == H_LIFT) &&
      handleVisible[H_LIFT]) {
    ImVec2 p = handleScreen[H_LIFT];
    if (NumberLabel(3, {p.x + 44 * gS, p.y}, wmn.z, editable, "Z ") && CheckUnlocked()) {
      float d = (float)atof(editBuf) - wmn.z;
      for (auto* o : s) o->SetMatrix(M4::Translate(WpNormal() * d) * o->Matrix());
      Commit();
    }
  }
}

// ------------------------------------------------------------------ draw your own shape
using P2 = std::pair<float, float>;
static float Dist2(P2 a, P2 b) { return std::hypot(a.first - b.first, a.second - b.second); }

static bool SketchLocal(ImVec2 m, bool snap, P2& out) {
  V3 w;
  if (!WorkplanePoint(m, w, snap)) return false;
  V3 l = wpInv.Point(w);
  out = {l.x, l.y};
  return true;
}
static V3 SketchWorld(P2 p) { return wp.Point({p.first, p.second, 0.05f}); }
static bool SketchScreen(P2 p, ImVec2& s) { return ToScreen(SketchWorld(p), s); }

static std::vector<P2> CatmullRom(const std::vector<P2>& p, bool closed) {
  size_t n = p.size();
  if (n < 3) return p;
  std::vector<P2> out;
  auto at = [&](long i) -> P2 {
    if (closed) return p[(i % (long)n + n) % n];
    return p[std::clamp(i, 0L, (long)n - 1)];
  };
  long spans = closed ? (long)n : (long)n - 1;
  const int steps = 12;
  for (long i = 0; i < spans; i++) {
    P2 p0 = at(i - 1), p1 = at(i), p2 = at(i + 1), p3 = at(i + 2);
    for (int k = 0; k < steps; k++) {
      float t = (float)k / steps, t2 = t * t, t3 = t2 * t;
      auto f = [&](float a, float b, float c, float d) {
        return 0.5f * (2 * b + (-a + c) * t + (2 * a - 5 * b + 4 * c - d) * t2 + (-a + 3 * b - 3 * c + d) * t3);
      };
      out.push_back({f(p0.first, p1.first, p2.first, p3.first), f(p0.second, p1.second, p2.second, p3.second)});
    }
  }
  if (!closed) out.push_back(p.back());
  return out;
}

// Ramer-Douglas-Peucker: drop points closer than tol to the line through their neighbours
static void Rdp(const std::vector<P2>& p, size_t a, size_t b, float tol, std::vector<bool>& keep) {
  float best = 0;
  size_t idx = 0;
  float dx = p[b].first - p[a].first, dy = p[b].second - p[a].second, L = std::hypot(dx, dy);
  for (size_t i = a + 1; i < b; i++) {
    float d = L > 1e-6f ? fabsf(dy * (p[i].first - p[a].first) - dx * (p[i].second - p[a].second)) / L : Dist2(p[i], p[a]);
    if (d > best) best = d, idx = i;
  }
  if (best > tol) {
    keep[idx] = true;
    Rdp(p, a, idx, tol, keep);
    Rdp(p, idx, b, tol, keep);
  }
}
static std::vector<P2> Simplify(const std::vector<P2>& p, float tol) {
  if (p.size() < 3) return p;
  std::vector<bool> keep(p.size(), false);
  keep.front() = keep.back() = true;
  Rdp(p, 0, p.size() - 1, tol, keep);
  std::vector<P2> out;
  for (size_t i = 0; i < p.size(); i++)
    if (keep[i]) out.push_back(p[i]);
  return out;
}
// Chaikin corner cutting: rounds off a shaky hand-drawn line
static std::vector<P2> Chaikin(const std::vector<P2>& p, bool closed, int passes) {
  std::vector<P2> cur = p;
  for (int k = 0; k < passes && cur.size() >= 3; k++) {
    std::vector<P2> nx;
    size_t n = cur.size(), segs = closed ? n : n - 1;
    if (!closed) nx.push_back(cur.front());
    for (size_t i = 0; i < segs; i++) {
      P2 a = cur[i], b = cur[(i + 1) % n];
      nx.push_back({0.75f * a.first + 0.25f * b.first, 0.75f * a.second + 0.25f * b.second});
      nx.push_back({0.25f * a.first + 0.75f * b.first, 0.25f * a.second + 0.75f * b.second});
    }
    if (!closed) nx.push_back(cur.back());
    cur.swap(nx);
  }
  return cur;
}

// the line as it will be built (curve mode: smooth curve through the clicked points)
static std::vector<P2> SketchPath(bool closed, bool withHover) {
  std::vector<P2> p = sketchPts;
  if (withHover && sketchHoverOk && sketchMode != SketchMode::Freehand) p.push_back(sketchHover);
  if (sketchMode == SketchMode::Curve) return CatmullRom(p, closed);
  return p;
}

static void StartSketch(SketchMode m) {
  tool = Tool::Sketch;
  sketchMode = m;
  sketchPts.clear();
  sel.clear();
  alignMode = false;
  const char* tips[] = {"Hold the left button and draw. End where you started to make a closed shape.",
                        "Click to place corners. Click the first point to close the shape, or double-click to end a line.",
                        "Click points for the curve to pass through. Click the first point to close it, or double-click to end."};
  Toast(tips[(int)m], 4);
}

static void FinishSketch(bool closed) {
  std::vector<P2> path;
  if (sketchMode == SketchMode::Freehand) {
    path = Simplify(sketchPts, 0.12f);
    if (sketchSmooth) path = Chaikin(path, closed, 2);
  } else {
    path = SketchPath(closed, false);
  }
  if (closed && path.size() > 2 && Dist2(path.front(), path.back()) < 1e-3f) path.pop_back();
  std::vector<std::vector<float>> polys;
  if (!SketchOutline(path, closed, sketchThick, polys)) {
    Toast(closed ? "That shape has no area. Try drawing a bigger outline." : "Draw a longer line.", 3);
    sketchPts.clear();
    return;
  }
  float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
  for (auto& poly : polys)
    for (size_t i = 0; i + 1 < poly.size(); i += 2) {
      x0 = std::min(x0, poly[i]), x1 = std::max(x1, poly[i]);
      y0 = std::min(y0, poly[i + 1]), y1 = std::max(y1, poly[i + 1]);
    }
  Object o = MakeShape(ShapeType::Sketch);
  o.params.outline = polys;
  o.name = closed ? "Drawing" : "Drawn line";
  InvalidateGeom(o);
  float w = std::max(0.05f, x1 - x0), d = std::max(0.05f, y1 - y0);
  o.SetMatrix(wp * M4::Translate({(x0 + x1) / 2, (y0 + y1) / 2, 0}) * M4::Scale({w, d, std::max(0.1f, sketchHeight)}));
  AddObject(o);
  sketchPts.clear();
  tool = Tool::Select;
  Toast("Made it. Drag the white square on top to change the height.", 3.5);
}

// Points / Curve clicks. Returns true when the click finished the drawing.
static void SketchClick(ImVec2 m, bool dbl) {
  if (sketchPts.size() >= 3) {
    ImVec2 f;
    if (SketchScreen(sketchPts.front(), f) && std::hypot(f.x - m.x, f.y - m.y) < 12 * gS) {
      FinishSketch(true);
      return;
    }
  }
  if (dbl && sketchPts.size() >= 2) {
    FinishSketch(false);
    return;
  }
  P2 p;
  if (!SketchLocal(m, snapOn, p)) return;
  if (!sketchPts.empty() && Dist2(p, sketchPts.back()) < 0.05f) return;
  sketchPts.push_back(p);
}

static void SketchScene() {
  if (tool != Tool::Sketch || sketchPts.empty()) return;
  bool hover = sketchMode != SketchMode::Freehand;
  std::vector<P2> path = SketchPath(false, hover);
  std::vector<V3> seg;
  for (size_t i = 0; i + 1 < path.size(); i++) seg.push_back(SketchWorld(path[i])), seg.push_back(SketchWorld(path[i + 1]));
  float col[4] = {0.95f, 0.35f, 0.10f, 1};
  R.DrawLines(seg, gVP, col, true);
}

static void SketchOverlay(ImDrawList* dl) {
  if (tool != Tool::Sketch) return;
  dl->PushClipRect({vpX, vpY}, {vpX + vpW, vpY + vpH}, true);
  ImU32 ink = IM_COL32(235, 90, 25, 255), white = IM_COL32(255, 255, 255, 255);
  if (sketchMode != SketchMode::Freehand) {
    for (size_t i = 0; i < sketchPts.size(); i++) {
      ImVec2 s;
      if (!SketchScreen(sketchPts[i], s)) continue;
      bool first = i == 0 && sketchPts.size() >= 3;
      float r = (first ? 6.5f : 4.5f) * gS;
      dl->AddCircleFilled(s, r, white);
      dl->AddCircle(s, r, ink, 0, 2 * gS);
    }
  } else if (sketchPts.size() > 2) {  // freehand: show when the end will snap shut
    ImVec2 a, b;
    if (SketchScreen(sketchPts.front(), a) && SketchScreen(sketchPts.back(), b) && std::hypot(a.x - b.x, a.y - b.y) < 20 * gS)
      dl->AddCircle(a, 9 * gS, ink, 0, 2 * gS);
  }
  if (sketchHoverOk) {
    ImVec2 s;
    if (SketchScreen(sketchHover, s)) {
      dl->AddLine({s.x - 7 * gS, s.y}, {s.x + 7 * gS, s.y}, ink, 1.5f * gS);
      dl->AddLine({s.x, s.y - 7 * gS}, {s.x, s.y + 7 * gS}, ink, 1.5f * gS);
    }
  }
  dl->PopClipRect();
}

static void SketchPanel() {
  Header("Draw a shape");
  float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3;
  const char* names[] = {"Freehand", "Points", "Curve"};
  for (int i = 0; i < 3; i++) {
    bool on = (int)sketchMode == i;
    if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.08f, 0.43f, 0.90f, 1)), ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
    if (ImGui::Button(names[i], {bw, 0}) && !on) sketchMode = (SketchMode)i, sketchPts.clear();
    if (on) ImGui::PopStyleColor(2);
    if (i < 2) ImGui::SameLine();
  }
  ImGui::Spacing();
  ImGui::PushTextWrapPos(0);
  if (sketchMode == SketchMode::Freehand)
    ImGui::TextWrapped("Hold the left button and draw on the workplane. End near where you started to make a closed "
                       "shape; otherwise it becomes a line with the thickness below.");
  else if (sketchMode == SketchMode::Points)
    ImGui::TextWrapped("Click to place corners. Click the first point to close the shape. Double-click (or press "
                       "Finish line) to make an open line instead.");
  else
    ImGui::TextWrapped("Click points and a smooth curve runs through them. Click the first point to close it, or "
                       "double-click to end an open curve.");
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  ImGui::TextUnformatted("Height (mm)");
  ImGui::SetNextItemWidth(-1);
  if (ImGui::DragFloat("##skh", &sketchHeight, 0.2f, 0.2f, 500, "%.1f")) sketchHeight = std::max(0.2f, sketchHeight);
  ImGui::TextUnformatted("Line thickness (mm)");
  ImGui::SetNextItemWidth(-1);
  if (ImGui::DragFloat("##skt", &sketchThick, 0.05f, 0.2f, 50, "%.2f")) sketchThick = std::max(0.2f, sketchThick);
  if (sketchMode == SketchMode::Freehand) ImGui::Checkbox("Smooth out shaky lines", &sketchSmooth);
  else ImGui::TextDisabled(snapOn ? "Points snap to the %g mm grid" : "Grid snap is off", snapStep);
  ImGui::Spacing();
  bool pts = sketchMode != SketchMode::Freehand;
  if (pts) {
    float hw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
    ImGui::BeginDisabled(sketchPts.size() < 3);
    if (ImGui::Button("Close shape", {hw, 0})) FinishSketch(true);
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(sketchPts.size() < 2);
    if (ImGui::Button("Finish line", {-1, 0})) FinishSketch(false);
    ImGui::EndDisabled();
    ImGui::BeginDisabled(sketchPts.empty());
    if (ImGui::Button("Undo last point (Backspace)", {-1, 0})) sketchPts.pop_back();
    ImGui::EndDisabled();
  }
  if (ImGui::Button(sketchPts.empty() ? "Stop drawing (Esc)" : "Cancel (Esc)", {-1, 0})) {
    if (sketchPts.empty()) tool = Tool::Select;
    sketchPts.clear();
  }
  ImGui::Spacing();
  ImGui::TextDisabled("After drawing, drag the white square on\ntop of the shape to change its height.");
}

// ------------------------------------------------------------------ measure tool
// Click a first point, then a second; the pointer snaps to corners, edge midpoints, edges and faces.
enum class SnapKind { None, Corner, Midpoint, Edge, Top, Bottom, Side, Workplane };
struct MeasurePt {
  V3 p;
  SnapKind kind = SnapKind::None;
  V3 e0, e1;  // the snapped edge, for highlighting
};
static MeasurePt measA, measHover;
static std::vector<std::pair<V3, V3>> measurements;  // finished ones, kept until the tool is turned off

// Feature edges (sharp creases) of the last geometry hovered, in local space
static std::shared_ptr<Geom> featGeom;
static std::vector<uint32_t> featEdges;  // vertex index pairs
static const std::vector<uint32_t>& FeatureEdges(const std::shared_ptr<Geom>& g) {
  if (featGeom == g) return featEdges;
  featGeom = g;
  featEdges.clear();
  const float* v = g->verts.data();
  auto P = [&](uint32_t i) { return V3{v[i * 3], v[i * 3 + 1], v[i * 3 + 2]}; };
  size_t nt = g->tris.size() / 3;
  std::vector<V3> fn(nt);
  for (size_t t = 0; t < nt; t++) {
    V3 a = P(g->tris[t * 3]), b = P(g->tris[t * 3 + 1]), c = P(g->tris[t * 3 + 2]);
    V3 n = Cross(b - a, c - a);
    float l = Len(n);
    fn[t] = l > 1e-12f ? n * (1 / l) : V3{0, 0, 0};
  }
  std::unordered_map<uint64_t, std::pair<int, int>> edges;  // key -> (first tri, second tri)
  edges.reserve(g->tris.size());
  for (size_t t = 0; t < nt; t++)
    for (int k = 0; k < 3; k++) {
      uint32_t a = g->tris[t * 3 + k], b = g->tris[t * 3 + (k + 1) % 3];
      uint64_t key = a < b ? ((uint64_t)a << 32 | b) : ((uint64_t)b << 32 | a);
      auto it = edges.find(key);
      if (it == edges.end()) edges.emplace(key, std::make_pair((int)t, -1));
      else it->second.second = (int)t;
    }
  const float crease = cosf(25.f * kPI / 180);
  for (auto& [key, tt] : edges) {
    bool sharp = tt.second < 0 || Dot(fn[tt.first], fn[tt.second]) < crease;
    if (!sharp) continue;
    featEdges.push_back((uint32_t)(key >> 32));
    featEdges.push_back((uint32_t)(key & 0xffffffffu));
  }
  return featEdges;
}

// closest point on segment [a,b] to the ray (ro, rd); returns the segment parameter
static float RaySegment(V3 ro, V3 rd, V3 a, V3 b) {
  V3 u = b - a, w = a - ro;
  float A = Dot(u, u), B = Dot(u, rd), C = Dot(rd, rd), D = Dot(u, w), E = Dot(rd, w);
  float den = A * C - B * B;
  float s = den > 1e-12f ? (B * E - C * D) / den : 0;
  return std::clamp(s, 0.f, 1.f);
}

static MeasurePt MeasureSnap(ImVec2 m) {
  MeasurePt r;
  V3 hit, n;
  int idx = Pick(m, &hit, &n);
  if (idx < 0) {
    if (WorkplanePoint(m, r.p)) r.kind = SnapKind::Workplane;
    return r;
  }
  r.p = hit;
  r.kind = n.z > 0.7f ? SnapKind::Top : n.z < -0.7f ? SnapKind::Bottom : SnapKind::Side;
  Object& o = objs[idx];
  auto g = GetGeom(o);
  const auto& fe = FeatureEdges(g);
  M4 M = o.Matrix();
  V3 ro, rd;
  MouseRay(m, ro, rd);
  float hitT = Dot(hit - ro, rd);
  float tol = std::max(0.3f, hitT * 0.01f);  // how far behind the surface an edge may be and still count
  const float* v = g->verts.data();
  auto W = [&](uint32_t i) { return M.Point(V3{v[i * 3], v[i * 3 + 1], v[i * 3 + 2]}); };
  auto D2 = [&](ImVec2 a) { return (a.x - m.x) * (a.x - m.x) + (a.y - m.y) * (a.y - m.y); };
  float cornerR = 12 * gS, edgeR = 9 * gS;
  float bestCorner = cornerR * cornerR, bestMid = cornerR * cornerR, bestEdge = edgeR * edgeR;
  MeasurePt corner, mid, edge;
  for (size_t i = 0; i + 1 < fe.size(); i += 2) {
    V3 a = W(fe[i]), b = W(fe[i + 1]);
    float s = RaySegment(ro, rd, a, b);
    V3 q = a + (b - a) * s;
    if (Dot(q - ro, rd) > hitT + tol) continue;  // hidden behind the surface
    ImVec2 sq;
    if (!ToScreen(q, sq) || D2(sq) > bestEdge + bestCorner) continue;
    ImVec2 sa, sb, sm;
    if (ToScreen(a, sa) && D2(sa) < bestCorner && Dot(a - ro, rd) <= hitT + tol) bestCorner = D2(sa), corner = {a, SnapKind::Corner, a, b};
    if (ToScreen(b, sb) && D2(sb) < bestCorner && Dot(b - ro, rd) <= hitT + tol) bestCorner = D2(sb), corner = {b, SnapKind::Corner, a, b};
    V3 c = (a + b) * 0.5f;
    if (Len(b - a) > 2.f && ToScreen(c, sm) && D2(sm) < bestMid && Dot(c - ro, rd) <= hitT + tol)
      bestMid = D2(sm), mid = {c, SnapKind::Midpoint, a, b};
    if (D2(sq) < bestEdge) bestEdge = D2(sq), edge = {q, SnapKind::Edge, a, b};
  }
  if (corner.kind != SnapKind::None) return corner;
  if (mid.kind != SnapKind::None) return mid;
  if (edge.kind != SnapKind::None) return edge;
  return r;
}

static const char* SnapName(SnapKind k) {
  switch (k) {
    case SnapKind::Corner: return "Corner";
    case SnapKind::Midpoint: return "Edge midpoint";
    case SnapKind::Edge: return "Edge";
    case SnapKind::Top: return "Top face";
    case SnapKind::Bottom: return "Bottom face";
    case SnapKind::Side: return "Side face";
    case SnapKind::Workplane: return "Workplane";
    default: return "";
  }
}

static void MeasureClick(ImVec2 m) {
  MeasurePt p = MeasureSnap(m);
  if (p.kind == SnapKind::None) return;
  if (measureStage != 1) {
    measA = p, measureStage = 1;
  } else {
    if (Len(p.p - measA.p) > 1e-4f) measurements.push_back({measA.p, p.p});
    measureStage = 0;
  }
}

static void DrawSnapMarker(ImDrawList* dl, const MeasurePt& p, bool label) {
  ImVec2 s;
  if (p.kind == SnapKind::None || !ToScreen(p.p, s)) return;
  ImU32 col = IM_COL32(230, 60, 140, 255), white = IM_COL32(255, 255, 255, 255);
  if (p.kind == SnapKind::Corner || p.kind == SnapKind::Midpoint || p.kind == SnapKind::Edge) {
    ImVec2 a, b;
    if (ToScreen(p.e0, a) && ToScreen(p.e1, b)) dl->AddLine(a, b, IM_COL32(230, 60, 140, 170), 3 * gS);
  }
  float r = 5.5f * gS;
  if (p.kind == SnapKind::Corner) {
    dl->AddRectFilled({s.x - r, s.y - r}, {s.x + r, s.y + r}, white);
    dl->AddRect({s.x - r, s.y - r}, {s.x + r, s.y + r}, col, 0, 0, 2.2f * gS);
  } else if (p.kind == SnapKind::Midpoint) {
    dl->AddTriangleFilled({s.x, s.y - r * 1.2f}, {s.x + r * 1.1f, s.y + r * 0.8f}, {s.x - r * 1.1f, s.y + r * 0.8f}, white);
    dl->AddTriangle({s.x, s.y - r * 1.2f}, {s.x + r * 1.1f, s.y + r * 0.8f}, {s.x - r * 1.1f, s.y + r * 0.8f}, col, 2.2f * gS);
  } else {
    dl->AddCircleFilled(s, r, white);
    dl->AddCircle(s, r, col, 0, 2.2f * gS);
  }
  if (label) {
    const char* t = SnapName(p.kind);
    ImVec2 ts = ImGui::CalcTextSize(t), a{s.x + 12 * gS, s.y + 10 * gS};
    dl->AddRectFilled({a.x - 5 * gS, a.y - 2 * gS}, {a.x + ts.x + 5 * gS, a.y + ts.y + 2 * gS}, IM_COL32(230, 60, 140, 230), 4 * gS);
    dl->AddText(a, white, t);
  }
}

// a measurement: a line from A to B with the length in mm
static void DrawMeasureLine(ImDrawList* dl, V3 A, V3 B, bool final) {
  ImVec2 sa, sb;
  if (!ToScreen(A, sa) || !ToScreen(B, sb)) return;
  ImU32 col = final ? IM_COL32(230, 60, 140, 255) : IM_COL32(230, 60, 140, 170);
  dl->AddLine(sa, sb, col, 2.2f * gS);
  dl->AddCircleFilled(sa, 3.5f * gS, col);
  dl->AddCircleFilled(sb, 3.5f * gS, col);
  char buf[32];
  snprintf(buf, sizeof buf, "%.2f mm", Len(B - A));
  ImVec2 ts = ImGui::CalcTextSize(buf), c{(sa.x + sb.x) / 2, (sa.y + sb.y) / 2};
  ImVec2 a{c.x - ts.x / 2 - 6 * gS, c.y - ts.y / 2 - 3 * gS};
  dl->AddRectFilled(a, {a.x + ts.x + 12 * gS, a.y + ts.y + 6 * gS}, IM_COL32(30, 40, 55, 230), 5 * gS);
  dl->AddText({c.x - ts.x / 2, c.y - ts.y / 2}, IM_COL32(255, 255, 255, 255), buf);
}

static void MeasureOverlay(ImDrawList* dl) {
  if (tool != Tool::Measure) {
    measureStage = 0;
    measurements.clear();
    return;
  }
  dl->PushClipRect({vpX, vpY}, {vpX + vpW, vpY + vpH}, true);
  for (auto& [a, b] : measurements) DrawMeasureLine(dl, a, b, true);
  if (measureStage == 1 && measHover.kind != SnapKind::None) DrawMeasureLine(dl, measA.p, measHover.p, false);
  if (measureStage == 1) DrawSnapMarker(dl, measA, false);
  DrawSnapMarker(dl, measHover, true);
  dl->PopClipRect();
}

// ------------------------------------------------------------------ ruler
// The ruler has X, Y and Z axes from its origin. Drag the origin dot to move it (it snaps to corners,
// edges and faces, or slides along its own height); drag the blue arrow to raise or lower it.
static int rulerDrag = 0;  // 1 moving the origin, 2 raising / lowering
static int rulerHot = 0;
static V3 rulerDragO0;
static MeasurePt rulerSnapPt;

static float RulerLen() { return std::max(planeW, planeD) * 0.6f; }
static float RulerLenZ() {
  std::vector<Object*> all;
  for (auto& o : objs)
    if (!o.hidden) all.push_back(&o);
  V3 mn, mx;
  float top = BoundsIn(all, rulerInv, mn, mx) ? mx.z : 0;
  return std::max(50.f, std::ceil((top + 10) / 10) * 10);
}
static void SetRulerOrigin(V3 p) {
  rulerF.m[12] = p.x, rulerF.m[13] = p.y, rulerF.m[14] = p.z;
  rulerInv = rulerF.Inverse();
}
// screen positions of the origin grip and the raise / lower grip
static bool RulerGrips(ImVec2& o, ImVec2& z) {
  if (!rulerOn || !ToScreen(rulerF.Col(3), o)) return false;
  ImVec2 up;
  if (!ToScreen(rulerF.Point({0, 0, 10}), up)) return false;
  float dx = up.x - o.x, dy = up.y - o.y, l = sqrtf(dx * dx + dy * dy);
  if (l < 1e-3f) dx = 0, dy = -1, l = 1;
  z = {o.x + dx / l * 34 * gS, o.y + dy / l * 34 * gS};
  return true;
}
static int HitRulerGrip(ImVec2 m) {
  ImVec2 o, z;
  if (!RulerGrips(o, z)) return 0;
  auto d2 = [&](ImVec2 a) { return (a.x - m.x) * (a.x - m.x) + (a.y - m.y) * (a.y - m.y); };
  float r = 10 * gS;
  if (d2(z) < r * r) return 2;
  if (d2(o) < r * r) return 1;
  return 0;
}
static void StartRulerDrag(int which, ImVec2 m) {
  drag = Drag::Ruler;
  rulerDrag = which;
  rulerDragO0 = rulerF.Col(3);
  V3 ro, rd;
  MouseRay(m, ro, rd);
  V3 u = Norm(rulerF.Col(2)), n = Norm(Cross(u, Cross(rd, u)));
  if (!RayPlane(ro, rd, n, rulerDragO0, dragHit0)) dragHit0 = rulerDragO0;
}
static void UpdateRulerDrag(ImVec2 m) {
  V3 ro, rd, hit;
  MouseRay(m, ro, rd);
  V3 u = Norm(rulerF.Col(2));
  if (rulerDrag == 2) {
    V3 n = Norm(Cross(u, Cross(rd, u)));
    if (!RayPlane(ro, rd, n, dragHit0, hit)) return;
    SetRulerOrigin(rulerDragO0 + u * Snap(Dot(hit - dragHit0, u)));
    return;
  }
  rulerSnapPt = MeasureSnap(m);
  if (rulerSnapPt.kind != SnapKind::None && rulerSnapPt.kind != SnapKind::Workplane) {
    SetRulerOrigin(rulerSnapPt.p);
    return;
  }
  rulerSnapPt = {};
  // slide at the current height, snapped to the grid
  if (!RayPlane(ro, rd, u, rulerF.Col(3), hit)) return;
  V3 l = wpInv.Point(hit);
  l.x = Snap(l.x), l.y = Snap(l.y);
  SetRulerOrigin(wp.Point(l));
}

// numbers along one ruler axis, thinned so they don't overlap
static void RulerAxisLabels(ImDrawList* dl, int ax, float L) {
  V3 dir = Norm(rulerF.Col(ax)), o = rulerF.Col(3);
  V3 side = ax == 2 ? -Norm(rulerF.Col(0)) : -Norm(rulerF.Col(1 - ax));
  ImVec2 a, b;
  if (!ToScreen(o, a) || !ToScreen(o + dir * 10.f, b)) return;
  float px10 = sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
  float need = ImGui::CalcTextSize("000").x + 4 * gS;
  int step = px10 >= need ? 10 : px10 * 2 >= need ? 20 : px10 * 5 >= need ? 50 : 100;
  ImU32 col = IM_COL32(30, 35, 45, 255);
  for (int t = step; t <= (int)L; t += step) {
    ImVec2 p;
    if (!ToScreen(o + dir * (float)t + side * 5.f, p)) continue;
    char buf[16];
    snprintf(buf, sizeof buf, "%d", t);
    ImVec2 ts = ImGui::CalcTextSize(buf);
    dl->AddText({p.x - ts.x / 2, p.y - ts.y / 2}, col, buf);
  }
  ImVec2 e;
  const char* names[] = {"X", "Y", "Z"};
  if (ToScreen(o + dir * (L + 6.f), e)) {
    ImVec2 ts = ImGui::CalcTextSize(names[ax]);
    ImU32 axc[] = {IM_COL32(210, 50, 50, 255), IM_COL32(40, 150, 60, 255), IM_COL32(30, 100, 220, 255)};
    dl->AddText({e.x - ts.x / 2, e.y - ts.y / 2}, axc[ax], names[ax]);
  }
}

static void RulerOverlay(ImDrawList* dl) {
  if (!rulerOn) return;
  ImVec2 o, zg;
  if (!RulerGrips(o, zg)) return;
  dl->PushClipRect({vpX, vpY}, {vpX + vpW, vpY + vpH}, true);
  for (int ax = 0; ax < 3; ax++) RulerAxisLabels(dl, ax, ax == 2 ? RulerLenZ() : RulerLen());
  // grips: origin dot (move) and blue arrow (raise / lower)
  bool hotO = rulerHot == 1 || rulerDrag == 1, hotZ = rulerHot == 2 || rulerDrag == 2;
  dl->AddCircleFilled(o, (hotO ? 7.5f : 6.f) * gS, IM_COL32(255, 255, 255, 255));
  dl->AddCircle(o, (hotO ? 7.5f : 6.f) * gS, IM_COL32(40, 45, 55, 255), 0, 2.2f * gS);
  dl->AddCircleFilled(o, 2.5f * gS, IM_COL32(40, 45, 55, 255));
  {
    float dx = zg.x - o.x, dy = zg.y - o.y, l = sqrtf(dx * dx + dy * dy);
    ImVec2 u{dx / l, dy / l}, pr{-u.y, u.x};
    float r = (hotZ ? 9.f : 7.5f) * gS;
    ImVec2 tip{zg.x + u.x * r, zg.y + u.y * r}, b1{zg.x - u.x * r * 0.6f + pr.x * r * 0.8f, zg.y - u.y * r * 0.6f + pr.y * r * 0.8f},
        b2{zg.x - u.x * r * 0.6f - pr.x * r * 0.8f, zg.y - u.y * r * 0.6f - pr.y * r * 0.8f};
    dl->AddTriangleFilled(tip, b1, b2, hotZ ? IM_COL32(60, 140, 255, 255) : IM_COL32(30, 100, 220, 255));
  }
  if (drag == Drag::Ruler && rulerDrag == 1) DrawSnapMarker(dl, rulerSnapPt, true);
  dl->PopClipRect();
  bool editable = drag == Drag::None;
  // ruler height above the workplane
  float h = Dot(rulerF.Col(3) - WpOrigin(), WpNormal());
  if (NumberLabel(8, {o.x - 52 * gS, o.y}, h, editable, "Z ")) SetRulerOrigin(rulerF.Col(3) + WpNormal() * ((float)atof(editBuf) - h));
  // close button under the origin
  ImGui::SetCursorScreenPos({o.x - 10 * gS, o.y + 12 * gS});
  ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(40, 45, 55, 220));
  ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
  if (ImGui::SmallButton("x##ruler")) rulerOn = false;
  if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove ruler");
  ImGui::PopStyleColor(2);

  auto s = Selected();
  V3 mn, mx;
  if (s.empty() || !BoundsIn(s, rulerInv, mn, mx)) return;
  editable = !AnyLocked() && drag == Drag::None;
  ImVec2 at;
  // X distance: from the ruler's Y axis to the shape's near side
  if (fabsf(mn.x) > 0.01f &&
      DimLine(dl, rulerF.Point({0, mn.y, 0}), rulerF.Point({mn.x, mn.y, 0}), rulerF.Point({mn.x / 2, mn.y + 1000, 0}), at)) {
    if (NumberLabel(4, at, mn.x, editable) && CheckUnlocked()) {
      V3 d = Norm(rulerF.Col(0)) * ((float)atof(editBuf) - mn.x);
      for (auto* p : s) p->pos += d;
      Commit();
    }
  }
  if (fabsf(mn.y) > 0.01f &&
      DimLine(dl, rulerF.Point({mn.x, 0, 0}), rulerF.Point({mn.x, mn.y, 0}), rulerF.Point({mn.x + 1000, mn.y / 2, 0}), at)) {
    if (NumberLabel(5, at, mn.y, editable) && CheckUnlocked()) {
      V3 d = Norm(rulerF.Col(1)) * ((float)atof(editBuf) - mn.y);
      for (auto* p : s) p->pos += d;
      Commit();
    }
  }
  // Z distances from the ruler's height: to the shape's bottom and to its top
  V3 zDir = Norm(rulerF.Col(2));
  if (fabsf(mn.z) > 0.01f &&
      DimLine(dl, rulerF.Point({mx.x, mn.y, 0}), rulerF.Point({mx.x, mn.y, mn.z}), rulerF.Point({mx.x + 1000, mn.y - 1000, mn.z / 2}), at)) {
    if (NumberLabel(6, at, mn.z, editable, "Z ") && CheckUnlocked()) {
      V3 d = zDir * ((float)atof(editBuf) - mn.z);
      for (auto* p : s) p->pos += d;
      Commit();
    }
  }
  if (fabsf(mx.z) > 0.01f &&
      DimLine(dl, rulerF.Point({mn.x, mx.y, 0}), rulerF.Point({mn.x, mx.y, mx.z}), rulerF.Point({mn.x - 1000, mx.y + 1000, mx.z / 2}), at)) {
    if (NumberLabel(7, at, mx.z, editable, "top ") && CheckUnlocked()) {
      V3 d = zDir * ((float)atof(editBuf) - mx.z);
      for (auto* p : s) p->pos += d;
      Commit();
    }
  }
}

static void RulerScene() {
  if (!rulerOn) return;
  std::vector<V3> pts;
  V3 o = rulerF.Col(3);
  for (int ax = 0; ax < 3; ax++) {
    float L = ax == 2 ? RulerLenZ() : RulerLen();
    V3 dir = Norm(rulerF.Col(ax));
    V3 side = ax == 2 ? -Norm(rulerF.Col(0)) : -Norm(rulerF.Col(1 - ax));
    pts.push_back(o);
    pts.push_back(o + dir * L);
    for (int t = 1; t <= (int)L; t++) {  // ticks every mm, longer every 5 and 10
      float len = t % 10 == 0 ? 3.0f : t % 5 == 0 ? 1.8f : 0.9f;
      pts.push_back(o + dir * (float)t);
      pts.push_back(o + dir * (float)t + side * len);
    }
  }
  float col[4] = {0.15f, 0.18f, 0.25f, 0.9f};
  R.DrawLines(pts, gVP, col, false);
}

// ------------------------------------------------------------------ notes
static void NotesOverlay(ImDrawList* dl) {
  if (!showNotes) return;
  for (int i = 0; i < (int)notes.size(); i++) {
    ImVec2 p;
    if (!ToScreen(notes[i].pos, p)) continue;
    ImVec2 box{p.x + 24 * gS, p.y - 46 * gS};
    dl->AddLine(p, {box.x, box.y + 10 * gS}, IM_COL32(120, 100, 20, 255), 1.5f);
    dl->AddCircleFilled(p, 4 * gS, IM_COL32(120, 100, 20, 255));
    ImGui::PushID(i + 5000);
    ImGui::SetCursorScreenPos(box);
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(255, 236, 150, 245));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(255, 228, 120, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(250, 215, 90, 255));
    std::string t = notes[i].text.empty() ? "(empty note)" : notes[i].text;
    if (t.size() > 140) t = t.substr(0, 137) + "...";
    if (ImGui::Button(t.c_str())) {
      editNote = i;
      ImGui::OpenPopup("note_edit");
    }
    ImGui::PopStyleColor(3);
    ImGui::PopID();
  }
  if (editNote >= 0 && editNote < (int)notes.size()) {
    if (ImGui::BeginPopup("note_edit") || (ImGui::OpenPopup("note_edit"), ImGui::BeginPopup("note_edit"))) {
      static char buf[1024];
      static int loaded = -1;
      if (loaded != editNote) {
        strncpy_s(buf, notes[editNote].text.c_str(), _TRUNCATE);
        loaded = editNote;
        ImGui::SetKeyboardFocusHere();
      }
      ImGui::TextUnformatted("Note");
      if (ImGui::InputTextMultiline("##note", buf, sizeof buf, {280 * gS, 90 * gS})) {
        notes[editNote].text = buf;
        MarkDirty();
      }
      if (ImGui::Button("Done")) {
        ImGui::CloseCurrentPopup();
        editNote = -1, loaded = -1;
      }
      ImGui::SameLine();
      if (ImGui::Button("Delete note")) {
        notes.erase(notes.begin() + editNote);
        MarkDirty();
        ImGui::CloseCurrentPopup();
        editNote = -1, loaded = -1;
      }
      ImGui::EndPopup();
    } else {
      editNote = -1;
    }
  }
}

// ------------------------------------------------------------------ align dots
struct AlignDot {
  ImVec2 p, base;
  int axis, mode;
};
static std::vector<AlignDot> alignDots;

static void ComputeAlignDots() {
  alignDots.clear();
  if (!alignMode) return;
  auto s = Selected();
  if (s.size() < 2) {
    alignMode = false;
    return;
  }
  V3 lo, hi;
  if (!BoundsIn(s, wpInv, lo, hi)) return;
  V3 sz = hi - lo;
  float off = std::max(6.0f, 0.12f * std::max(sz.x, sz.y));
  V3 eye = wpInv.Point(cam.Eye());
  float yS = eye.y < (lo.y + hi.y) / 2 ? lo.y - off : hi.y + off;  // X dots on the near side
  float xS = eye.x < (lo.x + hi.x) / 2 ? lo.x - off : hi.x + off;  // Y dots on the near side
  float xZ = xS, yZ = yS;                                           // Z dots at the near corner
  for (int m = 0; m < 3; m++) {
    float t = m == 0 ? 0.f : m == 1 ? 0.5f : 1.f;
    V3 pts[3] = {{lo.x + sz.x * t, yS, lo.z}, {xS, lo.y + sz.y * t, lo.z}, {xZ, yZ, lo.z + sz.z * t}};
    V3 bases[3] = {{lo.x + sz.x * t, yS > lo.y ? hi.y : lo.y, lo.z},
                   {xS > lo.x ? hi.x : lo.x, lo.y + sz.y * t, lo.z},
                   {xZ > lo.x ? hi.x : lo.x, yZ > lo.y ? hi.y : lo.y, lo.z + sz.z * t}};
    for (int a = 0; a < 3; a++) {
      if (a == 2 && sz.z < 0.01f) continue;
      AlignDot d;
      d.axis = a, d.mode = m;
      if (ToScreen(wp.Point(pts[a]), d.p) && ToScreen(wp.Point(bases[a]), d.base)) alignDots.push_back(d);
    }
  }
}

static int HitAlignDot(ImVec2 m) {
  for (int i = 0; i < (int)alignDots.size(); i++) {
    float dx = m.x - alignDots[i].p.x, dy = m.y - alignDots[i].p.y;
    if (dx * dx + dy * dy < 81 * gS * gS) return alignDots[i].axis * 3 + alignDots[i].mode;
  }
  return -1;
}

static void DrawAlignDots(ImDrawList* dl) {
  if (!alignMode) return;
  ImU32 dark = IM_COL32(35, 40, 48, 255), hot = IM_COL32(230, 50, 40, 255);
  for (auto& d : alignDots) {
    bool h = alignHot == d.axis * 3 + d.mode;
    dl->AddLine(d.base, d.p, IM_COL32(35, 40, 48, 160), 1);
    dl->AddCircleFilled(d.p, (h ? 7.f : 6.f) * gS, h ? hot : dark);
  }
}

// ------------------------------------------------------------------ viewport interaction
// Label by the cursor while dragging: which mode is active and how to switch.
static void DragModeHint(ImVec2 m, bool snapping, bool touching) {
  const char* t = snapping ? (touching ? "Snapped to surface" : "Snap to surface") : "Overlap";
  ImDrawList* dl = ImGui::GetForegroundDrawList();
  ImVec2 ts = ImGui::CalcTextSize(t);
  ImVec2 a{m.x + 18 * gS, m.y + 18 * gS};
  ImU32 bg = snapping ? IM_COL32(20, 110, 230, 230) : IM_COL32(60, 65, 75, 230);
  dl->AddRectFilled({a.x - 6 * gS, a.y - 3 * gS}, {a.x + ts.x + 6 * gS, a.y + ts.y + 3 * gS}, bg, 5 * gS);
  dl->AddText(a, IM_COL32(255, 255, 255, 255), t);
}

static void ViewportInput(bool hovered) {
  ImGuiIO& io = ImGui::GetIO();
  ImVec2 m = io.MousePos;
  // Snap or overlap is chosen with the switch at the top of the right panel (or C).
  bool snapNow = cruiseOn;

  if (placing) {
    V3 hit, n, w;
    bool ok = false;
    bool touching = false;
    if (snapNow && Pick(m, &hit, &n) >= 0 && n.z > 0.5f) {
      w = {Snap(hit.x), Snap(hit.y), hit.z};
      ok = touching = true;
    } else {
      ok = WorkplanePoint(m, w);
    }
    if (ok) {
      placingObj = placingBase;
      PlaceItemAt(placingObj, w);
    }
    bool inside = m.x >= vpX && m.x < vpX + vpW && m.y >= vpY && m.y < vpY + vpH;
    if (inside) DragModeHint(m, snapNow, touching);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) placing = false;
    if (!io.MouseDown[0]) {
      if (inside && ok) AddObject(placingObj);
      placing = false;
    }
    return;
  }

  bool gizmoBusy = editMode != EditMode::Handles && (ImGuizmo::IsUsing() || ImGuizmo::IsOver());
  measHover = (tool == Tool::Measure && hovered && drag == Drag::None) ? MeasureSnap(m) : MeasurePt{};
  sketchHoverOk = tool == Tool::Sketch && hovered &&
                  SketchLocal(m, sketchMode != SketchMode::Freehand && snapOn, sketchHover);
  rulerHot = (hovered && drag == Drag::None && tool == Tool::Select) ? HitRulerGrip(m) : 0;
  hotHandle = (hovered && drag == Drag::None && !rulerHot) ? HitHandle(m) : -1;
  if (rulerHot) ImGui::SetMouseCursor(rulerHot == 2 ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeAll);
  alignHot = (hovered && drag == Drag::None && alignMode) ? HitAlignDot(m) : -1;
  if (hotHandle >= 0) ImGui::SetMouseCursor(hotHandle >= H_RZ ? ImGuiMouseCursor_Hand : ImGuiMouseCursor_ResizeAll);
  if (alignHot >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

  if (hovered && !gizmoBusy && drag == Drag::None) {
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
      dragStartMouse = m;
      dragMoved = false;
      editDim = -1;
      V3 hit, n;
      if (tool == Tool::Measure) {
        MeasureClick(m);
        return;
      }
      if (tool == Tool::Sketch) {
        if (sketchMode == SketchMode::Freehand) {
          P2 p;
          if (SketchLocal(m, false, p)) sketchPts = {p}, drag = Drag::Sketch;
        } else {
          SketchClick(m, ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left));
        }
        return;
      }
      if (tool != Tool::Select) {
        int idx = Pick(m, &hit, &n);
        if (tool == Tool::Workplane) {
          if (idx >= 0) {
            SetWorkplane(FrameFromNormal(n, hit), true);
            Toast("Workplane placed. Click Workplane, then empty space, to reset.", 3);
          } else {
            SetWorkplane(M4(), false);
            Toast("Workplane reset", 1.5);
          }
        } else if (tool == Tool::Ruler) {
          V3 p;
          if (idx >= 0) p = hit;
          else if (!WorkplanePoint(m, p)) p = WpOrigin();
          M4 f = wp;
          f.m[12] = p.x, f.m[13] = p.y, f.m[14] = p.z;
          rulerF = f;
          rulerInv = f.Inverse();
          rulerOn = true;
        } else if (tool == Tool::Note) {
          V3 p;
          if (idx >= 0) p = hit;
          else if (!WorkplanePoint(m, p, false)) p = WpOrigin();
          notes.push_back({p, ""});
          editNote = (int)notes.size() - 1;
          MarkDirty();
        }
        tool = Tool::Select;
        return;
      }
      if (rulerHot) {
        StartRulerDrag(rulerHot, m);
        return;
      }
      if (alignMode && alignHot >= 0) {
        Align(alignHot / 3, alignHot % 3);
        return;
      }
      if (hotHandle >= 0) {
        StartHandleDrag(hotHandle, m);
        return;
      }
      int idx = Pick(m, &hit, &n);
      if (idx >= 0) {
        uint64_t id = objs[idx].id;
        if (alignMode && IsSel(id)) {  // choose the shape the others align to
          alignAnchor = alignAnchor == id ? 0 : id;
          return;
        }
        if (io.KeyShift || io.KeyCtrl) {
          if (IsSel(id)) sel.erase(std::find(sel.begin(), sel.end(), id));
          else sel.push_back(id);
        } else if (!IsSel(id)) {
          SelectOnly(id);
          alignMode = false;
        }
        if (IsSel(id) && !AnyLocked()) {
          if (io.KeyAlt) {  // Alt-drag copies
            std::vector<Object> copies;
            for (auto* o : Selected()) {
              copies.push_back(*o);
              ReassignIds(copies.back());
            }
            sel.clear();
            for (auto& c : copies) {
              sel.push_back(c.id);
              objs.push_back(std::move(c));
            }
          }
          drag = Drag::Move;
          dragStartPt = hit;
          dragOrig.clear();
          for (auto* o : Selected()) dragOrig.push_back({o->id, o->Matrix()});
          V3 mn, mx;
          auto s = Selected();
          dragZ0 = BoundsIn(s, M4(), mn, mx) ? mn.z : 0;
          dragMn0 = mn, dragMx0 = mx;
          cruiseFace = -1;
        }
      } else {
        if (!io.KeyShift && !io.KeyCtrl) sel.clear(), alignMode = false;
        drag = Drag::Marquee;
      }
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
      drag = io.KeyShift ? Drag::Pan : Drag::Orbit;
      dragStartMouse = m;
    } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
      drag = Drag::Pan;
      dragStartMouse = m;
    }
    if (io.MouseWheel != 0) {
      V3 ro, rd, before;
      MouseRay(m, ro, rd);
      bool hitPlane = RayPlane(ro, rd, {0, 0, 1}, {0, 0, cam.target.z}, before);
      float f = powf(0.85f, io.MouseWheel);
      float nd = std::clamp(cam.dist * f, 5.0f, 5000.0f);
      f = nd / cam.dist;
      cam.dist = nd;
      if (hitPlane) cam.target = before + (cam.target - before) * f;
    }
  }

  ImVec2 dlt = io.MouseDelta;
  switch (drag) {
    case Drag::Orbit:
      cam.yaw -= dlt.x * 0.008f;
      cam.pitch = std::clamp(cam.pitch + dlt.y * 0.008f, -1.55f, 1.5707f);
      if (!io.MouseDown[1]) drag = Drag::None;
      break;
    case Drag::Pan: {
      float k = 2 * cam.dist * tanf(cam.fov / 2) / vpH;
      V3 fwd = Norm(cam.target - cam.Eye());
      V3 right = Norm(Cross(fwd, {0, 0, 1}));
      if (Len(right) < 0.5f) right = {cosf(cam.yaw + 1.5708f), sinf(cam.yaw + 1.5708f), 0};
      V3 up = Cross(right, fwd);
      cam.target += (right * -dlt.x + up * dlt.y) * k;
      if (!io.MouseDown[1] && !io.MouseDown[2]) drag = Drag::None;
      break;
    }
    case Drag::Move: {
      V3 ro, rd, p;
      MouseRay(m, ro, rd);
      if (fabsf(m.x - dragStartMouse.x) + fabsf(m.y - dragStartMouse.y) > 3) dragMoved = true;
      if (dragMoved && RayPlane(ro, rd, WpNormal(), dragStartPt, p)) {
        V3 dl = wpInv.Dir(p - dragStartPt);
        dl.x = Snap(dl.x), dl.y = Snap(dl.y), dl.z = 0;
        V3 d = wp.Dir(dl);
        cruiseFace = -1;
        if (snapNow) {  // snap against the top or side of the shape under the mouse
          V3 hit, n;
          if (Pick(m, &hit, &n, true) >= 0) {
            V3 c0 = (dragMn0 + dragMx0) * 0.5f, half = (dragMx0 - dragMn0) * 0.5f;
            V3 grab = dragStartPt - c0;
            int ax = 0;
            for (int k = 1; k < 3; k++)
              if (fabsf(n[k]) > fabsf(n[ax])) ax = k;
            V3 nd;
            for (int k = 0; k < 3; k++) nd[k] = (k == ax) ? 0 : Snap(hit[k] - grab[k] - c0[k]);
            // the face axis: the selection's box touches the surface
            nd[ax] = hit[ax] + (n[ax] > 0 ? half[ax] : -half[ax]) - c0[ax];
            if (dragMn0.z + nd.z < 0) nd.z = -dragMn0.z;  // never below the workplane
            d = nd;
            cruiseFace = ax;
          }
        }
        for (auto& [id, m0] : dragOrig)
          if (Object* o = Find(id)) o->SetMatrix(M4::Translate(d) * m0);
        DragModeHint(m, snapNow, cruiseFace >= 0);
      }
      if (!io.MouseDown[0]) {
        drag = Drag::None;
        if (dragMoved || io.KeyAlt) Commit();
      }
      break;
    }
    case Drag::Sketch: {
      P2 p;
      if (SketchLocal(m, false, p) && Dist2(p, sketchPts.back()) > 0.25f) sketchPts.push_back(p);
      if (!io.MouseDown[0]) {
        drag = Drag::None;
        if (sketchPts.size() < 3) {
          sketchPts.clear();
          break;
        }
        float len = 0;
        for (size_t i = 0; i + 1 < sketchPts.size(); i++) len += Dist2(sketchPts[i], sketchPts[i + 1]);
        ImVec2 a, b;
        bool closeEnds = SketchScreen(sketchPts.front(), a) && SketchScreen(sketchPts.back(), b) &&
                    std::hypot(a.x - b.x, a.y - b.y) < 20 * gS;
        FinishSketch(closeEnds || Dist2(sketchPts.front(), sketchPts.back()) < std::max(1.f, len * 0.04f));
      }
      break;
    }
    case Drag::Ruler:
      UpdateRulerDrag(m);
      if (!io.MouseDown[0]) drag = Drag::None, rulerDrag = 0;
      break;
    case Drag::Handle:
      UpdateHandleDrag(m);
      if (!io.MouseDown[0]) {
        drag = Drag::None;
        dragHandle = -1;
        if (dragMoved) Commit();
      }
      break;
    case Drag::Marquee: {
      if (!io.MouseDown[0]) {
        drag = Drag::None;
        ImVec2 a = dragStartMouse;
        if (fabsf(m.x - a.x) > 4 || fabsf(m.y - a.y) > 4) {
          float x0 = std::min(a.x, m.x), x1 = std::max(a.x, m.x), y0 = std::min(a.y, m.y), y1 = std::max(a.y, m.y);
          for (auto& o : objs) {
            if (o.hidden) continue;
            V3 mn, mx;
            if (!WorldBounds(o, mn, mx)) continue;
            ImVec2 sc;
            if (!ToScreen((mn + mx) * 0.5f, sc)) continue;
            if (sc.x >= x0 && sc.x <= x1 && sc.y >= y0 && sc.y <= y1 && !IsSel(o.id)) sel.push_back(o.id);
          }
        }
      } else {
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        dl->AddRectFilled(dragStartMouse, m, IM_COL32(60, 140, 240, 40));
        dl->AddRect(dragStartMouse, m, IM_COL32(60, 140, 240, 200));
      }
      break;
    }
    default:
      break;
  }
}

static void Shortcuts() {
  ImGuiIO& io = ImGui::GetIO();
  if (io.WantTextInput) return;
  bool c = io.KeyCtrl, sh = io.KeyShift;
  auto P = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, false); };
  if (tool == Tool::Sketch && !c) {
    if (P(ImGuiKey_Escape)) {
      if (sketchPts.empty() || drag == Drag::Sketch) tool = Tool::Select;
      sketchPts.clear();
      drag = Drag::None;
      return;
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Backspace) || P(ImGuiKey_Delete)) {
      if (!sketchPts.empty() && drag != Drag::Sketch) sketchPts.pop_back();
      return;
    }
    if (P(ImGuiKey_Enter) || P(ImGuiKey_KeypadEnter)) {
      if (sketchPts.size() >= 3) FinishSketch(true);
      else if (sketchPts.size() == 2) FinishSketch(false);
      return;
    }
  }
  auto Prep = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
  if (c) {
    if (P(ImGuiKey_Z)) sh ? Redo() : Undo();
    if (P(ImGuiKey_Y)) Redo();
    if (P(ImGuiKey_C)) CopySelected();
    if (P(ImGuiKey_X)) CopySelected(), DeleteSelected();
    if (P(ImGuiKey_V)) Paste();
    if (P(ImGuiKey_D)) Duplicate();
    if (P(ImGuiKey_A)) {
      sel.clear();
      for (auto& o : objs)
        if (!o.hidden) sel.push_back(o.id);
    }
    if (P(ImGuiKey_G)) sh ? UngroupSelected() : GroupSelected(false);
    if (P(ImGuiKey_H)) sh ? ShowAll() : HideSelected();
    if (P(ImGuiKey_L)) ToggleLock();
    if (P(ImGuiKey_S)) Save(sh);
    if (P(ImGuiKey_O)) OpenDesign();
    if (P(ImGuiKey_N)) NewDesign();
    if (P(ImGuiKey_E)) ExportFile(false);
    if (P(ImGuiKey_I)) ImportMeshFile();
  } else {
    if (P(ImGuiKey_Delete) || P(ImGuiKey_Backspace)) DeleteSelected();
    if (P(ImGuiKey_Escape)) {
      if (tool == Tool::Measure && measureStage == 1) measureStage = 0;
      else if (tool != Tool::Select) tool = Tool::Select;
      else if (alignMode) alignMode = false;
      else sel.clear();
    }
    if (P(ImGuiKey_R)) SetTool(Tool::Ruler);
    if (P(ImGuiKey_N)) SetTool(Tool::Note);
    if (P(ImGuiKey_T)) SetTool(Tool::Measure);
    if (P(ImGuiKey_C)) {
      cruiseOn = !cruiseOn;
      Toast(cruiseOn ? "Snap to surface" : "Overlap", 1.2);
    }
    if (P(ImGuiKey_L)) ToggleAlign();
    if (P(ImGuiKey_M) && !sel.empty()) ImGui::OpenPopup("mirrorkey");
    if (P(ImGuiKey_H) && !sel.empty()) {
      bool anySolid = false;
      for (auto* o : Selected()) anySolid |= !o->hole;
      SetHole(anySolid);
    }
    if (P(ImGuiKey_D) && !sel.empty()) DropToPlane();
    if (P(ImGuiKey_F)) FitView(sel.empty());
    if (P(ImGuiKey_O)) cam.ortho = !cam.ortho;
    if (P(ImGuiKey_Home)) SetView(-1.15f, 0.62f);
    if (P(ImGuiKey_Keypad7)) SetView(-1.5708f, 1.5707f);
    if (P(ImGuiKey_Keypad1)) SetView(-1.5708f, 0.0f);
    if (P(ImGuiKey_Keypad3)) SetView(0.0f, 0.0f);
  }
  if (ImGui::BeginPopup("mirrorkey")) {
    if (ImGui::MenuItem("Left / right (X)")) Mirror(0);
    if (ImGui::MenuItem("Front / back (Y)")) Mirror(1);
    if (ImGui::MenuItem("Up / down (Z)")) Mirror(2);
    ImGui::EndPopup();
  }
  if (!sel.empty()) {
    float step = (snapOn ? snapStep : 1.0f) * (sh ? 10.f : 1.f);
    V3 fwd{-cosf(cam.yaw), -sinf(cam.yaw), 0};
    V3 f = fabsf(fwd.x) > fabsf(fwd.y) ? V3{fwd.x > 0 ? 1.f : -1.f, 0, 0} : V3{0, fwd.y > 0 ? 1.f : -1.f, 0};
    V3 r{f.y, -f.x, 0};
    if (c) {
      if (Prep(ImGuiKey_UpArrow)) Nudge({0, 0, step});
      if (Prep(ImGuiKey_DownArrow)) Nudge({0, 0, -step});
    } else {
      if (Prep(ImGuiKey_UpArrow)) Nudge(f * step);
      if (Prep(ImGuiKey_DownArrow)) Nudge(f * -step);
      if (Prep(ImGuiKey_RightArrow)) Nudge(r * step);
      if (Prep(ImGuiKey_LeftArrow)) Nudge(r * -step);
    }
    if (Prep(ImGuiKey_PageUp)) Nudge({0, 0, step});
    if (Prep(ImGuiKey_PageDown)) Nudge({0, 0, -step});
  }
}

static void Gizmo() {
  auto s = Selected();
  if (editMode == EditMode::Handles || s.empty() || placing || drag == Drag::Move || AnyLocked() || alignMode) {
    gizmoWasUsing = false;
    return;
  }
  ImGuizmo::OPERATION op = editMode == EditMode::Move     ? ImGuizmo::TRANSLATE
                           : editMode == EditMode::Rotate ? ImGuizmo::ROTATE
                                                          : ImGuizmo::SCALE;
  ImGuizmo::SetOrthographic(cam.ortho);
  ImGuizmo::SetDrawlist();
  ImGuizmo::SetRect(vpX, vpY, vpW, vpH);
  float snapT[3] = {snapStep, snapStep, snapStep};
  float snapR[3] = {15, 15, 15};
  const float* snap = nullptr;
  if (snapOn && !ImGui::GetIO().KeyAlt) {
    if (op == ImGuizmo::TRANSLATE) snap = snapT;
    if (op == ImGuizmo::ROTATE) snap = snapR;
  }
  ImGuizmo::MODE mode = op == ImGuizmo::TRANSLATE ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
  bool using_ = false;
  if (s.size() == 1) {
    Object& o = *s[0];
    M4 m = o.Matrix();
    if (ImGuizmo::Manipulate(gView.m, gProj.m, op, mode, m.m, nullptr, snap)) o.SetMatrix(m);
    using_ = ImGuizmo::IsUsing();
  } else {
    if (!gizmoWasUsing) {
      V3 mn, mx;
      SelectionBounds(mn, mx);
      pivot = M4::Translate({(mn.x + mx.x) / 2, (mn.y + mx.y) / 2, (mn.z + mx.z) / 2});
      pivotStart = pivot;
      pivotOrig.clear();
      for (auto* o : s) pivotOrig.push_back({o->id, o->Matrix()});
    }
    if (ImGuizmo::Manipulate(gView.m, gProj.m, op, op == ImGuizmo::TRANSLATE ? ImGuizmo::WORLD : ImGuizmo::LOCAL,
                             pivot.m, nullptr, snap)) {
      M4 d = pivot * pivotStart.Inverse();
      for (auto& [id, m0] : pivotOrig)
        if (Object* o = Find(id)) o->SetMatrix(d * m0);
    }
    using_ = ImGuizmo::IsUsing();
  }
  if (gizmoWasUsing && !using_) Commit();
  gizmoWasUsing = using_;
}

// mm markings along the front and left edges of the workplane, counted from the front-left corner
static void PlateMarks(ImDrawList* dl) {
  if (!showPlateMarks) return;
  dl->PushClipRect({vpX, vpY}, {vpX + vpW, vpY + vpH}, true);
  float x0 = -planeW / 2, y0 = -planeD / 2;
  ImU32 tickCol = IM_COL32(70, 90, 120, 220), textCol = IM_COL32(60, 75, 100, 255);
  // edge: start point, direction, outward direction, length
  struct E { V3 o, dir, out; float len; } edges[2] = {{{x0, y0, 0}, {1, 0, 0}, {0, -1, 0}, planeW},
                                                     {{x0, y0, 0}, {0, 1, 0}, {-1, 0, 0}, planeD}};
  for (auto& e : edges) {
    // pick a label step that keeps numbers apart on screen
    ImVec2 a, b;
    if (!ToScreen(e.o, a) || !ToScreen(e.o + e.dir * 10.f, b)) continue;
    float px10 = sqrtf((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
    float labelW = ImGui::CalcTextSize("000").x + 6 * gS;
    int step = px10 >= labelW ? 10 : px10 * 2 >= labelW ? 20 : px10 * 5 >= labelW ? 50 : 100;
    int tickStep = px10 >= 12 * gS ? 10 : step;
    for (int t = 0; t <= (int)(e.len + 0.01f); t += tickStep) {
      bool label = t % step == 0 || t == (int)e.len;
      V3 p = e.o + e.dir * (float)t;
      ImVec2 s0, s1, sl;
      if (!ToScreen(p, s0) || !ToScreen(p + e.out * (label ? 3.f : 1.5f), s1)) continue;
      dl->AddLine(s0, s1, tickCol, 1.2f * gS);
      if (!label || !ToScreen(p + e.out * 7.f, sl)) continue;
      char buf[16];
      snprintf(buf, sizeof buf, "%d", t);
      ImVec2 ts = ImGui::CalcTextSize(buf);
      dl->AddText({sl.x - ts.x / 2, sl.y - ts.y / 2}, textCol, buf);
    }
    // unit label past the far end
    ImVec2 su;
    if (ToScreen(e.o + e.dir * (e.len + 8.f) + e.out * 7.f, su)) {
      ImVec2 ts = ImGui::CalcTextSize("mm");
      dl->AddText({su.x - ts.x / 2, su.y - ts.y / 2}, textCol, "mm");
    }
  }
  dl->PopClipRect();
}

static void Overlays(ImDrawList* dl) {
  PlateMarks(dl);
  MeasureOverlay(dl);
  SketchOverlay(dl);
  if (objs.empty() && !placing) {
    const char* t = "Drag a shape from the left to start";
    ImVec2 ts = ImGui::CalcTextSize(t);
    dl->AddText({vpX + (vpW - ts.x) / 2, vpY + 24 * gS}, IM_COL32(90, 100, 120, 255), t);
  }
  if (ImGui::GetTime() < toastUntil && !toastText.empty()) {
    ImVec2 ts = ImGui::CalcTextSize(toastText.c_str());
    ImVec2 a{vpX + (vpW - ts.x) / 2 - 14 * gS, vpY + vpH - ts.y - 40 * gS};
    ImVec2 b{a.x + ts.x + 28 * gS, a.y + ts.y + 16 * gS};
    dl->AddRectFilled(a, b, IM_COL32(30, 40, 55, 230), 8 * gS);
    dl->AddText({a.x + 14 * gS, a.y + 8 * gS}, IM_COL32(255, 255, 255, 255), toastText.c_str());
  }
}

static void ViewButtons() {
  ImGui::SetCursorScreenPos({vpX + 10 * gS, vpY + 10 * gS});
  ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(255, 255, 255, 220));
  ImGui::BeginGroup();
  float bw = 64 * gS;
  if (ImGui::Button("Home", {bw, 0})) SetView(-1.15f, 0.62f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Home view (Home)");
  if (ImGui::Button("Fit", {bw, 0})) FitView(sel.empty());
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Fit to view (F)");
  if (ImGui::Button("Top", {bw, 0})) SetView(-1.5708f, 1.5707f);
  if (ImGui::Button("Front", {bw, 0})) SetView(-1.5708f, 0.0f);
  if (ImGui::Button("Right", {bw, 0})) SetView(0.0f, 0.0f);
  if (ImGui::Button("+", {bw / 2 - 2 * gS, 0})) cam.dist = std::max(5.0f, cam.dist * 0.8f);
  ImGui::SameLine(0, 4 * gS);
  if (ImGui::Button("-", {bw / 2 - 2 * gS, 0})) cam.dist = std::min(5000.0f, cam.dist * 1.25f);
  if (ImGui::Button(cam.ortho ? "Ortho" : "Persp", {bw, 0})) cam.ortho = !cam.ortho;
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("Toggle perspective / orthographic (O)");
  ImGui::EndGroup();
  ImGui::PopStyleColor();
}

// ------------------------------------------------------------------ updates and About
static void UpdateUi() {
  if (askUpdates) {
    ImGui::OpenPopup("Updates");
    askUpdates = false;
  }
  ImGui::SetNextWindowSize({440 * gS, 0});
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::BeginPopupModal("Updates", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) {
    if (fontBold) ImGui::PushFont(fontBold);
    ImGui::TextUnformatted("Check for updates automatically?");
    if (fontBold) ImGui::PopFont();
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted("When BlockSmith starts, it can ask GitHub whether a newer version is out, and show an "
                           "Update button if there is. Only that question is sent: nothing about you or your designs.");
    ImGui::PopTextWrapPos();
    ImGui::TextDisabled("You can change this any time under Help.");
    if (ImGui::TextLink("Privacy policy")) OpenUrl(BS_WEBSITE "privacy.html");
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(24, 120, 220, 255));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(40, 140, 240, 255));
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
    bool yes = ImGui::Button("Yes, check for updates", {200 * gS, 0});
    ImGui::PopStyleColor(3);
    ImGui::SameLine();
    bool no = ImGui::Button("No thanks", {110 * gS, 0});
    if (yes || no) {
      prefCheckUpdates = yes;
      prefUpdatesAsked = true;
      SavePrefs();
      if (yes) UpdateCheck();
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
  UpdState st = UpdateGetState();
  static UpdState last = UpdState::Idle;
  if (st != last) {
    if (updManual) {
      if (st == UpdState::UpToDate) Toast("You have the latest version (" BS_VERSION ")"), updManual = false;
      if (st == UpdState::Failed) Toast("Couldn't check for updates: " + UpdateGetError(), 5), updManual = false;
      if (st == UpdState::Available) updDialog = true, updManual = false;
    }
    if (st == UpdState::Ready) {
      // hand over to the installer: it waits for us to exit, installs, and starts the new version
      std::wstring exe = UpdateInstallerPath();
      std::wstring args = L"/update " + std::to_wstring(GetCurrentProcessId());
      if ((INT_PTR)ShellExecuteW(nullptr, L"open", exe.c_str(), args.c_str(), nullptr, SW_SHOWNORMAL) > 32) {
        dirty = false;  // changes were saved (or the user chose not to) before the download started
        PostMessageW(gHwnd, WM_APP + 1, 0, 0);
      } else {
        Toast("The update could not be started.", 5);
      }
    }
    last = st;
  }

  if (updDialog) ImGui::OpenPopup("Update BlockSmith");
  ImGui::SetNextWindowSize({460 * gS, 0});
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::BeginPopupModal("Update BlockSmith", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) {
    UpdInfo in = UpdateGetInfo();
    if (fontBold) ImGui::PushFont(fontBold);
    ImGui::Text("BlockSmith %s is available", in.version.c_str());
    if (fontBold) ImGui::PopFont();
    ImGui::TextDisabled("You have version %s.", BS_VERSION);
    ImGui::Spacing();
    if (!in.notes.empty()) {
      ImGui::BeginChild("##notes", {0, 170 * gS}, ImGuiChildFlags_Borders);
      ImGui::PushTextWrapPos(0);
      ImGui::TextUnformatted(in.notes.c_str());
      ImGui::PopTextWrapPos();
      ImGui::EndChild();
    }
    ImGui::Spacing();
    if (st == UpdState::Downloading || st == UpdState::Ready) {
      char b[64];
      snprintf(b, sizeof b, "Downloading... %d%%", (int)(UpdateProgress() * 100));
      ImGui::ProgressBar(UpdateProgress(), {-1, 0}, b);
      ImGui::TextDisabled("BlockSmith will close, update and open again.");
    } else {
      if (st == UpdState::DownloadFailed) ImGui::TextColored({0.8f, 0.2f, 0.1f, 1}, "Download failed: %s", UpdateGetError().c_str());
      ImGui::TextWrapped("BlockSmith will close, install the update and open again. Your design is kept.");
      ImGui::Spacing();
      ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(24, 120, 220, 255));
      ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(40, 140, 240, 255));
      ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
      bool go = ImGui::Button(st == UpdState::DownloadFailed ? "Try again" : "Install update", {140 * gS, 0});
      ImGui::PopStyleColor(3);
      if (go && MaybeSaveChanges()) UpdateDownload();
      ImGui::SameLine();
      if (ImGui::Button("Later", {80 * gS, 0})) updDialog = false, ImGui::CloseCurrentPopup();
      ImGui::SameLine();
      if (ImGui::Button("Skip this version")) {
        prefSkipVersion = in.version;
        SavePrefs();
        updDialog = false;
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if (ImGui::SmallButton("Details")) OpenUrl(in.page.c_str());
    }
    ImGui::EndPopup();
  }

  if (openAbout) ImGui::OpenPopup("About BlockSmith 3D"), openAbout = false;
  ImGui::SetNextWindowSize({480 * gS, 0});
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  bool aboutOpen = true;
  if (ImGui::BeginPopupModal("About BlockSmith 3D", &aboutOpen, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings)) {
    if (fontBold) ImGui::PushFont(fontBold);
    ImGui::Text("BlockSmith 3D  %s", BS_VERSION);
    if (fontBold) ImGui::PopFont();
    ImGui::TextWrapped("Simple, fast 3D design for 3D printing.");
    ImGui::TextDisabled("%s", BS_COPYRIGHT);
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0);
    ImGui::TextUnformatted("BlockSmith is free software: you can use it, share it and change it under the terms of "
                           "the GNU General Public License, version 3. It comes with ABSOLUTELY NO WARRANTY.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    if (HeartButton("Donate", "##aboutdonate", true)) OpenUrl(BS_DONATE_URL);
    ImGui::SameLine();
    if (ImGui::Button("Website")) OpenUrl(BS_WEBSITE);
    ImGui::SameLine();
    if (ImGui::Button("Source code")) OpenUrl(BS_GITHUB);
    ImGui::SameLine();
    if (ImGui::Button("License")) OpenUrl(BS_GITHUB "/blob/main/LICENSE");
    ImGui::Spacing();
    if (ImGui::CollapsingHeader("Open-source parts")) {
      ImGui::TextDisabled("BlockSmith is built with:");
      const char* libs[][3] = {{"Dear ImGui", "MIT", "https://github.com/ocornut/imgui"},
                               {"ImGuizmo", "MIT", "https://github.com/CedricGuillemet/ImGuizmo"},
                               {"Manifold", "Apache 2.0", "https://github.com/elalish/manifold"},
                               {"Clipper2", "Boost", "https://github.com/AngusJohnson/Clipper2"},
                               {"stb", "MIT / public domain", "https://github.com/nothings/stb"}};
      for (auto& l : libs) {
        ImGui::Bullet();
        ImGui::SameLine();
        if (ImGui::TextLink(l[0])) OpenUrl(l[2]);
        ImGui::SameLine();
        ImGui::TextDisabled("(%s)", l[1]);
      }
      if (ImGui::TextLink("Full license texts")) OpenUrl(BS_GITHUB "/blob/main/THIRD_PARTY_NOTICES.txt");
    }
    ImGui::Spacing();
    if (ImGui::Button("Close", {90 * gS, 0})) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
}

// ------------------------------------------------------------------ first-start tutorial
static int tutStep = -1;  // -1 = not showing
static bool tutOrbit, tutPan, tutZoom;
static size_t tutObjCount = 0;
static bool tutDidAdd, tutDidDraw, tutDidGroup, tutDidUngroup, tutDidSplit;
static uint64_t tutLastIds = 0;

static std::wstring TutorialMarker() {
  std::wstring ap = AutosavePath();
  size_t s = ap.find_last_of(L"\\/");
  return s == std::wstring::npos ? L"" : ap.substr(0, s) + L"\\tutorial_done";
}
static void StartTutorial() {
  tutStep = 0;
  tutOrbit = tutPan = tutZoom = false;
  tutDidAdd = tutDidDraw = tutDidGroup = tutDidUngroup = tutDidSplit = false;
  tutObjCount = objs.size();
}
static void EndTutorial() {
  tutStep = -1;
  std::wstring m = TutorialMarker();
  if (!m.empty()) WriteFileBytes(m, "done");
}

// a three-button mouse; `lit` = 0 left, 1 wheel, 2 right, -1 none
static void DrawMouse(ImDrawList* dl, ImVec2 o, float w, int lit) {
  float h = w * 1.5f, r = w * 0.45f;
  ImU32 body = IM_COL32(245, 247, 250, 255), line = IM_COL32(60, 70, 85, 255), hot = IM_COL32(232, 110, 40, 255);
  dl->AddRectFilled(o, {o.x + w, o.y + h}, body, r);
  float split = o.y + h * 0.42f, mid = o.x + w / 2;
  if (lit == 0) dl->AddRectFilled(o, {mid, split}, hot, r, ImDrawFlags_RoundCornersTopLeft);
  if (lit == 2) dl->AddRectFilled({mid, o.y}, {o.x + w, split}, hot, r, ImDrawFlags_RoundCornersTopRight);
  dl->AddRect(o, {o.x + w, o.y + h}, line, r, 0, 1.6f * gS);
  dl->AddLine({o.x, split}, {o.x + w, split}, line, 1.4f * gS);
  dl->AddLine({mid, o.y}, {mid, split}, line, 1.4f * gS);
  float ww = w * 0.16f, wh = h * 0.2f;
  ImVec2 a{mid - ww / 2, o.y + h * 0.1f};
  dl->AddRectFilled(a, {a.x + ww, a.y + wh}, lit == 1 ? hot : IM_COL32(150, 160, 175, 255), ww / 2);
  dl->AddRect(a, {a.x + ww, a.y + wh}, line, ww / 2, 0, 1.2f * gS);
}

static void TutCheck(bool done, const char* text) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  ImVec2 p = ImGui::GetCursorScreenPos();
  float r = 6 * gS, cy = p.y + ImGui::GetTextLineHeight() / 2;
  ImVec2 c{p.x + r, cy};
  if (done) {
    dl->AddCircleFilled(c, r, IM_COL32(40, 160, 80, 255));
    dl->AddLine({c.x - r * 0.45f, c.y}, {c.x - r * 0.1f, c.y + r * 0.4f}, IM_COL32(255, 255, 255, 255), 1.8f * gS);
    dl->AddLine({c.x - r * 0.1f, c.y + r * 0.4f}, {c.x + r * 0.5f, c.y - r * 0.4f}, IM_COL32(255, 255, 255, 255), 1.8f * gS);
  } else {
    dl->AddCircle(c, r, IM_COL32(150, 160, 175, 255), 0, 1.5f * gS);
  }
  ImGui::Dummy({r * 2 + 6 * gS, 1});
  ImGui::SameLine();
  if (done) ImGui::TextDisabled("%s", text);
  else ImGui::TextUnformatted(text);
}

static void Tutorial() {
  if (tutStep < 0) return;
  ImGuiIO& io = ImGui::GetIO();
  // notice what the user tries
  if (drag == Drag::Orbit && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) tutOrbit = true;
  if (drag == Drag::Pan && (io.MouseDelta.x != 0 || io.MouseDelta.y != 0)) tutPan = true;
  ImVec2 mp = io.MousePos;
  if (io.MouseWheel != 0 && mp.x > vpX && mp.x < vpX + vpW && mp.y > vpY && mp.y < vpY + vpH) tutZoom = true;
  int groups = 0, sketches = 0;
  for (auto& o : objs) groups += o.type == ShapeType::Group, sketches += o.type == ShapeType::Sketch;
  static int lastGroups = -1;
  if (lastGroups >= 0 && groups > lastGroups) tutDidGroup = true;
  if (lastGroups >= 0 && groups < lastGroups) tutDidUngroup = true;
  lastGroups = groups;
  if (objs.size() > tutObjCount && tutStep == 2) tutDidAdd = true;
  if (sketches > 0 && tutStep == 3) tutDidDraw = true;
  static size_t lastCount = 0;
  if (tutStep == 5 && objs.size() > lastCount && lastCount > 0 && std::any_of(objs.begin(), objs.end(), [](const Object& o) {
        return o.name.find(" part ") != std::string::npos;
      }))
    tutDidSplit = true;
  lastCount = objs.size();

  const int steps = 7;
  const char* titles[steps] = {"Welcome to BlockSmith 3D", "Look around with the mouse", "Add and change shapes",
                               "Draw your own shape", "Group and Ungroup", "Split into parts", "You're ready"};
  const char* focus[steps] = {nullptr, nullptr, "library", "draw", "group", "split", "file"};

  // point at the part of the screen this step is about
  if (focus[tutStep]) {
    auto it = uiMarks.find(focus[tutStep]);
    if (it != uiMarks.end()) {
      ImDrawList* fg = ImGui::GetForegroundDrawList();
      float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 5);
      float pad = 4 * gS;
      fg->AddRect({it->second.first.x - pad, it->second.first.y - pad}, {it->second.second.x + pad, it->second.second.y + pad},
                  IM_COL32(232, 110, 40, (int)(150 + 105 * pulse)), 6 * gS, 0, (2.5f + pulse) * gS);
    }
  }

  float w = 420 * gS;
  ImGui::SetNextWindowPos({vpX + vpW - w - 14 * gS, vpY + 14 * gS}, ImGuiCond_Always);
  ImGui::SetNextWindowSize({w, 0});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {16 * gS, 14 * gS});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10 * gS);
  ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(255, 255, 255, 250));
  ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(232, 110, 40, 255));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2 * gS);
  ImGui::Begin("##tutorial", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
  ImGui::TextDisabled("Tutorial  %d / %d", tutStep + 1, steps);
  if (fontBold) ImGui::PushFont(fontBold);
  ImGui::TextUnformatted(titles[tutStep]);
  if (fontBold) ImGui::PopFont();
  ImGui::Spacing();
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w - 32 * gS);
  switch (tutStep) {
    case 0:
      ImGui::TextWrapped("This short tour shows the basics in about a minute. Try each thing as you go; the steps tick "
                         "themselves off. You can skip it at any time and replay it from Help > Show tutorial.");
      break;
    case 1: {
      ImGui::TextWrapped("Use your mouse's three buttons to move around the workplane:");
      ImGui::Spacing();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      float mw = 46 * gS;
      ImVec2 o = ImGui::GetCursorScreenPos();
      int lit = (int)(ImGui::GetTime() / 1.4) % 3;
      int litBtn[3] = {2, 1, 1};  // right = turn, wheel drag = move, wheel roll = zoom
      DrawMouse(dl, {o.x + 4 * gS, o.y}, mw, litBtn[lit]);
      ImGui::SetCursorScreenPos({o.x + mw + 22 * gS, o.y});
      ImGui::BeginGroup();
      TutCheck(tutOrbit, "Right-drag: turn the view around");
      TutCheck(tutPan, "Middle-drag (or Shift + right-drag): slide the view");
      TutCheck(tutZoom, "Roll the wheel: zoom in and out");
      ImGui::TextDisabled("Left button: select and drag shapes.\nLost? Press F to fit, or click Home.");
      ImGui::EndGroup();
      ImGui::SetCursorScreenPos({o.x, std::max(ImGui::GetCursorScreenPos().y, o.y + mw * 1.5f + 6 * gS)});
      break;
    }
    case 2:
      ImGui::TextWrapped("Drag a shape from the Shapes Library on the left onto the workplane. Then drag it to move "
                         "it, pull the white squares to resize, the top square for height, and the curved arrows to "
                         "rotate. Click a number on the shape to type an exact size.");
      ImGui::Spacing();
      TutCheck(tutDidAdd, "Add a shape");
      break;
    case 3:
      ImGui::TextWrapped("Make a shape of your own: click Freehand (top left), hold the left button and draw on the "
                         "workplane. End where you started to make a solid. Then drag its top white square to make it "
                         "taller. Points makes straight sides; Curve makes smooth ones.");
      ImGui::Spacing();
      TutCheck(tutDidDraw, "Draw a shape");
      break;
    case 4:
      ImGui::TextWrapped("Select two shapes (Shift+click them, or drag a box around them) and press Group to join "
                         "them into one. Mark a shape as a Hole in the right panel first, and grouping cuts it out. "
                         "Ungroup gives you the shapes back.");
      ImGui::Spacing();
      TutCheck(tutDidGroup, "Group two shapes");
      TutCheck(tutDidUngroup, "Ungroup them");
      break;
    case 5:
      ImGui::TextWrapped("Split into parts works the other way: it cuts one shape, even an imported model, into basic "
                         "shapes like boxes, cylinders and wedges that you can edit one by one. Ctrl+Z undoes it.");
      ImGui::Spacing();
      TutCheck(tutDidSplit, "Split a shape (try one you grouped)");
      break;
    case 6:
      ImGui::TextWrapped("When your design is done, choose File > Export STL and open the file in your slicer. "
                         "Help > Show tutorial brings this tour back. Have fun!");
      ImGui::Spacing();
      ImGui::TextWrapped("BlockSmith is free. If you find it useful, the Donate button (top right) helps keep it going.");
      break;
  }
  ImGui::PopTextWrapPos();
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();
  if (tutStep < steps - 1) {
    if (ImGui::Button("Skip tutorial", {0, 0})) EndTutorial();
  }
  ImGui::SameLine(ImGui::GetWindowWidth() - 190 * gS);
  ImGui::BeginDisabled(tutStep == 0);
  if (ImGui::Button("Back", {80 * gS, 0}) && tutStep > 0) tutStep--;
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(232, 110, 40, 255));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(245, 130, 60, 255));
  ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(255, 255, 255, 255));
  bool last = tutStep == steps - 1;
  if (ImGui::Button(last ? "Finish" : tutStep == 0 ? "Start" : "Next", {80 * gS, 0})) {
    if (last) EndTutorial();
    else {
      tutStep++;
      tutObjCount = objs.size();
    }
  }
  ImGui::PopStyleColor(3);
  ImGui::End();
  ImGui::PopStyleVar(3);
  ImGui::PopStyleColor(2);
}

// ------------------------------------------------------------------ public API
static void SetupStyle() {
  ImGuiStyle& st = ImGui::GetStyle();
  ImGui::StyleColorsLight(&st);
  st.WindowRounding = 0;
  st.FrameRounding = 6;
  st.GrabRounding = 6;
  st.PopupRounding = 6;
  st.ChildRounding = 6;
  st.WindowBorderSize = 0;
  st.FrameBorderSize = 0;
  st.FramePadding = {9, 5};
  st.ItemSpacing = {7, 6};
  st.WindowPadding = {12, 12};
  ImVec4* c = st.Colors;
  c[ImGuiCol_WindowBg] = ImVec4(0.985f, 0.988f, 0.995f, 1);
  c[ImGuiCol_MenuBarBg] = ImVec4(1, 1, 1, 1);
  c[ImGuiCol_PopupBg] = ImVec4(1, 1, 1, 0.98f);
  c[ImGuiCol_Button] = ImVec4(0.91f, 0.93f, 0.96f, 1);
  c[ImGuiCol_ButtonHovered] = ImVec4(0.80f, 0.88f, 0.98f, 1);
  c[ImGuiCol_ButtonActive] = ImVec4(0.62f, 0.78f, 0.98f, 1);
  c[ImGuiCol_FrameBg] = ImVec4(0.92f, 0.94f, 0.97f, 1);
  c[ImGuiCol_FrameBgHovered] = ImVec4(0.85f, 0.90f, 0.97f, 1);
  c[ImGuiCol_FrameBgActive] = ImVec4(0.78f, 0.86f, 0.97f, 1);
  c[ImGuiCol_Header] = ImVec4(0.80f, 0.88f, 0.98f, 1);
  c[ImGuiCol_HeaderHovered] = ImVec4(0.72f, 0.84f, 0.98f, 1);
  c[ImGuiCol_CheckMark] = ImVec4(0.15f, 0.45f, 0.85f, 1);
  c[ImGuiCol_SliderGrab] = ImVec4(0.25f, 0.55f, 0.90f, 1);
  c[ImGuiCol_SliderGrabActive] = ImVec4(0.15f, 0.45f, 0.85f, 1);
  c[ImGuiCol_Text] = ImVec4(0.13f, 0.16f, 0.22f, 1);
  c[ImGuiCol_Border] = ImVec4(0.55f, 0.6f, 0.68f, 0.6f);
  st.ScaleAllSizes(gS);
}

void AppInit(HWND hwnd, float dpi, const std::wstring& openPath) {
  gHwnd = hwnd;
  gS = dpi;
  SetWorkplane(M4(), false);
  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableKeyboard;  // arrows are for nudging
  SetupStyle();
  wchar_t win[260];
  GetWindowsDirectoryW(win, 260);
  std::string fontDir = Utf8(win) + "\\Fonts\\";
  ImFontConfig cfg;
  cfg.OversampleH = 2;
  static const ImWchar ranges[] = {0x0020, 0x00FF, 0x2013, 0x2026, 0};
  if (GetFileAttributesA((fontDir + "segoeui.ttf").c_str()) != INVALID_FILE_ATTRIBUTES) {
    io.Fonts->AddFontFromFileTTF((fontDir + "segoeui.ttf").c_str(), 16.5f * gS, &cfg, ranges);
    fontBold = io.Fonts->AddFontFromFileTTF((fontDir + "segoeuib.ttf").c_str(), 17.5f * gS, &cfg, ranges);
    fontSmall = io.Fonts->AddFontFromFileTTF((fontDir + "segoeui.ttf").c_str(), 14.5f * gS, &cfg, ranges);
  } else {
    cfg.SizePixels = 15 * gS;
    io.Fonts->AddFontDefault(&cfg);
  }
  ImGui_ImplWin32_Init(hwnd);
  ImGui_ImplOpenGL3_Init("#version 330 core");
  R.Init();

  bool loaded = false;
  if (!openPath.empty()) {
    std::wstring lower = openPath;
    for (auto& ch : lower) ch = towlower(ch);
    if (lower.size() > 4 && (lower.substr(lower.size() - 4) == L".stl" || lower.substr(lower.size() - 4) == L".obj")) {
      ResetHistory();
      ImportMeshFile(openPath);
      loaded = true;
    } else if (LoadFrom(openPath, true)) {
      filePath = openPath;
      loaded = true;
      ResetHistory();
    }
  }
  if (!loaded) {
    std::wstring ap = AutosavePath();
    if (!ap.empty() && GetFileAttributesW(ap.c_str()) != INVALID_FILE_ATTRIBUTES && LoadFrom(ap, false) &&
        (!objs.empty() || !notes.empty())) {
      ResetHistory();
      dirty = true;
      Toast("Restored your last session", 4);
    } else {
      objs.clear();
      notes.clear();
      ResetHistory();
    }
  }
  UpdateTitle();
  SetView(-1.15f, 0.62f);
  LoadPrefs();
  UpdateInit(hwnd);
  if (!_wgetenv(L"BLOCKSMITH_NOUPDATE")) {
    if (!prefUpdatesAsked) askUpdates = true;  // asked once; nothing is sent until the user agrees
    else if (prefCheckUpdates) UpdateCheck();
  }
  std::wstring tm = TutorialMarker();
  if (!tm.empty() && GetFileAttributesW(tm.c_str()) == INVALID_FILE_ATTRIBUTES) StartTutorial();
  if (const wchar_t* ts = _wgetenv(L"BLOCKSMITH_TUTSTEP")) StartTutorial(), tutStep = std::clamp(_wtoi(ts), 0, 6);  // testing
}

bool AppFrame(int W, int H) {
  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplWin32_NewFrame();
  ImGui::NewFrame();
  ImGuizmo::BeginFrame();

  float menuH = ImGui::GetFrameHeight();
  float toolH = ImGui::GetFrameHeight() + 12 * gS;
  float statusH = ImGui::GetTextLineHeight() + 8 * gS;
  float leftW = 230 * gS, rightW = 290 * gS;
  float top = menuH + toolH;
  vpX = leftW, vpY = top, vpW = std::max(50.f, W - leftW - rightW), vpH = std::max(50.f, H - top - statusH);

  gView = cam.View();
  gProj = cam.Proj(vpW / vpH);
  gVP = gProj * gView;

  MenuBar();
  Toolbar(menuH, toolH);
  ShapesPanel(0, top, leftW, H - top - statusH);
  Inspector(W - rightW, top, rightW, H - top - statusH);
  StatusBar(H - statusH, statusH);

  // the 3D view's overlay window: handles, labels, gizmo, notes
  ImGui::SetNextWindowPos({vpX, vpY});
  ImGui::SetNextWindowSize({vpW, vpH});
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
  ImGui::Begin("##viewport", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav);
  ImDrawList* dl = ImGui::GetWindowDrawList();
  if (drag != Drag::Handle) hf = ComputeFrame();
  else hf = ComputeFrame();
  ComputeHandles();
  ComputeAlignDots();
  ViewButtons();
  Gizmo();
  if (!AnyLocked() || true) DrawHandles(dl);
  DrawAlignDots(dl);
  Dimensions(dl);
  RulerOverlay(dl);
  NotesOverlay(dl);
  bool hovered = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && !ImGui::IsAnyItemActive() &&
                 !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
  ViewportInput(hovered || drag != Drag::None);
  Overlays(dl);
  ImGui::End();
  ImGui::PopStyleVar();
  Shortcuts();
  Tutorial();
  UpdateUi();

  // ---- 3D scene
  int glY = (int)(H - (vpY + vpH));
  R.Begin(W, H, (int)vpX, glY, (int)vpW, (int)vpH);
  V3 eye = cam.Eye();
  if (wpCustom) {
    M4 base;
    R.DrawWorkplane(gVP, base, planeW, planeD, 0.35f);
  }
  R.DrawWorkplane(gVP, wp, wpCustom ? 120.f : planeW, wpCustom ? 120.f : planeD, wpCustom ? 0.75f : 1.f);
  std::vector<Object*> holes;
  std::vector<bool> holeSel;
  for (auto& o : objs) {
    if (o.hidden) continue;
    if (o.hole) {
      holes.push_back(&o);
      holeSel.push_back(IsSel(o.id));
    } else {
      R.DrawObject(o, gVP, eye, IsSel(o.id));
    }
  }
  if (placing) {
    if (placingObj.hole) {
      std::vector<Object*> h{&placingObj};
      std::vector<bool> hs{false};
      R.DrawHoles(h, gVP, eye, hs);
    } else {
      R.DrawObject(placingObj, gVP, eye, false, true);
    }
  }
  // align preview: ghosts where the shapes would go
  if (alignMode && alignHot >= 0) {
    for (auto& [o, d] : AlignShifts(alignHot / 3, alignHot % 3)) {
      if (Len(d) < 1e-4f) continue;
      Object g = *o;
      g.pos += d;
      R.DrawObject(g, gVP, eye, false, true);
    }
  }
  R.DrawHoles(holes, gVP, eye, holeSel);
  RulerScene();
  SketchScene();
  if (editMode != EditMode::Handles || alignMode) {
    float boxCol[4] = {0.15f, 0.5f, 0.95f, 0.85f};
    for (auto* o : Selected()) {
      V3 mn, mx;
      if (WorldBounds(*o, mn, mx)) R.DrawBox(mn, mx, gVP, boxCol);
    }
  }
  if (alignMode)
    if (Object* a = Find(alignAnchor)) {
      V3 mn, mx;
      float c2[4] = {0.95f, 0.45f, 0.1f, 1};
      if (WorldBounds(*a, mn, mx)) R.DrawBox(mn, mx, gVP, c2);
    }
  R.End();

  ImGui::Render();
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

  if (autosaveAt > 0 && ImGui::GetTime() > autosaveAt) {
    autosaveAt = 0;
    std::wstring ap = AutosavePath();
    if (!ap.empty()) WriteFileBytes(ap, SceneToString(objs, Settings()));
  }
  bool anim = drag != Drag::None || placing || ImGuizmo::IsUsing() || ImGui::GetTime() < toastUntil ||
              autosaveAt > 0 || editDim >= 0 || libPending;
  return anim;
}

bool AppConfirmClose() { return MaybeSaveChanges(); }

void AppDropFile(const std::wstring& path) {
  std::wstring lower = path;
  for (auto& ch : lower) ch = towlower(ch);
  if (lower.size() > 4 && lower.substr(lower.size() - 4) == L".bsm") OpenDesign(path);
  else ImportMeshFile(path);
}

void AppShutdown() {
  std::wstring ap = AutosavePath();
  if (!ap.empty()) WriteFileBytes(ap, SceneToString(objs, Settings()));
  objs.clear();
  placingObj = Object();
  placingBase = Object();
  R.Shutdown();
  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplWin32_Shutdown();
  ImGui::DestroyContext();
}

// Self-test hook: runs Split into parts and Undo / Redo on a scene, the way the buttons do.
// Returns the object count after each step.
std::vector<size_t> DebugSplitUndo(std::vector<Object> scene) {
  bool own = ImGui::GetCurrentContext() == nullptr;
  if (own) ImGui::CreateContext();
  objs = std::move(scene);
  ResetHistory();
  std::vector<size_t> counts{objs.size()};
  sel.clear();
  for (auto& o : objs) sel.push_back(o.id);
  SplitIntoParts();
  counts.push_back(objs.size());
  Undo();
  counts.push_back(objs.size());
  Redo();
  counts.push_back(objs.size());
  Undo();
  counts.push_back(objs.size());
  objs.clear();
  sel.clear();
  undoStack.clear();
  undoPos = -1;
  if (own) ImGui::DestroyContext();
  return counts;
}
