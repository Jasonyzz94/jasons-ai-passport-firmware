// main/tank_sim.c — see tank_sim.h. A C port of the browser preview's world.
#include "tank_sim.h"

#include <math.h>
#include <string.h>

#define PI_F 3.14159265f
#define GROW_JUV    5
#define GROW_ADULT  14
#define BREED_S     600.0f     // game seconds a well-fed adult needs to have a baby
#define HUNGER_RATE (100.0f / 3600.0f)   // per game second: empty after an hour

const char *const tank_names[TANK_NAME_COUNT] = {
    "Momo", "Blu", "Rosa", "Kumo", "Ivy", "Lumi", "Pip", "Kiki", "Dot", "Nori", "Bao", "Fin",
};
const float tank_stage_scale[TANK_STAGES] = {0.55f, 0.78f, 1.0f};
const float tank_species_len[TANK_SP_COUNT] = {44, 46, 34, 38, 32, 30, 18};

static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

static uint32_t next_u32(tank_t *t) {
    uint32_t x = t->rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return t->rng = x ? x : 0x9E3779B9u;
}
static float rnd(tank_t *t, float a, float b) {
    return a + (b - a) * (float)(next_u32(t) >> 8) / 16777216.0f;
}

float tank_fish_len(const tank_fish_t *f) {
    float s = f->sp == TANK_SP_NEON ? 1.0f : tank_stage_scale[f->stage];
    return tank_species_len[f->sp] * s * (1.0f - 0.25f * f->z);
}

static void init_fish(tank_t *t, tank_fish_t *f, uint8_t sp, uint8_t stage, float x, float y) {
    memset(f, 0, sizeof(*f));
    f->sp = sp; f->stage = stage;
    f->eaten = stage == 2 ? GROW_ADULT : stage == 1 ? GROW_JUV : 0;
    f->hunger = rnd(t, 50, 72);
    f->x = x; f->y = y; f->tx = x; f->ty = y;
    f->vx = rnd(t, -12, 12); f->vy = rnd(t, -4, 4);
    f->z = rnd(t, 0, 1); f->tz = rnd(t, 0, 1);
    f->yaw = rnd(t, 0, 1) < 0.5f ? 0 : PI_F;
    f->ph = rnd(t, 0, 6.28f); f->amp = 0.05f;
    f->bubble_t = rnd(t, 2, 8);
    f->seed = rnd(t, 0, 6.28f);
    if (sp != TANK_SP_NEON) f->name = (uint8_t)(t->next_name++ % TANK_NAME_COUNT);
}

void tank_init(tank_t *t, uint32_t seed) {
    memset(t, 0, sizeof(*t));
    t->rng = seed ? seed : 1;
    t->decor = true;
    static const struct { uint8_t sp, stage; float x, y; } start[] = {
        {TANK_SP_CLOWN, 1, 70, 110}, {TANK_SP_TANG, 1, 165, 180}, {TANK_SP_BETTA, 0, 100, 230},
        {TANK_SP_RYUKIN, 0, 190, 90}, {TANK_SP_ANGEL, 0, 60, 200}, {TANK_SP_LANTERN, 1, 150, 250},
    };
    for (unsigned i = 0; i < sizeof(start) / sizeof(start[0]); i++)
        init_fish(t, &t->pets[t->pet_count++], start[i].sp, start[i].stage, start[i].x, start[i].y);
    for (int i = 0; i < TANK_SCHOOL; i++) {
        tank_fish_t *f = &t->school[i];
        init_fish(t, f, TANK_SP_NEON, 2, 140 + rnd(t, -20, 20), 140 + rnd(t, -15, 15));
        f->z = rnd(t, 0.3f, 0.8f); f->tz = 0.5f; f->yaw = 0; f->hunger = rnd(t, 40, 60);
    }
    for (int i = 0; i < TANK_MOTES; i++)
        t->motes[i] = (tank_mote_t){rnd(t, 0, TANK_W), rnd(t, TANK_CEIL, TANK_FLOOR), rnd(t, 0, 1), rnd(t, 0, 6.28f)};
    t->school_tx = 150; t->school_ty = 150;
}

static void add_ring(tank_t *t, float x, float y, float life, bool local) {
    if (t->ring_count >= TANK_MAX_RINGS) return;
    t->rings[t->ring_count++] = (tank_ring_t){x, y, 0, life, local};
}
static void add_bubble(tank_t *t, float x, float y, float r) {
    if (t->bubble_count >= TANK_MAX_BUBBLES) return;
    t->bubbles[t->bubble_count++] = (tank_bubble_t){x, y, r, rnd(t, 0, 6.28f)};
}

uint32_t tank_feed(tank_t *t) {
    tank_fish_t *all[TANK_MAX_PETS + TANK_SCHOOL];
    int n = 0;
    for (int i = 0; i < t->pet_count; i++) all[n++] = &t->pets[i];
    for (int i = 0; i < TANK_SCHOOL; i++) all[n++] = &t->school[i];
    for (int i = 0; i < n; i++) {   // flinch away from the knock
        tank_fish_t *f = all[i];
        float dx = f->x - TANK_W / 2.0f, dy = f->y - TANK_CEIL, d = sqrtf(dx * dx + dy * dy);
        if (d < 1) d = 1;
        f->vx += dx / d * 70; f->vy += dy / d * 45; f->startle = 0.35f;
    }
    add_ring(t, TANK_W / 2.0f, TANK_CEIL - 10, 0.8f, false);
    if (t->flake_count > TANK_MAX_FLAKES - 4) return TANK_EV_FULL;
    float cx = rnd(t, 55, 185);
    for (int i = 0; i < 4; i++) {
        t->flakes[t->flake_count++] = (tank_flake_t){
            cx + rnd(t, -14, 14), TANK_CEIL + rnd(t, 0, 6), rnd(t, 10, 15), rnd(t, 0, 6.28f), rnd(t, 0, 6.28f), 0, (uint8_t)(i % 3)};
    }
    return 0;
}

static void steer(tank_fish_t *f, float dt, float tx, float ty, float speed, float k) {
    float dx = tx - f->x, dy = ty - f->y, d = sqrtf(dx * dx + dy * dy);
    if (d < 1) d = 1;
    float a = clampf(dt * k, 0, 1);
    f->vx += (dx / d * speed - f->vx) * a;
    f->vy += (dy / d * speed * 0.65f - f->vy) * a;
}

static int nearest_flake(const tank_t *t, const tank_fish_t *f) {
    int best = -1; float bd = 1e9f;
    for (int i = 0; i < t->flake_count; i++) {
        float dx = t->flakes[i].x - f->x, dy = t->flakes[i].y - f->y, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

static uint32_t eat_near(tank_t *t, tank_fish_t *f, int pet_index) {
    if (f->hunger < 10) return 0;
    float L = tank_fish_len(f), c = cosf(f->yaw), sign = c >= 0 ? 1.0f : -1.0f;
    float fore = fabsf(c) > 0.34f ? fabsf(c) : 0.34f;
    float mx = f->x + sign * L * 0.5f * fore, my = f->y + sinf(f->pitch) * L * 0.5f;
    for (int i = t->flake_count - 1; i >= 0; i--) {
        tank_flake_t *p = &t->flakes[i];
        float dx = p->x - mx, dy = p->y - my;
        float r = 2.5f + L * 0.12f;
        if (dx * dx + dy * dy >= r * r) continue;
        t->flakes[i] = t->flakes[--t->flake_count];
        f->hunger = fmaxf(0, f->hunger - (f->sp == TANK_SP_NEON ? 30 : 22));
        f->gulp = 1;
        if (pet_index < 0) return 0;
        if (f->eaten < 255) f->eaten++;
        if (t->heart_count < TANK_MAX_HEARTS) t->hearts[t->heart_count++] = (tank_heart_t){mx, my - 6, 1.1f};
        uint8_t ns = f->eaten >= GROW_ADULT ? 2 : f->eaten >= GROW_JUV ? 1 : 0;
        if (ns > f->stage) {
            f->stage = ns;
            add_ring(t, f->x, f->y, 0.6f, true);
            t->event_pet = (uint8_t)pet_index;
            return TANK_EV_GREW;
        }
        return 0;
    }
    return 0;
}

static void integrate(tank_fish_t *f, float dt) {
    float L = tank_fish_len(f);
    f->x += f->vx * dt; f->y += f->vy * dt;
    float mx = L * 0.6f + 4;
    if (f->x < mx) { f->x = mx; f->vx = fabsf(f->vx) * 0.5f; }
    if (f->x > TANK_W - mx) { f->x = TANK_W - mx; f->vx = -fabsf(f->vx) * 0.5f; }
    f->y = clampf(f->y, TANK_CEIL + L * 0.4f, TANK_FLOOR - L * 0.4f);
    float want = f->vx > 4 ? 0 : f->vx < -4 ? PI_F : (cosf(f->yaw) >= 0 ? 0 : PI_F);
    f->yaw += clampf(want - f->yaw, -dt * 8, dt * 8);
    float speed = sqrtf(f->vx * f->vx + f->vy * f->vy);
    float pitch = clampf(atan2f(f->vy, fabsf(f->vx) + 6), -0.55f, 0.55f);
    f->pitch += (pitch - f->pitch) * clampf(dt * 4, 0, 1);
    f->ph += dt * (5 + speed * 0.22f);
    if (f->ph > 1000) f->ph -= 200 * PI_F;
    f->amp += ((0.035f + fminf(speed, 45) * 0.001f) - f->amp) * clampf(dt * 3, 0, 1);
    f->gulp = fmaxf(0, f->gulp - dt * 4);
    f->startle = fmaxf(0, f->startle - dt);
    f->z += (f->tz - f->z) * clampf(dt * 0.3f, 0, 1);
}

uint32_t tank_step(tank_t *t, float dt, float time_scale) {
    uint32_t ev = 0;
    float gdt = dt * time_scale;
    t->clock += dt;
    for (int i = 0; i < t->pet_count; i++) {
        tank_fish_t *f = &t->pets[i];
        f->hunger = fminf(100, f->hunger + gdt * HUNGER_RATE);
        int food = f->hunger > 12 && f->startle <= 0 ? nearest_flake(t, f) : -1;
        float speed = food >= 0 ? 52 : 13 + f->stage * 4;
        if (f->hunger > 82) speed *= 0.55f;
        if (food >= 0) steer(f, dt, t->flakes[food].x, t->flakes[food].y, speed, 4);
        else if (f->startle <= 0) {
            f->wander_t -= dt;
            float dx = f->tx - f->x, dy = f->ty - f->y;
            if (f->wander_t <= 0 || dx * dx + dy * dy < 64) {
                f->tx = rnd(t, 24, TANK_W - 24); f->ty = rnd(t, TANK_CEIL + 24, TANK_FLOOR - 20);
                f->wander_t = rnd(t, 3, 8); f->tz = rnd(t, 0, 1);
            }
            steer(f, dt, f->tx, f->ty, speed, 1.4f);
        }
        integrate(f, dt);
        ev |= eat_near(t, f, i);
        if ((f->bubble_t -= dt) < 0) {
            f->bubble_t = rnd(t, 4, 11);
            float s = cosf(f->yaw) >= 0 ? 1.0f : -1.0f;
            add_bubble(t, f->x + s * tank_fish_len(f) * 0.5f, f->y - 2, rnd(t, 1, 2.2f));
        }
    }

    // neon school: cohesion + alignment + separation around a wandering point
    if ((t->school_t -= dt) <= 0) {
        t->school_tx = rnd(t, 40, TANK_W - 40); t->school_ty = rnd(t, TANK_CEIL + 40, TANK_FLOOR - 40);
        t->school_t = rnd(t, 4, 9);
    }
    float cx = 0, cy = 0, ax = 0, ay = 0;
    for (int i = 0; i < TANK_SCHOOL; i++) { cx += t->school[i].x; cy += t->school[i].y; ax += t->school[i].vx; ay += t->school[i].vy; }
    cx /= TANK_SCHOOL; cy /= TANK_SCHOOL; ax /= TANK_SCHOOL; ay /= TANK_SCHOOL;
    for (int i = 0; i < TANK_SCHOOL; i++) {
        tank_fish_t *f = &t->school[i];
        f->hunger = fminf(100, f->hunger + gdt * HUNGER_RATE);
        int food = f->hunger > 12 && f->startle <= 0 ? nearest_flake(t, f) : -1;
        if (food >= 0) steer(f, dt, t->flakes[food].x, t->flakes[food].y, 48, 4);
        else if (f->startle <= 0) {
            float sx = 0, sy = 0;
            for (int j = 0; j < TANK_SCHOOL; j++) {
                if (j == i) continue;
                float dx = f->x - t->school[j].x, dy = f->y - t->school[j].y, d = sqrtf(dx * dx + dy * dy);
                if (d < 10 && d > 0) { sx += dx / d * (10 - d); sy += dy / d * (10 - d); }
            }
            steer(f, dt, cx * 0.5f + t->school_tx * 0.5f + sx * 2.2f, cy * 0.5f + t->school_ty * 0.5f + sy * 2.2f, 26, 1.8f);
            float a = clampf(dt * 0.8f, 0, 1);
            f->vx += (ax - f->vx) * a; f->vy += (ay - f->vy) * a;
        }
        integrate(f, dt);
        eat_near(t, f, -1);
    }

    for (int i = t->flake_count - 1; i >= 0; i--) {
        tank_flake_t *p = &t->flakes[i];
        if (p->y < TANK_FLOOR - 2) { p->y += p->vy * dt; p->ph += dt * 2.6f; p->x += sinf(p->ph) * 6 * dt; p->rot += dt * 3; }
        else if ((p->rest += dt) > 22) t->flakes[i] = t->flakes[--t->flake_count];
    }
    if (t->decor && (t->coral_bubble_t -= dt) <= 0) {
        t->coral_bubble_t = rnd(t, 0.3f, 0.9f);
        add_bubble(t, 170 + rnd(t, -2, 2), TANK_FLOOR - 30, rnd(t, 0.8f, 1.7f));
    }
    for (int i = t->bubble_count - 1; i >= 0; i--) {
        tank_bubble_t *b = &t->bubbles[i];
        b->y -= (16 + b->r * 6) * dt; b->ph += dt * 4;
        if (b->y < TANK_CEIL) t->bubbles[i] = t->bubbles[--t->bubble_count];
    }
    for (int i = 0; i < TANK_MOTES; i++) {
        tank_mote_t *m = &t->motes[i];
        m->ph += dt; m->y -= dt * (1 + m->z * 1.5f); m->x += sinf(m->ph * 0.4f) * dt * 1.5f;
        if (m->y < TANK_CEIL) { m->y = TANK_FLOOR; m->x = rnd(t, 0, TANK_W); }
    }
    for (int i = t->ring_count - 1; i >= 0; i--) {
        tank_ring_t *r = &t->rings[i];
        r->r += dt * (r->local ? 60 : 260);
        if ((r->life -= dt) <= 0) t->rings[i] = t->rings[--t->ring_count];
    }
    for (int i = t->heart_count - 1; i >= 0; i--) {
        tank_heart_t *h = &t->hearts[i];
        h->y -= dt * 14;
        if ((h->life -= dt) <= 0) t->hearts[i] = t->hearts[--t->heart_count];
    }

    int parent = -1;
    for (int i = 0; i < t->pet_count; i++) if (t->pets[i].stage == 2 && t->pets[i].hunger < 30) { parent = i; break; }
    if (t->pet_count < TANK_MAX_PETS && parent >= 0) {
        t->breed_t += gdt;
        if (t->breed_t > BREED_S) {
            t->breed_t = 0;
            tank_fish_t *p = &t->pets[parent], *baby = &t->pets[t->pet_count];
            init_fish(t, baby, p->sp, 0, p->x, p->y);
            baby->hunger = 40; baby->z = p->z;
            add_ring(t, p->x, p->y, 0.6f, true);
            t->event_pet = t->pet_count++;
            ev |= TANK_EV_BABY;
        }
    }
    return ev;
}

float tank_mean_hunger(const tank_t *t) {
    if (!t->pet_count) return 0;
    float s = 0;
    for (int i = 0; i < t->pet_count; i++) s += t->pets[i].hunger;
    return s / t->pet_count;
}

void tank_export(const tank_t *t, tank_save_t *out) {
    memset(out, 0, sizeof(*out));
    out->version = TANK_SAVE_VERSION;
    out->pet_count = t->pet_count;
    out->next_name = t->next_name;
    float school = 0;
    for (int i = 0; i < TANK_SCHOOL; i++) school += t->school[i].hunger;
    out->school_hunger = (uint8_t)(school / TANK_SCHOOL + 0.5f);
    out->breed_t = (uint16_t)clampf(t->breed_t, 0, 65535);
    for (int i = 0; i < t->pet_count; i++) {
        const tank_fish_t *f = &t->pets[i];
        out->pets[i] = (tank_saved_pet_t){f->sp, f->stage, f->eaten, f->name, (uint8_t)(f->hunger + 0.5f),
                                          (uint8_t)(f->seed / (2 * PI_F) * 255)};
    }
}

bool tank_import(tank_t *t, const tank_save_t *in) {
    if (in->version != TANK_SAVE_VERSION || in->pet_count == 0 || in->pet_count > TANK_MAX_PETS) return false;
    for (int i = 0; i < in->pet_count; i++) {
        const tank_saved_pet_t *p = &in->pets[i];
        if (p->sp >= TANK_SP_NEON || p->stage >= TANK_STAGES || p->name >= TANK_NAME_COUNT || p->hunger > 100) return false;
    }
    t->pet_count = in->pet_count;
    t->breed_t = in->breed_t;
    for (int i = 0; i < in->pet_count; i++) {
        const tank_saved_pet_t *p = &in->pets[i];
        tank_fish_t *f = &t->pets[i];
        init_fish(t, f, p->sp, p->stage, rnd(t, 30, TANK_W - 30), rnd(t, TANK_CEIL + 30, TANK_FLOOR - 30));
        f->eaten = p->eaten; f->name = p->name; f->hunger = p->hunger;
        f->seed = p->seed / 255.0f * 2 * PI_F;
    }
    t->next_name = in->next_name;   // init_fish() advanced it; restore the saved value
    for (int i = 0; i < TANK_SCHOOL; i++) t->school[i].hunger = fminf(100, in->school_hunger);
    return true;
}
