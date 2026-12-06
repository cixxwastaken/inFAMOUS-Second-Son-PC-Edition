/* Paper's logic (sdk/examples/paper_set/paper_logic.c): build\bin\sspc_paper_tests.exe, exit code = failed checks. */
#include <stdio.h>

#include "paper_logic.h"

static int g_checks, g_failed;
#define CHECK(cond)                                                       \
    do {                                                                  \
        ++g_checks;                                                       \
        if (!(cond)) {                                                    \
            ++g_failed;                                                   \
            printf("FAILED line %d: %s\n", __LINE__, #cond);              \
        }                                                                 \
    } while (0)

int main(void) {
    CHECK(PaperSlotFor(85, 2) == 114 && PaperSlotFor(90, 10) == 115 && PaperSlotFor(99, 11) == 116);
    CHECK(PaperSlotFor(106, 12) == 117 && PaperSlotFor(112, 13) == 118);
    CHECK(PaperSlotFor(90, 12) == -1 && PaperSlotFor(26, 10) == -1 && PaperSlotFor(114, 2) == -1);
    CHECK(PaperNeonSlotOf(114) == 85 && PaperNeonSlotOf(116) == 99 && PaperNeonSlotOf(118) == 112);
    CHECK(PaperNeonSlotOf(90) == -1 && PaperNeonSlotOf(119) == -1);

    /* a held key is one press */
    PaperKeys k = {0, 0};
    int f3 = 0, f4 = 0;
    PaperKeyEdges(&k, 1, 0, &f3, &f4);
    CHECK(f3 == 1 && f4 == 0);
    PaperKeyEdges(&k, 1, 0, &f3, &f4);
    CHECK(f3 == 0);
    PaperKeyEdges(&k, 0, 0, &f3, &f4);
    PaperKeyEdges(&k, 1, 0, &f3, &f4);
    CHECK(f3 == 1);
    PaperKeyEdges(&k, 1, 1, &f3, &f4);
    CHECK(f3 == 0 && f4 == 1);

    PaperState s = {0, -1};
    /* F4 before F3 does nothing */
    CHECK(PaperOnF4(&s, 0) == -1);
    CHECK(PaperOnF3(&s) == 1 && PaperOnF3(&s) == 0);
    CHECK(PaperOnF4(&s, 0) == 5); /* neon -> Paper */
    CHECK(PaperOnF4(&s, 5) == 0); /* back to neon */
    /* a drain moved Delsin to smoke while Paper was active: F4 goes to Paper and remembers smoke */
    CHECK(PaperOnF4(&s, 1) == 5 && PaperOnF4(&s, 5) == 1);
    /* Paper active with no previous set (e.g. a loaded save) */
    PaperState fresh = {1, -1};
    CHECK(PaperOnF4(&fresh, 5) == 1);

    /* grenade and Karma Bomb: the game's scripts spawn them only for neon's slot ids (99, 112) */
    CHECK(PaperUsesNeonSlotId(116) == 1 && PaperUsesNeonSlotId(118) == 1);
    CHECK(PaperUsesNeonSlotId(114) == 0 && PaperUsesNeonSlotId(115) == 0 && PaperUsesNeonSlotId(117) == 0);
    CHECK(PaperUsesNeonSlotId(99) == 0);

    printf("paper logic: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed;
}
