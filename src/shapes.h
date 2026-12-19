// Basic shape generators. Every primitive is built "normalized": it fills the
// unit box x,y in [-0.5, 0.5], z in [0, 1]; the object's scale gives its size in mm.
#pragma once
#include <string>
#include <vector>

#include "manifold/manifold.h"

enum class ShapeType {
  Box, Cylinder, Sphere, Cone, Pyramid, Roof, Wedge, Tube, Torus, HalfSphere,
  Star, Heart, Prism, Text,
  Group, Imported,
  RoundBox, Capsule, Gear, Paraboloid, Arrow, Gem, Crescent, Cross, Ring, Egg,
  Thread,  // threaded rod: helical V thread, `turns` full turns over its height
  Sketch,  // user-drawn outline extruded upward
  COUNT
};

struct ShapeParams {
  int sides = 32;      // round shapes: segment count; prism: number of sides
  float ratio = 0.5f;  // tube wall, cone top, torus thickness, star inner radius
  int points = 5;      // star points
  std::string text = "Text";
  int font = 0;        // index into FontNames()
  float pitch = 2.0f;  // thread: mm per turn (saved)
  float turns = 10;    // thread: turns over the height; derived from height / pitch when built
  std::vector<std::vector<float>> outline;  // sketch: closed polygons as x,y pairs (any units)
};

struct ShapeInfo {
  const char* id;      // stable id used in files
  const char* label;   // shown in UI
  bool hasSides, hasRatio, hasPoints, hasText;
  const char* ratioLabel;
  float defRatio;
  int defSides;
  float color[3];
};

const ShapeInfo& GetShapeInfo(ShapeType t);
ShapeType ShapeFromId(const std::string& id);
ShapeParams DefaultParams(ShapeType t);

// Builds the normalized solid. `natural` is the shape's natural proportions
// (default size in mm = natural * 20).
bool BuildShape(ShapeType t, const ShapeParams& p, manifold::Manifold& out, manifold::vec3& natural);

const std::vector<std::string>& FontNames();

// Turns a drawn line (x,y points in mm) into sketch outline polygons. A closed line becomes its
// filled shape; an open line becomes a wall `thickness` mm wide. Returns false if nothing usable.
bool SketchOutline(const std::vector<std::pair<float, float>>& pts, bool closed, float thickness,
                   std::vector<std::vector<float>>& out);
