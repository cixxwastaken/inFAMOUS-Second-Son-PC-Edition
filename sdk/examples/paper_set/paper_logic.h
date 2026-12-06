/* Paper's logic that needs no game: the slot map and the F3 / F4 keys (tests/paper/test_paper_logic.c). */
#ifndef PAPER_LOGIC_H
#define PAPER_LOGIC_H

#define PAPER_SET 5 /* the set enum's "Unused" (name index 5118); Steel's id 2 stays free */
#define PAPER_SET_BIT (1u << PAPER_SET)

/* Paper's slot for neon's slot and role (85/2 dash, 90/10 bolt, 99/11 grenade, 106/12 missile, 112/13 Karma Bomb ->
 * 114..118), else -1. */
int PaperSlotFor(int neon_slot, int role);
/* the inverse: 114..118 -> neon's slot, else -1 */
int PaperNeonSlotOf(int paper_slot);
/* 1 for the Paper slots whose power object must carry neon's slot id: the grenade (116) and the Karma Bomb (118),
 * which the game's scripts spawn only for neon's slot ids (99, 112); else 0 */
int PaperUsesNeonSlotId(int paper_slot);

typedef struct PaperKeys {
    int f3_was, f4_was;
} PaperKeys;
/* sets *f3_pressed / *f4_pressed to 1 only on the frame a key goes down (a held key is one press) */
void PaperKeyEdges(PaperKeys* k, int f3_down, int f4_down, int* f3_pressed, int* f4_pressed);

typedef struct PaperState {
    int unlocked;
    int previous_set; /* -1 when none */
} PaperState;
/* unlocks Paper; 1 if that changed anything */
int PaperOnF3(PaperState* s);
/* the set to switch to, or -1 for nothing: -1 while locked; PAPER_SET when not on Paper (remembering current_set);
 * else the previous set, or 1 (smoke) when there is none */
int PaperOnF4(PaperState* s, int current_set);

#endif
