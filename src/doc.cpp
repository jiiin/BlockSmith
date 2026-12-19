#include "doc.h"

#include <algorithm>
#include <array>
#include <tuple>
#include <map>
#include <functional>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <unordered_map>

#include "imgui.h"
#include "ImGuizmo.h"
#include "gl.h"

using namespace manifold;

Geom::~Geom() {
  if (vbo) glDeleteBuffers(1, &vbo);
  if (ebo) glDeleteBuffers(1, &ebo);
  if (vao) glDeleteVertexArrays(1, &vao);
}

static uint64_t gNextId = 1;
uint64_t NewId() { return gNextId++; }

M4 Object::Matrix() const {
  M4 m;
  float t[3] = {pos.x, pos.y, pos.z}, r[3] = {rot.x, rot.y, rot.z}, s[3] = {scale.x, scale.y, scale.z};
  ImGuizmo::RecomposeMatrixFromComponents(t, r, s, m.m);
  return m;
}

void Object::SetMatrix(const M4& m) {
  float t[3], r[3], s[3];
  ImGuizmo::DecomposeMatrixToComponents(m.m, t, r, s);
  pos = {t[0], t[1], t[2]};
  rot = {r[0], r[1], r[2]};
  // keep mirroring (negative scale) the object already had
  scale = {copysignf(s[0], scale.x), copysignf(s[1], scale.y), copysignf(s[2], scale.z)};
  float det = m.at(0, 0) * (m.at(1, 1) * m.at(2, 2) - m.at(1, 2) * m.at(2, 1)) -
              m.at(0, 1) * (m.at(1, 0) * m.at(2, 2) - m.at(1, 2) * m.at(2, 0)) +
              m.at(0, 2) * (m.at(1, 0) * m.at(2, 1) - m.at(1, 1) * m.at(2, 0));
  bool wantMirror = det < 0;
  bool isMirror = (scale.x < 0) ^ (scale.y < 0) ^ (scale.z < 0);
  if (wantMirror != isMirror) {
    // decomposition lost the mirror; recompute rotation with X flipped
    scale = {fabsf(s[0]), fabsf(s[1]), fabsf(s[2])};
    if (wantMirror) {
      M4 flip;
      flip.at(0, 0) = -1;
      M4 mm = m * flip;
      ImGuizmo::DecomposeMatrixToComponents(mm.m, t, r, s);
      pos = {t[0], t[1], t[2]};
      rot = {r[0], r[1], r[2]};
      scale = {-s[0], s[1], s[2]};
    }
  }
}

Object MakeShape(ShapeType t) {
  Object o;
  o.id = NewId();
  o.type = t;
  o.params = DefaultParams(t);
  const ShapeInfo& info = GetShapeInfo(t);
  o.name = info.label;
  memcpy(o.color, info.color, sizeof o.color);
  auto g = GetGeom(o);
  o.scale = {(float)(g->natural.x * 20), (float)(g->natural.y * 20), (float)(g->natural.z * 20)};
  return o;
}

// ---------------------------------------------------------------- geometry
static std::unordered_map<std::string, std::shared_ptr<Geom>> gCache;

static mat3x4 ToMat34(const M4& m) {
  mat3x4 r;
  for (int c = 0; c < 4; c++)
    for (int rr = 0; rr < 3; rr++) r[c][rr] = m.at(rr, c);
  return r;
}

static MeshGL FillFromManifold(Geom& g) {
  MeshGL mg = g.man.GetMeshGL();
  size_t nv = mg.NumVert();
  g.verts.resize(nv * 3);
  for (size_t i = 0; i < nv; i++)
    for (int k = 0; k < 3; k++) g.verts[i * 3 + k] = mg.vertProperties[i * mg.numProp + k];
  g.tris.assign(mg.triVerts.begin(), mg.triVerts.end());
  return mg;
}

static void ComputeBounds(Geom& g) {
  if (g.verts.empty()) {
    g.bmin = g.bmax = V3{0, 0, 0};
    return;
  }
  g.bmin = g.bmax = V3{g.verts[0], g.verts[1], g.verts[2]};
  for (size_t i = 0; i < g.verts.size(); i += 3) {
    V3 p{g.verts[i], g.verts[i + 1], g.verts[i + 2]};
    g.bmin = Min3(g.bmin, p);
    g.bmax = Max3(g.bmax, p);
  }
}

float ThreadTurns(const Object& o) {
  float pitch = std::max(0.1f, o.params.pitch);
  float t = fabsf(o.scale.z) / pitch;
  return std::max(0.5f, std::round(t * 20) / 20);
}

static std::string ParamKey(const Object& o) {
  char buf[128];
  snprintf(buf, sizeof buf, "%d|%d|%.4f|%d|%d|%.4f|", (int)o.type, o.params.sides, o.params.ratio,
           o.params.points, o.params.font, o.type == ShapeType::Thread ? ThreadTurns(o) : 0.f);
  std::string k = buf;
  if (o.type == ShapeType::Text) k += o.params.text;
  if (o.type == ShapeType::Sketch) {  // content hash of the outline
    uint64_t h = 1469598103934665603ull;
    for (auto& poly : o.params.outline) {
      for (float f : poly) {
        uint32_t u;
        memcpy(&u, &f, 4);
        h = (h ^ u) * 1099511628211ull;
      }
      h = (h ^ 0xffff) * 1099511628211ull;
    }
    char hb[24];
    snprintf(hb, sizeof hb, "%016llx", (unsigned long long)h);
    k += hb;
  }
  return k;
}

static std::shared_ptr<Geom> BuildGroupGeom(Object& o) {
  auto g = std::make_shared<Geom>();
  std::vector<Manifold> solids, holes;
  std::vector<std::pair<int, const float*>> colorOf;  // multicolor: originalID -> color
  for (auto& c : o.children) {
    auto cg = GetGeom(c);
    if (!cg->solidOk) continue;
    Manifold t = cg->man.Transform(ToMat34(c.Matrix()));
    if (o.multicolor && !c.hole) {
      t = t.AsOriginal();
      colorOf.push_back({t.OriginalID(), c.color});
    }
    (c.hole ? holes : solids).push_back(t);
  }
  Manifold r;
  if (solids.empty()) {
    if (!holes.empty()) r = Manifold::BatchBoolean(holes, OpType::Add);
  } else {
    r = Manifold::BatchBoolean(solids, OpType::Add);
    if (!holes.empty()) r = r - Manifold::BatchBoolean(holes, OpType::Add);
  }
  g->man = r;
  g->solidOk = r.Status() == Manifold::Error::NoError && !r.IsEmpty();
  MeshGL mg = FillFromManifold(*g);
  if (o.multicolor && g->solidOk) {
    size_t ntri = mg.NumTri();
    g->triColor.resize(ntri * 3);
    for (size_t t = 0; t < ntri; t++) memcpy(&g->triColor[t * 3], o.color, 12);
    for (size_t i = 0; i + 1 < mg.runIndex.size() && i < mg.runOriginalID.size(); i++) {
      const float* col = nullptr;
      for (auto& [id, c] : colorOf)
        if (id == (int)mg.runOriginalID[i]) col = c;
      if (!col) continue;
      for (size_t t = mg.runIndex[i] / 3; t < mg.runIndex[i + 1] / 3 && t < ntri; t++)
        memcpy(&g->triColor[t * 3], col, 12);
    }
  }
  ComputeBounds(*g);
  return g;
}

static std::shared_ptr<Geom> BuildImportedGeom(const RawMesh& rm) {
  auto g = std::make_shared<Geom>();
  g->verts = rm.verts;
  g->tris = rm.tris;
  MeshGL mg;
  mg.numProp = 3;
  mg.vertProperties = rm.verts;
  mg.triVerts = rm.tris;
  mg.Merge();
  Manifold m(mg);
  if (m.Status() == Manifold::Error::NoError && !m.IsEmpty()) {
    g->man = m;
    g->solidOk = true;
  }
  ComputeBounds(*g);
  return g;
}

std::shared_ptr<Geom> GetGeom(Object& o) {
  if (o.geom && (o.type != ShapeType::Thread || o.geom->turns == ThreadTurns(o))) return o.geom;
  std::string key;
  if (o.type == ShapeType::Group) {
    Json arr = Json::array();
    for (auto& c : o.children) {
      Json cj = ObjectToJson(c, true);
      if (o.multicolor) cj["color"] = Json(std::to_string(c.color[0]) + "," + std::to_string(c.color[1]) + "," +
                                           std::to_string(c.color[2]));
      arr.a.push_back(cj);
    }
    key = (o.multicolor ? "GM" : "G") + arr.dump();
  } else if (o.type == ShapeType::Imported) {
    char buf[64];
    snprintf(buf, sizeof buf, "I%p", (void*)o.mesh.get());
    key = buf;
  } else {
    key = "P" + ParamKey(o);
  }
  auto it = gCache.find(key);
  if (it != gCache.end()) return o.geom = it->second;

  std::shared_ptr<Geom> g;
  if (o.type == ShapeType::Group) {
    g = BuildGroupGeom(o);
  } else if (o.type == ShapeType::Imported) {
    g = o.mesh ? BuildImportedGeom(*o.mesh) : std::make_shared<Geom>();
    g->src = o.mesh;  // keeps the address (cache key) from being reused
  } else {
    g = std::make_shared<Geom>();
    Manifold m;
    vec3 nat;
    ShapeParams p = o.params;
    if (o.type == ShapeType::Thread) p.turns = g->turns = ThreadTurns(o);
    if (BuildShape(o.type, p, m, nat)) {
      g->man = m;
      g->natural = nat;
      g->solidOk = true;
      FillFromManifold(*g);
    }
    ComputeBounds(*g);
  }
  gCache[key] = g;
  return o.geom = g;
}

void InvalidateGeom(Object& o) { o.geom.reset(); }

void TrimGeomCache() {
  if (gCache.size() < 300) return;
  for (auto it = gCache.begin(); it != gCache.end();) {
    if (it->second.use_count() == 1) it = gCache.erase(it);
    else ++it;
  }
}

bool WorldBounds(Object& o, V3& mn, V3& mx) {
  auto g = GetGeom(o);
  if (g->verts.empty()) {
    mn = mx = o.pos;
    return false;
  }
  M4 m = o.Matrix();
  bool first = true;
  for (size_t i = 0; i < g->verts.size(); i += 3) {
    V3 p = m.Point({g->verts[i], g->verts[i + 1], g->verts[i + 2]});
    if (first) mn = mx = p, first = false;
    mn = Min3(mn, p);
    mx = Max3(mx, p);
  }
  return true;
}

V3 LocalSize(Object& o) {
  auto g = GetGeom(o);
  return g->bmax - g->bmin;
}

// ---------------------------------------------------------------- grouping
bool GroupObjects(std::vector<Object>& objs, Object& out, std::string& err, bool multicolor) {
  if (objs.size() < 2) {
    err = "Select at least two shapes to group.";
    return false;
  }
  V3 mn, mx;
  bool first = true;
  for (auto& o : objs) {
    if (!GetGeom(o)->solidOk) {
      err = "'" + o.name + "' is not a closed solid and can't be grouped.";
      return false;
    }
    V3 a, b;
    WorldBounds(o, a, b);
    if (first) mn = a, mx = b, first = false;
    mn = Min3(mn, a);
    mx = Max3(mx, b);
  }
  V3 center{(mn.x + mx.x) / 2, (mn.y + mx.y) / 2, mn.z};
  Object g;
  g.id = NewId();
  g.type = ShapeType::Group;
  g.name = multicolor ? "Multicolor group" : "Group";
  g.multicolor = multicolor;
  g.pos = center;
  g.scale = {1, 1, 1};
  bool allHoles = true;
  bool colorSet = false;
  for (auto& o : objs) {
    Object c = o;
    c.pos -= center;
    c.geom.reset();
    c.hidden = false;
    c.locked = false;
    if (!o.hole) {
      allHoles = false;
      if (!colorSet) memcpy(g.color, o.color, sizeof g.color), colorSet = true;
    }
    g.children.push_back(std::move(c));
  }
  g.hole = allHoles;
  if (!colorSet) memcpy(g.color, objs[0].color, sizeof g.color);
  auto geo = GetGeom(g);
  if (!geo->solidOk) {
    err = "The holes remove everything - nothing would be left.";
    return false;
  }
  out = std::move(g);
  return true;
}

std::vector<Object> UngroupObject(const Object& g) {
  std::vector<Object> res;
  M4 gm = g.Matrix();
  for (auto c : g.children) {
    c.id = NewId();
    c.SetMatrix(gm * c.Matrix());
    c.geom.reset();
    res.push_back(std::move(c));
  }
  return res;
}

// ---------------------------------------------------------------- JSON
static Json Vec(const V3& v) {
  Json a = Json::array();
  a.a = {Json(v.x), Json(v.y), Json(v.z)};
  return a;
}
static V3 VecFrom(const Json& j, V3 def) {
  if (j.type != Json::Arr || j.a.size() < 3) return def;
  return {(float)j.a[0].n, (float)j.a[1].n, (float)j.a[2].n};
}

Json ObjectToJson(const Object& o, bool geomOnly) {
  Json j = Json::object();
  j["type"] = GetShapeInfo(o.type).id;
  j["hole"] = o.hole;
  if (o.multicolor) j["multicolor"] = true;
  if (!geomOnly) {
    if (o.hidden) j["hidden"] = true;
    if (o.locked) j["locked"] = true;
    j["id"] = (double)o.id;
    j["name"] = o.name;
  }
  j["pos"] = Vec(o.pos);
  j["rot"] = Vec(o.rot);
  j["scale"] = Vec(o.scale);
  if (!geomOnly) j["color"] = Vec({o.color[0], o.color[1], o.color[2]});
  if (o.type == ShapeType::Group) {
    Json arr = Json::array();
    for (auto& c : o.children) arr.a.push_back(ObjectToJson(c, geomOnly));
    j["children"] = arr;
  } else if (o.type == ShapeType::Imported) {
    if (o.mesh) {
      j["verts"] = Base64Encode(o.mesh->verts.data(), o.mesh->verts.size() * 4);
      j["tris"] = Base64Encode(o.mesh->tris.data(), o.mesh->tris.size() * 4);
    }
  } else {
    Json p = Json::object();
    p["sides"] = o.params.sides;
    p["ratio"] = (double)o.params.ratio;
    p["points"] = o.params.points;
    p["text"] = o.params.text;
    p["font"] = o.params.font;
    if (o.type == ShapeType::Thread) p["pitch"] = (double)o.params.pitch;
    if (o.type == ShapeType::Sketch) {
      Json polys = Json::array();
      for (auto& poly : o.params.outline) {
        Json a = Json::array();
        for (float f : poly) a.a.push_back(Json((double)f));
        polys.a.push_back(a);
      }
      p["outline"] = polys;
    }
    j["params"] = p;
  }
  return j;
}

Object ObjectFromJson(const Json& j) {
  Object o;
  double fid = j.num("id", 0);
  if (fid >= 1) {
    o.id = (uint64_t)fid;
    if (o.id >= gNextId) gNextId = o.id + 1;
  } else {
    o.id = NewId();
  }
  o.type = ShapeFromId(j.str("type", "box"));
  o.params = DefaultParams(o.type);
  o.name = j.str("name", GetShapeInfo(o.type).label);
  o.hole = j.boolean("hole", false);
  o.hidden = j.boolean("hidden", false);
  o.locked = j.boolean("locked", false);
  o.multicolor = j.boolean("multicolor", false);
  o.pos = VecFrom(j["pos"], {0, 0, 0});
  o.rot = VecFrom(j["rot"], {0, 0, 0});
  o.scale = VecFrom(j["scale"], {20, 20, 20});
  V3 c = VecFrom(j["color"], {0.8f, 0.3f, 0.2f});
  o.color[0] = c.x, o.color[1] = c.y, o.color[2] = c.z;
  const Json& p = j["params"];
  if (p.type == Json::Obj) {
    o.params.sides = (int)p.num("sides", o.params.sides);
    o.params.ratio = (float)p.num("ratio", o.params.ratio);
    o.params.points = (int)p.num("points", o.params.points);
    o.params.text = p.str("text", o.params.text);
    o.params.font = (int)p.num("font", o.params.font);
    o.params.pitch = (float)p.num("pitch", o.params.pitch);
    const Json& ol = p["outline"];
    if (o.type == ShapeType::Sketch && ol.type == Json::Arr) {
      o.params.outline.clear();
      for (auto& pj : ol.a) {
        std::vector<float> poly;
        for (auto& v : pj.a) poly.push_back((float)v.n);
        o.params.outline.push_back(poly);
      }
    }
  }
  if (o.type == ShapeType::Group) {
    for (auto& cj : j["children"].a) o.children.push_back(ObjectFromJson(cj));
  } else if (o.type == ShapeType::Imported) {
    auto rm = std::make_shared<RawMesh>();
    auto v = Base64Decode(j.str("verts", ""));
    auto t = Base64Decode(j.str("tris", ""));
    rm->verts.resize(v.size() / 4);
    memcpy(rm->verts.data(), v.data(), rm->verts.size() * 4);
    rm->tris.resize(t.size() / 4);
    memcpy(rm->tris.data(), t.data(), rm->tris.size() * 4);
    uint32_t nv = (uint32_t)(rm->verts.size() / 3);
    for (auto& i : rm->tris)
      if (i >= nv) i = 0;
    o.mesh = rm;
  }
  return o;
}

std::string SceneToString(const std::vector<Object>& objs, const Json& extra) {
  Json root = Json::object();
  root["app"] = "BlockSmith";
  root["version"] = 1;
  Json arr = Json::array();
  for (auto& o : objs) arr.a.push_back(ObjectToJson(o));
  root["objects"] = arr;
  if (extra.type == Json::Obj) root["settings"] = extra;
  return root.dump();
}

bool SceneFromString(const std::string& s, std::vector<Object>& objs, Json* extra) {
  Json root;
  bool bom = s.size() >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF;
  if (!Json::parse(bom ? s.substr(3) : s, root) || root.type != Json::Obj) return false;
  if (root["objects"].type != Json::Arr) return false;
  objs.clear();
  for (auto& j : root["objects"].a) objs.push_back(ObjectFromJson(j));
  if (extra) *extra = root["settings"];
  return true;
}

// ---------------------------------------------------------------- files
bool ReadFileBytes(const std::wstring& path, std::string& out) {
  FILE* f = _wfopen(path.c_str(), L"rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  out.resize(n);
  size_t got = n > 0 ? fread(&out[0], 1, n, f) : 0;
  fclose(f);
  return got == (size_t)n;
}

bool WriteFileBytes(const std::wstring& path, const std::string& data) {
  std::wstring tmp = path + L".tmp";
  FILE* f = _wfopen(tmp.c_str(), L"wb");
  if (!f) return false;
  size_t w = fwrite(data.data(), 1, data.size(), f);
  fclose(f);
  if (w != data.size()) return false;
  return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool ExportMesh(std::vector<Object*>& objs, const std::wstring& path, bool asObj, std::string& msg) {
  std::vector<Manifold> parts;
  RawMesh loose;  // meshes that are not closed solids: written as-is
  int skippedHoles = 0;
  for (Object* o : objs) {
    if (o->hidden) continue;
    if (o->hole) {
      skippedHoles++;
      continue;
    }
    auto g = GetGeom(*o);
    M4 m = o->Matrix();
    if (g->solidOk) {
      parts.push_back(g->man.Transform(ToMat34(m)));
    } else {
      uint32_t base = (uint32_t)(loose.verts.size() / 3);
      for (size_t i = 0; i < g->verts.size(); i += 3) {
        V3 p = m.Point({g->verts[i], g->verts[i + 1], g->verts[i + 2]});
        loose.verts.insert(loose.verts.end(), {p.x, p.y, p.z});
      }
      for (uint32_t t : g->tris) loose.tris.push_back(base + t);
    }
  }
  RawMesh all;
  if (!parts.empty()) {
    Manifold u = Manifold::BatchBoolean(parts, OpType::Add);
    MeshGL mg = u.GetMeshGL();
    for (size_t i = 0; i < mg.NumVert(); i++)
      for (int k = 0; k < 3; k++) all.verts.push_back(mg.vertProperties[i * mg.numProp + k]);
    all.tris.assign(mg.triVerts.begin(), mg.triVerts.end());
  }
  uint32_t base = (uint32_t)(all.verts.size() / 3);
  all.verts.insert(all.verts.end(), loose.verts.begin(), loose.verts.end());
  for (uint32_t t : loose.tris) all.tris.push_back(base + t);
  if (all.tris.empty()) {
    msg = skippedHoles ? "Only holes selected - nothing to export." : "Nothing to export.";
    return false;
  }

  std::string data;
  size_t ntri = all.tris.size() / 3;
  if (!asObj) {
    data.resize(84 + ntri * 50);
    char* p = &data[0];
    memset(p, 0, 84);
    const char* hdr = "BlockSmith binary STL (mm, Z up)";
    memcpy(p, hdr, strlen(hdr));
    uint32_t n32 = (uint32_t)ntri;
    memcpy(p + 80, &n32, 4);
    p += 84;
    for (size_t t = 0; t < ntri; t++) {
      V3 v[3];
      for (int k = 0; k < 3; k++) {
        uint32_t i = all.tris[t * 3 + k];
        v[k] = {all.verts[i * 3], all.verts[i * 3 + 1], all.verts[i * 3 + 2]};
      }
      V3 nrm = Norm(Cross(v[1] - v[0], v[2] - v[0]));
      float buf[12] = {nrm.x, nrm.y, nrm.z, v[0].x, v[0].y, v[0].z,
                       v[1].x, v[1].y, v[1].z, v[2].x, v[2].y, v[2].z};
      memcpy(p, buf, 48);
      p[48] = p[49] = 0;
      p += 50;
    }
  } else {
    std::ostringstream os;
    os << "# BlockSmith OBJ export (mm, Z up)\n";
    char line[96];
    for (size_t i = 0; i < all.verts.size(); i += 3) {
      snprintf(line, sizeof line, "v %.5f %.5f %.5f\n", all.verts[i], all.verts[i + 1], all.verts[i + 2]);
      os << line;
    }
    for (size_t t = 0; t < ntri; t++) {
      snprintf(line, sizeof line, "f %u %u %u\n", all.tris[t * 3] + 1, all.tris[t * 3 + 1] + 1,
               all.tris[t * 3 + 2] + 1);
      os << line;
    }
    data = os.str();
  }
  if (!WriteFileBytes(path, data)) {
    msg = "Could not write the file.";
    return false;
  }
  char buf[160];
  snprintf(buf, sizeof buf, "Exported %zu triangles.%s", ntri,
           skippedHoles ? " Ungrouped holes were skipped (group them to cut)." : "");
  msg = buf;
  return true;
}

// Weld identical positions so the mesh can become a closed solid.
static void Weld(const std::vector<float>& soup, RawMesh& out) {
  struct Key {
    int64_t x, y, z;
    bool operator==(const Key& o) const { return x == o.x && y == o.y && z == o.z; }
  };
  struct H {
    size_t operator()(const Key& k) const {
      return (size_t)(k.x * 73856093 ^ k.y * 19349663 ^ k.z * 83492791);
    }
  };
  std::unordered_map<Key, uint32_t, H> map;
  map.reserve(soup.size() / 6);
  for (size_t i = 0; i + 9 <= soup.size(); i += 9) {
    uint32_t idx[3];
    for (int k = 0; k < 3; k++) {
      const float* p = &soup[i + k * 3];
      Key key{(int64_t)llround(p[0] * 1e4), (int64_t)llround(p[1] * 1e4), (int64_t)llround(p[2] * 1e4)};
      auto it = map.find(key);
      if (it == map.end()) {
        uint32_t n = (uint32_t)(out.verts.size() / 3);
        out.verts.insert(out.verts.end(), {p[0], p[1], p[2]});
        map.emplace(key, n);
        idx[k] = n;
      } else {
        idx[k] = it->second;
      }
    }
    if (idx[0] == idx[1] || idx[1] == idx[2] || idx[0] == idx[2]) continue;  // degenerate
    out.tris.insert(out.tris.end(), {idx[0], idx[1], idx[2]});
  }
}

static bool ParseSTL(const std::string& d, std::vector<float>& soup) {
  if (d.size() >= 84) {
    uint32_t n;
    memcpy(&n, d.data() + 80, 4);
    if (84 + (size_t)n * 50 == d.size()) {
      soup.resize((size_t)n * 9);
      for (uint32_t t = 0; t < n; t++) memcpy(&soup[t * 9], d.data() + 84 + t * 50 + 12, 36);
      return true;
    }
  }
  // ASCII
  std::istringstream is(d);
  std::string tok;
  while (is >> tok) {
    if (tok == "vertex") {
      float x, y, z;
      is >> x >> y >> z;
      soup.insert(soup.end(), {x, y, z});
    }
  }
  soup.resize(soup.size() / 9 * 9);
  return !soup.empty();
}

static bool ParseOBJ(const std::string& d, std::vector<float>& soup) {
  std::vector<float> v;
  std::istringstream is(d);
  std::string line;
  while (std::getline(is, line)) {
    if (line.size() > 2 && line[0] == 'v' && line[1] == ' ') {
      float x = 0, y = 0, z = 0;
      sscanf(line.c_str() + 2, "%f %f %f", &x, &y, &z);
      v.insert(v.end(), {x, y, z});
    } else if (line.size() > 2 && line[0] == 'f' && line[1] == ' ') {
      std::istringstream ls(line.substr(2));
      std::string w;
      std::vector<int> idx;
      int nv = (int)(v.size() / 3);
      while (ls >> w) {
        int i = atoi(w.c_str());
        if (i < 0) i = nv + i + 1;
        if (i >= 1 && i <= nv) idx.push_back(i - 1);
      }
      for (size_t k = 1; k + 1 < idx.size(); k++)
        for (int q : {idx[0], idx[k], idx[k + 1]}) soup.insert(soup.end(), {v[q * 3], v[q * 3 + 1], v[q * 3 + 2]});
    }
  }
  return !soup.empty();
}

bool ImportMesh(const std::wstring& path, Object& out, std::string& err) {
  std::string d;
  if (!ReadFileBytes(path, d)) {
    err = "Could not read the file.";
    return false;
  }
  std::wstring lower = path;
  for (auto& c : lower) c = towlower(c);
  bool isObj = lower.size() > 4 && lower.substr(lower.size() - 4) == L".obj";
  std::vector<float> soup;
  if (!(isObj ? ParseOBJ(d, soup) : ParseSTL(d, soup))) {
    err = "No triangles found in the file.";
    return false;
  }
  auto rm = std::make_shared<RawMesh>();
  Weld(soup, *rm);
  if (rm->tris.empty()) {
    err = "No usable triangles found in the file.";
    return false;
  }
  V3 mn{rm->verts[0], rm->verts[1], rm->verts[2]}, mx = mn;
  for (size_t i = 0; i < rm->verts.size(); i += 3) {
    V3 p{rm->verts[i], rm->verts[i + 1], rm->verts[i + 2]};
    mn = Min3(mn, p);
    mx = Max3(mx, p);
  }
  V3 size = mx - mn;
  for (int k = 0; k < 3; k++)
    if (size[k] < 1e-6f) size[k] = 1e-6f;
  for (size_t i = 0; i < rm->verts.size(); i += 3) {
    rm->verts[i] = (rm->verts[i] - (mn.x + mx.x) / 2) / size.x;
    rm->verts[i + 1] = (rm->verts[i + 1] - (mn.y + mx.y) / 2) / size.y;
    rm->verts[i + 2] = (rm->verts[i + 2] - mn.z) / size.z;
  }
  out = Object();
  out.id = NewId();
  out.type = ShapeType::Imported;
  size_t slash = path.find_last_of(L"\\/");
  std::wstring fname = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
  char nameBuf[256];
  WideCharToMultiByte(CP_UTF8, 0, fname.c_str(), -1, nameBuf, sizeof nameBuf, nullptr, nullptr);
  out.name = nameBuf;
  memcpy(out.color, GetShapeInfo(ShapeType::Imported).color, sizeof out.color);
  out.scale = size;
  out.mesh = rm;
  auto g = GetGeom(out);
  if (!g->solidOk) err = "Note: this mesh has gaps, so it can be exported but not grouped.";
  return true;
}

// ---------------------------------------------------------------- break apart
Manifold WorldSolid(Object& o) {
  auto g = GetGeom(o);
  if (!g->solidOk) return Manifold();
  return g->man.Transform(ToMat34(o.Matrix()));
}

Object ObjectFromSolid(const Manifold& m, const Object& like, const std::string& name) {
  MeshGL mg = m.GetMeshGL();
  auto rm = std::make_shared<RawMesh>();
  size_t nv = mg.vertProperties.size() / mg.numProp;
  rm->verts.resize(nv * 3);
  for (size_t i = 0; i < nv; i++)
    for (int k = 0; k < 3; k++) rm->verts[i * 3 + k] = mg.vertProperties[i * mg.numProp + k];
  rm->tris = mg.triVerts;
  Box b = m.BoundingBox();
  vec3 size = b.Size(), c = b.Center();
  for (int k = 0; k < 3; k++)
    if (size[k] < 1e-6) size[k] = 1e-6;
  for (size_t i = 0; i < nv; i++) {
    rm->verts[i * 3] = (float)((rm->verts[i * 3] - c.x) / size.x);
    rm->verts[i * 3 + 1] = (float)((rm->verts[i * 3 + 1] - c.y) / size.y);
    rm->verts[i * 3 + 2] = (float)((rm->verts[i * 3 + 2] - b.min.z) / size.z);
  }
  Object o;
  o.id = NewId();
  o.type = ShapeType::Imported;
  o.name = name;
  memcpy(o.color, like.color, sizeof o.color);
  o.hole = like.hole;
  o.mesh = rm;
  o.pos = {(float)c.x, (float)c.y, (float)b.min.z};
  o.scale = {(float)size.x, (float)size.y, (float)size.z};
  return o;
}

// Planes of the faces that meet at sharp inside (concave) edges, with how many such edges lie in each.
struct CutPlane {
  vec3 n;
  double d;
  int edges;
};
static std::vector<CutPlane> InsideCornerPlanes(const Manifold& m, int* edgeCount = nullptr) {
  MeshGL mg = m.GetMeshGL();
  size_t nv = mg.vertProperties.size() / mg.numProp, nt = mg.triVerts.size() / 3;
  std::vector<vec3> P(nv);
  for (size_t i = 0; i < nv; i++)
    P[i] = {mg.vertProperties[i * mg.numProp], mg.vertProperties[i * mg.numProp + 1], mg.vertProperties[i * mg.numProp + 2]};
  std::map<std::tuple<long long, long long, long long>, uint32_t> weld;
  std::vector<uint32_t> id(nv);
  for (size_t i = 0; i < nv; i++)
    id[i] = weld.emplace(std::make_tuple(llround(P[i].x * 1e5), llround(P[i].y * 1e5), llround(P[i].z * 1e5)), (uint32_t)i)
                .first->second;
  std::vector<vec3> N(nt);
  for (size_t t = 0; t < nt; t++) {
    vec3 a = P[mg.triVerts[t * 3]], b = P[mg.triVerts[t * 3 + 1]], c = P[mg.triVerts[t * 3 + 2]];
    vec3 n = la::cross(b - a, c - a);
    double l = la::length(n);
    N[t] = l > 1e-15 ? n / l : vec3(0, 0, 0);
  }
  std::map<std::pair<uint32_t, uint32_t>, std::vector<std::pair<int, uint32_t>>> edges;
  for (size_t t = 0; t < nt; t++)
    for (int k = 0; k < 3; k++) {
      uint32_t a = id[mg.triVerts[t * 3 + k]], b = id[mg.triVerts[t * 3 + (k + 1) % 3]], c = mg.triVerts[t * 3 + (k + 2) % 3];
      edges[{std::min(a, b), std::max(a, b)}].push_back({(int)t, c});
    }
  Box bb = m.BoundingBox();
  double scale = std::max(1e-3, la::length(bb.Size()));
  const double sharp = cos(30.0 * 3.14159265358979 / 180);
  std::map<std::tuple<long, long, long, long>, CutPlane> planes;
  int count = 0;
  for (auto& [e, ts] : edges) {
    if (ts.size() != 2) continue;
    int A = ts[0].first, B = ts[1].first;
    vec3 p0 = P[e.first], p1 = P[e.second];
    if (la::dot(N[A], N[B]) >= sharp || la::dot(N[A], P[ts[1].second] - p0) <= 1e-6 * scale) continue;
    if (la::length(p1 - p0) < scale * 0.002) continue;  // hairline edges from rounding are not corners
    count++;
    for (int T : {A, B}) {
      vec3 n = N[T];
      // snap nearly-straight directions (rounding in stored meshes tilts them a hair)
      for (int k = 0; k < 3; k++)
        if (fabs(n[k]) < 2e-3) n[k] = 0;
      n = la::normalize(n);
      double d = (la::dot(n, p0) + la::dot(n, p1)) / 2;
      if (n.x < -1e-6 || (fabs(n.x) <= 1e-6 && (n.y < -1e-6 || (fabs(n.y) <= 1e-6 && n.z < 0)))) n = -n, d = -d;
      auto key = std::make_tuple(lround(n.x * 1000), lround(n.y * 1000), lround(n.z * 1000), lround(d / scale * 2000));
      auto it = planes.find(key);
      if (it == planes.end()) planes[key] = {n, d, 1};
      else it->second.edges++;
      (void)p1;
    }
  }
  if (edgeCount) *edgeCount = count;
  std::vector<CutPlane> out;
  for (auto& [k, p] : planes) out.push_back(p);
  std::sort(out.begin(), out.end(), [](const CutPlane& a, const CutPlane& b) { return a.edges > b.edges; });
  return out;
}

static int InsideCornerCount(const Manifold& m) {
  int c = 0;
  InsideCornerPlanes(m, &c);
  return c;
}

// Cuts a solid into pieces without inside corners. Each step tries the planes that clear the most
// inside corners and keeps the cut that leaves the fewest behind.
static void CutAtInsideCorners(const Manifold& m, std::vector<Manifold>& out, int depth, bool& tooMany) {
  if (tooMany) return;
  auto planes = InsideCornerPlanes(m);
  if (planes.empty()) {
    out.push_back(m);
    return;
  }
  if (depth > 12 || out.size() > 40) {
    tooMany = true;
    return;
  }
  double V = m.Volume();
  long long bestScore = 1LL << 40;
  std::pair<Manifold, Manifold> best;
  bool found = false;
  for (size_t i = 0; i < planes.size() && i < 8; i++) {
    auto sp = m.SplitByPlane(planes[i].n, planes[i].d);
    if (sp.first.Volume() < V * 1e-4 || sp.second.Volume() < V * 1e-4) continue;  // cuts nothing off
    long long score = (long long)(InsideCornerCount(sp.first) + InsideCornerCount(sp.second)) * 1000 +
                 (long long)(sp.first.Decompose().size() + sp.second.Decompose().size());
    if (score < bestScore) bestScore = score, best = sp, found = true;
  }
  if (!found) {
    out.push_back(m);
    return;
  }
  for (auto* side : {&best.first, &best.second})
    for (auto& piece : side->Decompose()) CutAtInsideCorners(piece, out, depth + 1, tooMany);
}

// Rounds vertex positions to a fine grid, so faces that should line up do (meshes stored as 32-bit
// floats are off by a few millionths of a mm, which leaves hair-thin ledges when cutting).
static Manifold RoundPositions(const Manifold& m, double grid) {
  MeshGL mg = m.GetMeshGL();
  for (size_t i = 0; i < mg.vertProperties.size(); i += mg.numProp)
    for (int k = 0; k < 3; k++) mg.vertProperties[i + k] = (float)(std::round(mg.vertProperties[i + k] / grid) * grid);
  Manifold r(mg);
  return r.Status() == Manifold::Error::NoError && !r.IsEmpty() ? r : m;
}

std::vector<Manifold> BreakApart(const Manifold& input, int& how) {
  how = 0;
  if (input.IsEmpty()) return {input};
  Manifold m = RoundPositions(input, 1e-4);
  double total = m.Volume();
  auto byVolume = [](std::vector<Manifold>& v) {
    std::sort(v.begin(), v.end(), [](const Manifold& a, const Manifold& b) { return a.Volume() > b.Volume(); });
  };
  // 1. pieces that don't touch
  std::vector<Manifold> parts = m.Decompose();
  if (parts.size() > 1) {
    how = 1;
    byVolume(parts);
    return parts;
  }
  // 2. one fused piece: cut it at its inside corners along the faces that run into them
  std::vector<Manifold> out;
  bool tooMany = false;
  CutAtInsideCorners(m, out, 0, tooMany);
  if (tooMany) {
    how = -1;
    return {m};
  }
  std::vector<Manifold> keep;
  for (auto& p : out)
    if (p.Volume() > total * 1e-4) keep.push_back(p);
  if (keep.size() < 2) return {m};
  how = 2;
  byVolume(keep);
  return keep;
}

// ---------------------------------------------------------------- basic shape fitting
// envelope mode: find the basic shape that holds all of `m` with the least extra (the extra is holes)
static bool FitCore(const Manifold& m, bool envelope, Object& best, double& bestErr) {
  bestErr = 1e30;
  if (m.IsEmpty()) return false;
  double V = m.Volume();
  if (V <= 1e-9) return false;
  MeshGL mg = m.GetMeshGL();
  size_t nv = mg.vertProperties.size() / mg.numProp, nt = mg.triVerts.size() / 3;
  auto Pt = [&](size_t i) {
    return vec3(mg.vertProperties[i * mg.numProp], mg.vertProperties[i * mg.numProp + 1], mg.vertProperties[i * mg.numProp + 2]);
  };
  // dominant face directions, weighted by area
  std::map<std::tuple<long, long, long>, std::pair<vec3, double>> bins;
  for (size_t t = 0; t < nt; t++) {
    vec3 a = Pt(mg.triVerts[t * 3]), b = Pt(mg.triVerts[t * 3 + 1]), c = Pt(mg.triVerts[t * 3 + 2]);
    vec3 n = la::cross(b - a, c - a);
    double l = la::length(n);
    if (l < 1e-12) continue;
    n /= l;
    // n and -n are the same direction
    if (n.x < -1e-6 || (fabs(n.x) <= 1e-6 && (n.y < -1e-6 || (fabs(n.y) <= 1e-6 && n.z < 0)))) n = -n;
    auto key = std::make_tuple(lround(n.x * 200), lround(n.y * 200), lround(n.z * 200));
    auto& bin = bins[key];
    bin.first = n, bin.second += l / 2;
  }
  std::vector<std::pair<vec3, double>> dirs;
  for (auto& [k, v] : bins) dirs.push_back(v);
  std::sort(dirs.begin(), dirs.end(), [](auto& a, auto& b) { return a.second > b.second; });
  std::vector<std::array<vec3, 3>> frames;
  auto addFrame = [&](vec3 A, vec3 B) {
    A = la::normalize(A);
    B = la::normalize(B - A * la::dot(A, B));
    vec3 C = la::cross(A, B);
    // order and sign the axes to be as close to world X, Y, Z as possible (fewer odd rotations)
    std::array<vec3, 3> ax{A, B, C}, f;
    vec3 world[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    bool used[3] = {false, false, false};
    for (int w : {2, 0, 1}) {
      int best = -1;
      double bd = -1;
      for (int i = 0; i < 3; i++)
        if (!used[i] && fabs(la::dot(ax[i], world[w])) > bd) bd = fabs(la::dot(ax[i], world[w])), best = i;
      used[best] = true;
      f[w] = la::dot(ax[best], world[w]) < 0 ? -ax[best] : ax[best];
    }
    if (la::dot(la::cross(f[0], f[1]), f[2]) < 0) f[1] = -f[1];
    frames.push_back(f);
  };
  addFrame({1, 0, 0}, {0, 1, 0});  // world axes
  if (!dirs.empty()) {
    vec3 A = dirs[0].first;
    bool got = false;
    for (size_t i = 1; i < dirs.size() && !got; i++)
      if (fabs(la::dot(dirs[i].first, A)) < 0.02) addFrame(A, dirs[i].first), got = true;
    if (!got) {
      vec3 helper = fabs(A.z) < 0.9 ? vec3(0, 0, 1) : vec3(1, 0, 0);
      addFrame(A, la::cross(A, helper));
    }
  }
  // the 24 rotations that map the unit box onto itself (signed axis permutations, det +1)
  std::vector<mat3> rots;
  int perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
  for (auto& pm : perms)
    for (int sg = 0; sg < 8; sg++) {
      mat3 r(0.0);
      for (int i = 0; i < 3; i++) r[i][pm[i]] = (sg >> i) & 1 ? -1 : 1;  // column i -> axis pm[i]
      if (la::determinant(r) > 0) rots.push_back(r);
    }
  struct Cand {
    ShapeType t;
    double fill;  // volume / bounding box volume
    bool symZ;    // looks the same turned about its own Z (only 3 orientations needed)
  };
  const double pi = 3.14159265358979;
  Cand cands[] = {{ShapeType::Box, 1.0, true},           {ShapeType::Cylinder, pi / 4, true},
                  {ShapeType::Sphere, pi / 6, true},      {ShapeType::HalfSphere, pi / 6, false},
                  {ShapeType::Cone, pi / 12, false},      {ShapeType::Pyramid, 1.0 / 3, false},
                  {ShapeType::Wedge, 0.5, false},         {ShapeType::Roof, 0.5, false}};
  for (auto& F : frames) {
    mat3 R(F[0], F[1], F[2]);  // frame -> world
    vec3 lo(1e30), hi(-1e30);
    for (size_t i = 0; i < nv; i++) {
      vec3 p = Pt(i), l(la::dot(p, F[0]), la::dot(p, F[1]), la::dot(p, F[2]));
      lo = la::min(lo, l), hi = la::max(hi, l);
    }
    vec3 S = hi - lo, c = (lo + hi) * 0.5;
    double boxV = S.x * S.y * S.z;
    if (boxV <= 1e-12) continue;
    for (auto& cd : cands) {
      // quick check: the shape's share of its box must match before trying it for real
      double fill = V / boxV;
      if (envelope ? (fill > cd.fill * 1.02 + 0.005 || fill < cd.fill * 0.5) : fabs(fill - cd.fill) > 0.06 * cd.fill + 0.01)
        continue;
      Object proto = MakeShape(cd.t);
      if (cd.t == ShapeType::Cylinder || cd.t == ShapeType::Cone) proto.params.sides = 64;
      if (cd.t == ShapeType::Sphere || cd.t == ShapeType::HalfSphere) proto.params.sides = 48;
      InvalidateGeom(proto);
      for (size_t ri = 0; ri < rots.size(); ri++) {
        const mat3& Q = rots[ri];
        // symmetric shapes: only which frame axis their Z goes to matters
        if (cd.symZ) {
          bool dup = false;
          for (size_t rj = 0; rj < ri && !dup; rj++)
            dup = fabs(la::dot(rots[rj][2], Q[2])) > 0.5;
          if (dup) continue;
        }
        // the shape's own size along its axes
        vec3 s;
        for (int i = 0; i < 3; i++) s[i] = fabs(la::dot(Q[i], S));
        // world matrix: frame rotation * (box centre) * Q * (centre the unit shape) * scale
        mat3 RQ = la::mul(R, Q);
        vec3 t = la::mul(R, c) - la::mul(RQ, vec3(0, 0, 0.5 * s.z));
        M4 M;
        for (int col = 0; col < 3; col++)
          for (int row = 0; row < 3; row++) M.at(row, col) = (float)(RQ[col][row] * s[col]);
        M.at(0, 3) = (float)t.x, M.at(1, 3) = (float)t.y, M.at(2, 3) = (float)t.z;
        Object o = proto;
        o.SetMatrix(M);
        Manifold cm = GetGeom(o)->man.Transform(ToMat34(o.Matrix()));
        double cv = cm.Volume();
        if (envelope ? cv < V * 0.995 : fabs(cv - V) > V * 0.06) continue;
        double inter = (m ^ cm).Volume();
        double err = envelope ? (V - inter) / V * 20 + (cv - inter) / V  // material left outside counts most
                              : (V + cv - 2 * inter) / V;
        if (err < bestErr) bestErr = err, best = o;
      }
    }
  }
  return bestErr < 1e29;
}

bool FitBasicShape(const Manifold& m, const Object& like, Object& out, double* errOut, double tolerance) {
  Object best;
  double bestErr;
  if (!FitCore(m, false, best, bestErr) || bestErr > tolerance) return false;
  out = best;
  out.id = NewId();
  out.name = like.name;
  memcpy(out.color, like.color, sizeof out.color);
  out.hole = like.hole;
  if (errOut) *errOut = bestErr;
  return true;
}

bool FitPart(const Manifold& m, const Object& like, Object& out) {
  if (FitBasicShape(m, like, out, nullptr, 0.01)) return true;
  // a basic shape with holes in it: the shape plus basic-shape holes, as a group
  Object env;
  double err;
  if (!FitCore(m, true, env, err)) return false;
  double V = m.Volume();
  Manifold envM = GetGeom(env)->man.Transform(ToMat34(env.Matrix()));
  if ((m - envM).Volume() > V * 0.005) return false;  // the shape doesn't hold the part
  std::vector<Object> kids;
  env.id = NewId();
  memcpy(env.color, like.color, sizeof env.color);
  env.hole = false;
  kids.push_back(env);
  for (auto& h : (envM - m).Decompose()) {
    double hv = h.Volume();
    if (hv < V * 0.001) continue;  // slivers
    Object ho;
    if (!FitBasicShape(h, like, ho, nullptr, 0.04)) return false;
    ho.hole = true;
    ho.name = std::string(GetShapeInfo(ho.type).label) + " hole";
    kids.push_back(ho);
  }
  if (kids.size() < 2) {
    out = env;
    out.name = like.name;
    return true;
  }
  std::string e;
  if (!GroupObjects(kids, out, e, false)) return false;
  // the group must still be the part
  Manifold gm = GetGeom(out)->man.Transform(ToMat34(out.Matrix()));
  double diff = (gm.Volume() + V - 2 * (gm ^ m).Volume()) / V;
  if (diff > 0.02) return false;
  memcpy(out.color, like.color, sizeof out.color);
  out.hole = like.hole;
  return true;
}
