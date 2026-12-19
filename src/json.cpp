#include "json.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

static const Json kNull;

const Json& Json::operator[](const std::string& k) const {
  if (type != Obj) return kNull;
  auto it = o.find(k);
  return it == o.end() ? kNull : it->second;
}
double Json::num(const std::string& k, double def) const {
  const Json& j = (*this)[k];
  return j.type == Num ? j.n : def;
}
std::string Json::str(const std::string& k, const std::string& def) const {
  const Json& j = (*this)[k];
  return j.type == Str ? j.s : def;
}
bool Json::boolean(const std::string& k, bool def) const {
  const Json& j = (*this)[k];
  return j.type == Bool ? j.b : def;
}

static void dumpStr(const std::string& s, std::string& out) {
  out += '"';
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out += (char)c;
        }
    }
  }
  out += '"';
}

static void dumpVal(const Json& j, std::string& out) {
  switch (j.type) {
    case Json::Null: out += "null"; break;
    case Json::Bool: out += j.b ? "true" : "false"; break;
    case Json::Num: {
      char buf[32];
      snprintf(buf, sizeof buf, "%.9g", j.n);
      out += buf;
      break;
    }
    case Json::Str: dumpStr(j.s, out); break;
    case Json::Arr:
      out += '[';
      for (size_t i = 0; i < j.a.size(); i++) {
        if (i) out += ',';
        dumpVal(j.a[i], out);
      }
      out += ']';
      break;
    case Json::Obj: {
      out += '{';
      bool first = true;
      for (auto& kv : j.o) {
        if (!first) out += ',';
        first = false;
        dumpStr(kv.first, out);
        out += ':';
        dumpVal(kv.second, out);
      }
      out += '}';
      break;
    }
  }
}

std::string Json::dump() const {
  std::string out;
  dumpVal(*this, out);
  return out;
}

namespace {
struct Parser {
  const char* p;
  const char* end;
  void ws() {
    while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) p++;
  }
  bool lit(const char* s) {
    const char* q = p;
    while (*s) {
      if (q >= end || *q != *s) return false;
      q++, s++;
    }
    p = q;
    return true;
  }
  static void utf8(unsigned cp, std::string& out) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
    else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 63)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
  }
  bool str(std::string& out) {
    if (p >= end || *p != '"') return false;
    p++;
    while (p < end && *p != '"') {
      if (*p == '\\') {
        p++;
        if (p >= end) return false;
        char c = *p++;
        switch (c) {
          case 'n': out += '\n'; break;
          case 'r': out += '\r'; break;
          case 't': out += '\t'; break;
          case 'b': out += '\b'; break;
          case 'f': out += '\f'; break;
          case 'u': {
            if (end - p < 4) return false;
            unsigned cp = (unsigned)strtoul(std::string(p, 4).c_str(), nullptr, 16);
            p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
              unsigned lo = (unsigned)strtoul(std::string(p + 2, 4).c_str(), nullptr, 16);
              p += 6;
              cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            }
            utf8(cp, out);
            break;
          }
          default: out += c;
        }
      } else {
        out += *p++;
      }
    }
    if (p >= end) return false;
    p++;
    return true;
  }
  bool val(Json& j, int depth) {
    if (depth > 200) return false;
    ws();
    if (p >= end) return false;
    char c = *p;
    if (c == '{') {
      p++;
      j.type = Json::Obj;
      ws();
      if (p < end && *p == '}') { p++; return true; }
      for (;;) {
        ws();
        std::string k;
        if (!str(k)) return false;
        ws();
        if (p >= end || *p != ':') return false;
        p++;
        if (!val(j.o[k], depth + 1)) return false;
        ws();
        if (p < end && *p == ',') { p++; continue; }
        if (p < end && *p == '}') { p++; return true; }
        return false;
      }
    }
    if (c == '[') {
      p++;
      j.type = Json::Arr;
      ws();
      if (p < end && *p == ']') { p++; return true; }
      for (;;) {
        j.a.emplace_back();
        if (!val(j.a.back(), depth + 1)) return false;
        ws();
        if (p < end && *p == ',') { p++; continue; }
        if (p < end && *p == ']') { p++; return true; }
        return false;
      }
    }
    if (c == '"') { j.type = Json::Str; return str(j.s); }
    if (lit("true")) { j = Json(true); return true; }
    if (lit("false")) { j = Json(false); return true; }
    if (lit("null")) { j = Json(); return true; }
    char* e = nullptr;
    std::string tmp(p, std::min<size_t>(end - p, 64));
    double d = strtod(tmp.c_str(), &e);
    if (e == tmp.c_str()) return false;
    p += (e - tmp.c_str());
    j = Json(d);
    return true;
  }
};
}  // namespace

bool Json::parse(const std::string& text, Json& out) {
  Parser ps{text.data(), text.data() + text.size()};
  out = Json();
  return ps.val(out, 0);
}

static const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string Base64Encode(const void* data, size_t len) {
  const unsigned char* d = (const unsigned char*)data;
  std::string out;
  out.reserve((len + 2) / 3 * 4);
  for (size_t i = 0; i < len; i += 3) {
    unsigned v = d[i] << 16;
    if (i + 1 < len) v |= d[i + 1] << 8;
    if (i + 2 < len) v |= d[i + 2];
    out += kB64[(v >> 18) & 63];
    out += kB64[(v >> 12) & 63];
    out += i + 1 < len ? kB64[(v >> 6) & 63] : '=';
    out += i + 2 < len ? kB64[v & 63] : '=';
  }
  return out;
}

std::vector<unsigned char> Base64Decode(const std::string& s) {
  int map[256];
  for (int i = 0; i < 256; i++) map[i] = -1;
  for (int i = 0; i < 64; i++) map[(unsigned char)kB64[i]] = i;
  std::vector<unsigned char> out;
  out.reserve(s.size() * 3 / 4);
  unsigned v = 0;
  int bits = 0;
  for (unsigned char c : s) {
    int m = map[c];
    if (m < 0) continue;
    v = (v << 6) | m;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out.push_back((unsigned char)((v >> bits) & 0xFF));
    }
  }
  return out;
}
