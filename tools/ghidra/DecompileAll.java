// Export Ghidra pseudocode and a function manifest for local reconstruction.
// The output is analysis material, NOT directly compilable C/C++.
import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;

import java.io.BufferedWriter;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.util.ArrayList;
import java.util.List;

public class DecompileAll extends GhidraScript {
    private static String json(String value) {
        if (value == null) {
            return "null";
        }
        StringBuilder result = new StringBuilder("\"");
        for (int index = 0; index < value.length(); index++) {
            char character = value.charAt(index);
            switch (character) {
                case '\"': result.append("\\\""); break;
                case '\\': result.append("\\\\"); break;
                case '\b': result.append("\\b"); break;
                case '\f': result.append("\\f"); break;
                case '\n': result.append("\\n"); break;
                case '\r': result.append("\\r"); break;
                case '\t': result.append("\\t"); break;
                default:
                    if (character < 0x20) {
                        result.append(String.format("\\u%04x", (int) character));
                    } else {
                        result.append(character);
                    }
            }
        }
        return result.append("\"").toString();
    }

    private static String safeName(Function function) {
        String name = function.getName().replaceAll("[^A-Za-z0-9_.-]", "_");
        if (name.length() > 80) {
            name = name.substring(0, 80);
        }
        return function.getEntryPoint().toString() + "_" + name + ".c";
    }

    @Override
    public void run() throws Exception {
        String[] arguments = getScriptArgs();
        if (arguments.length < 1) {
            throw new IllegalArgumentException("Usage: DecompileAll.java OUTPUT_DIRECTORY");
        }
        Path output = Paths.get(arguments[0]).toAbsolutePath().normalize();
        int decompileTimeout = arguments.length > 1 ? Integer.parseInt(arguments[1]) : 120;
        Files.createDirectories(output);
        Path functionsDirectory = output.resolve("functions");
        Files.createDirectories(functionsDirectory);

        DecompInterface decompiler = new DecompInterface();
        decompiler.toggleCCode(true);
        decompiler.toggleSyntaxTree(false);
        decompiler.setSimplificationStyle("decompile");
        if (!decompiler.openProgram(currentProgram)) {
            throw new IOException("Unable to initialize Ghidra decompiler: " +
                decompiler.getLastMessage());
        }

        List<String> manifest = new ArrayList<>();
        int successCount = 0;
        int failureCount = 0;
        int skippedCount = 0;
        try (BufferedWriter combined = Files.newBufferedWriter(
                output.resolve("decompiled-all.c"), StandardCharsets.UTF_8)) {
            combined.write("/* Ghidra pseudocode for local analysis only.\n");
            combined.write(" * This file is not directly compilable C/C++.\n");
            combined.write(" * Program: " + currentProgram.getName() + "\n");
            combined.write(" * SHA-256: " + currentProgram.getExecutableSHA256() + "\n*/\n\n");

            FunctionIterator functions = currentProgram.getFunctionManager().getFunctions(true);
            while (functions.hasNext() && !monitor.isCancelled()) {
                Function function = functions.next();
                String address = function.getEntryPoint().toString();
                if (function.isExternal() || function.getBody().getNumAddresses() == 0) {
                    skippedCount++;
                    manifest.add("    {\"address\":\"" + address + "\",\"name\":" +
                        json(function.getName()) + ",\"status\":\"skipped\"}");
                    continue;
                }

                DecompileResults result = decompiler.decompileFunction(function, decompileTimeout, monitor);
                String filename = safeName(function);
                String status;
                String error = null;
                if (result.decompileCompleted() && result.getDecompiledFunction() != null) {
                    String pseudocode = result.getDecompiledFunction().getC();
                    String header = "/* address=0x" + address + " name=" +
                        function.getName().replace("*/", "* /") +
                        " signature=" + function.getSignature().getPrototypeString()
                            .replace("*/", "* /") + " */\n";
                    Files.writeString(functionsDirectory.resolve(filename), header + pseudocode,
                        StandardCharsets.UTF_8);
                    combined.write(header);
                    combined.write(pseudocode);
                    combined.write("\n\n");
                    status = "ok";
                    successCount++;
                } else {
                    status = "error";
                    error = result.getErrorMessage();
                    if (error == null) {
                        error = "Decompilation did not complete";
                    }
                    failureCount++;
                }
                manifest.add("    {\"address\":\"" + address + "\",\"name\":" +
                    json(function.getName()) + ",\"size\":" +
                    function.getBody().getNumAddresses() + ",\"signature\":" +
                    json(function.getSignature().getPrototypeString()) + ",\"status\":\"" +
                    status + "\",\"file\":" + (status.equals("ok") ? json("functions/" + filename) : "null") +
                    ",\"error\":" + json(error) + "}");
                if (manifest.size() % 100 == 0) {
                    println("Decompiled " + manifest.size() + " functions...");
                }
            }
        } finally {
            decompiler.dispose();
        }

        String programJson = "{\n" +
            "  \"name\":" + json(currentProgram.getName()) + ",\n" +
            "  \"executable_path\":" + json(currentProgram.getExecutablePath()) + ",\n" +
            "  \"sha256\":" + json(currentProgram.getExecutableSHA256()) + ",\n" +
            "  \"language\":" + json(currentProgram.getLanguageID().getIdAsString()) + ",\n" +
            "  \"compiler_spec\":" + json(currentProgram.getCompilerSpec().getCompilerSpecID().getIdAsString()) + ",\n" +
            "  \"image_base\":\"" + currentProgram.getImageBase() + "\",\n" +
            "  \"function_count\":" + manifest.size() + ",\n" +
            "  \"decompiled\":" + successCount + ",\n" +
            "  \"failed\":" + failureCount + ",\n" +
            "  \"skipped\":" + skippedCount + ",\n" +
            "  \"cancelled\":" + monitor.isCancelled() + ",\n" +
            "  \"notice\":\"Ghidra pseudocode is analysis output, not directly compilable source\"\n" +
            "}\n";
        Files.writeString(output.resolve("program.json"), programJson, StandardCharsets.UTF_8);
        Files.writeString(output.resolve("functions.json"),
            "{\n  \"functions\":[\n" + String.join(",\n", manifest) + "\n  ]\n}\n",
            StandardCharsets.UTF_8);
        println("Decompilation export complete: " + successCount + " ok, " +
            failureCount + " failed, " + skippedCount + " skipped; output=" + output);
    }
}
