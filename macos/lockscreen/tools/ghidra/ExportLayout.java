import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.listing.*;
import ghidra.program.model.symbol.*;
import java.io.*;
import java.util.*;
public class ExportLayout extends GhidraScript {
 public void run() throws Exception {
  File out = new File(getScriptArgs()[0]);out.mkdirs();
  TreeMap<Long,Function> chosen=new TreeMap<>();
  Set<Function> frontier=new HashSet<>();
  for(long a:new long[]{0x1400694f8L,0x140037068L,0x140038eb8L,0x1400388e8L,0x140094a28L}) {
   Function f=getFunctionAt(toAddr(a));if(f!=null){chosen.put(a,f);frontier.add(f);}
  }
  PrintWriter edges=new PrintWriter(new File(out,"layout-callers.tsv"),"UTF-8");
  edges.println("callee\tcaller\tcallsite");
  for(int depth=0;depth<3;depth++) {
   Set<Function> next=new HashSet<>();
   for(Function f:frontier)for(Reference r:getReferencesTo(f.getEntryPoint())) {
    Function caller=getFunctionContaining(r.getFromAddress());
    if(caller!=null) {
     edges.println(f.getEntryPoint()+"\t"+caller.getEntryPoint()+"\t"+r.getFromAddress());
     if(chosen.putIfAbsent(caller.getEntryPoint().getOffset(),caller)==null)next.add(caller);
    }
   }
   frontier=next;
  }
  edges.close();
  DecompInterface d=new DecompInterface();d.openProgram(currentProgram);
  for(Function f:chosen.values()) {
   DecompileResults r=d.decompileFunction(f,90,monitor);
   try(PrintWriter p=new PrintWriter(new File(out,f.getEntryPoint()+".c"),"UTF-8")) {
    p.println("/* Ghidra 12.2 output; inferred names/types, not original source. */");
    p.println(r.decompileCompleted()?r.getDecompiledFunction().getC():r.getErrorMessage());
   }
  }
  d.dispose();println("Exported "+chosen.size()+" layout/caller functions");
 }
}
