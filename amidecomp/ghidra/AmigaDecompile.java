// Baut aus den Projektdateien von amidecomp Ghidra-Programme auf und schreibt Pseudo-C.
// @category Amiga
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.util.*;

import com.google.gson.*;

import ghidra.app.decompiler.*;
import ghidra.app.script.GhidraScript;
import ghidra.program.database.ProgramDB;
import ghidra.program.model.address.*;
import ghidra.program.model.data.*;
import ghidra.program.model.lang.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.*;

public class AmigaDecompile extends GhidraScript {
	private Program prog;
	private AddressSpace ram;

	private Address at(long off) {
		return ram.getAddress(off);
	}

	@Override
	public void run() throws Exception {
		for (String line : Files.readAllLines(Path.of(getScriptArgs()[0]), StandardCharsets.UTF_8)) {
			if (line.isBlank()) {
				continue;
			}
			Path json = Path.of(line);
			try {
				process(json);
			}
			catch (Exception e) {
				e.printStackTrace();
				System.out.println("AMIDECOMP-FEHLER " + json + ": " + e);
			}
		}
	}

	private void process(Path file) throws Exception {
		JsonObject m = JsonParser.parseString(Files.readString(file)).getAsJsonObject();
		// MC68020 ist die kleinste Variante, die Ghidra anbietet
		Language lang = ghidra.program.util.DefaultLanguageService.getLanguageService()
				.getLanguage(new LanguageID("68000:BE:32:MC68020"));
		ProgramDB db = new ProgramDB(m.get("name").getAsString(), lang, lang.getDefaultCompilerSpec(), this);
		prog = db;
		ram = prog.getAddressFactory().getDefaultAddressSpace();
		int tx = prog.startTransaction("amidecomp");
		boolean ok = false;
		try {
			build(m);
			ghidra.app.plugin.core.analysis.AutoAnalysisManager mgr =
				ghidra.app.plugin.core.analysis.AutoAnalysisManager.getAnalysisManager(prog);
			mgr.initializeOptions();
			mgr.reAnalyzeAll(null);
			mgr.startAnalysis(monitor);
			calls(m);
			write(m);
			ok = true;
		}
		finally {
			prog.endTransaction(tx, ok);
			prog.release(this);
		}
	}

	private void label(long addr, String name) throws Exception {
		prog.getSymbolTable().createLabel(at(addr), name, SourceType.USER_DEFINED).setPrimary();
	}

	private void disassemble(long addr) {
		ghidra.program.disassemble.Disassembler
				.getDisassembler(prog, monitor, null)
				.disassemble(at(addr), null, true);
	}

	private void build(JsonObject m) throws Exception {
		Memory mem = prog.getMemory();
		int n = 0;
		for (JsonElement e : m.getAsJsonArray("segments")) {
			JsonObject s = e.getAsJsonObject();
			long size = s.get("size").getAsLong();
			if (size == 0) {
				continue;
			}
			byte[] data = Base64.getDecoder().decode(s.get("data").getAsString());
			String kind = s.get("kind").getAsString();
			MemoryBlock b = mem.createInitializedBlock("hunk" + s.get("index").getAsInt() + "_" + kind,
				at(s.get("base").getAsLong()), new ByteArrayInputStream(data), size, monitor, false);
			b.setPermissions(true, true, kind.equals("CODE"));
			n++;
		}
		block(4, 4, "SysBase", false);
		label(4, "SysBase");
		prog.getListing().createData(at(4), new PointerDataType(VoidDataType.dataType));
		block(0xBFD000L, 0x2000, "CIA", true);
		block(0xDFF000L, 0x200, "CUSTOM", true);
		for (Map.Entry<String, JsonElement> e : m.getAsJsonObject("registers").entrySet()) {
			long addr = Long.parseLong(e.getKey());
			label(addr, e.getValue().getAsString());
			prog.getListing().createData(at(addr),
				addr >= 0xDFF000L ? UnsignedShortDataType.dataType : ByteDataType.dataType);
		}
		for (Map.Entry<String, JsonElement> e : m.getAsJsonObject("labels").entrySet()) {
			long addr = Long.parseLong(e.getKey());
			if (mem.contains(at(addr))) {
				label(addr, e.getValue().getAsString());
			}
		}
		if (m.has("a4")) {
			Register a4 = prog.getRegister("A4");
			for (MemoryBlock b : mem.getBlocks()) {
				if (b.isExecute() && b.getName().startsWith("hunk")) {
					prog.getProgramContext().setValue(a4, b.getStart(), b.getEnd(),
						java.math.BigInteger.valueOf(m.get("a4").getAsLong()));
				}
			}
		}
		for (JsonElement e : m.getAsJsonArray("code")) {
			disassemble(e.getAsLong());
		}
		for (JsonElement e : m.getAsJsonArray("pointers")) {
			Address a = at(e.getAsLong());
			if (prog.getListing().getInstructionContaining(a) == null) {
				try {
					prog.getListing().createData(a, new PointerDataType());
				}
				catch (Exception x) {
					// ueberlappt mit anderen Daten, unkritisch
				}
			}
		}
		for (JsonElement e : m.getAsJsonArray("functions")) {
			Address a = at(e.getAsLong());
			if (prog.getFunctionManager().getFunctionAt(a) == null) {
				new ghidra.app.cmd.function.CreateFunctionCmd(a).applyTo(prog, monitor);
			}
		}
		osFunctions(m);
		calls(m);
	}

	private void block(long addr, long size, String name, boolean vol) throws Exception {
		MemoryBlock b = prog.getMemory().createUninitializedBlock(name, at(addr), size, false);
		b.setPermissions(true, true, false);
		b.setVolatile(vol);
	}

	/** Platzhalter fuer OS-Funktionen, Parameter liegen in den Registern laut FD-Datei. */
	private void osFunctions(JsonObject m) throws Exception {
		JsonArray fns = m.getAsJsonArray("os");
		if (fns.isEmpty()) {
			return;
		}
		long base = 0xF0000000L;
		block(base, fns.size() * 4L, "AmigaOS", false);
		for (JsonElement e : fns) {
			JsonObject f = e.getAsJsonObject();
			Address a = at(f.get("addr").getAsLong());
			Function fn = prog.getFunctionManager().createFunction(f.get("name").getAsString(), a,
				new AddressSet(a, a.add(3)), SourceType.USER_DEFINED);
			List<Variable> params = new ArrayList<>();
			Set<String> names = new HashSet<>();
			for (JsonElement p : f.getAsJsonArray("args")) {
				String[] rn = p.getAsString().split(":");
				Register r = prog.getRegister(rn[0].toUpperCase());
				if (r == null) {
					continue;
				}
				DataType t = rn[0].startsWith("a") ? new PointerDataType(VoidDataType.dataType)
						: Undefined4DataType.dataType;
				String name = names.add(rn[1]) ? rn[1] : rn[1] + "_" + rn[0];
				params.add(new ParameterImpl(name, t, r, prog));
			}
			Variable ret = new ReturnParameterImpl(Undefined4DataType.dataType, prog.getRegister("D0"), prog);
			fn.updateFunction("__stdcall", ret, params, Function.FunctionUpdateType.CUSTOM_STORAGE, true,
				SourceType.USER_DEFINED);
			// Keine Argumente auf dem Stack: der Aufruf entfernt nur die Ruecksprungadresse
			fn.setStackPurgeSize(0);
		}
	}

	private void calls(JsonObject m) {
		ReferenceManager rm = prog.getReferenceManager();
		for (JsonElement e : m.getAsJsonArray("calls")) {
			JsonArray c = e.getAsJsonArray();
			Address from = at(c.get(0).getAsLong());
			Instruction ins = prog.getListing().getInstructionAt(from);
			if (ins == null) {
				continue;
			}
			if (ins.getMnemonicString().startsWith("jmp")) {
				ins.setFlowOverride(FlowOverride.CALL_RETURN);
			}
			Reference r = rm.addMemoryReference(from, at(c.get(1).getAsLong()),
				RefType.CALL_OVERRIDE_UNCONDITIONAL, SourceType.USER_DEFINED, Reference.MNEMONIC);
			rm.setPrimary(r, true);
		}
	}

	/**
	 * Aztec C und andere 16-Bit-Compiler legen short-Parameter ohne Auffuellung auf den Stack.
	 * Ghidras Standardkonvention verlangt 4-Byte-Ausrichtung und scheitert an solchen Funktionen.
	 */
	private static final String STACK16 = """
			<prototype name="stack16" extrapop="4" stackshift="4">
			  <input><pentry minsize="1" maxsize="500" align="2"><addr offset="4" space="stack"/></pentry></input>
			  <output><pentry minsize="1" maxsize="4"><register name="D0"/></pentry></output>
			  <unaffected>
			    <register name="D2"/><register name="D3"/><register name="D4"/><register name="D5"/>
			    <register name="D6"/><register name="D7"/><register name="A2"/><register name="A3"/>
			    <register name="A4"/><register name="A5"/><register name="A6"/><register name="SP"/>
			  </unaffected>
			  <killedbycall>
			    <register name="D0"/><register name="D1"/><register name="A0"/><register name="A1"/>
			  </killedbycall>
			</prototype>""";

	private static boolean done(DecompileResults r) {
		return r != null && r.decompileCompleted() && r.getDecompiledFunction() != null;
	}

	private DecompileResults[] decompileAll(List<Function> fns) throws Exception {
		DecompileResults[] res = new DecompileResults[fns.size()];
		java.util.concurrent.atomic.AtomicInteger next = new java.util.concurrent.atomic.AtomicInteger();
		List<Thread> threads = new ArrayList<>();
		int n = Math.max(1, Math.min(3, Runtime.getRuntime().availableProcessors() - 1));
		for (int t = 0; t < n; t++) {
			Thread th = new Thread(() -> {
				DecompInterface di = new DecompInterface();
				try {
					di.setOptions(new DecompileOptions());
					di.openProgram(prog);
					for (int i; (i = next.getAndIncrement()) < res.length;) {
						res[i] = di.decompileFunction(fns.get(i), 60, monitor);
					}
				}
				finally {
					di.dispose();
				}
			});
			threads.add(th);
			th.start();
		}
		for (Thread th : threads) {
			th.join();
		}
		return res;
	}

	private void write(JsonObject m) throws Exception {
		Path out = Path.of(m.get("out").getAsString());
		Files.createDirectories(out.getParent());
		List<Function> fns = new ArrayList<>();
		for (Function f : prog.getFunctionManager().getFunctions(true)) {
			if (f.getEntryPoint().getOffset() < 0xF0000000L) {
				fns.add(f);
			}
		}
		DecompileResults[] res = decompileAll(fns);
		List<Function> retry = new ArrayList<>();
		for (int i = 0; i < res.length; i++) {
			if (!done(res[i])) {
				retry.add(fns.get(i));
			}
		}
		if (!retry.isEmpty()) {
			new ghidra.program.database.SpecExtension(prog).addReplaceCompilerSpecExtension(STACK16, monitor);
			for (Function f : retry) {
				f.updateFunction("stack16", null, List.of(),
					Function.FunctionUpdateType.DYNAMIC_STORAGE_FORMAL_PARAMS, true, SourceType.DEFAULT);
				f.setSignatureSource(SourceType.DEFAULT);
			}
			DecompileResults[] again = decompileAll(retry);
			for (int i = 0; i < again.length; i++) {
				res[fns.indexOf(retry.get(i))] = again[i];
			}
		}
		StringBuilder protos = new StringBuilder();
		StringBuilder body = new StringBuilder();
		int good = 0, bad = 0;
		for (int i = 0; i < res.length; i++) {
			Function f = fns.get(i);
			DecompileResults r = res[i];
			if (done(r)) {
				protos.append(r.getDecompiledFunction().getSignature()).append('\n');
				body.append("\n/* ").append(f.getEntryPoint()).append(" */")
						.append(r.getDecompiledFunction().getC());
				good++;
			}
			else {
				body.append("\n/* ").append(f.getEntryPoint()).append(' ').append(f.getName())
						.append(": nicht dekompilierbar: ")
						.append(r == null ? "" : r.getErrorMessage().trim().replace("*/", "")).append(" */\n");
				bad++;
			}
		}
		Files.writeString(out, m.get("header").getAsString() + "\n" + protos + body);
		if (m.has("dump")) {
			StringBuilder d = new StringBuilder();
			for (Instruction i : prog.getListing().getInstructions(true)) {
				d.append(i.getAddress().getOffset()).append(' ').append(i.getLength()).append(' ')
						.append(i.getMnemonicString()).append('\n');
			}
			Files.writeString(Path.of(m.get("dump").getAsString()), d);
		}
		System.out.println("AMIDECOMP " + out + ": " + good + " Funktionen dekompiliert, " + bad + " Fehler");
	}
}
