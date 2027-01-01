// Tests Code/Launcher/Online.cs on this PC: join codes, letting in, places, the way of the packets. Run by build-start.ps1.
using System; using System.Net; using System.Net.Sockets; using System.Linq; using System.Threading; using System.Collections.Generic; using System.Diagnostics;
class Problem : Exception { public Problem(string t):base(t){} }
class T {
 static void Is(bool ok,string what){ Console.WriteLine((ok?"OK   ":"FAIL ")+what); if(!ok) Environment.ExitCode=1; }
 static Socket Udp(){ var s=new Socket(AddressFamily.InterNetwork,SocketType.Dgram,ProtocolType.Udp); s.Bind(new IPEndPoint(IPAddress.Loopback,0)); s.ReceiveTimeout=1500; return s; }
 static int Port(Socket s){return ((IPEndPoint)s.LocalEndPoint).Port;}
 static string Fails(Action a){ try{a();return null;}catch(Problem e){return e.Message;} }
 static void Main(){
  int c0; var rnd=new Random(1); bool all=true; var seen=new HashSet<int>();
  for(int i=0;i<2000;i++){ int c=JoinCode.New(); seen.Add(c); all&=c>=0&&c<1000000&&JoinCode.Read(JoinCode.Text(c),out c0)&&c0==c&&JoinCode.Read(JoinCode.Spaced(c),out c0)&&c0==c&&JoinCode.Text(c).Length==6; }
  Is(all&&seen.Count>1980,"codes read back, "+seen.Count+" different ones of 2000"); Is(JoinCode.Spaced(1234)=="001 234","leading zeros");
  Is(!JoinCode.Read("12345",out c0)&&!JoinCode.Read("1234567",out c0)&&!JoinCode.Read("12a456",out c0)&&!JoinCode.Read("",out c0),"5 or 7 digits, letters, nothing: no code");
  // stand-in server: answers "<port>:<text>" to every packet
  var server=Udp(); server.ReceiveTimeout=0; new Thread(()=>{ var b=new byte[70000]; while(true){ EndPoint f=new IPEndPoint(IPAddress.Any,0); int n=server.ReceiveFrom(b,ref f); server.SendTo(b.Take(n).Concat(new byte[]{(byte)(((IPEndPoint)f).Port&255),(byte)(((IPEndPoint)f).Port>>8)}).ToArray(),f);} }){IsBackground=true}.Start();
  Action<string> say=t=>Console.WriteLine("     "+t);
  byte[] build={1,2,3,4,5,6,7,8};
  var host=new OnlineHost(777,build,say); IPAddress me=IPAddress.Loopback; var at=new IPEndPoint(IPAddress.Loopback,host.Port);
  host.ServerPort=Port(server);
  Is((Fails(()=>new OnlineGuest(778,me,build,say).Connect(3))??"").Contains("does not know the code 000 778"),"wrong code");
  Thread.Sleep(3200);
  Is((Fails(()=>new OnlineGuest(777,me,new byte[8],say).Connect(3))??"").Contains("another version"),"other version");
  Is((Fails(()=>new OnlineGuest(777,me,build,say,new[]{9}).Connect(1))??"").Contains("No game with the code 000 777"),"nobody hosts");
  if(JoinCode.Networks().Count==0) Console.WriteLine("     no network here: search without an address not tested"); else { var f=new OnlineGuest(777,null,build,say); f.Connect(5); Is(f.Host.Port==host.Port,"found by the search alone, at "+f.Host); f.Close(); Thread.Sleep(200); }
  Is(host.Take(new[]{1})==1&&host.Take(new[]{2})==2,"host has 1 and 2");
  var a=new OnlineGuest(777,me,build,say); a.Connect(3); var g=new OnlineGuest(777,me,build,say); g.Connect(3);
  Is(a.Take(0)==3,"first guest gets 3"); Is(g.Take(3)==4,"second gets 4"); Is(g.Take(0)==0,"full"); Is(host.Take(new[]{3,4})==0,"full for the host too");
  Is(!a.Ready,"server not ready yet"); host.Ready=true; Thread.Sleep(1300); Is(a.Ready&&a.Taken==15,"ready, taken "+a.Taken);
  // the lobby
  string who; int took; Is(!a.Gathering,"no lobby yet"); host.Lobby="chapter 3\np1 -1 HOST\n"; host.Gathering=true; a.Names="3 bo  <b>!\n4 NOT MINE\n"; Thread.Sleep(3300); host.Of(3,out who,out took);
  Is(a.Gathering&&a.Lobby.StartsWith("chapter 3")&&who=="BO  B"&&took>=0&&took<500,"lobby: guest sees it, host has name '"+who+"' and "+took+" ms"); host.Of(4,out who,out took); Is(who=="","nobody names another PC's player");
  // its chat: what anybody writes is cleaned, counted, and only from their own place
  Is(Wire.Words("  a  b~0A$4c~E4 ~7E ~zz~00")=="a b4c~E4 ~7E zz"&&Wire.Words(new string('x',300)).Length==96&&Wire.Words("~0A $ ")=="","chat: cleaned as in the game: '"+Wire.Words("  a  b~0A$4c~E4 ~7E ~zz~00")+"'");
  host.Say(1,"hello ~FCber all"); a.Say(3,"hi"); a.Say(4,"as somebody else"); a.Say(1,"as the host"); Thread.Sleep(1500);
  Is(host.Chat=="1 1 hello ~FCber all\n2 3 hi\n"&&a.Chat==host.Chat&&g.Chat==host.Chat,"chat: everybody has both messages, none in another's name: "+a.Chat.Replace("\n"," | "));
  for(int i=0;i<8;i++) g.Say(4,"burst "+i); Thread.Sleep(1500); Is(host.Chat.Split('\n').Count(x=>x.Contains(" 4 burst"))==4,"chat: 4 of 8 at once are let through");
  host.Gathering=false; Thread.Sleep(1300); Is(!a.Gathering,"the host has begun");
  Func<Socket,OnlineGuest,int,int,int> trip=(w,q,place,size)=>{ var m=new byte[size]; rnd.NextBytes(m); w.SendTo(m,new IPEndPoint(IPAddress.Loopback,q.DoorOf(place))); var r=new byte[70000]; int n; try{n=w.Receive(r);}catch(SocketException){return -1;} return n==size+2&&r.Take(size).SequenceEqual(m)?r[size]|r[size+1]<<8:-2; };
  var w3=Udp(); var w4=Udp(); int p3=trip(w3,a,3,1200),p4=trip(w4,g,4,40);
  Is(p3>0&&p4>0&&p3!=p4,"both windows reach the server, own ports "+p3+" "+p4); Is(trip(w3,a,3,9000)==p3,"same connection, big packet");
  var w3b=Udp(); int p3b=trip(w3b,a,3,100); Is(p3b>0&&p3b!=p3,"window started again = new connection");
  w3b.ReceiveTimeout=5000; var watch=Stopwatch.StartNew(); int good=0; var d=new List<double>(); for(int i=0;i<3000;i++){ double t0=watch.Elapsed.TotalMilliseconds; if(trip(w3b,a,3,600)>0)good++; d.Add(watch.Elapsed.TotalMilliseconds-t0);} d.Sort();
  Is(good==3000,"3000 round trips, median "+d[1500].ToString("0.000")+" ms, 99% "+d[2970].ToString("0.000")+" ms");
  // a stranger's packets
  var st=Udp(); st.SendTo(new byte[]{0xCA,1,2,3,4,3,9,9,9},at); for(int i=0;i<200;i++){var junk=new byte[rnd.Next(1,80)];rnd.NextBytes(junk);junk[0]=(byte)(0xC0+rnd.Next(13));st.SendTo(junk,at);} Is(trip(w3b,a,3,50)>0,"junk from a stranger does no harm");
  Is(a.Take(3)==3&&trip(w3b,a,3,50)>0,"asked again for its own place");
  a.Free(3); Is(host.Take(new[]{3})==3,"freed place"); g.Close(); Thread.Sleep(200); Is(host.GuestPlaces==0,"guest left");
  // the test connection: 80 ms there and back, 10 % lost, then a break
  host.Free(3); string link=System.IO.Path.GetTempFileName(); System.IO.File.WriteAllText(link,"80 0 0"); var l=new OnlineGuest(777,me,build,say); l.Link=new TestLink(link,say); Thread.Sleep(400); l.Connect(3);
  Is(l.Take(0)==3,"place over a slow connection"); var w5=Udp(); watch.Restart(); int far=0; for(int i=0;i<10;i++) if(trip(w5,l,3,300)>0) far++; double each=watch.Elapsed.TotalMilliseconds/10; Is(far==10&&each>=78&&each<130,"round trip "+each.ToString("0")+" ms of 80");
  System.IO.File.WriteAllText(link,"0 0 20"); Thread.Sleep(500); w5.ReceiveTimeout=60; far=0; for(int i=0;i<300;i++) if(trip(w5,l,3,300)>0) far++; Is(far>150&&far<230,far+" of 300 round trips with 20 % lost each way (about 192)");
  host.ClearChat(); host.Lobby="x\n"; host.Gathering=true; Thread.Sleep(1500); System.IO.File.WriteAllText(link,"100 20 30"); Thread.Sleep(500); for(int i=0;i<4;i++) l.Say(3,"lossy "+i); for(int i=0;i<60&&host.Chat.Split('\n').Length<5;i++) Thread.Sleep(200);
  Is(string.Concat(host.Chat.Split('\n').Where(x=>x.Length>0).Select(x=>x.Substring(x.Length-1)))=="0123","chat: each once and in order with 30 % lost: "+host.Chat.Replace("\n"," | ")); host.Gathering=false; Thread.Sleep(1500);
  System.IO.File.WriteAllText(link,"break 5"); Thread.Sleep(500); l.Free(3); Is(host.Take(new[]{3})==0,"left during a break: the host does not know yet"); Thread.Sleep(5500); Is(host.Take(new[]{3})==3,"it knows after the break"); l.Close(); System.IO.File.Delete(link);
  // a guest's PC that crashed: silent, without a goodbye; its new launcher gets the places at once
  host.Free(3); link=System.IO.Path.GetTempFileName(); System.IO.File.WriteAllText(link,"0 0 0"); var dead=new OnlineGuest(777,me,build,say); dead.Link=new TestLink(link,say); Thread.Sleep(400); dead.Connect(3); bool had=dead.Take(0)==3&&dead.Take(0)==4;
  System.IO.File.WriteAllText(link,"break 60"); Thread.Sleep(500); var g2=new OnlineGuest(777,me,build,say); g2.Connect(3); Is(had&&g2.Take(0)==0,"another launcher on that PC is silent for a moment: still full"); Thread.Sleep(16500); Is(g2.Take(0)==3&&g2.Take(0)==4,"crashed and started again: its old places"); dead.Close(); System.IO.File.Delete(link);
  host.Close(); Thread.Sleep(300); Is(g2.Ended,"host's goodbye");
  // somebody who tries codes
  host=new OnlineHost(777,build,say); string last=""; for(int i=0;i<8&&!last.Contains("Too many");i++){ last=Fails(()=>new OnlineGuest(1000+i,me,build,say).Connect(6))??"in"; }
  Is(last.Contains("Too many wrong codes"),"wrong codes one after the other: "+last); host.Close();
 }}
