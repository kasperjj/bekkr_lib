/*
 * ui — a small immediate-mode widget kit on raylib, for bekkr's tools.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Call ui_begin() after BeginDrawing and ui_end() before EndDrawing;
 * widgets draw themselves and report what the user did. Widgets are
 * told apart by an id string (unique per frame). Popups (dropdown
 * lists, tooltips) are drawn last, over everything.
 *
 * Knobs work in normalized units (0 .. 1), so log and enum params feel
 * right: convert with bk_param_to_normalized / bk_param_from_normalized.
 * Drag up / down to turn (shift: fine), wheel to nudge, double-click to
 * reset. A knob reports UI_CHANGED while it moves and UI_COMMIT when the
 * gesture ends (one undo step per gesture).
 *
 * Drag and drop: ui_drag_begin() starts carrying a payload (e.g. a
 * modulation source); a knob it is dropped on reports UI_DROPPED and
 * ui_drag_payload() says what it was.
 */
#ifndef BEKKR_TOOLS_UI_H
#define BEKKR_TOOLS_UI_H

#include "raylib.h"

#define UI_CHANGED 1
#define UI_COMMIT  2
#define UI_DROPPED 4

typedef struct ui_theme {
    Color bg, panel, panel_hi, header, border, text, text_dim, track, knob, knob_rim;
    Color osc, filter, env, lfo, fx, macro, voice, accent, warn;
} ui_theme;

extern ui_theme UI;

/* Loads fonts (system fonts if found, else raylib's) and sets the theme. */
void ui_init(void);
void ui_shutdown(void);
void ui_begin(void);
void ui_end(void);

/* Text: `bold` picks the display face. Returns the width drawn. */
float ui_text(const char *s, float x, float y, float size, Color c, int bold);
float ui_text_width(const char *s, float size, int bold);
/* Centred in r horizontally (and vertically if `vcenter`). */
void ui_text_center(const char *s, Rectangle r, float size, Color c, int bold);
/* Shortened with "…" to fit `width`. */
void ui_text_fit(const char *s, float x, float y, float width, float size, Color c, int bold);

/* A panel with a title strip in `accent`; returns the content area. */
Rectangle ui_panel(Rectangle r, const char *title, Color accent);
/* Like ui_panel, with a power toggle at the left of the title: *on
 * flips when clicked; returns UI_CHANGED when it did. The title strip
 * (minus the toggle) is a drag handle for `drag_payload` if not NULL. */
int ui_panel_toggle(Rectangle r, const char *id, const char *title, Color accent, int *on,
                    const char *drag_payload, Rectangle *content);

typedef struct ui_mod_ring {
    float amount;   /* -1 .. 1 */
    Color color;
} ui_mod_ring;

/* A knob: *norm in 0 .. 1, `def` its default; label below, value text
 * on hover / drag. `rings` are modulation amounts drawn around it. */
int ui_knob(const char *id, Rectangle r, float *norm, float def, const char *label, const char *value,
            Color accent, const ui_mod_ring *rings, int nrings);
/* A bipolar slider (-1 .. 1), e.g. a modulation amount. */
int ui_slider_bipolar(const char *id, Rectangle r, float *v, Color accent);

int ui_button(const char *id, Rectangle r, const char *text, int highlighted);
/* Choice among `n` labels side by side; returns UI_CHANGED. */
int ui_segmented(const char *id, Rectangle r, const char *const *labels, int n, int *sel, Color accent);
/* A dropdown: shows items[*sel]; the list opens over everything. */
int ui_dropdown(const char *id, Rectangle r, const char *const *items, int n, int *sel, Color accent);
/* - value + with a label above. */
int ui_stepper(const char *id, Rectangle r, int *v, int lo, int hi, const char *label, const char *fmt);
/* Tabs across r; returns UI_CHANGED. */
int ui_tabs(const char *id, Rectangle r, const char *const *labels, int n, int *sel);
/* A one-line text field; returns UI_COMMIT on Enter. */
int ui_textbox(const char *id, Rectangle r, char *buf, int size);

/* Drag and drop. */
void ui_drag_begin(const char *payload, const char *label, Color c);
/* A pill that starts carrying `payload` when dragged. */
void ui_drag_source(const char *id, Rectangle r, const char *payload, const char *label, Color c);
const char *ui_drag_payload(void);   /* while dragging, or the frame it drops */
int  ui_dragging(void);

/* A hint shown near the mouse at the end of the frame. */
void ui_tooltip(const char *s);
/* Nonzero if a popup covers the mouse (widgets under it ignore it). */
int ui_blocked(void);
/* Nonzero while a widget holds the mouse or the keyboard (text entry). */
int ui_keyboard_taken(void);

Color ui_fade(Color c, float a);
Color ui_mix(Color a, Color b, float t);

#endif /* BEKKR_TOOLS_UI_H */
