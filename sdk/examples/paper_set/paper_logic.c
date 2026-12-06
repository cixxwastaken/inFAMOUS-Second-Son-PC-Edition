/* Paper's logic that needs no game (paper_logic.h). */
#include "paper_logic.h"

/* neon's slot, its setup role, Paper's slot (LaserPowerUnused1..5) */
static const int kMap[5][3] = {
    {85, 2, 114},   /* dash */
    {90, 10, 115},  /* bolt */
    {99, 11, 116},  /* grenade */
    {106, 12, 117}, /* missile */
    {112, 13, 118}, /* Karma Bomb */
};

int PaperSlotFor(int neon_slot, int role) {
    for (int i = 0; i < 5; ++i) {
        if (kMap[i][0] == neon_slot && kMap[i][1] == role) {
            return kMap[i][2];
        }
    }
    return -1;
}

int PaperNeonSlotOf(int paper_slot) {
    for (int i = 0; i < 5; ++i) {
        if (kMap[i][2] == paper_slot) {
            return kMap[i][0];
        }
    }
    return -1;
}

int PaperUsesNeonSlotId(int paper_slot) {
    return paper_slot == 116 || paper_slot == 118;
}

void PaperKeyEdges(PaperKeys* k, int f3_down, int f4_down, int* f3_pressed, int* f4_pressed) {
    *f3_pressed = f3_down && !k->f3_was;
    *f4_pressed = f4_down && !k->f4_was;
    k->f3_was = f3_down != 0;
    k->f4_was = f4_down != 0;
}

int PaperOnF3(PaperState* s) {
    if (s->unlocked) {
        return 0;
    }
    s->unlocked = 1;
    return 1;
}

int PaperOnF4(PaperState* s, int current_set) {
    if (!s->unlocked) {
        return -1;
    }
    if (current_set != PAPER_SET) {
        s->previous_set = current_set;
        return PAPER_SET;
    }
    return s->previous_set >= 0 ? s->previous_set : 1;
}
