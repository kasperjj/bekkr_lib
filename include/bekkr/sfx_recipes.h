/*
 * Synthesized sound effect recipes for bk_sfx: small patches that need
 * no samples, for prototypes, demos and games with a synthesized look.
 *
 * Copyright (c) 2026 Kasper Jeppe Jeppesen. MIT License, see LICENSE.
 *
 * Each recipe is a note-driven patch (oscillators, noise, filters and
 * envelopes): the note sets the pitch where pitch matters, the velocity
 * the level. bk_sfx_recipe_def gives settings that suit it (key, level,
 * length, priority, whether it is musical or placed), to adjust:
 *
 *   const bk_unit_class *coin = bk_sfx_recipe_build(BK_SFX_COIN);
 *   bk_sfx_def d = bk_sfx_recipe_def(BK_SFX_COIN, coin);
 *   bk_sfx_add(builder, "coin", &d);
 *   ... after the sfx class is freed: bk_sfx_recipe_free(coin);
 *
 *   coin       two bright square notes, a fourth apart (pickups); musical
 *   laser      a saw sweeping two octaves down
 *   jump       a square sliding up
 *   blip       a short soft triangle ping (UI); musical
 *   footstep   a dull noise tick, band-passed
 *   hit        a dropping thump with a noisy smack (impacts, damage)
 *   explosion  a low noise roar closing down over a sinking sub
 */
#ifndef BEKKR_SFX_RECIPES_H
#define BEKKR_SFX_RECIPES_H

#include "bekkr/sfx.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bk_sfx_recipe {
    BK_SFX_COIN = 0,
    BK_SFX_LASER,
    BK_SFX_JUMP,
    BK_SFX_BLIP,
    BK_SFX_FOOTSTEP,
    BK_SFX_HIT,
    BK_SFX_EXPLOSION,
    BK_SFX_NUM_RECIPES
} bk_sfx_recipe;

/* A new voice class for the recipe, or NULL. Free it with
 * bk_sfx_recipe_free once nothing uses it. */
const bk_unit_class *bk_sfx_recipe_build(bk_sfx_recipe r);
void bk_sfx_recipe_free(const bk_unit_class *voice);
/* Settings that suit the recipe, playing `voice`. */
bk_sfx_def bk_sfx_recipe_def(bk_sfx_recipe r, const bk_unit_class *voice);
/* Its name ("coin", ...), or NULL. */
const char *bk_sfx_recipe_name(bk_sfx_recipe r);

#ifdef __cplusplus
}
#endif

#endif /* BEKKR_SFX_RECIPES_H */
