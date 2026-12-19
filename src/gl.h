// Minimal OpenGL 3.3 core loader (Windows / WGL).
#pragma once
#include <windows.h>
#include <GL/gl.h>
#include <cstddef>

typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;

#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_STATIC_DRAW 0x88E4
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_RENDERBUFFER 0x8D41
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define GL_DEPTH24_STENCIL8 0x88F0
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_MULTISAMPLE 0x809D
#define GL_RGBA8 0x8058
#define GL_TEXTURE0 0x84C0

#define GL_FUNCS(X) \
  X(GLuint, glCreateShader, GLenum) \
  X(void, glShaderSource, GLuint, GLsizei, const GLchar* const*, const GLint*) \
  X(void, glCompileShader, GLuint) \
  X(void, glGetShaderiv, GLuint, GLenum, GLint*) \
  X(void, glGetShaderInfoLog, GLuint, GLsizei, GLsizei*, GLchar*) \
  X(GLuint, glCreateProgram, void) \
  X(void, glAttachShader, GLuint, GLuint) \
  X(void, glLinkProgram, GLuint) \
  X(void, glGetProgramiv, GLuint, GLenum, GLint*) \
  X(void, glGetProgramInfoLog, GLuint, GLsizei, GLsizei*, GLchar*) \
  X(void, glDeleteShader, GLuint) \
  X(void, glUseProgram, GLuint) \
  X(GLint, glGetUniformLocation, GLuint, const GLchar*) \
  X(void, glUniformMatrix4fv, GLint, GLsizei, GLboolean, const GLfloat*) \
  X(void, glUniform4fv, GLint, GLsizei, const GLfloat*) \
  X(void, glUniform3fv, GLint, GLsizei, const GLfloat*) \
  X(void, glUniform2fv, GLint, GLsizei, const GLfloat*) \
  X(void, glUniform1f, GLint, GLfloat) \
  X(void, glUniform1i, GLint, GLint) \
  X(void, glGenVertexArrays, GLsizei, GLuint*) \
  X(void, glBindVertexArray, GLuint) \
  X(void, glDeleteVertexArrays, GLsizei, const GLuint*) \
  X(void, glGenBuffers, GLsizei, GLuint*) \
  X(void, glBindBuffer, GLenum, GLuint) \
  X(void, glBufferData, GLenum, GLsizeiptr, const void*, GLenum) \
  X(void, glDeleteBuffers, GLsizei, const GLuint*) \
  X(void, glEnableVertexAttribArray, GLuint) \
  X(void, glVertexAttribPointer, GLuint, GLint, GLenum, GLboolean, GLsizei, const void*) \
  X(void, glGenFramebuffers, GLsizei, GLuint*) \
  X(void, glBindFramebuffer, GLenum, GLuint) \
  X(void, glDeleteFramebuffers, GLsizei, const GLuint*) \
  X(void, glFramebufferRenderbuffer, GLenum, GLenum, GLenum, GLuint) \
  X(void, glFramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint) \
  X(GLenum, glCheckFramebufferStatus, GLenum) \
  X(void, glGenRenderbuffers, GLsizei, GLuint*) \
  X(void, glBindRenderbuffer, GLenum, GLuint) \
  X(void, glDeleteRenderbuffers, GLsizei, const GLuint*) \
  X(void, glRenderbufferStorageMultisample, GLenum, GLsizei, GLenum, GLsizei, GLsizei) \
  X(void, glGenerateMipmap, GLenum) \
  X(void, glBlitFramebuffer, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum)

#define GL_DECLARE(ret, name, ...) typedef ret(APIENTRY* PFN_##name)(__VA_ARGS__); extern PFN_##name name;
GL_FUNCS(GL_DECLARE)
#undef GL_DECLARE

bool LoadGL();
