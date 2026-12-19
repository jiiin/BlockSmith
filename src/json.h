// Tiny JSON value + parser/writer, enough for project files.
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

struct Json {
  enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<Json> a;
  std::map<std::string, Json> o;

  Json() = default;
  Json(bool v) : type(Bool), b(v) {}
  Json(double v) : type(Num), n(v) {}
  Json(int v) : type(Num), n(v) {}
  Json(const char* v) : type(Str), s(v) {}
  Json(const std::string& v) : type(Str), s(v) {}
  static Json array() { Json j; j.type = Arr; return j; }
  static Json object() { Json j; j.type = Obj; return j; }

  const Json& operator[](const std::string& k) const;
  Json& operator[](const std::string& k) { type = Obj; return o[k]; }
  bool has(const std::string& k) const { return type == Obj && o.count(k); }
  double num(const std::string& k, double def) const;
  std::string str(const std::string& k, const std::string& def) const;
  bool boolean(const std::string& k, bool def) const;

  std::string dump() const;
  static bool parse(const std::string& text, Json& out);
};

std::string Base64Encode(const void* data, size_t len);
std::vector<unsigned char> Base64Decode(const std::string& s);
