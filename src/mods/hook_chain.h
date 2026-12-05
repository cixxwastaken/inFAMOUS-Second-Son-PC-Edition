// SecondSonPC — a plugin's hooks and patches on the game's code (sspc_plugin.h): checked when asked for, applied
// together by Commit once the plugin has loaded, so a plugin that fails to load leaves nothing behind.
//
// Several hooks on one function chain on top of each other: the newest hook's jump goes at the function's entry and
// its original is what the entry jumped to before (SecondSonPC's own probe or replacement, an earlier plugin's
// hook) or, on a function nothing hooked yet, the trampoline of an entry probe (engine/guest_probe.h).
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "base/abi.h"
#include <sspc_plugin.h>

namespace SecondSon::Mods {

/// Prologue rules (Zydis): `size` bytes are whole instructions, none is a branch, call or return, and none has a
/// RIP-relative operand.
bool CheckPrologue(const u8* code, u32 size, std::string& error);

class HookBatch {
public:
    HookBatch(u64 module_base, u64 module_size);
    ~HookBatch();
    HookBatch(const HookBatch&) = delete;
    HookBatch& operator=(const HookBatch&) = delete;

    /// SSPC_OK, SSPC_E_HASH or SSPC_E_BAD_ARGUMENT (read only).
    int Verify(const SspcFunction& f, std::string& error) const;
    /// SSPC_OK, or SSPC_E_* with `error`; nothing is written before Commit.
    int AddTyped(const SspcFunction& f, void* detour, void** original, std::string& error);
    int AddRegs(const SspcFunction& f, SspcRegsCallback pre, SspcRegsCallback post, void* user, std::string& error);
    int AddReplace(const SspcFunction& f, void* target, std::string& error);
    int AddPatch(u64 rva, const void* expected, const void* bytes, size_t size, std::string& error);

    /// Applies the requests in order. Every check is made when a request is asked for (bounds, hash, prologue, the
    /// entry not rewritten, patch bytes, no patch inside a hooked function, a writable original), so this fails only
    /// on an OS failure part-way (false with `error`; requests before it stay applied).
    bool Commit(std::string& error);
    /// Requests waiting for Commit.
    size_t Size() const;
    /// Of them, hooks (typed, register, replacements; not patches).
    size_t Hooks() const;
    /// Requests refused when asked for (Verify excepted): a plugin with any fails to load, even if it returns 0.
    size_t Refused() const;

private:
    struct Request;
    int CheckFunction(const SspcFunction& f, bool hook, std::string& error) const;
    int Count(int result); // counts a refusal
    u64 base_;
    u64 size_;
    size_t refused_ = 0;
    std::vector<std::unique_ptr<Request>> requests_;
};

} // namespace SecondSon::Mods
