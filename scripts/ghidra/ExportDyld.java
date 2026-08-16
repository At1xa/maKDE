// Export selected binaries from this Mac's split dyld cache, with Ghidra fixups.
// @category mak4
import java.io.*;
import java.nio.file.*;
import ghidra.app.script.GhidraScript;
import ghidra.app.util.bin.*;
import ghidra.formats.gfilesystem.*;
import ghidra.file.formats.ios.dyldcache.DyldCacheFileSystem;
public class ExportDyld extends GhidraScript {
 public void run() throws Exception {
  String[] args=getScriptArgs();
  if(args.length<3)throw new IllegalArgumentException("cache output-directory image-path...");
  File input=new File(args[0]);
  FileSystemService service=FileSystemService.getInstance();
  FSRL container=service.getLocalFSRL(input);
  ByteProvider bytes=new FileByteProvider(input,container,AccessMode.READ);
  DyldCacheFileSystem fs=new DyldCacheFileSystem(FSRLRoot.nestedFS(container,DyldCacheFileSystem.DYLD_CACHE_FSTYPE),bytes);
  try {
   fs.mount(monitor);
   for(int i=2;i<args.length;i++){
    GFile image=fs.lookup(args[i]);
    if(image==null)throw new IOException("Image not found: "+args[i]);
    File output=new File(args[1],new File(args[i]).getName());
    output.getParentFile().mkdirs();
    try(ByteProvider provider=fs.getByteProvider(image,monitor); InputStream stream=provider.getInputStream(0)){
     Files.copy(stream,output.toPath(),StandardCopyOption.REPLACE_EXISTING);
    }
    println("EXPORTED "+args[i]+" -> "+output+" ("+output.length()+" bytes)");
   }
  } finally { fs.close(); }
 }
}
