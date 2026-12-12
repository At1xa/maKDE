// Disable slow Objective-C type metadata analysis on large Mach-O targets.
// @category mak4
import java.util.Map;
import ghidra.app.script.GhidraScript;

public class DisableSlowAnalyzers extends GhidraScript {
	@Override
	public void run() throws Exception {
		Map<String, String> options = getCurrentAnalysisOptionsAndValues(currentProgram);
		int disabled = 0;
		for (String name : options.keySet()) {
			if (name.equals("Objective-C Type Metadata Analyzer")
					|| (name.contains("Objective-C Type Metadata") && !name.contains("."))) {
				setAnalysisOption(currentProgram, name, "false");
				println("Disabled analyzer: " + name);
				disabled++;
			}
		}
		if (disabled == 0) {
			println("DisableSlowAnalyzers: no Objective-C Type Metadata analyzer option present");
		}
	}
}
