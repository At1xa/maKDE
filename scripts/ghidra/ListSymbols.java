// Search a saved (possibly partially analyzed) project's symbols without modifying it.
// @category mak4
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.TreeSet;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.symbol.*;
public class ListSymbols extends GhidraScript {
 public void run() throws Exception {
  String[] args=getScriptArgs();
  if(args.length<2)throw new IllegalArgumentException("output-file name-substring...");
  TreeSet<String> records=new TreeSet<>();
  for(Symbol symbol:currentProgram.getSymbolTable().getAllSymbols(true)){
   monitor.checkCancelled();
   String name=symbol.getName(true);
   for(int i=1;i<args.length;i++)if(name.toLowerCase(Locale.ROOT).contains(args[i].toLowerCase(Locale.ROOT))){
    records.add(symbol.getAddress()+"\t"+symbol.getSymbolType()+"\t"+name);break;
   }
  }
  try(PrintWriter out=new PrintWriter(new File(args[0]),StandardCharsets.UTF_8)){
   for(String record:records)out.println(record);
  }
  println("SYMBOLS EXPORTED "+records.size());
 }
}
