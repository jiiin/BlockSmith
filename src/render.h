#pragma once
#include <string>
#include <vector>

#include "doc.h"
#include "mathx.h"

struct Camera {
  V3 target{0, 0, 0};
  float yaw = -0.785f;   // radians, around Z
  float pitch = 0.62f;   // radians above the workplane
  float dist = 320;
  float fov = 0.70f;
  bool ortho = false;
  V3 Eye() const;
  M4 View() const;
  M4 Proj(float aspect) const;
};

struct Renderer {
  bool Init();
  void Shutdown();
  // Scene rendering into the multisampled buffer covering the whole window.
  void Begin(int winW, int winH, int vx, int vy, int vw, int vh);
  void DrawWorkplane(const M4& vp, const M4& frame, float w, float d, float alpha = 1.f);
  void DrawLines(const std::vector<V3>& pts, const M4& vp, const float color[4], bool onTop = true);
  void DrawObject(Object& o, const M4& vp, const V3& eye, bool selected, bool ghost = false);
  void DrawHoles(std::vector<Object*>& holes, const M4& vp, const V3& eye, const std::vector<bool>& sel);
  void DrawBox(const V3& mn, const V3& mx, const M4& vp, const float color[4]);
  void End();
  unsigned Thumbnail(ShapeType t);  // texture id
  // Thumbnail of any object, cached by key. Returns 0 if not cached and build is false.
  unsigned ThumbnailOf(const std::string& key, Object* o, bool build = true);
  void DropThumbnail(const std::string& key);

  unsigned meshProg = 0, gridProg = 0, lineProg = 0;
  unsigned quadVao = 0, quadVbo = 0, lineVao = 0, lineVbo = 0;
  unsigned fbo = 0, colorRb = 0, depthRb = 0;
  int fbW = 0, fbH = 0, samples = 4;
  int winW = 0, winH = 0;
};

void UploadGeom(Geom& g);
