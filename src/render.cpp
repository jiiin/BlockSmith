#include "render.h"

#include <cstdio>
#include <map>

#include "gl.h"

V3 Camera::Eye() const {
  return target + V3{cosf(pitch) * cosf(yaw), cosf(pitch) * sinf(yaw), sinf(pitch)} * dist;
}
M4 Camera::View() const {
  V3 up{0, 0, 1};
  if (fabsf(pitch) > 1.565f) up = V3{-cosf(yaw), -sinf(yaw), 0} * (pitch > 0 ? 1.f : -1.f);
  return M4::LookAt(Eye(), target, up);
}
M4 Camera::Proj(float aspect) const {
  float n = std::max(0.5f, dist * 0.01f), f = dist * 20 + 3000;
  if (ortho) {
    float h = dist * tanf(fov / 2);
    return M4::Ortho(-h * aspect, h * aspect, -h, h, -f, f);
  }
  return M4::Perspective(fov, aspect, n, f);
}

static const char* kMeshVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
layout(location=1) in vec3 aCol;
uniform mat4 uModel, uVP;
out vec3 vWorld; out vec3 vCol;
void main(){ vec4 w = uModel*vec4(aPos,1.0); vWorld=w.xyz; vCol=aCol; gl_Position=uVP*w; })";

static const char* kMeshFS = R"(#version 330 core
in vec3 vWorld; in vec3 vCol;
uniform vec3 uColor, uEye;
uniform float uAlpha, uHole, uSelected, uVCol, uLocked;
out vec4 frag;
void main(){
  vec3 n = normalize(cross(dFdx(vWorld), dFdy(vWorld)));
  vec3 v = normalize(uEye - vWorld);
  if (dot(n, v) < 0.0) n = -n;
  vec3 l1 = normalize(vec3(0.35, -0.55, 0.75));
  vec3 l2 = normalize(v + vec3(0.0, 0.0, 0.4));
  float diff = 0.55*max(dot(n,l1),0.0) + 0.35*max(dot(n,l2),0.0);
  float hemi = 0.30 + 0.12*n.z;
  vec3 base = uVCol > 0.5 ? vCol : uColor;
  vec3 c = base*(hemi + diff);
  float spec = pow(max(dot(reflect(-l1,n), v),0.0), 32.0)*0.18;
  c += vec3(spec);
  float a = uAlpha;
  if (uHole > 0.5) {
    float s = mod(gl_FragCoord.x + gl_FragCoord.y, 14.0);
    c = mix(vec3(0.55,0.60,0.68), vec3(0.85,0.88,0.93), step(7.0, s)) * (0.75 + 0.35*diff);
    a = 0.55;
  }
  if (uLocked > 0.5) {
    float s2 = mod(gl_FragCoord.x - gl_FragCoord.y, 22.0);
    c = mix(c, c*0.82, step(18.0, s2));
  }
  if (uSelected > 0.5) {
    float rim = pow(1.0 - abs(dot(n, v)), 2.0);
    c = mix(c, vec3(0.25,0.65,1.0), 0.25 + 0.5*rim);
  }
  frag = vec4(c, a);
})";

static const char* kGridVS = R"(#version 330 core
layout(location=0) in vec2 aPos;
uniform mat4 uVP, uModel; uniform vec2 uSize;
out vec2 vP;
void main(){ vP = aPos*uSize*0.5; gl_Position = uVP*uModel*vec4(vP,0.0,1.0); })";

static const char* kGridFS = R"(#version 330 core
in vec2 vP;
uniform vec2 uSize;
uniform float uAlpha;
out vec4 frag;
float line(vec2 p, float s){
  vec2 q = p/s; vec2 w = fwidth(q);
  vec2 g = abs(fract(q-0.5)-0.5)/max(w,vec2(1e-5));
  return 1.0 - min(min(g.x,g.y),1.0);
}
void main(){
  float fw = max(fwidth(vP.x), fwidth(vP.y));
  vec3 base = vec3(0.86,0.90,0.95);
  float minor = line(vP, 1.0) * clamp(1.0 - fw*2.5, 0.0, 1.0);
  float mid = line(vP, 10.0) * clamp(1.0 - fw*0.25, 0.0, 1.0);
  float major = line(vP, 50.0);
  vec3 c = base;
  c = mix(c, vec3(0.78,0.83,0.90), minor*0.8);
  c = mix(c, vec3(0.60,0.68,0.80), mid);
  c = mix(c, vec3(0.45,0.55,0.70), major);
  vec2 e = uSize*0.5 - abs(vP);
  float edge = 1.0 - smoothstep(0.0, fw*1.5, min(e.x,e.y));
  c = mix(c, vec3(0.20,0.42,0.75), edge);
  float ax = 1.0 - smoothstep(0.0, fw*1.2, abs(vP.y));
  float ay = 1.0 - smoothstep(0.0, fw*1.2, abs(vP.x));
  c = mix(c, vec3(0.85,0.25,0.25), ax*0.6);
  c = mix(c, vec3(0.25,0.65,0.30), ay*0.6);
  frag = vec4(c, uAlpha);
})";

static const char* kLineVS = R"(#version 330 core
layout(location=0) in vec3 aPos;
uniform mat4 uVP;
void main(){ gl_Position = uVP*vec4(aPos,1.0); })";
static const char* kLineFS = R"(#version 330 core
uniform vec4 uColor; out vec4 frag; void main(){ frag = uColor; })";

static unsigned Compile(const char* vs, const char* fs) {
  auto sh = [](GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      char log[2048];
      glGetShaderInfoLog(s, sizeof log, nullptr, log);
      OutputDebugStringA(log);
      MessageBoxA(nullptr, log, "Shader error", MB_OK);
    }
    return s;
  };
  GLuint p = glCreateProgram();
  GLuint a = sh(GL_VERTEX_SHADER, vs), b = sh(GL_FRAGMENT_SHADER, fs);
  glAttachShader(p, a);
  glAttachShader(p, b);
  glLinkProgram(p);
  glDeleteShader(a);
  glDeleteShader(b);
  return p;
}

bool Renderer::Init() {
  meshProg = Compile(kMeshVS, kMeshFS);
  gridProg = Compile(kGridVS, kGridFS);
  lineProg = Compile(kLineVS, kLineFS);
  float quad[] = {-1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1};
  glGenVertexArrays(1, &quadVao);
  glGenBuffers(1, &quadVbo);
  glBindVertexArray(quadVao);
  glBindBuffer(GL_ARRAY_BUFFER, quadVbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 8, nullptr);
  glGenVertexArrays(1, &lineVao);
  glGenBuffers(1, &lineVbo);
  glBindVertexArray(lineVao);
  glBindBuffer(GL_ARRAY_BUFFER, lineVbo);
  glBufferData(GL_ARRAY_BUFFER, 24 * 12, nullptr, GL_DYNAMIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
  glBindVertexArray(0);
  return true;
}

void Renderer::Shutdown() {
  if (fbo) glDeleteFramebuffers(1, &fbo);
  if (colorRb) glDeleteRenderbuffers(1, &colorRb);
  if (depthRb) glDeleteRenderbuffers(1, &depthRb);
}

void UploadGeom(Geom& g) {
  if (g.vao || g.tris.empty()) return;
  if (!g.triColor.empty()) {  // per-triangle colors: unshared vertices, pos + color
    size_t ntri = g.tris.size() / 3;
    std::vector<float> buf(ntri * 18);
    for (size_t t = 0; t < ntri; t++)
      for (int k = 0; k < 3; k++) {
        uint32_t i = g.tris[t * 3 + k];
        float* d = &buf[(t * 3 + k) * 6];
        d[0] = g.verts[i * 3], d[1] = g.verts[i * 3 + 1], d[2] = g.verts[i * 3 + 2];
        d[3] = g.triColor[t * 3], d[4] = g.triColor[t * 3 + 1], d[5] = g.triColor[t * 3 + 2];
      }
    glGenVertexArrays(1, &g.vao);
    glGenBuffers(1, &g.vbo);
    glBindVertexArray(g.vao);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    glBufferData(GL_ARRAY_BUFFER, buf.size() * 4, buf.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 24, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 24, (void*)12);
    glBindVertexArray(0);
    g.count = (int)(ntri * 3);
    g.expanded = true;
    return;
  }
  glGenVertexArrays(1, &g.vao);
  glGenBuffers(1, &g.vbo);
  glGenBuffers(1, &g.ebo);
  glBindVertexArray(g.vao);
  glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
  glBufferData(GL_ARRAY_BUFFER, g.verts.size() * 4, g.verts.data(), GL_STATIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.ebo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, g.tris.size() * 4, g.tris.data(), GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, nullptr);
  glBindVertexArray(0);
  g.count = (int)g.tris.size();
}

void Renderer::Begin(int w, int h, int vx, int vy, int vw, int vh) {
  winW = w, winH = h;
  if (w != fbW || h != fbH) {
    if (!fbo) {
      glGenFramebuffers(1, &fbo);
      glGenRenderbuffers(1, &colorRb);
      glGenRenderbuffers(1, &depthRb);
    }
    glBindRenderbuffer(GL_RENDERBUFFER, colorRb);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, depthRb);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colorRb);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depthRb);
    fbW = w, fbH = h;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glViewport(0, 0, w, h);
  glDisable(GL_SCISSOR_TEST);
  glClearColor(0.95f, 0.96f, 0.98f, 1);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glViewport(vx, vy, vw, vh);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LEQUAL);
  glDisable(GL_CULL_FACE);
  glDisable(GL_BLEND);
  glDepthMask(GL_TRUE);
}

void Renderer::DrawWorkplane(const M4& vp, const M4& frame, float w, float d, float alpha) {
  glUseProgram(gridProg);
  glUniformMatrix4fv(glGetUniformLocation(gridProg, "uVP"), 1, GL_FALSE, vp.m);
  glUniformMatrix4fv(glGetUniformLocation(gridProg, "uModel"), 1, GL_FALSE, frame.m);
  glUniform1f(glGetUniformLocation(gridProg, "uAlpha"), alpha);
  if (alpha < 1) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  }
  float size[2] = {w, d};
  glUniform2fv(glGetUniformLocation(gridProg, "uSize"), 1, size);
  glEnable(GL_POLYGON_OFFSET_FILL);
  glPolygonOffset(2.0f, 2.0f);
  glBindVertexArray(quadVao);
  glDrawArrays(GL_TRIANGLES, 0, 6);
  glDisable(GL_POLYGON_OFFSET_FILL);
  glDisable(GL_BLEND);
}

static void SetMeshUniforms(unsigned prog, Object& o, const M4& vp, const V3& eye, bool selected, bool hole,
                            float alpha) {
  M4 model = o.Matrix();
  glUniform1f(glGetUniformLocation(prog, "uVCol"), (o.geom && o.geom->expanded && !hole) ? 1.f : 0.f);
  glUniform1f(glGetUniformLocation(prog, "uLocked"), o.locked ? 1.f : 0.f);
  glUniformMatrix4fv(glGetUniformLocation(prog, "uModel"), 1, GL_FALSE, model.m);
  glUniformMatrix4fv(glGetUniformLocation(prog, "uVP"), 1, GL_FALSE, vp.m);
  glUniform3fv(glGetUniformLocation(prog, "uColor"), 1, o.color);
  float e[3] = {eye.x, eye.y, eye.z};
  glUniform3fv(glGetUniformLocation(prog, "uEye"), 1, e);
  glUniform1f(glGetUniformLocation(prog, "uAlpha"), alpha);
  glUniform1f(glGetUniformLocation(prog, "uHole"), hole ? 1.f : 0.f);
  glUniform1f(glGetUniformLocation(prog, "uSelected"), selected ? 1.f : 0.f);
}

void Renderer::DrawObject(Object& o, const M4& vp, const V3& eye, bool selected, bool ghost) {
  auto g = GetGeom(o);
  UploadGeom(*g);
  if (!g->count) return;
  glUseProgram(meshProg);
  SetMeshUniforms(meshProg, o, vp, eye, selected, false, ghost ? 0.6f : 1.f);
  if (ghost) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  }
  glBindVertexArray(g->vao);
  if (g->expanded) glDrawArrays(GL_TRIANGLES, 0, g->count);
  else glDrawElements(GL_TRIANGLES, g->count, GL_UNSIGNED_INT, nullptr);
  if (ghost) glDisable(GL_BLEND);
}

void Renderer::DrawHoles(std::vector<Object*>& holes, const M4& vp, const V3& eye, const std::vector<bool>& sel) {
  if (holes.empty()) return;
  glUseProgram(meshProg);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDepthMask(GL_FALSE);
  for (size_t i = 0; i < holes.size(); i++) {
    auto g = GetGeom(*holes[i]);
    UploadGeom(*g);
    if (!g->count) continue;
    SetMeshUniforms(meshProg, *holes[i], vp, eye, sel[i], true, 0.5f);
    glBindVertexArray(g->vao);
    if (g->expanded) glDrawArrays(GL_TRIANGLES, 0, g->count);
    else glDrawElements(GL_TRIANGLES, g->count, GL_UNSIGNED_INT, nullptr);
  }
  glDepthMask(GL_TRUE);
  glDisable(GL_BLEND);
}

void Renderer::DrawBox(const V3& a, const V3& b, const M4& vp, const float color[4]) {
  V3 c[8] = {{a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z},
             {a.x, a.y, b.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {a.x, b.y, b.z}};
  int e[24] = {0, 1, 1, 2, 2, 3, 3, 0, 4, 5, 5, 6, 6, 7, 7, 4, 0, 4, 1, 5, 2, 6, 3, 7};
  float buf[72];
  for (int i = 0; i < 24; i++) buf[i * 3] = c[e[i]].x, buf[i * 3 + 1] = c[e[i]].y, buf[i * 3 + 2] = c[e[i]].z;
  glUseProgram(lineProg);
  glUniformMatrix4fv(glGetUniformLocation(lineProg, "uVP"), 1, GL_FALSE, vp.m);
  glUniform4fv(glGetUniformLocation(lineProg, "uColor"), 1, color);
  glBindVertexArray(lineVao);
  glBindBuffer(GL_ARRAY_BUFFER, lineVbo);
  glBufferData(GL_ARRAY_BUFFER, sizeof buf, buf, GL_DYNAMIC_DRAW);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDepthFunc(GL_ALWAYS);
  glDrawArrays(GL_LINES, 0, 24);
  glDepthFunc(GL_LEQUAL);
  glDisable(GL_BLEND);
}

void Renderer::DrawLines(const std::vector<V3>& pts, const M4& vp, const float color[4], bool onTop) {
  if (pts.size() < 2) return;
  glUseProgram(lineProg);
  glUniformMatrix4fv(glGetUniformLocation(lineProg, "uVP"), 1, GL_FALSE, vp.m);
  glUniform4fv(glGetUniformLocation(lineProg, "uColor"), 1, color);
  glBindVertexArray(lineVao);
  glBindBuffer(GL_ARRAY_BUFFER, lineVbo);
  glBufferData(GL_ARRAY_BUFFER, pts.size() * 12, pts.data(), GL_DYNAMIC_DRAW);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  if (onTop) glDepthFunc(GL_ALWAYS);
  glDrawArrays(GL_LINES, 0, (GLsizei)pts.size());
  glDepthFunc(GL_LEQUAL);
  glDisable(GL_BLEND);
}

void Renderer::End() {
  glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
  glBlitFramebuffer(0, 0, fbW, fbH, 0, 0, fbW, fbH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glBindVertexArray(0);
  glUseProgram(0);
  glViewport(0, 0, winW, winH);
}

static std::map<std::string, unsigned> gThumbs;

void Renderer::DropThumbnail(const std::string& key) {
  auto it = gThumbs.find(key);
  if (it == gThumbs.end()) return;
  glDeleteTextures(1, &it->second);
  gThumbs.erase(it);
}

unsigned Renderer::ThumbnailOf(const std::string& key, Object* src, bool build) {
  auto it = gThumbs.find(key);
  if (it != gThumbs.end()) return it->second;
  if (!build || !src) return 0;
  const int S = 192;
  GLuint tex, rb, tfbo;
  glGenTextures(1, &tex);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, S, S, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glGenRenderbuffers(1, &rb);
  glBindRenderbuffer(GL_RENDERBUFFER, rb);
  glRenderbufferStorageMultisample(GL_RENDERBUFFER, 0, GL_DEPTH24_STENCIL8, S, S);
  glGenFramebuffers(1, &tfbo);
  glBindFramebuffer(GL_FRAMEBUFFER, tfbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, rb);
  glViewport(0, 0, S, S);
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  glEnable(GL_DEPTH_TEST);

  Object o = *src;
  V3 mn, mx;
  if (WorldBounds(o, mn, mx)) {
    V3 c = (mn + mx) * 0.5f;
    o.pos -= c;  // center on the origin
    float r = std::max(Len(mx - mn) * 0.5f, 0.5f);
    Camera cam;
    cam.target = {0, 0, 0};
    cam.yaw = -1.15f;
    cam.pitch = 0.5f;
    cam.dist = r / sinf(cam.fov / 2) * 0.92f;
    M4 vp = cam.Proj(1.f) * cam.View();
    if (o.hole) {  // holes: plain grey solid
      o.hole = false;
      o.multicolor = false;
      o.color[0] = 0.58f, o.color[1] = 0.63f, o.color[2] = 0.70f;
    }
    DrawObject(o, vp, cam.Eye(), false);
  }
  glBindTexture(GL_TEXTURE_2D, tex);
  glGenerateMipmap(GL_TEXTURE_2D);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glDeleteFramebuffers(1, &tfbo);
  glDeleteRenderbuffers(1, &rb);
  gThumbs[key] = tex;
  return tex;
}

unsigned Renderer::Thumbnail(ShapeType t) {
  std::string key = std::string("type:") + GetShapeInfo(t).id;
  if (unsigned id = ThumbnailOf(key, nullptr, false)) return id;
  Object o = MakeShape(t);
  if (t == ShapeType::Text) o.params.text = "Aa", InvalidateGeom(o), o.scale = {28, 20, 5};
  return ThumbnailOf(key, &o, true);
}
