// 星海突袭 2.0 —— 480x480 竖版飞行射击（雷电式武器系统）
// 六种主武器(机炮/激光/等离子/散射/追踪/电弧) x 8 级 + 双副武器(直射/追踪导弹) x 4 级
// 炸弹 / 勋章 / 隐藏仙子 / 四型敌机 / 多阶段 Boss
#include "wave.h"
#include "gfx.h"
#include "font.h"
#include "board.h"
#include "audio.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

using namespace gfx;

static const char *TAG = "wave";
static const int W = 480;
static const int H = 480;

// ------------------------------------------------------------------ 随机
static uint32_t s_rng = 0x8F2A31C7u;
static inline uint32_t rr() { s_rng = s_rng * 1664525u + 1013904223u; return s_rng; }
static inline float frnd(float a, float b) { return a + (b - a) * ((rr() >> 8) * (1.f / 16777216.f)); }
static inline int irnd(int n) { return (int)((rr() >> 16) % (uint32_t)n); }
static inline float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

// ------------------------------------------------------------------ 实体池
enum { MAXB = 200, MAXM = 28, MAXEB = 240, MAXE = 26, MAXP = 900, MAXRING = 18,
       MAXPOP = 24, MAXSTAR = 250, MAXIT = 18, MAXARC = 20 };

// 主武器
enum { WT_GUN = 0, WT_LASER = 1, WT_PLASMA = 2,
       WT_SPREAD = 3, WT_HOMING = 4, WT_ARC = 5, WT_N = 6 };
// 副武器
enum { MS_NONE = 0, MS_STRAIGHT = 1, MS_HOMING = 2 };
// 道具
enum { IT_G = 0, IT_L = 1, IT_P = 2, IT_M = 3, IT_H = 4, IT_B = 5, IT_MEDAL = 6,
       IT_LIFE = 7, IT_SH = 8, IT_SP = 9, IT_HM = 10, IT_AR = 11 };

struct Bul   { float x, y, vx, vy; uint16_t c; uint8_t alive, kind, dmg; uint8_t homing, tgt, lv; float ht; };
struct Mis   { float x, y, vx, vy, ht; uint8_t alive, homing, tgt, dmg; };
struct EB    { float x, y, vx, vy, spin; uint8_t alive, kind; };
struct En    { float x, y, vx, vy, hp, maxhp, t, amp, phase, firet; uint8_t type, alive, flash; int pts; };
struct Pt    { float x, y, vx, vy, life, maxlife, r; uint16_t c; uint8_t alive, drag; };
struct Ring  { float x, y, r, mr, life; uint16_t c; uint8_t alive; };
struct Pop   { float x, y, life; int val; uint8_t alive; };
struct StarT { float x, y, z, tw; };
struct It    { float x, y, vy, t; uint8_t type, alive; };
struct Arc   { float x0, y0, x1, y1, life; uint16_t seed; uint8_t alive, lv; };

static Bul   g_b[MAXB];
static Mis   g_m[MAXM];
static EB    g_eb[MAXEB];
static En    g_en[MAXE];
static Pt    g_pt[MAXP];
static Ring  g_rg[MAXRING];
static Pop   g_pop[MAXPOP];
static StarT g_star[MAXSTAR];
static It    g_it[MAXIT];
static Arc   g_arc[MAXARC];

static int s_bcur = 0, s_mcur = 0, s_ebcur = 0, s_ptcur = 0, s_rgcur = 0, s_popcur = 0, s_itcur = 0;
static int s_arccur = 0;
static uint16_t *g_bg = nullptr;
static uint16_t *g_bg_dim = nullptr;

// ------------------------------------------------------------------ 状态
enum { ST_READY = 0, ST_PLAY = 1, ST_OVER = 2 };

#define PERF_TEST  0

static int   g_state = ST_READY;
static float g_t = 0.f;

static float px = 240.f, py = 372.f;
static float inv = 0.f;
static int   lives = 3;
static int   score = 0, best = 0, combo = 0;
static float combot = 0.f;
static int   stage = 1;

// 武器
static int   wpn = WT_GUN, wlvl = 1;
static int   lvw[WT_N] = { 1, 0, 0, 0, 0, 0 };   // 0 = 未获得；1..8 = 等级，六种武器并存开火
static float wcd[WT_N] = { 0, 0, 0, 0, 0, 0 };   // 每把武器独立射速冷却
static const char *WNAME[WT_N] = { "GATLING", "LASER", "PLASMA", "SPREAD", "HOMING", "ARC" };
static float wpn_t = 0.f;      // 换武器提示剩余时间
static int   msl = MS_NONE, mlvl = 0;
static int   bombs = 3;
static float stg_t = 0.f;      // 换关大字提示
static float lv_t = 0.f;       // 升级提示剩余时间
static int   lv_lvl = 1;
static float max_t = 0.f;      // 满级仪式剩余时间
static int   max_w = 0;        // 刚满级的武器
static int   shl = 0;          // 护盾层数（0-2）
static float odrv = 0.f;       // OVERDRIVE 剩余秒数
static float fire_cd = 0.f, msl_cd = 0.f;
static float gun_kick = 0.f;    // 开火后坐（机身下沉）
static float mz_t = 0.f;        // 枪口闪光剩余（1→0）
static uint16_t mz_c = rgb(255, 244, 176);
static float bomb_t = 0.f;      // 炸弹动画
static float bfl = 0.f;         // 炸弹按钮按下反馈
// 右下角圆形炸弹按钮（几何常量，输入与绘制共用）
static const float BBX = 434.f, BBY = 444.f, BBR = 30.f;
static float beam_pulse = 0.f;
static int   gun_cnt = 0;       // 已击杀计数（掉勋章）

static float spawn_t = 1.6f;
static int   wave_i = 0;
static float stage_t = 0.f;
static int   boss_alive = 0;
static float alert_t = 0.f;
static float banner_t = 0.f;
static int   banner_n = 0;

static float shake = 0.f, white = 0.f, red = 0.f;
static float hitstop = 0.f;

static int   kill_count = 0;

// ------------------------------------------------------------------ 图元
static void tri_fill(float x0, float y0, float x1, float y1, float x2, float y2, uint16_t c, float a) {
    float ymin = fminf(y0, fminf(y1, y2));
    float ymax = fmaxf(y0, fmaxf(y1, y2));
    int ya = (int)floorf(ymin), yb = (int)ceilf(ymax);
    if (ya < band_y0) ya = band_y0;
    if (yb >= band_y1) yb = band_y1 - 1;
    if (ya > yb) return;
    for (int y = ya; y <= yb; y++) {
        float fy = y + 0.5f, lo = 1e9f, hi = -1e9f;
        for (int e = 0; e < 3; e++) {
            float ax, ay, bx, by;
            if (e == 0)      { ax = x0; ay = y0; bx = x1; by = y1; }
            else if (e == 1) { ax = x1; ay = y1; bx = x2; by = y2; }
            else             { ax = x2; ay = y2; bx = x0; by = y0; }
            if ((fy >= ay && fy < by) || (fy >= by && fy < ay)) {
                float t = (fy - ay) / (by - ay);
                float xx = ax + (bx - ax) * t;
                if (xx < lo) lo = xx;
                if (xx > hi) hi = xx;
            }
        }
        if (hi < lo) continue;
        int xa = (int)floorf(lo), xb = (int)ceilf(hi);
        if (xa < 0) xa = 0;
        if (xb > W - 1) xb = W - 1;
        for (int x = xa; x <= xb; x++) blend(x, y, c, a);
    }
}

static void quadf(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3,
                  uint16_t c, float a) {
    V2 q[4] = { { x0, y0 }, { x1, y1 }, { x2, y2 }, { x3, y3 } };
    gfx::quad_aa(q, c, a);
}

static void ring_dots(float cx, float cy, float r, uint16_t c, float a, int n, float gap) {
    if (r < 0.6f) return;
    float R = r;
    if (cy + R < band_y0 || cy - R >= band_y1) return;
    for (int i = 0; i < n; i++) {
        float an = i * (6.28318f / (float)n) + gap;
        int x = (int)(cx + cosf(an) * r);
        int y = (int)(cy + sinf(an) * r);
        blend(x, y, c, a);
    }
}

// ------------------------------------------------------------------ 背景
static inline float hsh2(int x, int y) {
    unsigned int h = (unsigned int)(x * 374761393) + (unsigned int)(y * 668265263);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFFu) * (1.f / 65535.f);
}

static float vnoise2(float x, float y) {
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - (float)xi, fy = y - (float)yi;
    float sx = fx * fx * (3.f - 2.f * fx);
    float sy = fy * fy * (3.f - 2.f * fy);
    float a = hsh2(xi, yi), b = hsh2(xi + 1, yi);
    float c = hsh2(xi, yi + 1), d = hsh2(xi + 1, yi + 1);
    float ab = a + (b - a) * sx;
    float cd = c + (d - c) * sx;
    return ab + (cd - ab) * sy;
}

static void build_bg(int st) {
    // 四个星域：紫蓝 / 冷青 / 暗红 / 金褐
    static const float CA[4][3] = { { 76.f, 20.f, 128.f }, { 30.f, 92.f, 120.f },
                                    { 150.f, 30.f, 36.f },  { 124.f, 92.f, 20.f } };
    static const float CB[4][3] = { { 12.f, 64.f, 124.f }, { 6.f, 40.f, 86.f },
                                    { 60.f, 20.f, 44.f },   { 90.f, 40.f, 14.f } };
    static const float BD[4][3] = { { 0.62f, 0.78f, 420.f }, { -0.70f, 0.71f, 300.f },
                                    { 0.90f, 0.44f, 500.f }, { -0.36f, 0.93f, 360.f } };
    int qq = st & 3;
    float Ar = CA[qq][0], Ag = CA[qq][1], Ab = CA[qq][2];
    float Br = CB[qq][0], Bg = CB[qq][1], Bb = CB[qq][2];
    float bx1 = BD[qq][0], by1 = BD[qq][1], bo = BD[qq][2];
    float skyR = qq == 2 ? 4.f : 2.f, skyG = qq == 3 ? 4.f : 3.f, skyB = qq == 2 ? 6.f : 7.f;
    float skyK2 = qq == 1 ? 3.f : 4.f;
    // 有序抖动（Bayer 4×4）：把 565 色深的暗部台阶打散成细噪声，消除大色块
    static const unsigned char BAY4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    for (int y = 0; y < H; y++) {
        float fy = (float)y;
        float k = (float)y / (float)H;
        float br = skyR + skyK2 * k, bgc = skyG + skyK2 * k, bb = skyB + 12.f * k;
        float ddy = (fy - 240.f) * 0.0043f;
        for (int x = 0; x < W; x++) {
            float fx = (float)x;
            // 三层 fbm 噪声 → 不规则的星际云团（不会出现圆形硬边）
            float n1 = vnoise2(fx * 0.0125f + 11.3f, fy * 0.0125f - 4.7f);
            float n2 = vnoise2(fx * 0.034f + 31.f, fy * 0.034f - 17.f);
            float n3 = vnoise2(fx * 0.088f - 8.f, fy * 0.088f + 41.f);
            float n = n1 * 0.58f + n2 * 0.30f + n3 * 0.12f;
            // 斜向银河带
            float gd = fx * bx1 + fy * by1 - bo;
            float band = expf(-(gd * gd) * (1.f / 54450.f));
            float t = (n * 1.30f + band * 0.28f - 0.86f) * 3.4f;
            t = t < 0.f ? 0.f : (t > 1.f ? 1.f : t);
            float m = t * (0.35f + 0.65f * t) * (0.55f + 0.62f * n3) * 0.78f;
            float m2 = m * m;
            float mr = Ar + (Br - Ar) * band;
            float mg = Ag + (Bg - Ag) * band;
            float mb = Ab + (Bb - Ab) * band;
            float r = br + mr * m + 33.f * m2;
            float g = bgc + mg * m + 30.f * m2;
            float b = bb + mb * m + 36.f * m2;
            // 暗角
            float ddx = (fx - 240.f) * 0.0043f;
            float vg = 1.f - 0.34f * (ddx * ddx + ddy * ddy);
            if (vg < 0.52f) vg = 0.52f;
            r *= vg; g *= vg; b *= vg;

            // 抖动后量化
            int dc = BAY4[((y & 3) << 2) | (x & 3)] - 8;
            int R = (int)(r + dc * 0.55f);
            int G = (int)(g + dc * 0.30f);
            int B = (int)(b + dc * 0.55f);
            R = R < 0 ? 0 : (R > 255 ? 255 : R);
            G = G < 0 ? 0 : (G > 255 ? 255 : G);
            B = B < 0 ? 0 : (B > 255 ? 255 : B);
            g_bg[y * W + x] = (uint16_t)(((R >> 3) << 11) | ((G >> 2) << 5) | (B >> 3));
        }
    }

    for (int i = 0; i < 5600; i++) {
        int x = irnd(W), y = irnd(H);
        int b = 8 + irnd(26);
        uint16_t c = rgb(b, b + 5, b + 13);
        g_bg[y * W + x] = mix(g_bg[y * W + x], c, 0.5f);
        if ((i & 7) == 0 && x > 0) g_bg[y * W + x - 1] = mix(g_bg[y * W + x - 1], c, 0.22f);
    }

    for (int i = 0; i < 110; i++) {
        int x = 2 + irnd(W - 4), y = 2 + irnd(H - 4);
        int b = 130 + irnd(120);
        uint16_t c = rgb(b, b + 12, b + 34);
        uint16_t d = shade(c, 0.4f);
        g_bg[y * W + x] = c;
        g_bg[y * W + x - 1] = d;
        g_bg[y * W + x + 1] = d;
        if (i & 1) {
            g_bg[(y - 1) * W + x] = shade(c, 0.3f);
            g_bg[(y + 1) * W + x] = shade(c, 0.3f);
        }
    }
}

static void init_stars() {
    for (int i = 0; i < MAXSTAR; i++) {
        g_star[i].x = frnd(0.f, (float)W);
        g_star[i].y = frnd(0.f, (float)H);
        g_star[i].z = frnd(0.04f, 1.f);
        g_star[i].tw = frnd(0.f, 6.28318f);
    }
}

// ------------------------------------------------------------------ 池
static Bul  &b_alloc()  { Bul &b = g_b[s_bcur];   s_bcur  = (s_bcur  + 1) % MAXB;  b.alive = 1; b.homing = 0; b.ht = 1.f; return b; }
static Mis  &m_alloc()  { Mis &m = g_m[s_mcur];   s_mcur  = (s_mcur  + 1) % MAXM;  m.alive = 1; m.homing = 0; m.ht = 1.f; return m; }
static EB   &eb_alloc() { EB &b = g_eb[s_ebcur];  s_ebcur = (s_ebcur + 1) % MAXEB; b.alive = 1; return b; }
static Pt   &pt_alloc() { Pt &p = g_pt[s_ptcur];  s_ptcur = (s_ptcur + 1) % MAXP;  p.alive = 1; return p; }
static Ring &rg_alloc() { Ring &r = g_rg[s_rgcur]; s_rgcur = (s_rgcur + 1) % MAXRING; return r; }
static Pop  &pop_alloc() { Pop &p = g_pop[s_popcur]; s_popcur = (s_popcur + 1) % MAXPOP; p.alive = 1; return p; }
static It   &it_alloc() { It &c = g_it[s_itcur]; s_itcur = (s_itcur + 1) % MAXIT; c.alive = 1; return c; }

static void add_bullet(float x, float y, float vx, float vy, uint16_t c, uint8_t kind,
                       uint8_t dmg, uint8_t homing, uint8_t lv = 1) {
    Bul &b = b_alloc();
    b.x = x; b.y = y; b.vx = vx; b.vy = vy; b.c = c; b.kind = kind; b.dmg = dmg;
    b.homing = homing; b.tgt = 0xFF; b.lv = lv;
}

static void add_missile(float x, float y, float vx, float vy, uint8_t homing, uint8_t dmg) {
    Mis &m = m_alloc();
    m.x = x; m.y = y; m.vx = vx; m.vy = vy; m.homing = homing; m.dmg = dmg; m.tgt = 0xFF;
}

static void add_arc(float x0, float y0, float x1, float y1, uint8_t lv = 1) {
    Arc &a = g_arc[s_arccur]; s_arccur = (s_arccur + 1) % MAXARC;
    a.x0 = x0; a.y0 = y0; a.x1 = x1; a.y1 = y1;
    a.life = 1.f; a.seed = (uint16_t)irnd(65535); a.alive = 1; a.lv = lv;
}

static void add_eball(float x, float y, float vx, float vy, int kind) {
    EB &b = eb_alloc();
    b.x = x; b.y = y; b.vx = vx; b.vy = vy; b.kind = (uint8_t)kind; b.spin = frnd(0.f, 6.28f);
}

static void add_pt(float x, float y, float vx, float vy, float life, float r, uint16_t c, uint8_t drag) {
    Pt &p = pt_alloc();
    p.x = x; p.y = y; p.vx = vx; p.vy = vy;
    p.life = p.maxlife = life; p.r = r; p.c = c; p.drag = drag;
}

static void boom(float x, float y, float power) {
    int n = 12 + (int)(power * 13.f);
    for (int i = 0; i < n; i++) {
        float a = frnd(0.f, 6.28318f);
        float sp = frnd(50.f, 250.f) * (0.55f + power * 0.55f);
        float k = frnd(0.f, 1.f);
        uint16_t c = k < 0.38f ? rgb(255, 246, 210) : (k < 0.74f ? rgb(255, 158, 54) : rgb(255, 74, 42));
        add_pt(x, y, cosf(a) * sp, sinf(a) * sp, frnd(0.22f, 0.78f),
               frnd(1.2f, 3.2f) * (0.7f + power * 0.45f), c, 1);
    }
    for (int i = 0; i < n / 2; i++) {
        float a = frnd(0.f, 6.28318f);
        add_pt(x, y, cosf(a) * frnd(20.f, 90.f), sinf(a) * frnd(20.f, 90.f),
               frnd(0.6f, 1.5f), frnd(0.8f, 1.6f), rgb(255, 128, 62), 1);
    }
    Ring &r = rg_alloc();
    r.x = x; r.y = y; r.r = 2.f; r.mr = 26.f + power * 34.f;
    r.life = 1.f; r.c = power > 1.4f ? rgb(255, 250, 220) : rgb(255, 180, 90); r.alive = 1;
    white = clampf(white + 0.09f * power, 0.f, 0.8f);
    shake = clampf(shake + 2.4f * power, 0.f, 10.f);
}

static void popup(float x, float y, int v) {
    Pop &p = pop_alloc();
    p.x = x; p.y = y; p.life = 0.85f; p.val = v;
}

static void spark(float x, float y, uint16_t c, int n) {
    for (int i = 0; i < n; i++)
        add_pt(x, y, frnd(-110.f, 110.f), frnd(-60.f, 120.f), frnd(0.12f, 0.3f),
               frnd(0.9f, 2.0f), c, 1);
}

// ------------------------------------------------------------------ 敌人
// 敌机进入画面后才可被击中（避免在屏幕外就被秒杀，玩家永远看不见）
static bool en_onstage(const En &e) { return e.type == 3 || e.y > 24.f; }

static float player_dps();   // 见下方定义（火力归一化用）

static int spawn_enemy(int type, float x, float y, float vy, float amp) {
    for (int i = 0; i < MAXE; i++) {
        if (g_en[i].alive) continue;
        En &e = g_en[i];
        e.type = (uint8_t)type;
        e.x = x; e.y = y; e.vx = 0.f; e.vy = vy;
        e.t = 0.f; e.amp = amp; e.phase = frnd(0.f, 6.28f);
        e.flash = 0; e.alive = 1; e.firet = frnd(0.7f, 1.9f);
        float sk = (float)stage;
        // 火力归一化：把敌机血量按当前 DPS 等比放大，保证"打得动、看得见"
        float pm = player_dps() / 26.f;
        if (pm < 1.f) pm = 1.f;
        if (pm > 26.f) pm = 26.f;
        if (type == 0)      { e.hp = e.maxhp = (2.f + sk * 0.7f) * pm;   e.pts = 12; }
        else if (type == 1) { e.hp = e.maxhp = (6.f + sk * 1.8f) * pm;   e.pts = 30; }
        else if (type == 2) { e.hp = e.maxhp = (18.f + sk * 5.5f) * pm;  e.pts = 90; }
        else if (type == 4) { e.hp = e.maxhp = (5.f + sk * 1.4f) * pm;   e.pts = 22; }
        else if (type == 5) { e.hp = e.maxhp = (32.f + sk * 10.f) * pm;  e.pts = 130; }
        else                { e.hp = e.maxhp = (200.f + sk * 70.f) * sqrtf(pm); e.pts = 500; }
        return i;
    }
    return -1;
}

static void spawn_boss() {
    // 登场清场：小机全部炸掉，战场干净下来，Boss 才有压迫感
    for (int k = 0; k < MAXE; k++) {
        En &q = g_en[k];
        if (!q.alive || q.type == 3) continue;
        spark(q.x, q.y, rgb(255, 168, 92), 7);
        q.alive = 0;
    }
    int i = spawn_enemy(3, 240.f, -90.f, 90.f, 0.f);
    if (i >= 0) { boss_alive = 1; alert_t = 2.6f; banner_t = 0.f; audio_play(SFX_ALERT); }
}

static void spawn_wave() {
    wave_i++;
    if (wave_i == 1 || wave_i % 6 == 0) { banner_n = wave_i; banner_t = 1.6f; }
    if (wave_i % 30 == 0 && !boss_alive) { spawn_boss(); return; }

    int wv = wave_i;
    float sp = 82.f + (float)stage * 10.f + (float)wv * 0.5f;
    if (sp > 210.f) sp = 210.f;

    // 新机型编队（越往后越常见）
    if (wv >= 8 && irnd(9) == 0) {
        int cnt = 4 + wv / 10;
        if (cnt > 8) cnt = 8;
        for (int i = 0; i < cnt; i++)
            spawn_enemy(4, 70.f + (float)i * (340.f / (float)(cnt > 1 ? cnt - 1 : 1)),
                        -40.f - (float)i * 34.f, 0.f, 0.f);
        return;
    }
    if (wv >= 14 && irnd(10) == 0) {
        spawn_enemy(5, 240.f, -80.f, 44.f, 0.f);
        return;
    }

    int kind = irnd(10);
    // 逐关解锁：1 关只有侦察机，2 关加战斗机，3 关起才有炮台
    if (stage == 0) { if (kind >= 9) kind = 3; else if (kind >= 7) kind = 5; }
    else if (stage == 1) { if (kind >= 9) kind = 7; }

    if (kind < 4) {
        int cnt = 6 + wv / 7;
        if (cnt > 11) cnt = 11;
        int right = irnd(2);
        for (int i = 0; i < cnt; i++) {
            float x = (right ? 540.f : -40.f) + (right ? -1.f : 1.f) * (float)i * 44.f;
            int idx = spawn_enemy(0, x, 34.f + (float)(i % 5) * 24.f, 34.f, 0.f);
            if (idx >= 0) g_en[idx].vx = right ? -sp : sp;
        }
    } else if (kind < 7) {
        int cnt = 6 + wv / 8;
        if (cnt > 11) cnt = 11;
        for (int i = 0; i < cnt; i++) {
            int d = i - cnt / 2;
            int ad = d < 0 ? -d : d;
            spawn_enemy(0, 240.f + (float)d * 48.f, -30.f - (float)ad * 24.f, sp * 0.95f, 0.f);
        }
    } else if (kind < 9) {
        int cnt = 3 + wv / 9;
        if (cnt > 6) cnt = 6;
        for (int i = 0; i < cnt; i++)
            spawn_enemy(1, 78.f + (float)i * (324.f / (float)(cnt > 1 ? cnt - 1 : 1)),
                        -40.f - (float)i * 20.f, sp * 0.55f, 46.f);
        spawn_enemy(0, 80.f, -92.f, sp, 0.f);
        spawn_enemy(0, 400.f, -92.f, sp, 0.f);
    } else {
        int cnt = 1 + wv / 10;
        if (cnt > 4) cnt = 4;
        for (int i = 0; i < cnt; i++)
            spawn_enemy(2, 130.f + (float)i * 110.f, -60.f - (float)i * 26.f, 40.f, 60.f);
    }
}

// ------------------------------------------------------------------ 道具
static void drop_item(float x, float y, int type) {
    It &c = it_alloc();
    c.x = x; c.y = y; c.vy = 62.f; c.t = 0.f; c.type = (uint8_t)type;
}

static const int WPN_ITEM[WT_N] = { IT_G, IT_L, IT_P, IT_SP, IT_HM, IT_AR };

static int item_to_wpn(int t) {
    for (int i = 0; i < WT_N; i++) if (WPN_ITEM[i] == t) return i;
    return -1;
}

static void drop_weapon(float x, float y) {
    // 偏向当前武器，免得六种平均分导致谁都升不满
    int t = (frnd(0.f, 1.f) < 0.42f) ? WPN_ITEM[wpn & 7] : WPN_ITEM[irnd(WT_N)];
    drop_item(x, y, t);
}

// ------------------------------------------------------------------ 输入
static bool  s_down = false;
static bool  s_tapped = false;
static bool  s_bpressed = false;
static int   s_lx = 0, s_ly = 0;
static float s_ox = 0.f, s_oy = 0.f;
static float tgt_x = 240.f, tgt_y = 372.f;
static float s_dt60 = 1.f;
static int64_t s_last_ok = 0;

static void use_bomb();

// ------------------------------------------------------------------ 背景音乐（每关不同调）
static void bgm_tick(float dt) {
    if (!audio_ok() || g_state != ST_PLAY) return;
    static const float ROOT[4] = { 110.00f, 130.81f, 146.83f, 164.81f };
    static const int   SEQ[8]  = { 0, 7, 3, 10, 12, 10, 3, 7 };
    static float bt = 0.f;
    static int   bi = 0;
    float root = ROOT[stage & 3];
    float step = boss_alive ? 0.155f : 0.235f;
    bt -= dt;
    if (bt > 0.f) return;
    bt = step;
    int n = SEQ[bi & 7];
    audio_note(root * 2.f * powf(2.f, (float)n * 0.08333f), (int)(step * 640.f), 0.042f, 0);
    if ((bi & 3) == 0) audio_note(root * 0.5f, (int)(step * 1450.f), 0.115f, 2);
    if ((bi & 7) == 6) audio_note(root * 3.f, (int)(step * 380.f), 0.028f, 1);
    bi++;
}

// 关卡切换时换星域（只在 state 变化时重建一次）
static void bg_sync() {
    static int last = -999;
    if (last == stage) return;
    last = stage;
    if (g_state != ST_PLAY && g_state != ST_READY) return;
    build_bg(stage & 3);
    if (g_state == ST_PLAY) stg_t = 2.2f;
}

static void poll_input() {
    uint16_t tx = 0, ty = 0;
    bool pressed = false;
    board_touch_read(&tx, &ty, &pressed);
    int x = (int)tx, y = (int)ty;
    if (x >= W || y >= H) pressed = false;
    int64_t now = esp_timer_get_time();

    if (pressed) {
        if (!s_down) {
            s_down = true;
            s_lx = x; s_ly = y;
            s_tapped = true;
            float bdx = (float)x - BBX, bdy = (float)y - BBY;
            if (bdx * bdx + bdy * bdy < (BBR + 14.f) * (BBR + 14.f)) {
                // 独立炸弹按钮：按下这一下就是放炸弹，飞机原地不动
                s_bpressed = true;
                s_tapped = false;
                if (g_state == ST_PLAY) {
                    if (bombs > 0) { use_bomb(); bfl = 1.f; }
                    else { bfl = 0.45f; shake += 1.2f; }
                }
            } else {
                s_bpressed = false;
                // 相对偏移：让飞机待在手指上方，不被手指挡住
                float oy = py - (float)y;
                if (oy > -24.f) oy = -32.f;
                s_oy = clampf(oy, -150.f, -24.f);
                s_ox = clampf(px - (float)x, -140.f, 140.f);
                tgt_x = (float)x + s_ox;
                tgt_y = (float)y + s_oy;
            }
            s_last_ok = now;
        } else if (!s_bpressed) {
            if (abs(x - s_lx) > 12 || abs(y - s_ly) > 12) s_tapped = false;
            tgt_x = (float)x + s_ox;
            tgt_y = (float)y + s_oy;
            s_last_ok = now;
        }
    } else {
        s_down = false;
        s_bpressed = false;
    }

    {
        // 帧率无关的跟随：系数越大越跟手
        float kf = 0.76f + 0.05f * s_dt60;
        px += (clampf(tgt_x, 34.f, (float)W - 26.f) - px) * kf;
        py += (clampf(tgt_y, 48.f, 436.f) - py) * kf;
    }
}

static bool take_tap() {
    if (!s_tapped) return false;
    s_tapped = false;
    return true;
}

// ------------------------------------------------------------------ 武器
static void kill_enemy(En &e, bool by_bullet);   // 前置声明（电弧即时结算要用）

static float gun_spread(int lv) {
    if (lv <= 2) return 0.f;
    if (lv <= 4) return 0.16f;
    if (lv <= 6) return 0.30f;
    return 0.44f;
}

static int gun_count() {
    int n = 0;
    for (int i = 0; i < WT_N; i++) if (lvw[i] > 0) n++;
    return n;
}

// 并存武器越多单把射速越低：总火力随武器数量增长，但不是线性叠加
static float load_mul() {
    int n = gun_count();
    if (n <= 1) return 1.f;
    if (n == 2) return 0.90f;
    if (n == 3) return 0.78f;
    if (n == 4) return 0.66f;
    if (n == 5) return 0.56f;
    return 0.46f;
}

// 当前理论 DPS（按六把武器等级 + 负载系数粗算，仅用于难度归一化）
static float player_dps() {
    const float lm = load_mul();
    float d = 0.f;
    int lg = lvw[WT_GUN], ll = lvw[WT_LASER], lp = lvw[WT_PLASMA];
    int ls = lvw[WT_SPREAD], lh = lvw[WT_HOMING], la = lvw[WT_ARC];
    if (lg > 0) {
        int n = lg <= 2 ? 2 : (lg <= 4 ? 3 : (lg <= 6 ? 5 : 7));
        d += (float)n * (lg >= 7 ? 2.f : 1.f) * lm / 0.098f;
    }
    if (lp > 0) {
        int n = lp <= 2 ? 1 : (lp <= 5 ? 2 : 3);
        float dm = 2.f + (float)lp * 0.42f;
        d += (float)n * dm * lm / (lp <= 4 ? 0.145f : 0.105f);
    }
    if (ls > 0) {
        int n = 3 + ls;
        d += (float)n * (ls >= 7 ? 2.f : 1.f) * lm / (0.215f - (float)ls * 0.008f);
    }
    if (lh > 0) {
        int n = 1 + lh / 2;
        float dm = 1.7f + (float)lh * 0.45f;
        d += (float)n * dm * lm / (0.22f - (float)lh * 0.008f);
    }
    if (la > 0) {
        float dm = 3.f + (float)la * 0.85f;
        float hops = 2.f + (float)la * 0.5f;
        d += dm * hops * 0.62f * lm / (0.30f - (float)la * 0.014f);
    }
    if (ll > 0) d += (26.f + (float)ll * 4.2f) * 0.62f;
    if (d < 1.f) d = 1.f;
    return d;
}

static void fire_secondary() {
    msl_cd = msl == MS_STRAIGHT ? 0.62f : 0.50f;
    audio_play(SFX_MISSILE);
    int n = mlvl;
    for (int i = 0; i < n; i++) {
        float side = (i & 1) ? 1.f : -1.f;
        float slot = (float)(i / 2) * 11.f;
        float bx = px + side * (17.f + slot);
        float by = py + 8.f;
        if (msl == MS_STRAIGHT)
            add_missile(bx, by, side * frnd(40.f, 90.f), -640.f, 0, 3);
        else
            add_missile(bx, by, side * frnd(90.f, 150.f), -300.f, 1, 2);
    }
}

static void fire_one(int w) {
    int wlvl = lvw[w];
    const float lm = load_mul();
    float fxo = gun_kick;
    if (w == WT_GUN) {
        wcd[w] = (odrv > 0.f ? 0.060f : 0.098f) / lm;
        int n = wlvl <= 2 ? 2 : (wlvl <= 4 ? 3 : (wlvl <= 6 ? 5 : 7));
        float sp = gun_spread(wlvl);
        uint16_t c = rgb(255, 244, 176);
        for (int i = 0; i < n; i++) {
            float t = (n == 1) ? 0.f : ((float)i / (float)(n - 1)) * 2.f - 1.f;
            float an = t * sp;
            add_bullet(px + t * 3.f, py - 26.f + fxo, sinf(an) * 810.f, -cosf(an) * 810.f,
                       c, 0, (uint8_t)(wlvl >= 7 ? 2 : 1), 0, (uint8_t)wlvl);
        }
        // 枪口闪光
        add_pt(px, py - 27.f + fxo, frnd(-26.f, 26.f), frnd(-70.f, -14.f), 0.10f, 2.6f,
               rgb(255, 248, 200), 1);
        gun_kick = 1.6f;
        mz_t = 1.f; mz_c = rgb(255, 246, 190);
        audio_play(SFX_GUN);
    } else if (w == WT_PLASMA) {
        wcd[w] = (wlvl <= 4 ? 0.145f : 0.105f) * (odrv > 0.f ? 0.62f : 1.f) / lm;
        int n = wlvl <= 2 ? 1 : (wlvl <= 5 ? 2 : 3);
        float dmg = 2 + (float)wlvl * 0.42f;
        for (int i = 0; i < n; i++) {
            float off = (n == 1) ? 0.f : ((float)i - (float)(n - 1) * 0.5f) * 26.f;
            add_bullet(px + off, py - 20.f + fxo, off * 1.6f, -560.f,
                       rgb(196, 150, 255), 2, (uint8_t)(dmg > 9.f ? 9.f : dmg), 1, (uint8_t)wlvl);
        }
        add_pt(px, py - 24.f, frnd(-18.f, 18.f), frnd(-60.f, -10.f), 0.14f, 3.f,
               rgb(206, 170, 255), 1);
        mz_t = 1.f; mz_c = rgb(210, 174, 255);
        audio_play(SFX_PLASMA);
    } else if (w == WT_SPREAD) {
        wcd[w] = 0.215f - (float)wlvl * 0.008f;
        if (odrv > 0.f) wcd[w] *= 0.66f;
        wcd[w] /= lm;
        int n = 3 + wlvl;                       // 4 -> 11 发
        float half = 0.30f + 0.042f * (float)wlvl;
        for (int i = 0; i < n; i++) {
            float t = (n == 1) ? 0.f : ((float)i / (float)(n - 1)) * 2.f - 1.f;
            float an = t * half;
            float sp = 690.f + (float)wlvl * 14.f;
            add_bullet(px + t * 5.f, py - 20.f + fxo, sinf(an) * sp, -cosf(an) * sp,
                       rgb(255, 176, 84), 3, (uint8_t)(wlvl >= 7 ? 2 : 1), 0, (uint8_t)wlvl);
        }
        add_pt(px, py - 22.f, frnd(-30.f, 30.f), frnd(-80.f, -20.f), 0.10f, 3.f,
               rgb(255, 210, 140), 1);
        mz_t = 1.f; mz_c = rgb(255, 190, 110);
        audio_play(SFX_SPREAD);
    } else if (w == WT_HOMING) {
        wcd[w] = 0.22f - (float)wlvl * 0.008f;
        if (odrv > 0.f) wcd[w] *= 0.62f;
        wcd[w] /= lm;
        int n = 1 + (wlvl / 2);                 // 1 -> 5 发
        float dmg = 1.7f + (float)wlvl * 0.45f;
        for (int i = 0; i < n; i++) {
            float off = (n == 1) ? 0.f : ((float)i - (float)(n - 1) * 0.5f) * 15.f;
            add_bullet(px + off, py - 22.f + fxo,
                       off * 3.4f + frnd(-40.f, 40.f), -430.f,
                       rgb(140, 255, 214), 4, (uint8_t)(dmg > 9.f ? 9.f : dmg), 1, (uint8_t)wlvl);
        }
        mz_t = 1.f; mz_c = rgb(160, 255, 220);
        audio_play(SFX_HOMING);
    } else if (w == WT_ARC) {
        wcd[w] = 0.30f - (float)wlvl * 0.014f;
        if (odrv > 0.f) wcd[w] *= 0.60f;
        wcd[w] /= lm;
        float ax0 = px, ay0 = py - 24.f;
        uint32_t used = 0;
        int hops = 2 + wlvl / 2;                // 3 -> 6 跳
        float dmg = 3.0f + (float)wlvl * 0.85f;
        int hit = 0;
        for (int h = 0; h < hops; h++) {
            int bi = -1; float bd = 1e9f;
            for (int i = 0; i < MAXE; i++) {
                En &e = g_en[i];
                if (!e.alive || ((used >> i) & 1u)) continue;
                if (e.y > py + 10.f) continue;
                float dx = e.x - ax0, dy = e.y - ay0;
                float d2 = dx * dx + dy * dy;
                if (d2 < bd) { bd = d2; bi = i; }
            }
            if (bi < 0) {
                // 没有新目标：允许回劈已命中的，伤害逐跳递减（保证单体也有输出）
                for (int i = 0; i < MAXE; i++) {
                    En &e = g_en[i];
                    if (!e.alive || e.y > py + 10.f) continue;
                    float dx = e.x - ax0, dy = e.y - ay0;
                    float d2 = dx * dx + dy * dy;
                    if (d2 < bd) { bd = d2; bi = i; }
                }
                used = 0;
                dmg *= 0.55f;
            }
            if (bi < 0) break;
            used |= (1u << bi);
            En &e = g_en[bi];
            add_arc(ax0, ay0, e.x, e.y, (uint8_t)wlvl);
            e.hp -= dmg;
            e.flash = 6;
            spark(e.x, e.y, rgb(160, 250, 255), 4);
            if (e.hp <= 0.f) kill_enemy(e, true);
            ax0 = e.x; ay0 = e.y;
            hit++;
        }
        if (hit) audio_play(SFX_ARC);
    }
}

// ------------------------------------------------------------------ 炸弹
static void use_bomb() {
    if (bombs <= 0 || bomb_t > 0.f) return;
    bombs--;
    bomb_t = 1.5f;
    white = 1.f;
    shake = 13.f;
    hitstop = 0.06f;
    inv = inv > 1.4f ? inv : 1.4f;
    audio_play(SFX_BOMB);

    // 清敌弹 → 变成分数
    int cleared = 0;
    for (int i = 0; i < MAXEB; i++) {
        EB &b = g_eb[i];
        if (!b.alive) continue;
        b.alive = 0;
        cleared++;
        if (cleared < 60) spark(b.x, b.y, rgb(255, 226, 140), 2);
    }
    score += cleared * 2;
    if (cleared) popup(240.f, 300.f, cleared * 2);

    // 全屏伤害
    for (int i = 0; i < MAXE; i++) {
        En &e = g_en[i];
        if (!e.alive) continue;
        if (!en_onstage(e)) continue;
        e.hp -= 46.f;
        e.flash = 8;
        if (e.hp <= 0.f) {
            float pw = e.type == 0 ? 0.8f : (e.type == 1 ? 1.1f : (e.type == 2 ? 1.8f : 3.2f));
            e.alive = 0;
            boom(e.x, e.y, pw);
            score += e.pts;
            popup(e.x, e.y - 10.f, e.pts);
            kill_count++;
            if (e.type == 3) {
                boss_alive = 0; white = 0.85f; shake = 10.f;
                for (int q = 0; q < 5; q++) boom(e.x + frnd(-50.f, 50.f), e.y + frnd(-30.f, 30.f), 1.6f);
                stage++; spawn_t = 2.4f; wave_i = 0;
            }
        }
    }
    // 大冲击波
    for (int k = 0; k < 3; k++) {
        Ring &r = rg_alloc();
        r.x = px; r.y = py; r.r = 8.f; r.mr = 300.f + k * 90.f;
        r.life = 1.f - k * 0.16f;
        r.c = k == 0 ? rgb(255, 255, 255) : (k == 1 ? rgb(150, 240, 255) : rgb(255, 210, 120));
        r.alive = 1;
    }
}

// ------------------------------------------------------------------ 伤害
static void damage_player() {
    if (inv > 0.f) return;
    if (shl > 0) {
        shl--;
        inv = 0.85f;
        white = 0.30f;
        shake = 6.f;
        combo = 0;
        spark(px, py, rgb(160, 240, 255), 26);
        for (int k = 0; k < 2; k++) {
            Ring &r = rg_alloc();
            r.x = px; r.y = py; r.r = 26.f; r.mr = 54.f + k * 22.f;
            r.life = 0.55f; r.c = rgb(170, 245, 255); r.alive = 1;
        }
        audio_play(SFX_HIT);
        return;
    }
    lives--;
    combo = 0;
    inv = 2.2f;
    boom(px, py, 1.5f);
    red = 0.85f;
    shake = 9.f;
    hitstop = 0.05f;
    audio_play(SFX_HURT);
    // 掉级
    if (lvw[wpn] > 1) { lvw[wpn]--; wlvl = lvw[wpn]; }
    if (g_state == ST_PLAY && lives <= 0) {
        g_state = ST_OVER;
        if (score > best) best = score;
        boom(px, py, 2.4f);
        audio_play(SFX_OVER);
    }
}

static void kill_enemy(En &e, bool by_bullet) {
    e.alive = 0;
    kill_count++;
    float power = e.type == 0 ? 0.8f : (e.type == 1 ? 1.1f : (e.type == 2 ? 1.8f : 3.2f));
    // 连击越高炸得越夸张
    if (combo >= 24) power *= 1.45f;
    else if (combo >= 12) power *= 1.25f;
    else if (combo >= 6) power *= 1.12f;
    boom(e.x, e.y, power);
    audio_play(e.type <= 1 ? SFX_EXP_S : (e.type == 2 ? SFX_EXP_M : SFX_EXP_L));

    int gain = e.pts;
    if (by_bullet) {
        combo++;
        combot = 2.6f;
        float mult = 1.f + combo * 0.10f;
        if (mult > 4.f) mult = 4.f;
        gain = (int)(gain * mult);
    }
    score += gain;
    popup(e.x, e.y - 10.f, gain);

    if (e.type == 3) {
        boss_alive = 0;
        white = 0.85f;
        shake = 10.f;
        hitstop = 0.26f;          // 击破瞬间顿一下，爽感
        for (int i = 0; i < 5; i++) boom(e.x + frnd(-50.f, 50.f), e.y + frnd(-30.f, 30.f), 1.6f);
        stage++;
        spawn_t = 2.4f;
        wave_i = 0;
        drop_weapon(e.x - 20.f, e.y);
        drop_weapon(e.x + 20.f, e.y);
        drop_item(e.x, e.y + 16.f, IT_B);
        drop_item(e.x - 44.f, e.y + 16.f, IT_SH);
        drop_item(e.x + 44.f, e.y + 16.f, IT_LIFE);
    }

    // 固定掉落表：每个机型掉什么一眼可预期
    //   侦察机 type0 / 冲锋机 type4   → 不掉
    //   战斗机 type1                  → 35% 掉武器
    //   炮台   type2                  → 必掉武器 + 20% 炸弹
    //   重装护卫 type5                → 必掉武器 + 必掉副武器 + 18% 加命
    if (e.type == 1) {
        if (frnd(0.f, 1.f) < 0.35f) drop_weapon(e.x, e.y);
    } else if (e.type == 2) {
        drop_weapon(e.x, e.y);
        if (frnd(0.f, 1.f) < 0.20f) drop_item(e.x, e.y + 16.f, IT_B);
    } else if (e.type == 5) {
        drop_weapon(e.x - 15.f, e.y);
        drop_item(e.x + 15.f, e.y, irnd(2) ? IT_M : IT_H);
        if (frnd(0.f, 1.f) < 0.18f) drop_item(e.x, e.y + 22.f, IT_LIFE);
    }
    // 勋章：每 22 杀（确定性节奏，不是随机）
    if (kill_count > 0 && kill_count % 22 == 0) drop_item(e.x, e.y, IT_MEDAL);
    if (kill_count > 0 && kill_count % 41 == 0) drop_item(e.x, e.y, IT_SH);
}

// ------------------------------------------------------------------ 逻辑
static void reset_game() {
    score = 0; lives = 3; stage = 1; wave_i = 0;
    px = 240.f; py = 372.f; inv = 1.8f;
    combo = 0; combot = 0.f; spawn_t = 1.4f; stage_t = 0.f;
    boss_alive = 0; alert_t = 0.f; banner_t = 0.f;
    shake = white = red = 0.f; hitstop = 0.f;
    wpn = WT_GUN; wlvl = 1;
    for (int i = 0; i < WT_N; i++) { lvw[i] = (i == WT_GUN) ? 1 : 0; wcd[i] = 0.f; }
    memset(g_arc, 0, sizeof(g_arc));
    msl = MS_NONE; mlvl = 0; bombs = 3;
    lv_t = 0.f; lv_lvl = 1;
    shl = 0; odrv = 0.f;
    fire_cd = 0.f; msl_cd = 0.f; gun_kick = 0.f; bomb_t = 0.f; kill_count = 0; gun_cnt = 0;
    tgt_x = px; tgt_y = py;
    memset(g_en, 0, sizeof(g_en));
    memset(g_b, 0, sizeof(g_b));
    memset(g_m, 0, sizeof(g_m));
    memset(g_eb, 0, sizeof(g_eb));
    memset(g_pt, 0, sizeof(g_pt));
    memset(g_rg, 0, sizeof(g_rg));
    memset(g_pop, 0, sizeof(g_pop));
    memset(g_it, 0, sizeof(g_it));
}

// 找最近敌人
static int nearest_enemy(float x, float y) {
    int best_i = -1;
    float bd = 1e9f;
    for (int i = 0; i < MAXE; i++) {
        En &e = g_en[i];
        if (!e.alive) continue;
        float dx = e.x - x, dy = e.y - y;
        float d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best_i = i; }
    }
    return best_i;
}

static void update(float dt) {
    s_dt60 = dt * 60.f;
    if (s_dt60 < 0.35f) s_dt60 = 0.35f;
    if (s_dt60 > 1.6f) s_dt60 = 1.6f;
    bgm_tick(dt);
    bg_sync();
    if (inv > 0.f) inv -= dt;
    if (odrv > 0.f) odrv -= dt;
    if (lv_t > 0.f) lv_t -= dt;
    if (max_t > 0.f) max_t -= dt;
    if (bfl > 0.f) { bfl -= dt * 3.2f; if (bfl < 0.f) bfl = 0.f; }
    if (stg_t > 0.f) stg_t -= dt;
    if (wpn_t > 0.f) wpn_t -= dt;
    if (combot > 0.f) { combot -= dt; if (combot <= 0.f) combo = 0; }
    if (bomb_t > 0.f) bomb_t -= dt;
    if (banner_t > 0.f) banner_t -= dt;
    if (gun_kick > 0.f) gun_kick -= dt * 26.f;
    if (mz_t > 0.f) mz_t -= dt * 15.f;
    if (beam_pulse > 0.f) beam_pulse -= dt * 3.f;

    // ---- 开火：六种武器并存，各自独立冷却
    msl_cd -= dt;
    for (int wi = 0; wi < WT_N; wi++) {
        if (lvw[wi] <= 0 || wi == WT_LASER) continue;
        wcd[wi] -= dt;
        if (wcd[wi] <= 0.f) fire_one(wi);
    }
    if (msl != MS_NONE && msl_cd <= 0.f) fire_secondary();
    if (lvw[WT_LASER] > 0) {
        // 激光是持续束：直接结算伤害
        const int wlvl = lvw[WT_LASER];
        beam_pulse = 1.f;
        audio_play(SFX_LASER);
        float bw = 3.5f + (float)wlvl * 2.1f;
        float dps = (26.f + (float)wlvl * 4.2f) * 0.62f;
        bool side = wlvl >= 5;
        for (int i = 0; i < MAXE; i++) {
            En &e = g_en[i];
            if (!e.alive) continue;
            if (e.y > py - 18.f) continue;
        if (!en_onstage(e)) continue;
            float hw = (e.type == 3 ? 62.f : (e.type == 2 ? 24.f : 13.f));
            float dmg = 0.f;
            if (fabsf(e.x - px) < bw + hw) dmg += dps * dt;
            if (side) {
                if (fabsf(e.x - (px - 34.f)) < bw * 0.55f + hw) dmg += dps * 0.42f * dt;
                if (fabsf(e.x - (px + 34.f)) < bw * 0.55f + hw) dmg += dps * 0.42f * dt;
            }
            if (dmg > 0.f) {
                e.hp -= dmg;
                if ((int)(g_t * 30.f) & 1) e.flash = 2;
                if (e.hp <= 0.f) kill_enemy(e, true);
            }
        }
    }

    // ---- 玩家子弹
    for (int i = 0; i < MAXB; i++) {
        Bul &b = g_b[i];
        if (!b.alive) continue;
        if (b.homing) {
            b.ht -= dt;
            if (b.ht <= 0.f || b.tgt == 0xFF || !g_en[b.tgt].alive) {
                int t = nearest_enemy(b.x, b.y);
                b.tgt = (uint8_t)(t < 0 ? 0xFF : t);
                b.ht = 0.12f;
            }
            if (b.tgt != 0xFF) {
                En &e = g_en[b.tgt];
                float dx = e.x - b.x, dy = e.y - b.y;
                float d = sqrtf(dx * dx + dy * dy) + 0.001f;
                float sp = sqrtf(b.vx * b.vx + b.vy * b.vy) + 30.f;
                if (sp > 760.f) sp = 760.f;
                float k = 7.5f * dt;
                if (k > 1.f) k = 1.f;
                b.vx += (dx / d * sp - b.vx) * k;
                b.vy += (dy / d * sp - b.vy) * k;
            }
        }
        b.x += b.vx * dt; b.y += b.vy * dt;
        if (b.y < -26.f || b.x < -30.f || b.x > W + 30.f) { b.alive = 0; continue; }
        for (int k = 0; k < MAXE; k++) {
            En &e = g_en[k];
            if (!e.alive) continue;
            float hw = e.type == 3 ? 62.f : (e.type == 2 ? 24.f : (e.type == 1 ? 15.f : 12.f));
            float hh = e.type == 3 ? 58.f : (e.type == 2 ? 18.f : (e.type == 1 ? 16.f : 11.f));
            if (!en_onstage(e)) continue;
            if (fabsf(b.x - e.x) < hw && fabsf(b.y - e.y) < hh) {
                b.alive = 0;
                e.hp -= (float)b.dmg;
                e.flash = 5;
                audio_play(SFX_HIT);
                spark(b.x, b.y - 2.f, b.kind == 2 ? rgb(210, 170, 255) : rgb(255, 250, 200), 3);
                if (e.hp <= 0.f) kill_enemy(e, true);
                break;
            }
        }
    }

    // ---- 导弹
    for (int i = 0; i < MAXM; i++) {
        Mis &m = g_m[i];
        if (!m.alive) continue;
        if (m.homing) {
            m.ht -= dt;
            if (m.ht <= 0.f || m.tgt == 0xFF || !g_en[m.tgt].alive) {
                int t = nearest_enemy(m.x, m.y);
                m.tgt = (uint8_t)(t < 0 ? 0xFF : t);
                m.ht = 0.14f;
            }
            if (m.tgt != 0xFF) {
                En &e = g_en[m.tgt];
                float dx = e.x - m.x, dy = e.y - m.y;
                float d = sqrtf(dx * dx + dy * dy) + 0.001f;
                float sp = 430.f;
                float k = 5.5f * dt;
                if (k > 1.f) k = 1.f;
                m.vx += (dx / d * sp - m.vx) * k;
                m.vy += (dy / d * sp - m.vy) * k;
            }
        } else {
            m.vy -= 260.f * dt;
            if (m.vy < -780.f) m.vy = -780.f;
        }
        m.x += m.vx * dt; m.y += m.vy * dt;
        add_pt(m.x, m.y + 5.f, frnd(-14.f, 14.f), frnd(20.f, 60.f), 0.20f, frnd(1.f, 2.2f),
               rgb(255, 170, 90), 1);
        if (m.y < -26.f || m.x < -30.f || m.x > W + 30.f) { m.alive = 0; continue; }
        for (int k = 0; k < MAXE; k++) {
            En &e = g_en[k];
            if (!e.alive) continue;
            float hw = e.type == 3 ? 62.f : (e.type == 2 ? 24.f : (e.type == 1 ? 15.f : 12.f));
            float hh = e.type == 3 ? 58.f : (e.type == 2 ? 18.f : (e.type == 1 ? 16.f : 11.f));
            if (!en_onstage(e)) continue;
            if (fabsf(m.x - e.x) < hw + 3.f && fabsf(m.y - e.y) < hh + 3.f) {
                m.alive = 0;
                e.hp -= (float)m.dmg;
                e.flash = 6;
                boom(m.x, m.y, 0.55f);
                audio_play(SFX_EXP_S);
                if (e.hp <= 0.f) kill_enemy(e, true);
                break;
            }
        }
    }

    // ---- 敌弹
    for (int i = 0; i < MAXEB; i++) {
        EB &b = g_eb[i];
        if (!b.alive) continue;
        b.x += b.vx * dt; b.y += b.vy * dt;
        if (b.y > H + 18.f || b.y < -44.f || b.x < -34.f || b.x > W + 34.f) { b.alive = 0; continue; }
        if (inv <= 0.f && fabsf(b.x - px) < 10.f && fabsf(b.y - py) < 12.f) {
            b.alive = 0;
            damage_player();
        }
    }

    // ---- 敌机
    for (int i = 0; i < MAXE; i++) {
        En &e = g_en[i];
        if (!e.alive) continue;
        e.t += dt;
        if (e.flash > 0) e.flash--;

        if (e.type == 0) {
            e.x += e.vx * dt;
            e.y += e.vy * dt;
            if (e.x < -70.f || e.x > W + 70.f || e.y > H + 30.f) e.alive = 0;
        } else if (e.type == 1) {
            e.y += e.vy * dt;
            e.x += sinf(e.t * 1.7f + e.phase) * e.amp * dt;
            e.x = clampf(e.x, 24.f, (float)W - 24.f);
            if (e.y > H + 30.f) e.alive = 0;
        } else if (e.type == 2) {
            e.y += e.vy * dt;
            if (e.y > 148.f) e.vy = 6.f;
            e.x += sinf(e.t * 0.9f + e.phase) * 30.f * dt;
            if (e.y > H + 40.f) e.alive = 0;
        } else if (e.type == 4) {
            // 冲锋机：锁定玩家方向持续加速
            float dx = px - e.x, dy = py - e.y;
            float d = sqrtf(dx * dx + dy * dy) + 0.001f;
            e.vx += dx / d * 460.f * dt;
            e.vy += dy / d * 460.f * dt;
            float v2 = sqrtf(e.vx * e.vx + e.vy * e.vy);
            if (v2 > 320.f) { e.vx *= 320.f / v2; e.vy *= 320.f / v2; }
            e.x += e.vx * dt; e.y += e.vy * dt;
            if (e.y > H + 50.f || e.y < -70.f || e.x < -70.f || e.x > W + 70.f) e.alive = 0;
        } else if (e.type == 5) {
            // 重装护卫：缓慢压到中段后横向巡弋
            e.y += e.vy * dt;
            if (e.y > 172.f) e.vy = 5.f;
            e.x += sinf(e.t * 0.65f + e.phase) * 28.f * dt;
            if (e.y > H + 40.f) e.alive = 0;
        } else {
            if (e.y < 132.f) e.y += e.vy * dt;
            else {
                float tx = 240.f + sinf(e.t * 0.55f) * 62.f;
                float ty = 150.f + sinf(e.t * 0.8f) * 9.f;
                float kk = 1.f - expf(-dt * 2.4f);
                e.x += (tx - e.x) * kk;
                e.y += (ty - e.y) * kk;
            }
        }

        if (e.type != 0 && e.type != 4 && e.y > 0.f && e.y < H * 0.78f) {
            e.firet -= dt;
            if (e.firet <= 0.f) {
                float bs = 200.f + stage * 14.f;
                if (e.type == 1) {
                    e.firet = frnd(1.4f, 2.4f);
                    float dx = px - e.x, dy = py - e.y;
                    float d = sqrtf(dx * dx + dy * dy) + 0.001f;
                    add_eball(e.x, e.y + 12.f, dx / d * bs, dy / d * bs, 0);
                } else if (e.type == 2) {
                    e.firet = frnd(1.8f, 2.9f);
                    for (int q = -2; q <= 2; q++) {
                        float an = 1.5708f + (float)q * 0.24f;
                        add_eball(e.x, e.y + 16.f, cosf(an) * bs * 0.86f, sinf(an) * bs * 0.86f, 0);
                    }
                } else if (e.type == 5) {
                    e.firet = frnd(1.7f, 2.7f);
                    for (int q = -1; q <= 1; q++) {
                        float an = 1.5708f + (float)q * 0.34f;
                        add_eball(e.x + (float)q * 17.f, e.y + 18.f,
                                  cosf(an) * bs * 0.92f, sinf(an) * bs * 0.92f, 0);
                    }
                } else {
                    e.firet = 1.3f;
                    int mode = ((int)(e.t / 5.f)) % 3;
                    if (mode == 0) {
                        for (int q = 0; q < 14; q++) {
                            float an = (float)q * (6.28318f / 14.f) + e.t;
                            add_eball(e.x, e.y, cosf(an) * bs * 0.72f, sinf(an) * bs * 0.72f, 1);
                        }
                    } else if (mode == 1) {
                        float dx = px - e.x, dy = py - e.y;
                        for (int q = -1; q <= 1; q++) {
                            float an = atan2f(dy, dx) + (float)q * 0.20f;
                            add_eball(e.x, e.y + 20.f, cosf(an) * bs * 1.2f, sinf(an) * bs * 1.2f, 0);
                        }
                    } else {
                        for (int q = 0; q < 3; q++) add_eball(e.x - 40.f + (float)q * 40.f, e.y + 26.f, 0.f, bs, 0);
                    }
                }
            }
        }

        if (inv <= 0.f && fabsf(e.x - px) < 22.f && fabsf(e.y - py) < 20.f) {
            if (e.type != 3) kill_enemy(e, false);
            damage_player();
        }
    }

    // ---- 道具
    for (int i = 0; i < MAXIT; i++) {
        It &c = g_it[i];
        if (!c.alive) continue;
        c.t += dt;
        c.y += c.vy * dt;
        c.x += sinf(c.t * 2.4f) * 26.f * dt;
        if (c.y > H + 24.f) { c.alive = 0; continue; }
        if (fabsf(c.x - px) < 24.f && fabsf(c.y - py) < 26.f) {
            c.alive = 0;
            int wantw = item_to_wpn(c.type);
            if (wantw >= 0) {
                int want = wantw;
                wpn = want;
                if (lvw[want] <= 0) {
                    // 首次获得：解锁并加入同时开火
                    lvw[want] = 1;
                    wlvl = 1;
                    lv_t = 1.4f; lv_lvl = 1;
                    wpn_t = 1.9f;
                    audio_play(SFX_POWER);
                    white = 0.15f;
                    spark(c.x, c.y, rgb(255, 250, 210), 24);
                } else if (lvw[want] < 8) {
                    lvw[want]++;
                    wlvl = lvw[want];
                    lv_t = 1.4f; lv_lvl = wlvl;
                    wpn_t = 1.6f;
                    if (lvw[want] >= 8) {
                        // ---- 满级仪式：全屏爆闪 + 三重冲击波 + MAX 大字
                        max_t = 2.0f; max_w = want;
                        white = 0.55f;
                        shake = clampf(shake + 6.f, 0.f, 12.f);
                        for (int q = 0; q < 3; q++) {
                            Ring &rg = rg_alloc();
                            rg.x = px; rg.y = py - 20.f;
                            rg.r = 8.f + (float)q * 5.f;
                            rg.mr = 130.f + (float)q * 80.f;
                            rg.life = 1.f;
                            rg.c = (q == 0) ? rgb(255, 255, 245)
                                 : ((q == 1) ? rgb(190, 240, 255) : rgb(255, 210, 140));
                            rg.alive = 1;
                        }
                        spark(px, py - 20.f, rgb(255, 255, 240), 26);
                        audio_play(SFX_OVER);
                    } else {
                        audio_play(SFX_POWER);
                        white = 0.12f;
                        spark(c.x, c.y, rgb(255, 250, 210), 18);
                    }
                } else {
                    int v = 200;
                    score += v; popup(c.x, c.y, v);
                    audio_play(SFX_COIN);
                    spark(c.x, c.y, rgb(255, 226, 130), 10);
                }
            } else if (c.type == IT_M || c.type == IT_H) {
                int want = c.type == IT_M ? MS_STRAIGHT : MS_HOMING;
                if (msl == want) { if (mlvl < 4) mlvl++; audio_play(SFX_POWER); }
                else { msl = want; mlvl = 1; audio_play(SFX_PICKUP); }
                spark(c.x, c.y, rgb(255, 230, 160), 10);
            } else if (c.type == IT_B) {
                if (bombs < 7) bombs++;
                audio_play(SFX_PICKUP);
                spark(c.x, c.y, rgb(255, 200, 120), 10);
            } else if (c.type == IT_SH) {
                if (shl < 2) shl++;
                audio_play(SFX_POWER);
                white = 0.10f;
                spark(c.x, c.y, rgb(160, 240, 255), 20);
            } else if (c.type == IT_MEDAL) {
                // O = OVERDRIVE：8 秒火力超载（射速大幅提升）
                odrv = 8.f;
                int v = 120 + stage * 40;
                score += v; popup(c.x, c.y, v);
                audio_play(SFX_POWER);
                white = 0.16f;
                spark(c.x, c.y, rgb(255, 226, 130), 22);
            } else {
                if (lives < 6) {
                    lives++;
                } else {
                    int v = 300;
                    score += v; popup(c.x, c.y, v);
                }
                audio_play(SFX_POWER);
                white = 0.10f;
                spark(c.x, c.y, rgb(255, 180, 240), 16);
            }
        }
    }

    // ---- 生成
    if (!boss_alive) {
        stage_t += dt;
        if (stage_t > 95.f) { stage_t = 0.f; stage++; }
        spawn_t -= dt;
        if (spawn_t <= 0.f) {
            spawn_wave();
            float base = 1.32f - (float)stage * 0.08f;
            if (base < 0.46f) base = 0.46f;
            spawn_t = base + frnd(-0.18f, 0.22f);
        }
    }
    if (alert_t > 0.f) alert_t -= dt;

    // ---- 电弧残影
    for (int i = 0; i < MAXARC; i++) {
        Arc &a = g_arc[i];
        if (!a.alive) continue;
        a.life -= dt * 7.f;
        if (a.life <= 0.f) a.alive = 0;
    }

    // ---- 粒子
    for (int i = 0; i < MAXP; i++) {
        Pt &p = g_pt[i];
        if (!p.alive) continue;
        p.life -= dt;
        if (p.life <= 0.f) { p.alive = 0; continue; }
        if (p.drag) {
            float k = 1.f - 3.2f * dt;
            if (k < 0.f) k = 0.f;
            p.vx *= k; p.vy *= k;
            p.vy += 40.f * dt;
        }
        p.x += p.vx * dt; p.y += p.vy * dt;
    }

    for (int i = 0; i < MAXRING; i++) {
        Ring &r = g_rg[i];
        if (!r.alive) continue;
        r.life -= dt * 2.1f;
        r.r += (r.mr - r.r) * 9.f * dt;
        if (r.life <= 0.f) r.alive = 0;
    }
    for (int i = 0; i < MAXPOP; i++) {
        Pop &p = g_pop[i];
        if (!p.alive) continue;
        p.life -= dt;
        p.y -= 26.f * dt;
        if (p.life <= 0.f) p.alive = 0;
    }

    for (int i = 0; i < MAXSTAR; i++) {
        StarT &s = g_star[i];
        s.y += (26.f + 250.f * s.z * s.z) * dt;
        if (s.y > H + 3.f) {
            s.y = -3.f;
            s.x = frnd(0.f, (float)W);
            s.z = frnd(0.04f, 1.f);
        }
    }

    if (shake > 0.f) shake = fmaxf(0.f, shake - 42.f * dt);
    if (white > 0.f) white = fmaxf(0.f, white - 2.6f * dt);
    if (red > 0.f) red = fmaxf(0.f, red - 1.4f * dt);
    if (hitstop > 0.f) hitstop -= dt;
}

// ------------------------------------------------------------------ 绘制：战机
static float sx = 0.f, sy = 0.f;   // 震屏偏移
// 侧倾用剪切实现：以机身中线为轴，机头/机尾左右偏移
static void draw_ship(float x, float y, float roll, float sc) {
    float s = sc;
    // 剪切函数
    #define SHX(vx, vy) ((vx) + (vy) * roll * 0.55f)

    float f1 = 0.70f + 0.30f * sinf(g_t * 43.f);
    float f2 = 0.70f + 0.30f * sinf(g_t * 43.f + 1.1f);

    // ---- 引擎火焰（先画，被机身压住根部）
    // 中央双发
    tri_fill(SHX(x - 5.f * s, 15.f * s), y + 15.f * s,
             SHX(x - 1.2f * s, 15.f * s), y + 15.f * s + 26.f * s * f1,
             SHX(x - 1.2f * s, 15.f * s), y + 15.f * s, rgb(90, 200, 255), 0.40f);
    tri_fill(SHX(x - 4.2f * s, 15.f * s), y + 15.f * s,
             SHX(x - 2.f * s, 15.f * s), y + 15.f * s + 17.f * s * f1,
             SHX(x - 2.f * s, 15.f * s), y + 15.f * s, rgb(255, 250, 220), 0.92f);
    tri_fill(SHX(x + 1.2f * s, 15.f * s), y + 15.f * s,
             SHX(x + 5.f * s, 15.f * s), y + 15.f * s + 26.f * s * f2,
             SHX(x + 5.f * s, 15.f * s), y + 15.f * s, rgb(90, 200, 255), 0.40f);
    tri_fill(SHX(x + 2.f * s, 15.f * s), y + 15.f * s,
             SHX(x + 4.2f * s, 15.f * s), y + 15.f * s + 17.f * s * f2,
             SHX(x + 4.2f * s, 15.f * s), y + 15.f * s, rgb(255, 250, 220), 0.92f);

    // ---- 主翼（后掠梯形，上下两面做出厚度）
    // 左翼：暗面（下表面）
    quadf(SHX(x - 5.f * s, -4.f * s), y - 4.f * s,
          SHX(x - 41.f * s, 9.f * s), y + 9.f * s,
          SHX(x - 39.f * s, 15.f * s), y + 15.f * s,
          SHX(x - 6.f * s, 11.f * s), y + 11.f * s,
          rgb(10, 62, 88), 1.f);
    // 左翼：亮面（上表面）
    quadf(SHX(x - 5.f * s, -5.f * s), y - 5.f * s,
          SHX(x - 40.f * s, 8.f * s), y + 8.f * s,
          SHX(x - 38.f * s, 11.f * s), y + 11.f * s,
          SHX(x - 6.f * s, 4.f * s), y + 4.f * s,
          rgb(30, 132, 172), 1.f);
    // 右翼
    quadf(SHX(x + 5.f * s, -4.f * s), y - 4.f * s,
          SHX(x + 41.f * s, 9.f * s), y + 9.f * s,
          SHX(x + 39.f * s, 15.f * s), y + 15.f * s,
          SHX(x + 6.f * s, 11.f * s), y + 11.f * s,
          rgb(10, 62, 88), 1.f);
    quadf(SHX(x + 5.f * s, -5.f * s), y - 5.f * s,
          SHX(x + 40.f * s, 8.f * s), y + 8.f * s,
          SHX(x + 38.f * s, 11.f * s), y + 11.f * s,
          SHX(x + 6.f * s, 4.f * s), y + 4.f * s,
          rgb(30, 132, 172), 1.f);

    // 翼面高光线
    line_round(SHX(x - 8.f * s, 2.f * s), y + 2.f * s,
               SHX(x - 37.f * s, 9.f * s), y + 9.f * s, 1.f * s, rgb(120, 230, 255), 0.55f);
    line_round(SHX(x + 8.f * s, 2.f * s), y + 2.f * s,
               SHX(x + 37.f * s, 9.f * s), y + 9.f * s, 1.f * s, rgb(120, 230, 255), 0.55f);

    // ---- 垂尾（尾部两侧小三角）
    tri_fill(SHX(x - 7.f * s, 10.f * s), y + 10.f * s,
             SHX(x - 12.f * s, 19.f * s), y + 19.f * s,
             SHX(x - 6.f * s, 17.f * s), y + 17.f * s, rgb(16, 92, 122), 1.f);
    tri_fill(SHX(x + 7.f * s, 10.f * s), y + 10.f * s,
             SHX(x + 12.f * s, 19.f * s), y + 19.f * s,
             SHX(x + 6.f * s, 17.f * s), y + 17.f * s, rgb(16, 92, 122), 1.f);

    // ---- 机身（细长六边形，三段渐变）
    // 机头锥
    tri_fill(SHX(x, -25.f * s), y - 25.f * s,
             SHX(x - 7.f * s, -6.f * s), y - 6.f * s,
             SHX(x + 7.f * s, -6.f * s), y - 6.f * s, rgb(58, 176, 210), 1.f);
    // 中段
    quadf(SHX(x - 7.f * s, -6.f * s), y - 6.f * s,
          SHX(x - 7.5f * s, 13.f * s), y + 13.f * s,
          SHX(x + 7.5f * s, 13.f * s), y + 13.f * s,
          SHX(x + 7.f * s, -6.f * s), y - 6.f * s, rgb(38, 146, 182), 1.f);
    // 尾段收窄
    quadf(SHX(x - 7.5f * s, 13.f * s), y + 13.f * s,
          SHX(x - 6.f * s, 17.f * s), y + 17.f * s,
          SHX(x + 6.f * s, 17.f * s), y + 17.f * s,
          SHX(x + 7.5f * s, 13.f * s), y + 13.f * s, rgb(24, 106, 138), 1.f);

    // 机身中线亮脊
    line_round(SHX(x, -24.f * s), y - 24.f * s, SHX(x, 15.f * s), y + 15.f * s,
               1.6f * s, rgb(150, 245, 255), 0.72f);

    // 蒙皮分块线
    line_round(SHX(x - 7.f * s, 0.f), y, SHX(x + 7.f * s, 0.f), y,
               0.9f * s, rgb(10, 60, 84), 0.6f);
    line_round(SHX(x - 7.4f * s, 9.f * s), y + 9.f * s, SHX(x + 7.4f * s, 9.f * s), y + 9.f * s,
               0.9f * s, rgb(10, 60, 84), 0.6f);

    // ---- 座舱
    quadf(SHX(x, -15.f * s), y - 15.f * s,
          SHX(x - 3.4f * s, -11.f * s), y - 11.f * s,
          SHX(x, -5.f * s), y - 5.f * s,
          SHX(x + 3.4f * s, -11.f * s), y - 11.f * s, rgb(46, 128, 168), 1.f);
    quadf(SHX(x, -14.f * s), y - 14.f * s,
          SHX(x - 2.1f * s, -11.2f * s), y - 11.2f * s,
          SHX(x, -7.f * s), y - 7.f * s,
          SHX(x + 2.1f * s, -11.2f * s), y - 11.2f * s, rgb(200, 250, 255), 0.92f);

    // ---- 翼尖航行灯（呼吸）
    float lb = 0.45f + 0.55f * (0.5f + 0.5f * sinf(g_t * 5.2f));
    int lx1 = (int)SHX(x - 41.f * s, 9.f * s), ly1 = (int)(y + 9.f * s);
    int lx2 = (int)SHX(x + 41.f * s, 9.f * s), ly2 = (int)(y + 9.f * s);
    blend(lx1, ly1, rgb(255, 92, 70), lb);
    blend(lx1 - 1, ly1, rgb(255, 92, 70), lb * 0.4f);
    blend(lx2, ly2, rgb(120, 255, 150), lb);
    blend(lx2 + 1, ly2, rgb(120, 255, 150), lb * 0.4f);

    // ---- 翼下导弹挂架
    fill_rect((int)SHX(x - 20.f * s, 6.f * s), (int)(y + 6.f * s), (int)(2.2f * s), (int)(7.f * s),
              rgb(200, 226, 240));
    fill_rect((int)SHX(x + 18.f * s, 6.f * s), (int)(y + 6.f * s), (int)(2.2f * s), (int)(7.f * s),
              rgb(200, 226, 240));
    #undef SHX
}

// ------------------------------------------------------------------ 绘制：敌人
static void draw_enemies() {
    for (int i = 0; i < MAXE; i++) {
        En &e = g_en[i];
        if (!e.alive) continue;
        float x = e.x + sx, y = e.y + sy;
        if (y < band_y0 - 56 || y > band_y1 + 56) continue;
        bool fl = e.flash > 0;

        if (e.type == 0) {
            // 侦察机：菱形机体 + 前掠短翼 + 双尾焰，带硬描边
            uint16_t body = fl ? rgb(255, 206, 200) : rgb(188, 46, 58);
            uint16_t lite = fl ? rgb(255, 236, 232) : rgb(255, 136, 100);
            uint16_t edge = rgb(8, 3, 6);
            float jf = 0.86f + 0.14f * sinf(g_t * 46.f + e.t * 9.f);
            // 尾焰
            tri_fill(x - 3.4f, y + 8.f, x + 3.4f, y + 8.f, x, y + 20.f * jf, rgb(255, 146, 54), 0.55f);
            tri_fill(x - 1.6f, y + 8.f, x + 1.6f, y + 8.f, x, y + 14.5f * jf, rgb(255, 246, 206), 0.9f);
            // 描边（放大一圈）
            quadf(x, y - 14.2f, x + 10.2f, y + 1.f, x, y + 11.2f, x - 10.2f, y + 1.f, edge, 0.92f);
            // 机体
            quadf(x, y - 12.f, x + 8.f, y + 1.f, x, y + 9.f, x - 8.f, y + 1.f, body, 1.f);
            // 上表面高光
            quadf(x, y - 10.f, x + 4.2f, y, x, y + 6.f, x - 4.2f, y, lite, 0.92f);
            // 座舱罩
            quadf(x, y - 6.2f, x + 2.2f, y - 1.f, x, y + 2.4f, x - 2.2f, y - 1.f, rgb(140, 244, 255), 0.95f);
            put((int)x, (int)(y - 4.f), rgb(255, 255, 255));
            // 短翼（先描边再填色）
            quadf(x - 8.f, y - 2.6f, x - 19.f, y + 4.4f, x - 18.f, y + 8.f, x - 8.f, y + 4.6f, edge, 0.88f);
            quadf(x + 8.f, y - 2.6f, x + 19.f, y + 4.4f, x + 18.f, y + 8.f, x + 8.f, y + 4.6f, edge, 0.88f);
            quadf(x - 8.f, y - 2.f, x - 17.4f, y + 4.f, x - 16.6f, y + 6.4f, x - 8.f, y + 3.f, body, 1.f);
            quadf(x + 8.f, y - 2.f, x + 17.4f, y + 4.f, x + 16.6f, y + 6.4f, x + 8.f, y + 3.f, body, 1.f);
            put((int)(x - 17.f), (int)(y + 5.f), rgb(255, 226, 140));
            put((int)(x + 17.f), (int)(y + 5.f), rgb(255, 226, 140));
        } else if (e.type == 1) {
            // 战斗机：后掠双翼 + 双发 + 双垂尾，机头朝下
            uint16_t body = fl ? rgb(255, 186, 130) : rgb(198, 88, 24);
            uint16_t dark = fl ? rgb(198, 126, 84) : rgb(110, 40, 10);
            uint16_t edge = rgb(9, 4, 2);
            float jf = 0.88f + 0.12f * sinf(g_t * 52.f + e.t * 7.f);
            // 双引擎焰
            for (int q = -1; q <= 1; q += 2) {
                float ex = x + (float)q * 5.f;
                tri_fill(ex - 3.4f, y - 12.f, ex + 3.4f, y - 12.f, ex, y - 27.f * jf, rgb(255, 140, 48), 0.52f);
                tri_fill(ex - 1.7f, y - 12.f, ex + 1.7f, y - 12.f, ex, y - 20.f * jf, rgb(255, 246, 210), 0.88f);
            }
            // 双翼描边
            quadf(x - 6.f, y - 5.2f, x - 26.f, y - 15.6f, x - 23.4f, y - 8.2f, x - 7.f, y + 3.2f, edge, 0.9f);
            quadf(x + 6.f, y - 5.2f, x + 26.f, y - 15.6f, x + 23.4f, y - 8.2f, x + 7.f, y + 3.2f, edge, 0.9f);
            // 双翼
            quadf(x - 6.f, y - 4.f, x - 24.f, y - 14.f, x - 22.f, y - 8.f, x - 7.f, y + 2.f, dark, 1.f);
            quadf(x + 6.f, y - 4.f, x + 24.f, y - 14.f, x + 22.f, y - 8.f, x + 7.f, y + 2.f, dark, 1.f);
            // 翼面亮条
            quadf(x - 7.4f, y - 3.2f, x - 22.6f, y - 12.8f, x - 21.4f, y - 10.f, x - 7.8f, y + 0.4f, body, 0.95f);
            quadf(x + 7.4f, y - 3.2f, x + 22.6f, y - 12.8f, x + 21.4f, y - 10.f, x + 7.8f, y + 0.4f, body, 0.95f);
            // 垂尾
            quadf(x - 5.f, y - 10.f, x - 11.f, y - 21.f, x - 8.2f, y - 9.f, x - 5.f, y - 9.f, dark, 1.f);
            quadf(x + 5.f, y - 10.f, x + 11.f, y - 21.f, x + 8.2f, y - 9.f, x + 5.f, y - 9.f, dark, 1.f);
            // 机身描边
            quadf(x, y + 18.f, x + 9.2f, y - 2.f, x + 6.8f, y - 14.f, x - 6.8f, y - 14.f, edge, 0.92f);
            // 机身
            quadf(x, y + 16.f, x + 7.f, y - 2.f, x + 5.f, y - 12.f, x - 5.f, y - 12.f, body, 1.f);
            // 中线下阴影
            quadf(x, y + 14.f, x + 2.4f, y - 2.f, x + 1.8f, y - 11.f, x - 1.8f, y - 11.f, dark, 0.85f);
            // 座舱罩
            quadf(x, y + 8.f, x + 3.2f, y - 1.f, x, y - 8.f, x - 3.2f, y - 1.f, rgb(150, 244, 255), 0.95f);
            put((int)x, (int)(y - 4.f), rgb(255, 255, 255));
            // 翼尖灯
            put((int)(x - 23.f), (int)(y - 12.f), rgb(255, 226, 140));
            put((int)(x + 23.f), (int)(y - 12.f), rgb(255, 226, 140));
            if (e.hp < e.maxhp) {
                int w = (int)(30.f * (e.hp / e.maxhp));
                fill_rect((int)(x - 15.f), (int)(y - 24.f), 30, 3, rgb(40, 14, 10));
                fill_rect((int)(x - 15.f), (int)(y - 24.f), w, 3, rgb(255, 132, 80));
                fill_rect((int)(x - 15.f), (int)(y - 24.f), w, 1, rgb(255, 220, 170));
            }
        } else if (e.type == 2) {
            // 炮台：六边形双层装甲 + 脉动核心 + 双炮管
            uint16_t body = fl ? rgb(255, 176, 172) : rgb(126, 22, 34);
            uint16_t lite = fl ? rgb(255, 224, 220) : rgb(236, 78, 64);
            uint16_t edge = rgb(8, 3, 5);
            float pu = 0.5f + 0.5f * sinf(e.t * 4.2f);
            // 外描边（放大 3px）
            quadf(x, y - 27.f, x + 27.f, y - 13.5f, x + 27.f, y + 13.5f, x, y + 27.f, edge, 0.9f);
            quadf(x, y - 27.f, x - 27.f, y - 13.5f, x - 27.f, y + 13.5f, x, y + 27.f, edge, 0.9f);
            // 六边形
            quadf(x, y - 24.f, x + 24.f, y - 12.f, x + 24.f, y + 12.f, x, y + 24.f, body, 1.f);
            quadf(x, y - 24.f, x - 24.f, y - 12.f, x - 24.f, y + 12.f, x, y + 24.f, shade(body, 0.72f), 1.f);
            // 内层装甲
            quadf(x, y - 17.f, x + 17.f, y - 8.f, x + 17.f, y + 8.f, x, y + 17.f, shade(body, 1.30f), 1.f);
            quadf(x, y - 17.f, x - 17.f, y - 8.f, x - 17.f, y + 8.f, x, y + 17.f, shade(body, 0.92f), 1.f);
            // 转角铆钉
            put((int)(x - 22.f), (int)(y - 11.f), rgb(255, 190, 176));
            put((int)(x + 22.f), (int)(y - 11.f), rgb(255, 190, 176));
            put((int)(x - 22.f), (int)(y + 11.f), rgb(255, 190, 176));
            put((int)(x + 22.f), (int)(y + 11.f), rgb(255, 190, 176));
            // 炮管（带炮口环）
            fill_rect((int)(x - 13.f), (int)(y + 11.f), 6, 13, rgb(58, 16, 20));
            fill_rect((int)(x + 7.f), (int)(y + 11.f), 6, 13, rgb(58, 16, 20));
            fill_rect((int)(x - 12.f), (int)(y + 12.f), 2, 11, rgb(140, 62, 66));
            fill_rect((int)(x + 8.f), (int)(y + 12.f), 2, 11, rgb(140, 62, 66));
            fill_rect((int)(x - 13.f), (int)(y + 22.f), 6, 2, rgb(255, 168, 96));
            fill_rect((int)(x + 7.f), (int)(y + 22.f), 6, 2, rgb(255, 168, 96));
            // 核心
            circle(x, y - 2.f, 9.f + pu * 1.8f, lite, 0.26f);
            circle(x, y - 2.f, 5.6f, lite, 0.92f);
            circle(x, y - 2.f, 2.6f, rgb(255, 252, 232), 1.f);
            if (e.hp < e.maxhp) {
                int w = (int)(46.f * (e.hp / e.maxhp));
                fill_rect((int)(x - 23.f), (int)(y - 32.f), 46, 3, rgb(40, 10, 12));
                fill_rect((int)(x - 23.f), (int)(y - 32.f), w, 3, rgb(255, 120, 70));
            }
        } else if (e.type == 4) {
            // 冲锋机：沿速度方向的箭形穿刺体，尾焰在后
            float an = atan2f(e.vy, e.vx);
            float ca = cosf(an), sa = sinf(an);
            uint16_t body = fl ? rgb(255, 228, 212) : rgb(232, 96, 34);
            uint16_t lite = fl ? rgb(255, 250, 246) : rgb(255, 196, 140);
            uint16_t edge = rgb(10, 4, 2);
            float jf = 0.82f + 0.18f * sinf(g_t * 72.f + e.t * 11.f);
            // 尾焰
            circle(x - ca * 11.f, y - sa * 11.f, 8.f * jf, rgb(255, 132, 44), 0.34f);
            circle(x - ca * 11.f, y - sa * 11.f, 4.f * jf, rgb(255, 248, 216), 0.88f);
            for (int k = 1; k <= 4; k++)
                blend((int)(x - ca * (8.f + (float)k * 4.f)), (int)(y - sa * (8.f + (float)k * 4.f)),
                      rgb(255, 146, 60), 0.26f - (float)k * 0.05f);
            // 描边 + 机体
            quadf(x + ca * 17.f, y + sa * 17.f,
                  x + cosf(an + 2.35f) * 12.f, y + sinf(an + 2.35f) * 12.f,
                  x - ca * 9.f, y - sa * 9.f,
                  x + cosf(an - 2.35f) * 12.f, y + sinf(an - 2.35f) * 12.f, edge, 0.95f);
            quadf(x + ca * 14.5f, y + sa * 14.5f,
                  x + cosf(an + 2.35f) * 9.2f, y + sinf(an + 2.35f) * 9.2f,
                  x - ca * 7.f, y - sa * 7.f,
                  x + cosf(an - 2.35f) * 9.2f, y + sinf(an - 2.35f) * 9.2f, body, 1.f);
            // 中脊高光
            quadf(x + ca * 12.f, y + sa * 12.f, x + ca * 2.f, y + sa * 2.f,
                  x - ca * 5.f, y - sa * 5.f, x + ca * 3.f, y + sa * 3.f, lite, 0.8f);
            circle(x, y, 2.6f, rgb(255, 244, 190), 0.95f);
        } else if (e.type == 5) {
            // 重装护卫：宽厚装甲舰，双炮塔 + 脉动核心
            uint16_t body = fl ? rgb(240, 226, 255) : rgb(78, 64, 124);
            uint16_t lite = fl ? rgb(255, 252, 255) : rgb(154, 132, 226);
            uint16_t edge = rgb(6, 4, 12);
            float jf = 0.88f + 0.12f * sinf(g_t * 32.f + e.t * 5.f);
            // 双尾焰
            for (int q = -1; q <= 1; q += 2) {
                float ex = x + (float)q * 23.f;
                tri_fill(ex - 6.f, y - 14.f, ex + 6.f, y - 14.f, ex, y - 34.f * jf,
                         rgb(148, 118, 255), 0.42f);
                tri_fill(ex - 2.8f, y - 14.f, ex + 2.8f, y - 14.f, ex, y - 25.f * jf,
                         rgb(238, 230, 255), 0.82f);
            }
            // 舰体描边 + 主体
            quadf(x, y + 27.f, x + 33.f, y + 5.f, x + 28.f, y - 15.f, x - 28.f, y - 15.f, edge, 0.92f);
            quadf(x, y + 25.f, x + 30.f, y + 4.f, x + 26.f, y - 13.f, x - 26.f, y - 13.f, body, 1.f);
            // 上层装甲
            quadf(x, y + 16.f, x + 19.f, y + 2.f, x + 16.f, y - 10.f, x - 16.f, y - 10.f, lite, 0.42f);
            quadf(x, y + 12.f, x + 10.f, y, x + 8.f, y - 8.f, x - 8.f, y - 8.f, shade(lite, 1.25f), 0.35f);
            // 双炮塔
            for (int q = -1; q <= 1; q += 2) {
                float tx = x + (float)q * 16.f;
                circle(tx, y + 5.f, 7.f, shade(body, 0.7f), 0.95f);
                circle(tx, y + 5.f, 5.2f, lite, 0.9f);
                circle(tx, y + 5.f, 2.6f, rgb(255, 252, 255), 0.95f);
                fill_rect((int)(tx - 1.4f), (int)(y + 9.f), 3, 8, rgb(46, 34, 78));
            }
            // 核心
            circle(x, y - 2.f, 6.f + 1.8f * sinf(e.t * 5.f), rgb(196, 168, 255), 0.55f);
            circle(x, y - 2.f, 2.8f, rgb(255, 252, 255), 0.9f);
            if (e.hp < e.maxhp) {
                int w = (int)(58.f * (e.hp / e.maxhp));
                fill_rect((int)(x - 29.f), (int)(y - 33.f), 58, 3, rgb(20, 14, 34));
                fill_rect((int)(x - 29.f), (int)(y - 33.f), w, 3, rgb(166, 136, 255));
            }
        } else {
            // ---------------- BOSS：「赤霄」无畏舰（舰首朝下，尾部三喷口）
            float pu = 0.5f + 0.5f * sinf(e.t * 3.2f);
            float jf = 0.86f + 0.14f * sinf(g_t * 36.f);
            auto FB = [&](uint16_t c) -> uint16_t {
                return fl ? mix(c, rgb(255, 244, 236), 0.34f) : c;
            };
            uint16_t edge  = rgb(3, 2, 6);
            uint16_t dk0   = FB(rgb(28, 8, 14));
            uint16_t dk1   = FB(rgb(62, 16, 24));
            uint16_t mid   = FB(rgb(104, 26, 34));
            uint16_t lit   = FB(rgb(152, 48, 54));
            uint16_t hlt   = FB(rgb(226, 132, 118));
            uint16_t rimO  = rgb(255, 122, 58);
            uint16_t cyan  = rgb(120, 236, 255);
            uint16_t gold  = rgb(255, 200, 110);
            uint16_t corec = rgb(255, 150, 232);

            // 尾焰（三组，向上喷射）
            for (int q = -1; q <= 1; q++) {
                float ex = x + (float)q * 26.f;
                float len = (16.f + pu * 7.f) * jf;
                circle(ex, y - 62.f, 15.f + pu * 3.f, rgb(255, 120, 40), 0.14f);
                circle(ex, y - 62.f, 9.f, rgb(255, 158, 66), 0.30f);
                tri_fill(ex - 7.5f, y - 62.f, ex + 7.5f, y - 62.f, ex, y - 62.f - len,
                         rgb(255, 226, 170), 0.55f);
                tri_fill(ex - 4.f, y - 62.f, ex + 4.f, y - 62.f, ex, y - 62.f - len * 0.55f,
                         rgb(255, 252, 236), 0.85f);
            }
            // 引擎喷口
            for (int q = -1; q <= 1; q++) {
                float ex = x + (float)q * 24.f;
                fill_rect((int)(ex - 9.f), (int)(y - 64.f), 18, 8, rgb(14, 10, 18));
                fill_rect((int)(ex - 6.f), (int)(y - 63.f), 12, 4, rgb(255, 150, 56));
                fill_rect((int)(ex - 4.f), (int)(y - 63.f), 8, 2, rgb(255, 246, 220));
            }

            // ---- 黑色剪影（外扩一圈，让舰体从背景里立起来）
            for (int q = -1; q <= 1; q += 2) {
                quadf(x + (float)q * 28.f, y - 38.f, x + (float)q * 90.f, y - 4.f,
                      x + (float)q * 82.f, y + 24.f, x + (float)q * 28.f, y + 8.f, edge, 1.f);
                quadf(x + (float)q * 28.f, y + 6.f, x + (float)q * 78.f, y + 40.f,
                      x + (float)q * 70.f, y + 60.f, x + (float)q * 28.f, y + 36.f, edge, 1.f);
            }
            quadf(x - 37.f, y - 61.f, x + 37.f, y - 61.f, x + 32.f, y + 32.f, x - 32.f, y + 32.f, edge, 1.f);
            tri_fill(x - 23.f, y + 46.f, x + 23.f, y + 46.f, x, y + 87.f, edge, 1.f);

            // ---- 后掠主翼
            for (int q = -1; q <= 1; q += 2) {
                quadf(x + (float)q * 30.f, y - 35.f, x + (float)q * 87.f, y - 3.f,
                      x + (float)q * 79.f, y + 22.f, x + (float)q * 30.f, y + 7.f, dk1, 1.f);
                // 翼面上表面
                quadf(x + (float)q * 31.f, y - 32.f, x + (float)q * 85.f, y - 2.f,
                      x + (float)q * 82.f, y + 5.f, x + (float)q * 31.f, y - 16.f, lit, 0.92f);
                // 翼面分缝 + 下缘阴影
                line_round(x + (float)q * 38.f, y - 25.f, x + (float)q * 79.f, y - 2.f, 1.f, dk0, 0.8f);
                line_round(x + (float)q * 31.f, y + 6.f, x + (float)q * 78.f, y + 21.f, 1.4f, dk0, 0.85f);
                line_round(x + (float)q * 31.f, y - 15.f, x + (float)q * 84.f, y - 1.f, 1.f, hlt, 0.30f);
                // 翼缘亮边（提高剪影可读性）
                line_round(x + (float)q * 30.f, y - 35.f, x + (float)q * 87.f, y - 3.f, 1.6f, cyan, 0.30f);
                line_round(x + (float)q * 87.f, y - 3.f, x + (float)q * 79.f, y + 22.f, 1.6f, cyan, 0.30f);
                // 翼尖灯
                float lk = 0.5f + 0.5f * sinf(g_t * 7.f + (float)q * 1.6f);
                circle(x + (float)q * 83.f, y + 8.f, 3.4f, rimO, 0.30f + 0.42f * lk);
                put((int)(x + (float)q * 83.f), (int)(y + 8.f),
                    lk > 0.5f ? rgb(255, 242, 214) : rgb(206, 74, 42));
                // 翼根铆钉排
                for (int k = 0; k < 3; k++)
                    put((int)(x + (float)q * (38.f + (float)k * 7.f)), (int)(y + 2.f + (float)k * 3.f), hlt);
            }

            // ---- 前掠小翼（靠近舰首）
            for (int q = -1; q <= 1; q += 2) {
                quadf(x + (float)q * 30.f, y + 8.f, x + (float)q * 75.f, y + 41.f,
                      x + (float)q * 67.f, y + 57.f, x + (float)q * 30.f, y + 34.f, dk1, 1.f);
                line_round(x + (float)q * 31.f, y + 9.f, x + (float)q * 74.f, y + 42.f, 1.2f, mid, 0.85f);
                line_round(x + (float)q * 31.f, y + 33.f, x + (float)q * 66.f, y + 56.f, 1.f, mid, 0.5f);
                // 小翼上的橙色条
                line_round(x + (float)q * 52.f, y + 30.f, x + (float)q * 66.f, y + 42.f, 1.f, rimO, 0.40f);
                put((int)(x + (float)q * 72.f), (int)(y + 46.f), rgb(255, 210, 150));
            }

            // ---- 机身
            quadf(x - 33.f, y - 58.f, x + 33.f, y - 58.f, x + 22.f, y + 46.f, x - 22.f, y + 46.f, mid, 1.f);
            // 顶面亮层
            quadf(x - 29.f, y - 56.f, x + 29.f, y - 56.f, x + 17.f, y + 26.f, x - 17.f, y + 26.f, lit, 1.f);
            // 中线脊
            quadf(x - 4.5f, y - 56.f, x + 4.5f, y - 56.f, x + 3.f, y + 30.f, x - 3.f, y + 30.f, hlt, 0.22f);
            line_round(x, y - 54.f, x, y + 40.f, 1.2f, hlt, 0.28f);
            // 机身侧沿
            line_round(x - 33.f, y - 58.f, x - 22.f, y + 46.f, 1.4f, hlt, 0.34f);
            line_round(x + 33.f, y - 58.f, x + 22.f, y + 46.f, 1.4f, hlt, 0.34f);
            // 装甲横缝（5 道，越靠舰首越窄）
            for (int k = 0; k < 5; k++) {
                float yy = y - 40.f + (float)k * 18.f;
                float hw = 30.f - (float)k * 1.7f;
                line_round(x - hw, yy, x + hw, yy, 1.f, dk0, 0.85f);
                line_round(x - hw + 1.5f, yy + 1.5f, x + hw - 1.5f, yy + 1.5f, 1.f, hlt, 0.32f);
            }
            // 舷灯排
            for (int k = -2; k <= 2; k++) {
                if (k == 0) continue;
                put((int)(x + (float)k * 7.f), (int)(y + 34.f), cyan);
                put((int)(x + (float)k * 7.f), (int)(y + 38.f), shade(cyan, 0.4f));
            }

            // ---- 舰首（朝下尖楔 + 橙色刃边）
            tri_fill(x - 22.f, y + 44.f, x + 22.f, y + 44.f, x, y + 84.f, lit, 1.f);
            tri_fill(x - 13.f, y + 46.f, x + 13.f, y + 46.f, x, y + 68.f, mid, 0.75f);
            line_round(x - 22.f, y + 44.f, x, y + 84.f, 1.6f, rimO, 0.72f);
            line_round(x + 22.f, y + 44.f, x, y + 84.f, 1.6f, rimO, 0.72f);
            put((int)x, (int)(y + 82.f), rgb(255, 238, 204));

            // ---- 舰桥（中后段凸起 + 玻璃舷窗）
            quadf(x - 16.f, y - 24.f, x + 16.f, y - 24.f, x + 11.f, y - 48.f, x - 11.f, y - 48.f,
                  shade(lit, 0.92f), 1.f);
            line_round(x - 16.f, y - 24.f, x + 16.f, y - 24.f, 1.4f, shade(rimO, 0.8f), 0.65f);
            quadf(x - 12.f, y - 46.f, x + 12.f, y - 46.f, x + 8.5f, y - 31.f, x - 8.5f, y - 31.f,
                  rgb(20, 44, 60), 0.78f);
            for (int k = -1; k <= 1; k++) put((int)(x + (float)k * 4.5f), (int)(y - 38.f), gold);
            line_round(x - 11.f, y - 48.f, x + 11.f, y - 48.f, 1.6f, rimO, 0.82f);
            line_round(x - 16.f, y - 24.f, x - 11.f, y - 48.f, 1.1f, hlt, 0.42f);
            line_round(x + 16.f, y - 24.f, x + 11.f, y - 48.f, 1.1f, hlt, 0.42f);
            // 舰桥侧天线
            for (int q = -1; q <= 1; q += 2) {
                line_round(x + (float)q * 12.f, y - 30.f, x + (float)q * 17.f, y - 52.f, 1.1f, mid, 0.9f);
                put((int)(x + (float)q * 17.f), (int)(y - 53.f), rgb(255, 96, 72));
            }

            // ---- 炮塔（中轴 1 + 两翼各 1，双管朝下）
            {
                float tx[3] = { x, x - 56.f, x + 56.f };
                float ty[3] = { y + 24.f, y + 2.f, y + 2.f };
                float tr[3] = { 10.f, 8.f, 8.f };
                for (int k = 0; k < 3; k++) {
                    circle(tx[k], ty[k], tr[k] + 1.6f, edge, 1.f);
                    circle(tx[k], ty[k], tr[k], dk1, 1.f);
                    circle(tx[k], ty[k], tr[k] * 0.62f, mid, 1.f);
                    circle(tx[k], ty[k], tr[k] * 0.28f, hlt, 0.85f);
                    fill_rect((int)(tx[k] - 4.f), (int)(ty[k] + tr[k] - 1.f), 2, 12, rgb(9, 7, 12));
                    fill_rect((int)(tx[k] + 2.f), (int)(ty[k] + tr[k] - 1.f), 2, 12, rgb(9, 7, 12));
                    put((int)(tx[k] - 3.f), (int)(ty[k] + tr[k] + 11.f), rimO);
                    put((int)(tx[k] + 3.f), (int)(ty[k] + tr[k] + 11.f), rimO);
                }
            }

            // ---- 核心反应堆
            circle(x, y + 12.f, 30.f + pu * 7.f, corec, 0.09f);
            circle(x, y + 12.f, 22.f + pu * 5.f, corec, 0.14f);
            circle(x, y + 12.f, 15.f, rgb(176, 84, 236), 0.24f);
            circle(x, y + 12.f, 10.5f, rgb(238, 158, 252), 0.60f);
            circle(x, y + 12.f, 5.5f, rgb(255, 232, 252), 0.94f);
            circle(x, y + 12.f, 2.4f, rgb(255, 255, 255), 1.f);
            // 装甲锁环（六段，随转塔方向微动）
            for (int k = 0; k < 6; k++) {
                float a0 = (float)k * 1.0472f + e.t * 0.35f;
                float a1 = a0 + 0.72f;
                line_round(x + cosf(a0) * 27.f, y + 12.f + sinf(a0) * 27.f,
                           x + cosf(a1) * 27.f, y + 12.f + sinf(a1) * 27.f, 2.2f, dk1, 0.92f);
                line_round(x + cosf(a0) * 25.f, y + 12.f + sinf(a0) * 25.f,
                           x + cosf(a1) * 25.f, y + 12.f + sinf(a1) * 25.f, 1.f, rimO, 0.55f);
                put((int)(x + cosf(a0) * 29.f), (int)(y + 12.f + sinf(a0) * 29.f), gold);
            }
            for (int k = 0; k < 10; k++) {
                float an = (float)k * 0.6283f + e.t * 0.8f;
                put((int)(x + cosf(an) * 17.f), (int)(y + 12.f + sinf(an) * 17.f), gold);
            }
        }
    }
}

static void draw_boss_bar() {
    if (!boss_alive) return;
    float k = 0.f;
    for (int i = 0; i < MAXE; i++) if (g_en[i].alive && g_en[i].type == 3) k = g_en[i].hp / g_en[i].maxhp;
    if (k < 0.f) k = 0.f;
    if (k > 1.f) k = 1.f;
    // 分段血条（12 段）—— 紧贴顶部信息条下沿，全宽，不再左右缩进
    int byy = 24;
    fill_rect(0, byy - 3, W, 16, rgb(10, 3, 6));
    int seg = 12, sw = (W - 16) / seg;
    for (int i = 0; i < seg; i++) {
        int x = 8 + i * sw;
        fill_rect(x, byy, sw - 3, 9, rgb(30, 6, 12));
        float f = (k * seg - i);
        if (f > 1.f) f = 1.f;
        if (f > 0.f) {
            fill_rect(x, byy, (int)((sw - 3) * f), 9, rgb(255, 82, 62));
            fill_rect(x, byy, (int)((sw - 3) * f), 3, rgb(255, 196, 176));
        }
    }
}

// ------------------------------------------------------------------ 绘制：弹幕
static void draw_pbullets() {
    for (int i = 0; i < MAXB; i++) {
        Bul &b = g_b[i];
        if (!b.alive) continue;
        float x = b.x + sx, y = b.y + sy;
        if (y < band_y0 - 12 || y > band_y1 + 12) continue;
        int ix = (int)x, iy = (int)y;
        if (b.kind == 2) {
            // 等离子：紫罗兰外晕 → 蓝紫中层 → 亮核 → 白点 + 尾迹 + 电弧
            int lv = b.lv < 1 ? 1 : b.lv;
            float pu = 0.90f + 0.10f * sinf(g_t * 44.f + b.x * 0.12f);
            float rr = (9.0f + (float)lv * 1.15f) * pu;
            circle(x, y, rr, rgb(92, 52, 208), 0.13f);
            circle(x, y, rr * 0.74f, rgb(122, 74, 242), 0.26f);
            circle(x, y, rr * 0.48f, rgb(164, 116, 255), 0.52f);
            circle(x, y, rr * 0.23f, rgb(226, 206, 255), 0.80f);
            put(ix, iy, rgb(255, 255, 255));
            if (lv >= 6) {
                float sp2 = g_t * 6.5f + b.x * 0.05f;
                for (int k = 0; k < 3; k++) {
                    float an2 = sp2 + (float)k * 2.094f;
                    circle(x + cosf(an2) * rr * 0.95f, y + sinf(an2) * rr * 0.95f,
                           2.0f + (float)lv * 0.16f, rgb(228, 204, 255), 0.55f);
                }
            }
            if (lv >= 8) {
                // 满级：双层反向光环 + 外层紫晕
                float sp3 = g_t * 3.4f;
                for (int k = 0; k < 4; k++) {
                    float an3 = sp3 + (float)k * 1.5708f;
                    float an4 = -sp3 * 1.4f + (float)k * 1.5708f + 0.8f;
                    circle(x + cosf(an3) * rr * 1.16f, y + sinf(an3) * rr * 1.16f,
                           2.6f, rgb(255, 250, 255), 0.70f);
                    blend((int)(x + cosf(an4) * rr * 1.55f),
                          (int)(y + sinf(an4) * rr * 1.55f), rgb(160, 118, 255), 0.45f);
                }
                circle(x, y, rr * 1.62f, rgb(120, 80, 240), 0.10f);
            }
            for (int k = 1; k <= 5; k++) {
                float t = 1.f - (float)k / 6.f;
                blend(ix, iy + 8 + k * 4, rgb(132, 88, 246), 0.26f * t);
                if (k < 3) {
                    blend(ix - 1, iy + 8 + k * 4, rgb(96, 56, 210), 0.14f * t);
                    blend(ix + 1, iy + 8 + k * 4, rgb(96, 56, 210), 0.14f * t);
                }
            }
            // 电弧
            float ph = g_t * 30.f + b.x * 0.2f;
            for (int k = 0; k < 3; k++) {
                int ex = ix + (int)(sinf(ph + (float)k * 2.1f) * (4.f + (float)k * 3.f));
                blend(ex, iy - 2 + k, rgb(210, 180, 255), 0.55f - (float)k * 0.12f);
                blend(ex, iy - 1 + k, rgb(150, 110, 255), 0.35f);
            }
        } else if (b.kind == 3) {
            // 散射弹：短粗菱形，橙金，带火星拖尾
            int lv = b.lv < 1 ? 1 : b.lv;
            float sc = 0.76f + (float)lv * 0.058f;          // 0.82 -> 1.22
            int hw = b.dmg >= 2 ? 1 : 0;
            circle(x, y, (5.0f + (float)hw) * sc, rgb(255, 140, 60), 0.16f);
            quadf(x, y - 7.f * sc, x + 3.4f * sc, y, x, y + 5.f * sc, x - 3.4f * sc, y,
                  rgb(255, 210, 150), 0.95f);
            quadf(x, y - 3.6f * sc, x + 1.5f * sc, y, x, y + 2.4f * sc, x - 1.5f * sc, y,
                  rgb(255, 255, 236), 0.95f);
            int tl = 4 + lv / 3;
            for (int k = 0; k < tl; k++)
                blend(ix, iy + 6 + k, rgb(255, 150, 70), 0.20f - (float)k * 0.032f);
            if (lv >= 6) {
                blend(ix - 2, iy + 7, rgb(255, 196, 120), 0.30f);
                blend(ix + 2, iy + 7, rgb(255, 196, 120), 0.30f);
            }
            if (lv >= 8) {
                // 满级：两侧甩出金刃 + 尾端金芒
                for (int k = -1; k <= 1; k += 2) {
                    float ox2 = (float)k * 7.5f * sc;
                    quadf(x + ox2, y - 4.5f * sc, x + ox2 + 2.4f * sc, y,
                          x + ox2, y + 3.4f * sc, x + ox2 - 2.4f * sc, y,
                          rgb(255, 234, 172), 0.70f);
                }
                blend(ix, iy + 8 + tl, rgb(255, 242, 196), 0.42f);
                blend(ix - 1, iy + 11 + tl, rgb(255, 190, 92), 0.24f);
                blend(ix + 1, iy + 11 + tl, rgb(255, 190, 92), 0.24f);
            }
        } else if (b.kind == 4) {
            // 追踪弹：青绿小箭头 + 光尾
            int lv = b.lv < 1 ? 1 : b.lv;
            float sz = 6.2f + (float)lv * 0.52f;            // 6.7 -> 10.4
            float an = atan2f(b.vy, b.vx);
            float ca = cosf(an), sa = sinf(an);
            circle(x, y, sz * 0.95f, rgb(60, 220, 170), 0.15f);
            tri_fill(x + ca * sz, y + sa * sz,
                     x - sa * sz * 0.46f - ca * sz * 0.28f, y + ca * sz * 0.46f - sa * sz * 0.28f,
                     x + sa * sz * 0.46f - ca * sz * 0.28f, y - ca * sz * 0.46f - sa * sz * 0.28f,
                     rgb(180, 255, 224), 0.95f);
            put((int)x, (int)y, rgb(255, 255, 255));
            int tl = 5 + lv / 2;
            for (int k = 1; k <= tl; k++)
                blend((int)(x - ca * (float)k * 3.f), (int)(y - sa * (float)k * 3.f),
                      rgb(90, 240, 200), 0.22f - (float)k * (0.16f / (float)tl));
            if (lv >= 8) {
                // 满级：双螺旋光带 + 头部大光晕
                float ph2 = g_t * 30.f + b.y * 0.10f;
                for (int k = 1; k <= 5; k++) {
                    float o = sinf(ph2 + (float)k * 1.05f) * (2.f + (float)k * 0.85f);
                    blend((int)(x - ca * (float)k * 5.f - sa * o),
                          (int)(y - sa * (float)k * 5.f + ca * o),
                          rgb(160, 255, 226), 0.36f - (float)k * 0.05f);
                }
                circle(x, y, sz * 1.5f, rgb(70, 240, 190), 0.10f);
            }
        } else {
            // 机炮：光梭（白芯 + 彩色外晕 + 拖尾），等级越高越粗越亮
            int lv = b.lv < 1 ? 1 : b.lv;
            int hw = lv <= 2 ? 0 : (lv <= 5 ? 1 : 2);
            // 外发光
            for (int dy = -8; dy <= 9; dy++) {
                float t = (float)(dy + 8) / 17.f;
                float e = 1.f - fabsf(t - 0.45f) * 1.7f;
                if (e <= 0.05f) continue;
                blend(ix - 1 - hw, iy + dy, b.c, 0.17f * e);
                blend(ix + 1 + hw, iy + dy, b.c, 0.17f * e);
            }
            // 弹体
            for (int dy = -6; dy <= 8; dy++) {
                float t = (float)(dy + 6) / 14.f;
                float e = 1.f - fabsf(t - 0.44f) * 1.85f;
                if (e < 0.06f) continue;
                blend(ix, iy + dy, mix(b.c, rgb(255, 255, 255), e * 0.94f), 0.98f);
                if (hw >= 1) {
                    uint16_t side = mix(b.c, rgb(255, 255, 255), e * 0.42f);
                    blend(ix - 1, iy + dy, side, 0.80f * e + 0.16f);
                    blend(ix + 1, iy + dy, side, 0.80f * e + 0.16f);
                }
                if (hw >= 2) {
                    blend(ix - 2, iy + dy, b.c, 0.46f * e + 0.10f);
                    blend(ix + 2, iy + dy, b.c, 0.46f * e + 0.10f);
                }
            }
            // 拖尾：等级越高越长
            int tl = 6 + lv / 2;
            for (int k = 0; k < tl; k++)
                blend(ix, iy + 10 + k, b.c, 0.22f - (float)k * (0.20f / (float)tl));
            // 高级别两侧迸出火星
            if (lv >= 6) {
                float ph = g_t * 62.f + b.y * 0.11f;
                blend(ix - 2 - hw, iy + 3 + (int)(sinf(ph) * 2.f), rgb(255, 246, 200), 0.50f);
                blend(ix + 2 + hw, iy + 3 + (int)(cosf(ph) * 2.f), rgb(255, 246, 200), 0.50f);
            }
            if (lv >= 8) {
                // 满级：两侧交叉刃 + 十字星芒
                float ph2 = g_t * 44.f + b.y * 0.09f;
                for (int q = -1; q <= 1; q += 2) {
                    blend(ix + q * 4, iy + 1, rgb(255, 252, 200), 0.66f);
                    blend(ix + q * 5, iy - 1, rgb(255, 238, 150), 0.44f);
                    blend(ix + q * 3, iy + 4 + (int)(sinf(ph2 + (float)q) * 2.f),
                          rgb(255, 214, 120), 0.34f);
                }
                blend(ix, iy + 10 + tl, b.c, 0.18f);
                blend(ix - 1, iy + 12 + tl, b.c, 0.10f);
            }
        }
    }
}

static void draw_missiles() {
    for (int i = 0; i < MAXM; i++) {
        Mis &m = g_m[i];
        if (!m.alive) continue;
        float x = m.x + sx, y = m.y + sy;
        if (y < band_y0 - 16 || y > band_y1 + 16) continue;
        float an = atan2f(m.vy, m.vx);
        float ca = cosf(an), sa = sinf(an);
        // 尾焰
        float tl = 12.f + 4.f * sinf(g_t * 60.f);
        tri_fill(x - ca * 3.f, y - sa * 3.f,
                 x + ca * 3.f, y + sa * 3.f,
                 x - ca * tl, y - sa * tl, rgb(255, 190, 90), 0.8f);
        tri_fill(x - ca * 1.6f, y - sa * 1.6f,
                 x + ca * 1.6f, y + sa * 1.6f,
                 x - ca * tl * 0.55f, y - sa * tl * 0.55f, rgb(255, 252, 220), 0.9f);
        // 弹体
        quadf(x + ca * 7.f, y + sa * 7.f,
              x - sa * 2.6f + ca * 2.f, y + ca * 2.6f + sa * 2.f,
              x - ca * 5.f, y - sa * 5.f,
              x + sa * 2.6f + ca * 2.f, y - ca * 2.6f + sa * 2.f,
              m.homing ? rgb(240, 236, 255) : rgb(226, 232, 240), 1.f);
        blend((int)x, (int)y, rgb(255, 255, 255), 0.9f);
    }
}

static void draw_ebullets() {
    for (int i = 0; i < MAXEB; i++) {
        EB &b = g_eb[i];
        if (!b.alive) continue;
        float x = b.x + sx, y = b.y + sy;
        if (y < band_y0 - 14 || y > band_y1 + 14) continue;
        if (b.kind == 0) {
            circle(x, y, 6.0f, rgb(255, 86, 56), 0.24f);
            circle(x, y, 3.6f, rgb(255, 140, 90), 0.88f);
            blend((int)x, (int)y, rgb(255, 248, 226), 1.f);
        } else {
            // 敌方能量弹：拉长菱形（朝向即旋转角）+ 亮芯 + 光晕
            float an = b.spin;
            float ca = cosf(an), sa = sinf(an);
            circle(x, y, 7.5f, rgb(255, 140, 50), 0.12f);
            quadf(x + ca * 9.f, y + sa * 9.f,
                  x - sa * 4.6f, y + ca * 4.6f,
                  x - ca * 9.f, y - sa * 9.f,
                  x + sa * 4.6f, y - ca * 4.6f,
                  rgb(255, 140, 56), 0.95f);
            quadf(x + ca * 5.f, y + sa * 5.f,
                  x - sa * 2.2f, y + ca * 2.2f,
                  x - ca * 5.f, y - sa * 5.f,
                  x + sa * 2.2f, y - ca * 2.2f,
                  rgb(255, 236, 190), 0.95f);
            put((int)x, (int)y, rgb(255, 255, 255));
        }
    }
}

// ------------------------------------------------------------------ 绘制：激光
static void draw_laser() {
    if (lvw[WT_LASER] <= 0 || g_state != ST_PLAY) return;
    const int wlvl = lvw[WT_LASER];
    int y0 = band_y0;
    int y1 = (int)(py - 18.f);
    if (y1 > band_y1) y1 = band_y1;
    if (y1 <= y0) return;

    float bw = 3.5f + (float)wlvl * 2.1f;
    float jit = 0.8f + 0.5f * sinf(g_t * 44.f);
    float bxp = px + sx;
    float lt = (float)(wlvl - 1) * 0.1429f;                 // 0..1
    uint16_t core = rgb(255, 255, 250);
    uint16_t mid = mix(rgb(92, 196, 246), rgb(198, 228, 255), lt);
    uint16_t glow = mix(rgb(26, 100, 164), rgb(114, 166, 255), lt);

    for (int yy = y0; yy < y1; yy++) {
        // 沿束上升的流动亮带（整数运算，不加三角函数开销）
        int ti = (yy * 5 - (int)(g_t * 260.f)) & 63;
        float boost = (ti < 8) ? (1.f - (float)ti * 0.125f) : 0.f;
        float jitter = (float)((yy * 13) & 7) * 0.16f - 0.56f;
        float bx2 = bxp + jitter;
        float half = bw * 0.5f;
        // 外晕 → 中层 → 内层 → 白芯
        hspan_aa(bx2 - half * 2.8f, bx2 + half * 2.8f, yy, glow, 0.13f + boost * 0.10f);
        hspan_aa(bx2 - half * 1.6f, bx2 + half * 1.6f, yy, mid, 0.31f + boost * 0.22f);
        hspan_aa(bx2 - half, bx2 + half, yy, mid, 0.60f + boost * 0.28f);
        hspan_aa(bx2 - half * 0.42f, bx2 + half * 0.42f, yy, core, (0.90f + boost * 0.10f) * jit);
    }
    // 侧束（更细，带自己的白芯，形成主/副层次）
    if (wlvl >= 5) {
        float sw2 = bw * 0.22f;
        for (int yy = y0; yy < y1; yy++) {
            float sj = (float)((yy * 11) & 3) * 0.3f - 0.45f;
            hspan_aa(bxp - 34.f - sw2 * 1.8f + sj, bxp - 34.f + sw2 * 1.8f + sj, yy, glow, 0.16f);
            hspan_aa(bxp - 34.f - sw2 + sj, bxp - 34.f + sw2 + sj, yy, mid, 0.52f);
            hspan_aa(bxp - 34.f - sw2 * 0.4f + sj, bxp - 34.f + sw2 * 0.4f + sj, yy, core, 0.60f);
            hspan_aa(bxp + 34.f - sw2 * 1.8f + sj, bxp + 34.f + sw2 * 1.8f + sj, yy, glow, 0.16f);
            hspan_aa(bxp + 34.f - sw2 + sj, bxp + 34.f + sw2 + sj, yy, mid, 0.52f);
            hspan_aa(bxp + 34.f - sw2 * 0.4f + sj, bxp + 34.f + sw2 * 0.4f + sj, yy, core, 0.60f);
        }
    }
    // 顶端能量沸腾（光束打在屏幕边缘）
    if (y0 <= band_y0 + 2) {
        circle(bxp, band_y0 + 4.f, bw * 1.1f + 5.f, mid, 0.20f);
        circle(bxp, band_y0 + 3.f, bw * 0.6f + 2.f, core, 0.55f * jit);
    }
    // 满级：三条螺旋缠绕束（能量被约束在主束上）
    if (wlvl >= 8) {
        float amp = bw * 1.30f;
        for (int k = 0; k < 3; k++) {
            float ph0 = (float)k * 2.094f;
            for (int yy = y0; yy < y1; yy += 3) {
                float s1 = sinf((float)yy * 0.070f + g_t * 10.f + ph0);
                float cx2 = bxp + s1 * amp;
                float aa2 = 0.50f * (0.45f + 0.55f * fabsf(s1));
                hspan_aa(cx2 - 2.6f, cx2 + 2.6f, yy, mid, aa2 * 0.42f);
                hspan_aa(cx2 - 1.1f, cx2 + 1.1f, yy, core, aa2);
            }
        }
        // 端点脉冲环
        circle(bxp, py - 18.f, bw * 1.5f + 5.f + 3.f * sinf(g_t * 14.f), mid, 0.18f);
    }
    // 枪口光团
    circle(bxp, py - 18.f, bw * 0.9f + 4.f, mid, 0.30f);
    circle(bxp, py - 18.f, bw * 0.5f + 2.f, core, 0.85f);
}

// ------------------------------------------------------------------ 绘制：电弧
static void draw_arcs() {
    for (int i = 0; i < MAXARC; i++) {
        Arc &a = g_arc[i];
        if (!a.alive) continue;
        float x0 = a.x0 + sx, y0 = a.y0 + sy;
        float x1 = a.x1 + sx, y1 = a.y1 + sy;
        float dx = x1 - x0, dy = y1 - y0;
        float len = sqrtf(dx * dx + dy * dy) + 0.001f;
        float nx = -dy / len, ny = dx / len;
        float al = a.life;
        if (al > 1.f) al = 1.f;
        int lv = a.lv < 1 ? 1 : a.lv;
        float lt = (float)(lv - 1) * 0.1429f;               // 0..1
        const int SEG = 7 + lv / 3;                         // 7 -> 9
        float w1 = 2.8f + 2.9f * lt;
        float w2 = 1.5f + 1.3f * lt;
        float w3 = 0.80f + 0.55f * lt;
        uint16_t c1 = mix(rgb(30, 152, 190), rgb(116, 88, 255), lt);
        uint16_t c2 = mix(rgb(110, 236, 255), rgb(198, 168, 255), lt);
        float pxs = x0, pys = y0;
        for (int k = 1; k <= SEG; k++) {
            float t = (float)k / (float)SEG;
            float j = 0.f;
            if (k < SEG) {
                int hv = (int)((a.seed + (uint16_t)(k * 37 + 11)) & 0xFF);
                j = ((float)hv / 127.5f - 1.f) * (9.f + len * 0.055f);
            }
            float xx = x0 + dx * t + nx * j;
            float yy = y0 + dy * t + ny * j;
            line_round(pxs, pys, xx, yy, w1, c1, 0.18f * al);
            line_round(pxs, pys, xx, yy, w2, c2, 0.55f * al);
            line_round(pxs, pys, xx, yy, w3, rgb(240, 255, 255), 0.90f * al);
            pxs = xx; pys = yy;
        }
        if (lv >= 8) {
            // 满级：主链上分出两条短叉，形成枝状闪电
            for (int q = 0; q < 2; q++) {
                float bt = 0.32f + (float)q * 0.30f;
                float bx1 = x0 + dx * bt + nx * (q ? 8.f : -9.f);
                float by1 = y0 + dy * bt + ny * (q ? 8.f : -9.f);
                float bdx = nx * (q ? 26.f : -24.f) + dx * 0.12f;
                float bdy = ny * (q ? 26.f : -24.f) + dy * 0.12f;
                float px2 = bx1, py2 = by1;
                for (int k2 = 1; k2 <= 3; k2++) {
                    float t2 = (float)k2 / 3.f;
                    float jj = ((k2 == 3) ? 0.f : ((k2 == 2 ? 1.f : -1.f) * 7.f));
                    float xx2 = bx1 + bdx * t2 + nx * jj;
                    float yy2 = by1 + bdy * t2 + ny * jj;
                    line_round(px2, py2, xx2, yy2, w2 * 0.7f, c1, 0.16f * al);
                    line_round(px2, py2, xx2, yy2, w3 * 0.9f, rgb(240, 250, 255), 0.55f * al);
                    px2 = xx2; py2 = yy2;
                }
            }
        }
        circle(x1, y1, (5.5f + (float)lv * 0.6f) + 3.f * sinf(g_t * 40.f), c2, 0.35f * al);
        circle(x1, y1, 3.f, rgb(255, 255, 255), 0.85f * al);
    }
}

// ------------------------------------------------------------------ 绘制：玩家
static float pvx = 0.f;
static void draw_player() {
    if (g_state == ST_OVER) return;
    if (py + sy < band_y0 - 60 || py + sy > band_y1 + 60) return;
    bool blink = (inv > 0.f) && ((int)(inv * 18.f) & 1);
    if (blink) return;
    float x = px + sx, y = py + sy + gun_kick;

    // 护盾
    if (inv > 1.2f || bomb_t > 0.f) {
        float rr2 = 34.f + 3.f * sinf(g_t * 8.f);
        float a = inv > 1.2f ? 0.55f : 0.35f;
        for (int i = 0; i < 34; i++) {
            float an = (float)i * 0.1848f + g_t * 2.2f;
            int dx = (int)(x + cosf(an) * rr2), dy = (int)(y + sinf(an) * rr2 * 1.06f);
            blend(dx, dy, rgb(150, 230, 255), a);
            blend(dx, dy - 1, rgb(90, 170, 220), a * 0.4f);
        }
        ring_dots(x, y, rr2 * 0.72f, rgb(210, 250, 255), a * 0.3f, 18, -g_t * 3.4f);
    }

    // 护盾：六边形能量罩，层数越多越亮
    if (shl > 0) {
        float rr = 30.f + 1.4f * sinf(g_t * 6.f);
        float al = shl >= 2 ? 0.55f : 0.32f;
        for (int k = 0; k < 6; k++) {
            float a0 = (float)k * 1.0472f + g_t * 0.5f;
            float a1 = a0 + 1.0472f;
            line_round(x + cosf(a0) * rr, y + sinf(a0) * rr * 1.15f,
                       x + cosf(a1) * rr, y + sinf(a1) * rr * 1.15f, 1.7f,
                       rgb(150, 244, 255), al);
        }
        for (int k = 0; k < 6; k++) {
            float a0 = (float)k * 1.0472f - g_t * 0.9f;
            put((int)(x + cosf(a0) * rr * 0.95f), (int)(y + sinf(a0) * rr * 1.10f),
                rgb(210, 252, 255));
        }
    }
    // 超载：机体下方金色喷射
    if (odrv > 0.f) {
        float k = 0.5f + 0.5f * sinf(g_t * 16.f);
        circle(x, y + 16.f, 12.f + k * 4.f, rgb(255, 210, 120), 0.16f);
        for (int q = -1; q <= 1; q += 2)
            circle(x + (float)q * 7.f, y + 14.f, 5.f, rgb(255, 236, 180), 0.30f);
    }

    draw_ship(x, y, clampf(pvx * 0.030f, -0.85f, 0.85f), 0.84f);

    // 枪口闪光（压在机头上）
    if (mz_t > 0.f) {
        float k = mz_t;
        float my = py + sy - 27.f + gun_kick;
        circle(x, my, 9.f * k, mz_c, 0.30f * k);
        circle(x, my, 5.f * k, mz_c, 0.62f * k);
        circle(x, my, 2.2f * k, rgb(255, 255, 255), 0.95f * k);
        for (int q = -1; q <= 1; q += 2) {
            line_round(x, my, x + (float)q * 11.f * k, my + 5.f * k, 1.4f, mz_c, 0.5f * k);
        }
    }
}

// ------------------------------------------------------------------ 绘制：粒子等
static void draw_particles() {
    for (int i = 0; i < MAXP; i++) {
        Pt &p = g_pt[i];
        if (!p.alive) continue;
        float x = p.x + sx, y = p.y + sy;
        int r = (int)p.r;
        if (y + r < band_y0 || y - r >= band_y1) continue;
        float k = p.life / p.maxlife;
        float a = k > 1.f ? 1.f : k;
        uint16_t c = a < 0.35f ? mix(p.c, rgb(120, 60, 40), 1.f - a * 2.8f) : p.c;
        int ix = (int)x, iy = (int)y;
        if (r <= 1) {
            blend(ix, iy, c, a);
        } else {
            for (int dy = -r; dy <= r; dy++) {
                int span = (int)sqrtf((float)(r * r - dy * dy));
                for (int dx = -span; dx <= span; dx++) blend(ix + dx, iy + dy, c, a * 0.88f);
            }
        }
    }
}

static void draw_rings() {
    for (int i = 0; i < MAXRING; i++) {
        Ring &r = g_rg[i];
        if (!r.alive) continue;
        float yy = r.y + sy;
        if (yy + r.r < band_y0 || yy - r.r >= band_y1) continue;
        ring_dots(r.x + sx, yy, r.r, r.c, r.life * 0.72f, 26, g_t * 2.f);
        ring_dots(r.x + sx, yy, r.r * 0.72f, r.c, r.life * 0.32f, 16, -g_t * 3.f);
    }
}

static void draw_pops() {
    char buf[12];
    for (int i = 0; i < MAXPOP; i++) {
        Pop &p = g_pop[i];
        if (!p.alive) continue;
        float yy = p.y + sy;
        if (yy < band_y0 - 14 || yy > band_y1 + 4) continue;
        float a = p.life / 0.85f;
        if (a > 1.f) a = 1.f;
        snprintf(buf, sizeof(buf), "%d", p.val);
        font::draw_text(buf, p.x + sx, yy, 12.f, rgb(255, 244, 210), a, 1);
    }
}

// ------------------------------------------------------------------ 绘制：道具
static void draw_items() {
    for (int i = 0; i < MAXIT; i++) {
        It &c = g_it[i];
        if (!c.alive) continue;
        float x = c.x + sx, y = c.y + sy;
        if (y < band_y0 - 26 || y > band_y1 + 26) continue;
        float pu = 0.5f + 0.5f * sinf(c.t * 5.f + c.t);

        uint16_t col = rgb(255, 240, 200);
        uint16_t dk = rgb(80, 60, 30);
        const char *lab = "O";
        switch (c.type) {
            case IT_G: col = rgb(255, 138, 118); dk = rgb(96, 20, 16); lab = "G"; break;
            case IT_L: col = rgb(140, 214, 255); dk = rgb(10, 46, 84); lab = "L"; break;
            case IT_P: col = rgb(208, 168, 255); dk = rgb(46, 16, 84); lab = "P"; break;
            case IT_M: col = rgb(255, 214, 130); dk = rgb(88, 56, 10); lab = "M"; break;
            case IT_H: col = rgb(180, 255, 190); dk = rgb(12, 72, 30); lab = "T"; break;
            case IT_B: col = rgb(255, 178, 90);  dk = rgb(92, 34, 6);  lab = "B"; break;
            case IT_MEDAL: col = rgb(255, 226, 120); dk = rgb(88, 60, 8); lab = "O"; break;
            case IT_SH:    col = rgb(84, 188, 232);  dk = rgb(4, 34, 56);   lab = "D"; break;
            case IT_SP:    col = rgb(255, 168, 64);  dk = rgb(94, 40, 6);   lab = "S"; break;
            case IT_HM:    col = rgb(120, 255, 196); dk = rgb(6, 62, 46);   lab = "H"; break;
            case IT_AR:    col = rgb(200, 226, 255); dk = rgb(20, 34, 84);  lab = "A"; break;
            default:   col = rgb(255, 170, 236); dk = rgb(84, 12, 62); lab = "1"; break;
        }

        // 虚线机械环
        for (int k = 0; k < 8; k++) {
            float a1 = (float)k * 0.7854f + c.t * 0.6f;
            float a2 = a1 + 0.7854f;
            line_round(x + cosf(a1) * 24.f, y + sinf(a1) * 24.f,
                       x + cosf(a2) * 24.f, y + sinf(a2) * 24.f, 1.f, col, 0.30f);
        }

        // 六边形徽章：深色内胆 + 彩色轮廓线（不互相覆盖）
        const float Rx = 20.0f, Rxw = 17.4f;
        quadf(x, y - Rx, x + Rxw, y - Rx * 0.5f, x + Rxw, y + Rx * 0.5f, x, y + Rx, rgb(10, 8, 14), 0.96f);
        quadf(x, y - Rx, x - Rxw, y - Rx * 0.5f, x - Rxw, y + Rx * 0.5f, x, y + Rx, rgb(10, 8, 14), 0.96f);
        line_round(x, y - Rx, x + Rxw, y - Rx * 0.5f, 2.0f, col, 0.95f);
        line_round(x + Rxw, y - Rx * 0.5f, x + Rxw, y + Rx * 0.5f, 2.0f, col, 0.95f);
        line_round(x + Rxw, y + Rx * 0.5f, x, y + Rx, 2.0f, col, 0.95f);
        line_round(x, y + Rx, x - Rxw, y + Rx * 0.5f, 2.0f, col, 0.95f);
        line_round(x - Rxw, y + Rx * 0.5f, x - Rxw, y - Rx * 0.5f, 2.0f, col, 0.95f);
        line_round(x - Rxw, y - Rx * 0.5f, x, y - Rx, 2.0f, col, 0.95f);
        // 内部顶部反光
        line_round(x - 9.f, y - 11.5f, x + 9.f, y - 11.5f, 1.2f, rgb(255, 255, 255), 0.16f);

        // 字母（白字，任何底色都清楚）
        font::draw_text(lab, x, y - 7.6f, 15.f, rgb(255, 255, 255), 1.f, 1, 0.16f);        // 上方指示箭头（脉动）
        blend((int)x, (int)(y - 30.f), col, 0.45f + 0.45f * pu);
        blend((int)x - 1, (int)(y - 29.f), col, 0.30f + 0.3f * pu);
        blend((int)x + 1, (int)(y - 29.f), col, 0.30f + 0.3f * pu);
    }
}

// ------------------------------------------------------------------ 绘制：HUD
static void draw_hud_top() {
    // 不铺底板：只留三簇悬浮信息，上沿完全让给战场
    char buf[24];
    snprintf(buf, sizeof(buf), "%d", score);
    font::draw_text_shadow(buf, 8.f, 0.f, 13.f, rgb(238, 250, 255), rgb(0, 3, 9), 0);
    snprintf(buf, sizeof(buf), "S%d R%d", stage, wave_i);
    font::draw_text_shadow(buf, 240.f, 2.f, 9.f, rgb(138, 192, 220), rgb(0, 3, 9), 1);
    for (int i = 0; i < lives && i < 6; i++) {
        float lx = 470.f - (float)i * 12.f, ly = 7.f;
        tri_fill(lx, ly - 4.f, lx - 3.3f, ly + 3.2f, lx + 3.3f, ly + 3.2f, rgb(90, 216, 244), 0.92f);
    }
    if (banner_t > 0.f) {
        snprintf(buf, sizeof(buf), "RAID %d", banner_n);
        font::draw_text_shadow(buf, 240.f, 44.f, 15.f, rgb(255, 226, 150), rgb(0, 0, 0), 1);
    }
}

// 左侧武器竖排：六把武器各一个字母 + 8 段竖直等级条
static void draw_weapon_rail() {
    const int RW = 30;
    fill_rect_blend(0, band_y0, RW, band_y1 - band_y0, rgb(2, 6, 12), 0.40f);
    fill_rect_blend(RW, band_y0, 1, band_y1 - band_y0, rgb(46, 92, 124), 0.50f);
    static const uint16_t WC[WT_N] = { rgb(255, 156, 130), rgb(150, 220, 255), rgb(210, 176, 255),
                                       rgb(255, 190, 110), rgb(150, 255, 215), rgb(170, 246, 255) };
    for (int i = 0; i < WT_N; i++) {
        int top = 40 + i * 64;
        int bot = top + 56;
        if (bot < band_y0 || top > band_y1) continue;
        int lvl = lvw[i];
        bool has = lvl > 0;
        bool cur = (i == (wpn & 7));
        uint16_t c = WC[i];
        if (cur) {
            fill_rect_blend(0, top - 4, RW, 62, c, 0.12f);
            fill_rect(0, top - 4, 2, 62, c);
        }
        char sym[2] = { WNAME[i][0], 0 };
        font::draw_text(sym, 15.f, (float)top, 13.f, c, has ? 0.98f : 0.28f, 1, 0.15f);
        for (int k = 0; k < 8; k++) {
            int sy2 = top + 16 + k * 5;
            fill_rect(9, sy2, 12, 4, rgb(16, 24, 32));
            if (has && k < lvl) {
                fill_rect(9, sy2, 12, 4, c);
                if (k == lvl - 1) fill_rect(9, sy2, 12, 1, rgb(255, 255, 255));
            }
        }
        if (lvl >= 8) {
            put(15, top + 12, rgb(255, 250, 205));
            put(14, top + 11, rgb(255, 250, 205));
            put(16, top + 11, rgb(255, 250, 205));
        }
    }

    // 竖排底部：副武器等级 + 护盾层数（挪到左侧，不占上下空间）
    int fy = 424;
    if (fy < band_y1 && fy + 44 > band_y0) {
        if (msl != MS_NONE) {
            char ms[2] = { (char)(msl == MS_STRAIGHT ? 'M' : 'H'), 0 };
            font::draw_text(ms, 7.f, (float)fy, 11.f, rgb(255, 214, 140), 0.92f, 0, 0.15f);
            for (int k = 0; k < 4; k++) {
                fill_rect(20, fy + 3 + k * 5, 7, 4, rgb(26, 22, 12));
                if (k < mlvl) fill_rect(20, fy + 3 + k * 5, 7, 4, rgb(255, 200, 110));
            }
        }
        if (shl > 0) {
            char sb2[14];
            snprintf(sb2, sizeof(sb2), "%d", (int)shl);
            font::draw_text(sb2, 7.f, (float)(fy + 30), 11.f, rgb(150, 232, 255), 0.92f, 0, 0.15f);
            circle(23.f, (float)(fy + 35), 5.f, rgb(120, 216, 248), 0.6f);
        }
    }
}

static void draw_max_banner() {
    if (max_t <= 0.f || g_state != ST_PLAY) return;
    static const uint16_t WC[WT_N] = { rgb(255,156,130), rgb(150,220,255), rgb(210,176,255),
                                       rgb(255,190,110), rgb(150,255,215), rgb(170,246,255) };
    uint16_t c = WC[max_w & 7];
    // 出现：放大回弹；消失：淡出
    float k = max_t > 1.7f ? (2.0f - max_t) / 0.3f : (max_t < 0.5f ? max_t / 0.5f : 1.f);
    if (k > 1.f) k = 1.f;
    float sc = 34.f + (1.f - k) * 22.f;
    float al = k;
    char buf[24];
    snprintf(buf, sizeof(buf), "MAX LV8");
    font::draw_text_shadow(buf, 240.f, 196.f, sc, c, rgb(0, 0, 0), 1);
    font::draw_text_shadow(WNAME[max_w & 7], 240.f, 196.f + sc * 1.05f, 16.f,
                           mix(c, rgb(255, 255, 255), 0.45f), rgb(0, 0, 0), 1);
    // 两侧能量条
    float barw = 120.f * k;
    fill_rect((int)(240.f - barw), 246, (int)barw * 2, 2, c);
    (void)al;
}

static void draw_hud_bottom() {
    // 右下角圆形炸弹按钮：独立热区，按下即放，绝不带动飞机
    bool has = bombs > 0;
    float pulse = 0.5f + 0.5f * sinf(g_t * 3.4f);
    circle(BBX, BBY, BBR, rgb(255, 132, 48), has ? 0.10f + 0.05f * pulse : 0.025f);
    circle(BBX, BBY, BBR - 7.f, rgb(255, 176, 92), has ? 0.05f : 0.015f);
    for (int i = 0; i < 46; i++) {
        float an = (float)i * 0.1366f;
        float rr = BBR + (has ? 0.8f * sinf(an * 5.f + g_t * 6.f) : 0.f);
        blend((int)(BBX + cosf(an) * rr), (int)(BBY + sinf(an) * rr),
              has ? mix(rgb(255, 210, 122), rgb(255, 116, 58), pulse) : rgb(96, 102, 116),
              has ? 0.75f : 0.28f);
    }
    char nb[14];
    snprintf(nb, sizeof(nb), "%d", bombs);
    font::draw_text(nb, BBX, BBY - 11.f, 15.f,
                    has ? rgb(255, 246, 214) : rgb(126, 132, 146), has ? 0.99f : 0.55f, 1, 0.15f);
    font::draw_text("B", BBX, BBY + 6.f, 9.f, rgb(255, 158, 92), has ? 0.88f : 0.28f, 1, 0.15f);
    if (bfl > 0.f) {
        circle(BBX, BBY, BBR * (1.f + (1.f - bfl) * 0.9f), rgb(255, 238, 180), 0.5f * bfl);
    }

    // 连击
    if (combo >= 3) {
        char cb[20];
        snprintf(cb, sizeof(cb), "COMBO %d", combo);
        float cs = 14.f + (combo >= 24 ? 6.f : (combo >= 12 ? 3.f : 0.f));
        uint16_t cc = combo >= 24 ? rgb(255, 138, 96)
                    : (combo >= 12 ? rgb(255, 194, 110) : rgb(255, 226, 140));
        font::draw_text_shadow(cb, 220.f, 452.f, cs, cc, rgb(0, 0, 0), 1);
    }
}

static void draw_flash() {
    int bh = band_y1 - band_y0;
    if (white > 0.01f) fill_rect_blend(0, band_y0, W, bh, rgb(255, 255, 255), white * 0.42f);
    if (red > 0.01f)   fill_rect_blend(0, band_y0, W, bh, rgb(255, 24, 24), red * 0.26f);
    if (alert_t > 0.f && ((int)(alert_t * 8.f) & 1)) {
        fill_rect_blend(0, band_y0, W, bh, rgb(255, 30, 30), 0.10f);
    }
}

// ------------------------------------------------------------------ 绘制：标题/结束
static void draw_overlay_text() {
    if (g_state == ST_READY) {
        // 标题
        font::draw_text_shadow("STAR RAID", 240.f, 74.f, 40.f, rgb(150, 245, 255), rgb(0, 0, 0), 1);
        // 分隔装饰
        fill_rect(96, 128, 288, 1, rgb(50, 118, 152));
        for (int i = 0; i < 7; i++) put(206 + i * 10, 128, rgb(180, 240, 255));
        fill_rect(96, 128, 288, 1, rgb(50, 118, 152));

        // 大号展示机
        float bob = sinf(g_t * 1.5f) * 5.f;
        float roll = sinf(g_t * 0.9f) * 0.55f;
        draw_ship(240.f, 300.f + bob, roll, 1.85f);

        float bl = 0.5f + 0.5f * sinf(g_t * 3.4f);
        font::draw_text("TAP TO START", 240.f, 186.f, 17.f, rgb(214, 234, 248), bl, 1);
        font::draw_text("6 ARMS   G  L  P  S  H  A", 240.f, 368.f, 10.f, rgb(170, 196, 214), 0.8f, 1);
        font::draw_text("DRAG TO MOVE   NONSTOP FIRE", 240.f, 396.f, 10.f, rgb(140, 176, 200), 0.88f, 1);
        font::draw_text("LETTERS ADD FIRE   BAR TO BOMB", 240.f, 414.f, 10.f, rgb(120, 156, 180), 0.8f, 1);
        if (best > 0) {
            char b2[24];
            snprintf(b2, sizeof(b2), "BEST %d", best);
            font::draw_text(b2, 240.f, 438.f, 13.f, rgb(255, 214, 140), 1.f, 1);
        }
    } else if (g_state == ST_OVER) {
        font::draw_text_shadow("GAME OVER", 240.f, 132.f, 34.f, rgb(255, 126, 116), rgb(0, 0, 0), 1);
        font::draw_number(score, 240.f, 184.f, 36.f, rgb(255, 240, 220), 1);
        char b2[24];
        snprintf(b2, sizeof(b2), "STAGE %d", stage);
        font::draw_text(b2, 240.f, 238.f, 13.f, rgb(160, 190, 214), 1.f, 1);
        float bl = 0.5f + 0.5f * sinf(g_t * 3.4f);
        font::draw_text("TAP TO RETRY", 240.f, 300.f, 16.f, rgb(214, 234, 248), bl, 1);
    }
}

// ------------------------------------------------------------------ 调试：串口回传截图（2x2 降采样，240x240 RGB565 base64）
#define SHOT_MODE 0

static uint16_t *s_shot = nullptr;
static const char *SHOT_B64 =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void dump_fb() {
    const int S = 1, DW = W / S, DH = H / S;
    printf("DUMPSTART %d %d\n", DW, DH);
    unsigned char raw[3], obuf[508];
    int rn = 0, n = 0;
    for (int y = 0; y < DH; y++) {
        for (int x = 0; x < DW; x++) {
            uint16_t c = s_shot[(y * S) * W + x * S];
            for (int k = 0; k < 2; k++) {
                raw[rn++] = (unsigned char)(k == 0 ? (c >> 8) : (c & 0xFF));
                if (rn == 3) {
                    obuf[n++] = SHOT_B64[(raw[0] >> 2) & 0x3F];
                    obuf[n++] = SHOT_B64[((raw[0] & 0x03) << 4) | ((raw[1] >> 4) & 0x0F)];
                    obuf[n++] = SHOT_B64[((raw[1] & 0x0F) << 2) | ((raw[2] >> 6) & 0x03)];
                    obuf[n++] = SHOT_B64[raw[2] & 0x3F];
                    rn = 0;
                    if (n >= 504) { fwrite(obuf, 1, n, stdout); n = 0; }
                }
            }
        }
    }
    if (rn) {
        raw[2] = 0;
        obuf[n++] = SHOT_B64[(raw[0] >> 2) & 0x3F];
        obuf[n++] = SHOT_B64[((raw[0] & 0x03) << 4) | ((raw[1] >> 4) & 0x0F)];
        obuf[n++] = SHOT_B64[((raw[1] & 0x0F) << 2) | ((raw[2] >> 6) & 0x03)];
        obuf[n++] = SHOT_B64[raw[2] & 0x3F];
    }
    if (n) fwrite(obuf, 1, n, stdout);
    printf("\nDUMPEND\n");
    fflush(stdout);
    ESP_LOGI(TAG, "shot sent");
}

// ------------------------------------------------------------------ 帧
static void draw_stars();

static void render() {
    bool dim = (g_state != ST_PLAY);
    set_bg(dim ? g_bg_dim : g_bg);

    sx = shake > 0.f ? frnd(-shake, shake) : 0.f;
    sy = shake > 0.f ? frnd(-shake, shake) * 0.7f : 0.f;

    for (int by = 0; by < H; by += BAND_H) {
        int bh = (by + BAND_H <= H) ? BAND_H : (H - by);
        int y1 = by + bh;
        begin_band(by, bh);

        draw_stars();
        draw_enemies();
        draw_items();
        draw_ebullets();
        draw_pbullets();
        draw_missiles();
        draw_laser();
        draw_arcs();
        if (g_state == ST_PLAY) draw_player();
        draw_particles();
        draw_rings();
        draw_pops();
        draw_flash();

        if (g_state != ST_PLAY) {
            if (y1 > 60 && by < 452) draw_overlay_text();
        } else {
            if (stg_t > 0.f && g_state == ST_PLAY) {
        char sb[20];
        snprintf(sb, sizeof(sb), "STAGE %d", stage);
        float aa = stg_t > 1.6f ? (2.2f - stg_t) / 0.6f : (stg_t / 1.6f);
        if (aa > 1.f) aa = 1.f;
        font::draw_text_shadow(sb, 240.f, 196.f, 30.f,
                               mix(rgb(120, 90, 40), rgb(255, 240, 180), aa),
                               rgb(0, 0, 0), 1);
        font::draw_text_shadow("GET READY", 240.f, 232.f, 13.f,
                               mix(rgb(40, 60, 70), rgb(170, 226, 255), aa), rgb(0, 0, 0), 1);
    }
    if (wpn_t > 0.f && g_state == ST_PLAY) {
        uint16_t cc = rgb(230, 244, 255);
        if (wpn == WT_GUN)    cc = rgb(255, 156, 130);
        if (wpn == WT_LASER)  cc = rgb(150, 220, 255);
        if (wpn == WT_PLASMA) cc = rgb(210, 176, 255);
        if (wpn == WT_SPREAD) cc = rgb(255, 190, 110);
        if (wpn == WT_HOMING) cc = rgb(150, 255, 215);
        if (wpn == WT_ARC)    cc = rgb(170, 246, 255);
        float a3 = wpn_t > 1.15f ? (1.6f - wpn_t) / 0.45f : (wpn_t / 1.15f);
        if (a3 > 1.f) a3 = 1.f;
        font::draw_text_shadow(WNAME[wpn & 7], 240.f, 146.f, 19.f,
                               mix(rgb(24, 30, 36), cc, a3), rgb(0, 0, 0), 1);
    }
    if (lv_t > 0.f && g_state == ST_PLAY) {
        char lb2[24];
        snprintf(lb2, sizeof(lb2), "POWER LV%d", lv_lvl);
        float a2 = lv_t > 1.f ? 1.f : lv_t / 1.f;
        font::draw_text_shadow(lb2, 240.f, 122.f, 14.f,
                               lv_lvl >= 8 ? rgb(255, 246, 190) : rgb(190, 244, 255),
                               rgb(0, 0, 0), 1);
        (void)a2;
    }
    if (odrv > 0.f && g_state == ST_PLAY) {
        float a = 0.55f + 0.35f * sinf(g_t * 10.f);
        font::draw_text("OVERDRIVE", 240, 92, 13.f, rgb(255, 220, 130), a, 1, 0.16f);
        int w = (int)(120.f * (odrv / 8.f));
        fill_rect(180, 104, 120, 3, rgb(60, 40, 10));
        fill_rect(180, 104, w, 3, rgb(255, 210, 120));
    }
    draw_weapon_rail();
    if (by < 1) { draw_boss_bar(); draw_hud_top(); draw_max_banner(); }
            if (by > 0) draw_hud_bottom();
        }

        if (s_shot) memcpy(s_shot + (size_t)by * W, fb, (size_t)bh * W * 2);
        end_band();
    }
}

static void draw_stars() {
    for (int i = 0; i < MAXSTAR; i++) {
        StarT &s = g_star[i];
        float tw = 0.55f + 0.45f * sinf(g_t * 3.1f + s.tw);
        int b = (int)(36.f + 215.f * s.z * tw);
        if (b < 10) b = 10;
        if (b > 255) b = 255;
        uint16_t c = rgb((int)(b * 0.82f), (int)(b * 0.88f), b);
        int x = (int)s.x, y = (int)s.y;
        put(x, y, c);
        if (s.z > 0.68f) {
            put(x, y - 1, shade(c, 0.5f));
            put(x, y - 2, shade(c, 0.24f));
        }
        if (s.z > 0.92f) {
            put(x - 1, y, shade(c, 0.42f));
            put(x + 1, y, shade(c, 0.42f));
        }
    }
}

// ------------------------------------------------------------------ 入口
static bool init() {
    g_bg = (uint16_t *)heap_caps_malloc((size_t)W * H * 2, MALLOC_CAP_SPIRAM);
    g_bg_dim = (uint16_t *)heap_caps_malloc((size_t)W * H * 2, MALLOC_CAP_SPIRAM);
    if (!g_bg || !g_bg_dim) {
        ESP_LOGE(TAG, "bg alloc failed");
        return false;
    }
    build_bg(0);
#if SHOT_MODE
    s_shot = (uint16_t *)heap_caps_malloc((size_t)W * H * 2, MALLOC_CAP_SPIRAM);
#endif
    const uint16_t dimc = rgb(2, 4, 10);
    for (int i = 0; i < W * H; i++) g_bg_dim[i] = mix(g_bg[i], dimc, 0.62f);
    set_bg(g_bg);
    init_stars();
    reset_game();
    ESP_LOGI(TAG, "wave2 ready, internal_free=%u psram_free=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    return true;
}

void wave_run() {
    if (!init()) return;

    int64_t last = esp_timer_get_time();
    int64_t t_log = last;
    int frames = 0;
    float last_px = px;

    while (true) {
        int64_t now = esp_timer_get_time();
        float dt = (float)(now - last) * 1e-6f;
        last = now;
        if (dt > 0.06f) dt = 0.06f;
        if (dt < 0.0005f) dt = 0.0005f;
        g_t += dt;
        frames++;

        poll_input();
        // 机身倾斜跟随横向速度
        float dxv = (px - last_px) / dt;
        last_px = px;
        pvx += (dxv - pvx) * 0.28f;

        bool tap = take_tap();

        // 底部炸弹条
        if (tap && g_state == ST_PLAY) {
            // 用当前触摸点判断是否落在炸弹条
        }

        if (g_state == ST_PLAY) {
            update(dt * (hitstop > 0.f ? 0.25f : 1.f));
        } else {
            for (int i = 0; i < MAXSTAR; i++) {
                StarT &s = g_star[i];
                s.y += (26.f + 250.f * s.z * s.z) * dt;
                if (s.y > H + 3.f) { s.y = -3.f; s.x = frnd(0.f, (float)W); s.z = frnd(0.04f, 1.f); }
            }
            for (int i = 0; i < MAXP; i++) {
                Pt &p = g_pt[i];
                if (!p.alive) continue;
                p.life -= dt;
                if (p.life <= 0.f) p.alive = 0;
                p.x += p.vx * dt; p.y += p.vy * dt;
            }
            if (white > 0.f) white = fmaxf(0.f, white - 2.6f * dt);
            if (shake > 0.f) shake = fmaxf(0.f, shake - 42.f * dt);

            if (tap && g_t > 0.6f) {
                reset_game();
                g_state = ST_PLAY;
            }
        }

#if PERF_TEST
        if (g_state == ST_READY && g_t > 1.5f) { reset_game(); g_state = ST_PLAY; }
        if (g_state == ST_PLAY) {
            px = 240.f + 165.f * sinf(g_t * 0.8f);
            py = 250.f + 110.f * sinf(g_t * 1.25f);
            static float t_sp = 0.f;
            if (g_t - t_sp > 1.25f) { t_sp = g_t; spawn_wave(); }
        }
#endif
#if SHOT_MODE
        // ---- 自动演示 + 连拍（调试用，正式版置 0）
        static int   sh_stage = 0;
        static float sh_t = 0.f, sh_sp = 0.f;
        sh_t += dt;
        for (int i = 0; i < MAXE; i++)
            if (g_en[i].alive && g_en[i].type == 3) { g_en[i].hp = g_en[i].maxhp; g_en[i].flash = 0.f; }
        if (sh_stage == 0) {
            if (g_state != ST_READY) g_state = ST_READY;   // 强制停在标题
            else if (g_t > 2.0f) {
                ESP_LOGI(TAG, "shot1 state=%d gt=%.2f shot=%d", g_state, g_t, s_shot ? 1 : 0);
                dump_fb();                                 // ① 标题界面
                reset_game();
                g_state = ST_PLAY;
                wpn = WT_GUN; wlvl = 8; msl = MS_HOMING; mlvl = 4; bombs = 7;
                shl = 2; odrv = 8.f;
                sh_stage = 1; sh_t = 0.f;
            }
        } else if (sh_stage == 1 && sh_t > 2.6f) {
            ESP_LOGI(TAG, "shot2");
            dump_fb();                                     // ② 机炮满级战场
            wpn = WT_LASER; wlvl = 8;
            sh_stage = 2; sh_t = 0.f;
        } else if (sh_stage == 2 && sh_t > 1.5f) {
            ESP_LOGI(TAG, "shot3");
            dump_fb();                                     // ③ 激光
            wpn = WT_PLASMA; wlvl = 8;
            sh_stage = 3; sh_t = 0.f;
        } else if (sh_stage == 3 && sh_t > 1.5f) {
            ESP_LOGI(TAG, "shot4");
            dump_fb();                                     // ④ 等离子
            spawn_boss();
            sh_stage = 4; sh_t = 0.f;
        } else if (sh_stage == 4 && sh_t > 3.4f) {
            ESP_LOGI(TAG, "shot5 boss=%d", boss_alive);
            dump_fb();                                     // ⑤ Boss
            use_bomb();
            sh_stage = 5; sh_t = 0.f;
        } else if (sh_stage == 5 && sh_t > 0.22f) {
            ESP_LOGI(TAG, "shot6");
            dump_fb();                                     // ⑥ 炸弹冲击波
            sh_stage = 6;
        }
        if (g_state == ST_PLAY) {
            inv = 60.f;                                    // 演示期间无敌
            px = 240.f + 148.f * sinf(g_t * 0.85f);
            py = 300.f + 66.f * sinf(g_t * 1.35f);
            if (sh_stage >= 1 && !boss_alive && g_t - sh_sp > 0.9f) { sh_sp = g_t; spawn_wave(); }
        }
#endif

        render();

        if (now - t_log > 3000000) {
            ESP_LOGI(TAG, "fps=%.1f", frames * 1000000.f / (float)(now - t_log));
            frames = 0;
            t_log = now;
        }
        if ((frames & 3) == 0) vTaskDelay(1);
    }
}