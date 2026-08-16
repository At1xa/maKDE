// Label actual resident Objective-C implementations before selective decompilation.
// @category mak4
import java.io.*;
import java.nio.file.*;
import java.nio.charset.StandardCharsets;
import ghidra.app.script.GhidraScript;
import ghidra.app.cmd.function.CreateFunctionCmd;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.ParameterImpl;
import ghidra.program.model.data.*;
import ghidra.program.model.symbol.SourceType;
import java.util.ArrayList;
public class ImportObjC extends GhidraScript {
 private String encoding;private int offset;
 private DataType type() {
  while(offset<encoding.length() && "rnNoORV".indexOf(encoding.charAt(offset))>=0)offset++;
  if(offset>=encoding.length())return null;
  char code=encoding.charAt(offset++);DataType result;
  switch(code){
   case 'v':result=VoidDataType.dataType;break;
   case 'B':result=BooleanDataType.dataType;break;
   case 'c':result=CharDataType.dataType;break;
   case 'C':result=UnsignedCharDataType.dataType;break;
   case 's':result=ShortDataType.dataType;break;
   case 'S':result=UnsignedShortDataType.dataType;break;
   case 'i':case 'l':result=IntegerDataType.dataType;break;
   case 'I':case 'L':result=UnsignedIntegerDataType.dataType;break;
   case 'q':result=LongLongDataType.dataType;break;
   case 'Q':result=UnsignedLongLongDataType.dataType;break;
   case 'f':result=FloatDataType.dataType;break;
   case 'd':result=DoubleDataType.dataType;break;
   case '@':
    if(offset<encoding.length() && encoding.charAt(offset)=='?')offset++;
    if(offset<encoding.length() && encoding.charAt(offset)=='"'){
     offset++;while(offset<encoding.length() && encoding.charAt(offset)!='"')offset++;if(offset<encoding.length())offset++;
    }
    result=new PointerDataType(VoidDataType.dataType);break;
   case ':':case '#':case '*':case '?':result=new PointerDataType(VoidDataType.dataType);break;
   case '^':DataType pointed=type();if(pointed==null)return null;result=new PointerDataType(pointed);break;
   // Aggregate/vector/bitfield ABI requires separate layout validation, not guessed types.
   default:return null;
  }
  while(offset<encoding.length() && Character.isDigit(encoding.charAt(offset)))offset++;
  return result;
 }
 private boolean prototype(Function function,String encoded) throws Exception {
  encoding=encoded;offset=0;DataType returns=type();if(returns==null)return false;
  ArrayList<ParameterImpl> parameters=new ArrayList<>();
  while(offset<encoding.length()){
   DataType argument=type();if(argument==null)return false;
   int index=parameters.size();String name=index==0?"self":index==1?"_cmd":"arg"+(index-2);
   parameters.add(new ParameterImpl(name,argument,currentProgram));
  }
  function.setCallingConvention(Function.DEFAULT_CALLING_CONVENTION_STRING);
  function.replaceParameters(parameters,Function.FunctionUpdateType.DYNAMIC_STORAGE_ALL_PARAMS,true,SourceType.USER_DEFINED);
  function.setReturnType(returns,SourceType.USER_DEFINED);return true;
 }
 public void run() throws Exception {
  String[] args=getScriptArgs();if(args.length!=1)throw new IllegalArgumentException("runtime-methods.tsv");
  int renamed=0,typed=0;
  for(String line:Files.readAllLines(Path.of(args[0]),StandardCharsets.UTF_8)){
   String[] fields=line.split("\t");if(fields.length!=3)continue;
   Address entry=currentProgram.getAddressFactory().getDefaultAddressSpace().getAddress(fields[0]);
   if(!currentProgram.getMemory().contains(entry))continue;
   Function function=currentProgram.getFunctionManager().getFunctionAt(entry);
   if(function==null){disassemble(entry);CreateFunctionCmd command=new CreateFunctionCmd(entry);command.applyTo(currentProgram,monitor);function=currentProgram.getFunctionManager().getFunctionAt(entry);}
   if(function==null){printerr("Cannot create runtime method: "+line);continue;}
   // Multiple selectors may share an IMP; retain aliases as labels too.
   createLabel(entry,fields[1],true,SourceType.USER_DEFINED);
   function.setName(fields[1],SourceType.USER_DEFINED);
   if(prototype(function,fields[2]))typed++;
   setPlateComment(entry,"Runtime Objective-C encoding: "+fields[2]);++renamed;
  }
  println("IMPORTED runtime methods: "+renamed+", basic prototypes: "+typed);
  if(renamed==0)throw new IOException("No runtime method addresses match this program");
 }
}
