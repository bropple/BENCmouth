/*
 * BENCmouth - the engine's size on the target, for `make mcu`
 *
 * The engine is opaque and its size is a property of the target's types and
 * alignment, so the only honest way to know it on a Cortex-M is to ask that
 * compiler. This is compiled with the microcontroller flags and never linked or
 * run: `make mcu` reads the two array sizes back out of the object with nm. The
 * first is what the engine is; the second is what bm_engine_storage reserves,
 * which is what a firmware actually allocates.
 */
#include "../src/core/bm_engine.c"

char bm_mcu_engine[sizeof(struct bm_engine)];
char bm_mcu_storage[sizeof(bm_engine_storage)];
