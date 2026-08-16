// Export matching functions, call references and decompiler diagnostics.
// @category mak4
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.HexFormat;
import java.util.TreeMap;
import java.util.HashSet;
import java.nio.file.Files;
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
public class DecompileSelected extends GhidraScript {
 public void run() throws Exception {
  String[] args=getScriptArgs();
  if(args.length<2)throw new IllegalArgumentException("output-directory name-substring-or-0x-address...");
  HashSet<Function> addressed=new HashSet<>();
  for(int i=1;i<args.length;i++)if(args[i].matches("0x[0-9a-fA-F]+")){
   Function function=currentProgram.getFunctionManager().getFunctionContaining(toAddr(args[i]));
   if(function==null)throw new IllegalArgumentException("No analyzed function contains "+args[i]);
   addressed.add(function);
   println("SELECTED "+args[i]+" -> "+function.getEntryPoint());
  }
  File directory=new File(args[0],currentProgram.getName());directory.mkdirs();
  File indexFile=new File(directory,"functions.tsv");
  TreeMap<String,String> records=new TreeMap<>();
  if(indexFile.exists())for(String record:Files.readAllLines(indexFile.toPath(),StandardCharsets.UTF_8)){
   String[] columns=record.split("\t");if(columns.length==4)records.put(columns[0],record);
  }
  DecompInterface decompiler=new DecompInterface();decompiler.openProgram(currentProgram);
  try {
   for(Function function:currentProgram.getFunctionManager().getFunctions(true)){
    String name=function.getName(true);boolean selected=addressed.contains(function);
    for(int i=1;i<args.length;i++)if(name.toLowerCase().contains(args[i].toLowerCase()))selected=true;
    if(!selected)continue;
    String file=function.getEntryPoint()+".c";
    DecompileResults result=decompiler.decompileFunction(function,60,monitor);
    try(PrintWriter out=new PrintWriter(new File(directory,file),StandardCharsets.UTF_8)){
     out.println("// "+name+" @ "+function.getEntryPoint());
     out.println("// Decompiler output for analysis, not reconstructed source.");
     if(result.decompileCompleted()&&result.getDecompiledFunction()!=null)out.println(result.getDecompiledFunction().getC());
     else {out.println("// DECOMPILATION FAILED: "+result.getErrorMessage());printerr("DECOMPILATION FAILED: "+name+": "+result.getErrorMessage());}
     out.println("// References to this entry point:");
     for(Reference reference:getReferencesTo(function.getEntryPoint()))out.println("// "+reference.getFromAddress()+" "+reference.getReferenceType());
    }
    try(PrintWriter out=new PrintWriter(new File(directory,function.getEntryPoint()+".asm"),StandardCharsets.UTF_8)){
     out.println("; "+name+" @ "+function.getEntryPoint());
     for(Instruction instruction:currentProgram.getListing().getInstructions(function.getBody(),true)){
      out.print(instruction.getAddress()+"  "+HexFormat.of().formatHex(instruction.getBytes())+"  "+instruction);
      for(Reference reference:instruction.getReferencesFrom()){
       Symbol symbol=currentProgram.getSymbolTable().getPrimarySymbol(reference.getToAddress());
       out.print(" ; "+reference.getReferenceType()+" "+reference.getToAddress()+(symbol==null?"":" "+symbol.getName(true)));
      }
      out.println();
     }
    }
    records.put(function.getEntryPoint().toString(),function.getEntryPoint()+"\t"+name+"\t"+file+"\t"+result.decompileCompleted());
    println("DECOMPILED "+name);
   }
   try(PrintWriter index=new PrintWriter(indexFile,StandardCharsets.UTF_8)){
    for(String record:records.values())index.println(record);
   }
  }finally{decompiler.dispose();}
 }
}
