// Pre-script: recover register arguments (__fastcall, __thiscall) at call sites.
import ghidra.app.script.GhidraScript;

public class EnableParameterId extends GhidraScript {
    @Override
    public void run() throws Exception {
        setAnalysisOption(currentProgram, "Decompiler Parameter ID", "true");
    }
}
