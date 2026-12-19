#include "shapes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <map>
#include <memory>

#include "manifold/cross_section.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

using namespace manifold;

static const double kPI = 3.14159265358979323846;

static const ShapeInfo kShapes[] = {
    // id, label, sides, ratio, points, text, ratioLabel, defRatio, defSides, color
    {"box", "Box", false, false, false, false, "", 0, 0, {0.90f, 0.30f, 0.24f}},
    {"cylinder", "Cylinder", true, false, false, false, "", 0, 48, {0.96f, 0.62f, 0.15f}},
    {"sphere", "Sphere", true, false, false, false, "", 0, 48, {0.20f, 0.60f, 0.86f}},
    {"cone", "Cone", true, true, false, false, "Top radius", 0.0f, 48, {0.55f, 0.35f, 0.80f}},
    {"pyramid", "Pyramid", false, false, false, false, "", 0, 0, {0.95f, 0.77f, 0.06f}},
    {"roof", "Roof", false, false, false, false, "", 0, 0, {0.16f, 0.68f, 0.38f}},
    {"wedge", "Wedge", false, false, false, false, "", 0, 0, {0.10f, 0.74f, 0.61f}},
    {"tube", "Tube", true, true, false, false, "Wall", 0.2f, 48, {0.93f, 0.44f, 0.20f}},
    {"torus", "Torus", true, true, false, false, "Thickness", 0.25f, 48, {0.86f, 0.30f, 0.55f}},
    {"halfsphere", "Half Sphere", true, false, false, false, "", 0, 48, {0.36f, 0.74f, 0.94f}},
    {"star", "Star", false, true, true, false, "Inner radius", 0.45f, 0, {0.98f, 0.80f, 0.18f}},
    {"heart", "Heart", false, false, false, false, "", 0, 0, {0.91f, 0.26f, 0.42f}},
    {"prism", "Polygon", true, false, false, false, "", 0, 6, {0.40f, 0.55f, 0.95f}},
    {"text", "Text", false, false, false, true, "", 0, 0, {0.20f, 0.29f, 0.37f}},
    {"group", "Group", false, false, false, false, "", 0, 0, {0.6f, 0.6f, 0.6f}},
    {"imported", "Imported", false, false, false, false, "", 0, 0, {0.55f, 0.62f, 0.68f}},
    {"roundbox", "Rounded Box", true, true, false, false, "Corner radius", 0.2f, 24, {0.30f, 0.70f, 0.45f}},
    {"capsule", "Capsule", true, false, false, false, "", 0, 32, {0.95f, 0.45f, 0.35f}},
    {"gear", "Gear", false, true, true, false, "Tooth depth", 0.2f, 0, {0.55f, 0.60f, 0.68f}},
    {"paraboloid", "Paraboloid", true, false, false, false, "", 0, 48, {0.40f, 0.75f, 0.85f}},
    {"arrow", "Arrow", false, true, false, false, "Shaft width", 0.4f, 0, {0.95f, 0.55f, 0.15f}},
    {"gem", "Gem", true, false, false, false, "", 0, 10, {0.45f, 0.80f, 0.95f}},
    {"crescent", "Crescent", false, true, false, false, "Thickness", 0.35f, 0, {0.98f, 0.85f, 0.30f}},
    {"cross", "Cross", false, true, false, false, "Arm width", 0.34f, 0, {0.85f, 0.25f, 0.30f}},
    {"ring", "Ring", true, true, false, false, "Wall", 0.2f, 64, {0.85f, 0.70f, 0.25f}},
    {"egg", "Egg", true, false, false, false, "", 0, 48, {0.96f, 0.92f, 0.82f}},
    {"thread", "Threaded Rod", true, true, false, false, "Thread depth", 0.10f, 40, {0.62f, 0.66f, 0.72f}},
    {"sketch", "Drawing", false, false, false, false, "", 0, 0, {0.95f, 0.55f, 0.20f}},
};
static_assert(sizeof(kShapes) / sizeof(kShapes[0]) == (int)ShapeType::COUNT, "shape table out of sync");

const ShapeInfo& GetShapeInfo(ShapeType t) { return kShapes[(int)t]; }

ShapeType ShapeFromId(const std::string& id) {
  for (int i = 0; i < (int)ShapeType::COUNT; i++)
    if (id == kShapes[i].id) return (ShapeType)i;
  return ShapeType::Box;
}

ShapeParams DefaultParams(ShapeType t) {
  ShapeParams p;
  const ShapeInfo& s = GetShapeInfo(t);
  if (s.hasSides) p.sides = s.defSides;
  if (s.hasRatio) p.ratio = s.defRatio;
  if (t == ShapeType::Gear) p.points = 16;
  if (t == ShapeType::Sketch) {  // a soft blob until the user draws their own
    std::vector<float> poly;
    for (int i = 0; i < 48; i++) {
      double a = 2 * kPI * i / 48, r = 10 * (1 + 0.18 * sin(3 * a));
      poly.push_back((float)(r * cos(a)));
      poly.push_back((float)(r * sin(a)));
    }
    p.outline.push_back(poly);
  }
  return p;
}

// ---------------------------------------------------------------- fonts
struct FontEntry {
  const char* label;
  const wchar_t* file;
};
static const FontEntry kFonts[] = {
    {"Arial Bold", L"arialbd.ttf"},     {"Arial Black", L"ariblk.ttf"},
    {"Segoe UI Bold", L"segoeuib.ttf"}, {"Impact", L"impact.ttf"},
    {"Comic Sans Bold", L"comicbd.ttf"}, {"Georgia Bold", L"georgiab.ttf"},
    {"Consolas Bold", L"consolab.ttf"}, {"Times New Roman Bold", L"timesbd.ttf"},
    {"Verdana Bold", L"verdanab.ttf"},  {"Courier New Bold", L"courbd.ttf"},
};

const std::vector<std::string>& FontNames() {
  static std::vector<std::string> names = [] {
    std::vector<std::string> v;
    for (auto& f : kFonts) v.push_back(f.label);
    return v;
  }();
  return names;
}

struct LoadedFont {
  std::vector<unsigned char> data;
  stbtt_fontinfo info{};
  bool ok = false;
};

static LoadedFont* GetFont(int idx) {
  static std::map<int, std::unique_ptr<LoadedFont>> cache;
  if (idx < 0 || idx >= (int)(sizeof kFonts / sizeof kFonts[0])) idx = 0;
  auto it = cache.find(idx);
  if (it != cache.end()) return it->second.get();
  auto f = std::make_unique<LoadedFont>();
  wchar_t winDir[260] = L"C:\\Windows";
  size_t n = 0;
  wchar_t* env = nullptr;
  if (_wdupenv_s(&env, &n, L"WINDIR") == 0 && env) {
    wcsncpy_s(winDir, env, _TRUNCATE);
    free(env);
  }
  std::wstring path = std::wstring(winDir) + L"\\Fonts\\" + kFonts[idx].file;
  FILE* fp = _wfopen(path.c_str(), L"rb");
  if (!fp && idx != 0) {
    path = std::wstring(winDir) + L"\\Fonts\\" + kFonts[0].file;
    fp = _wfopen(path.c_str(), L"rb");
  }
  if (fp) {
    fseek(fp, 0, SEEK_END);
    long len = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    f->data.resize(len);
    fread(f->data.data(), 1, len, fp);
    fclose(fp);
    f->ok = stbtt_InitFont(&f->info, f->data.data(), stbtt_GetFontOffsetForIndex(f->data.data(), 0)) != 0;
  }
  LoadedFont* raw = f.get();
  cache[idx] = std::move(f);
  return raw;
}

static std::vector<int> DecodeUtf8(const std::string& s) {
  std::vector<int> out;
  for (size_t i = 0; i < s.size();) {
    unsigned char c = s[i];
    int cp = c, extra = 0;
    if (c >= 0xF0) cp = c & 7, extra = 3;
    else if (c >= 0xE0) cp = c & 15, extra = 2;
    else if (c >= 0xC0) cp = c & 31, extra = 1;
    i++;
    for (int k = 0; k < extra && i < s.size(); k++, i++) cp = (cp << 6) | (s[i] & 63);
    out.push_back(cp);
  }
  return out;
}

// Text in em units (1 em = 1), lying flat, extruded 0.25 em.
static bool BuildText(const ShapeParams& p, Manifold& out) {
  LoadedFont* f = GetFont(p.font);
  if (!f || !f->ok) return false;
  float scale = stbtt_ScaleForMappingEmToPixels(&f->info, 1.0f);
  int ascent, descent, lineGap;
  stbtt_GetFontVMetrics(&f->info, &ascent, &descent, &lineGap);
  double lineH = (ascent - descent + lineGap) * scale;

  Polygons polys;
  double penX = 0, penY = 0;
  int prev = 0;
  for (int cp : DecodeUtf8(p.text)) {
    if (cp == '\n') {
      penX = 0;
      penY -= lineH;
      prev = 0;
      continue;
    }
    int g = stbtt_FindGlyphIndex(&f->info, cp);
    if (prev) penX += stbtt_GetGlyphKernAdvance(&f->info, prev, g) * scale;
    stbtt_vertex* v = nullptr;
    int nv = stbtt_GetGlyphShape(&f->info, g, &v);
    SimplePolygon cur;
    double lx = 0, ly = 0;
    auto P = [&](double x, double y) { return vec2(penX + x * scale, penY + y * scale); };
    for (int i = 0; i < nv; i++) {
      const stbtt_vertex& e = v[i];
      switch (e.type) {
        case STBTT_vmove:
          if (cur.size() > 2) polys.push_back(cur);
          cur.clear();
          cur.push_back(P(e.x, e.y));
          break;
        case STBTT_vline:
          cur.push_back(P(e.x, e.y));
          break;
        case STBTT_vcurve: {
          const int N = 8;
          for (int k = 1; k <= N; k++) {
            double t = (double)k / N, u = 1 - t;
            double x = u * u * lx + 2 * u * t * e.cx + t * t * e.x;
            double y = u * u * ly + 2 * u * t * e.cy + t * t * e.y;
            cur.push_back(P(x, y));
          }
          break;
        }
        case STBTT_vcubic: {
          const int N = 10;
          for (int k = 1; k <= N; k++) {
            double t = (double)k / N, u = 1 - t;
            double x = u * u * u * lx + 3 * u * u * t * e.cx + 3 * u * t * t * e.cx1 + t * t * t * e.x;
            double y = u * u * u * ly + 3 * u * u * t * e.cy + 3 * u * t * t * e.cy1 + t * t * t * e.y;
            cur.push_back(P(x, y));
          }
          break;
        }
      }
      lx = e.x, ly = e.y;
    }
    if (cur.size() > 2) polys.push_back(cur);
    stbtt_FreeShape(&f->info, v);
    int adv, lsb;
    stbtt_GetGlyphHMetrics(&f->info, g, &adv, &lsb);
    penX += adv * scale;
    prev = g;
  }
  if (polys.empty()) return false;
  CrossSection cs(polys, CrossSection::FillRule::NonZero);
  if (cs.IsEmpty()) return false;
  out = Manifold::Extrude(cs.ToPolygons(), 0.25);
  return !out.IsEmpty();
}

// ---------------------------------------------------------------- shapes
static SimplePolygon CirclePoly(double r, int n, double phase = 0) {
  SimplePolygon p;
  for (int i = 0; i < n; i++) {
    double a = phase + 2 * kPI * i / n;
    p.push_back({r * cos(a), r * sin(a)});
  }
  return p;
}

// Turns a triangle profile drawn in XY into a prism lying along Y.
static Manifold ProfileAlongY(const SimplePolygon& prof) {
  return Manifold::Extrude({prof}, 1.0).Rotate(90, 0, 0);
}

bool BuildShape(ShapeType t, const ShapeParams& p, Manifold& out, vec3& natural) {
  int sides = std::max(3, std::min(p.sides, 256));
  double ratio = std::max(0.01, std::min((double)p.ratio, 0.99));
  Manifold m;
  switch (t) {
    case ShapeType::Box: m = Manifold::Cube({1, 1, 1}); break;
    case ShapeType::Cylinder: m = Manifold::Cylinder(1, 0.5, 0.5, sides); break;
    case ShapeType::Sphere: m = Manifold::Sphere(0.5, sides); break;
    case ShapeType::Cone: m = Manifold::Cylinder(1, 0.5, 0.5 * std::min((double)p.ratio, 0.99), sides); break;
    case ShapeType::Pyramid: m = Manifold::Cylinder(1, 0.5, 0, 4).Rotate(0, 0, 45); break;
    case ShapeType::Roof: m = ProfileAlongY({{-0.5, 0}, {0.5, 0}, {0, 0.5}}); break;
    case ShapeType::Wedge: m = ProfileAlongY({{0, 0}, {1, 0}, {0, 1}}); break;
    case ShapeType::Tube: {
      CrossSection ring = CrossSection(CirclePoly(0.5, sides)) -
                          CrossSection(CirclePoly(0.5 * (1 - ratio), sides));
      m = Manifold::Extrude(ring.ToPolygons(), 1.0);
      break;
    }
    case ShapeType::Torus: {
      double r = 0.5 * std::min(ratio, 0.95);  // tube radius
      SimplePolygon c = CirclePoly(r, std::max(12, sides / 2));
      for (auto& v : c) v.x += 0.5 - r;
      m = Manifold::Revolve({c}, sides);
      break;
    }
    case ShapeType::HalfSphere:
      m = Manifold::Sphere(0.5, sides) ^ Manifold::Cube({2, 2, 1}).Translate({-1, -1, 0});
      break;
    case ShapeType::Star: {
      int n = std::max(3, std::min(p.points, 40));
      SimplePolygon s;
      for (int i = 0; i < 2 * n; i++) {
        double r = (i % 2) ? 0.5 * ratio : 0.5;
        double a = kPI / 2 + kPI * i / n;
        s.push_back({r * cos(a), r * sin(a)});
      }
      m = Manifold::Extrude({s}, 0.2);
      break;
    }
    case ShapeType::Heart: {
      SimplePolygon s;
      const int N = 96;
      for (int i = 0; i < N; i++) {
        double a = 2 * kPI * i / N;
        double x = 16 * pow(sin(a), 3);
        double y = 13 * cos(a) - 5 * cos(2 * a) - 2 * cos(3 * a) - cos(4 * a);
        s.push_back({x, y});
      }
      m = Manifold::Extrude({s}, 6.0);
      break;
    }
    case ShapeType::Prism:
      m = Manifold::Extrude({CirclePoly(0.5, sides, kPI / 2)}, 1.0);
      break;
    case ShapeType::Text:
      if (!BuildText(p, m)) return false;
      break;
    case ShapeType::RoundBox: {
      double r = 0.5 * std::min(ratio, 0.98);
      int seg = std::max(8, sides / 2);
      std::vector<Manifold> corners;
      for (int i = 0; i < 8; i++)
        corners.push_back(Manifold::Sphere(r, seg).Translate(
            {(i & 1) ? 0.5 - r : -0.5 + r, (i & 2) ? 0.5 - r : -0.5 + r, (i & 4) ? 1 - r : r}));
      m = Manifold::Hull(corners);
      break;
    }
    case ShapeType::Capsule:
      m = Manifold::Hull({Manifold::Sphere(0.5, sides).Translate({0, 0, 0.5}),
                          Manifold::Sphere(0.5, sides).Translate({0, 0, 1.5})});
      break;
    case ShapeType::Gear: {
      int n = std::max(6, std::min(p.points, 80));
      double ro = 0.5, rr = 0.5 * (1 - std::min(ratio, 0.6));
      SimplePolygon s;
      for (int i = 0; i < n; i++) {
        double a = 2 * kPI * i / n, step = 2 * kPI / n;
        s.push_back({rr * cos(a), rr * sin(a)});
        s.push_back({ro * cos(a + step * 0.2), ro * sin(a + step * 0.2)});
        s.push_back({ro * cos(a + step * 0.45), ro * sin(a + step * 0.45)});
        s.push_back({rr * cos(a + step * 0.65), rr * sin(a + step * 0.65)});
      }
      m = Manifold::Extrude({s}, 0.25);
      break;
    }
    case ShapeType::Paraboloid: {
      SimplePolygon prof{{0, 0}, {0.5, 0}};
      for (int i = 24; i >= 0; i--) {
        double r = 0.5 * i / 24;
        prof.push_back({r, 1 - 4 * r * r});
      }
      prof.pop_back();
      prof.push_back({0, 1});
      m = Manifold::Revolve({prof}, sides);
      break;
    }
    case ShapeType::Arrow: {
      double w = 0.5 * std::max(0.1, std::min(ratio, 0.9));
      SimplePolygon s{{-0.5, -w / 2}, {0.1, -w / 2}, {0.1, -0.5}, {0.5, 0}, {0.1, 0.5}, {0.1, w / 2}, {-0.5, w / 2}};
      m = Manifold::Extrude({s}, 0.2);
      break;
    }
    case ShapeType::Gem: {
      int n = std::max(5, std::min(sides, 32));
      Manifold point = Manifold::Cylinder(0.6, 0.5, 0.0, n).Rotate(180, 0, 0).Translate({0, 0, 0.6});
      m = point + Manifold::Cylinder(0.22, 0.5, 0.3, n).Translate({0, 0, 0.6});
      break;
    }
    case ShapeType::Crescent: {
      double t = std::max(0.1, std::min(ratio, 0.9));
      CrossSection c = CrossSection(CirclePoly(0.5, 96)) -
                       CrossSection(CirclePoly(0.45, 96)).Translate({0.5 * t + 0.1, 0.1});
      m = Manifold::Extrude(c.ToPolygons(), 0.2);
      break;
    }
    case ShapeType::Cross: {
      double w = 0.5 * std::max(0.1, std::min(ratio, 0.95));
      SimplePolygon s{{-w, -0.5}, {w, -0.5}, {w, -w}, {0.5, -w}, {0.5, w}, {w, w},
                      {w, 0.5},  {-w, 0.5}, {-w, w}, {-0.5, w}, {-0.5, -w}, {-w, -w}};
      m = Manifold::Extrude({s}, 0.2);
      break;
    }
    case ShapeType::Ring: {
      // finger-ring style band: rounded outside
      double wall = 0.5 * std::max(0.05, std::min(ratio, 0.6));
      // keep only the outer half-round plus the flat inside
      SimplePolygon band{{0.5 - wall, 0}};
      for (int i = 0; i <= 16; i++) {
        double a = -kPI / 2 + kPI * i / 16;
        band.push_back({0.5 - wall + wall * cos(a), 0.175 + 0.175 * sin(a)});
      }
      m = Manifold::Revolve({band}, sides);
      break;
    }
    case ShapeType::Thread: {
      // Single-start right-hand V thread. The cross-section's radius follows the thread
      // profile around one revolution; twisting it as it is extruded sweeps a true helix.
      double turns = std::max(0.5, std::min((double)p.turns, 400.0));
      double depth = 0.5 * std::max(0.02, std::min(ratio, 0.4)) * 2;  // radial depth (diameter = 1)
      double rMax = 0.5, rMin = rMax - depth;
      int n = std::max(24, std::min(sides, 96));
      SimplePolygon cs;
      for (int i = 0; i < n; i++) {
        double u = 1.0 - (double)i / n;  // position along one pitch
        // trapezoid profile: flank up, flat crest, flank down, flat root
        double f = u < 0.4 ? u / 0.4 : u < 0.5 ? 1 : u < 0.9 ? 1 - (u - 0.5) / 0.4 : 0;
        double r = rMin + depth * f, a = 2 * kPI * i / n;
        cs.push_back({r * cos(a), r * sin(a)});
      }
      int slices = (int)std::ceil(turns * std::max(12, n / 2));
      m = Manifold::Extrude({cs}, 1.0, slices, 360.0 * turns);
      // chamfer both ends so the thread starts cleanly
      double cz = std::min(0.25, 0.5 / turns);
      Manifold body = Manifold::Cylinder(cz, rMin - depth * 0.2, rMax, n) +
                      Manifold::Cylinder(1 - 2 * cz, rMax, rMax, n).Translate({0, 0, cz}) +
                      Manifold::Cylinder(cz, rMax, rMin - depth * 0.2, n).Translate({0, 0, 1 - cz});
      m = m ^ body;
      break;
    }
    case ShapeType::Sketch: {
      Polygons polys;
      for (auto& o : p.outline) {
        SimplePolygon sp;
        for (size_t i = 0; i + 1 < o.size(); i += 2) sp.push_back({o[i], o[i + 1]});
        if (sp.size() >= 3) polys.push_back(sp);
      }
      CrossSection cs(polys, CrossSection::FillRule::EvenOdd);
      if (cs.IsEmpty()) return false;
      m = Manifold::Extrude(cs.ToPolygons(), 1.0);
      break;
    }
    case ShapeType::Egg: {
      SimplePolygon prof{{0, 0}};
      const int N = 40;
      for (int i = 1; i < N; i++) {
        double t = kPI * i / N;  // 0 = bottom, pi = top
        double z = 0.5 - 0.5 * cos(t);
        double r = 0.5 * sin(t) * (1 - 0.18 * (z - 0.5));
        prof.push_back({r, z * 1.3});
      }
      prof.push_back({0, 1.3});
      m = Manifold::Revolve({prof}, sides);
      break;
    }
    default:
      return false;
  }
  if (m.IsEmpty()) return false;
  Box b = m.BoundingBox();
  vec3 s = b.Size(), c = b.Center();
  m = m.Translate({-c.x, -c.y, -b.min.z}).Scale({1 / s.x, 1 / s.y, 1 / s.z});
  if (t == ShapeType::Text) {
    natural = s;  // em units: 1 em = 20 mm by default
  } else {
    double k = std::max(s.x, s.y);
    natural = s / k;
    if (t == ShapeType::Pyramid) natural = vec3(1, 1, 1);
  }
  out = m;
  return true;
}

bool SketchOutline(const std::vector<std::pair<float, float>>& pts, bool closed, float thickness,
                   std::vector<std::vector<float>>& out) {
  out.clear();
  CrossSection cs;
  if (closed) {
    if (pts.size() < 3) return false;
    SimplePolygon sp;
    for (auto& [x, y] : pts) sp.push_back({x, y});
    cs = CrossSection(Polygons{sp}, CrossSection::FillRule::EvenOdd);
  } else {
    if (pts.size() < 2 || thickness <= 0) return false;
    // a round-ended stroke: hull of two circles per segment, all unioned
    double r = thickness / 2;
    int seg = 16;
    std::vector<CrossSection> parts;
    for (size_t i = 0; i + 1 < pts.size(); i++) {
      vec2 a{pts[i].first, pts[i].second}, b{pts[i + 1].first, pts[i + 1].second};
      if (la::length(b - a) < 1e-6) continue;
      parts.push_back(CrossSection::Hull({CrossSection::Circle(r, seg).Translate(a), CrossSection::Circle(r, seg).Translate(b)}));
    }
    if (parts.empty()) return false;
    cs = CrossSection::BatchBoolean(parts, OpType::Add);
  }
  cs = cs.Simplify(1e-4);
  if (cs.IsEmpty() || cs.Area() < 1e-4) return false;
  for (auto& poly : cs.ToPolygons()) {
    std::vector<float> f;
    for (auto& v : poly) f.push_back((float)v.x), f.push_back((float)v.y);
    out.push_back(f);
  }
  return !out.empty();
}
