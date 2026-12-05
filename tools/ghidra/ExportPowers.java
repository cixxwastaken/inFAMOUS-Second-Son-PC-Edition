// SecondSonPC - exports the game's power code for the cut-powers research (docs: tools/ghidra/README.md).
// Finds every "POWERK_*" name, the code that uses it (directly, or through a table of names), and the callers of
// that code; writes powers_decomp.txt (decompiled C, for reading) and powers_pins.txt (exact rva / size / FNV-1a 64 /
// prologue, for the mod loader's SspcFunction). Read-only: changes nothing in the program.
// Headless: analyzeHeadless <proj dir> <proj name> -import eboot.bin -postScript ExportPowers.java <out dir>
//@category SecondSonPC

import java.io.*;
import java.util.*;

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;
import ghidra.program.model.scalar.Scalar;

public class ExportPowers extends GhidraScript {

    Map<Function, Set<String>> why = new TreeMap<>((a, b) -> a.getEntryPoint().compareTo(b.getEntryPoint()));

    void note(Function f, String reason) {
        if (f != null) why.computeIfAbsent(f, k -> new TreeSet<>()).add(reason);
    }

    Set<Address> tables = new HashSet<>();

    /// a pointer as stored: absolute, or relative to the image (the eboot's relocations are not applied)
    Address namePtr(Address at) throws Exception {
        long v = getLong(at);
        Memory m = currentProgram.getMemory();
        long base = currentProgram.getImageBase().getOffset();
        if (v > 0 && v < 0x10000000L && m.contains(toAddr(v + base))) return toAddr(v + base);
        Address p = toAddr(v);
        return m.contains(p) ? p : null;
    }

    /// the 8 bytes at `at` point at a C string of 2..80 printable characters that starts after a 0 byte
    boolean looksLikeName(Address at) {
        try {
            Address p = namePtr(at);
            if (p == null || !currentProgram.getMemory().contains(p) || getByte(p.subtract(1)) != 0) return false;
            String s = readCString(p);
            if (s.length() < 2 || s.length() > 80) return false;
            for (char c : s.toCharArray()) if (c < 0x20 || c > 0x7e) return false;
            return true;
        } catch (Exception x) {
            return false;
        }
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

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        File out = new File(args.length > 0 ? args[0] : ".");
        out.mkdirs();
        Memory mem = currentProgram.getMemory();
        ReferenceManager refs = currentProgram.getReferenceManager();
        Listing listing = currentProgram.getListing();
        long base = currentProgram.getImageBase().getOffset();
        PrintWriter names = new PrintWriter(new File(out, "powers_names.txt"), "UTF-8");

        // 1. the power names as whole strings (the game keeps them without the POWERK_ prefix), plus the cut powers'
        // class / action names; more can be given after the output folder
        List<String> wanted = new ArrayList<>(Arrays.asList(
            "LaserBeam", "HealOther", "PassiveShield", "UpgradePassiveShieldOvercharge", "DrainObject", "ConcretePull",
            "TvSummonAngel", "TvMeleeGood", "TvMeleeEvil", "SpyCamera", "TwoPowerSets", "ThreePowerSets",
            "BeamCost1", "BeamCost2", "CLaserBeam", "LaserBeamFire", "LaserBeamRetract", "CSpyCameraTarget",
            "SSpyCameraTargetData"));
        for (int i = 1; i < args.length; ++i) wanted.add(args[i]);
        Map<Address, String> strings = new TreeMap<>();
        for (String w : wanted) {
            byte[] needle = ("\0" + w + "\0").getBytes("US-ASCII");
            for (MemoryBlock blk : mem.getBlocks()) {
                if (!blk.isInitialized()) continue;
                Address at = blk.getStart();
                while (at != null && at.compareTo(blk.getEnd()) <= 0) {
                    Address hit = mem.findBytes(at, blk.getEnd(), needle, null, true, monitor);
                    if (hit == null) break;
                    strings.put(hit.add(1), w);
                    at = hit.add(needle.length);
                }
            }
        }
        println("power strings: " + strings.size());

        // 2. who uses them: code directly, or a table of pointers to them (index = enum value)
        for (Map.Entry<Address, String> e : strings.entrySet()) {
            String name = e.getValue();
            StringBuilder line = new StringBuilder(String.format("%s  str=0x%x", name, e.getKey().getOffset() - base));
            List<Address> froms = new ArrayList<>();
            for (Reference r : refs.getReferencesTo(e.getKey())) froms.add(r.getFromAddress());
            // tables Ghidra made no reference for: raw 8-byte pointers to the string (with or without the image base)
            for (long v : new long[] {e.getKey().getOffset(), e.getKey().getOffset() - base}) {
                byte[] le = new byte[8];
                for (int i = 0; i < 8; ++i) le[i] = (byte) (v >>> (8 * i));
                for (MemoryBlock blk : mem.getBlocks()) {
                    if (!blk.isInitialized() || blk.isExecute()) continue;
                    Address at = blk.getStart();
                    while (at != null && at.compareTo(blk.getEnd()) <= 0) {
                        Address hit = mem.findBytes(at, blk.getEnd(), le, null, true, monitor);
                        if (hit == null) break;
                        if (hit.getOffset() % 8 == 0 && hit.getOffset() >= base && !froms.contains(hit)) froms.add(hit);
                        at = hit.add(8);
                    }
                }
            }
            for (Address from : froms) {
                Function f = getFunctionContaining(from);
                if (f != null) {
                    note(f, "uses " + name);
                    line.append(String.format("  code@0x%x", from.getOffset() - base));
                    continue;
                }
                // a pointer table: walk back while the previous 8 bytes also point at a name (any C string)
                Address start = from;
                for (int i = 0; i < 1024; ++i) {
                    Address prev = start.subtract(8);
                    if (!looksLikeName(prev)) break;
                    start = prev;
                }
                StringBuilder table = new StringBuilder();
                for (Address a = start; looksLikeName(a) && table.length() < 8000; a = a.add(8)) {
                    table.append(String.format("    [%d] %s%n", (a.getOffset() - start.getOffset()) / 8,
                        readCString(namePtr(a))));
                }
                if (tables.add(start)) names.printf("table at 0x%x:%n%s", start.getOffset() - base, table);
                long index = (from.getOffset() - start.getOffset()) / 8;
                line.append(String.format("  table@0x%x[%d]", start.getOffset() - base, index));
                for (Reference tr : refs.getReferencesTo(start)) {
                    Function tf = getFunctionContaining(tr.getFromAddress());
                    note(tf, String.format("reads the POWERK name table at 0x%x", start.getOffset() - base));
                }
            }
            names.println(line);
        }
        names.close();

        // 3. callers of what was found (one level)
        for (Function f : new ArrayList<>(why.keySet())) {
            for (Function c : f.getCallingFunctions(monitor)) note(c, "calls " + f.getName());
        }
        println("functions from names: " + why.size());

        // 3b. code that compares with a cut power's number (its index in the name table), or passes one as an
        // argument. Small numbers are common constants, so a function counts when it has two or more different cut
        // numbers in compares, or passes one of the rare ones (98 and up) in an argument register.
        Map<Integer, String> cut = new LinkedHashMap<>();
        cut.put(11, "HealOther"); cut.put(12, "DrainObject"); cut.put(15, "PassiveShield");
        cut.put(16, "UpgradePassiveShieldOvercharge"); cut.put(17, "TwoPowerSets"); cut.put(18, "ThreePowerSets");
        cut.put(98, "LaserBeam"); cut.put(167, "TvSummonAngel"); cut.put(193, "ConcretePull");
        cut.put(204, "TvMeleeGood"); cut.put(205, "TvMeleeEvil");
        Set<String> argRegs = new HashSet<>(Arrays.asList("EDI", "ESI", "EDX", "ECX", "RDI", "RSI", "RDX", "RCX"));
        Map<Function, Set<Integer>> compared = new HashMap<>();
        Map<Function, Set<Integer>> passed = new HashMap<>();
        for (Instruction ins : listing.getInstructions(true)) {
            if (monitor.isCancelled()) break;
            String mn = ins.getMnemonicString();
            boolean cmp = mn.equals("CMP") || mn.equals("SUB");
            boolean mov = mn.equals("MOV") && ins.getNumOperands() == 2 && ins.getRegister(0) != null
                && argRegs.contains(ins.getRegister(0).getName());
            if (!cmp && !mov) continue;
            Scalar s = ins.getScalar(1);
            if (s == null || !cut.containsKey((int) s.getUnsignedValue()) || s.getUnsignedValue() > 255) continue;
            Function f = getFunctionContaining(ins.getAddress());
            if (f == null) continue;
            int v = (int) s.getUnsignedValue();
            (cmp ? compared : passed).computeIfAbsent(f, k -> new TreeSet<>()).add(v);
        }
        int byNumber = 0;
        for (Map.Entry<Function, Set<Integer>> e : compared.entrySet()) {
            if (e.getValue().size() < 2 || byNumber >= 150) continue;
            List<String> n = new ArrayList<>();
            for (int v : e.getValue()) n.add(cut.get(v) + "=" + v);
            note(e.getKey(), "compares with " + String.join(", ", n));
            ++byNumber;
        }
        for (Map.Entry<Function, Set<Integer>> e : passed.entrySet()) {
            List<String> n = new ArrayList<>();
            for (int v : e.getValue()) if (v >= 98) n.add(cut.get(v) + "=" + v);
            if (n.isEmpty() || byNumber >= 300) continue;
            note(e.getKey(), "passes " + String.join(", ", n) + " in an argument register");
            ++byNumber;
        }
        println("functions from power numbers: " + byNumber + " (total " + why.size() + ")");

        // 4. the two files
        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        PrintWriter dec = new PrintWriter(new File(out, "powers_decomp.txt"), "UTF-8");
        PrintWriter pins = new PrintWriter(new File(out, "powers_pins.txt"), "UTF-8");
        pins.println("# rva size fnv1a64 | prologue: instructions up to 14+ bytes (! = branch or RIP-relative) | why");
        for (Map.Entry<Function, Set<String>> e : why.entrySet()) {
            if (monitor.isCancelled()) break;
            Function f = e.getKey();
            Address min = f.getBody().getMinAddress(), max = f.getBody().getMaxAddress();
            int size = (int) (max.getOffset() - min.getOffset() + 1);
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
            pins.println(String.format("0x%x %d 0x%016x | prologue %d: %s| %s%s", rva, code.length, h, len, pro,
                String.join("; ", e.getValue()), code.length != size ? " (body not contiguous)" : ""));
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
