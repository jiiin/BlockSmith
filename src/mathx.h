// Small float vector/matrix helpers (column-major 4x4, like OpenGL).
#pragma once
#include <cmath>

struct V3 {
  float x = 0, y = 0, z = 0;
  V3() = default;
  V3(float a, float b, float c) : x(a), y(b), z(c) {}
  float& operator[](int i) { return (&x)[i]; }
  float operator[](int i) const { return (&x)[i]; }
  V3 operator+(const V3& o) const { return {x + o.x, y + o.y, z + o.z}; }
  V3 operator-(const V3& o) const { return {x - o.x, y - o.y, z - o.z}; }
  V3 operator*(float s) const { return {x * s, y * s, z * s}; }
  V3 operator-() const { return {-x, -y, -z}; }
  V3& operator+=(const V3& o) { x += o.x, y += o.y, z += o.z; return *this; }
  V3& operator-=(const V3& o) { x -= o.x, y -= o.y, z -= o.z; return *this; }
};
inline float Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float Len(const V3& a) { return std::sqrt(Dot(a, a)); }
inline V3 Norm(const V3& a) { float l = Len(a); return l > 0 ? a * (1.0f / l) : a; }
inline V3 Min3(const V3& a, const V3& b) { return {fminf(a.x, b.x), fminf(a.y, b.y), fminf(a.z, b.z)}; }
inline V3 Max3(const V3& a, const V3& b) { return {fmaxf(a.x, b.x), fmaxf(a.y, b.y), fmaxf(a.z, b.z)}; }

struct M4 {
  float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
  float& at(int row, int col) { return m[col * 4 + row]; }
  float at(int row, int col) const { return m[col * 4 + row]; }
  M4 operator*(const M4& b) const {
    M4 r;
    for (int c = 0; c < 4; c++)
      for (int rr = 0; rr < 4; rr++) {
        float s = 0;
        for (int k = 0; k < 4; k++) s += at(rr, k) * b.at(k, c);
        r.at(rr, c) = s;
      }
    return r;
  }
  V3 Point(const V3& p) const {
    float w = at(3, 0) * p.x + at(3, 1) * p.y + at(3, 2) * p.z + at(3, 3);
    V3 r{at(0, 0) * p.x + at(0, 1) * p.y + at(0, 2) * p.z + at(0, 3),
         at(1, 0) * p.x + at(1, 1) * p.y + at(1, 2) * p.z + at(1, 3),
         at(2, 0) * p.x + at(2, 1) * p.y + at(2, 2) * p.z + at(2, 3)};
    return (w != 0 && w != 1) ? r * (1.0f / w) : r;
  }
  V3 Dir(const V3& p) const {
    return {at(0, 0) * p.x + at(0, 1) * p.y + at(0, 2) * p.z,
            at(1, 0) * p.x + at(1, 1) * p.y + at(1, 2) * p.z,
            at(2, 0) * p.x + at(2, 1) * p.y + at(2, 2) * p.z};
  }
  static M4 Translate(const V3& t) { M4 r; r.m[12] = t.x, r.m[13] = t.y, r.m[14] = t.z; return r; }
  static M4 Scale(const V3& s) { M4 r; r.m[0] = s.x, r.m[5] = s.y, r.m[10] = s.z; return r; }
  // columns = axes, last column = origin
  static M4 FromAxes(const V3& x, const V3& y, const V3& z, const V3& o) {
    M4 r;
    for (int i = 0; i < 3; i++) r.m[i] = x[i], r.m[4 + i] = y[i], r.m[8 + i] = z[i], r.m[12 + i] = o[i];
    return r;
  }
  static M4 Rotation(V3 a, float rad) {  // axis-angle (Rodrigues)
    a = a * (1.0f / std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z));
    float c = cosf(rad), s = sinf(rad), t = 1 - c;
    M4 r;
    r.at(0, 0) = t * a.x * a.x + c, r.at(0, 1) = t * a.x * a.y - s * a.z, r.at(0, 2) = t * a.x * a.z + s * a.y;
    r.at(1, 0) = t * a.x * a.y + s * a.z, r.at(1, 1) = t * a.y * a.y + c, r.at(1, 2) = t * a.y * a.z - s * a.x;
    r.at(2, 0) = t * a.x * a.z - s * a.y, r.at(2, 1) = t * a.y * a.z + s * a.x, r.at(2, 2) = t * a.z * a.z + c;
    return r;
  }
  V3 Col(int c) const { return {m[c * 4], m[c * 4 + 1], m[c * 4 + 2]}; }
  static M4 Perspective(float fovyRad, float aspect, float n, float f) {
    M4 r;
    float t = 1.0f / tanf(fovyRad / 2);
    for (float& v : r.m) v = 0;
    r.at(0, 0) = t / aspect;
    r.at(1, 1) = t;
    r.at(2, 2) = (f + n) / (n - f);
    r.at(2, 3) = 2 * f * n / (n - f);
    r.at(3, 2) = -1;
    return r;
  }
  static M4 Ortho(float l, float r_, float b, float t, float n, float f) {
    M4 r;
    r.at(0, 0) = 2 / (r_ - l);
    r.at(1, 1) = 2 / (t - b);
    r.at(2, 2) = -2 / (f - n);
    r.at(0, 3) = -(r_ + l) / (r_ - l);
    r.at(1, 3) = -(t + b) / (t - b);
    r.at(2, 3) = -(f + n) / (f - n);
    return r;
  }
  static M4 LookAt(const V3& eye, const V3& target, const V3& up) {
    V3 f = Norm(target - eye), s = Norm(Cross(f, up)), u = Cross(s, f);
    M4 r;
    r.at(0, 0) = s.x, r.at(0, 1) = s.y, r.at(0, 2) = s.z;
    r.at(1, 0) = u.x, r.at(1, 1) = u.y, r.at(1, 2) = u.z;
    r.at(2, 0) = -f.x, r.at(2, 1) = -f.y, r.at(2, 2) = -f.z;
    r.at(0, 3) = -Dot(s, eye);
    r.at(1, 3) = -Dot(u, eye);
    r.at(2, 3) = Dot(f, eye);
    return r;
  }
  M4 Inverse() const {
    const float* a = m;
    float inv[16];
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    M4 r;
    if (det == 0) return r;
    det = 1.0f / det;
    for (int i = 0; i < 16; i++) r.m[i] = inv[i] * det;
    return r;
  }
};
