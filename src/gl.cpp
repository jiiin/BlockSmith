#include "gl.h"

#define GL_DEFINE(ret, name, ...) PFN_##name name = nullptr;
GL_FUNCS(GL_DEFINE)
#undef GL_DEFINE

bool LoadGL() {
  bool ok = true;
#define GL_LOAD(ret, name, ...)                                   \
  name = (PFN_##name)wglGetProcAddress(#name);                    \
  if (!name) ok = false;
  GL_FUNCS(GL_LOAD)
#undef GL_LOAD
  return ok;
}
