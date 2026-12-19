#include "library.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <cstring>

// ------------------------------------------------------------------ helpers
std::wstring Widen(const std::string& s) {
  if (s.empty()) return {};
  int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
  std::wstring w(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n);
  return w;
}

std::string Narrow(const std::wstring& w) {
  if (w.empty()) return {};
  int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
  std::string s(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), &s[0], n, nullptr, nullptr);
  return s;
}

namespace {

const float kRed[3] = {0.90f, 0.30f, 0.24f}, kOrange[3] = {0.96f, 0.62f, 0.15f}, kYellow[3] = {0.98f, 0.82f, 0.18f},
            kGreen[3] = {0.16f, 0.68f, 0.38f}, kDarkGreen[3] = {0.10f, 0.50f, 0.25f}, kBlue[3] = {0.20f, 0.60f, 0.86f},
            kNavy[3] = {0.20f, 0.29f, 0.45f}, kPurple[3] = {0.55f, 0.35f, 0.80f}, kPink[3] = {0.91f, 0.36f, 0.62f},
            kBrown[3] = {0.55f, 0.36f, 0.25f}, kBlack[3] = {0.15f, 0.16f, 0.18f}, kWhite[3] = {0.95f, 0.95f, 0.95f},
            kSteel[3] = {0.62f, 0.66f, 0.72f}, kGold[3] = {0.88f, 0.70f, 0.22f}, kSky[3] = {0.55f, 0.80f, 0.95f};

Object S(ShapeType t, V3 size, V3 pos = {0, 0, 0}, const float* col = nullptr, V3 rot = {0, 0, 0}) {
  Object o = MakeShape(t);
  o.scale = size;
  o.pos = pos;
  o.rot = rot;
  if (col) memcpy(o.color, col, sizeof o.color);
  return o;
}
Object H(Object o) {  // as a hole
  o.hole = true;
  return o;
}
Object Ratio(Object o, float r) {
  o.params.ratio = r;
  InvalidateGeom(o);
  return o;
}
Object Sides(Object o, int n) {
  o.params.sides = n;
  InvalidateGeom(o);
  return o;
}
Object Points(Object o, int n) {
  o.params.points = n;
  InvalidateGeom(o);
  return o;
}
// hexagon with the given width across flats
Object Hex(float flats, float h, V3 pos = {0, 0, 0}, const float* col = nullptr) {
  return Sides(S(ShapeType::Prism, {flats, flats / 0.8660254f, h}, pos, col), 6);
}
Object Txt(const std::string& t, V3 size, V3 pos = {0, 0, 0}, const float* col = nullptr) {
  Object o = MakeShape(ShapeType::Text);
  o.params.text = t;
  InvalidateGeom(o);
  o.scale = size;
  o.pos = pos;
  if (col) memcpy(o.color, col, sizeof o.color);
  return o;
}
Object Letter(const std::string& t) {
  Object o = MakeShape(ShapeType::Text);
  o.params.text = t;
  o.name = t;
  InvalidateGeom(o);
  auto g = GetGeom(o);
  o.scale = {(float)g->natural.x * 20, (float)g->natural.y * 20, 5};
  return o;
}
Object G(const char* name, std::vector<Object> parts, bool multicolor = false) {
  Object g;
  std::string err;
  if (!GroupObjects(parts, g, err, multicolor)) return parts[0];
  g.name = name;
  return g;
}
Object Named(Object o, const char* name) {
  o.name = name;
  return o;
}

struct Builder {
  std::vector<LibCategory> cats;
  LibCategory* cur = nullptr;
  void Cat(const char* name, const char* icon) {
    cats.push_back({name, icon});
    cur = &cats.back();
  }
  void Add(const std::string& name, std::function<Object()> f) {
    LibItem it;
    it.name = name;
    it.key = "b:" + cur->name + "/" + name;
    it.make = [f, name] {
      Object o = f();
      V3 mn, mx;
      if (WorldBounds(o, mn, mx)) o.pos.z -= mn.z;  // rest on the workplane
      if (o.name.empty() || o.name == "Group" || o.name == "Multicolor group") o.name = name;
      return o;
    };
    cur->items.push_back(std::move(it));
  }
};

// ---- built-in content
void BasicShapes(Builder& b) {
  b.Cat("Basic Shapes", "[]");
  const ShapeType order[] = {ShapeType::Box,      ShapeType::Cylinder,   ShapeType::Sphere,  ShapeType::Cone,
                             ShapeType::Pyramid,  ShapeType::Roof,       ShapeType::Wedge,   ShapeType::Tube,
                             ShapeType::Torus,    ShapeType::HalfSphere, ShapeType::RoundBox, ShapeType::Capsule,
                             ShapeType::Paraboloid, ShapeType::Egg,      ShapeType::Gem,     ShapeType::Ring,
                             ShapeType::Prism,    ShapeType::Star,       ShapeType::Heart,   ShapeType::Crescent,
                             ShapeType::Cross,    ShapeType::Arrow,      ShapeType::Gear,    ShapeType::Text};
  for (ShapeType t : order) b.Add(GetShapeInfo(t).label, [t] { return MakeShape(t); });
  b.Add("Box hole", [] { return H(MakeShape(ShapeType::Box)); });
  b.Add("Cylinder hole", [] { return H(MakeShape(ShapeType::Cylinder)); });
  b.Add("Sphere hole", [] { return H(MakeShape(ShapeType::Sphere)); });
  b.Add("Cone hole", [] { return H(MakeShape(ShapeType::Cone)); });
  b.Add("Polygon hole", [] { return H(MakeShape(ShapeType::Prism)); });
}

void Letters(Builder& b) {
  b.Cat("Letters & Numbers", "Ab");
  for (char c = 'A'; c <= 'Z'; c++) {
    std::string s(1, c);
    b.Add(s, [s] { return Letter(s); });
  }
  for (char c = '0'; c <= '9'; c++) {
    std::string s(1, c);
    b.Add(s, [s] { return Letter(s); });
  }
  for (char c = 'a'; c <= 'z'; c++) {
    std::string s(1, c);
    b.Add(std::string("lower ") + s, [s] { return Letter(s); });
  }
  const char* sym[] = {"!", "?", "&", "#", "@", "+", "-", "=", "%", "$", "*", "/", ".", ":"};
  for (const char* c : sym) {
    std::string s = c;
    b.Add(s, [s] { return Letter(s); });
  }
}

// ---- threaded hardware
// ISO metric coarse sizes (mm): thread d, pitch, nut across flats s, nut height m, hex head height k,
// socket-cap head diameter, hex key, washer OD / thickness, typical bolt length
struct Size {
  const char* n;
  float d, p, s, m, k, capD, key, wd, wt, len;
};
const Size kSizes[] = {
    {"M3", 3, 0.5f, 5.5f, 2.4f, 2.0f, 5.5f, 2.5f, 7, 0.5f, 12},
    {"M4", 4, 0.7f, 7, 3.2f, 2.8f, 7, 3, 9, 0.8f, 16},
    {"M5", 5, 0.8f, 8, 4.0f, 3.5f, 8.5f, 4, 10, 1.0f, 20},
    {"M6", 6, 1.0f, 10, 5.0f, 4.0f, 10, 5, 12, 1.6f, 25},
    {"M8", 8, 1.25f, 13, 6.5f, 5.3f, 13, 6, 16, 1.6f, 30},
    {"M10", 10, 1.5f, 16, 8.4f, 6.4f, 16, 8, 20, 2.0f, 40},
    {"M12", 12, 1.75f, 18, 10.8f, 7.5f, 18, 10, 24, 2.5f, 50},
};
const float kClear = 0.4f;  // extra diameter on printed internal threads so parts screw together

// External thread: diameter d, pitch p, length L, starting at height z
Object Thr(float d, float p, float L, float z = 0, const float* col = kSteel) {
  Object o = MakeShape(ShapeType::Thread);
  o.params.pitch = p;
  o.params.ratio = 0.55f * p / d;  // thread depth relative to diameter
  InvalidateGeom(o);
  o.scale = {d, d, L};
  o.pos = {0, 0, z};
  if (col) memcpy(o.color, col, sizeof o.color);
  return o;
}
// Internal thread to cut (a hole), slightly oversize, running from z0 to z1
Object ThrHole(const Size& z, float z0, float z1) {
  Object o = Thr(z.d + kClear, z.p, z1 - z0, z0, nullptr);
  o.params.ratio = 0.55f * z.p / (z.d + kClear);
  InvalidateGeom(o);
  return H(o);
}
Object Cyl(float dia, float h, V3 pos = {0, 0, 0}, const float* col = kSteel) {
  return S(ShapeType::Cylinder, {dia, dia, h}, pos, col);
}
// knurled knob (for thumb screws and thumb nuts)
Object Knob(float dia, float h, const float* col = kBlack) {
  return Points(Ratio(S(ShapeType::Gear, {dia, dia, h}, {}, col), 0.08f), std::max(12, (int)(dia * 1.6f)));
}
Object Phillips(float w, float depth, float z) {
  return G("", {H(S(ShapeType::Box, {w, w * 0.18f, depth}, {0, 0, z})), H(S(ShapeType::Box, {w * 0.18f, w, depth}, {0, 0, z}))});
}

void Screws(Builder& b) {
  b.Cat("Screws & Bolts", "Sc");
  for (const Size& z : kSizes) {
    Size m = z;
    float L = m.d < 8 ? 30.f : 50.f;
    b.Add(std::string("Threaded rod ") + m.n, [m, L] { return Thr(m.d, m.p, L); });
  }
  for (const Size& z : kSizes) {
    Size m = z;
    char nm[48];
    snprintf(nm, sizeof nm, "Hex bolt %sx%.0f", m.n, m.len);
    b.Add(nm, [m] { return G("", {Hex(m.s, m.k, {}, kSteel), Thr(m.d, m.p, m.len, m.k - 0.01f)}); });
  }
  for (const Size& z : kSizes) {
    if (z.d > 10) break;
    Size m = z;
    char nm[48];
    snprintf(nm, sizeof nm, "Socket cap screw %sx%.0f", m.n, m.len);
    b.Add(nm, [m] {
      return G("", {Cyl(m.capD, m.d), Thr(m.d, m.p, m.len, m.d - 0.01f), H(Hex(m.key, m.d * 0.6f, {0, 0, -1}))});
    });
  }
  for (int i = 0; i < 4; i++) {
    Size m = kSizes[i];
    char nm[48];
    snprintf(nm, sizeof nm, "Button head screw %sx%.0f", m.n, m.len);
    b.Add(nm, [m] {
      float hd = m.d * 1.75f, hh = m.d * 0.55f;
      return G("", {S(ShapeType::HalfSphere, {hd, hd, hh}, {0, 0, 0}, kSteel, {180, 0, 0}), Thr(m.d, m.p, m.len, -0.01f),
                    H(Hex(m.key, hh * 0.8f, {0, 0, -hh - 1}))});
    });
  }
  for (int i = 0; i < 4; i++) {
    Size m = kSizes[i];
    char nm[48];
    snprintf(nm, sizeof nm, "Flat head screw %sx%.0f", m.n, m.len);
    b.Add(nm, [m] {
      float D = m.d * 2, hh = (D - m.d) / 2;
      return G("", {Ratio(S(ShapeType::Cone, {D, D, hh}, {}, kSteel), m.d / D), Thr(m.d, m.p, m.len - hh, hh - 0.01f),
                    H(Hex(m.key, hh * 0.9f + 1, {0, 0, -1}))});
    });
  }
  for (int i = 0; i < 2; i++) {
    Size m = kSizes[i];
    char nm[48];
    snprintf(nm, sizeof nm, "Pan head Phillips %sx%.0f", m.n, m.len);
    b.Add(nm, [m] {
      float hd = m.d * 2, hh = m.d * 0.7f;
      return G("", {Ratio(S(ShapeType::RoundBox, {hd, hd, hh}, {}, kSteel), 0.35f), Thr(m.d, m.p, m.len, hh - 0.01f),
                    Phillips(hd * 0.6f, hh * 0.5f + 1, -1)});
    });
  }
  for (int i = 0; i < 5; i++) {
    Size m = kSizes[i];
    char nm[48];
    snprintf(nm, sizeof nm, "Set screw %sx%.0f", m.n, m.d * 2);
    b.Add(nm, [m] { return G("", {Thr(m.d, m.p, m.d * 2), H(Hex(m.key, m.d * 0.6f, {0, 0, m.d * 1.4f + 0.01f}))}); });
  }
  for (int i = 1; i < 4; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Thumb screw ") + m.n, [m] {
      float kd = m.d * 3.5f, kh = m.d * 1.2f;
      return G("", {Knob(kd, kh), Thr(m.d, m.p, m.d * 3, kh - 0.01f)}, true);
    });
  }
  for (int i = 3; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Eye bolt ") + m.n, [m] {
      float ring = m.d * 3.2f;
      return G("", {Ratio(S(ShapeType::Torus, {ring, ring, m.d * 1.1f}, {0, m.d * 0.55f, 0}, kSteel, {90, 0, 0}), 0.36f),
                    Thr(m.d, m.p, m.d * 4, ring - m.d * 0.6f)});
    });
  }
  b.Add("Carriage bolt M6x30", [] {
    Size m = kSizes[3];
    return G("", {S(ShapeType::HalfSphere, {13, 13, 3.5f}, {0, 0, 3.5f}, kSteel, {180, 0, 0}),
                  S(ShapeType::Box, {6, 6, 4}, {0, 0, 3.49f}, kSteel), Thr(m.d, m.p, 26, 7.48f)});
  });
  for (int i = 0; i < 2; i++) {
    float d = i ? 5.f : 4.f, L = i ? 40.f : 30.f;
    char nm[48];
    snprintf(nm, sizeof nm, "Wood screw %.0fx%.0f", d, L);
    b.Add(nm, [d, L] {
      float D = d * 2, hh = (D - d) / 2, tip = d * 1.5f;
      Object t = Thr(d, d * 0.45f, L - hh - tip, hh - 0.01f);
      t.params.ratio = 0.16f;
      InvalidateGeom(t);
      return G("", {Ratio(S(ShapeType::Cone, {D, D, hh}, {}, kSteel), d / D), t,
                    Ratio(S(ShapeType::Cone, {d * 0.7f, d * 0.7f, tip}, {0, 0, L - tip - 0.02f}, kSteel), 0.0f),
                    Phillips(D * 0.55f, hh * 0.8f + 1, -1)});
    });
  }
  b.Add("Tripod screw 1/4\"-20", [] {
    return G("", {Knob(22, 6), Thr(6.35f, 1.27f, 10, 5.99f)}, true);
  });
  for (int i = 0; i < 2; i++) {
    float d = i ? 4.f : 3.f;
    char nm[32];
    snprintf(nm, sizeof nm, "Rivet %.0f mm", d);
    b.Add(nm, [d] {
      return G("", {S(ShapeType::HalfSphere, {d * 2, d * 2, d * 0.6f}, {}, kSteel), Cyl(d, d * 3, {0, 0, d * 0.6f - 0.01f})});
    });
  }
}

void Nuts(Builder& b) {
  b.Cat("Nuts & Washers", "Nu");
  for (const Size& z : kSizes) {
    Size m = z;
    b.Add(std::string("Hex nut ") + m.n, [m] { return G("", {Hex(m.s, m.m, {}, kSteel), ThrHole(m, -1, m.m + 1)}); });
  }
  for (int i = 0; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Lock nut (nylon) ") + m.n, [m] {
      float top = m.m * 0.45f;
      return G("", {Hex(m.s, m.m, {}, kSteel), Cyl(m.s * 0.92f, top, {0, 0, m.m - 0.01f}, kBlue),
                    ThrHole(m, -1, m.m + top + 1)},
               true);
    });
  }
  for (int i = 0; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Flange nut ") + m.n, [m] {
      float fl = m.m * 0.3f;
      return G("", {Cyl(m.s * 1.45f, fl), Hex(m.s, m.m, {0, 0, fl - 0.01f}, kSteel), ThrHole(m, -1, m.m + fl + 1)});
    });
  }
  for (int i = 0; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Cap nut ") + m.n, [m] {
      return G("", {Hex(m.s, m.m, {}, kSteel), S(ShapeType::HalfSphere, {m.s * 0.95f, m.s * 0.95f, m.s * 0.5f}, {0, 0, m.m - 0.01f}, kSteel),
                    ThrHole(m, -1, m.m + m.s * 0.25f)});
    });
  }
  for (int i = 0; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Square nut ") + m.n, [m] {
      return G("", {S(ShapeType::Box, {m.s, m.s, m.m}, {}, kSteel), ThrHole(m, -1, m.m + 1)});
    });
  }
  for (int i = 1; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Wing nut ") + m.n, [m] {
      float hub = m.d * 2, h = m.d * 1.4f, wing = m.d * 1.6f, wh = m.d * 2.2f;
      return G("", {Cyl(hub, h), S(ShapeType::Wedge, {wing, m.d * 0.6f, wh}, {hub / 2 - 0.5f + wing / 2, 0, 0}, kSteel),
                    S(ShapeType::Wedge, {wing, m.d * 0.6f, wh}, {-(hub / 2 - 0.5f + wing / 2), 0, 0}, kSteel, {0, 0, 180}),
                    ThrHole(m, -1, h + 1)});
    });
  }
  for (int i = 1; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Thumb nut ") + m.n, [m] {
      float kd = m.d * 3.5f, kh = m.d * 1.2f;
      return G("", {Knob(kd, kh), ThrHole(m, -1, kh + 1)});
    });
  }
  for (int i = 3; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Coupling nut ") + m.n, [m] {
      return G("", {Hex(m.s, m.d * 3, {}, kSteel), ThrHole(m, -1, m.d * 3 + 1)});
    });
  }
  b.Add("Tripod nut 1/4\"-20", [] {
    Size m{"1/4", 6.35f, 1.27f, 11.1f, 5.6f, 0, 0, 0, 0, 0, 0};
    return G("", {Hex(m.s, m.m, {}, kSteel), ThrHole(m, -1, m.m + 1)});
  });
  for (const Size& z : kSizes) {
    Size m = z;
    b.Add(std::string("Washer ") + m.n, [m] {
      float id = m.d + 0.3f;
      return Ratio(S(ShapeType::Tube, {m.wd, m.wd, m.wt}, {}, kSteel), 1 - id / m.wd);
    });
  }
  for (int i = 0; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Fender washer ") + m.n, [m] {
      float od = m.d * 3.2f, id = m.d + 0.3f;
      return Ratio(S(ShapeType::Tube, {od, od, m.wt}, {}, kSteel), 1 - id / od);
    });
  }
  for (int i = 0; i < 5; i++) {
    Size m = kSizes[i];
    b.Add(std::string("Split lock washer ") + m.n, [m] {
      float od = m.d * 1.8f, id = m.d + 0.3f, t = m.d * 0.25f;
      return G("", {Ratio(S(ShapeType::Tube, {od, od, t}, {}, kSteel), 1 - id / od),
                    H(S(ShapeType::Box, {od, m.d * 0.15f, t + 2}, {od / 2, 0, -1}))});
    });
  }
}

void Hardware(Builder& b) {
  b.Cat("Hardware", "Nt");
  struct M { const char* n; float d, s, m, k, wd, wt; };  // size, across flats, nut height, head height, washer
  static const M sizes[] = {{"M3", 3, 5.5f, 2.4f, 2.0f, 7, 0.5f},
                            {"M4", 4, 7, 3.2f, 2.8f, 9, 0.8f},
                            {"M5", 5, 8, 4.0f, 3.5f, 10, 1.0f},
                            {"M6", 6, 10, 5.0f, 4.0f, 12, 1.6f},
                            {"M8", 8, 13, 6.5f, 5.3f, 16, 1.6f}};
  for (int i = 0; i < 4; i++) {
    M m = sizes[i];
    b.Add(std::string("Countersunk hole ") + m.n, [m] {
      float hd = m.d + 0.4f, head = m.d * 2.1f;
      return G("", {H(S(ShapeType::Cylinder, {hd, hd, 20})),
                    H(Ratio(S(ShapeType::Cone, {head, head, (head - hd) / 2 + 0.01f}, {0, 0, 20}, nullptr, {180, 0, 0}),
                            hd / head))});
    });
  }
  for (int i = 0; i < 4; i++) {
    M m = sizes[i];
    b.Add(std::string("Nut trap ") + m.n, [m] {
      return G("", {H(Hex(m.s + 0.3f, m.m + 0.3f)), H(S(ShapeType::Cylinder, {m.d + 0.4f, m.d + 0.4f, 12}))});
    });
  }
  for (int i = 0; i < 3; i++) {
    M m = sizes[i];
    b.Add(std::string("Standoff ") + m.n, [m] {
      float od = m.d * 2;
      return Ratio(S(ShapeType::Tube, {od, od, 10}, {}, kGold), 1 - (m.d + 0.2f) / od);
    });
  }
  for (const Size& z : kSizes) {
    Size m = z;
    b.Add(std::string("Threaded hole ") + m.n, [m] { return ThrHole(m, 0, m.d * 2.5f); });
  }
  for (const Size& z : kSizes) {
    Size m = z;
    b.Add(std::string("Clearance hole ") + m.n, [m] { return H(Cyl(m.d * 1.1f + 0.2f, m.d * 3, {}, nullptr)); });
  }
  b.Add("Heat-set insert hole M3", [] { return H(S(ShapeType::Cylinder, {4.2f, 4.2f, 5.5f})); });
  b.Add("Magnet hole 6x3", [] { return H(S(ShapeType::Cylinder, {6.2f, 6.2f, 3.2f})); });
  b.Add("Magnet hole 10x3", [] { return H(S(ShapeType::Cylinder, {10.2f, 10.2f, 3.2f})); });
  b.Add("Bearing 608", [] { return Ratio(S(ShapeType::Tube, {22, 22, 7}, {}, kSteel), 1 - 8.0f / 22); });
  b.Add("Bearing 608 seat", [] { return H(S(ShapeType::Cylinder, {22.2f, 22.2f, 7.2f})); });
  b.Add("Spur gear 12T", [] {
    return G("", {Points(Ratio(S(ShapeType::Gear, {24, 24, 6}, {}, kSteel), 0.22f), 12),
                  H(S(ShapeType::Cylinder, {5, 5, 8}, {0, 0, -1}))});
  });
  b.Add("Spur gear 24T", [] {
    return G("", {Points(Ratio(S(ShapeType::Gear, {48, 48, 6}, {}, kSteel), 0.12f), 24),
                  H(S(ShapeType::Cylinder, {5, 5, 8}, {0, 0, -1}))});
  });
  b.Add("Shaft 5 mm", [] { return S(ShapeType::Cylinder, {5, 5, 40}, {}, kSteel); });
  b.Add("Hook", [] {
    return G("", {S(ShapeType::Box, {20, 4, 40}, {}, kSteel), S(ShapeType::Box, {20, 16, 4}, {0, -10, 0}, kSteel),
                  S(ShapeType::Box, {20, 4, 10}, {0, -16, 0}, kSteel),
                  H(S(ShapeType::Cylinder, {4, 4, 10}, {0, 4, 30}, nullptr, {90, 0, 0}))});
  });
  b.Add("Corner bracket", [] {
    return G("", {S(ShapeType::Box, {30, 30, 4}, {}, kSteel), S(ShapeType::Box, {30, 4, 30}, {0, 13, 0}, kSteel),
                  S(ShapeType::Wedge, {4, 26, 26}, {0, -2, 4}, kSteel, {0, 0, 0}),
                  H(S(ShapeType::Cylinder, {4.4f, 4.4f, 10}, {-8, -6, -2})),
                  H(S(ShapeType::Cylinder, {4.4f, 4.4f, 10}, {8, -6, -2})),
                  H(S(ShapeType::Cylinder, {4.4f, 4.4f, 10}, {-8, 18, 18}, nullptr, {90, 0, 0})),
                  H(S(ShapeType::Cylinder, {4.4f, 4.4f, 10}, {8, 18, 18}, nullptr, {90, 0, 0}))});
  });
}

Object Dice() {
  std::vector<Object> parts{Ratio(S(ShapeType::RoundBox, {16, 16, 16}, {}, kWhite), 0.25f)};
  const float half = 8, off = 4, dot = 3.2f;
  // face -> dot pattern on a 3x3 grid
  auto pattern = [](int n) {
    std::vector<std::pair<int, int>> p;
    if (n % 2) p.push_back({0, 0});
    if (n >= 2) p.push_back({-1, -1}), p.push_back({1, 1});
    if (n >= 4) p.push_back({-1, 1}), p.push_back({1, -1});
    if (n == 6) p.push_back({-1, 0}), p.push_back({1, 0});
    return p;
  };
  struct F { int n; V3 nrm, u, v; };
  const F faces[] = {{1, {0, 0, 1}, {1, 0, 0}, {0, 1, 0}},  {6, {0, 0, -1}, {1, 0, 0}, {0, 1, 0}},
                     {2, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}},  {5, {-1, 0, 0}, {0, 1, 0}, {0, 0, 1}},
                     {3, {0, 1, 0}, {1, 0, 0}, {0, 0, 1}},  {4, {0, -1, 0}, {1, 0, 0}, {0, 0, 1}}};
  for (const F& f : faces)
    for (auto [a, c] : pattern(f.n)) {
      V3 ctr = V3{0, 0, half} + f.nrm * half + f.u * (a * off) + f.v * (c * off);
      parts.push_back(H(S(ShapeType::Sphere, {dot, dot, dot}, {ctr.x, ctr.y, ctr.z - dot / 2})));
    }
  return G("Dice", parts);
}

void Starters(Builder& b) {
  b.Cat("Design Starters", "St");
  b.Add("Tray", [] {
    return G("", {Ratio(S(ShapeType::RoundBox, {60, 40, 20}, {}, kBlue), 0.15f),
                  H(Ratio(S(ShapeType::RoundBox, {56, 36, 20}, {0, 0, 2}), 0.15f))});
  });
  b.Add("Box with lid: box", [] {
    return G("", {S(ShapeType::Box, {60, 40, 30}, {}, kGreen), H(S(ShapeType::Box, {56, 36, 30}, {0, 0, 2}))});
  });
  b.Add("Box with lid: lid", [] {
    return G("", {S(ShapeType::Box, {60, 40, 2}, {}, kGreen), S(ShapeType::Box, {55.6f, 35.6f, 5}, {0, 0, 2}, kGreen),
                  H(S(ShapeType::Box, {51.6f, 31.6f, 5}, {0, 0, 2.01f}))});
  });
  b.Add("Cup", [] {
    return G("", {S(ShapeType::Cylinder, {70, 70, 90}, {}, kOrange), H(S(ShapeType::Cylinder, {64, 64, 90}, {0, 0, 3}))});
  });
  b.Add("Bowl", [] {
    return G("", {S(ShapeType::HalfSphere, {80, 80, 40}, {0, 0, 40}, kSky, {180, 0, 0}),
                  S(ShapeType::Cylinder, {34, 34, 4}, {0, 0, 0}, kSky),
                  H(S(ShapeType::HalfSphere, {74, 74, 37}, {0, 0, 40.5f}, nullptr, {180, 0, 0}))});
  });
  b.Add("Plant pot", [] {
    return G("", {Ratio(S(ShapeType::Cone, {80, 80, 70}, {0, 0, 70}, kBrown, {180, 0, 0}), 0.75f),
                  H(Ratio(S(ShapeType::Cone, {74, 74, 67}, {0, 0, 70.5f}, nullptr, {180, 0, 0}), 0.75f)),
                  H(S(ShapeType::Cylinder, {8, 8, 10}, {0, 0, -1}))});
  });
  b.Add("Pencil holder", [] {
    return G("", {Hex(70, 100, {}, kPurple), H(Hex(64, 100, {0, 0, 3}))});
  });
  b.Add("Coaster", [] {
    return G("", {S(ShapeType::Cylinder, {90, 90, 5}, {}, kNavy), H(S(ShapeType::Cylinder, {82, 82, 5}, {0, 0, 2}))});
  });
  b.Add("Keychain tag", [] {
    return G("", {Ratio(S(ShapeType::RoundBox, {45, 20, 3}, {}, kBlue), 0.3f),
                  H(S(ShapeType::Cylinder, {5, 5, 5}, {-16, 0, -1})),
                  Txt("NAME", {26, 8, 1.5f}, {4, 0, 3}, kWhite)},
             true);
  });
  b.Add("Name plate", [] {
    return G("", {Ratio(S(ShapeType::RoundBox, {90, 25, 4}, {}, kNavy), 0.2f),
                  Txt("Your Name", {76, 12, 2}, {0, 0, 4}, kYellow)},
             true);
  });
  b.Add("Phone stand", [] {
    return G("", {S(ShapeType::Box, {70, 70, 5}, {}, kRed), S(ShapeType::Box, {70, 6, 80}, {0, 12, 0}, kRed, {-20, 0, 0}),
                  S(ShapeType::Box, {70, 6, 15}, {0, -28, 0}, kRed)});
  });
  b.Add("Wall hook", [] {
    return G("", {S(ShapeType::Box, {20, 5, 50}, {}, kGreen), S(ShapeType::Box, {20, 25, 5}, {0, -12.5f, 0}, kGreen),
                  S(ShapeType::Box, {20, 5, 15}, {0, -22.5f, 0}, kGreen),
                  H(S(ShapeType::Cylinder, {4.5f, 4.5f, 10}, {0, 5, 38}, nullptr, {90, 0, 0}))});
  });
  b.Add("Dice", [] { return Dice(); });
  b.Add("Cable clip", [] {
    return G("", {S(ShapeType::Box, {24, 10, 3}, {}, kBlack),
                  Ratio(S(ShapeType::Tube, {12, 12, 10}, {0, 5, 8}, kBlack, {90, 0, 0}), 0.25f),
                  H(S(ShapeType::Box, {4, 12, 6}, {0, 0, 11}))});
  });
}

void Fun(Builder& b) {
  b.Cat("Fun & Things", "Fn");
  b.Add("Snowman", [] {
    return G("", {S(ShapeType::Sphere, {30, 30, 30}, {}, kWhite), S(ShapeType::Sphere, {22, 22, 22}, {0, 0, 25}, kWhite),
                  S(ShapeType::Sphere, {16, 16, 16}, {0, 0, 43}, kWhite),
                  S(ShapeType::Cone, {4, 4, 8}, {0, -7, 51}, kOrange, {90, 0, 0}),
                  S(ShapeType::Sphere, {2.4f, 2.4f, 2.4f}, {-3, -7, 53}, kBlack),
                  S(ShapeType::Sphere, {2.4f, 2.4f, 2.4f}, {3, -7, 53}, kBlack),
                  S(ShapeType::Cylinder, {18, 18, 2}, {0, 0, 57}, kBlack),
                  S(ShapeType::Cylinder, {12, 12, 10}, {0, 0, 58}, kBlack)},
             true);
  });
  b.Add("House", [] {
    return G("", {S(ShapeType::Box, {40, 30, 25}, {}, kYellow), S(ShapeType::Roof, {44, 34, 15}, {0, 0, 25}, kRed, {0, 0, 90}),
                  S(ShapeType::Box, {8, 2, 14}, {0, -15.5f, 0}, kBrown),
                  S(ShapeType::Box, {7, 2, 7}, {-12, -15.5f, 12}, kSky), S(ShapeType::Box, {7, 2, 7}, {12, -15.5f, 12}, kSky)},
             true);
  });
  b.Add("Tree", [] {
    return G("", {S(ShapeType::Cylinder, {7, 7, 10}, {}, kBrown), S(ShapeType::Cone, {32, 32, 26}, {0, 0, 8}, kDarkGreen),
                  S(ShapeType::Cone, {24, 24, 22}, {0, 0, 22}, kGreen)},
             true);
  });
  b.Add("Rocket", [] {
    std::vector<Object> p{S(ShapeType::Cylinder, {16, 16, 40}, {0, 0, 6}, kWhite),
                          S(ShapeType::Cone, {16, 16, 16}, {0, 0, 46}, kRed),
                          S(ShapeType::Cylinder, {6, 6, 2}, {0, -7.5f, 34}, kSky, {90, 0, 0})};
    for (int i = 0; i < 3; i++) {
      float a = i * 120.f * 3.14159265f / 180;
      p.push_back(S(ShapeType::Box, {2, 10, 16}, {cosf(a) * 9, sinf(a) * 9, 0}, kRed, {0, 0, i * 120.f + 90}));
    }
    return G("", p, true);
  });
  b.Add("Mushroom", [] {
    return G("", {S(ShapeType::Cylinder, {12, 12, 16}, {}, kWhite), S(ShapeType::HalfSphere, {36, 36, 16}, {0, 0, 14}, kRed),
                  S(ShapeType::Sphere, {5, 5, 5}, {0, 0, 27}, kWhite), S(ShapeType::Sphere, {4, 4, 4}, {8, 4, 22}, kWhite),
                  S(ShapeType::Sphere, {4, 4, 4}, {-7, -6, 22}, kWhite), S(ShapeType::Sphere, {4, 4, 4}, {-5, 8, 23}, kWhite)},
             true);
  });
  b.Add("Car", [] {
    std::vector<Object> p{S(ShapeType::Box, {40, 20, 10}, {0, 0, 4}, kBlue), S(ShapeType::Box, {20, 18, 8}, {-2, 0, 14}, kSky)};
    for (int sx : {-1, 1}) {
      p.push_back(S(ShapeType::Cylinder, {10, 10, 4}, {sx * 12.f, -10, 5}, kBlack, {90, 0, 0}));
      p.push_back(S(ShapeType::Cylinder, {10, 10, 4}, {sx * 12.f, 14, 5}, kBlack, {90, 0, 0}));
    }
    return G("", p, true);
  });
  b.Add("Chess pawn", [] {
    return G("", {S(ShapeType::Cylinder, {24, 24, 5}, {}, kBlack), Ratio(S(ShapeType::Cone, {18, 18, 18}, {0, 0, 5}, kBlack), 0.4f),
                  S(ShapeType::Cylinder, {13, 13, 2}, {0, 0, 21}, kBlack), S(ShapeType::Sphere, {13, 13, 13}, {0, 0, 22}, kBlack)});
  });
  b.Add("Medal", [] {
    return G("", {S(ShapeType::Cylinder, {40, 40, 3}, {}, kGold), S(ShapeType::Star, {28, 26.6f, 2}, {0, 0, 3}, kYellow),
                  Ratio(S(ShapeType::Tube, {10, 10, 3}, {0, 23, 0}, kGold), 0.35f)},
             true);
  });
  b.Add("Smiley", [] {
    return G("", {S(ShapeType::Cylinder, {40, 40, 4}, {}, kYellow), S(ShapeType::Cylinder, {5, 7, 2}, {-7, 7, 4}, kBlack),
                  S(ShapeType::Cylinder, {5, 7, 2}, {7, 7, 4}, kBlack),
                  Ratio(S(ShapeType::Crescent, {22, 22, 2}, {0, -4, 4}, kBlack, {0, 0, 90}), 0.5f)},
             true);
  });
  b.Add("Heart charm", [] {
    return G("", {S(ShapeType::Heart, {30, 27, 4}, {}, kPink), H(S(ShapeType::Cylinder, {4, 4, 6}, {0, 8, -1}))});
  });
  b.Add("Duck", [] {
    return G("", {S(ShapeType::Egg, {30, 22, 22}, {}, kYellow, {0, 90, 0}), S(ShapeType::Sphere, {16, 16, 16}, {24, 0, 6}, kYellow),
                  S(ShapeType::Cone, {6, 6, 7}, {31, 0, 14}, kOrange, {0, 90, 0}),
                  S(ShapeType::Sphere, {2.5f, 2.5f, 2.5f}, {30.5f, -3.5f, 15.5f}, kBlack),
                  S(ShapeType::Sphere, {2.5f, 2.5f, 2.5f}, {30.5f, 3.5f, 15.5f}, kBlack)},
             true);
  });
}

}  // namespace

const std::vector<LibCategory>& BuiltinLibrary() {
  static std::vector<LibCategory> lib = [] {
    Builder b;
    b.cats.reserve(12);
    BasicShapes(b);
    Letters(b);
    Screws(b);
    Nuts(b);
    Hardware(b);
    Starters(b);
    Fun(b);
    return b.cats;
  }();
  return lib;
}

// ------------------------------------------------------------------ user folders
std::wstring LibraryRoot() {
  std::wstring root;
  if (const wchar_t* dev = _wgetenv(L"BLOCKSMITH_DATA")) {
    root = dev;
  } else {
    PWSTR base = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &base))) {
      root = std::wstring(base) + L"\\BlockSmith";
      CoTaskMemFree(base);
    }
  }
  CreateDirectoryW(root.c_str(), nullptr);
  root += L"\\Library";
  CreateDirectoryW(root.c_str(), nullptr);
  return root;
}

static std::wstring Lower(std::wstring s) {
  for (auto& c : s) c = towlower(c);
  return s;
}

static bool IsLibFile(const std::wstring& name) {
  std::wstring l = Lower(name);
  auto ends = [&](const wchar_t* e) { return l.size() > 4 && l.compare(l.size() - 4, 4, e) == 0; };
  return ends(L".bsm") || ends(L".stl") || ends(L".obj");
}

std::vector<LibCategory> ScanUserFolders() {
  std::vector<LibCategory> out;
  std::wstring root = LibraryRoot();
  for (int pass = 0; pass < 2 && out.empty(); pass++) {
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((root + L"\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
      do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || fd.cFileName[0] == L'.') continue;
        LibCategory c;
        c.name = Narrow(fd.cFileName);
        c.icon = "Fo";
        c.user = true;
        c.dir = root + L"\\" + fd.cFileName;
        WIN32_FIND_DATAW f2;
        HANDLE h2 = FindFirstFileW((c.dir + L"\\*").c_str(), &f2);
        if (h2 != INVALID_HANDLE_VALUE) {
          do {
            if (f2.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY || !IsLibFile(f2.cFileName)) continue;
            LibItem it;
            std::wstring fn = f2.cFileName;
            it.name = Narrow(fn.substr(0, fn.size() - 4));
            it.path = c.dir + L"\\" + fn;
            it.key = "u:" + c.name + "/" + Narrow(fn);
            it.stamp = ((long long)f2.ftLastWriteTime.dwHighDateTime << 32) | f2.ftLastWriteTime.dwLowDateTime;
            c.items.push_back(std::move(it));
          } while (FindNextFileW(h2, &f2));
          FindClose(h2);
        }
        std::sort(c.items.begin(), c.items.end(),
                  [](const LibItem& a, const LibItem& b) { return _stricmp(a.name.c_str(), b.name.c_str()) < 0; });
        out.push_back(std::move(c));
      } while (FindNextFileW(h, &fd));
      FindClose(h);
    }
    if (out.empty()) CreateDirectoryW((root + L"\\My Shapes").c_str(), nullptr);
  }
  std::sort(out.begin(), out.end(),
            [](const LibCategory& a, const LibCategory& b) { return _stricmp(a.name.c_str(), b.name.c_str()) < 0; });
  return out;
}

static void FreshIds(Object& o) {
  o.id = NewId();
  for (auto& c : o.children) FreshIds(c);
}

bool MakeLibraryObject(const LibItem& it, Object& out, std::string& err) {
  if (it.make) {
    out = it.make();
    return true;
  }
  std::wstring l = Lower(it.path);
  if (l.size() > 4 && l.compare(l.size() - 4, 4, L".bsm") == 0) {
    std::string data;
    std::vector<Object> objs;
    if (!ReadFileBytes(it.path, data) || !SceneFromString(data, objs, nullptr) || objs.empty()) {
      err = "Could not read '" + it.name + "'.";
      return false;
    }
    if (objs.size() == 1) {
      out = std::move(objs[0]);
    } else if (!GroupObjects(objs, out, err, true)) {
      return false;
    }
    out.name = it.name;
    out.hidden = out.locked = false;
    FreshIds(out);
    return true;
  }
  if (!ImportMesh(it.path, out, err)) return false;
  err.clear();
  out.name = it.name;
  return true;
}

static std::wstring CleanName(const std::string& name) {
  std::wstring w = Widen(name);
  std::wstring r;
  for (wchar_t c : w)
    if (!wcschr(L"\\/:*?\"<>|", c) && c >= 32) r += c;
  while (!r.empty() && (r.back() == L' ' || r.back() == L'.')) r.pop_back();
  while (!r.empty() && r.front() == L' ') r.erase(r.begin());
  return r;
}

static std::wstring UniquePath(const std::wstring& dir, const std::wstring& stem, const std::wstring& ext) {
  std::wstring p = dir + L"\\" + stem + ext;
  for (int i = 2; GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES && i < 1000; i++)
    p = dir + L"\\" + stem + L" (" + std::to_wstring(i) + L")" + ext;
  return p;
}

bool SaveToLibrary(const std::vector<Object>& objs, const std::wstring& folder, const std::string& name,
                   std::string& err) {
  std::wstring stem = CleanName(name);
  if (stem.empty()) {
    err = "Please type a name.";
    return false;
  }
  std::vector<Object> copy = objs;
  V3 mn, mx;
  bool first = true;
  for (auto& o : copy) {
    V3 a, b;
    if (!WorldBounds(o, a, b)) continue;
    if (first) mn = a, mx = b, first = false;
    mn = Min3(mn, a), mx = Max3(mx, b);
  }
  V3 shift = first ? V3{0, 0, 0} : V3{-(mn.x + mx.x) / 2, -(mn.y + mx.y) / 2, -mn.z};
  for (auto& o : copy) {
    o.pos += shift;
    o.hidden = o.locked = false;
  }
  if (!WriteFileBytes(UniquePath(folder, stem, L".bsm"), SceneToString(copy, Json()))) {
    err = "Could not write to the library folder.";
    return false;
  }
  return true;
}

int ImportIntoLibrary(const std::vector<std::wstring>& files, const std::wstring& folder, std::string& err) {
  int n = 0;
  for (auto& f : files) {
    size_t slash = f.find_last_of(L"\\/");
    std::wstring fn = slash == std::wstring::npos ? f : f.substr(slash + 1);
    if (!IsLibFile(fn)) {
      err = "Skipped " + Narrow(fn) + " (only STL, OBJ and BlockSmith files).";
      continue;
    }
    size_t dot = fn.find_last_of(L'.');
    std::wstring dst = UniquePath(folder, fn.substr(0, dot), Lower(fn.substr(dot)));
    if (CopyFileW(f.c_str(), dst.c_str(), TRUE)) n++;
    else err = "Could not copy " + Narrow(fn) + ".";
  }
  return n;
}

bool CreateLibraryFolder(const std::string& name, std::string& err) {
  std::wstring n = CleanName(name);
  if (n.empty()) {
    err = "Please type a folder name.";
    return false;
  }
  std::wstring p = LibraryRoot() + L"\\" + n;
  if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) {
    err = "A folder with that name already exists.";
    return false;
  }
  if (!CreateDirectoryW(p.c_str(), nullptr)) {
    err = "Could not create the folder.";
    return false;
  }
  return true;
}

bool RenameLibraryPath(const std::wstring& from, const std::string& newName, std::string& err) {
  std::wstring n = CleanName(newName);
  if (n.empty()) {
    err = "Please type a name.";
    return false;
  }
  size_t slash = from.find_last_of(L"\\/");
  std::wstring dir = from.substr(0, slash);
  bool isDir = (GetFileAttributesW(from.c_str()) & FILE_ATTRIBUTE_DIRECTORY) != 0;
  std::wstring ext;
  if (!isDir) {
    size_t dot = from.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > slash) ext = from.substr(dot);
  }
  std::wstring to = dir + L"\\" + n + ext;
  if (Lower(to) == Lower(from)) return MoveFileW(from.c_str(), to.c_str()) || true;
  if (GetFileAttributesW(to.c_str()) != INVALID_FILE_ATTRIBUTES) {
    err = "That name is already used.";
    return false;
  }
  if (!MoveFileW(from.c_str(), to.c_str())) {
    err = "Could not rename.";
    return false;
  }
  return true;
}

bool RecyclePath(const std::wstring& path) {
  std::wstring from = path;
  from.push_back(L'\0');  // double-null terminated
  SHFILEOPSTRUCTW op = {};
  op.wFunc = FO_DELETE;
  op.pFrom = from.c_str();
  op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
  return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}

// ------------------------------------------------------------------ favorites
static std::wstring FavPath() { return LibraryRoot() + L"\\..\\favorites.json"; }

std::vector<std::string>& Favorites() {
  static std::vector<std::string> fav;
  static bool loaded = false;
  if (!loaded) {
    loaded = true;
    std::string data;
    Json j;
    if (ReadFileBytes(FavPath(), data) && Json::parse(data, j) && j.type == Json::Arr)
      for (auto& v : j.a)
        if (v.type == Json::Str) fav.push_back(v.s);
  }
  return fav;
}

bool IsFavorite(const std::string& key) {
  auto& f = Favorites();
  return std::find(f.begin(), f.end(), key) != f.end();
}

void ToggleFavorite(const std::string& key) {
  auto& f = Favorites();
  auto it = std::find(f.begin(), f.end(), key);
  if (it != f.end()) f.erase(it);
  else f.push_back(key);
  Json j = Json::array();
  for (auto& k : f) j.a.push_back(Json(k));
  WriteFileBytes(FavPath(), j.dump());
}
