// Tests scripts/split-drive/Sync.cs on made-up files: mono/csc sync-test.cs split-drive/Sync.cs
using System; using System.Collections.Generic; using System.Globalization; using System.IO; using System.Linq; using SplitDrive;
class T {
 static int s_bad; static void Is(bool ok,string what){ Console.WriteLine((ok?"OK   ":"FAIL ")+what); if(!ok) s_bad=1; }
 static string N(double v){ return v.ToString("0.00",CultureInfo.InvariantCulture); }
 // One player walks, one soldier too; late: milliseconds that this side is behind; fault: what is wrong here from 10 s on
 static void Write(string path,int late,bool server,string fault){ using(var w=new StreamWriter(path)) for(long t=100000;t<140000;t+=200){ double at=(t-late)/1000.0; bool f=t>=110000;
   w.WriteLine("T "+t+" "+(fault=="level"&&f?"Other":"CoopVillage")+" 0 12.000");
   w.WriteLine("P Player1#0 "+N(at*4)+" 5.00 10.00 100 1 200 SCAR "+(fault=="seat"&&f?"Car#ab 2":"none 0")+" 0 "+(server?0:1));
   w.WriteLine("P Player2#0 "+N(fault=="hop"?(server?400:406):fault=="stuck"&&f?440:at*4)+" 9.00 10.00 "+(fault=="health"&&f?40:100)+" 1 200 SCAR "+(fault=="hop"&&(t<110000||t>110600)?"Car#ab "+(f?5:1):"none 0")+" 0 0");
   if(!(fault=="missing"&&f)) w.WriteLine("A Grunt_1#"+(server?"7f":"0")+" "+N(400+Math.Sin(at)*20)+" 20.00 10.00 "+(fault=="dead"&&f?0:1)+" 0 FY71 none");
   w.WriteLine("A Twin#0 1.00 1.00 1.00 1 0 FY71 none"); w.WriteLine("A Twin#0 "+(server?"50":"90")+".00 1.00 1.00 1 0 FY71 none");
   w.WriteLine("V Car#ab 400.00 5.00 10.00 0.0 0 0");
   if(t/200%5!=0) continue;
   w.WriteLine("D Door#cd 1.00 2.00 3.00 "+(fault=="door"&&f?"0.7071 0.0000 0.0000 0.7071":"1.0000 0.0000 0.0000 0.0000")+" 0"); if(!(fault=="item"&&f)) w.WriteLine("I Gun#0 1.00 2.00 3.00 SCAR 0"); w.WriteLine("O Main_1 "+(fault=="objective"&&f?1:3)); }
 }
 static int Main(){ CultureInfo.DefaultThreadCurrentCulture=new CultureInfo("de-DE"); string dir=Path.Combine(Path.GetTempPath(),"synctest"); Directory.CreateDirectory(dir); string s=Path.Combine(dir,"s.txt"),c=Path.Combine(dir,"c.txt"); Write(s,0,true,"");
  Func<string,int,int,SyncReport> run=(fault,late,delay)=>{ Write(c,late,false,fault); return Sync.Compare(new SyncFile("server",s).Read(),new[]{new KeyValuePair<string,List<SyncFrame>>("window 2",new SyncFile("w",c).Read())},delay,103000,139000); };
  foreach(int late in new[]{0,80,300}){ var r=run("",late,late); Is(r.Differences.Count==0&&r.Compared>150,"nothing wrong, "+late+" ms behind: "+r.Text(3)); }
  Is(run("",3000,100).Differences.Count>0,"3 s behind on a connection of 100 ms is noticed");
  foreach(var p in new Dictionary<string,string>{{"stuck","Player2#0 is somewhere else"},{"health","other health"},{"missing","Grunt_1#7f is missing"},{"dead","dead on one side"},{"door","turned otherwise"},{"item","Gun#0 is missing"},{"objective","Main_1 has another state"},{"seat","sits elsewhere"}}){ var r=run(p.Key,40,40); Is(r.Differences.Count==1&&r.Text(5).Contains(p.Value),p.Key+": "+r.Text(2)); }
  Is(run("level",40,40).Differences.Count==0,"another level is not compared");
  // On foot for a moment between two seats, 6 m off, then seated on both sides (test172).
  Write(s,0,true,"hop"); var hop=run("hop",0,0); Is(hop.Differences.Count==0,"a change of seats is no difference: "+hop.Text(3)); return s_bad; }
}
