// Online co-op: several PCs in one game. Only the launchers talk to each other; the co-op server and every
// game window stay on 127.0.0.1, exactly as in split-screen. The guest's launcher takes the packets of its
// own windows and hands them to the host's launcher, which hands them to the server through a socket per
// player. So nothing reaches the server from a PC that did not know the code, and another way to connect
// can replace the two UDP sockets here without a change in the game.
//
// One UDP port on the host (64087 if it is free). Every packet starts with its kind:
//   HELLO guest(8)                             CHALLENGE guest(8) nonce(16)
//   PROOF guest(8) build(8) mac(32)            WELCOME guest(8) token(4) mac(32) / REFUSED guest(8) reason
//   PING token(4)                              STATUS token(4) flags taken
//   ASK token(4) number(2) what place          ANSWER token(4) number(2) place
//   GAME token(4) stream, packet               BYE token(4)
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

// Address, port and password of a host in 12 characters. Letters that look like digits are read as digits.
static class JoinCode
{
    const string Letters = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    public static readonly int[] Ports = { 64087, 47087, 37087, 28087, 17087 };
    public const int SecretBits = 20;

    static int Check(ulong value) { value *= 0x9E3779B97F4A7C15UL; return (int)(value >> 59); }

    public static string Make(IPAddress address, int port, int secret)
    {
        byte[] b = address.GetAddressBytes();
        ulong value = ((ulong)b[0] << 24 | (ulong)b[1] << 16 | (ulong)b[2] << 8 | b[3]) << 23 | (ulong)Array.IndexOf(Ports, port) << 20 | (uint)secret;
        value = value << 5 | (uint)Check(value);
        var text = new StringBuilder();
        for (int i = 11; i >= 0; --i) { text.Append(Letters[(int)(value >> (5 * i) & 31)]); if (i == 8 || i == 4) text.Append('-'); }
        return text.ToString();
    }

    // False: a typing mistake.
    public static bool Read(string text, out IPEndPoint host, out int secret)
    {
        host = null; secret = 0;
        ulong value = 0;
        int count = 0;
        foreach (char c in text.ToUpperInvariant())
        {
            if (c == '-' || c == ' ') continue;
            int digit = Letters.IndexOf(c == 'O' ? '0' : c == 'I' || c == 'L' ? '1' : c == 'U' ? 'V' : c);
            if (digit < 0 || ++count > 12) return false;
            value = value << 5 | (uint)digit;
        }
        if (count != 12 || Check(value >> 5) != (int)(value & 31)) return false;
        value >>= 5;
        int port = (int)(value >> 20 & 7);
        if (port >= Ports.Length) return false;
        secret = (int)(value & 0xFFFFF);
        uint a = (uint)(value >> 23);
        host = new IPEndPoint(new IPAddress(new[] { (byte)(a >> 24), (byte)(a >> 16), (byte)(a >> 8), (byte)a }), Ports[port]);
        return true;
    }

    public static int NewSecret()
    {
        var bytes = new byte[4];
        using (var random = RandomNumberGenerator.Create()) random.GetBytes(bytes);
        return BitConverter.ToInt32(bytes, 0) & ((1 << SecretBits) - 1);
    }

    // This PC's addresses that another PC may reach: the one with a way to the internet (the home network)
    // first, then the others, such as a VPN's.
    public static List<KeyValuePair<string, IPAddress>> Addresses()
    {
        var found = new List<Tuple<int, string, IPAddress>>();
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
                    found.Add(Tuple.Create(inside ? 2 : gateway ? 0 : 1, adapter.Name, entry.Address));
                }
            }
            catch (Exception) { }   // an adapter that is just going away
        return found.OrderBy(f => f.Item1).Select(f => new KeyValuePair<string, IPAddress>(f.Item2, f.Item3)).ToList();
    }
}

static class Wire
{
    public const byte Hello = 0xC1, Challenge = 0xC2, Proof = 0xC3, Welcome = 0xC4, Refused = 0xC5, Ping = 0xC6, Status = 0xC7, Ask = 0xC8, Answer = 0xC9, Game = 0xCA, Bye = 0xCB;
    public const byte WrongCode = 1, OtherVersion = 2;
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
    public static bool Same(byte[] packet, int from, byte[] other)
    {
        if (packet.Length < from + other.Length) return false;
        int difference = 0;
        for (int i = 0; i < other.Length; ++i) difference |= packet[from + i] ^ other[i];
        return difference == 0;
    }
    public static byte[] Key(int secret) { return Encoding.ASCII.GetBytes("CrysisCoop online 1 " + secret); }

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
    }

    readonly object m_lock = new object();
    readonly Socket m_socket;
    readonly byte[] m_key, m_build, m_salt = Wire.Random(16);
    readonly List<Guest> m_guests = new List<Guest>();
    readonly bool[] m_own = new bool[5];
    readonly Dictionary<string, long> m_wrong = new Dictionary<string, long>();   // addresses with a wrong code, until when they wait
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
    public bool Complete { set { m_complete = value; } }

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
        m_socket.Close();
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
                byte flags = (byte)((m_ready ? 1 : 0) | (m_complete ? 2 : 0));
                foreach (Guest guest in m_guests) Send(Wire.Make(Wire.Status, guest.Token, new[] { flags, taken }), guest.Address);
                foreach (string address in m_wrong.Where(w => w.Value < now).Select(w => w.Key).ToArray()) m_wrong.Remove(address);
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
        long until;
        if (m_wrong.TryGetValue(address, out until) && Wire.Now < until) return;   // one try every two seconds
        byte[] build = Wire.Part(data, 9, 8);
        if (!Wire.Same(data, 17, Wire.Mac(m_key, Encoding.ASCII.GetBytes("guest"), nonce, id, build)))
        {
            m_wrong[address] = Wire.Now + 2000;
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
    readonly IPEndPoint m_host;
    readonly byte[] m_key, m_build, m_id = Wire.Random(8);
    readonly Action<string> m_say;
    readonly Socket m_socket;
    readonly Door[] m_doors = new Door[5];
    byte[] m_token, m_nonce;
    byte m_refused;
    long m_seen;
    int m_askNumber, m_answered = -1, m_answer;
    volatile bool m_closed, m_ended, m_ready, m_complete;
    volatile int m_taken;

    public OnlineGuest(IPEndPoint host, int secret, byte[] build, Action<string> say)
    {
        m_host = host; m_key = Wire.Key(secret); m_build = build; m_say = say;
        m_socket = Wire.Open(null, 0);
        try { m_socket.Connect(host); } catch (SocketException error) { m_socket.Close(); throw new Problem("The host's address " + host.Address + " cannot be reached: " + error.Message); }
        Wire.Run(Receive);
    }

    public bool Ready { get { return m_ready && Silent < 5; } }      // the host's server takes players
    public bool Complete { get { return m_complete; } }
    public bool Ended { get { return m_ended; } }                    // the host said goodbye
    public int Taken { get { return m_taken; } }
    public double Silent { get { return (Wire.Now - Interlocked.Read(ref m_seen)) / 1000.0; } }

    // Knocks until the host answers.
    public void Connect(int seconds)
    {
        long until = Wire.Now + seconds * 1000;
        while (Wire.Now < until)
        {
            Knock();
            for (int i = 0; i < 25; ++i)
            {
                lock (m_lock)
                {
                    if (m_token != null) { Wire.Run(Tick); return; }
                    if (m_refused == Wire.WrongCode) throw new Problem("The host does not know this code. Ask for the one on the host's screen now; every game has a new one.");
                    if (m_refused == Wire.OtherVersion) throw new Problem("The host has another version of the split-screen co-op. Both PCs need the same one.");
                }
                Thread.Sleep(20);
            }
        }
        throw new Problem("No answer from the host (" + m_host.Address + "). Is the game hosted right now, and are both PCs in the same network or in the same VPN? If Windows Firewall asked on the host's PC, it has to be allowed there.");
    }

    void Send(byte[] packet) { try { m_socket.Send(packet); } catch (Exception) { } }
    void Knock() { Send(Wire.Make(Wire.Hello, m_id)); }

    // A place for one more player here, that one if it is free: its number, or 0 if the game is full.
    public int Take(int place) { return Ask(Wire.Take, place); }
    public void Free(int place)
    {
        Ask(Wire.Free, place);
        lock (m_lock) { Door door = m_doors[place]; m_doors[place] = null; if (door != null) door.Socket.Close(); }
    }
    int Ask(byte what, int place)
    {
        lock (m_asking)
        {
            int number;
            lock (m_lock) number = m_askNumber = (m_askNumber + 1) & 0xFFFF;
            for (int i = 0; i < 15 && !m_closed && !m_ended; ++i)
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
            return 0;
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
                m_socket.Send(buffer, 0, Wire.GameHeader + length, SocketFlags.None);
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
            Send(Wire.Make(Wire.Ping, token));
            if (Silent > 4) Knock();   // the way through a router can change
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
            try { Handle(buffer, length); } catch (Exception error) { m_say("Online: " + error.Message); }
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
                else if (kind == Wire.Refused) m_refused = data[9];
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
            m_complete = (data[5] & 2) != 0;
            m_taken = data[6];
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
        m_socket.Close();
    }
}
