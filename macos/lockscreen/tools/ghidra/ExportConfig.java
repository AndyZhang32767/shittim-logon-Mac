// Exports the functions that reference the settings UI strings, plus selected parsers.
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;

public class ExportConfig extends GhidraScript {
 public void run() throws Exception {
  File out = new File(getScriptArgs()[0]); out.mkdirs();
  TreeMap<Long,Function> selected = new TreeMap<>();
  PrintWriter refs = new PrintWriter(new File(out,"ui-references.tsv"),"UTF-8");
  refs.println("string_address\treference\tfunction\ttext");
  Address start = toAddr(0x1400eca58L), end = toAddr(0x1400f7fffL);
  AddressIterator destinations = currentProgram.getReferenceManager().getReferenceDestinationIterator(start,true);
  while(destinations.hasNext()) {
   Address destination = destinations.next(); if(destination.compareTo(end)>0) break;
   for (Reference r : getReferencesTo(destination)) {
   Function f = getFunctionContaining(r.getFromAddress());
   if(f!=null) {
    StringBuilder text = new StringBuilder();
    for(int k=0;k<256;k++) { int c=getShort(r.getToAddress().add(k*2)) & 0xffff; if(c==0)break;text.append((char)c); }
    refs.println(r.getToAddress()+"\t"+r.getFromAddress()+"\t"+f.getEntryPoint()+"\t"+text.toString().replace('\n',' ').replace('\r',' '));
    selected.put(f.getEntryPoint().getOffset(),f);
   }
  }
  }
  refs.close();
  for(long a:new long[]{0x140069510L,0x140069650L,0x140082ef4L,0x140083398L,0x14007e3b0L}) {
   Function f=getFunctionContaining(toAddr(a));if(f!=null)selected.put(f.getEntryPoint().getOffset(),f);
  }
  DecompInterface decomp = new DecompInterface();
  decomp.openProgram(currentProgram);
  PrintWriter index=new PrintWriter(new File(out,"functions.tsv"),"UTF-8");
  index.println("address\tname\tdecompiled");
  for(Function f:selected.values()) {
   monitor.checkCancelled();
   DecompileResults result=decomp.decompileFunction(f,90,monitor);
   boolean ok=result.decompileCompleted();
   index.println(f.getEntryPoint()+"\t"+f.getName()+"\t"+ok);
   try(PrintWriter file=new PrintWriter(new File(out,f.getEntryPoint()+".c"),"UTF-8")) {
    file.println("/* Ghidra 12.2 output. Inferred types and names; not original source. */");
    file.println(ok?result.getDecompiledFunction().getC():result.getErrorMessage());
   }
  }
  index.close();decomp.dispose();println("Exported "+selected.size()+" UI/parser functions to "+out);
 }
}
