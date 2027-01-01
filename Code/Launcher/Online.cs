// Online co-op: several PCs in one game. Only the launchers talk to each other; the co-op server and every
// game window stay on 127.0.0.1, exactly as in split-screen. The guest's launcher takes the packets of its
// own windows and hands them to the host's launcher, which hands them to the server through a socket per
// player. So nothing reaches the server from a PC that did not know the code, and another way to connect
// can replace the two UDP sockets here without a change in the game.
//
// The code is a random number for one game and says nothing about where the host is: JOIN asks for a host on every network
// of its PC (HELLO as a broadcast to the ports in JoinCode.Ports), any host answers with a CHALLENGE, and only the one
// with this code lets the PC in. The code itself never travels. Some VPNs carry no broadcast: there the host's address is typed too.
//
// One UDP port on the host (64087 if it is free). Every packet starts with its kind:
//   HELLO guest(8)                             CHALLENGE guest(8) nonce(16)
//   PROOF guest(8) build(8) mac(32)            WELCOME guest(8) token(4) mac(32) / REFUSED guest(8) reason
//   PING token(4) time(4)                      PONG token(4) time(4) / STATUS token(4) flags taken, once a second
//   ASK token(4) number(2) what place          ANSWER token(4) number(2) place
//   GAME token(4) stream, packet               BYE token(4)
// In the lobby also the text chat (ChatLog):
//   SAY token(4) number(4) place text          CHAT token(4) "<newest number heard>", then "<id> <place> <text>" lines
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

// The code of a hosted game: six digits, shown as 123 456.
static class JoinCode
{
    public static readonly int[] Ports = { 64087, 47087, 37087, 28087, 17087 };

    public static int New()
    {
        // Numbers at the end of the range are thrown away, so that every code is equally likely.
        for (;;) { uint value = BitConverter.ToUInt32(Wire.Random(4), 0); if (value < 4294000000u) return (int)(value % 1000000); }
    }
    public static string Text(int code) { return code.ToString("D6"); }
    public static string Spaced(int code) { return Text(code).Insert(3, " "); }

    public static bool Read(string text, out int code)
    {
        code = 0;
        int count = 0;
        foreach (char c in text)
        {
            if (c == ' ' || c == '-') continue;
            if (c < '0' || c > '9' || ++count > 6) return false;
            code = code * 10 + (c - '0');
        }
        return count == 6;
    }

    // This PC's addresses that another PC may reach: the one with a way to the internet (the home network)
    // first, then the others, such as a VPN's.
    public static List<KeyValuePair<string, IPAddress>> Addresses() { return Networks().Select(n => new KeyValuePair<string, IPAddress>(n.Item2, n.Item3)).ToList(); }
    // The same with the address that reaches everybody in that network, or null if it has none (a VPN from PC to PC).
    public static List<Tuple<int, string, IPAddress, IPAddress>> Networks()
    {
        var found = new List<Tuple<int, string, IPAddress, IPAddress>>();
        foreach (NetworkInterface adapter in NetworkInterface.GetAllNetworkInterfaces())
            try
            {
                if (adapter.OperationalStatus != OperationalStatus.Up || adapter.NetworkInterfaceType == NetworkInterfaceType.Loopback) continue;
                IPInterfaceProperties properties = adapter.GetIPProperties();
                bool gateway = properties.GatewayAddresses.Any(g => g.Address.AddressFamily == AddressFamily.InterNetwork && !g.Address.Equals(IPAddress.Any));
                foreach (UnicastIPAddressInformation entry in properties.UnicastAddresses)
                {
                    byte[] b = entry.Address.GetAddressBytes();
                    if (b.Length != 4 || b[0] == 127 || b[0] == 0 || (b[0] == 169 && b[1] == 254)) continue;
                    // Those of virtual machines last: nobody outside this PC reaches them.
                    bool inside = new[] { "Hyper-V", "VirtualBox", "VMware", "WSL" }.Any(v => adapter.Description.Contains(v) || adapter.Name.Contains(v));
                    byte[] mask = entry.IPv4Mask == null ? null : entry.IPv4Mask.GetAddressBytes();
                    IPAddress all = mask == null || mask.Length != 4 || mask[0] == 0 || mask[3] >= 254 ? null : new IPAddress(b.Select((part, i) => (byte)(part | ~mask[i])).ToArray());
                    found.Add(Tuple.Create(inside ? 2 : gateway ? 0 : 1, adapter.Name, entry.Address, all));
                }
            }
            catch (Exception) { }   // an adapter that is just going away
        return found.OrderBy(f => f.Item1).ToList();
    }
}

static class Wire
{
    public const byte Hello = 0xC1, Challenge = 0xC2, Proof = 0xC3, Welcome = 0xC4, Refused = 0xC5, Ping = 0xC6, Status = 0xC7, Ask = 0xC8, Answer = 0xC9, Game = 0xCA, Bye = 0xCB, Pong = 0xCC, Tell = 0xCD, Lobby = 0xCE, Say = 0xCF, Chat = 0xD0;
    public const byte WrongCode = 1, OtherVersion = 2, Waiting = 3;
    public const byte Take = 1, Free = 2;
    public const int GameHeader = 6;

    public static byte[] Make(byte kind, params byte[][] parts)
    {
        var packet = new byte[1 + parts.Sum(p => p.Length)];
        packet[0] = kind;
        int at = 1;
        foreach (byte[] part in parts) { Buffer.BlockCopy(part, 0, packet, at, part.Length); at += part.Length; }
        return packet;
    }
    public static byte[] Part(byte[] packet, int from, int length) { var part = new byte[length]; Buffer.BlockCopy(packet, from, part, 0, length); return part; }
    public static byte[] Random(int length) { var bytes = new byte[length]; using (var random = RandomNumberGenerator.Create()) random.GetBytes(bytes); return bytes; }
    public static byte[] Mac(byte[] key, params byte[][] parts) { using (var mac = new HMACSHA256(key)) return mac.ComputeHash(Make(0, parts)); }
    // As SplitPlayers::Clean has it; what comes from another PC goes into files that the game reads.
    public static string Name(string text)
    {
        string clean = new string((text ?? "").ToUpperInvariant().Where(c => (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == ' ').ToArray()).Trim();
        return clean.Length > 12 ? clean.Substring(0, 12).Trim() : clean;
    }
    // A message of the chat as SplitChat::Clean and Encode (Code/SplitChat.h) have it: 96 Latin letters, no control characters
    // and no $, single spaces; everything that is not ASCII, and ~ itself, as ~XX.
    public static string Words(string coded)
    {
        var plain = new StringBuilder();
        for (int i = 0; i < coded.Length && i < 1024 && plain.Length < 96; ++i)
        {
            int c = coded[i];
            if (c == '~')
            {
                if (i + 2 >= coded.Length || !Uri.IsHexDigit(coded[i + 1]) || !Uri.IsHexDigit(coded[i + 2])) continue;
                c = Convert.ToInt32(coded.Substring(i + 1, 2), 16);
                i += 2;
            }
            if (c == '$' || c < 32 || (c > 126 && c < 161) || c == 173 || c > 255 || (c == ' ' && (plain.Length == 0 || plain[plain.Length - 1] == ' '))) continue;
            plain.Append((char)c);
        }
        return string.Concat(plain.ToString().TrimEnd(' ').Select(c => c < 127 && c != '~' ? c.ToString() : "~" + ((int)c).ToString("X2")));
    }
    public static bool Same(byte[] packet, int from, byte[] other)
    {
        if (packet.Length < from + other.Length) return false;
        int difference = 0;
        for (int i = 0; i < other.Length; ++i) difference |= packet[from + i] ^ other[i];
        return difference == 0;
    }
    // Slow on purpose: a listener in the same network who tries all codes on what they heard needs hours, not a second.
    public static byte[] Key(int code)
    {
        using (var slow = new Rfc2898DeriveBytes("CrysisCoop online 2 " + JoinCode.Text(code), Encoding.ASCII.GetBytes("CrysisCoop split-screen"), 50000)) return slow.GetBytes(32);
    }

    public static Socket Open(IPAddress address, int port)
    {
        var socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
        try
        {
            // "Port unreachable" from one player must not break the socket for the others (SIO_UDP_CONNRESET).
            try { socket.IOControl(unchecked((int)0x9800000C), new byte[4], null); } catch (Exception) { }
            socket.ReceiveBufferSize = socket.SendBufferSize = 1 << 20;
            if (address != null) socket.Bind(new IPEndPoint(address, port));
            return socket;
        }
        catch (Exception) { socket.Close(); throw; }
    }
    public static void Run(Action loop)
    {
        new Thread(() => loop()) { IsBackground = true, Priority = ThreadPriority.AboveNormal }.Start();
    }
    public static long Now { get { return Stopwatch.GetTimestamp() * 1000 / Stopwatch.Frequency; } }
}

// The chat of the lobby, on the host: the last messages, and who may write how often (4 in 5 seconds).
class ChatLog
{
    readonly List<string> m_lines = new List<string>();
    readonly Queue<long>[] m_times = Enumerable.Range(0, 5).Select(i => new Queue<long>()).ToArray();
    int m_id;
    public bool Add(int place, string coded)
    {
        string words = Wire.Words(coded);
        if (place < 1 || place > 4 || words == "") return false;
        Queue<long> times = m_times[place];
        while (times.Count > 0 && Wire.Now - times.Peek() >= 5000) times.Dequeue();
        if (times.Count >= 4) return false;
        times.Enqueue(Wire.Now);
        m_lines.Add(++m_id + " " + place + " " + words + "\n");
        if (m_lines.Count > 6) m_lines.RemoveAt(0);
        return true;
    }
    public void Clear() { m_lines.Clear(); }
    // As much of the newest as one packet holds without being cut up on the way.
    public string Text
    {
        get
        {
            int first = m_lines.Count, length = 0;
            while (first > 0 && (length += m_lines[first - 1].Length) <= 1200) --first;
            return string.Concat(m_lines.Skip(first));
        }
    }
}

// Only for tests (-TestHelpers): a connection as over a VPN or far away, between two launchers on one PC. The file link.txt in
// the guest's folder says what it is like and can change while they play: "<delay> <jitter> <loss>" = milliseconds there and
// back, up to so many more, percent lost each way; "break <seconds>" = nothing gets through for that long.
class TestLink
{
    class Packet { public byte[] Data; public long Due; public Action<byte[]> Go; }
    class Way { public readonly Queue<Packet> Queue = new Queue<Packet>(); public long Last; }

    [System.Runtime.InteropServices.DllImport("winmm.dll")] static extern int timeBeginPeriod(int milliseconds);
    readonly object m_lock = new object();
    readonly Way[] m_ways = { new Way(), new Way() };
    readonly Random m_random = new Random(1);
    readonly string m_file;
    readonly Action<string> m_say;
    string m_text = "";
    int m_delay, m_jitter;
    double m_loss;
    long m_broken;
    volatile bool m_closed;

    public TestLink(string file, Action<string> say)
    {
        m_file = file; m_say = say;
        try { timeBeginPeriod(1); } catch (Exception) { }   // else a wait of 1 ms takes 15
        Wire.Run(Run);
    }
    public void Close() { m_closed = true; }

    void Read()
    {
        string text = "";
        try { if (System.IO.File.Exists(m_file)) text = System.IO.File.ReadAllText(m_file).Trim(); } catch (System.IO.IOException) { return; }
        if (text == m_text) return;
        m_text = text;
        string[] part = text.Split(' ');
        lock (m_lock)
        {
            int seconds;
            if (part[0] == "break" && part.Length > 1 && int.TryParse(part[1], out seconds)) m_broken = Wire.Now + seconds * 1000;
            else
            {
                int delay = 0, jitter = 0, loss = 0;
                if (part.Length >= 3) { int.TryParse(part[0], out delay); int.TryParse(part[1], out jitter); int.TryParse(part[2], out loss); }
                m_delay = delay; m_jitter = jitter; m_loss = loss / 100.0;
            }
        }
        m_say("Online: TEST CONNECTION " + (text == "" ? "as it is" : text));
    }

    // way: 0 = to the host, 1 = from it. Keeps the order, as most connections do.
    public void Pass(int way, byte[] data, int length, Action<byte[]> go)
    {
        lock (m_lock)
        {
            long now = Wire.Now;
            if (now < m_broken || m_random.NextDouble() < m_loss) return;
            Way to = m_ways[way];
            to.Last = Math.Max(to.Last, now + m_delay / 2 + (m_jitter > 0 ? m_random.Next(m_jitter + 1) : 0));
            to.Queue.Enqueue(new Packet { Data = Wire.Part(data, 0, length), Due = to.Last, Go = go });
        }
    }

    void Run()
    {
        long next = 0;
        while (!m_closed)
        {
            if (Wire.Now >= next) { next = Wire.Now + 250; Read(); }
            foreach (Way way in m_ways)
                for (;;)
                {
                    Packet packet;
                    lock (m_lock) { if (way.Queue.Count == 0 || way.Queue.Peek().Due > Wire.Now) break; packet = way.Queue.Dequeue(); }
                    try { packet.Go(packet.Data); } catch (Exception) { }   // a socket that has just been closed
                }
            Thread.Sleep(1);
        }
    }
}

// The host's side: lets guests in, gives out the places 2 to 4, and passes their packets on.
class OnlineHost
{
    class Stream
    {
        public byte Tag;       // place and, above it, a count of that player's connections
        public Socket Socket;
    }
    class Guest
    {
        public byte[] Id, Token;
        public IPEndPoint Address;
        public long Seen;
        public bool Gone;              // said nothing for a while; the places are kept a little longer
        public readonly bool[] Places = new bool[5];
        public readonly Stream[] Streams = new Stream[5];
        public int LastAsk = -1;
        public byte[] LastAnswer;
        public int Took = -1;                              // its ping in ms, and its players' names, as it says
        public readonly string[] Names = new string[5];
        public int Heard = -1;                             // the number of its newest chat message, -1 = none yet
    }

    readonly object m_lock = new object();
    readonly Socket m_socket;
    readonly byte[] m_key, m_build, m_salt = Wire.Random(16);
    readonly List<Guest> m_guests = new List<Guest>();
    readonly bool[] m_own = new bool[5];
    class Wrong { public int Count; public long Until; }
    readonly Dictionary<string, Wrong> m_wrong = new Dictionary<string, Wrong>();   // addresses with a wrong code, until when they wait
    readonly Action<string> m_say;
    volatile bool m_closed;
    int m_serverPort;
    volatile bool m_ready, m_complete;
    public readonly int Port, Secret;
    public const int SilentAfter = 15000, KeptFor = 90000;

    public OnlineHost(int secret, byte[] build, Action<string> say) : this(secret, build, say, JoinCode.Ports) { }
    public OnlineHost(int secret, byte[] build, Action<string> say, int[] ports)
    {
        Secret = secret; m_key = Wire.Key(secret); m_build = build; m_say = say;
        m_own[1] = true;   // player 1 is the host
        foreach (int port in ports)
        {
            try { m_socket = Wire.Open(IPAddress.Any, port); } catch (SocketException) { continue; }
            Port = port;
            Wire.Run(Receive);
            Wire.Run(Tick);
            return;
        }
        throw new Problem("No free network port to host on (UDP " + string.Join(", ", ports) + ").");
    }

    // The server's port on this PC. A new server knows none of the old connections.
    public int ServerPort { set { lock (m_lock) { m_serverPort = value; foreach (Guest guest in m_guests) CloseStreams(guest); } } }
    public bool Ready { set { m_ready = value; } }
    volatile bool m_fresh;
    public bool Fresh { set { m_fresh = value; } }                  // not ready because of a fresh start at a chapter's end: the guests are told
    volatile bool m_loads;
    public bool Loads { set { m_loads = value; } }                  // the server loads the next chapter: the guests' windows wait for it with patience
    public bool Complete { set { m_complete = value; } }
    // The lobby: what the guests' menus show. They wait for as long as it is open.
    volatile string m_lobby;
    volatile bool m_gathering;
    public string Lobby { set { m_lobby = value; } }
    public bool Gathering { set { m_gathering = value; } }
    // Its chat. A player on this PC writes with Say; what the guests write comes by itself.
    readonly ChatLog m_chat = new ChatLog();
    public string Chat { get { lock (m_lock) return m_chat.Text; } }
    public void Say(int place, string coded) { lock (m_lock) if (m_own[place] && m_chat.Add(place, coded)) SendChat(); }
    public void ClearChat() { lock (m_lock) m_chat.Clear(); }
    void SendChat() { foreach (Guest guest in m_guests) SendChat(guest); }
    void SendChat(Guest guest) { Send(Wire.Make(Wire.Chat, guest.Token, Encoding.ASCII.GetBytes(guest.Heard + "\n" + m_chat.Text)), guest.Address); }
    // Of the player in that place on another PC.
    public void Of(int place, out string name, out int took)
    {
        lock (m_lock)
        {
            Guest guest = m_guests.FirstOrDefault(g => g.Places[place]);
            name = guest == null ? "" : guest.Names[place] ?? "";
            took = guest == null || guest.Gone ? -1 : guest.Took;
        }
    }

    public int GuestPlaces { get { lock (m_lock) return Places(); } }
    int Places() { int places = 0; for (int p = 1; p <= 4; ++p) if (m_guests.Any(g => g.Places[p])) places |= 1 << (p - 1); return places; }

    // A place for somebody on this PC: the first of these that no guest has, or 0.
    public int Take(IEnumerable<int> order)
    {
        lock (m_lock)
            foreach (int place in order)
                if (!m_guests.Any(g => g.Places[place])) { m_own[place] = true; return place; }
        return 0;
    }
    public void Free(int place) { lock (m_lock) if (place > 1) m_own[place] = false; }

    public void Close()
    {
        lock (m_lock)
        {
            if (m_closed) return;
            for (int i = 0; i < 3; ++i) foreach (Guest guest in m_guests) Send(Wire.Make(Wire.Bye, guest.Token), guest.Address);
            foreach (Guest guest in m_guests) CloseStreams(guest);
            m_closed = true;
        }
        if (m_socket != null) m_socket.Close();
    }

    void Send(byte[] packet, EndPoint to) { try { m_socket.SendTo(packet, to); } catch (Exception) { } }

    void CloseStreams(Guest guest) { for (int p = 1; p <= 4; ++p) CloseStream(guest, p); }
    static void CloseStream(Guest guest, int place)
    {
        Stream stream = guest.Streams[place];
        guest.Streams[place] = null;
        if (stream != null) stream.Socket.Close();
    }

    void Tick()
    {
        while (!m_closed)
        {
            lock (m_lock)
            {
                if (m_closed) return;
                long now = Wire.Now;
                foreach (Guest guest in m_guests.ToArray())
                {
                    if (now - guest.Seen > KeptFor) { m_say("Online: a PC did not come back, its places are free."); CloseStreams(guest); m_guests.Remove(guest); }
                    else if (!guest.Gone && now - guest.Seen > SilentAfter) { guest.Gone = true; m_say("Online: no answer from " + guest.Address + " any more. Its places are kept for a moment."); }
                }
                byte taken = (byte)Places();
                for (int p = 1; p <= 4; ++p) if (m_own[p]) taken |= (byte)(1 << (p - 1));
                byte flags = (byte)((m_ready ? 1 : 0) | (m_complete ? 2 : 0) | (m_gathering ? 4 : 0) | (m_fresh && !m_ready ? 8 : 0) | (m_loads ? 16 : 0));
                string lobby = m_gathering ? m_lobby : null;
                foreach (Guest guest in m_guests)
                {
                    // First the text: who sees the lobby end has its last state.
                    if (lobby != null) Send(Wire.Make(Wire.Lobby, guest.Token, Encoding.ASCII.GetBytes(lobby)), guest.Address);
                    if (lobby != null) SendChat(guest);
                    Send(Wire.Make(Wire.Status, guest.Token, new[] { flags, taken }), guest.Address);
                }
                foreach (string address in m_wrong.Where(w => w.Value.Until + 600000 < now).Select(w => w.Key).ToArray()) m_wrong.Remove(address);
            }
            Thread.Sleep(1000);
        }
    }

    void Receive()
    {
        var buffer = new byte[65536];
        while (!m_closed)
        {
            EndPoint from = new IPEndPoint(IPAddress.Any, 0);
            int length;
            try { length = m_socket.ReceiveFrom(buffer, ref from); }
            catch (Exception) { if (m_closed) return; Thread.Sleep(1); continue; }
            if (length < 5) continue;
            try { lock (m_lock) { if (!m_closed) Handle(buffer, length, (IPEndPoint)from); } } catch (Exception error) { m_say("Online: " + error.Message); }
        }
    }

    void Handle(byte[] data, int length, IPEndPoint from)
    {
        if (data[0] == Wire.Hello || data[0] == Wire.Proof) { LetIn(data, length, from); return; }
        Guest guest = m_guests.FirstOrDefault(g => Wire.Same(data, 1, g.Token));
        if (guest == null || !guest.Address.Equals(from)) return;
        guest.Seen = Wire.Now;
        if (guest.Gone) { guest.Gone = false; m_say("Online: " + from + " answers again."); }
        switch (data[0])
        {
        case Wire.Game:
            if (length > Wire.GameHeader) ToServer(guest, data, length);
            break;
        case Wire.Ping:
            if (length >= 9) Send(Wire.Make(Wire.Pong, guest.Token, Wire.Part(data, 5, 4)), from);
            break;
        case Wire.Ask:
            if (length < 9) break;
            int number = data[5] | data[6] << 8;
            if (number != guest.LastAsk)
            {
                guest.LastAsk = number;
                guest.LastAnswer = Wire.Make(Wire.Answer, guest.Token, new[] { data[5], data[6], Answer(guest, data[7], data[8]) });
            }
            Send(guest.LastAnswer, from);
            break;
        case Wire.Tell:
            string[] lines = Encoding.ASCII.GetString(data, 5, Math.Min(length - 5, 200)).Split('\n');
            int took;
            guest.Took = int.TryParse(lines[0], out took) ? Math.Max(-1, Math.Min(took, 9999)) : -1;
            foreach (string line in lines.Skip(1))
                if (line.Length > 2 && line[0] >= '2' && line[0] <= '4' && line[1] == ' ') guest.Names[line[0] - '0'] = Wire.Name(line.Substring(2));
            break;
        case Wire.Say:
            if (length < 11 || !m_gathering) break;
            // Each one once and in order; it is sent again until the answer says that it was heard.
            int said = BitConverter.ToInt32(data, 5);
            if (said > 0 && (guest.Heard < 0 || said == guest.Heard + 1))
            {
                guest.Heard = said;
                int place = data[9];
                if (place >= 2 && place <= 4 && guest.Places[place] && m_chat.Add(place, Encoding.ASCII.GetString(data, 10, Math.Min(length - 10, 400)))) { SendChat(); break; }
            }
            SendChat(guest);
            break;
        case Wire.Bye:
            m_say("Online: the PC at " + from + " left.");
            CloseStreams(guest);
            m_guests.Remove(guest);
            break;
        }
    }

    // The nonce comes from the guest's address: nothing is kept for somebody who only knocks.
    byte[] Nonce(byte[] id, IPEndPoint from) { return Wire.Part(Wire.Mac(m_salt, id, Encoding.ASCII.GetBytes(from.ToString())), 0, 16); }

    void LetIn(byte[] data, int length, IPEndPoint from)
    {
        if (length < 9) return;
        byte[] id = Wire.Part(data, 1, 8), nonce = Nonce(id, from);
        if (data[0] == Wire.Hello) { Send(Wire.Make(Wire.Challenge, id, nonce), from); return; }
        if (length < 49) return;
        string address = from.Address.ToString();
        // One try every two seconds, from the fifth wrong one on one a minute: a million codes take a year or two.
        Wrong wrong;
        if (m_wrong.TryGetValue(address, out wrong) && Wire.Now < wrong.Until)
        {
            if (wrong.Count >= 5) Send(Wire.Make(Wire.Refused, id, new[] { Wire.Waiting }), from);
            return;
        }
        byte[] build = Wire.Part(data, 9, 8);
        if (!Wire.Same(data, 17, Wire.Mac(m_key, Encoding.ASCII.GetBytes("guest"), nonce, id, build)))
        {
            if (wrong == null) m_wrong[address] = wrong = new Wrong();
            wrong.Until = Wire.Now + (++wrong.Count < 5 ? 2000 : 60000);
            m_say("Online: wrong code from " + from + ".");
            Send(Wire.Make(Wire.Refused, id, new[] { Wire.WrongCode }), from);
            return;
        }
        if (!Wire.Same(build, 0, m_build))
        {
            m_say("Online: " + from + " has another version of the mod.");
            Send(Wire.Make(Wire.Refused, id, new[] { Wire.OtherVersion }), from);
            return;
        }
        m_wrong.Remove(address);
        Guest guest = m_guests.FirstOrDefault(g => Wire.Same(g.Id, 0, id));
        if (guest == null)
        {
            guest = new Guest { Id = id, Token = Wire.Random(4) };
            m_guests.Add(guest);
            m_say("Online: a PC at " + from + " is in.");
        }
        guest.Address = from;
        guest.Seen = Wire.Now;
        guest.Gone = false;
        Send(Wire.Make(Wire.Welcome, id, guest.Token, Wire.Mac(m_key, Encoding.ASCII.GetBytes("host"), nonce, id, guest.Token)), from);
    }

    byte Answer(Guest guest, byte what, byte place)
    {
        if (what == Wire.Free)
        {
            if (place >= 1 && place <= 4 && guest.Places[place])
            {
                guest.Places[place] = false;
                CloseStream(guest, place);
                m_say("Online: player " + place + " left.");
            }
            return 0;
        }
        // Asked again for a place of its own: the word that it is free again, or the answer to the first time, got lost.
        if (place >= 2 && place <= 4 && guest.Places[place]) { CloseStream(guest, place); return place; }
        // Full, but another launcher on that PC has fallen silent: it crashed or the PC was started again, and these are its places.
        if (Enumerable.Range(2, 3).All(p => m_own[p] || m_guests.Any(g => g.Places[p])))
            foreach (Guest old in m_guests.Where(g => g != guest && g.Gone && g.Address.Address.Equals(guest.Address.Address)).ToArray())
            {
                m_say("Online: " + guest.Address.Address + " came back with a new launcher, the old places are free.");
                CloseStreams(old);
                m_guests.Remove(old);
            }
        // The place asked for, or else the lowest one that is free.
        foreach (int p in new[] { (int)place, 2, 3, 4 })
            if (p >= 2 && p <= 4 && !m_own[p] && !m_guests.Any(g => g.Places[p]))
            {
                guest.Places[p] = true;
                m_say("Online: player " + p + " joins from " + guest.Address + ".");
                return (byte)p;
            }
        return 0;
    }

    void ToServer(Guest guest, byte[] data, int length)
    {
        byte tag = data[5];
        int place = tag & 7;
        if (place < 2 || place > 4 || !guest.Places[place] || m_serverPort == 0) return;
        Stream stream = guest.Streams[place];
        if (stream == null || stream.Tag != tag)
        {
            // A window that was started again is a new player for the server. A late packet of the old one is not.
            if (stream != null && ((tag >> 3) - (stream.Tag >> 3) & 31) >= 16) return;
            CloseStream(guest, place);
            stream = new Stream { Tag = tag, Socket = Wire.Open(IPAddress.Loopback, 0) };
            stream.Socket.Connect(new IPEndPoint(IPAddress.Loopback, m_serverPort));
            guest.Streams[place] = stream;
            Stream opened = stream;
            Wire.Run(() => FromServer(guest, opened));
        }
        try { stream.Socket.Send(data, Wire.GameHeader, length - Wire.GameHeader, SocketFlags.None); } catch (SocketException) { }
    }

    void FromServer(Guest guest, Stream stream)
    {
        var buffer = new byte[65536];
        buffer[0] = Wire.Game;
        Buffer.BlockCopy(guest.Token, 0, buffer, 1, 4);
        buffer[5] = stream.Tag;
        while (!m_closed)
        {
            try
            {
                int length = stream.Socket.Receive(buffer, Wire.GameHeader, buffer.Length - Wire.GameHeader, SocketFlags.None);
                if (length > 0) m_socket.SendTo(buffer, 0, Wire.GameHeader + length, SocketFlags.None, guest.Address);
            }
            catch (ObjectDisposedException) { return; }
            catch (SocketException) { if (guest.Streams[stream.Tag & 7] != stream) return; Thread.Sleep(1); }
        }
    }
}

// The guest's side: one connection to the host, and for each own player a port on this PC that the game
// window takes for the server.
class OnlineGuest
{
    class Door
    {
        public Socket Socket;
        public EndPoint Window;      // where the game window sends from
        public int Count;            // of its connections
    }

    readonly object m_lock = new object(), m_asking = new object();
    // Somebody who answered the search: a host, whatever its code.
    class Offer { public Socket Socket; public IPEndPoint From; public byte[] Nonce; public byte Refused; public long AskedAt; }

    IPEndPoint m_host;
    readonly int m_code;
    readonly IPAddress m_address;
    readonly int[] m_ports;
    readonly byte[] m_key, m_build, m_id = Wire.Random(8);
    readonly Action<string> m_say;
    Socket m_socket;
    readonly Door[] m_doors = new Door[5];
    byte[] m_token, m_nonce;
    long m_seen;
    int m_askNumber, m_answered = -1, m_answer;
    volatile bool m_closed, m_ended, m_ready, m_complete;
    volatile int m_taken;

    // address: where the host is, for networks without broadcast; null = search only.
    public OnlineGuest(int code, IPAddress address, byte[] build, Action<string> say) : this(code, address, build, say, JoinCode.Ports) { }
    public OnlineGuest(int code, IPAddress address, byte[] build, Action<string> say, int[] ports)
    {
        m_code = code; m_address = address; m_ports = ports; m_key = Wire.Key(code); m_build = build; m_say = say;
    }
    public IPEndPoint Host { get { return m_host; } }
    public TestLink Link { set { m_link = value; } }
    TestLink m_link;

    // How good the connection is, for the log: once a minute.
    readonly object m_measure = new object();
    int m_pings, m_pongs, m_slowest, m_sum;
    long m_out, m_in, m_since = Wire.Now, m_second, m_inSecond, m_inMost;
    void Measured(int took) { m_took = took; lock (m_measure) { ++m_pongs; m_sum += took; m_slowest = Math.Max(m_slowest, took); } }
    void Report()
    {
        lock (m_measure)
        {
            double seconds = (Wire.Now - m_since) / 1000.0;
            if (seconds < 60) return;
            // The newest one is still on its way.
            int lost = Math.Max(0, m_pings - 1 - m_pongs);
            m_say("Online: connection " + (m_pongs == 0 ? "without an answer" : m_sum / m_pongs + " ms, at most " + m_slowest + " ms") + ", " + lost + " of " + m_pings + " lost, " +
                (int)(m_in / 1024 / seconds) + " KB/s in (at most " + m_inMost / 1024 + "), " + (int)(m_out / 1024 / seconds) + " KB/s out");
            m_pings = m_pongs = m_slowest = m_sum = 0;
            m_out = m_in = m_inMost = 0;
            m_since = Wire.Now;
        }
    }

    volatile bool m_restarting, m_hostLoads;
    public bool HostLoads { get { return m_hostLoads; } }            // the host's server loads the next chapter
    public bool Restarting { get { return m_restarting; } }          // the host's game makes a fresh start
    public bool Ready { get { return m_ready && Silent < 5; } }      // the host's server takes players
    public bool Complete { get { return m_complete; } }
    public bool Ended { get { return m_ended; } }                    // the host said goodbye
    public bool Gathering { get { return m_gathering; } }            // the host's lobby is open
    public string Lobby { get { return m_lobby; } }                  // what it shows
    public int Took { get { return m_took; } }                       // the last ping in ms, -1 = none yet
    public string Names { set { m_names = value; } }                 // "3 NAME" a line, for the lobby
    // The lobby's chat: what everybody wrote, and the messages from here that the host has not heard yet.
    public string Chat { get { return m_chat; } set { m_chat = value; } }
    public void Say(int place, string coded)
    {
        lock (m_unheard) { if (m_unheard.Count >= 8) return; m_unheard.Enqueue(new KeyValuePair<int, byte[]>(++m_said, Wire.Make((byte)place, Encoding.ASCII.GetBytes(Wire.Words(coded))))); }
        SendUnheard();
    }
    void SendUnheard()
    {
        byte[] token;
        lock (m_lock) token = m_token;
        KeyValuePair<int, byte[]>[] all;
        lock (m_unheard) all = m_unheard.ToArray();
        foreach (var one in all) Send(Wire.Make(Wire.Say, token, BitConverter.GetBytes(one.Key), one.Value));
    }
    readonly Queue<KeyValuePair<int, byte[]>> m_unheard = new Queue<KeyValuePair<int, byte[]>>();
    int m_said;
    volatile string m_chat = "";
    volatile bool m_gathering;
    volatile string m_lobby = "", m_names = "";
    volatile int m_took = -1;
    public int Taken { get { return m_taken; } }
    public double Silent { get { return (Wire.Now - Interlocked.Read(ref m_seen)) / 1000.0; } }

    // Windows sends a broadcast into one network only, so every address of this PC has a socket of its own.
    List<KeyValuePair<Socket, IPAddress[]>> Doorbells()
    {
        var bells = new List<KeyValuePair<Socket, IPAddress[]>>();
        Action<IPAddress, IPAddress[]> add = (own, to) =>
        {
            try
            {
                Socket socket = Wire.Open(own, 0);
                socket.EnableBroadcast = true;
                socket.Blocking = false;
                bells.Add(new KeyValuePair<Socket, IPAddress[]>(socket, to));
            }
            catch (SocketException) { }   // an adapter that is just going away
        };
        // Its own address: a second game on this PC.
        foreach (var network in JoinCode.Networks())
            add(network.Item3, network.Item4 == null ? new[] { network.Item3 } : new[] { network.Item3, network.Item4, IPAddress.Broadcast });
        if (m_address != null) add(IPAddress.Any, new[] { m_address });
        return bells;
    }

    // Asks everywhere until the host with this code lets us in.
    public void Connect(int seconds)
    {
        var bells = Doorbells();
        var offers = new List<Offer>();
        var buffer = new byte[2048];
        byte[] hello = Wire.Make(Wire.Hello, m_id);
        long begin = Wire.Now, until = begin + seconds * 1000, next = 0, first = 0;
        try
        {
            while (Wire.Now < until)
            {
                if (Wire.Now >= next)
                {
                    next = Wire.Now + (Wire.Now - begin < 1500 ? 500 : 1000);
                    foreach (var bell in bells) foreach (IPAddress to in bell.Value) foreach (int port in m_ports)
                        try { bell.Key.SendTo(hello, new IPEndPoint(to, port)); } catch (SocketException) { }
                }
                foreach (var bell in bells)
                    for (int i = 0; i < 50; ++i)
                    {
                        EndPoint sender = new IPEndPoint(IPAddress.Any, 0);
                        int length;
                        try { if (bell.Key.Available == 0) break; length = bell.Key.ReceiveFrom(buffer, ref sender); } catch (SocketException) { continue; }
                        if (length < 10 || !Wire.Same(buffer, 1, m_id)) continue;
                        var from = (IPEndPoint)sender;
                        Offer offer = offers.FirstOrDefault(o => o.Socket == bell.Key && o.From.Equals(from));
                        if (buffer[0] == Wire.Challenge && length >= 25)
                        {
                            if (offer == null && offers.Count < 64) offers.Add(new Offer { Socket = bell.Key, From = from, Nonce = Wire.Part(buffer, 9, 16) });
                            if (first == 0) first = Wire.Now;
                        }
                        else if (offer != null && buffer[0] == Wire.Refused) offer.Refused = buffer[9];
                        else if (offer != null && buffer[0] == Wire.Welcome && length >= 45)
                        {
                            byte[] token = Wire.Part(buffer, 9, 4);
                            if (!Wire.Same(buffer, 13, Wire.Mac(m_key, Encoding.ASCII.GetBytes("host"), offer.Nonce, m_id, token))) continue;
                            Enter(offer, token);
                            return;
                        }
                    }
                // One after the other: the same host can answer in two networks, and the way that lets us in is the one to stay on.
                Offer asked = offers.FirstOrDefault(o => o.Refused == 0 && o.AskedAt != 0 && Wire.Now - o.AskedAt < 700);
                Offer open = asked != null ? null : offers.Where(o => o.Refused == 0).OrderBy(o => o.AskedAt).FirstOrDefault();
                if (open != null)
                {
                    open.AskedAt = Wire.Now;
                    try { open.Socket.SendTo(Wire.Make(Wire.Proof, m_id, m_build, Wire.Mac(m_key, Encoding.ASCII.GetBytes("guest"), open.Nonce, m_id, m_build)), open.From); } catch (SocketException) { }
                }
                // Everybody who answered has said no; nobody else answers.
                if (first != 0 && Wire.Now - first > 2500 && offers.All(o => o.Refused != 0)) break;
                Thread.Sleep(5);
            }
        }
        finally { foreach (var bell in bells) if (bell.Key != m_socket) bell.Key.Close(); }
        string code = JoinCode.Spaced(m_code);
        if (offers.Any(o => o.Refused == Wire.OtherVersion)) throw new Problem("The host has another version of the split-screen co-op. Both PCs need the same one.");
        if (offers.Any(o => o.Refused == Wire.Waiting)) throw new Problem("Too many wrong codes from this PC. Wait a minute, then try again with the code on the host's screen.");
        if (offers.Any(o => o.Refused == Wire.WrongCode)) throw new Problem("The host does not know the code " + code + ". Look at the host's screen: every game has a new one.");
        throw new Problem("No game with the code " + code + " was found" + (m_address != null ? ", at " + m_address + " neither" : "") + ". Is it hosted right now, and are both PCs in the same network or VPN? " +
            "If Windows Firewall asked on the host's PC, it has to be allowed there. Some VPNs, such as Tailscale, cannot be searched: there, also type in the address on the host's screen.");
    }

    void Enter(Offer offer, byte[] token)
    {
        m_host = offer.From;
        m_nonce = offer.Nonce;
        m_token = token;
        m_socket = offer.Socket;
        m_socket.Blocking = true;
        try { m_socket.Connect(m_host); } catch (SocketException error) { throw new Problem("The host's address " + m_host.Address + " cannot be reached: " + error.Message); }
        Interlocked.Exchange(ref m_seen, Wire.Now);
        Wire.Run(Receive);
        Wire.Run(Tick);
    }

    void Send(byte[] packet) { try { ToHost(packet, packet.Length); } catch (Exception) { } }
    void ToHost(byte[] data, int length)
    {
        lock (m_measure) m_out += length;
        if (m_link != null) m_link.Pass(0, data, length, late => m_socket.Send(late));
        else m_socket.Send(data, 0, length, SocketFlags.None);
    }
    void Knock() { Send(Wire.Make(Wire.Hello, m_id)); }

    // A place for one more player here, that one if it is free: its number, 0 if the game is full, -1 without an answer.
    public int Take(int place) { lock (m_asking) { m_unfreed.Remove(place); return Ask(Wire.Take, place); } }
    readonly HashSet<int> m_unfreed = new HashSet<int>();   // left while the connection was gone: the host is told later
    public void Free(int place)
    {
        lock (m_asking) if (Ask(Wire.Free, place) < 0) m_unfreed.Add(place);
        lock (m_lock) { Door door = m_doors[place]; m_doors[place] = null; if (door != null) door.Socket.Close(); }
    }
    int Ask(byte what, int place)
    {
        lock (m_asking)
        {
            int number;
            lock (m_lock) number = m_askNumber = (m_askNumber + 1) & 0xFFFF;
            // While the connection is broken only briefly: the players on this PC need their launcher.
            for (int i = 0, tries = Silent > 2 ? 2 : 15; i < tries && !m_closed && !m_ended; ++i)
            {
                byte[] token;
                lock (m_lock) token = m_token;
                Send(Wire.Make(Wire.Ask, token, new[] { (byte)number, (byte)(number >> 8), what, (byte)place }));
                for (int wait = 0; wait < 10; ++wait)
                {
                    lock (m_lock) if (m_answered == number) return m_answer;
                    Thread.Sleep(20);
                }
            }
            return -1;
        }
    }

    // The port on this PC that player's window connects to.
    public int DoorOf(int place)
    {
        lock (m_lock)
        {
            if (m_doors[place] == null)
            {
                var door = new Door { Socket = Wire.Open(IPAddress.Loopback, 0) };
                m_doors[place] = door;
                Wire.Run(() => FromWindow(place, door));
            }
            return ((IPEndPoint)m_doors[place].Socket.LocalEndPoint).Port;
        }
    }

    void FromWindow(int place, Door door)
    {
        var buffer = new byte[65536];
        buffer[0] = Wire.Game;
        while (!m_closed)
        {
            EndPoint from = new IPEndPoint(IPAddress.Any, 0);
            try
            {
                int length = door.Socket.ReceiveFrom(buffer, Wire.GameHeader, buffer.Length - Wire.GameHeader, SocketFlags.None, ref from);
                lock (m_lock)
                {
                    if (door.Window == null || !door.Window.Equals(from)) { door.Window = from; ++door.Count; }
                    Buffer.BlockCopy(m_token, 0, buffer, 1, 4);
                    buffer[5] = (byte)(place | (door.Count & 31) << 3);
                }
                ToHost(buffer, Wire.GameHeader + length);
            }
            catch (ObjectDisposedException) { return; }
            catch (SocketException) { lock (m_lock) if (m_doors[place] != door) return; Thread.Sleep(1); }
        }
    }

    void Tick()
    {
        while (!m_closed)
        {
            byte[] token;
            lock (m_lock) token = m_token;
            lock (m_measure) ++m_pings;
            Send(Wire.Make(Wire.Ping, token, BitConverter.GetBytes((int)Wire.Now)));
            if (m_gathering) Send(Wire.Make(Wire.Tell, token, Encoding.ASCII.GetBytes(m_took + "\n" + m_names)));
            if (m_gathering) SendUnheard();
            Report();
            if (Silent > 4) Knock();   // the way through a router can change
            else lock (m_asking) foreach (int place in m_unfreed.ToArray()) if (Ask(Wire.Free, place) >= 0) m_unfreed.Remove(place);
            Thread.Sleep(1000);
        }
    }

    void Receive()
    {
        var buffer = new byte[65536];
        while (!m_closed)
        {
            int length;
            try { length = m_socket.Receive(buffer); }
            catch (Exception) { if (m_closed) return; Thread.Sleep(5); continue; }
            if (length < 5) continue;
            lock (m_measure)
            {
                m_in += length;
                if (Wire.Now / 1000 != m_second) { m_second = Wire.Now / 1000; m_inSecond = 0; }
                m_inMost = Math.Max(m_inMost, m_inSecond += length);
            }
            try
            {
                if (m_link != null) m_link.Pass(1, buffer, length, late => Handle(late, late.Length));
                else Handle(buffer, length);
            }
            catch (Exception error) { m_say("Online: " + error.Message); }
        }
    }

    void Handle(byte[] data, int length)
    {
        byte kind = data[0];
        if (kind == Wire.Challenge || kind == Wire.Welcome || kind == Wire.Refused)
        {
            if (length < 10 || !Wire.Same(data, 1, m_id)) return;
            lock (m_lock)
            {
                if (kind == Wire.Challenge && length >= 25)
                {
                    m_nonce = Wire.Part(data, 9, 16);
                    Send(Wire.Make(Wire.Proof, m_id, m_build, Wire.Mac(m_key, Encoding.ASCII.GetBytes("guest"), m_nonce, m_id, m_build)));
                }
                else if (kind == Wire.Welcome && length >= 45 && m_nonce != null)
                {
                    byte[] token = Wire.Part(data, 9, 4);
                    if (!Wire.Same(data, 13, Wire.Mac(m_key, Encoding.ASCII.GetBytes("host"), m_nonce, m_id, token))) return;
                    m_token = token;
                    Interlocked.Exchange(ref m_seen, Wire.Now);
                }
            }
            return;
        }
        lock (m_lock) if (m_token == null || !Wire.Same(data, 1, m_token)) return;
        Interlocked.Exchange(ref m_seen, Wire.Now);
        switch (kind)
        {
        case Wire.Status:
            if (length < 7) break;
            m_ready = (data[5] & 1) != 0;
            m_restarting = (data[5] & 8) != 0;
            m_hostLoads = (data[5] & 16) != 0;
            m_complete = (data[5] & 2) != 0;
            m_gathering = (data[5] & 4) != 0;   // before the places: they say that the host has spoken
            m_taken = data[6];
            break;
        case Wire.Lobby:
            if (length < 1000) m_lobby = new string(Encoding.ASCII.GetString(data, 5, length - 5).Where(c => c == '\n' || (c >= ' ' && c <= '~')).ToArray());
            break;
        case Wire.Chat:
            if (length > 1400) break;
            string said = new string(Encoding.ASCII.GetString(data, 5, length - 5).Where(c => c == '\n' || (c >= ' ' && c <= '~')).ToArray());
            int line = said.IndexOf('\n'), heard;
            if (line < 0 || !int.TryParse(said.Substring(0, line), out heard)) break;
            m_chat = said.Substring(line + 1);
            lock (m_unheard) while (m_unheard.Count > 0 && m_unheard.Peek().Key <= heard) m_unheard.Dequeue();
            break;
        case Wire.Pong:
            if (length >= 9) Measured((int)Wire.Now - BitConverter.ToInt32(data, 5));
            break;
        case Wire.Answer:
            if (length >= 8) lock (m_lock) { m_answer = data[7]; m_answered = data[5] | data[6] << 8; }
            break;
        case Wire.Bye:
            m_ended = true;
            break;
        case Wire.Game:
            int place = data[5] & 7;
            Socket socket = null;
            EndPoint window = null;
            lock (m_lock)
            {
                Door door = place >= 1 && place <= 4 ? m_doors[place] : null;
                if (door != null && door.Window != null && (door.Count & 31) == data[5] >> 3) { socket = door.Socket; window = door.Window; }
            }
            if (socket != null) try { socket.SendTo(data, Wire.GameHeader, length - Wire.GameHeader, SocketFlags.None, window); } catch (Exception) { }
            break;
        }
    }

    public void Close()
    {
        lock (m_lock)
        {
            if (m_closed) return;
            if (m_token != null) for (int i = 0; i < 3; ++i) Send(Wire.Make(Wire.Bye, m_token));
            m_closed = true;
            foreach (Door door in m_doors) if (door != null) door.Socket.Close();
        }
        if (m_link != null) { Thread.Sleep(700); m_link.Close(); }   // the goodbye is still on its way
        if (m_socket != null) m_socket.Close();
    }
}
