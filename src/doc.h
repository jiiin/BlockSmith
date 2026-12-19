// Document model: objects, cached geometry, grouping (CSG), file I/O.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "json.h"
#include "manifold/manifold.h"
#include "mathx.h"
#include "shapes.h"

struct RawMesh;

struct Geom {
  manifold::Manifold man;
  bool solidOk = false;         // usable in groups / boolean ops
  std::vector<float> verts;     // xyz, local space
  std::vector<uint32_t> tris;
  V3 bmin, bmax;                // local bounds
  manifold::vec3 natural{1, 1, 1};
  std::shared_ptr<RawMesh> src;
  std::vector<float> triColor;  // multicolor groups: rgb per triangle (else empty)
  // GPU buffers, created lazily by the renderer
  unsigned vao = 0, vbo = 0, ebo = 0;
  bool expanded = false;        // drawn with glDrawArrays (per-triangle colors)
  int count = 0;
  float turns = 0;              // threads: turns this geometry was built with
  ~Geom();
};

struct RawMesh {
  std::vector<float> verts;
  std::vector<uint32_t> tris;
};

struct Object {
  uint64_t id = 0;
  std::string name;
  ShapeType type = ShapeType::Box;
  ShapeParams params;
  V3 pos{0, 0, 0};
  V3 rot{0, 0, 0};       // degrees
  V3 scale{20, 20, 20};  // size multiplier (mm for primitives)
  float color[3] = {0.8f, 0.3f, 0.2f};
  bool hole = false;
  bool hidden = false;
  bool locked = false;
  bool multicolor = false;           // groups: keep each part's color
  std::vector<Object> children;      // groups
  std::shared_ptr<RawMesh> mesh;     // imported meshes (normalized)
  std::shared_ptr<Geom> geom;        // cached, rebuilt when null

  M4 Matrix() const;
  void SetMatrix(const M4& m);
};

uint64_t NewId();
Object MakeShape(ShapeType t);
std::shared_ptr<Geom> GetGeom(Object& o);
float ThreadTurns(const Object& o);  // height / pitch, rounded so small drags don't rebuild
void InvalidateGeom(Object& o);
void TrimGeomCache();

// World-space bounds (exact: uses all vertices).
bool WorldBounds(Object& o, V3& mn, V3& mx);
V3 LocalSize(Object& o);  // size of the geometry before scaling

// Grouping
bool GroupObjects(std::vector<Object>& objs, Object& out, std::string& err, bool multicolor = false);
std::vector<Object> UngroupObject(const Object& g);

// Serialization
Json ObjectToJson(const Object& o, bool geomOnly = false);
Object ObjectFromJson(const Json& j);
std::string SceneToString(const std::vector<Object>& objs, const Json& extra);
bool SceneFromString(const std::string& s, std::vector<Object>& objs, Json* extra);

// Mesh files (Z-up, millimetres)
bool ExportMesh(std::vector<Object*>& objs, const std::wstring& path, bool obj, std::string& msg);
bool ImportMesh(const std::wstring& path, Object& out, std::string& err);

// ---- break apart
// The object's solid in world space (empty if it has no solid).
manifold::Manifold WorldSolid(Object& o);
// An Imported object holding a world-space solid, placed where the solid is; takes color / hole from `like`.
Object ObjectFromSolid(const manifold::Manifold& m, const Object& like, const std::string& name);
// Splits a solid into parts. `how` is set to 1 when it had separate pieces, 2 when it was cut where
// parts meet at sharp inward corners (e.g. table legs under a top), 0 when there was nothing to split,
// -1 when it is too detailed to split sensibly. Returns the parts (just the input when not split).
std::vector<manifold::Manifold> BreakApart(const manifold::Manifold& m, int& how);
// Tries to match a world-space solid with one of the basic shapes (box, cylinder, cone, sphere,
// half sphere, wedge, roof, pyramid) in any orientation. On success `out` is that shape, sized and
// placed to cover the solid, and `err` the mismatch as a fraction of the solid's volume.
bool FitBasicShape(const manifold::Manifold& m, const Object& like, Object& out, double* err = nullptr,
                   double tolerance = 0.03);
// FitBasicShape, or else a basic shape with basic-shape holes in it, returned as a group.
bool FitPart(const manifold::Manifold& m, const Object& like, Object& out);

bool ReadFileBytes(const std::wstring& path, std::string& out);
bool WriteFileBytes(const std::wstring& path, const std::string& data);
