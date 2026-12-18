// Decompile functions by name or address and print C to stdout.
// Usage (headless): -postScript Decompile.java <out_file> <name|0xaddr> ...
// Names may be plain symbol names (mangled or demangled, first match wins).
// "refs:<symbol>" decompiles every function that references the symbol.
// @category MCPE
import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.symbol.Symbol;
import java.io.PrintWriter;

public class Decompile extends GhidraScript {
    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        PrintWriter out = new PrintWriter(args[0]);
        DecompInterface d = new DecompInterface();
        d.openProgram(currentProgram);
        for (int i = 1; i < args.length; i++) {
            String a = args[i];
            Function f = null;
            if (a.startsWith("refs:")) {
                java.util.Set<Function> seen = new java.util.LinkedHashSet<>();
                for (Symbol s : currentProgram.getSymbolTable().getSymbols(a.substring(5)))
                    for (ghidra.program.model.symbol.Reference r : getReferencesTo(s.getAddress())) {
                        Function g = getFunctionContaining(r.getFromAddress());
                        if (g != null) { seen.add(g); continue; }
                        // PIC code reaches globals through a GOT slot: follow one level.
                        for (ghidra.program.model.symbol.Reference r2 : getReferencesTo(r.getFromAddress())) {
                            Function g2 = getFunctionContaining(r2.getFromAddress());
                            if (g2 != null) seen.add(g2);
                        }
                    }
                out.println("// ===== " + a + ": " + seen.size() + " functions");
                for (Function g : seen) {
                    out.println("// ----- " + g.getEntryPoint() + " " + g.getName(true));
                    DecompileResults r = d.decompileFunction(g, 120, monitor);
                    out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// decompile failed");
                }
                continue;
            }
            if (a.startsWith("0x")) {
                Address ad = toAddr(Long.parseLong(a.substring(2), 16));
                f = getFunctionContaining(ad);
                if (f == null) { // e.g. only reached through a function pointer
                    disassemble(ad);
                    f = createFunction(ad, null);
                }
            } else {
                for (Symbol s : currentProgram.getSymbolTable().getSymbols(a)) {
                    f = getFunctionAt(s.getAddress());
                    if (f != null) break;
                }
                if (f == null) {
                    for (Function g : currentProgram.getFunctionManager().getFunctions(true)) {
                        if (g.getName(true).equals(a) || g.getName(true).endsWith("::" + a) && a.contains("::")) { f = g; break; }
                    }
                }
            }
            out.println("// ===== " + a + (f != null ? " @ " + f.getEntryPoint() + " " + f.getName(true) : " NOT FOUND"));
            if (f == null) continue;
            DecompileResults r = d.decompileFunction(f, 120, monitor);
            out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// decompile failed: " + r.getErrorMessage());
        }
        out.close();
    }
}
