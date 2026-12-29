// SPDX-License-Identifier: GPL-3.0-or-later
#include <GL/gl.h>
#include <math.h>
#include <stdbool.h>
#include <string.h>

enum { W = GL_WIDTH, H = GL_HEIGHT };
gl_pixel gl_pixels[H][W];
static uint8_t mark[H][W];                                      // the stencil
static bool stencil, textured, adds; static GLenum test = GL_ALWAYS, pass = GL_KEEP;
static float eye[3], sx, sy, tx, ty, near_w; static bool ortho; static GLenum mode;
typedef struct { const uint8_t *p; int stride; } array_t; static array_t at, colour, coord;
static uint8_t texels[256][256];

void glEnable(GLenum w) { if (w == GL_STENCIL_TEST) stencil = true; else if (w == GL_TEXTURE_2D) textured = true; }
void glDisable(GLenum w) { if (w == GL_STENCIL_TEST) stencil = false; else if (w == GL_TEXTURE_2D) textured = false; }
void glBlendFunc(GLenum from, GLenum to) { (void)from; adds = to == GL_ONE; }
void glStencilFunc(GLenum f, GLint ref, GLuint mask) { (void)ref; (void)mask; test = f; }        // ref is always 1
void glStencilOp(GLenum fail, GLenum depth, GLenum p) { (void)fail; (void)depth; pass = p; }
void glClear(GLbitfield w) { if (w & GL_COLOR_BUFFER_BIT) memset(gl_pixels, 0, sizeof gl_pixels); if (w & GL_STENCIL_BUFFER_BIT) memset(mark, 0, sizeof mark); }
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
enum { R, B, A, U, V, NV };                                     // R and B to 1, A to 256, U and V in texels
typedef struct { float x, y, v[NV]; } point;

static int texel(float u, float v)                              // 0 to 256
{
    int x = (int)((u - 0.5f) * 256), y = (int)((v - 0.5f) * 256); if (x < 0) x = 0; if (y < 0) y = 0;
    int i = x >> 8, j = y >> 8, i1 = i < 255 ? i + 1 : 255, j1 = j < 255 ? j + 1 : 255; if (i > 255) i = 255; if (j > 255) j = 255;
    int fx = x & 255, fy = y & 255, a = texels[j][i] * (256 - fx) + texels[j][i1] * fx, b = texels[j1][i] * (256 - fx) + texels[j1][i1] * fx;
    return (a * (256 - fy) + b * fy + 32768) / 65280;
}
static void span(int y, int x0, int x1, const float *v, const float *dx)     // v: at x0's middle
{
    gl_pixel *restrict p = &gl_pixels[y][x0]; int n = x1 - x0;
    if (stencil && pass == GL_REPLACE) memset(&mark[y][x0], 1, (size_t)n);
    if (textured || (stencil && test == GL_EQUAL)) {
        for (int i = 0; i < n; i++) {
            if (stencil && test == GL_EQUAL && !mark[y][x0 + i]) continue;
            int a = (int)(v[A] + dx[A] * (float)i); if (textured) a = a * texel(v[U] + dx[U] * (float)i, v[V] + dx[V] * (float)i) >> 8;
            int r = (int)((v[R] + dx[R] * (float)i) * GL_FULL), b = (int)((v[B] + dx[B] * (float)i) * GL_FULL), k = adds ? 256 : 256 - a;
            r = (p[i].r * k + r * a) >> 8; b = (p[i].b * k + b * a) >> 8; p[i].r = (int16_t)(r > GL_FULL ? GL_FULL : r); p[i].b = (int16_t)(b > GL_FULL ? GL_FULL : b);
        }
        return;
    }
    int32_t a = (int32_t)(v[A] * 256), da = (int32_t)(dx[A] * 256), r = (int32_t)(v[R] * GL_FULL * 16), dr = (int32_t)(dx[R] * GL_FULL * 16), b = (int32_t)(v[B] * GL_FULL * 16), db = (int32_t)(dx[B] * GL_FULL * 16);
    if (adds) for (int i = 0; i < n; i++) {                     // these two loops are the time: gcc makes them vectors
        int32_t k = (a + da * i) >> 8, s = p[i].r + (((r + dr * i) >> 4) * k >> 8), t = p[i].b + (((b + db * i) >> 4) * k >> 8);
        p[i].r = (int16_t)(s > GL_FULL ? GL_FULL : s); p[i].b = (int16_t)(t > GL_FULL ? GL_FULL : t);
    } else for (int i = 0; i < n; i++) {
        int32_t k = (a + da * i) >> 8, s = (p[i].r * (256 - k) + ((r + dr * i) >> 4) * k) >> 8, t = (p[i].b * (256 - k) + ((b + db * i) >> 4) * k) >> 8;
        p[i].r = (int16_t)(s < 0 ? 0 : s > GL_FULL ? GL_FULL : s); p[i].b = (int16_t)(t < 0 ? 0 : t > GL_FULL ? GL_FULL : t);
    }
}
static int edge(float v, int most) { return v <= 0.5f ? 0 : v >= (float)most + 0.5f ? most : (int)ceilf(v - 0.5f); }     // the first middle at or after v
static void triangle(const point *p0, const point *p1, const point *p2)
{
    const point *t; if (p1->y < p0->y) { t = p0; p0 = p1; p1 = t; } if (p2->y < p0->y) { t = p0; p0 = p2; p2 = t; } if (p2->y < p1->y) { t = p1; p1 = p2; p2 = t; }
    float x1 = p1->x - p0->x, y1 = p1->y - p0->y, x2 = p2->x - p0->x, y2 = p2->y - p0->y, area = x1 * y2 - x2 * y1; int y = edge(p0->y, H), end = edge(p2->y, H);
    if (y >= end || fabsf(area) < 1e-6f) return;
    float dx[NV] = { 0 }, dy[NV]; int nv = textured ? NV : U;
    for (int k = 0; k < nv; k++) { float a = p1->v[k] - p0->v[k], b = p2->v[k] - p0->v[k]; dx[k] = (a * y2 - b * y1) / area; dy[k] = (b * x1 - a * x2) / area; }
    for (; y < end; y++) {
        float m = (float)y + 0.5f, l = p0->x + (m - p0->y) * x2 / y2, s = m < p1->y ? p0->x + (m - p0->y) * x1 / y1 : p1->x + (m - p1->y) * (p2->x - p1->x) / (p2->y - p1->y);
        int a = edge(area > 0 ? l : s, W), b = edge(area > 0 ? s : l, W); if (a >= b) continue;
        float v[NV], step[NV]; memcpy(step, dx, sizeof step); for (int k = 0; k < nv; k++) v[k] = p0->v[k] + ((float)a + 0.5f - p0->x) * dx[k] + (m - p0->y) * dy[k];
        for (int k = 0; k < U; k++) {                           // the ends may be a little outside the triangle
            float most = k == A ? 256 : 1, n = (float)(b - a - 1), last = fminf(fmaxf(v[k] + dx[k] * n, 0), most);
            v[k] = fminf(fmaxf(v[k], 0), most); step[k] = n > 0 ? (last - v[k]) / n : 0;
        }
        span(y, a, b, v, step);
    }
}
void glDrawArrays(GLenum m, GLint first, GLsizei n)
{
    (void)m; point p[3]; bool seen = true;
    for (int i = first, k = 0; i < first + n; i++) {
        const float *f = (const float *)(const void *)(at.p + i * at.stride); const uint8_t *c = colour.p + i * colour.stride; point *q = &p[k];
        float w = ortho ? 1 : -(f[2] + eye[2]); if (!ortho && w < near_w) seen = false;         // a triangle that reaches behind the camera is left out
        float o = 1 / w; q->x = tx + (f[0] + eye[0]) * sx * o; q->y = ty + (f[1] + eye[1]) * sy * o;
        q->v[R] = (float)c[0] / 255; q->v[B] = (float)c[2] / 255; q->v[A] = (float)c[3] * 256 / 255;
        if (textured) { const float *g = (const float *)(const void *)(coord.p + i * coord.stride); q->v[U] = g[0] * 256; q->v[V] = g[1] * 256; }
        if (++k == 3) { if (seen) triangle(&p[0], &p[1], &p[2]); k = 0; seen = true; }
    }
}
