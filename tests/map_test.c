/* SPDX-License-Identifier: GPL-3.0-only */
/* The notes' settings, driven through the panel's own code: which settings a note reads, chance, COPY, back to normal, undo,
 * the slots (and what comes back after a restart), MORPH, the factory sounds. */
#define main fw_main
#include "../firmware/src/dinghy.c"
#undef main
static uint32_t bad, n;
#define CHECK(c, ...) do { n++; if (!(c) && bad++ < 12u) { printf("  FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int same(const map_t *a, const map_t *b) { return !memcmp(a, b, sizeof *a); }
int main(void)
{
    /* every MIDI note reads settings of its own pitch class; the sixty read their own */
    for (int32_t i = 0; i < 128; i++) { uint32_t k = key_index(i); CHECK(k < NKEY && (k + KEY0) % 12u == (uint32_t)i % 12u && (i < KEY0 || i >= KEY0 + 60 || k == (uint32_t)(i - KEY0)), "note %d reads %u", i, k); }
    /* every key in every scale and key: it plays a note of the scale, and reads that note's settings */
    for (uint32_t sc = 0; sc < SCALE_COUNT; sc++)
        for (uint32_t key = 0; key < 12u; key++) {
            set.scale = (uint8_t)sc; set.key = (uint8_t)key;
            scale_apply();
            for (int32_t i = 17; i < 92; i++) CHECK(key_in(step_key(note_step(i))), "scale %u key %u: key %d plays a dark note", sc, key, i);
            for (uint32_t i = 0; i < NKEY; i++) { sel_key = (uint8_t)i; sel_settle(); CHECK(sel_key < NKEY && key_in(sel_key), "scale %u: the chosen note is dark", sc); }
        }
    /* chance: in range; one octave leaves the others; undo and undo again */
    map_flat(0, NKEY);
    map_t flat = map, x;
    uint32_t off = 0, much = 0;
    for (uint32_t r = 0; r < 400u; r++) {
        fm1_ms += 13u;
        map_chance(24, 12);
        CHECK(map_ok(&map), "chance out of range");
        for (uint32_t i = 0; i < NKEY; i++) if (i < 24u || i >= 36u) CHECK(!memcmp(&map.k[i], &flat.k[i], sizeof(nkey_t)), "chance in octave 3 touched %u", i);
            else { int32_t t = map.k[i].tune < 0 ? -map.k[i].tune : map.k[i].tune; off += t <= 15; much += t > 30; }
        x = map;
        map_undo_swap(); map_undo_swap();
        CHECK(same(&map, &x), "undo twice is not where it was");
        map_flat(0, NKEY);
    }
    printf("  chance: %u %% within 15 cents, %u %% over 30\n", off / 48u, much / 48u);
    CHECK(off / 48u > 45u && much / 48u > 8u, "chance: not mostly a little off");
    /* COPY */
    map_chance(0, NKEY);
    x = map;
    map_copy(1);
    for (uint32_t i = 0; i < NKEY; i++) CHECK(!memcmp(&map.k[i], &x.k[12u + i % 12u], sizeof(nkey_t)), "copy: %u", i);
    map_undo_swap();
    CHECK(same(&map, &x), "copy, undone");
    /* the slots, and a restart */
    set.scale = 2; set.key = 0; scale_apply();
    preset_load(4);
    slots.magic = SCD_MAGIC;
    map_t kept[SLOTS];
    for (uint32_t i = 0; i < SLOTS; i++) { fm1_ms += 77u; map_chance(0, NKEY); kept[i] = map; slot_now = (uint8_t)i; CHECK(!store_save(), "save %u", i); }
    map_flat(0, NKEY);
    memset(&slots, 0, sizeof slots);
    preset_load(0);
    store_load();
    for (uint32_t i = 0; i < SLOTS; i++) CHECK(slots.used[i] == 1u && same(&slots.m[i], &kept[i]), "slot %u after a restart", i);
    CHECK(same(&map, &kept[SLOTS - 1u]) && preset == 4u && slot_now == SLOTS - 1u, "it does not start as it was saved");
    /* a damaged slot is empty, not garbage */
    slots.m[2].k[5].tune = 99;
    blob_save(0, &slots, sizeof slots);
    store_load();
    CHECK(!slots.used[2] && slots.used[3], "a damaged slot");
    /* MORPH: both ends exact, always in range, never a jump, in about its TIME */
    for (uint32_t t = 0; t <= 100u; t += 25u) {
        slot_now = 0; mo_to = 1; mo_time = (uint8_t)t; morph_rest();
        morph_poll(fm1_ms);
        mo_at = 100;
        uint32_t ms = 0, want = mo_ms();
        map = slots.m[0];
        while (mo_pos != 65536 && ms < 200000u) {
            x = map; fm1_ms += 3u; ms += 3u; morph_poll(fm1_ms);
            CHECK(map_ok(&map), "morph out of range");
            if (want > 2000u) for (uint32_t i = 0; i < NKEY; i++) { int32_t d = map.k[i].tune - x.k[i].tune; CHECK(d >= -2 && d <= 2, "morph jumps by %d", (int)d); }
        }
        CHECK(same(&map, &slots.m[1]), "morph does not arrive");
        CHECK(ms + 9u >= want && ms <= want + want / 50u + 9u, "morph took %u ms, not %u", ms, want);
        mo_at = 0;
        while (mo_pos && ms < 400000u) { fm1_ms += 3u; ms += 3u; morph_poll(fm1_ms); }
        CHECK(same(&map, &slots.m[0]), "morph does not come back");
    }
    for (uint32_t p = 0; p < FACTORY; p++) { preset_load((uint8_t)p); CHECK(patch_ok((const patch_t *)&pat), "factory %u: a value out of range", p + 1u); }
    printf("  %u checks, %u bad\n", n, bad);
    return bad != 0;
}
