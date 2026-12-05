// SecondSonPC - second pass of the cut-powers research (tools/ghidra/README.md): targeted leads instead of number
// matches. Read-only. Writes leads_decomp.txt, leads_pins.txt (same format as ExportPowers) and leads_calls.txt.
//  1. every call to the enum-name function (rva 0x2c0570, family in ESI; 0x59 = POWERK) with family 0x59, and the
//     power it names when EDX is a constant there;
//  2. code using the strings SET_POWERK_VAR, LAST_POWERK_TIME, POWERK_FROM_XPMONID_RECENT, CLaserBeam,
//     LaserBeamFire, LaserBeamRetract, CSpyCameraTarget - directly or through the table slot pointing at them;
//  3. for the functions of 2: their direct callers and callees.
// Headless: analyzeHeadless <proj dir> <proj name> -process eboot.elf -noanalysis -postScript ExportPowerLeads.java <out>
//@category SecondSonPC

import java.io.*;
import java.util.*;

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.*;

public class ExportPowerLeads extends GhidraScript {

    static final long NAME_FN_RVA = 0x2c0570, POWERK_FAMILY = 0x59, NAME_TABLE_RVA = 0xdb1b00;
    Map<Function, Set<String>> why = new TreeMap<>((a, b) -> a.getEntryPoint().compareTo(b.getEntryPoint()));
    long base;

    void note(Function f, String reason) {
        if (f != null) why.computeIfAbsent(f, k -> new TreeSet<>()).add(reason);
    }

    String readCString(Address a) throws Exception {
        StringBuilder s = new StringBuilder();
        for (int i = 0; i < 256; ++i) {
            byte b = getByte(a.add(i));
            if (b == 0) break;
            s.append((char) (b & 0xff));
        }
        return s.toString();
    }

    String powerName(long index) {
        try {
            long v = getLong(toAddr(base + NAME_TABLE_RVA + 8 * index));
            Address p = (v > 0 && v < 0x10000000L) ? toAddr(v + base) : toAddr(v);
            return readCString(p);
        } catch (Exception x) {
            return "?";
        }
    }

    /// constant moved into `reg` (32/64-bit name) within the 12 instructions before `call`, or null
    Long argBefore(Instruction call, String reg32, String reg64) {
        Instruction i = call.getPrevious();
        for (int n = 0; n < 12 && i != null; ++n, i = i.getPrevious()) {
            if (i.getFlowType().isCall()) return null;
            if (i.getNumOperands() == 2 && i.getRegister(0) != null) {
                String r = i.getRegister(0).getName();
                if (r.equals(reg32) || r.equals(reg64)) {
                    Scalar s = i.getScalar(1);
                    return (i.getMnemonicString().equals("MOV") && s != null) ? s.getUnsignedValue() : null;
                }
            }
        }
        return null;
    }

    List<Address> rawPointersTo(Address target) throws Exception {
        List<Address> hits = new ArrayList<>();
        Memory mem = currentProgram.getMemory();
        for (long v : new long[] {target.getOffset(), target.getOffset() - base}) {
            byte[] le = new byte[8];
            for (int i = 0; i < 8; ++i) le[i] = (byte) (v >>> (8 * i));
            for (MemoryBlock blk : mem.getBlocks()) {
                if (!blk.isInitialized() || blk.isExecute()) continue;
                Address at = blk.getStart();
                while (at != null && at.compareTo(blk.getEnd()) <= 0) {
                    Address hit = mem.findBytes(at, blk.getEnd(), le, null, true, monitor);
                    if (hit == null) break;
                    if (hit.getOffset() % 8 == 0 && hit.getOffset() >= base) hits.add(hit);
                    at = hit.add(8);
                }
            }
        }
        return hits;
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        File out = new File(args.length > 0 ? args[0] : ".");
        out.mkdirs();
        base = currentProgram.getImageBase().getOffset();
        Memory mem = currentProgram.getMemory();
        ReferenceManager refs = currentProgram.getReferenceManager();
        Listing listing = currentProgram.getListing();
        PrintWriter calls = new PrintWriter(new File(out, "leads_calls.txt"), "UTF-8");

        // 1. calls naming a POWERK value
        Address nameFn = toAddr(base + NAME_FN_RVA);
        calls.println("# calls to the enum-name function with family 0x59 (POWERK): caller rva, call rva, power");
        int named = 0;
        for (Reference r : refs.getReferencesTo(nameFn)) {
            if (!r.getReferenceType().isCall()) continue;
            Instruction call = getInstructionAt(r.getFromAddress());
            if (call == null) continue;
            Long family = argBefore(call, "ESI", "RSI");
            if (family == null || family != POWERK_FAMILY) continue;
            Long power = argBefore(call, "EDX", "RDX");
            Function f = getFunctionContaining(call.getAddress());
            String what = power == null ? "a power not fixed here" : powerName(power) + "=" + power;
            calls.printf("0x%x  call@0x%x  %s%n", f == null ? 0 : f.getEntryPoint().getOffset() - base,
                call.getAddress().getOffset() - base, what);
            note(f, "names " + what + " (enum-name function, family POWERK)");
            ++named;
        }
        println("calls naming a power: " + named);

        // 2. the script functions (natives) about powers: their handlers (rva) and what those call, two levels deep
        String[][] natives = {
            {"ENABLE_POWER", "0x21610"}, {"SET_POWER_HANDLER", "0x1c300"}, {"SET_POWER_INFO", "0x22ca0"},
            {"SET_POWER_TRAIT", "0x22c00"}, {"SET_POWER_RELOAD", "0x1c420"}, {"SET_POWERK_VAR", "0x21140"},
            {"LAST_POWERK_TIME", "0x22bf0"}, {"CLEAR_POWER", "0x1c2d0"}, {"FIRE_CURRENT_POWER", "0x1c2b0"},
            {"REQUEST_TRIGGER_POWER", "0x1c2c0"}, {"UNTRIGGER_CURRENT_POWER", "0x22be0"},
            {"GET_MAX_RANGE_FOR_POWERK", "0x22d60"}, {"SET_MAX_RANGE_FOR_POWERK", "0x1c4b0"},
            {"POWER_ELEMENT", "0x22ed0"}, {"SET_DRAIN_HANDLER", "0x22cc0"}, {"SHIELD", "0x23b20"},
            {"MAX_SHIELD_POINTS", "0x22e60"}, {"SET_SPY_CAMERA_RECT", "0x1c930"},
            {"POWERK_FROM_XPMONID_RECENT", "0x1f3b0"}, {"FORCED_SKILL", "0x1c550"}, {"SET_ROOT_SKILL", "0x1baa0"}};
        List<Function> level = new ArrayList<>();
        for (String[] n : natives) {
            Function f = getFunctionAt(toAddr(base + Long.decode(n[1])));
            if (f == null) f = createFunction(toAddr(base + Long.decode(n[1])), null);
            if (f == null) { calls.println(n[0] + ": no function at " + n[1]); continue; }
            note(f, "script native " + n[0]);
            calls.printf("script native %s: handler 0x%s%n", n[0], n[1].substring(2));
            level.add(f);
        }
        for (int depth = 1; depth <= 2; ++depth) {
            List<Function> next = new ArrayList<>();
            for (Function f : level) {
                for (Function c : f.getCalledFunctions(monitor)) {
                    if (why.size() > 400) break;
                    if (!why.containsKey(c)) next.add(c);
                    note(c, "called (depth " + depth + ") by " + f.getName());
                }
            }
            level = next;
        }
        println("functions: " + why.size());
        calls.close();
        println("functions: " + why.size());

        // 4. decompiled code and pins
        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        PrintWriter dec = new PrintWriter(new File(out, "leads_decomp.txt"), "UTF-8");
        PrintWriter pins = new PrintWriter(new File(out, "leads_pins.txt"), "UTF-8");
        pins.println("# rva size fnv1a64 | prologue: instructions up to 14+ bytes (! = branch or RIP-relative) | why");
        for (Map.Entry<Function, Set<String>> e : why.entrySet()) {
            if (monitor.isCancelled()) break;
            Function f = e.getKey();
            if (f.isThunk() || f.isExternal()) continue;
            Address max = f.getBody().getMaxAddress();
            byte[] code = getBytes(f.getEntryPoint(), (int) (max.getOffset() - f.getEntryPoint().getOffset() + 1));
            long h = 0xcbf29ce484222325L;
            for (byte b : code) { h ^= (b & 0xff); h *= 0x100000001b3L; }
            StringBuilder pro = new StringBuilder();
            int len = 0;
            Instruction ins = listing.getInstructionAt(f.getEntryPoint());
            while (ins != null && len < 14) {
                boolean bad = ins.getFlowType().isJump() || ins.getFlowType().isCall() || ins.getFlowType().isTerminal()
                    || ins.toString().contains("RIP");
                pro.append(bad ? "!" : "").append(ins.toString()).append(" [").append(ins.getLength()).append("]; ");
                len += ins.getLength();
                ins = ins.getNext();
            }
            long rva = f.getEntryPoint().getOffset() - base;
            pins.println(String.format("0x%x %d 0x%016x | prologue %d: %s| %s", rva, code.length, h, len, pro,
                String.join("; ", e.getValue())));
            DecompileResults r = ifc.decompileFunction(f, 60, monitor);
            dec.println("// ==== " + f.getName() + String.format(" rva=0x%x", rva) + " | " + String.join("; ", e.getValue()));
            dec.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// (decompile failed)");
        }
        dec.close();
        pins.close();
        ifc.dispose();
        println("wrote " + out.getAbsolutePath());
    }
}
