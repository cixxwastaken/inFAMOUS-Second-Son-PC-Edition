// SecondSonPC — the register hook's stub (sspc_plugin.h, hook_regs): a System V function that saves the registers
// into an SspcRegs, calls the plugin's callbacks with the Windows x64 ABI and runs the original around them, so a
// plugin hooks the game's code with any compiler.
#pragma once

#include <string>

#include "base/abi.h"
#include <sspc_plugin.h>

namespace SecondSon::Mods {

struct RegsHook {
    SspcRegsCallback pre = nullptr;
    SspcRegsCallback post = nullptr; ///< nullptr: the original is tail-jumped to (stack arguments untouched)
    void* user = nullptr;
    u32 stack_arg_bytes = 0;         ///< with `post`: bytes of stack arguments copied for the call of the original
    void* original = nullptr;        ///< the System V function the stub runs as the original; read at each call
};

/// Executable code (System V callable) that runs `hook` around hook->original; `hook` must outlive it.
/// nullptr with `error` on failure.
void* BuildRegsStub(RegsHook* hook, std::string& error);

} // namespace SecondSon::Mods
