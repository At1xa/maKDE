// Demangle Swift symbols and apply __swiftcall / 4-double return ABI fixes.
// @category mak4
import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.pcode.HighFunction;
import ghidra.program.model.pcode.HighFunctionDBUtil;
import ghidra.program.model.address.Address;
import ghidra.program.model.address.AddressSetView;
import ghidra.program.model.block.BasicBlockModel;
import ghidra.program.model.block.CodeBlock;
import ghidra.program.model.block.CodeBlockReference;
import ghidra.program.model.block.CodeBlockReferenceIterator;
import ghidra.program.model.data.CategoryPath;
import ghidra.program.model.data.DataType;
import ghidra.program.model.data.DataTypeConflictHandler;
import ghidra.program.model.data.DataTypeManager;
import ghidra.program.model.data.DoubleDataType;
import ghidra.program.model.data.StructureDataType;
import ghidra.program.model.data.Undefined;
import ghidra.program.model.data.VoidDataType;
import ghidra.program.model.lang.Register;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.listing.InstructionIterator;
import ghidra.program.model.listing.Listing;
import ghidra.program.model.symbol.LabelHistory;
import ghidra.program.model.symbol.SourceType;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolTable;

public class ApplySwiftABI extends GhidraScript {
	private static final int DEMANGLE_BATCH = 500;
	private static final int MAX_CFG_BLOCKS = 64;
	private static final int MAX_BACKTRACK_INSTS = 48;

	private Register x20;
	private Register w20;
	private Register sp;
	private Register x29;
	private final Register[] dRet = new Register[4];
	private final Register[] qRet = new Register[4];

	private static boolean isSwiftMangled(String name) {
		return name != null && (name.startsWith("_$s") || name.startsWith("$s"));
	}

	private static String findSwiftSymbol(Function fn, SymbolTable symtab) {
		String name = fn.getName();
		if (isSwiftMangled(name)) {
			return name;
		}
		for (Symbol sym : symtab.getSymbols(fn.getEntryPoint())) {
			String sname = sym.getName();
			if (isSwiftMangled(sname)) {
				return sname;
			}
		}
		for (LabelHistory history : symtab.getLabelHistory(fn.getEntryPoint())) {
			String hname = history.getLabelString();
			if (isSwiftMangled(hname)) {
				return hname;
			}
		}
		return null;
	}

	private Map<String, String> batchDemangle(List<String> mangledList) throws Exception {
		Map<String, String> result = new HashMap<>();
		for (int start = 0; start < mangledList.size(); start += DEMANGLE_BATCH) {
			monitor.checkCancelled();
			int end = Math.min(start + DEMANGLE_BATCH, mangledList.size());
			List<String> batch = mangledList.subList(start, end);
			ProcessBuilder pb = new ProcessBuilder("/usr/bin/xcrun", "swift-demangle", "--compact");
			pb.redirectError(ProcessBuilder.Redirect.DISCARD);
			Process proc = pb.start();
			List<String> outLines = new ArrayList<>(batch.size());
			Thread reader = new Thread(() -> {
				try (BufferedReader br = new BufferedReader(
						new InputStreamReader(proc.getInputStream(), StandardCharsets.UTF_8))) {
					String line;
					while ((line = br.readLine()) != null) {
						outLines.add(line);
					}
				} catch (Exception ignored) {
				}
			});
			reader.start();
			try (BufferedWriter bw = new BufferedWriter(
					new OutputStreamWriter(proc.getOutputStream(), StandardCharsets.UTF_8))) {
				for (String sym : batch) {
					bw.write(sym);
					bw.newLine();
				}
			}
			int code = proc.waitFor();
			reader.join();
			if (code == 0 && outLines.size() == batch.size()) {
				for (int i = 0; i < batch.size(); i++) {
					String m = batch.get(i);
					String d = outLines.get(i);
					if (d != null && !d.isEmpty() && !d.equals(m)) {
						result.put(m, d);
					}
				}
			} else {
				printerr("swift-demangle batch failed (code=" + code + ", in=" + batch.size()
					+ ", out=" + outLines.size() + ")");
			}
		}
		return result;
	}

	private static boolean objectMatchesReg(Object obj, Register a, Register b) {
		if (!(obj instanceof Register r)) {
			return false;
		}
		return r.equals(a) || (b != null && r.equals(b));
	}

	private static boolean objectsContainReg(Object[] objs, Register a, Register b) {
		if (objs == null) {
			return false;
		}
		for (Object obj : objs) {
			if (objectMatchesReg(obj, a, b)) {
				return true;
			}
		}
		return false;
	}

	private boolean isStackSpillOfX20(Instruction inst) {
		String mnem = inst.getMnemonicString().toLowerCase(Locale.ROOT);
		if (!mnem.equals("stp") && !mnem.equals("str") && !mnem.equals("stur")) {
			return false;
		}
		int n = inst.getNumOperands();
		if (n < 2) {
			return false;
		}
		Object[] addrObjs = inst.getOpObjects(n - 1);
		if (objectsContainReg(addrObjs, x20, w20)) {
			return false;
		}
		if (!objectsContainReg(addrObjs, sp, x29)) {
			return false;
		}
		for (int i = 0; i < n - 1; i++) {
			if (objectsContainReg(inst.getOpObjects(i), x20, w20)) {
				return true;
			}
		}
		return false;
	}

	private boolean readsX20BeforeWrite(Function fn, BasicBlockModel bbm, Listing listing)
			throws Exception {
		if (x20 == null || fn.isExternal() || fn.isThunk()) {
			return false;
		}
		String fnName = fn.getName();
		if (fnName.startsWith("-[") || fnName.startsWith("+[")) {
			return false;
		}
		if (fn.getParameterCount() >= 2
				&& "self".equals(fn.getParameter(0).getName())
				&& "_cmd".equals(fn.getParameter(1).getName())) {
			return false;
		}
		AddressSetView body = fn.getBody();
		CodeBlock entry = bbm.getCodeBlockAt(fn.getEntryPoint(), monitor);
		if (entry == null) {
			InstructionIterator it = listing.getInstructions(body, true);
			int count = 0;
			while (it.hasNext() && count++ < 64) {
				Instruction inst = it.next();
				if (isStackSpillOfX20(inst)) {
					continue;
				}
				if (objectsContainReg(inst.getInputObjects(), x20, w20)) {
					return true;
				}
				if (objectsContainReg(inst.getResultObjects(), x20, w20)) {
					return false;
				}
			}
			return false;
		}
		Set<Address> visited = new HashSet<>();
		ArrayDeque<CodeBlock> queue = new ArrayDeque<>();
		visited.add(entry.getFirstStartAddress());
		queue.add(entry);
		while (!queue.isEmpty() && visited.size() <= MAX_CFG_BLOCKS) {
			monitor.checkCancelled();
			CodeBlock block = queue.poll();
			boolean written = false;
			InstructionIterator it = listing.getInstructions(block, true);
			while (it.hasNext()) {
				Instruction inst = it.next();
				if (isStackSpillOfX20(inst)) {
					continue;
				}
				if (objectsContainReg(inst.getInputObjects(), x20, w20)) {
					return true;
				}
				if (objectsContainReg(inst.getResultObjects(), x20, w20)) {
					written = true;
					break;
				}
			}
			if (written) {
				continue;
			}
			CodeBlockReferenceIterator dests = block.getDestinations(monitor);
			while (dests.hasNext()) {
				CodeBlockReference ref = dests.next();
				if (ref.getFlowType().isCall()) {
					continue;
				}
				Address dst = ref.getDestinationAddress();
				if (!body.contains(dst) || !visited.add(dst)) {
					continue;
				}
				CodeBlock next = bbm.getCodeBlockAt(dst, monitor);
				if (next != null) {
					queue.add(next);
				}
			}
		}
		return false;
	}

	private int returnMaskFromBlock(CodeBlock block, Address endAddr, Listing listing,
			int currentMask, int storedMask, int depth, BasicBlockModel bbm,
			AddressSetView body, Set<Address> seenBlocks) throws Exception {
		List<Instruction> insts = new ArrayList<>();
		InstructionIterator it = listing.getInstructions(block, true);
		while (it.hasNext()) {
			Instruction inst = it.next();
			if (endAddr != null && inst.getAddress().compareTo(endAddr) >= 0) {
				break;
			}
			insts.add(inst);
		}
		int mask = currentMask;
		int localStored = storedMask;
		boolean hitCall = false;
		int checked = 0;
		for (int i = insts.size() - 1; i >= 0 && checked < MAX_BACKTRACK_INSTS; i--, checked++) {
			Instruction inst = insts.get(i);
			if (inst.getFlowType().isCall()) {
				hitCall = true;
				break;
			}
			String mnem = inst.getMnemonicString().toLowerCase(Locale.ROOT);
			if (mnem.equals("stp") || mnem.equals("str") || mnem.equals("stur")) {
				Object[] inputs = inst.getInputObjects();
				for (int lane = 0; lane < 4; lane++) {
					if (objectsContainReg(inputs, qRet[lane], null)) {
						localStored |= (1 << lane);
					}
				}
			}
			Object[] res = inst.getResultObjects();
			for (int lane = 0; lane < 4; lane++) {
				if (objectsContainReg(res, dRet[lane], null)) {
					mask |= (1 << lane);
				} else if (objectsContainReg(res, qRet[lane], null)
						&& (localStored & (1 << lane)) == 0) {
					mask |= (1 << lane);
				}
			}
			if (mask == 0x0f) {
				return mask;
			}
		}
		if (hitCall || depth <= 0 || mask == 0x0f) {
			return mask;
		}
		CodeBlockReferenceIterator srcs = block.getSources(monitor);
		while (srcs.hasNext()) {
			CodeBlockReference ref = srcs.next();
			if (ref.getFlowType().isCall()) {
				continue;
			}
			Address srcAddr = ref.getSourceAddress();
			if (!body.contains(srcAddr)) {
				continue;
			}
			CodeBlock pred = bbm.getFirstCodeBlockContaining(srcAddr, monitor);
			if (pred == null || !seenBlocks.add(pred.getFirstStartAddress())) {
				continue;
			}
			int predMask = returnMaskFromBlock(pred, null, listing, mask, localStored,
				depth - 1, bbm, body, seenBlocks);
			if (predMask == 0x0f) {
				return 0x0f;
			}
		}
		return mask;
	}

	private boolean writesD0ThroughD3BeforeRet(Function fn, BasicBlockModel bbm, Listing listing)
			throws Exception {
		if (fn.isExternal() || fn.isThunk() || dRet[0] == null) {
			return false;
		}
		DataType retType = fn.getReturnType();
		boolean unresolved = (retType == null || retType == DataType.DEFAULT
			|| VoidDataType.isVoidDataType(retType) || Undefined.isUndefined(retType));
		if (!unresolved) {
			return false;
		}
		AddressSetView body = fn.getBody();
		InstructionIterator it = listing.getInstructions(body, true);
		while (it.hasNext()) {
			monitor.checkCancelled();
			Instruction inst = it.next();
			if (!inst.getFlowType().isTerminal()) {
				continue;
			}
			String mnem = inst.getMnemonicString().toLowerCase(Locale.ROOT);
			if (!mnem.startsWith("ret")) {
				continue;
			}
			CodeBlock retBlock = bbm.getFirstCodeBlockContaining(inst.getAddress(), monitor);
			if (retBlock == null) {
				continue;
			}
			Set<Address> seen = new HashSet<>();
			seen.add(retBlock.getFirstStartAddress());
			int mask = returnMaskFromBlock(retBlock, inst.getAddress(), listing, 0, 0,
				2, bbm, body, seen);
			if (mask == 0x0f) {
				return true;
			}
		}
		return false;
	}

	private DataType getOrCreateSwiftDouble4() {
		DataTypeManager dtm = currentProgram.getDataTypeManager();
		DataType existing = dtm.getDataType(CategoryPath.ROOT, "SwiftDouble4");
		if (existing != null && existing.getLength() == 32) {
			return existing;
		}
		StructureDataType dt = new StructureDataType(CategoryPath.ROOT, "SwiftDouble4", 0, dtm);
		dt.add(DoubleDataType.dataType, "f0", null);
		dt.add(DoubleDataType.dataType, "f1", null);
		dt.add(DoubleDataType.dataType, "f2", null);
		dt.add(DoubleDataType.dataType, "f3", null);
		return dtm.addDataType(dt, DataTypeConflictHandler.KEEP_HANDLER);
	}

	@Override
	public void run() throws Exception {
		if (currentProgram.getCompilerSpec().getCallingConvention("__swiftcall") == null) {
			throw new IllegalStateException("Missing __swiftcall in compiler spec; run scripts/reverse.lua setup");
		}
		x20 = currentProgram.getRegister("x20");
		w20 = currentProgram.getRegister("w20");
		sp = currentProgram.getRegister("sp");
		x29 = currentProgram.getRegister("x29");
		for (int i = 0; i < 4; i++) {
			dRet[i] = currentProgram.getRegister("d" + i);
			qRet[i] = currentProgram.getRegister("q" + i);
		}

		SymbolTable symtab = currentProgram.getSymbolTable();
		Listing listing = currentProgram.getListing();
		BasicBlockModel bbm = new BasicBlockModel(currentProgram);

		Map<Function, String> swiftFuncs = new LinkedHashMap<>();
		List<String> uniqueMangled = new ArrayList<>();
		Set<String> seenMangled = new HashSet<>();
		List<Function> allInternal = new ArrayList<>();

		for (Function fn : currentProgram.getFunctionManager().getFunctions(true)) {
			monitor.checkCancelled();
			if (fn.isExternal()) {
				continue;
			}
			allInternal.add(fn);
			String mangled = findSwiftSymbol(fn, symtab);
			if (mangled != null) {
				swiftFuncs.put(fn, mangled);
				if (seenMangled.add(mangled)) {
					uniqueMangled.add(mangled);
				}
			}
		}

		Map<String, String> demangledMap = uniqueMangled.isEmpty()
			? Map.of() : batchDemangle(uniqueMangled);
		DataType swiftDouble4 = getOrCreateSwiftDouble4();

		int commented = 0;
		int swiftCallTagged = 0;
		int x20Tagged = 0;
		int double4Tagged = 0;
		DecompInterface decomp = null;

		try {
			for (Function fn : allInternal) {
				monitor.checkCancelled();
				String mangled = swiftFuncs.get(fn);
				boolean isSwift = (mangled != null);
				if (isSwift) {
					String demangled = demangledMap.get(mangled);
					if (demangled != null) {
						String tag = "Swift: " + demangled;
						String existing = getPlateComment(fn.getEntryPoint());
						if (existing == null || existing.isEmpty()) {
							setPlateComment(fn.getEntryPoint(), tag);
							commented++;
						} else if (!existing.contains(demangled) && !existing.contains(tag)) {
							setPlateComment(fn.getEntryPoint(), tag + "\n" + existing);
							commented++;
						}
					}
				}
				boolean readsX20 = !isSwift && readsX20BeforeWrite(fn, bbm, listing);
				if (isSwift || readsX20) {
					String cc = fn.getCallingConventionName();
					boolean canSet = (cc == null
						|| cc.equals(Function.UNKNOWN_CALLING_CONVENTION_STRING)
						|| cc.equals(Function.DEFAULT_CALLING_CONVENTION_STRING)
						|| cc.equals("__cdecl"));
					if (canSet) {
						try {
							fn.setCallingConvention("__swiftcall");
							swiftCallTagged++;
							if (readsX20) {
								x20Tagged++;
							}
						} catch (Exception e) {
							printerr("Cannot set __swiftcall on " + fn.getName() + " @ "
								+ fn.getEntryPoint() + ": " + e.getMessage());
						}
					}
				}
				if (writesD0ThroughD3BeforeRet(fn, bbm, listing)) {
					try {
						if (fn.getParameterCount() == 0
								&& fn.getSignatureSource() == SourceType.DEFAULT) {
							if (decomp == null) {
								decomp = new DecompInterface();
								decomp.toggleCCode(false);
								decomp.openProgram(currentProgram);
							}
							DecompileResults res = decomp.decompileFunction(fn, 10, monitor);
							HighFunction hf = res != null ? res.getHighFunction() : null;
							if (hf != null) {
								HighFunctionDBUtil.commitParamsToDatabase(hf, true,
									HighFunctionDBUtil.ReturnCommitOption.NO_COMMIT,
									SourceType.ANALYSIS);
							}
						}
						fn.setReturnType(swiftDouble4, SourceType.ANALYSIS);
						double4Tagged++;
					} catch (Exception e) {
						printerr("Cannot set SwiftDouble4 on " + fn.getName() + " @ "
							+ fn.getEntryPoint() + ": " + e.getMessage());
					}
				}
			}
		} finally {
			if (decomp != null) {
				decomp.dispose();
			}
		}

		println("ApplySwiftABI: swift=" + swiftFuncs.size() + ", commented=" + commented
			+ ", __swiftcall=" + swiftCallTagged + " (x20=" + x20Tagged + ")"
			+ ", SwiftDouble4=" + double4Tagged);
	}
}
