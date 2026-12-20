#include "bean.h"
#include "christmas.h"

#include <math.h>
#include <string.h>

#define C         (BEAN_SIZE / 2)          /* 233: the centre, and the screen's radius */
#define EDGE64    (C * 64)
#define NA        4096                     /* angle steps round the circle */
#define QA        (NA / 4)
#define PI_F      3.14159265f

/* The membrane: its inner edge sits at R(angle), the screen edge is its outside. */
#define R0        216.0f                   /* the inner edge, quiet */
#define R_MIN     (R0 - 56.0f)             /* the deepest a bulge goes */

/* Colour by depth d = r - R: 1/4 px steps from DMIN to DMIN + NL/4 px. */
#define DMIN      (-80)
#define NL        544

/* The bean: its size, and the box it never leaves (even edges, for the panel). */
#define BEAN_S    168.0f
#define BX0       132
#define BY1       334
#if BEAN_CHRISTMAS
/* The box grows up and right for the hat: its tip flops towards 1 o'clock. */
#define BX1       340
#define BY0       92
#else
#define BX1       334
#define BY0       132
#endif
#define BOXW      (BX1 - BX0)
#define SUB       8                        /* sub-rows per pixel row, for smooth edges */
#define SPR       176                      /* the body's colour sprite, per side */

/* Its outline (unit square, notch on the right), a closed Catmull-Rom. */
static const float OUTLINE[][2] = {
    {0.62f, 0.02f}, {0.88f, 0.15f}, {0.86f, 0.33f}, {0.74f, 0.47f},
    {0.79f, 0.60f}, {0.98f, 0.74f}, {0.88f, 0.95f}, {0.55f, 0.99f},
    {0.16f, 0.88f}, {0.00f, 0.58f}, {0.14f, 0.24f}, {0.36f, 0.06f},
};
#define NCTRL     (int)(sizeof OUTLINE / sizeof OUTLINE[0])
#define PER_SEG   12
#define NPTS      (NCTRL * PER_SEG)

#if BEAN_CHRISTMAS
/*
 * The Santa hat, in the same unit square (v < 0 is above Bean), so it breathes,
 * squashes and drifts with it. A red cone leaning right whose tip flops over,
 * and on top of it a white brim along the slope of Bean's head (its lower edge
 * well above the eyes, which reach up to v 0.34 while thinking) and a pompom.
 */
static const float CONE[][2] = {
    {0.24f, 0.10f}, {0.30f, -0.04f}, {0.44f, -0.17f}, {0.62f, -0.26f}, {0.80f, -0.26f},
    {0.93f, -0.18f}, {1.00f, -0.08f}, {0.91f, -0.11f}, {0.84f, -0.08f}, {0.87f, 0.09f},
    {0.60f, 0.10f},
};
/*
 * The cone is as wide as the brim, so the hat's sides rise from the brim's
 * ends: a cone narrower than the head reads as a cap balanced on top.
 *
 * The brim is the cuff round the head, seen a little from the front: its
 * lower edge bows down across the forehead rather than following the crown,
 * and it ends just outside Bean on both sides in rounded caps, high on the
 * head. A cap that stops inside the outline reads as cut off, one that runs
 * down the sides as drooping.
 */
static const float BRIM[][2] = {
    {0.16f, 0.14f}, {0.24f, 0.04f}, {0.40f, -0.02f}, {0.60f, -0.03f}, {0.78f, 0.00f},
    {0.90f, 0.07f}, {0.95f, 0.13f}, {0.91f, 0.19f}, {0.80f, 0.15f}, {0.60f, 0.13f},
    {0.42f, 0.14f}, {0.30f, 0.18f}, {0.22f, 0.23f}, {0.14f, 0.22f},
};
#define HAT_SEG   8
#define NCONE     ((int)(sizeof CONE / sizeof CONE[0]) * HAT_SEG)
#define NBRIM     ((int)(sizeof BRIM / sizeof BRIM[0]) * HAT_SEG)
#define POM_U     0.985f
#define POM_V     (-0.10f)
#define POM_R     0.055f
#define HAT_TOP   (-0.27f)
#define HAT_SHADE 8       /* px the brim's shadow falls below it */
#define HAT_U0    0.06f   /* left of the brim's left end */
#endif

static const uint8_t BAYER[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};

typedef struct {
    float ymin, ymax, x, dxdy;
} edge_t;

/* Springs, so the membrane and the bean move like something soft. */
typedef struct {
    float x, v;
} spring_t;

static uint32_t *s_q;          /* a quarter of the screen: r * 64, angle << 16 */
static uint32_t *s_spr;        /* the body's colours, 0xRRGGBB */
static float *s_sin;           /* sin over NA steps */
static float s_pts[NPTS][2];

static int32_t s_r[NA + 1];    /* this frame: the inner edge at each angle, * 64 */
static uint16_t s_lut[16][NL]; /* this frame: colour by depth, one per dither cell */
static int s_inner64, s_inner_prev64;

static edge_t s_edges[NPTS];
static int s_nedges;
static float s_bean_y0, s_bean_y1;
static float s_cxs, s_bottom, s_sx, s_sy;
static float s_eye_x[2], s_eye_y, s_eye_hw, s_eye_hh;
static float s_cov[BOXW + 2];
#if BEAN_CHRISTMAS
static float s_cone_pts[NCONE][2], s_brim_pts[NBRIM][2];
static edge_t s_cone_e[NCONE], s_brim_e[NBRIM];
static int s_ncone, s_nbrim;
static float s_cone_cov[BOXW + 2], s_brim_cov[BOXW + 2], s_shade[BOXW + 2], s_tmp[BOXW + 2];
static float s_hat_y0, s_hat_y1, s_hat_x0, s_hat_x1, s_brim_y0;
static float s_pom_x, s_pom_y, s_pom_r;
#endif

static float s_t_prev = -1.0f;
static spring_t s_lvl, s_low, s_high;
static float s_attn;           /* 0..1: listening, eyes down */
static float s_think, s_speak; /* 0..1: easing into and out of those poses */
static float s_orbit;          /* where the thinking bulge is, radians */
static float s_ph_low, s_ph_high;

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline float smooth(float e0, float e1, float v)
{
    float t = clampf((v - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

static inline void mix3(float *c, const float *a, const float *b, float t)
{
    for (int i = 0; i < 3; i++) {
        c[i] = a[i] + (b[i] - a[i]) * t;
    }
}

/* RGB 0..255 to the panel's byte-swapped RGB565, ordered-dithered. */
static inline uint16_t pack(float r, float g, float b, int bay)
{
    float o = (bay + 0.5f) / 16.0f;
    int r5 = (int)(r * (31.0f / 255.0f) + o);
    int g6 = (int)(g * (63.0f / 255.0f) + o);
    int b5 = (int)(b * (31.0f / 255.0f) + o);
    r5 = r5 < 0 ? 0 : r5 > 31 ? 31 : r5;
    g6 = g6 < 0 ? 0 : g6 > 63 ? 63 : g6;
    b5 = b5 < 0 ? 0 : b5 > 31 ? 31 : b5;
    uint16_t c = (uint16_t)(r5 << 11 | g6 << 5 | b5);
    return (uint16_t)(c >> 8 | c << 8);
}

static inline void unpack(uint16_t px, float *c)
{
    uint16_t v = (uint16_t)(px >> 8 | px << 8);
    c[0] = (float)(v >> 11) * (255.0f / 31.0f);
    c[1] = (float)((v >> 5) & 63) * (255.0f / 63.0f);
    c[2] = (float)(v & 31) * (255.0f / 31.0f);
}

static void hex(uint32_t h, float *c)
{
    c[0] = (float)(h >> 16 & 255);
    c[1] = (float)(h >> 8 & 255);
    c[2] = (float)(h & 255);
}

/* A closed Catmull-Rom through `nctrl` points, `per` points a segment. */
static void build_curve(const float (*ctrl)[2], int nctrl, int per, float (*pts)[2])
{
    int n = 0;
    for (int i = 0; i < nctrl; i++) {
        const float *p0 = ctrl[(i + nctrl - 1) % nctrl];
        const float *p1 = ctrl[i];
        const float *p2 = ctrl[(i + 1) % nctrl];
        const float *p3 = ctrl[(i + 2) % nctrl];
        for (int s = 0; s < per; s++) {
            float t = (float)s / per, t2 = t * t, t3 = t2 * t;
            for (int k = 0; k < 2; k++) {
                pts[n][k] = 0.5f * (2.0f * p1[k] + (-p0[k] + p2[k]) * t +
                                    (2.0f * p0[k] - 5.0f * p1[k] + 4.0f * p2[k] - p3[k]) * t2 +
                                    (-p0[k] + 3.0f * p1[k] - 3.0f * p2[k] + p3[k]) * t3);
            }
            n++;
        }
    }
}

static void build_outline(void)
{
    build_curve(OUTLINE, NCTRL, PER_SEG, s_pts);
#if BEAN_CHRISTMAS
    build_curve(CONE, NCONE / HAT_SEG, HAT_SEG, s_cone_pts);
    build_curve(BRIM, NBRIM / HAT_SEG, HAT_SEG, s_brim_pts);
#endif
}

/*
 * A unit-space point on screen this frame. `sway` moves the top of the hat
 * sideways, more the higher it is, so the tip lags Bean like cloth.
 */
static inline void to_screen(const float *p, float sway, float *x, float *y)
{
#if BEAN_CHRISTMAS
    float lift = p[1] < 0 ? p[1] / HAT_TOP : 0.0f;
    *x = s_cxs + (p[0] - 0.5f + sway * lift * lift) * BEAN_S * s_sx;
#else
    (void)sway;
    *x = s_cxs + (p[0] - 0.5f) * BEAN_S * s_sx;
#endif
    *y = s_bottom - (1.0f - p[1]) * BEAN_S * s_sy;
}

/* The outline's edges on screen, for the scanline fill; its y extent too. */
static int make_edges(const float (*pts)[2], int n, float sway, edge_t *edges, float *ymin, float *ymax)
{
    int ne = 0;
    *ymin = 1e9f;
    *ymax = -1e9f;
    for (int i = 0; i < n; i++) {
        float x0, y0, x1, y1;
        to_screen(pts[i], sway, &x0, &y0);
        to_screen(pts[(i + 1) % n], sway, &x1, &y1);
        *ymin = fminf(*ymin, y0);
        *ymax = fmaxf(*ymax, y0);
        if (y0 == y1) {
            continue;
        }
        if (y0 < y1) {
            edges[ne++] = (edge_t){y0, y1, x0, (x1 - x0) / (y1 - y0)};
        } else {
            edges[ne++] = (edge_t){y1, y0, x1, (x0 - x1) / (y0 - y1)};
        }
    }
    return ne;
}

/* The body: a radial gradient lit from the top left, and a soft highlight. */
static void build_sprite(void)
{
    float c0[3], c1[3], c2[3], white[3] = {255, 255, 255};
    hex(0xFF856E, c0);
    hex(0xFC5747, c1);
    hex(0xDB4036, c2);
    const float rot = 28.0f * PI_F / 180.0f, cr = cosf(rot), sr = sinf(rot);
    for (int j = 0; j < SPR; j++) {
        for (int i = 0; i < SPR; i++) {
            float u = (i + 0.5f) / SPR, v = (j + 0.5f) / SPR;
            float g = sqrtf((u - 0.36f) * (u - 0.36f) + (v - 0.30f) * (v - 0.30f)) / 0.75f;
            float c[3];
            if (g < 0.5f) {
                mix3(c, c0, c1, smooth(0.0f, 1.0f, g / 0.5f));
            } else {
                mix3(c, c1, c2, smooth(0.0f, 1.0f, clampf((g - 0.5f) / 0.5f, 0.0f, 1.0f)));
            }
            float hx = u - 0.37f, hy = v - 0.26f;
            float px = hx * cr + hy * sr, py = -hx * sr + hy * cr;
            float e = sqrtf((px / 0.11f) * (px / 0.11f) + (py / 0.055f) * (py / 0.055f));
            mix3(c, c, white, 0.42f * (1.0f - smooth(0.45f, 1.45f, e)));
            s_spr[j * SPR + i] = (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | (uint32_t)c[2];
        }
    }
}

bool bean_init(void *(*alloc)(size_t))
{
    if (!s_q) {
        s_q = alloc(sizeof(uint32_t) * C * C);
        s_spr = alloc(sizeof(uint32_t) * SPR * SPR);
        s_sin = alloc(sizeof(float) * NA);
        if (!s_q || !s_spr || !s_sin) {
            return false;
        }
        for (int iy = 0; iy < C; iy++) {
            for (int ix = 0; ix < C; ix++) {
                float fx = ix + 0.5f, fy = iy + 0.5f;
                uint32_t r64 = (uint32_t)(sqrtf(fx * fx + fy * fy) * 64.0f + 0.5f);
                uint32_t a = (uint32_t)(atan2f(fy, fx) / (PI_F / 2) * QA + 0.5f);
                s_q[iy * C + ix] = (r64 > 0xFFFF ? 0xFFFF : r64) | a << 16;
            }
        }
        for (int i = 0; i < NA; i++) {
            s_sin[i] = sinf(2.0f * PI_F * i / NA);
        }
        build_outline();
        build_sprite();
    }
    s_t_prev = -1.0f;
    s_lvl = s_low = s_high = (spring_t){0};
    s_attn = s_think = s_speak = s_orbit = 0.0f;
    s_inner64 = s_inner_prev64 = (int)(R_MIN * 64) - 64 * 64;
    return true;
}

static void spring_step(spring_t *s, float target, float hz, float zeta, float dt)
{
    float w = 2.0f * PI_F * hz;
    for (int i = 0; i < 4; i++) {
        float h = dt / 4;
        s->v += (w * w * (target - s->x) - 2.0f * zeta * w * s->v) * h;
        s->x += s->v * h;
    }
}

/* sin of k * angle + phase (radians), from the table. */
static inline float wave(int i, int k, float phase)
{
    int p = (int)(phase * (NA / (2.0f * PI_F)));
    return s_sin[(k * i + p) & (NA - 1)];
}

static void membrane_colour(float d, float level, float glow, float sigma, float *out)
{
    float rim[3], body[3], deep[3], dark[3], bright[3];
    hex(0xFF9C88, rim);
    hex(0xFFC9BC, bright);
    hex(0xF65444, body);
    hex(0xB9372D, deep);
    hex(0x5E1A16, dark);
    mix3(rim, rim, bright, 0.55f * level);

    float in[3] = {0, 0, 0};
    if (d < 0.5f) {
        float reach = 3.0f * sigma;
        float k = (expf(d / sigma) - expf(-3.0f)) / (1.0f - expf(-3.0f));
        if (d > -reach && k > 0) {
            for (int i = 0; i < 3; i++) {
                in[i] = body[i] * glow * k;
            }
        }
    }
    float m[3];
    float dm = d < 0 ? 0 : d;
    mix3(m, rim, body, smooth(0.0f, 5.0f, dm));
    mix3(m, m, deep, smooth(4.0f, 26.0f, dm));
    mix3(m, m, dark, smooth(24.0f, 64.0f, dm));
    mix3(out, in, m, clampf(d + 0.5f, 0.0f, 1.0f));
}

void bean_frame(float t, const bean_sound_t *sound, bean_pose_t pose)
{
    float dt = s_t_prev < 0 ? 0.0f : clampf(t - s_t_prev, 0.0f, 0.1f);
    s_t_prev = t;

    spring_step(&s_lvl, clampf(sound->level, 0, 1), 2.2f, 0.55f, dt);
    spring_step(&s_low, clampf(sound->low, 0, 1), 2.0f, 0.5f, dt);
    spring_step(&s_high, clampf(sound->high, 0, 1), 3.2f, 0.6f, dt);
    float L = clampf(s_lvl.x, -0.2f, 1.3f), lo = clampf(s_low.x, -0.2f, 1.3f), hi = clampf(s_high.x, -0.2f, 1.3f);
    float Lp = clampf(L, 0, 1);
    bool heard = pose == BEAN_LISTEN && sound->level > 0.06f;
    s_attn += ((heard ? 1.0f : 0.0f) - s_attn) * clampf(dt / (heard ? 0.25f : 1.6f), 0, 1);
    s_think += ((pose == BEAN_THINK ? 1.0f : 0.0f) - s_think) * clampf(dt / 0.3f, 0, 1);
    s_speak += ((pose == BEAN_SPEAK ? 1.0f : 0.0f) - s_speak) * clampf(dt / 0.3f, 0, 1);
    if (s_think > 0.01f) {
        s_orbit += dt * 2.0f * PI_F / 1.1f;
    }
    s_ph_low += dt * (0.5f + 1.2f * Lp);
    s_ph_high += dt * (2.0f + 5.0f * clampf(hi, 0, 1));

    /* The inner edge: slow breathing waves when quiet, bulges and ripples with sound. */
    float breath = sinf(t * 1.6f);
    int rmin = 1 << 30;
    for (int i = 0; i < NA; i++) {
        float r = R0;
        r += 1.4f * wave(i, 2, 0.45f * t);
        r += 1.0f * wave(i, 3, -0.35f * t + 1.3f);
        r += 0.6f * wave(i, 5, 0.6f * t + 2.1f);
        r -= 1.2f * breath;
        float lobes = 0.5f + 0.25f * wave(i, 3, 0.8f * s_ph_low) + 0.25f * wave(i, 4, -0.6f * s_ph_low + 0.5f);
        r -= lo * 38.0f * (0.2f + 0.8f * lobes * lobes);
        r -= hi * (5.0f * wave(i, 11, -s_ph_high) + 3.5f * wave(i, 7, 0.8f * s_ph_high + 1.0f) + 5.0f);
        r -= L * 5.0f;
        if (s_think > 0.01f) {
            /* Thinking: one soft swell travels round the edge, about once a second. */
            float q = 0.5f + 0.5f * wave(i, 1, 0.5f * PI_F - s_orbit);
            q *= q;
            r -= s_think * (1.5f + 11.0f * q * q);
        }
        r = clampf(r, R_MIN, R0 + 8.0f);
        int r64 = (int)(r * 64.0f);
        s_r[i] = r64;
        if (r64 < rmin) {
            rmin = r64;
        }
    }
    s_r[NA] = s_r[0];

    float glow = 0.07f + 0.38f * Lp + 0.03f * breath + 0.06f * s_think;
    float sigma = 4.0f + 10.0f * Lp;
    s_inner_prev64 = s_inner64;
    s_inner64 = rmin - (int)((3.0f * sigma + 2.0f) * 64.0f);
    for (int li = 0; li < NL; li++) {
        float d = DMIN + (li + 0.5f) / 4.0f;
        float c[3];
        membrane_colour(d, Lp, glow, sigma, c);
        for (int b = 0; b < 16; b++) {
            s_lut[b][li] = pack(c[0], c[1], c[2], BAYER[b]);
        }
    }

    /* The bean: breathing from its bottom, squashing a little with the sound. */
    float b = sinf(t * 1.6f) * 0.0125f;
    float sq = 0.03f * L;
    s_sx = 1.0f - b + 0.6f * sq;
    s_sy = 1.0f + b - sq;
    float bx = C - BEAN_S / 2 + 4.0f * sinf(t / 37.0f);
    float by = C - BEAN_S / 2 + 4.0f * sinf(t / 53.0f + 1.0f);
    s_cxs = bx + 0.5f * BEAN_S;
    s_bottom = by + BEAN_S;

    s_nedges = make_edges(s_pts, NPTS, 0.0f, s_edges, &s_bean_y0, &s_bean_y1);

#if BEAN_CHRISTMAS
    /*
     * The tip trails the breath by a beat and leans out a touch with the
     * sound: soft, never more than a few pixels.
     */
    float sway = 0.012f * sinf(t * 1.6f - 1.3f) + 0.006f * sinf(t * 0.61f) + 0.02f * clampf(L, 0, 1);
    float ya, yb;
    s_ncone = make_edges(s_cone_pts, NCONE, sway, s_cone_e, &s_hat_y0, &s_hat_y1);
    s_nbrim = make_edges(s_brim_pts, NBRIM, 0.0f, s_brim_e, &ya, &yb);
    s_brim_y0 = ya;
    s_hat_y0 = fminf(s_hat_y0, ya);
    s_hat_y1 = fmaxf(s_hat_y1, yb);
    const float pom[2] = {POM_U, POM_V};
    to_screen(pom, sway, &s_pom_x, &s_pom_y);
    s_pom_r = POM_R * BEAN_S * 0.5f * (s_sx + s_sy);
    s_hat_y0 = fminf(s_hat_y0, s_pom_y - s_pom_r);
    s_hat_x0 = s_cxs + (HAT_U0 - 0.5f) * BEAN_S * s_sx - 4.0f;
    s_hat_x1 = s_pom_x + s_pom_r + 2.0f;
#endif

    /*
     * Eyes: capsules that blink every 4.2 s and look down while listening, up
     * and aside, a little narrowed, while thinking, and at you while speaking.
     */
    float w = 0.085f * BEAN_S, h = 1.15f * w;
    float ph = fmodf(t, 4.2f);
    if (ph < 0.12f) {
        h *= 1.0f - 0.85f * sinf(PI_F * ph / 0.12f);
    }
    h *= 1.0f - 0.12f * s_think;
    float glance = 0.012f * BEAN_S * sinf(t * 0.23f) * sinf(t * 0.37f + 0.6f) * clampf(1.0f - s_think - s_speak, 0, 1);
    glance += 0.035f * BEAN_S * s_think;
    float ex = 0.5f - 0.04f, ey = 0.5f - 0.06f + 0.05f * s_attn - 0.05f * s_think - 0.015f * s_speak;
    float gap = (0.085f + 0.1f) / 2.0f;
    for (int k = 0; k < 2; k++) {
        float u = ex + (k ? gap : -gap);
        s_eye_x[k] = s_cxs + (u - 0.5f) * BEAN_S * s_sx + glance;
    }
    s_eye_y = s_bottom - (1.0f - ey) * BEAN_S * s_sy;
    s_eye_hw = w * s_sx / 2;
    s_eye_hh = h * s_sy / 2;
}

static int even_down(float v)
{
    int i = (int)floorf(v);
    i &= ~1;
    return i < 0 ? 0 : i > BEAN_SIZE ? BEAN_SIZE : i;
}

static int even_up(float v)
{
    int i = (int)ceilf(v);
    i = (i + 1) & ~1;
    return i < 0 ? 0 : i > BEAN_SIZE ? BEAN_SIZE : i;
}

int bean_spans(int y0, int y1, bool full, int16_t *x0, int16_t *x1)
{
    if (full) {
        x0[0] = 0;
        x1[0] = BEAN_SIZE;
        return 1;
    }
    float near = 1e9f, far = 0.0f;
    for (int y = y0; y < y1; y++) {
        float yc = fabsf(y + 0.5f - C);
        near = fminf(near, yc);
        far = fmaxf(far, yc);
    }
    int n = 0;
    int16_t a[3], b[3];
    if (near < C) {
        float wo = sqrtf((float)C * C - near * near) + 1.0f;
        float rin = (float)(s_inner64 < s_inner_prev64 ? s_inner64 : s_inner_prev64) / 64.0f;
        float wi = far < rin ? sqrtf(rin * rin - far * far) - 1.0f : -1.0f;
        if (wi <= 0) {
            a[n] = (int16_t)even_down(C - wo), b[n++] = (int16_t)even_up(C + wo);
        } else {
            a[n] = (int16_t)even_down(C - wo), b[n++] = (int16_t)even_up(C - wi);
            a[n] = (int16_t)even_down(C + wi), b[n++] = (int16_t)even_up(C + wo);
        }
    }
    if (y0 < BY1 && y1 > BY0) {
        /* Keep the ranges in x order: the box goes between the two ring parts. */
        int bx0 = BX0;
#if BEAN_CHRISTMAS
        /*
         * Above y 132 there is only the hat. The brim's left cap lies below
         * that row; its upper edge, the leftmost thing up there, stays right
         * of x 172 however Bean drifts (the preview's frames are identical
         * with and without this cut).
         */
        if (y1 <= 132) {
            bx0 = 172;
        }
#endif
        int at = n;
        while (at > 0 && a[at - 1] > bx0) {
            a[at] = a[at - 1], b[at] = b[at - 1];
            at--;
        }
        a[at] = (int16_t)bx0, b[at] = BX1;
        n++;
    }
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (m > 0 && a[i] <= x1[m - 1]) {
            if (b[i] > x1[m - 1]) {
                x1[m - 1] = b[i];
            }
        } else {
            x0[m] = a[i], x1[m] = b[i];
            m++;
        }
    }
    return m;
}

/* How much of each pixel in row y a shape covers, into `cov` over the box. */
static void coverage(const edge_t *edges, int nedges, int y, float *cov)
{
    memset(cov, 0, sizeof s_cov);
    for (int s = 0; s < SUB; s++) {
        float sy = y + (s + 0.5f) / SUB;
        float xs[16];
        int n = 0;
        for (int i = 0; i < nedges && n < 16; i++) {
            const edge_t *e = &edges[i];
            if (sy >= e->ymin && sy < e->ymax) {
                float x = e->x + (sy - e->ymin) * e->dxdy;
                int j = n++;
                while (j > 0 && xs[j - 1] > x) {
                    xs[j] = xs[j - 1];
                    j--;
                }
                xs[j] = x;
            }
        }
        for (int i = 0; i + 1 < n; i += 2) {
            float xa = clampf(xs[i] - BX0, 0, BOXW), xb = clampf(xs[i + 1] - BX0, 0, BOXW);
            int ia = (int)xa, ib = (int)xb;
            const float w = 1.0f / SUB;
            if (ia == ib) {
                cov[ia] += (xb - xa) * w;
                continue;
            }
            cov[ia] += (ia + 1 - xa) * w;
            for (int k = ia + 1; k < ib; k++) {
                cov[k] += w;
            }
            cov[ib] += (xb - ib) * w;
        }
    }
}

static inline float eye_cover(float px, float py)
{
    float best = 0.0f;
    for (int k = 0; k < 2; k++) {
        float qx = fabsf(px - s_eye_x[k]), qy = fabsf(py - s_eye_y);
        float r = fminf(s_eye_hw, s_eye_hh);
        float ax = qx - s_eye_hw + r, ay = qy - s_eye_hh + r;
        float ox = fmaxf(ax, 0), oy = fmaxf(ay, 0);
        float dist = sqrtf(ox * ox + oy * oy) + fminf(fmaxf(ax, ay), 0.0f) - r;
        best = fmaxf(best, clampf(0.5f - dist, 0.0f, 1.0f));
    }
    return best;
}

#if BEAN_CHRISTMAS
/*
 * The hat over row y, pixels [xa, xb) of the box, on top of what the row
 * already holds (out starts at x0): the cone, the brim over it, the pompom.
 * Cranberry, deeper than Bean's coral so the two never blur, and a warm
 * white, both lit from the top left like the body.
 */
static void hat_row(int y, int xa, int xb, int x0, const float *bean_cov, uint16_t *out)
{
    float red_lit[3], red_shade[3], white_lit[3], white_shade[3];
    hex(0xD8333D, red_lit);
    hex(0x8E1622, red_shade);
    hex(0xFAF5EF, white_lit);
    hex(0xD3C8BD, white_shade);
    const float py = y + 0.5f;
    const float top = s_bottom - (1.0f - HAT_TOP) * BEAN_S * s_sy;
    const float unit_x = 1.0f / (BEAN_S * s_sx), unit_y = 1.0f / (BEAN_S * s_sy);
    const float v = (py - top) * unit_y + HAT_TOP;
    const bool cone = py > s_hat_y0 - 1 && py < s_bottom - (1.0f - 0.12f) * BEAN_S * s_sy;
    const bool pom_row = fabsf(py - s_pom_y) < s_pom_r + 1;
    if (cone) {
        coverage(s_cone_e, s_ncone, y, s_cone_cov);
    }
    coverage(s_brim_e, s_nbrim, y, s_brim_cov);
    /*
     * The brim's shadow on Bean: the brim's own shape a few pixels lower,
     * fading the further it falls. Without it the hat looks stuck on, not
     * worn; from one offset it reads as a second, darker edge.
     */
    if (bean_cov && y - 2 >= (int)s_brim_y0) {
        memset(s_shade, 0, sizeof s_shade);
        for (int d = 2; d <= HAT_SHADE; d += 2) {
            const float wd = (HAT_SHADE + 2 - d) / (float)(HAT_SHADE * (HAT_SHADE + 2) / 4);
            coverage(s_brim_e, s_nbrim, y - d, s_tmp);
            for (int x = xa; x < xb; x++) {
                s_shade[x - BX0] += wd * clampf(s_tmp[x - BX0], 0, 1);
            }
        }
    }
    const int ha = xa > (int)s_hat_x0 ? xa : (int)s_hat_x0, hb = xb < (int)s_hat_x1 + 1 ? xb : (int)s_hat_x1 + 1;
    for (int x = ha; x < hb; x++) {
        float kc = cone ? clampf(s_cone_cov[x - BX0], 0, 1) : 0.0f;
        float kb = clampf(s_brim_cov[x - BX0], 0, 1);
        float kp = 0.0f, dx = 0, dy = 0;
        const float px = x + 0.5f;
        if (pom_row) {
            dx = px - s_pom_x, dy = py - s_pom_y;
            kp = clampf(s_pom_r - sqrtf(dx * dx + dy * dy) + 0.5f, 0, 1);
        }
        float ks = 0.0f;
        if (bean_cov && y - 2 >= (int)s_brim_y0) {
            ks = s_shade[x - BX0] * clampf(bean_cov[x - BX0], 0, 1);
        }
        if (kc <= 0.002f && kb <= 0.002f && kp <= 0.002f && ks <= 0.002f) {
            continue;
        }
        float c[3], m[3];
        unpack(out[x - x0], c);
        if (ks > 0.002f) {
            const float k = 1.0f - 0.34f * ks;
            c[0] *= k, c[1] *= k * 0.92f, c[2] *= k * 0.92f;
        }
        const float u = (px - s_cxs) * unit_x + 0.5f;
        if (kc > 0.002f) {
            mix3(m, red_lit, red_shade, smooth(0.0f, 1.0f, 0.55f * (u - 0.33f) / 0.67f + 0.45f * (v - HAT_TOP) / 0.37f));
            mix3(c, c, m, kc);
        }
        if (kb > 0.002f) {
            mix3(m, white_lit, white_shade, smooth(-0.04f, 0.24f, v + 0.08f * (u - 0.6f)));
            mix3(c, c, m, kb);
        }
        if (kp > 0.002f) {
            float r = clampf((dx + 0.6f * dy + 0.5f * s_pom_r) / (2.0f * s_pom_r), 0, 1);
            mix3(m, white_lit, white_shade, smooth(0.15f, 1.0f, r));
            mix3(c, c, m, kp);
        }
        out[x - x0] = pack(c[0], c[1], c[2], BAYER[(y & 3) * 4 + (x & 3)]);
    }
}
#endif

void bean_render(int x0, int y0, int x1, int y1, uint16_t *out)
{
    const int w = x1 - x0;
    const int inner = s_inner64;
    float eye[3];
    hex(0x24201C, eye);
    const float eye_y0 = s_eye_y - s_eye_hh - 1, eye_y1 = s_eye_y + s_eye_hh + 1;
    const float eye_x0 = s_eye_x[0] - s_eye_hw - 1, eye_x1 = s_eye_x[1] + s_eye_hw + 1;
    const float du = SPR / (BEAN_S * s_sx), dv = SPR / (BEAN_S * s_sy);

    for (int y = y0; y < y1; y++, out += w) {
        const bool down = y >= C;
        const uint32_t *qrow = s_q + (down ? y - C : C - 1 - y) * C;
        const uint16_t *lut_row = s_lut[(y & 3) * 4];
        for (int x = x0; x < x1; x++) {
            const bool right = x >= C;
            uint32_t v = qrow[right ? x - C : C - 1 - x];
            int r64 = (int)(v & 0xFFFF);
            if (r64 < inner || r64 >= EDGE64) {
                out[x - x0] = 0;
                continue;
            }
            int a = (int)(v >> 16);
            int ang = right ? (down ? a : NA - a) : (down ? NA / 2 - a : NA / 2 + a);
            int li = (r64 - s_r[ang & (NA - 1)] - DMIN * 64) >> 4;
            li = li < 0 ? 0 : li >= NL ? NL - 1 : li;
            out[x - x0] = lut_row[(x & 3) * NL + li];
        }

        if (y < BY0 || y >= BY1 || x1 <= BX0 || x0 >= BX1) {
            continue;
        }
        const int xa = x0 > BX0 ? x0 : BX0, xb = x1 < BX1 ? x1 : BX1;
        if (y + 1 > s_bean_y0 && y < s_bean_y1) {
            coverage(s_edges, s_nedges, y, s_cov);
            const float py = y + 0.5f;
            const bool eye_row = py > eye_y0 && py < eye_y1;
            int sj = (int)((py - (s_bottom - BEAN_S * s_sy)) * dv);
            sj = sj < 0 ? 0 : sj >= SPR ? SPR - 1 : sj;
            const uint32_t *srow = s_spr + sj * SPR;
            for (int x = xa; x < xb; x++) {
                float cov = s_cov[x - BX0];
                if (cov <= 0.002f) {
                    continue;
                }
                const float px = x + 0.5f;
                int si = (int)((px - s_cxs) * du + SPR / 2);
                si = si < 0 ? 0 : si >= SPR ? SPR - 1 : si;
                uint32_t sc = srow[si];
                float c[3] = {(float)(sc >> 16), (float)(sc >> 8 & 255), (float)(sc & 255)};
                if (eye_row && px > eye_x0 && px < eye_x1) {
                    float e = eye_cover(px, py);
                    if (e > 0) {
                        mix3(c, c, eye, e);
                    }
                }
                if (cov < 0.998f) {
                    float bg[3];
                    unpack(out[x - x0], bg);
                    mix3(c, bg, c, cov > 1.0f ? 1.0f : cov);
                }
                out[x - x0] = pack(c[0], c[1], c[2], BAYER[(y & 3) * 4 + (x & 3)]);
            }
        }
#if BEAN_CHRISTMAS
        /* The hat goes on after the bean, over it. */
        if (y + 1 > s_hat_y0 && y < s_hat_y1 + HAT_SHADE) {
            hat_row(y, xa, xb, x0, y + 1 > s_bean_y0 && y < s_bean_y1 ? s_cov : NULL, out);
        }
#endif
    }
}
