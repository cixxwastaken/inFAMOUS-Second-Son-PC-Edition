/* The tests' plugins hook the fake eboot's add function, described to them in SSPC_TEST_TARGET as
 * "<rva hex> <size hex> <hash hex>" (tests/mods/test_plugin_loader.cpp sets it). */
#pragma once

#include <stdio.h>
#include <stdlib.h>

#include "sspc_plugin.h"

static int ReadTarget(SspcFunction* f) {
    char text[128];
    unsigned long long rva = 0, size = 0, hash = 0;
    size_t n = 0;
    if (getenv_s(&n, text, sizeof(text), "SSPC_TEST_TARGET") != 0 || n == 0 ||
        sscanf_s(text, "%llx %llx %llx", &rva, &size, &hash) != 3) {
        return 0;
    }
    f->rva = rva;
    f->size = (uint32_t)size;
    f->prologue = 14;
    f->fnv1a64 = hash;
    f->stack_arg_bytes = 0;
    f->reserved = 0;
    return 1;
}
