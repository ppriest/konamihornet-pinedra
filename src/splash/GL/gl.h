// SPDX-License-Identifier: GPL-3.0-or-later
// The part of OpenGL 1 that splash.c calls, made into lists for the core's Voodoo (gl.c, feeder.py).
//   - No depth test: what splash.c tests lies in one plane, or does not overlap, and passes by GL_LEQUAL.
//   - The Voodoo has no stencil: what marks it writes the depth buffer in its place.
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef unsigned GLenum, GLuint, GLbitfield; typedef int GLint, GLsizei; typedef float GLfloat; typedef double GLdouble; typedef unsigned char GLubyte, GLboolean; typedef void GLvoid;

enum { GL_ZERO, GL_ONE, GL_TRUE = 1, GL_TRIANGLES = 4, GL_DEPTH_BUFFER_BIT = 0x100, GL_STENCIL_BUFFER_BIT = 0x400, GL_COLOR_BUFFER_BIT = 0x4000,
       GL_LESS = 0x201, GL_EQUAL, GL_LEQUAL, GL_ALWAYS = 0x207, GL_SRC_ALPHA = 0x302, GL_ONE_MINUS_SRC_ALPHA, GL_BACK = 0x405, GL_CCW = 0x901, GL_CULL_FACE = 0xb44, GL_LIGHTING = 0xb50,
       GL_DEPTH_TEST = 0xb71, GL_STENCIL_TEST = 0xb90, GL_BLEND = 0xbe2, GL_UNPACK_ALIGNMENT = 0xcf5, GL_TEXTURE_2D = 0xde1, GL_UNSIGNED_BYTE = 0x1401, GL_FLOAT = 0x1406,
       GL_MODELVIEW = 0x1700, GL_PROJECTION, GL_ALPHA = 0x1906, GL_KEEP = 0x1e00, GL_REPLACE, GL_VERSION = 0x1f02, GL_LINEAR = 0x2601, GL_TEXTURE_MAG_FILTER = 0x2800, GL_TEXTURE_MIN_FILTER,
       GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_VERTEX_ARRAY = 0x8074, GL_COLOR_ARRAY = 0x8076, GL_TEXTURE_COORD_ARRAY = 0x8078, GL_CLAMP_TO_EDGE = 0x812f };

enum { GL_WIDTH = 512, GL_HEIGHT = 384 };
enum { LIST_HALVES = 0x8000 };                  // a bank of the shared RAM
typedef struct { uint16_t h[LIST_HALVES]; uint32_t n; bool full; } gl_list;
extern gl_list gl_out;                          // where the calls go. The caller empties it
void gl_words(uint32_t address, unsigned step, const uint32_t *w, unsigned n);  // to the Voodoo, by the SHARC's word address
void gl_setup(void);                            // the Voodoo's registers after a reset
void gl_leave(void);                            // ... to 0 again: a session's reset leaves them
bool gl_font(unsigned part);                    // the texture, a list a part; false: that was the last

void glEnable(GLenum what); void glDisable(GLenum what); void glClear(GLbitfield what); void glBlendFunc(GLenum from, GLenum to);
void glStencilFunc(GLenum f, GLint ref, GLuint mask); void glStencilOp(GLenum fail, GLenum depth, GLenum pass);
void glMatrixMode(GLenum mode); void glLoadIdentity(void); void glTranslatef(GLfloat x, GLfloat y, GLfloat z);
void glFrustum(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f); void glOrtho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f);
void glVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p); void glColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p);
void glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *p); void glDrawArrays(GLenum mode, GLint first, GLsizei n);
void glTexImage2D(GLenum target, GLint level, GLint format, GLsizei w, GLsizei h, GLint border, GLenum from, GLenum type, const GLvoid *p);
void glGenTextures(GLsizei n, GLuint *names);

static inline void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { (void)x; (void)y; (void)w; (void)h; }
static inline void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) { (void)r; (void)g; (void)b; (void)a; }
static inline void glClearDepth(GLdouble d) { (void)d; }
static inline void glClearStencil(GLint s) { (void)s; }
static inline void glDepthMask(GLboolean on) { (void)on; }
static inline void glDepthFunc(GLenum f) { (void)f; }
static inline void glEnableClientState(GLenum a) { (void)a; }
static inline void glDisableClientState(GLenum a) { (void)a; }
static inline void glBindTexture(GLenum target, GLuint name) { (void)target; (void)name; }
static inline void glPixelStorei(GLenum what, GLint v) { (void)what; (void)v; }
static inline void glTexParameteri(GLenum target, GLenum what, GLint v) { (void)target; (void)what; (void)v; }
static inline void glMultMatrixf(const GLfloat *m) { (void)m; }        // for a turned screen alone
static inline const GLubyte *glGetString(GLenum what) { (void)what; return 0; }
