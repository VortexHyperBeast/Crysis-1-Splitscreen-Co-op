// What the launcher needs from Windows itself: the monitors, the pads, and a dark screen while things load.
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

struct View
{
    public int X, Y, W, H;
    public View(int x, int y, int w, int h) { X = x; Y = y; W = w; H = h; }
    public string Text(string between) { return X + between + Y + between + W + between + H; }
}

class Screen1
{
    public bool Primary;
    public int X, Y, W, H;
    public bool Upright { get { return H > W; } }
}

static class Native
{
    [DllImport("user32.dll")] public static extern bool RegisterHotKey(IntPtr window, int id, int modifiers, int key);
    [DllImport("user32.dll")] public static extern bool UnregisterHotKey(IntPtr window, int id);
    [StructLayout(LayoutKind.Sequential)] public struct Message { public IntPtr Window; public int Id; public IntPtr W, L; public int Time, X, Y, Private; }
    [DllImport("user32.dll")] public static extern bool PeekMessageW(out Message message, IntPtr window, int first, int last, int remove);
    [DllImport("user32.dll")] public static extern bool IsHungAppWindow(IntPtr window);
    [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int w, int h, int flags);
    // -1 over everything, -2 first of the ordinary windows, 1 behind all. Never active by that (Form.TopMost could take the keyboard from its player).
    public static void Order(IntPtr window, int after) { SetWindowPos(window, new IntPtr(after), 0, 0, 0, 0, 0x13); }
    [DllImport("user32.dll")] static extern int GetWindowLongW(IntPtr window, int what);
    // A player's window without Windows' title bar: the game has put it in its place. Top: over all ordinary windows.
    public static bool Placed(IntPtr window, out bool top)
    {
        top = window != IntPtr.Zero && (GetWindowLongW(window, -20) & 8) != 0;
        return window != IntPtr.Zero && (GetWindowLongW(window, -16) & 0xC00000) == 0;
    }
    [StructLayout(LayoutKind.Sequential)] struct Memory { public uint Size, Load; public ulong Ram, FreeRam, Limit, FreeLimit, Address, FreeAddress, Extended; }
    [DllImport("kernel32.dll")] static extern bool GlobalMemoryStatusEx(ref Memory memory);
    // What Windows can still hand out, page file included, in MB. -1 = it does not say.
    public static long FreeMemory()
    {
        var memory = new Memory { Size = (uint)Marshal.SizeOf(typeof(Memory)) };
        return GlobalMemoryStatusEx(ref memory) ? (long)(memory.FreeLimit >> 20) : -1;
    }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct Device
    {
        public int Size;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Text;
        public int Flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Id;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string Key;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    struct Mode
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Name;
        public short SpecVersion, DriverVersion, Size, DriverExtra;
        public int Fields, X, Y, Orientation, FixedOutput;
        public short Color, Duplex, YResolution, TTOption, Collate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string Form;
        public short LogPixels;
        public int BitsPerPel, Width, Height, Flags, Frequency, IcmMethod, IcmIntent, MediaType, DitherType, Reserved1, Reserved2, PanningWidth, PanningHeight;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplayDevicesW(string device, int index, ref Device info, int flags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern bool EnumDisplaySettingsW(string device, int mode, ref Mode info);

    // The monitors as they are right now, the main one first, in real pixels. Asked from the display driver:
    // the list of Windows Forms can be old after a change, and is off when the display scaling changed with it.
    public static List<Screen1> Screens()
    {
        var found = new List<Screen1>();
        for (int i = 0; ; ++i)
        {
            var device = new Device();
            device.Size = Marshal.SizeOf(typeof(Device));
            if (!EnumDisplayDevicesW(null, i, ref device, 0)) break;
            if ((device.Flags & 1) == 0) continue;   // not part of the desktop
            var mode = new Mode();
            mode.Size = (short)Marshal.SizeOf(typeof(Mode));
            if (EnumDisplaySettingsW(device.Name, -1, ref mode) && mode.Width > 0 && mode.Height > 0)
                found.Add(new Screen1 { Primary = (device.Flags & 4) != 0, X = mode.X, Y = mode.Y, W = mode.Width, H = mode.Height });
        }
        if (found.Count == 0)
            foreach (Screen screen in Screen.AllScreens)
                found.Add(new Screen1 { Primary = screen.Primary, X = screen.Bounds.X, Y = screen.Bounds.Y, W = screen.Bounds.Width, H = screen.Bounds.Height });
        found.Sort((a, b) => a.Primary != b.Primary ? (a.Primary ? -1 : 1) : a.X != b.X ? a.X.CompareTo(b.X) : a.Y.CompareTo(b.Y));
        return found;
    }
}

// The pads, read 60 times a second by a thread of its own: a tap on START is shorter than one round
// of the main loop. Every START press waits until the loop takes it.
static class Pads
{
    [DllImport("xinput1_4.dll", EntryPoint = "XInputGetState")] static extern int Get14(int user, byte[] state);
    [DllImport("xinput1_3.dll", EntryPoint = "XInputGetState")] static extern int Get13(int user, byte[] state);
    [DllImport("xinput9_1_0.dll", EntryPoint = "XInputGetState")] static extern int Get91(int user, byte[] state);
    [DllImport("xinput1_4.dll", EntryPoint = "XInputSetState")] static extern int Set14(int user, byte[] motors);
    [DllImport("xinput1_3.dll", EntryPoint = "XInputSetState")] static extern int Set13(int user, byte[] motors);
    [DllImport("xinput9_1_0.dll", EntryPoint = "XInputSetState")] static extern int Set91(int user, byte[] motors);
    static int s_version = -1;
    static readonly int[] s_started = new int[4];
    static readonly long[] s_lastSeen = new long[4];
    static readonly bool[] s_on = new bool[4];
    static int s_joinKey;
    public static bool Watching;
    public static volatile bool WantKey;   // the keyboard player is away: F2 brings them back

    static int Read(int user, byte[] state)
    {
        switch (s_version) { case 0: return Get14(user, state); case 1: return Get13(user, state); default: return Get91(user, state); }
    }
    // A window that crashed or was ended cannot stop its pad's vibration any more.
    public static void Still(int user)
    {
        if (user < 0 || user > 3 || !Watching || s_hidden[user]) return;
        var motors = new byte[4];
        try { switch (s_version) { case 0: Set14(user, motors); break; case 1: Set13(user, motors); break; default: Set91(user, motors); break; } } catch (Exception) { }
    }
    // For tests with two launchers on one PC: only these pads count here ("2,3"; "" = all, "x" = none).
    static readonly bool[] s_hidden = new bool[4];
    public static void Only(string pads) { for (int i = 0; i < 4; ++i) s_hidden[i] = pads.Length > 0 && pads.IndexOf((char)('0' + i)) < 0; }
    public static void Start()
    {
        if (Watching) return;
        var state = new byte[16];
        for (s_version = 0; s_version < 3; ++s_version) { try { Read(0, state); break; } catch (Exception) { } }
        if (s_version == 3) return;
        new Thread(Watch) { IsBackground = true }.Start();
        Watching = true;
    }
    static void Watch()
    {
        var state = new byte[16];
        bool[] down = { true, true, true, true };   // held since before does not count
        var wait = new int[4];
        bool first = true;
        bool keyOn = false;
        int keyWait = 0;
        while (true)
        {
            for (int i = 0; i < 4; ++i)
            {
                // Asking for a pad that is not there takes long: a few times a second is enough.
                if (!s_on[i] && wait[i]-- > 0) continue;
                if (s_hidden[i] || Read(i, state) != 0)
                {
                    s_on[i] = false;
                    // START that is already down when a pad comes on is a press: somebody turned it on to join.
                    down[i] = first;
                    wait[i] = 12;
                    continue;
                }
                s_on[i] = true;
                Interlocked.Exchange(ref s_lastSeen[i], DateTime.UtcNow.Ticks);
                bool start = (state[4] & 0x10) != 0;
                if (start && !down[i]) Interlocked.Exchange(ref s_started[i], 1);
                down[i] = start;
            }
            first = false;
            // F2 as a Windows shortcut, and only while somebody is waited for: no other key is ever looked at.
            if (keyOn && !WantKey) { Native.UnregisterHotKey(IntPtr.Zero, 1); keyOn = false; }
            if (!keyOn && WantKey && keyWait-- <= 0) { keyOn = Native.RegisterHotKey(IntPtr.Zero, 1, 0x4000, 0x71); keyWait = 60; }
            Native.Message message;
            while (Native.PeekMessageW(out message, IntPtr.Zero, 0x312, 0x312, 1)) Interlocked.Exchange(ref s_joinKey, 1);   // WM_HOTKEY
            Thread.Sleep(15);
        }
    }
    public static bool TakeStart(int pad) { return Interlocked.Exchange(ref s_started[pad], 0) != 0; }
    public static bool TakeKey() { return Interlocked.Exchange(ref s_joinKey, 0) != 0; }
    public static bool IsOn(int pad) { return s_on[pad]; }
    public static double SecondsOff(int pad)
    {
        if (s_on[pad]) return 0;
        long seen = Interlocked.Read(ref s_lastSeen[pad]);
        return seen == 0 ? 1e6 : (DateTime.UtcNow.Ticks - seen) / 1e7;
    }
    // BACK + START held.
    public static bool JoinButtons(int pad)
    {
        if (pad < 0 || !Watching) return false;
        var state = new byte[16];
        return Read(pad, state) == 0 && (state[4] & 0x30) == 0x30;
    }
}

// A dark screen with what is going on, instead of the bare desktop, until the players' windows are there.
// It has a thread of its own, so it keeps drawing while the launcher waits. It stays behind the views.
class Splash
{
    public volatile string Text = "";
    public volatile string Title;        // instead of the usual one, null = that one
    public volatile Rectangle[] Views;   // the text once in each of these, null = once for the whole screen
    public volatile bool Over;           // over everything else, the taskbar too
    public volatile bool Back;           // once Over ends: behind every other window
    public volatile float Part;          // how much of the levels is built, 0 = no bar
    public volatile bool Keys;           // SHIFT asks for the normal game
    public volatile bool Normal;         // it was pressed
    public volatile bool Front;          // come to the front once
    volatile bool m_close;

    readonly string m_title;
    public Splash(bool keys, string titleText)
    {
        m_title = titleText;
        Keys = keys;
        var thread = new Thread(Run) { IsBackground = true };
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
    }
    public void Close() { m_close = true; }

    static Label Line(Form form, float size, Color color, float top) { return Line(form, new Rectangle(0, 0, form.Width, form.Height), size, color, top); }
    static Label Line(Form form, Rectangle part, float size, Color color, float top)
    {
        var label = new Label { AutoSize = false, TextAlign = ContentAlignment.MiddleCenter, ForeColor = color, Font = new Font("Segoe UI", size, GraphicsUnit.Pixel) };
        label.SetBounds(part.X, part.Y + (int)(part.Height * top), part.Width, (int)(size * 2));
        form.Controls.Add(label);
        return label;
    }

    void Run()
    {
        try
        {
            var form = new Form { FormBorderStyle = FormBorderStyle.None, StartPosition = FormStartPosition.Manual, ShowInTaskbar = false, Text = "Split-screen co-op" };
            form.Bounds = Screen.PrimaryScreen.Bounds;
            form.BackColor = Color.FromArgb(5, 8, 8);
            Label hint = null;
            var titles = new List<Label>();
            var lines = new List<Label>();
            Rectangle[] built = null;
            bool over = false;
            Panel back = null, bar = null;
            Action build = () =>
            {
                form.Controls.Clear();
                titles.Clear(); lines.Clear();
                built = Views;
                Color green = Color.FromArgb(158, 219, 122);
                if (built == null)
                {
                    titles.Add(Line(form, form.Height / 22f, green, 0.42f));
                    lines.Add(Line(form, form.Height / 48f, Color.Gainsboro, 0.53f));
                }
                else foreach (Rectangle view in built)
                {
                    var part = new Rectangle(view.X - form.Left, view.Y - form.Top, view.Width, view.Height);
                    titles.Add(Line(form, part, Math.Min(form.Height / 22f, Math.Min(part.Height / 14f, part.Width / 25f)), green, 0.4f));
                    lines.Add(Line(form, part, Math.Min(form.Height / 48f, Math.Min(part.Height / 26f, part.Width / 46f)), Color.Gainsboro, 0.53f));
                }
                hint = Line(form, form.Height / 60f, Color.Gray, 0.93f);
                back = new Panel { BackColor = Color.FromArgb(30, 38, 34), Visible = false };
                back.SetBounds((int)(form.Width * 0.3f), (int)(form.Height * 0.6f), (int)(form.Width * 0.4f), Math.Max(4, form.Height / 140));
                bar = new Panel { BackColor = Color.FromArgb(158, 219, 122) };
                bar.SetBounds(0, 0, 0, back.Height);
                back.Controls.Add(bar);
                form.Controls.Add(back);
            };
            build();
            var timer = new System.Windows.Forms.Timer { Interval = 100 };
            timer.Tick += (sender, e) =>
            {
                if (m_close) { form.Close(); return; }
                if (Front) { Front = false; form.Activate(); }
                Size now = SystemInformation.PrimaryMonitorSize;
                if (form.Size != now) { form.Bounds = new Rectangle(0, 0, now.Width, now.Height); build(); }
                if (built != Views) build();
                if (over != Over)
                {
                    over = Over;
                    Native.Order(form.Handle, over ? -1 : -2);
                    if (!over && Back) Native.Order(form.Handle, 1);
                }
                foreach (Label title in titles) if (title.Text != (Title ?? m_title)) title.Text = Title ?? m_title;
                foreach (Label line in lines) if (line.Text != Text) line.Text = Text;
                int wide = (int)(back.Width * Part);
                if (bar.Width != wide) { bar.Width = wide; back.Visible = wide > 0; }
                string say = Normal ? "The normal Crysis starts." : Keys ? "For the normal Crysis, press SHIFT now, or hold it while you press PLAY." : "";
                if (hint.Text != say) hint.Text = say;
            };
            timer.Start();
            form.KeyPreview = true;
            form.KeyDown += (sender, e) => { if (Keys && e.KeyCode == System.Windows.Forms.Keys.ShiftKey) Normal = true; };
            form.Shown += (sender, e) =>
            {
                if (Keys) form.Activate();   // it hears SHIFT only as the active window
                form.Refresh();
                // The menu's window waits for this before it closes.
                try { using (EventWaitHandle ready = EventWaitHandle.OpenExisting(@"Local\CrysisSplitScreenReady")) ready.Set(); } catch (Exception) { }
            };
            Application.Run(form);
        }
        catch (Exception) { }
    }
}

// Black behind a view that does not fill its upright monitor, for as long as the game runs.
class Backdrop
{
    volatile bool m_close;
    public Backdrop(Screen1 screen)
    {
        var thread = new Thread(() =>
        {
            try
            {
                var form = new Form { FormBorderStyle = FormBorderStyle.None, StartPosition = FormStartPosition.Manual, ShowInTaskbar = false, Text = "Split-screen co-op background", BackColor = Color.Black };
                form.SetBounds(screen.X, screen.Y, screen.W, screen.H);
                form.TopMost = true;   // over the taskbar; the game's windows keep themselves above it
                var timer = new System.Windows.Forms.Timer { Interval = 200 };
                timer.Tick += (sender, e) => { if (m_close) form.Close(); };
                timer.Start();
                Application.Run(form);
            }
            catch (Exception) { }
        }) { IsBackground = true };
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
    }
    public void Close() { m_close = true; }
}
