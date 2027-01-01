// SPDX-License-Identifier: GPL-3.0-or-later
#include <GL/gl.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>

enum { W = GL_WIDTH, H = GL_HEIGHT };
gl_list gl_out;
static bool stencil, textured, adds; static GLenum test = GL_ALWAYS;
static float eye[3], sx, sy, tx, ty, near_w; static bool ortho; static GLenum mode;
typedef struct { const uint8_t *p; int stride; } array_t; static array_t at, colour, coord;
static uint8_t texels[256][256];

// ---- the list (feeder.py has its form) ----
enum { REGS = 0x02400000, ALIAS = 0x02480000, TEXTURE = 0x02600000,             // ALIAS: a parameter's start, dX and dY are neighbours
       CLIP = 0x46, FILL = 0x49, SWAP = 0x4a, DEPTH = 0x4c, COLOR1 = 0x52, PATH = 0x41, TMU = 0x2c0 };
static uint16_t *room(unsigned n)               // the last half stays free for the end
{
    if (gl_out.n + n >= LIST_HALVES) { gl_out.full = true; return 0; }
    uint16_t *h = gl_out.h + gl_out.n; gl_out.n += n; return h;
}
void gl_words(uint32_t address, unsigned step, const uint32_t *w, unsigned n)
{
    uint16_t *h = room(4 + 2 * n); if (!h) return;
    h[0] = (uint16_t)n; h[1] = (uint16_t)step; h[2] = (uint16_t)(address >> 16); h[3] = (uint16_t)address;
    for (unsigned i = 0; i < n; i++) { h[4 + 2 * i] = (uint16_t)(w[i] >> 16); h[5 + 2 * i] = (uint16_t)w[i]; }
}
static void reg(uint32_t r, uint32_t v) { gl_words(REGS + r, 1, &v, 1); }
static uint32_t bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

enum { FBZ = 1 | 1 << 8 | 1 << 9 | 1 << 14, MARK = 1 << 10, MARKED = 1 << 4 | 4 << 5 | 1 << 20, NOWHERE = 0xffff };      // clip, dither, colour, the back buffer; the depth written; drawn where it was
void gl_setup(void)
{
    // the frame buffer: 512 pixels a row, the second picture at 0x60000, the depth at 0xc0000; the parameters' other addresses
    static const uint32_t INIT[4] = { 0, 8 << 4, 0x60 << 11, 1 }; gl_words(REGS + 0x84, 1, INIT, 4);
    static const uint32_t AREA[2] = { W, H }; gl_words(REGS + CLIP, 1, AREA, 2);
    reg(0x2f, bits(0.5f)); reg(0x37, 0); reg(0x3f, 0); reg(COLOR1, 0);           // W is the same everywhere: what the mark writes is not NOWHERE
    // the font: 8 bits, the value as colour and alpha, bilinear, clamped, in the screen's plane
    static const uint32_t FONT[2] = { 1 << 1 | 1 << 2 | 1 << 6 | 1 << 7 | 2 << 8 | 1 << 12 | 1 << 18 | 1 << 21 | 1 << 27, 0 }; gl_words(REGS + TMU, 1, FONT, 2); reg(TMU + 3, 0);
    glClear(0);                                                                  // the first swap shows this one
}
void gl_leave(void)
{
    glClear(0); reg(SWAP, 0); glClear(0);                                        // both pictures black: without the registers they are not in their places
    static const uint32_t NONE[4]; gl_words(REGS + PATH, 1, NONE, 4); gl_words(REGS + CLIP, 1, NONE, 2); reg(DEPTH, 0); gl_words(REGS + TMU, 1, NONE, 2); gl_words(REGS + 0x84, 1, NONE, 4);
}
bool gl_font(unsigned part)
{
    enum { ROWS = 100 };
    for (unsigned y = part * ROWS; y < (part + 1) * ROWS && y < 256; y++) { uint32_t w[64]; memcpy(w, texels[y], sizeof w); gl_words(TEXTURE + y * 128, 2, w, 64); }
    return (part + 1) * ROWS < 256;
}

// ---- the calls ----
void glEnable(GLenum w) { if (w == GL_STENCIL_TEST) stencil = true; else if (w == GL_TEXTURE_2D) textured = true; }
void glDisable(GLenum w) { if (w == GL_STENCIL_TEST) stencil = false; else if (w == GL_TEXTURE_2D) textured = false; }
void glBlendFunc(GLenum from, GLenum to) { (void)from; adds = to == GL_ONE; }
void glStencilFunc(GLenum f, GLint ref, GLuint mask) { (void)ref; (void)mask; test = f; }        // ref is always 1
void glStencilOp(GLenum fail, GLenum depth, GLenum p) { (void)fail; (void)depth; (void)p; }
void glClear(GLbitfield w) { (void)w; reg(DEPTH, NOWHERE); reg(0x44, FBZ | MARK); reg(FILL, 0); reg(DEPTH, NOWHERE - 1); }      // always everything, to black
void glMatrixMode(GLenum m) { mode = m; }
void glLoadIdentity(void) { if (mode == GL_MODELVIEW) eye[0] = eye[1] = eye[2] = 0; }
void glTranslatef(GLfloat x, GLfloat y, GLfloat z) { eye[0] += x; eye[1] += y; eye[2] += z; }
void glFrustum(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)          // symmetric
{
    (void)f; ortho = false; near_w = (float)n; sx = (float)(n / (r - l) * W); sy = (float)(-n / (t - b) * H); tx = W / 2.0f; ty = H / 2.0f;
}
void glOrtho(GLdouble l, GLdouble r, GLdouble b, GLdouble t, GLdouble n, GLdouble f)
{
    (void)n; (void)f; ortho = true; sx = (float)(W / (r - l)); sy = (float)(H / (b - t)); tx = (float)-l * sx; ty = (float)-t * sy;
}
void glVertexPointer(GLint n, GLenum t, GLsizei s, const GLvoid *p) { (void)n; (void)t; at = (array_t){ p, s }; }
void glColorPointer(GLint n, GLenum t, GLsizei s, const GLvoid *p) { (void)n; (void)t; colour = (array_t){ p, s }; }
void glTexCoordPointer(GLint n, GLenum t, GLsizei s, const GLvoid *p) { (void)n; (void)t; coord = (array_t){ p, s }; }
void glGenTextures(GLsizei n, GLuint *names) { while (n--) names[n] = (GLuint)n + 1; }
void glTexImage2D(GLenum g, GLint l, GLint i, GLsizei w, GLsizei h, GLint b, GLenum f, GLenum t, const GLvoid *p)
{
    (void)g; (void)l; (void)i; (void)b; (void)f; (void)t; if (w == 256 && h == 256) memcpy(texels, p, sizeof texels);
}

// ---- triangles ----
typedef struct { float x, y, c[4], u, v; } point;               // c: 0 to 255
static uint16_t *run;                                           // the triangles' count, while they follow each other
static int whole(float v) { return (int)floorf(v * 16 + 0.5f); }
static void triangle(const point *const p[3])
{
    int x[3], y[3]; for (int k = 0; k < 3; k++) { x[k] = whole(p[k]->x); y[k] = whole(p[k]->y); }
    if ((x[1] - x[0]) * (y[2] - y[0]) == (x[2] - x[0]) * (y[1] - y[0])) return;
    if (textured) {
        float ax = p[1]->x - p[0]->x, ay = p[1]->y - p[0]->y, bx = p[2]->x - p[0]->x, by = p[2]->y - p[0]->y, o = 1 / (ax * by - bx * ay); uint32_t w[6];
        for (int k = 0; k < 2; k++) {
            float s = k ? p[0]->v : p[0]->u, a = (k ? p[1]->v : p[1]->u) - s, b = (k ? p[2]->v : p[2]->u) - s;
            w[3 * k] = bits(s); w[3 * k + 1] = bits((a * by - b * ay) * o); w[3 * k + 2] = bits((b * ax - a * bx) * o);
        }
        gl_words(ALIAS + 0x37, 1, w, 6); run = 0;
    }
    uint16_t *h = room(run ? 12 : 13); if (!h) return;
    if (!run) { run = h++; *run = 0x8000; }
    ++*run;
    for (int k = 0; k < 3; k++, h += 4) {
        const float *c = p[k]->c; h[0] = (uint16_t)x[k]; h[1] = (uint16_t)y[k];
        h[2] = (uint16_t)((unsigned)(c[0] + 0.5f) << 8 | (unsigned)(c[1] + 0.5f)); h[3] = (uint16_t)((unsigned)(c[2] + 0.5f) << 8 | (unsigned)(c[3] + 0.5f));
    }
}
enum { MARGIN = 256 };                                          // a corner is within 2,048 pixels; the core clips to the screen
static float outside(const point *p, int side) { return side == 0 ? -MARGIN - p->x : side == 1 ? p->x - (W + MARGIN) : side == 2 ? -MARGIN - p->y : p->y - (H + MARGIN); }
static void clipped(const point *t)
{
    point a[8], b[8]; int n = 3; memcpy(a, t, 3 * sizeof *t);
    for (int side = 0; side < 4 && n; side++) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            const point *p = &a[i], *q = &a[(i + 1) % n]; float d = outside(p, side), e = outside(q, side);
            if (d <= 0) b[m++] = *p;
            if ((d <= 0) == (e <= 0)) continue;
            const float *f = &p->x, *g = &q->x; float s = d / (d - e), *o = &b[m++].x; for (unsigned k = 0; k < sizeof *p / 4; k++) o[k] = f[k] + (g[k] - f[k]) * s;
        }
        n = m; memcpy(a, b, sizeof a);
    }
    for (int i = 2; i < n; i++) triangle((const point *const[3]){ &a[0], &a[i - 1], &a[i] });
}
void glDrawArrays(GLenum m, GLint first, GLsizei n)
{
    bool marks = stencil && test == GL_ALWAYS, marked = stencil && test == GL_EQUAL; (void)m;
    // the colour is the corners'. The alpha too, or with the font the font's times it
    const uint32_t state[4] = { 1 << 26 | (textured ? 1 << 27 | 1 << 2 | 1 << 19 | 1 << 22 : 0), 0, 1 << 4 | 1 << 8 | (adds ? 4 : 5) << 12, FBZ | (marks ? MARK : 0) | (marked ? MARKED : 0) };
    gl_words(REGS + PATH, 1, state, 4); run = 0;
    for (int i = first; i + 2 < first + n; i += 3) {
        point p[3]; bool seen = true, any = false;
        for (int k = 0; k < 3; k++) {
            const float *f = (const float *)(const void *)(at.p + (i + k) * at.stride); const uint8_t *c = colour.p + (i + k) * colour.stride; point *q = &p[k];
            float w = ortho ? 1 : -(f[2] + eye[2]), o = 1 / w; if (!ortho && w < near_w) seen = false;       // a triangle that reaches behind the camera is left out
            q->x = tx + (f[0] + eye[0]) * sx * o; q->y = ty + (f[1] + eye[1]) * sy * o; q->u = q->v = 0;
            for (int j = 0; j < 4; j++) q->c[j] = c[j];
            any |= c[3] != 0;
            if (textured) { const float *g = (const float *)(const void *)(coord.p + (i + k) * coord.stride); q->u = g[0] * 256; q->v = g[1] * 256; }
        }
        if (!seen || !any) continue;
        float x0 = fminf(p[0].x, fminf(p[1].x, p[2].x)), x1 = fmaxf(p[0].x, fmaxf(p[1].x, p[2].x)), y0 = fminf(p[0].y, fminf(p[1].y, p[2].y)), y1 = fmaxf(p[0].y, fmaxf(p[1].y, p[2].y));
        if (x1 <= 0 || x0 >= W || y1 <= 0 || y0 >= H) continue;
        if (x0 < -MARGIN || x1 > W + MARGIN || y0 < -MARGIN || y1 > H + MARGIN) clipped(p); else triangle((const point *const[3]){ &p[0], &p[1], &p[2] });
    }
    run = 0;
}
