// SecondSonPC — a stand-in for the game's eboot in the mod loader's tests: executable memory holding a System V
// function `s64 add(s64 a, s64 b)` whose 14-byte prologue is whole, position-independent instructions.
#pragma once

#include "base/abi.h"
#include "sspc_plugin.h"

namespace SecondSon::Tests {

struct FakeModule {
    u64 base = 0;        ///< the "eboot" base
    u64 size = 0;        ///< mapped bytes
    SspcFunction add{};  ///< the function, pinned (rva, size, prologue 14, hash)
    /// A fresh module (new memory each call: tests do not see each other's hooks).
    static FakeModule Make();
    s64 CallAdd(s64 a, s64 b) const;
};

} // namespace SecondSon::Tests
