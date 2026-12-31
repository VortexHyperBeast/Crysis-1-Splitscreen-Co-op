// Tests Code/Launcher/Online.cs on this PC: join codes, letting in, places, the way of the packets. Run by build-start.ps1.
using System; using System.Net; using System.Net.Sockets; using System.Linq; using System.Threading; using System.Collections.Generic; using System.Diagnostics;
class Problem : Exception { public Problem(string t):base(t){} }
class T {
 static void Is(bool ok,string what){ Console.WriteLine((ok?"OK   ":"FAIL ")+what); if(!ok) Environment.ExitCode=1; }
 static Socket Udp(){ var s=new Socket(AddressFamily.InterNetwork,SocketType.Dgram,ProtocolType.Udp); s.Bind(new IPEndPoint(IPAddress.Loopback,0)); s.ReceiveTimeout=1500; return s; }
 static int Port(Socket s){return ((IPEndPoint)s.LocalEndPoint).Port;}
 static string Fails(Action a){ try{a();return null;}catch(Problem e){return e.Message;} }
 static void Main(){
  IPEndPoint h; int sec; var rnd=new Random(1); bool all=true; int caught=0;
  for(int i=0;i<2000;i++){ var b=new byte[4]; rnd.NextBytes(b); int p=JoinCode.Ports[i%5], s0=rnd.Next(1<<20); string c=JoinCode.Make(new IPAddress(b),p,s0);
   all&=JoinCode.Read(c.ToLower(),out h,out sec)&&h.Address.Equals(new IPAddress(b))&&h.Port==p&&sec==s0;
   var x=c.Replace("-","").ToCharArray(); int k=rnd.Next(12); x[k]=x[k]=='A'?'B':'A'; if(new string(x)==c.Replace("-",""))continue; if(!JoinCode.Read(new string(x),out h,out sec))caught++; }
  Is(all,"codes read back"); Is(caught>1800,"typing mistakes caught "+caught+"/2000");
  // stand-in server: answers "<port>:<text>" to every packet
  var server=Udp(); server.ReceiveTimeout=0; new Thread(()=>{ var b=new byte[70000]; while(true){ EndPoint f=new IPEndPoint(IPAddress.Any,0); int n=server.ReceiveFrom(b,ref f); server.SendTo(b.Take(n).Concat(new byte[]{(byte)(((IPEndPoint)f).Port&255),(byte)(((IPEndPoint)f).Port>>8)}).ToArray(),f);} }){IsBackground=true}.Start();
  Action<string> say=t=>Console.WriteLine("     "+t);
  byte[] build={1,2,3,4,5,6,7,8};
  var host=new OnlineHost(777,build,say); var at=new IPEndPoint(IPAddress.Loopback,host.Port);
  host.ServerPort=Port(server);
  Is((Fails(()=>new OnlineGuest(at,778,build,say).Connect(3))??"").Contains("does not know this code"),"wrong code");
  Thread.Sleep(3200);
  Is((Fails(()=>new OnlineGuest(at,777,new byte[8],say).Connect(3))??"").Contains("another version"),"other version");
  Is((Fails(()=>new OnlineGuest(new IPEndPoint(IPAddress.Loopback,9),777,build,say).Connect(1))??"").Contains("No answer"),"nobody hosts");
  Is(host.Take(new[]{1})==1&&host.Take(new[]{2})==2,"host has 1 and 2");
  var a=new OnlineGuest(at,777,build,say); a.Connect(3); var g=new OnlineGuest(at,777,build,say); g.Connect(3);
  Is(a.Take(0)==3,"first guest gets 3"); Is(g.Take(3)==4,"second gets 4"); Is(g.Take(0)==0,"full"); Is(host.Take(new[]{3,4})==0,"full for the host too");
  Is(!a.Ready,"server not ready yet"); host.Ready=true; Thread.Sleep(1300); Is(a.Ready&&a.Taken==15,"ready, taken "+a.Taken);
  Func<Socket,OnlineGuest,int,int,int> trip=(w,q,place,size)=>{ var m=new byte[size]; rnd.NextBytes(m); w.SendTo(m,new IPEndPoint(IPAddress.Loopback,q.DoorOf(place))); var r=new byte[70000]; int n; try{n=w.Receive(r);}catch(SocketException){return -1;} return n==size+2&&r.Take(size).SequenceEqual(m)?r[size]|r[size+1]<<8:-2; };
  var w3=Udp(); var w4=Udp(); int p3=trip(w3,a,3,1200),p4=trip(w4,g,4,40);
  Is(p3>0&&p4>0&&p3!=p4,"both windows reach the server, own ports "+p3+" "+p4); Is(trip(w3,a,3,9000)==p3,"same connection, big packet");
  var w3b=Udp(); int p3b=trip(w3b,a,3,100); Is(p3b>0&&p3b!=p3,"window started again = new connection");
  w3b.ReceiveTimeout=5000; var watch=Stopwatch.StartNew(); int good=0; var d=new List<double>(); for(int i=0;i<3000;i++){ double t0=watch.Elapsed.TotalMilliseconds; if(trip(w3b,a,3,600)>0)good++; d.Add(watch.Elapsed.TotalMilliseconds-t0);} d.Sort();
  Is(good==3000,"3000 round trips, median "+d[1500].ToString("0.000")+" ms, 99% "+d[2970].ToString("0.000")+" ms");
  // a stranger's packets
  var st=Udp(); st.SendTo(new byte[]{0xCA,1,2,3,4,3,9,9,9},at); for(int i=0;i<200;i++){var junk=new byte[rnd.Next(1,80)];rnd.NextBytes(junk);junk[0]=(byte)(0xC0+rnd.Next(13));st.SendTo(junk,at);} Is(trip(w3b,a,3,50)>0,"junk from a stranger does no harm");
  a.Free(3); Is(host.Take(new[]{3})==3,"freed place"); g.Close(); Thread.Sleep(200); Is(host.GuestPlaces==0,"guest left");
  Thread.Sleep(2100); var g2=new OnlineGuest(at,777,build,say); g2.Connect(3); host.Close(); Thread.Sleep(300); Is(g2.Ended,"host's goodbye");
 }}
