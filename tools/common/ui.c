/*
 * ui — a small immediate-mode widget kit on raylib. See ui.h.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 */
#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

ui_theme UI;

static Font g_font, g_bold;
static int g_own_font, g_own_bold;

static int g_cursor_want, g_cursor_now;
static void set_cursor(int c) { g_cursor_want = c; }

/* ids: FNV-1a of the id string, never 0 */
static unsigned hash_id(const char *s) {
    unsigned h = 2166136261u;
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
    return h ? h : 1u;
}

static struct {
    Vector2 mouse;
    int pressed, released, down;
    float wheel;
    unsigned active;            /* widget holding the mouse */
    unsigned text;              /* text field with the keyboard */
    int text_len;
    float drag_y0, drag_v0;
    double last_click;
    unsigned last_click_id;
    /* dropdown popup */
    unsigned popup;
    Rectangle popup_anchor, popup_rect, popup_rect_prev;
    const char *const *popup_items;
    int popup_n, popup_sel;
    Color popup_color;
    unsigned popup_chosen_id;
    int popup_chosen;
    /* drag and drop */
    char payload[64], payload_label[64];
    Color payload_color;
    int dragging, dropped_frame;
    /* tooltip */
    char tip[256];
} S;

static const char *const k_regular[] = {
    "/System/Library/Fonts/SFNS.ttf",
    "/System/Library/Fonts/Supplemental/Verdana.ttf",
    "/usr/share/fonts/TTF/Inter-Regular.ttf",
    "/usr/share/fonts/inter/Inter-Regular.ttf",
    "/usr/share/fonts/TTF/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "C:/Windows/Fonts/segoeui.ttf",
    NULL,
};
static const char *const k_display[] = {
    "/System/Library/Fonts/Supplemental/DIN Alternate Bold.ttf",
    "/System/Library/Fonts/Supplemental/Verdana Bold.ttf",
    "/usr/share/fonts/TTF/Inter-SemiBold.ttf",
    "/usr/share/fonts/inter/Inter-SemiBold.ttf",
    "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
    "C:/Windows/Fonts/segoeuib.ttf",
    NULL,
};

static int load_font(const char *const *paths, Font *f) {
    for (int i = 0; paths[i]; i++) {
        if (!FileExists(paths[i])) continue;
        Font x = LoadFontEx(paths[i], 64, NULL, 0);
        if (x.texture.id == 0 || x.glyphCount == 0) continue;
        GenTextureMipmaps(&x.texture);
        SetTextureFilter(x.texture, TEXTURE_FILTER_TRILINEAR);
        *f = x;
        return 1;
    }
    *f = GetFontDefault();
    return 0;
}

void ui_init(void) {
    g_own_font = load_font(k_regular, &g_font);
    g_own_bold = load_font(k_display, &g_bold);
    if (!g_own_bold && g_own_font) g_bold = g_font;
    UI = (ui_theme){
        .bg = { 18, 19, 23, 255 },
        .panel = { 30, 32, 38, 255 },
        .panel_hi = { 40, 43, 51, 255 },
        .header = { 24, 26, 31, 255 },
        .border = { 52, 56, 66, 255 },
        .text = { 222, 226, 234, 255 },
        .text_dim = { 128, 135, 150, 255 },
        .track = { 50, 54, 63, 255 },
        .knob = { 44, 47, 55, 255 },
        .knob_rim = { 70, 75, 88, 255 },
        .osc = { 92, 196, 255, 255 },
        .filter = { 255, 160, 64, 255 },
        .env = { 120, 230, 140, 255 },
        .lfo = { 214, 120, 255, 255 },
        .fx = { 255, 98, 120, 255 },
        .macro = { 255, 214, 74, 255 },
        .voice = { 150, 170, 255, 255 },
        .accent = { 92, 196, 255, 255 },
        .warn = { 255, 90, 90, 255 },
    };
    S.text_len = 0;
}

void ui_shutdown(void) {
    if (g_own_bold && g_bold.texture.id != g_font.texture.id) UnloadFont(g_bold);
    if (g_own_font) UnloadFont(g_font);
}

Color ui_fade(Color c, float a) {
    c.a = (unsigned char)(c.a * (a < 0 ? 0 : a > 1 ? 1 : a));
    return c;
}

Color ui_mix(Color a, Color b, float t) {
    return (Color){ (unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t),
                    (unsigned char)(a.b + (b.b - a.b) * t), (unsigned char)(a.a + (b.a - a.a) * t) };
}

void ui_begin(void) {
    S.mouse = GetMousePosition();
    S.pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    S.released = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    S.down = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    S.wheel = GetMouseWheelMove();
    S.tip[0] = 0;
    g_cursor_want = MOUSE_CURSOR_DEFAULT;
    S.popup_rect_prev = S.popup ? S.popup_rect : (Rectangle){ 0 };
    if (S.dropped_frame) { S.dropped_frame = 0; S.payload[0] = 0; }
}

int ui_blocked(void) {
    return S.popup && CheckCollisionPointRec(S.mouse, S.popup_rect_prev);
}

int ui_keyboard_taken(void) { return S.text != 0; }

static int hover(Rectangle r) { return !ui_blocked() && CheckCollisionPointRec(S.mouse, r); }

/* ── Text ─────────────────────────────────────────────────────────── */

float ui_text_width(const char *s, float size, int bold) {
    return MeasureTextEx(bold ? g_bold : g_font, s, size, size * 0.02f).x;
}

float ui_text(const char *s, float x, float y, float size, Color c, int bold) {
    DrawTextEx(bold ? g_bold : g_font, s, (Vector2){ roundf(x), roundf(y) }, size, size * 0.02f, c);
    return ui_text_width(s, size, bold);
}

void ui_text_center(const char *s, Rectangle r, float size, Color c, int bold) {
    float w = ui_text_width(s, size, bold);
    ui_text(s, r.x + (r.width - w) / 2, r.y + (r.height - size) / 2, size, c, bold);
}

void ui_text_fit(const char *s, float x, float y, float width, float size, Color c, int bold) {
    if (ui_text_width(s, size, bold) <= width) { ui_text(s, x, y, size, c, bold); return; }
    char buf[256];
    size_t n = strlen(s);
    if (n > sizeof(buf) - 4) n = sizeof(buf) - 4;
    while (n > 0) {
        memcpy(buf, s, n);
        strcpy(buf + n, "...");
        if (ui_text_width(buf, size, bold) <= width) break;
        n--;
    }
    ui_text(buf, x, y, size, c, bold);
}

/* ── Panels ───────────────────────────────────────────────────────── */

#define TITLE_H 24.0f

Rectangle ui_panel(Rectangle r, const char *title, Color accent) {
    DrawRectangleRounded(r, 0.04f, 6, UI.panel);
    DrawRectangleRoundedLinesEx(r, 0.04f, 6, 1.0f, UI.border);
    if (!title) return (Rectangle){ r.x + 8, r.y + 8, r.width - 16, r.height - 16 };
    DrawRectangle((int)r.x + 1, (int)(r.y + TITLE_H), (int)r.width - 2, 1, UI.border);
    DrawRectangle((int)r.x + 10, (int)r.y + 8, 3, (int)TITLE_H - 16, accent);
    ui_text(title, r.x + 19, r.y + 5, 14, UI.text, 1);
    return (Rectangle){ r.x + 8, r.y + TITLE_H + 6, r.width - 16, r.height - TITLE_H - 12 };
}

int ui_panel_toggle(Rectangle r, const char *id, const char *title, Color accent, int *on,
                    const char *drag_payload, Rectangle *content) {
    int res = 0;
    DrawRectangleRounded(r, 0.04f, 6, UI.panel);
    DrawRectangleRoundedLinesEx(r, 0.04f, 6, 1.0f, UI.border);
    DrawRectangle((int)r.x + 1, (int)(r.y + TITLE_H), (int)r.width - 2, 1, UI.border);
    Rectangle pw = { r.x + 6, r.y + 4, 16, 16 };
    if (on) {
        int h = hover(pw);
        if (h && S.pressed && !S.active) { *on = !*on; res = UI_CHANGED; }
        DrawCircle((int)(pw.x + 8), (int)(pw.y + 8), 6.5f, *on ? accent : UI.track);
        DrawCircle((int)(pw.x + 8), (int)(pw.y + 8), 3.0f, *on ? ui_mix(accent, WHITE, 0.6f) : UI.panel);
        if (h) ui_tooltip(*on ? "Turn off" : "Turn on");
    } else {
        DrawRectangle((int)r.x + 10, (int)r.y + 8, 3, (int)TITLE_H - 16, accent);
    }
    Color tc = (!on || *on) ? UI.text : UI.text_dim;
    ui_text(title, r.x + 27, r.y + 5, 14, tc, 1);
    if (drag_payload) {
        Rectangle handle = { r.x + 26, r.y, ui_text_width(title, 14, 1) + 8, TITLE_H };
        unsigned hid = hash_id(id);
        if (hover(handle)) {
            set_cursor(MOUSE_CURSOR_POINTING_HAND);
            ui_tooltip("Drag onto a knob to modulate it");
            if (S.pressed && !S.active) { S.active = hid; }
        }
        if (S.active == hid && S.down && !S.dragging &&
            (fabsf(GetMouseDelta().x) + fabsf(GetMouseDelta().y)) > 0.0f)
            ui_drag_begin(drag_payload, title, accent);
    }
    (void)id;
    if (content) *content = (Rectangle){ r.x + 8, r.y + TITLE_H + 6, r.width - 16, r.height - TITLE_H - 12 };
    return res;
}

/* ── Knobs ────────────────────────────────────────────────────────── */

#define KNOB_START (0.75f * PI)
#define KNOB_SWEEP (1.5f * PI)

static void arc(Vector2 c, float radius, float thick, float a0, float a1, Color col) {
    if (a1 < a0) { float t = a0; a0 = a1; a1 = t; }
    DrawRing(c, radius - thick, radius, a0 * RAD2DEG, a1 * RAD2DEG, 48, col);
}

static int knob_drag(unsigned id, Rectangle hit, float *v, float lo, float hi, float def, float sens) {
    int res = 0;
    int h = hover(hit);
    if (h && S.pressed && !S.active && !S.dragging) {
        double now = GetTime();
        if (S.last_click_id == id && now - S.last_click < 0.3) {
            *v = def;
            res |= UI_CHANGED | UI_COMMIT;
            S.last_click_id = 0;
        } else {
            S.active = id;
            S.drag_y0 = S.mouse.y;
            S.drag_v0 = *v;
            S.last_click = now;
            S.last_click_id = id;
        }
    }
    if (S.active == id) {
        if (S.down) {
            float fine = (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) ? 0.15f : 1.0f;
            float nv = S.drag_v0 + (S.drag_y0 - S.mouse.y) / sens * (hi - lo) * fine;
            if (fine < 1.0f) {   /* re-anchor so switching modes doesn't jump */
                S.drag_v0 = nv;
                S.drag_y0 = S.mouse.y;
            }
            nv = nv < lo ? lo : nv > hi ? hi : nv;
            if (nv != *v) { *v = nv; res |= UI_CHANGED; }
        }
        if (S.released || !S.down) {
            S.active = 0;
            if (S.drag_v0 != *v || S.mouse.y != S.drag_y0) res |= UI_COMMIT;
        }
    } else if (h && S.wheel != 0.0f && !S.active) {
        float nv = *v + S.wheel * 0.01f * (hi - lo);
        nv = nv < lo ? lo : nv > hi ? hi : nv;
        if (nv != *v) { *v = nv; res |= UI_CHANGED | UI_COMMIT; }
    }
    if (S.dragging && S.released && h) res |= UI_DROPPED;
    return res;
}

int ui_knob(const char *id, Rectangle r, float *norm, float def, const char *label, const char *value,
            Color accent, const ui_mod_ring *rings, int nrings) {
    unsigned hid = hash_id(id);
    float size = fminf(r.width, r.height - 26);
    Vector2 c = { r.x + r.width / 2, r.y + size / 2 + 2 };
    float rad = size / 2 - 2;
    int res = knob_drag(hid, r, norm, 0.0f, 1.0f, def, 180.0f);
    int h = hover(r), act = S.active == hid;
    /* track and value arc */
    arc(c, rad, 3.0f, KNOB_START, KNOB_START + KNOB_SWEEP, UI.track);
    float a = KNOB_START + KNOB_SWEEP * *norm;
    float a0 = def > 0.45f && def < 0.55f ? KNOB_START + KNOB_SWEEP * 0.5f : KNOB_START;   /* bipolar from centre */
    arc(c, rad, 3.0f, a0, a, accent);
    /* modulation rings, inside */
    for (int i = 0; i < nrings && i < 4; i++) {
        float rr = rad - 5 - i * 4;
        float m0 = *norm, m1 = *norm + rings[i].amount;
        m1 = m1 < 0 ? 0 : m1 > 1 ? 1 : m1;
        arc(c, rr, 2.5f, KNOB_START + KNOB_SWEEP * m0, KNOB_START + KNOB_SWEEP * m1, rings[i].color);
    }
    /* body */
    float body = rad - 6 - (nrings > 0 ? 4 * (nrings < 4 ? nrings : 4) : 0);
    if (body < 6) body = 6;
    if (S.dragging && h) DrawCircleV(c, body + 3, ui_fade(WHITE, 0.25f));
    DrawCircleV(c, body, act || h ? UI.panel_hi : UI.knob);
    DrawCircleLinesV(c, body, UI.knob_rim);
    Vector2 tip = { c.x + cosf(a) * (body - 1), c.y + sinf(a) * (body - 1) };
    Vector2 in = { c.x + cosf(a) * body * 0.35f, c.y + sinf(a) * body * 0.35f };
    DrawLineEx(in, tip, 2.0f, UI.text);
    /* label or value */
    Rectangle lr = { r.x - 6, r.y + size + 4, r.width + 12, 14 };
    if ((h || act) && value) ui_text_center(value, lr, 12, accent, 0);
    else if (label) {
        float w = ui_text_width(label, 12, 0);
        if (w <= lr.width) ui_text_center(label, lr, 12, UI.text_dim, 0);
        else ui_text_fit(label, lr.x, lr.y + 1, lr.width, 12, UI.text_dim, 0);
    }
    if (h && !act && label) {
        char t[160];
        snprintf(t, sizeof(t), "%s: %s", label, value ? value : "");
        ui_tooltip(t);
    }
    if (h || act) set_cursor(MOUSE_CURSOR_RESIZE_NS);
    return res;
}

int ui_slider_bipolar(const char *id, Rectangle r, float *v, Color accent) {
    unsigned hid = hash_id(id);
    int res = knob_drag(hid, r, v, -1.0f, 1.0f, 0.0f, 150.0f);
    float cy = r.y + r.height / 2, cx = r.x + r.width / 2;
    DrawRectangleRounded((Rectangle){ r.x, cy - 3, r.width, 6 }, 1.0f, 4, UI.track);
    float x = cx + *v * r.width / 2;
    DrawRectangleRec((Rectangle){ fminf(cx, x), cy - 3, fabsf(x - cx), 6 }, accent);
    DrawRectangle((int)cx, (int)cy - 5, 1, 10, UI.text_dim);
    DrawCircle((int)x, (int)cy, 5, hover(r) || S.active == hid ? WHITE : UI.text);
    if (hover(r) || S.active == hid) set_cursor(MOUSE_CURSOR_RESIZE_NS);
    return res;
}

/* ── Buttons and choices ──────────────────────────────────────────── */

int ui_button(const char *id, Rectangle r, const char *text, int highlighted) {
    (void)id;
    int h = hover(r) && !S.active;
    Color bg = highlighted ? ui_fade(UI.accent, 0.35f) : h ? UI.panel_hi : UI.knob;
    DrawRectangleRounded(r, 0.25f, 4, bg);
    DrawRectangleRoundedLinesEx(r, 0.25f, 4, 1.0f, highlighted ? UI.accent : UI.border);
    ui_text_center(text, r, 13, UI.text, 0);
    return h && S.pressed && !S.dragging;
}

int ui_segmented(const char *id, Rectangle r, const char *const *labels, int n, int *sel, Color accent) {
    (void)id;
    int res = 0;
    float w = r.width / n;
    DrawRectangleRounded(r, 0.25f, 4, UI.knob);
    for (int i = 0; i < n; i++) {
        Rectangle c = { r.x + i * w, r.y, w, r.height };
        int h = hover(c) && !S.active;
        if (i == *sel) DrawRectangleRounded((Rectangle){ c.x + 1, c.y + 1, c.width - 2, c.height - 2 }, 0.25f, 4,
                                            ui_fade(accent, 0.3f));
        else if (h) DrawRectangleRounded(c, 0.25f, 4, UI.panel_hi);
        ui_text_center(labels[i], c, 12, i == *sel ? UI.text : UI.text_dim, i == *sel);
        if (h && S.pressed && i != *sel) { *sel = i; res = UI_CHANGED; }
    }
    DrawRectangleRoundedLinesEx(r, 0.25f, 4, 1.0f, UI.border);
    return res;
}

int ui_dropdown(const char *id, Rectangle r, const char *const *items, int n, int *sel, Color accent) {
    unsigned hid = hash_id(id);
    int res = 0;
    if (S.popup_chosen_id == hid) {
        if (S.popup_chosen != *sel) { *sel = S.popup_chosen; res = UI_CHANGED; }
        S.popup_chosen_id = 0;
    }
    int h = hover(r) && !S.active;
    DrawRectangleRounded(r, 0.25f, 4, h ? UI.panel_hi : UI.knob);
    DrawRectangleRoundedLinesEx(r, 0.25f, 4, 1.0f, S.popup == hid ? accent : UI.border);
    const char *t = (*sel >= 0 && *sel < n) ? items[*sel] : "-";
    ui_text_fit(t, r.x + 8, r.y + (r.height - 13) / 2, r.width - 26, 13, UI.text, 0);
    float ax = r.x + r.width - 12, ay = r.y + r.height / 2;
    DrawTriangle((Vector2){ ax - 4, ay - 2 }, (Vector2){ ax, ay + 3 }, (Vector2){ ax + 4, ay - 2 }, UI.text_dim);
    if (h && S.pressed && !S.dragging) {
        if (S.popup == hid) S.popup = 0;
        else {
            S.popup = hid;
            S.popup_anchor = r;
            S.popup_items = items;
            S.popup_n = n;
            S.popup_sel = *sel;
            S.popup_color = accent;
            S.pressed = 0;   /* this click opened it */
        }
    }
    if (S.popup == hid) {   /* keep the pointers current for ui_end */
        S.popup_items = items;
        S.popup_anchor = r;
    }
    return res;
}

int ui_stepper(const char *id, Rectangle r, int *v, int lo, int hi, const char *label, const char *fmt) {
    (void)id;
    int res = 0;
    if (label) ui_text_center(label, (Rectangle){ r.x, r.y, r.width, 14 }, 11, UI.text_dim, 0);
    Rectangle b = { r.x, r.y + (label ? 16 : 0), r.width, r.height - (label ? 16 : 0) };
    DrawRectangleRounded(b, 0.25f, 4, UI.knob);
    DrawRectangleRoundedLinesEx(b, 0.25f, 4, 1.0f, UI.border);
    Rectangle m = { b.x, b.y, 18, b.height }, p = { b.x + b.width - 18, b.y, 18, b.height };
    char t[32];
    snprintf(t, sizeof(t), fmt ? fmt : "%d", *v);
    ui_text_center(t, b, 13, UI.text, 0);
    ui_text_center("-", m, 14, hover(m) ? UI.text : UI.text_dim, 1);
    ui_text_center("+", p, 14, hover(p) ? UI.text : UI.text_dim, 1);
    if (S.pressed && !S.active) {
        if (hover(m) && *v > lo) { (*v)--; res = UI_CHANGED | UI_COMMIT; }
        if (hover(p) && *v < hi) { (*v)++; res = UI_CHANGED | UI_COMMIT; }
    }
    if (hover(b) && S.wheel != 0.0f) {
        int nv = *v + (S.wheel > 0 ? 1 : -1);
        if (nv >= lo && nv <= hi) { *v = nv; res = UI_CHANGED | UI_COMMIT; }
    }
    return res;
}

int ui_tabs(const char *id, Rectangle r, const char *const *labels, int n, int *sel) {
    (void)id;
    int res = 0;
    float x = r.x;
    for (int i = 0; i < n; i++) {
        float w = ui_text_width(labels[i], 14, 1) + 28;
        Rectangle t = { x, r.y, w, r.height };
        int h = hover(t);
        ui_text_center(labels[i], t, 14, i == *sel ? UI.text : h ? UI.text : UI.text_dim, 1);
        if (i == *sel) DrawRectangle((int)t.x + 8, (int)(t.y + t.height - 3), (int)t.width - 16, 3, UI.accent);
        if (h && S.pressed && !S.active && i != *sel) { *sel = i; res = UI_CHANGED; }
        x += w;
    }
    return res;
}

int ui_textbox(const char *id, Rectangle r, char *buf, int size) {
    unsigned hid = hash_id(id);
    int res = 0, h = hover(r);
    if (S.pressed) {
        if (h && S.text != hid) { S.text = hid; }
        else if (!h && S.text == hid) { S.text = 0; res = UI_COMMIT; }
    }
    if (S.text == hid) {
        int len = (int)strlen(buf), c;
        while ((c = GetCharPressed()) > 0)
            if (c >= 32 && c < 127 && len < size - 1) { buf[len++] = (char)c; buf[len] = 0; res |= UI_CHANGED; }
        if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && len > 0) {
            buf[--len] = 0;
            res |= UI_CHANGED;
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_ESCAPE)) {
            S.text = 0;
            res |= UI_COMMIT;
        }
    }
    int focus = S.text == hid;
    DrawRectangleRounded(r, 0.25f, 4, focus ? UI.bg : UI.knob);
    DrawRectangleRoundedLinesEx(r, 0.25f, 4, 1.0f, focus ? UI.accent : UI.border);
    float w = ui_text(buf, r.x + 8, r.y + (r.height - 14) / 2, 14, UI.text, 0);
    if (focus && fmod(GetTime(), 1.0) < 0.55)
        DrawRectangle((int)(r.x + 9 + w), (int)r.y + 5, 1, (int)r.height - 10, UI.text);
    if (h) set_cursor(MOUSE_CURSOR_IBEAM);
    return res;
}

/* ── Drag and drop, tooltips, popups ──────────────────────────────── */

void ui_drag_begin(const char *payload, const char *label, Color c) {
    snprintf(S.payload, sizeof(S.payload), "%s", payload);
    snprintf(S.payload_label, sizeof(S.payload_label), "%s", label);
    S.payload_color = c;
    S.dragging = 1;
    S.active = 0;
}

void ui_drag_source(const char *id, Rectangle r, const char *payload, const char *label, Color c) {
    unsigned hid = hash_id(id);
    int h = hover(r);
    DrawRectangleRounded(r, 0.5f, 6, h || S.active == hid ? ui_fade(c, 0.45f) : ui_fade(c, 0.2f));
    DrawRectangleRoundedLinesEx(r, 0.5f, 6, 1.0f, ui_fade(c, 0.8f));
    ui_text_center(label, r, 11, UI.text, 1);
    if (h) {
        set_cursor(MOUSE_CURSOR_POINTING_HAND);
        ui_tooltip("Drag onto a knob to modulate it");
        if (S.pressed && !S.active && !S.dragging) S.active = hid;
    }
    if (S.active == hid && S.down && !S.dragging && !CheckCollisionPointRec(S.mouse, r))
        ui_drag_begin(payload, label, c);
}

const char *ui_drag_payload(void) { return S.payload[0] ? S.payload : NULL; }
int ui_dragging(void) { return S.dragging; }

void ui_tooltip(const char *s) {
    if (!S.dragging && !S.active) snprintf(S.tip, sizeof(S.tip), "%s", s);
}

void ui_end(void) {
    /* the dropdown list */
    if (S.popup) {
        float ih = 22;
        Rectangle a = S.popup_anchor;
        float w = a.width;
        for (int i = 0; i < S.popup_n; i++) {
            float tw = ui_text_width(S.popup_items[i], 13, 0) + 24;
            if (tw > w) w = tw;
        }
        Rectangle pr = { a.x, a.y + a.height + 2, w, ih * S.popup_n + 6 };
        if (pr.y + pr.height > GetScreenHeight()) pr.y = a.y - pr.height - 2;
        S.popup_rect = pr;
        DrawRectangleRounded((Rectangle){ pr.x + 3, pr.y + 4, pr.width, pr.height }, 0.06f, 4, ui_fade(BLACK, 0.4f));
        DrawRectangleRounded(pr, 0.06f, 4, UI.panel_hi);
        DrawRectangleRoundedLinesEx(pr, 0.06f, 4, 1.0f, UI.border);
        int clicked_inside = 0;
        for (int i = 0; i < S.popup_n; i++) {
            Rectangle it = { pr.x + 3, pr.y + 3 + i * ih, pr.width - 6, ih };
            int h = CheckCollisionPointRec(S.mouse, it);
            if (h || i == S.popup_sel) DrawRectangleRounded(it, 0.2f, 4, h ? ui_fade(S.popup_color, 0.3f) : UI.knob);
            ui_text(S.popup_items[i], it.x + 8, it.y + 4, 13, i == S.popup_sel ? S.popup_color : UI.text, 0);
            if (h && S.pressed) {
                S.popup_chosen_id = S.popup;
                S.popup_chosen = i;
                clicked_inside = 1;
            }
        }
        if (S.pressed && !clicked_inside && !CheckCollisionPointRec(S.mouse, S.popup_anchor)) S.popup = 0;
        else if (clicked_inside) S.popup = 0;
        if (IsKeyPressed(KEY_ESCAPE)) S.popup = 0;
    }
    /* the carried payload */
    if (S.dragging) {
        float w = ui_text_width(S.payload_label, 13, 1) + 16;
        Rectangle r = { S.mouse.x + 12, S.mouse.y + 8, w, 22 };
        DrawRectangleRounded(r, 0.3f, 4, ui_fade(S.payload_color, 0.85f));
        ui_text_center(S.payload_label, r, 13, BLACK, 1);
        if (S.released || !S.down) { S.dragging = 0; S.dropped_frame = 1; }
    }
    if (S.released && !S.dragging) S.active = S.active && S.down ? S.active : 0;
    if (g_cursor_want != g_cursor_now) { SetMouseCursor(g_cursor_want); g_cursor_now = g_cursor_want; }
    /* tooltip */
    if (S.tip[0]) {
        float w = ui_text_width(S.tip, 12, 0) + 14;
        float x = S.mouse.x + 14, y = S.mouse.y + 18;
        if (x + w > GetScreenWidth()) x = GetScreenWidth() - w - 4;
        if (y + 22 > GetScreenHeight()) y = S.mouse.y - 26;
        DrawRectangleRounded((Rectangle){ x, y, w, 20 }, 0.3f, 4, ui_fade(BLACK, 0.85f));
        ui_text(S.tip, x + 7, y + 4, 12, UI.text, 0);
    }
}
