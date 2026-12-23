// Mono Tag 3D para PSP (PSPSDK, C). Tag low-poly con locomocion por brazos.
// Stick analogico = mover al mono, D-pad = mover la camara (arriba/abajo sube/baja, izq/der a los lados).
// X = saltar, L / R = cambiar el color (filtro) del mono, START = repetir al terminar.

#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspgum.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "texture.h"
#include "lava.h"

PSP_MODULE_INFO("MonoTag3D", 0, 4, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);

#define BUF_W 512
#define SCR_W 480
#define SCR_H 272

#define R_RAD   0.5f
#define GRAV    24.0f
#define REACH   1.2f
#define HH      (-0.65f)
#define ROUND_TIME 90.0f
#define MAXSPEED 16.0f
#define NENT 5
#define PI_F 3.14159265f

static unsigned int __attribute__((aligned(16))) list[262144];

// ---------- exit callback ----------
static int exit_cb(int a, int b, void *c) { sceKernelExitGame(); return 0; }
static int cb_thread(SceSize args, void *argp) {
  int id = sceKernelCreateCallback("Exit Callback", exit_cb, NULL);
  sceKernelRegisterExitCallback(id);
  sceKernelSleepThreadCB();
  return 0;
}
static void setup_callbacks(void) {
  int t = sceKernelCreateThread("cb_thread", cb_thread, 0x11, 0xFA0, 0, 0);
  if (t >= 0) sceKernelStartThread(t, 0, 0);
}

// ---------- vertices ----------
typedef struct { float u, v; unsigned int c; float x, y, z; } Vtx;
typedef struct { float x, y, z; } V3;

#define MAXV 8192
static Vtx vb[MAXV];
static int vn;

static unsigned int rgb(float r, float g, float b, float s) {
  float a[3] = { r * s, g * s, b * s };
  int c[3];
  for (int i = 0; i < 3; i++) { if (a[i] > 1) a[i] = 1; if (a[i] < 0) a[i] = 0; c[i] = (int)(a[i] * 255); }
  return 0xff000000u | (c[2] << 16) | (c[1] << 8) | c[0];
}

static void pushv(V3 p, unsigned int c, float u, float v) {
  if (vn < MAXV) { vb[vn].u = u; vb[vn].v = v; vb[vn].c = c; vb[vn].x = p.x; vb[vn].y = p.y; vb[vn].z = p.z; vn++; }
}

static void quad(V3 a, V3 b, V3 c, V3 d, unsigned int cl) {
  pushv(a, cl, 0, 0); pushv(b, cl, 1, 0); pushv(c, cl, 1, 1);
  pushv(a, cl, 0, 0); pushv(c, cl, 1, 1); pushv(d, cl, 0, 1);
}

static V3 pt(V3 a, V3 b, V3 d, float s, float u) {
  V3 p = { a.x + (b.x - a.x) * s + (d.x - a.x) * u,
           a.y + (b.y - a.y) * s + (d.y - a.y) * u,
           a.z + (b.z - a.z) * s + (d.z - a.z) * u };
  return p;
}

static float dist3(V3 a, V3 b) {
  float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
  return sqrtf(dx*dx + dy*dy + dz*dz);
}

// Cara rectangular dividida en celdas de ~6 unidades (evita triangulos enormes)
static void squad(V3 a, V3 b, V3 c, V3 d, unsigned int cl) {
  int nx = (int)ceilf(dist3(a, b) / 6.0f), ny = (int)ceilf(dist3(a, d) / 6.0f);
  if (nx < 1) nx = 1;
  if (ny < 1) ny = 1;
  for (int j = 0; j < ny; j++)
    for (int i = 0; i < nx; i++) {
      float s0 = (float)i / nx, s1 = (float)(i + 1) / nx;
      float u0 = (float)j / ny, u1 = (float)(j + 1) / ny;
      quad(pt(a, b, d, s0, u0), pt(a, b, d, s1, u0), pt(a, b, d, s1, u1), pt(a, b, d, s0, u1), cl);
    }
  (void)c;
}

static void faces(V3 A, V3 B, V3 C, V3 D, V3 E, V3 F, V3 G, V3 H, float r, float g, float b) {
  squad(D, C, G, H, rgb(r,g,b,1.0f));
  squad(A, B, F, E, rgb(r,g,b,0.5f));
  squad(A, B, C, D, rgb(r,g,b,0.8f));
  squad(E, F, G, H, rgb(r,g,b,0.8f));
  squad(A, E, H, D, rgb(r,g,b,0.65f));
  squad(B, F, G, C, rgb(r,g,b,0.65f));
}

static void addBox(float x0, float y0, float z0, float x1, float y1, float z1,
                   float r, float g, float b) {
  V3 A = {x0,y0,z0}, B = {x1,y0,z0}, C = {x1,y1,z0}, D = {x0,y1,z0};
  V3 E = {x0,y0,z1}, F = {x1,y0,z1}, G = {x1,y1,z1}, H = {x0,y1,z1};
  faces(A, B, C, D, E, F, G, H, r, g, b);
}

// Caja girada en Y segun "face" (x = derecha, z = frente)
static void addOBox(float cx, float cy, float cz, float hx, float hy, float hz, float face,
                    float r, float g, float b) {
  float rx = cosf(face), rz = -sinf(face), fx = -sinf(face), fz = -cosf(face);
  V3 c[8];
  for (int i = 0; i < 8; i++) {
    float lx = (i & 1) ? hx : -hx, ly = (i & 2) ? hy : -hy, lz = (i & 4) ? hz : -hz;
    c[i].x = cx + rx * lx + fx * lz;
    c[i].y = cy + ly;
    c[i].z = cz + rz * lx + fz * lz;
  }
  faces(c[0], c[1], c[3], c[2], c[4], c[5], c[7], c[6], r, g, b);
}

// ---------- nivel ----------
typedef struct { float b[6]; int nodraw; } Box;
static const Box solids[] = {
  {{-20,-1,-20, 20,0,20}, 1},
  {{-21,-1,-21, 21,10,-20}, 0}, {{-21,-1,20, 21,10,21}, 0},
  {{-21,-1,-21, -20,10,21}, 0}, {{20,-1,-21, 21,10,21}, 0},
  {{-9,0,-9, -5,1.2f,-5}, 0}, {{-4,0,-10, 0,2.4f,-6}, 0}, {{3,0,-9, 7,3.6f,-5}, 0},
  {{-10,0,0, -6,1.8f,4}, 0}, {{-3,0,-2, 3,0.8f,3}, 0}, {{6,0,1, 10,2.6f,5}, 0},
  {{-8,0,7, -4,3.2f,10.5f}, 0}, {{0,0,6, 4,1.6f,10}, 0}, {{7,0,8, 11,4.2f,11}, 0},
  {{-5,4.6f,-1, 1,5,3}, 0}, {{2,5.6f,-9, 8,6,-5}, 0},
};
#define NSOLID ((int)(sizeof(solids) / sizeof(solids[0])))

static const float palette[5][3] = {
  {0.8f,0.45f,0.3f},{0.45f,0.6f,0.85f},{0.85f,0.75f,0.35f},{0.6f,0.45f,0.8f},{0.4f,0.75f,0.65f},
};

static void addLevel(void) {
  for (int i = -4; i <= 3; i++)
    for (int j = -4; j <= 3; j++) {
      int even = ((i + j) & 1) == 0;
      float r = even ? 0.36f : 0.30f, g = even ? 0.62f : 0.54f, b = even ? 0.30f : 0.26f;
      float x0 = i * 5.0f, z0 = j * 5.0f;
      V3 a = {x0,0,z0}, bb = {x0+5,0,z0}, c = {x0+5,0,z0+5}, d = {x0,0,z0+5};
      quad(a, bb, c, d, rgb(r,g,b,1.0f));
    }
  for (int i = 0; i < NSOLID; i++) {
    if (solids[i].nodraw) continue;
    const float *b = solids[i].b;
    const float *c = palette[(i + 1) % 5];
    if (i < 5) addBox(b[0],b[1],b[2],b[3],b[4],b[5], 0.55f,0.5f,0.45f);
    else addBox(b[0],b[1],b[2],b[3],b[4],b[5], c[0],c[1],c[2]);
  }
}

// ---------- entidades ----------
typedef struct {
  float x, y, z, vx, vy, vz;
  float col[3];
  int player, it, ground;
  float cool, imm, ttime, jt, face;
  float hs[2][2];
} Ent;

static const float mcolors[NENT][3] = {
  {0.35f,0.55f,0.95f},{0.4f,0.8f,0.4f},{0.9f,0.75f,0.3f},{0.75f,0.45f,0.85f},{0.3f,0.8f,0.8f},
};

#define NPAL 9
static const float pal[NPAL][3] = {
  {0.35f,0.55f,0.95f}, {0.4f,0.8f,0.4f}, {0.95f,0.85f,0.3f}, {0.75f,0.45f,0.85f},
  {0.3f,0.8f,0.8f},    {0.95f,0.6f,0.25f}, {0.95f,0.5f,0.7f}, {0.6f,0.45f,0.3f},
  {1.0f,1.0f,1.0f},
};
static int pcolor = 0;

static unsigned int __attribute__((aligned(16))) tex[128 * 128];
static unsigned int __attribute__((aligned(16))) lavatex[128 * 128];

static Ent ents[NENT];
static int state;        // 0 = jugando, 1 = fin
static float timer, yaw;
static float campitch = 0.45f;

static float frand(void) { return (float)rand() / (float)RAND_MAX; }

static void reset(void) {
  memset(ents, 0, sizeof(ents));
  for (int i = 0; i < NENT; i++) {
    float a = (float)i / NENT * 2.0f * PI_F;
    ents[i].x = 14.0f * cosf(a); ents[i].y = 0.6f; ents[i].z = 14.0f * sinf(a);
    ents[i].col[0] = mcolors[i][0]; ents[i].col[1] = mcolors[i][1]; ents[i].col[2] = mcolors[i][2];
    ents[i].player = (i == 0);
    ents[i].jt = frand() * 0.5f;
  }
  ents[0].col[0] = pal[pcolor][0]; ents[0].col[1] = pal[pcolor][1]; ents[0].col[2] = pal[pcolor][2];
  ents[1 + rand() % (NENT - 1)].it = 1;
  timer = ROUND_TIME;
  state = 0;
  yaw = PI_F / 2.0f;
  campitch = 0.45f;
}

// ---------- fisica ----------
static float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }

static int inSolid(float x, float y, float z) {
  for (int i = 0; i < NSOLID; i++) {
    const float *b = solids[i].b;
    if (x >= b[0] && x <= b[3] && y >= b[1] && y <= b[4] && z >= b[2] && z <= b[5]) return 1;
  }
  return 0;
}

static void collide(Ent *e, float dt) {
  e->ground = 0;
  for (int i = 0; i < NSOLID; i++) {
    const float *b = solids[i].b;
    float cx = clampf(e->x, b[0], b[3]), cy = clampf(e->y, b[1], b[4]), cz = clampf(e->z, b[2], b[5]);
    float dx = e->x - cx, dy = e->y - cy, dz = e->z - cz;
    float d2 = dx*dx + dy*dy + dz*dz;
    if (d2 < R_RAD * R_RAD) {
      float nx, ny, nz, d = sqrtf(d2);
      if (d > 0.00001f) {
        nx = dx / d; ny = dy / d; nz = dz / d;
        e->x = cx + nx * R_RAD; e->y = cy + ny * R_RAD; e->z = cz + nz * R_RAD;
      } else {
        nx = 0; ny = 1; nz = 0;
        e->y = b[4] + R_RAD;
      }
      float vn_ = e->vx*nx + e->vy*ny + e->vz*nz;
      if (vn_ < 0) {
        e->vx -= 1.15f * vn_ * nx; e->vy -= 1.15f * vn_ * ny; e->vz -= 1.15f * vn_ * nz;
      }
      if (ny > 0.5f) {
        e->ground = 1;
        float f = 1.0f - fminf(1.0f, 3.0f * dt);
        e->vx *= f; e->vz *= f;
      }
    }
  }
}

static void aiThink(Ent *e, float dt) {
  float tx = e->x, tz = e->z;
  int flee = 0;
  if (e->it) {
    float best = 1e9f;
    for (int i = 0; i < NENT; i++) {
      Ent *o = &ents[i];
      if (o != e && o->imm <= 0) {
        float d = (o->x-e->x)*(o->x-e->x) + (o->z-e->z)*(o->z-e->z);
        if (d < best) { best = d; tx = o->x; tz = o->z; }
      }
    }
  } else {
    for (int i = 0; i < NENT; i++) if (ents[i].it) { tx = ents[i].x; tz = ents[i].z; }
    flee = 1;
  }
  float dx = tx - e->x, dz = tz - e->z;
  if (flee) { dx = -dx; dz = -dz; }
  if (flee && (fabsf(e->x) > 16 || fabsf(e->z) > 16)) { dx = -e->x; dz = -e->z; }
  float l = sqrtf(dx*dx + dz*dz);
  if (l < 0.001f) { dx = 1; dz = 0; l = 1; }
  dx /= l; dz /= l;
  e->jt -= dt;
  if (e->ground && e->jt <= 0) {
    float sp = e->it ? 6.5f : 5.5f;
    e->vx += dx * sp; e->vz += dz * sp;
    e->vy = e->it ? 9.5f : 8.5f;
    e->jt = 0.55f + frand() * 0.3f;
  }
  if (!e->ground) { e->vx += dx * 3.0f * dt; e->vz += dz * 3.0f * dt; }
  if (e->vx*e->vx + e->vz*e->vz > 0.5f) e->face = atan2f(-e->vx, -e->vz);
}

static void stepEnt(Ent *e, float dt) {
  e->vy -= GRAV * dt;
  float s = sqrtf(e->vx*e->vx + e->vy*e->vy + e->vz*e->vz);
  if (s > MAXSPEED) { float k = MAXSPEED / s; e->vx *= k; e->vy *= k; e->vz *= k; }
  e->x += e->vx * dt; e->y += e->vy * dt; e->z += e->vz * dt;
  collide(e, dt);
  e->cool = fmaxf(0, e->cool - dt);
  e->imm  = fmaxf(0, e->imm - dt);
  if (e->it) e->ttime += dt;
}

// ---------- input ----------
static SceCtrlData pad, oldpad;

static float stick(unsigned char v) {
  float f = ((int)v - 128) / 128.0f;
  return fabsf(f) < 0.25f ? 0.0f : f;
}

static void lim(float *x, float *y) {
  float l = sqrtf(*x * *x + *y * *y);
  if (l > 1.0f) { *x /= l; *y /= l; }
}

// ---------- 2D / HUD ----------
static void rect2d(float x, float y, float w, float h, unsigned int c) {
  Vtx *v = (Vtx *)sceGuGetMemory(2 * sizeof(Vtx));
  v[0].u = 0; v[0].v = 0; v[0].c = c; v[0].x = x;     v[0].y = y;     v[0].z = 0;
  v[1].u = 0; v[1].v = 0; v[1].c = c; v[1].x = x + w; v[1].y = y + h; v[1].z = 0;
  sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
}

static const unsigned char segs[10] = {63, 6, 91, 79, 102, 109, 125, 7, 127, 111};

static void digit(float x, float y, float w, float h, float t, int d, unsigned int c) {
  int m = segs[d];
  if (m & 1)  rect2d(x, y, w, t, c);
  if (m & 2)  rect2d(x + w - t, y, t, h / 2, c);
  if (m & 4)  rect2d(x + w - t, y + h / 2, t, h / 2, c);
  if (m & 8)  rect2d(x, y + h - t, w, t, c);
  if (m & 16) rect2d(x, y + h / 2, t, h / 2, c);
  if (m & 32) rect2d(x, y, t, h / 2, c);
  if (m & 64) rect2d(x, y + h / 2 - t / 2, w, t, c);
}

static void number(float x, float y, int n, int digits, float w, float h, float t, unsigned int c) {
  if (n < 0) n = 0;
  for (int i = digits - 1; i >= 0; i--) {
    digit(x + i * (w + 4), y, w, h, t, n % 10, c);
    n /= 10;
  }
}

static void drawHUD(void) {
  Ent *p = &ents[0];
  sceGuDisable(GU_DEPTH_TEST);
  sceGuEnable(GU_BLEND);
  sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);

  rect2d(0, 0, SCR_W, 26, 0x80000000);
  // tiempo restante (izquierda)
  number(8, 4, (int)ceilf(timer), 2, 12, 18, 3, 0xffffffff);
  rect2d(56, 5, 16, 16, rgb(p->col[0], p->col[1], p->col[2], 1.0f));
  // estado: rojo = eres IT, verde = huye
  rect2d(SCR_W / 2 - 30, 4, 60, 18, p->it ? 0xff3030f0 : 0xff40c040);
  // tu tiempo como IT (derecha)
  number(SCR_W - 70, 4, (int)p->ttime, 3, 12, 18, 3, 0xff4060ff);
  // barra de tiempo abajo
  rect2d(0, SCR_H - 5, SCR_W * (timer / ROUND_TIME), 5, 0xffffffff);

  if (state == 1) {
    int ord[NENT];
    for (int i = 0; i < NENT; i++) ord[i] = i;
    for (int i = 0; i < NENT; i++)
      for (int j = i + 1; j < NENT; j++)
        if (ents[ord[j]].ttime < ents[ord[i]].ttime) { int t = ord[i]; ord[i] = ord[j]; ord[j] = t; }
    rect2d(80, 40, 320, 190, 0xc0000000);
    float maxt = ents[ord[NENT - 1]].ttime;
    if (maxt < 1) maxt = 1;
    for (int i = 0; i < NENT; i++) {
      Ent *e = &ents[ord[i]];
      float y = 60 + i * 32;
      if (e->player) rect2d(92, y - 4, 296, 28, 0x60ffffff);
      number(98, y, i + 1, 1, 10, 16, 3, 0xffffffff);
      rect2d(124, y, 16, 16, rgb(e->col[0], e->col[1], e->col[2], 1.0f));
      rect2d(150, y + 3, 150.0f * (e->ttime / maxt), 10, 0xff4060ff);
      number(320, y, (int)e->ttime, 3, 12, 16, 3, 0xffffffff);
    }
  }
  sceGuDisable(GU_BLEND);
  sceGuEnable(GU_DEPTH_TEST);
}

// ---------- entidades -> vertices ----------
// pieza del mono en coordenadas locales (lx = derecha, ly = arriba, lz = frente)
static void part(const Ent *e, float lx, float ly, float lz, float hx, float hy, float hz,
                 float r, float g, float b) {
  float f = e->face;
  float rx = cosf(f), rz = -sinf(f), fx = -sinf(f), fz = -cosf(f);
  addOBox(e->x + rx * lx + fx * lz, e->y + ly, e->z + rz * lx + fz * lz, hx, hy, hz, f, r, g, b);
}

static void addEnt(Ent *e) {
  float r = e->col[0], g = e->col[1], b = e->col[2];
  if (e->it) { r = g = b = 1.0f; }
  if (e->imm > 0 && ((int)floorf(e->imm * 10.0f) & 1) == 0) { r = g = b = 1.0f; }
  if (e->y < 8) addBox(e->x-0.5f, 0.02f, e->z-0.5f, e->x+0.5f, 0.04f, e->z+0.5f, 0.12f, 0.25f, 0.1f);

  // torso ancho con parche claro en el pecho
  part(e, 0, 0.05f, 0, 0.42f, 0.36f, 0.28f, r, g, b);
  part(e, 0, 0.07f, 0.285f, 0.27f, 0.25f, 0.02f, 0.85f, 0.85f, 0.9f);
  // cabeza, ceja, cara clara, hocico
  part(e, 0, 0.52f, 0.08f, 0.21f, 0.18f, 0.20f, r * 0.95f, g * 0.95f, b * 0.95f);
  part(e, 0, 0.64f, 0.27f, 0.18f, 0.03f, 0.04f, r * 0.6f, g * 0.6f, b * 0.6f);
  part(e, 0, 0.50f, 0.275f, 0.14f, 0.11f, 0.02f, 0.85f, 0.85f, 0.9f);
  part(e, 0, 0.44f, 0.31f, 0.07f, 0.05f, 0.03f, 0.75f, 0.75f, 0.8f);
  for (int s = -1; s <= 1; s += 2) {
    part(e, 0.07f * s, 0.56f, 0.30f, 0.045f, 0.045f, 0.02f, 1, 1, 1);
    part(e, 0.07f * s, 0.56f, 0.32f, 0.022f, 0.03f, 0.01f, 0.05f, 0.05f, 0.05f);
    // brazos largos que llegan al suelo, manos y patas cortas
    part(e, 0.54f * s, -0.12f, 0.02f, 0.09f, 0.30f, 0.09f, r * 0.85f, g * 0.85f, b * 0.85f);
    part(e, 0.54f * s, -0.43f, 0.05f, 0.11f, 0.07f, 0.12f, r * 0.6f, g * 0.6f, b * 0.6f);
    part(e, 0.20f * s, -0.40f, 0, 0.13f, 0.10f, 0.14f, r * 0.8f, g * 0.8f, b * 0.8f);
  }
}

// ---------- main ----------
int main(void) {
  setup_callbacks();
  srand((unsigned)time(NULL));

  void *fbp0 = 0;
  void *fbp1 = (void *)(BUF_W * SCR_H * 4);
  void *zbp  = (void *)(BUF_W * SCR_H * 4 * 2);

  sceGuInit();
  sceGuStart(GU_DIRECT, list);
  sceGuDrawBuffer(GU_PSM_8888, fbp0, BUF_W);
  sceGuDispBuffer(SCR_W, SCR_H, fbp1, BUF_W);
  sceGuDepthBuffer(zbp, BUF_W);
  sceGuOffset(2048 - (SCR_W / 2), 2048 - (SCR_H / 2));
  sceGuViewport(2048, 2048, SCR_W, SCR_H);
  sceGuDepthRange(65535, 0);
  sceGuScissor(0, 0, SCR_W, SCR_H);
  sceGuEnable(GU_SCISSOR_TEST);
  sceGuDepthFunc(GU_GEQUAL);
  sceGuEnable(GU_DEPTH_TEST);
  sceGuEnable(GU_CLIP_PLANES);
  sceGuDisable(GU_CULL_FACE);
  sceGuShadeModel(GU_SMOOTH);
  sceGuFinish();
  sceGuSync(0, 0);
  sceDisplayWaitVblankStart();
  sceGuDisplay(GU_TRUE);

  for (int i = 0; i < 128 * 128; i++) {
    unsigned int g = texdata[i];
    tex[i] = 0xff000000u | (g << 16) | (g << 8) | g;
  }
  for (int i = 0; i < 128 * 128; i++) lavatex[i] = lavadata[i];
  sceKernelDcacheWritebackAll();

  sceCtrlSetSamplingCycle(0);
  sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);

  reset();
  const float dt = 1.0f / 60.0f;

  while (1) {
    oldpad = pad;
    sceCtrlPeekBufferPositive(&pad, 1);

    // ----- update -----
    if (state == 0) {
      timer -= dt;
      if (timer <= 0) { timer = 0; state = 1; }
      else {
        float mx = stick(pad.Lx), my = stick(pad.Ly);
        lim(&mx, &my);
        if (pad.Buttons & PSP_CTRL_LEFT)  yaw -= 2.2f * dt;
        if (pad.Buttons & PSP_CTRL_RIGHT) yaw += 2.2f * dt;
        if (pad.Buttons & PSP_CTRL_UP)    campitch += 1.2f * dt;
        if (pad.Buttons & PSP_CTRL_DOWN)  campitch -= 1.2f * dt;
        campitch = clampf(campitch, 0.15f, 1.2f);
        int jump = (pad.Buttons & PSP_CTRL_CROSS) != 0;
        if ((pad.Buttons & PSP_CTRL_RTRIGGER) && !(oldpad.Buttons & PSP_CTRL_RTRIGGER)) pcolor = (pcolor + 1) % NPAL;
        if ((pad.Buttons & PSP_CTRL_LTRIGGER) && !(oldpad.Buttons & PSP_CTRL_LTRIGGER)) pcolor = (pcolor + NPAL - 1) % NPAL;
        ents[0].col[0] = pal[pcolor][0]; ents[0].col[1] = pal[pcolor][1]; ents[0].col[2] = pal[pcolor][2];

        for (int i = 0; i < NENT; i++) {
          Ent *e = &ents[i];
          if (e->player) {
            float fwx = -sinf(yaw), fwz = -cosf(yaw);
            float rgx = cosf(yaw),  rgz = -sinf(yaw);
            float dx = rgx * mx + fwx * (-my), dz = rgz * mx + fwz * (-my);
            float k = fminf(1.0f, (e->ground ? 10.0f : 3.0f) * dt);
            e->vx += (dx * 8.5f - e->vx) * k;
            e->vz += (dz * 8.5f - e->vz) * k;
            if (dx*dx + dz*dz > 0.01f) e->face = atan2f(-dx, -dz);
            if (jump && e->ground) e->vy = 9.0f;
          } else aiThink(e, dt);
          stepEnt(e, dt);
        }
        for (int i = 0; i < NENT; i++) {
          Ent *a = &ents[i];
          if (a->it && a->cool <= 0) {
            for (int j = 0; j < NENT; j++) {
              Ent *b = &ents[j];
              if (b != a && b->imm <= 0) {
                float dx = a->x-b->x, dy = a->y-b->y, dz = a->z-b->z;
                if (dx*dx + dy*dy + dz*dz < 1.2f) {
                  a->it = 0; a->imm = 2.0f;
                  b->it = 1; b->cool = 2.0f;
                  break;
                }
              }
            }
          }
        }
      }
    } else if ((pad.Buttons & PSP_CTRL_START) && !(oldpad.Buttons & PSP_CTRL_START)) {
      reset();
    }

    // ----- dibujo -----
    Ent *p = &ents[0];
    float fx = -sinf(yaw), fz = -cosf(yaw);
    float dh = 7.0f * cosf(campitch);
    float cx = clampf(p->x - fx * dh, -19.5f, 19.5f);
    float cz = clampf(p->z - fz * dh, -19.5f, 19.5f);
    float cy = p->y + 0.3f + 7.0f * sinf(campitch);
    float dist = sqrtf((p->x-cx)*(p->x-cx) + (p->z-cz)*(p->z-cz));
    if (dist < 0.5f) dist = 0.5f;
    float pitch = atan2f(cy - (p->y + 0.3f), dist);   // > 0 = mirando hacia abajo

    vn = 0;
    addLevel();
    int nlevel = vn;
    for (int i = 0; i < NENT; i++) if (!ents[i].it) addEnt(&ents[i]);
    int nnorm = vn;
    for (int i = 0; i < NENT; i++) if (ents[i].it) addEnt(&ents[i]);

    sceGuStart(GU_DIRECT, list);
    sceGuClearColor(0xfff2c78c);
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(70.0f, (float)SCR_W / (float)SCR_H, 0.3f, 80.0f);

    sceGumMatrixMode(GU_VIEW);
    sceGumLoadIdentity();
    sceGumRotateX(-pitch);
    sceGumRotateY(-yaw);
    ScePspFVector3 t = { -cx, -cy, -cz };
    sceGumTranslate(&t);

    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    Vtx *mem = (Vtx *)sceGuGetMemory(vn * sizeof(Vtx));
    memcpy(mem, vb, vn * sizeof(Vtx));
    const int vf = GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF | GU_TRANSFORM_3D;
    sceGuDisable(GU_TEXTURE_2D);
    sceGumDrawArray(GU_TRIANGLES, vf, nlevel, 0, mem);

    sceGuEnable(GU_TEXTURE_2D);
    sceGuTexMode(GU_PSM_8888, 0, 0, 0);
    sceGuTexImage(0, 128, 128, 128, tex);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGB);
    sceGuTexFilter(GU_LINEAR, GU_LINEAR);
    sceGuTexWrap(GU_REPEAT, GU_REPEAT);
    sceGuTexScale(1.0f, 1.0f);
    sceGuTexOffset(0.0f, 0.0f);
    if (nnorm > nlevel) sceGumDrawArray(GU_TRIANGLES, vf, nnorm - nlevel, 0, mem + nlevel);
    if (vn > nnorm) {
      sceGuTexImage(0, 128, 128, 128, lavatex);
      sceGumDrawArray(GU_TRIANGLES, vf, vn - nnorm, 0, mem + nnorm);
    }
    sceGuDisable(GU_TEXTURE_2D);

    drawHUD();

    sceGuFinish();
    sceGuSync(0, 0);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
  }
  return 0;
}
