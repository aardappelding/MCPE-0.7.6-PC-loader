// Pre-analysis: find i686 PIC thunks (mov reg,[esp]; ret) in the stripped
// library and name them __x86.get_pc_thunk.<reg> so Ghidra knows they
// return and tracks the GOT base register. Without this every function
// decompiles as "Subroutine does not return" after its first call.
// @category MCPE
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.SourceType;

public class FixPcThunks extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] regs = {"ax", "cx", "dx", "bx", "sp", "bp", "si", "di"};
        int found = 0;
        for (MemoryBlock b : currentProgram.getMemory().getBlocks()) {
            if (!b.isExecute() || !b.isInitialized()) continue;
            byte[] d = new byte[(int) b.getSize()];
            b.getBytes(b.getStart(), d);
            for (int i = 0; i + 3 < d.length; i++) {
                // 8b /r with modrm = 00 reg 100, sib 0x24, then c3
                if ((d[i] & 0xff) != 0x8b || (d[i + 2] & 0xff) != 0x24 || (d[i + 3] & 0xff) != 0xc3) continue;
                int modrm = d[i + 1] & 0xff;
                if ((modrm & 0xc7) != 0x04) continue;
                String reg = regs[(modrm >> 3) & 7];
                Address a = b.getStart().add(i);
                Function f = getFunctionAt(a);
                if (f == null) f = createFunction(a, null);
                if (f == null) continue;
                f.setName("__x86.get_pc_thunk." + reg, SourceType.ANALYSIS);
                f.setNoReturn(false);
                found++;
                // Calls may land in a nop run that slides into the thunk
                // (seen at 0xd3eb1 -> 0xd3eb9). Make those entries thunks too.
                int lo = i;
                while (lo > 0 && (d[lo - 1] & 0xff) == 0x90) lo--;
                if (lo == i) continue;
                long nopStart = b.getStart().getOffset() + lo, thunk = a.getOffset();
                java.util.Set<Long> targets = new java.util.TreeSet<>();
                for (int j = 0; j + 4 < d.length; j++) {
                    if ((d[j] & 0xff) != 0xe8) continue;
                    int rel = (d[j + 1] & 0xff) | (d[j + 2] & 0xff) << 8 | (d[j + 3] & 0xff) << 16 | (d[j + 4] & 0xff) << 24;
                    long t = b.getStart().getOffset() + j + 5 + rel;
                    if (t >= nopStart && t < thunk) targets.add(t);
                }
                // Ghidra's no-return analysis mis-handles a function that
                // falls through into another, so in Ghidra's copy only (the
                // file is untouched) we write a complete thunk at each target.
                for (long t : targets) {
                    if (thunk - t < 4) { println("FixPcThunks: no room at " + Long.toHexString(t)); continue; }
                    Address ta = toAddr(t);
                    setBytes(ta, new byte[] {(byte) 0x8b, (byte) modrm, 0x24, (byte) 0xc3});
                    Function g = createFunction(ta, "__x86.get_pc_thunk." + reg + "_at_" + Long.toHexString(t));
                    if (g != null) { g.setNoReturn(false); found++; }
                }
            }
        }
        println("FixPcThunks: " + found + " thunks");
        // This analyzer wrongly marks the thunks as non-returning, which cuts
        // every function short after its first call. Real no-return functions
        // (abort, __stack_chk_fail, ...) are still known by name.
        setAnalysisOption(currentProgram, "Non-Returning Functions - Discovered", "false");
    }
}
