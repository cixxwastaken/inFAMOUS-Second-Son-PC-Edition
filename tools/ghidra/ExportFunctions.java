// SecondSonPC - exports chosen functions for the cut-powers research (tools/ghidra/README.md). Read-only.
// Arguments: <out dir> <prefix> then any of
//   0x213c90          a function by rva (Ghidra's FUN_00313c90 is rva 0x213c90: its address minus the image base)
//   store:0x408       every function that writes a 64-bit value to [register + 0x408]
//   field:0x1040      every function with a memory operand [register + 0x1040] (read or write, any size)
//   range:0x3e5bc0-0x3e7700   every function whose entry is in [from, to)
//   in:0x214e54       the function containing that rva
//   callers:0x3e6760  every function that calls or refers to that rva (code or data, as Ghidra's analysis found it)
//   callees           also export what the chosen functions call (one level, at most 300 functions in all)
//   depth:2           with callees: follow calls that many levels deep (default 1)
// Writes <prefix>_decomp.txt and <prefix>_pins.txt (same format as ExportPowers).
//@category SecondSonPC

import java.io.*;
import java.util.*;

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.*;
import ghidra.program.model.lang.OperandType;
import ghidra.program.model.listing.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.symbol.Reference;

public class ExportFunctions extends GhidraScript {

    Map<Function, Set<String>> why = new TreeMap<>((a, b) -> a.getEntryPoint().compareTo(b.getEntryPoint()));

    void note(Function f, String reason) {
        if (f != null && !f.isThunk() && !f.isExternal()) why.computeIfAbsent(f, k -> new TreeSet<>()).add(reason);
    }

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        File out = new File(args[0]);
        out.mkdirs();
        String prefix = args[1];
        long base = currentProgram.getImageBase().getOffset();
        Listing listing = currentProgram.getListing();
        boolean callees = false;
        int depth = 1;
        List<Long> stores = new ArrayList<>();
        List<Long> fields = new ArrayList<>();
        for (int i = 2; i < args.length; ++i) {
            String a = args[i];
            if (a.equals("callees")) {
                callees = true;
            } else if (a.startsWith("depth:")) {
                depth = Integer.parseInt(a.substring(6));
            } else if (a.startsWith("field:")) {
                fields.add(Long.decode(a.substring(6)));
            } else if (a.startsWith("store:")) {
                stores.add(Long.decode(a.substring(6)));
            } else if (a.startsWith("callers:")) {
                long rva = Long.decode(a.substring(8));
                int n = 0;
                for (Reference r : currentProgram.getReferenceManager().getReferencesTo(toAddr(base + rva))) {
                    Function f = getFunctionContaining(r.getFromAddress());
                    if (f == null) continue;
                    note(f, String.format("%s 0x%x at 0x%x", r.getReferenceType().isCall() ? "calls" : "refers to", rva,
                        r.getFromAddress().getOffset() - base));
                    ++n;
                }
                println(String.format("references to 0x%x from functions: %d", rva, n));
            } else if (a.startsWith("in:")) {
                long rva = Long.decode(a.substring(3));
                Function f = getFunctionContaining(toAddr(base + rva));
                if (f == null) println(String.format("no function contains rva 0x%x", rva));
                note(f, String.format("contains 0x%x", rva));
            } else if (a.startsWith("range:")) {
                String[] ab = a.substring(6).split("-");
                Address from = toAddr(base + Long.decode(ab[0])), to = toAddr(base + Long.decode(ab[1]));
                for (Function f : currentProgram.getFunctionManager().getFunctions(from, true)) {
                    if (f.getEntryPoint().compareTo(to) >= 0) break;
                    note(f, "in range " + a.substring(6));
                }
            } else {
                Address at = toAddr(base + Long.decode(a));
                if (getInstructionAt(at) == null) disassemble(at);
                Function f = getFunctionAt(at);
                if (f != null && f.getBody().getNumAddresses() < 2) {
                    removeFunction(f);
                    f = null;
                }
                if (f == null) f = createFunction(at, null);
                if (f == null) println("no function at rva " + a);
                note(f, "asked for");
            }
        }
        if (!stores.isEmpty()) {
            for (Instruction ins : listing.getInstructions(true)) {
                if (monitor.isCancelled()) break;
                if (!ins.getMnemonicString().equals("MOV") || ins.getNumOperands() != 2) continue;
                if ((ins.getOperandType(0) & OperandType.DYNAMIC) == 0 || ins.getRegister(1) == null
                    || ins.getRegister(1).getBitLength() != 64) continue;
                for (Object o : ins.getOpObjects(0)) {
                    if (o instanceof Scalar && stores.contains(((Scalar) o).getUnsignedValue())) {
                        note(getFunctionContaining(ins.getAddress()), String.format("stores a pointer to +0x%x at 0x%x",
                            ((Scalar) o).getUnsignedValue(), ins.getAddress().getOffset() - base));
                    }
                }
            }
        }
        if (!fields.isEmpty()) {
            Map<Long, Integer> counts = new TreeMap<>();
            for (Instruction ins : listing.getInstructions(true)) {
                if (monitor.isCancelled()) break;
                for (int op = 0; op < ins.getNumOperands(); ++op) {
                    if ((ins.getOperandType(op) & OperandType.DYNAMIC) == 0) continue;
                    if (ins.toString().contains("RIP") || ins.toString().contains("RSP")) continue;
                    for (Object o : ins.getOpObjects(op)) {
                        if (!(o instanceof Scalar)) continue;
                        long v = ((Scalar) o).getUnsignedValue();
                        if (!fields.contains(v)) continue;
                        note(getFunctionContaining(ins.getAddress()), String.format("uses +0x%x at 0x%x", v,
                            ins.getAddress().getOffset() - base));
                        counts.merge(v, 1, Integer::sum);
                    }
                }
            }
            for (Map.Entry<Long, Integer> c : counts.entrySet())
                println(String.format("field +0x%x: %d instructions", c.getKey(), c.getValue()));
        }
        if (callees) {
            List<Function> level = new ArrayList<>(why.keySet());
            for (int d = 0; d < depth && !level.isEmpty(); ++d) {
                List<Function> next = new ArrayList<>();
                for (Function f : level) {
                    for (Function c : f.getCalledFunctions(monitor)) {
                        if (why.size() >= 300) break;
                        if (!why.containsKey(c)) next.add(c);
                        note(c, "called by " + f.getName());
                    }
                }
                level = next;
            }
        }
        println("functions: " + why.size());

        DecompInterface ifc = new DecompInterface();
        ifc.openProgram(currentProgram);
        PrintWriter dec = new PrintWriter(new File(out, prefix + "_decomp.txt"), "UTF-8");
        PrintWriter pins = new PrintWriter(new File(out, prefix + "_pins.txt"), "UTF-8");
        pins.println("# rva size fnv1a64 | prologue: instructions up to 14+ bytes (! = branch or RIP-relative) | why");
        for (Map.Entry<Function, Set<String>> e : why.entrySet()) {
            if (monitor.isCancelled()) break;
            Function f = e.getKey();
            Address max = f.getBody().getMaxAddress();
            byte[] code = getBytes(f.getEntryPoint(), (int) (max.getOffset() - f.getEntryPoint().getOffset() + 1));
            long h = 0xcbf29ce484222325L;
            for (byte b : code) { h ^= (b & 0xff); h *= 0x100000001b3L; }
            StringBuilder pro = new StringBuilder();
            int len = 0;
            Instruction ins = listing.getInstructionAt(f.getEntryPoint());
            while (ins != null && len < 14) {
                boolean bad = ins.getFlowType().isJump() || ins.getFlowType().isCall() || ins.getFlowType().isTerminal()
                    || ins.toString().contains("RIP") || ins.toString().contains("[0x");
                // Ghidra prints a RIP-relative operand as its target ("[0x00e9de00]"): flag any absolute memory operand
                pro.append(bad ? "!" : "").append(ins.toString()).append(" [").append(ins.getLength()).append("]; ");
                len += ins.getLength();
                ins = ins.getNext();
            }
            long rva = f.getEntryPoint().getOffset() - base;
            String reasons = String.join("; ", e.getValue());
            if (reasons.length() > 300) reasons = reasons.substring(0, 300) + " …";
            pins.println(String.format("0x%x %d 0x%016x | prologue %d: %s| %s", rva, code.length, h, len, pro, reasons));
            DecompileResults r = ifc.decompileFunction(f, 60, monitor);
            dec.println("// ==== " + f.getName() + String.format(" rva=0x%x", rva) + " | " + reasons);
            dec.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// (decompile failed)");
        }
        dec.close();
        pins.close();
        ifc.dispose();
        println("wrote " + out.getAbsolutePath());
    }
}
