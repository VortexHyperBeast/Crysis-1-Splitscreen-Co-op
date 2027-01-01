// Test driver for the split-screen build: logs, windows, keys, pictures. C# 5 (Add-Type of Windows PowerShell).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

namespace SplitDrive
{
public class Fail : Exception { public Fail(string text) : base(text) { } }
public class NotRun : Exception { public NotRun(string text) : base(text) { } }

// One log file. Reads from a mark on; a file that is older than "Since" counts as not there yet (left from an earlier game).
public class Log
{
    readonly string m_path;
    long m_mark;
    public DateTime Since = DateTime.MinValue;
    public Log(string path) { m_path = path; }
    public string Name { get { return Path.GetFileName(m_path); } }
    public string FullName { get { return m_path; } }

    string Read()
    {
        Beat.Touch();
        try
        {
            if (!File.Exists(m_path) || File.GetLastWriteTimeUtc(m_path) < Since) return "";
            using (var stream = new FileStream(m_path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
            {
                if (stream.Length < m_mark) m_mark = 0;   // a new file
                stream.Position = m_mark;
                using (var reader = new StreamReader(stream)) return reader.ReadToEnd();
            }
        }
        catch (IOException) { return ""; }
        catch (UnauthorizedAccessException) { return ""; }
    }
    // From here on.
    public void Mark()
    {
        try
        {
            if (!File.Exists(m_path) || File.GetLastWriteTimeUtc(m_path) < Since) { m_mark = 0; return; }
            using (var stream = new FileStream(m_path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)) m_mark = stream.Length;
        }
        catch (IOException) { }
    }
    // A new game: the file is written anew.
    public void Fresh(DateTime since) { Since = since; m_mark = 0; }
    public Match[] All(string pattern) { return Regex.Matches(Read(), pattern + "[^\r\n]*", RegexOptions.Multiline).Cast<Match>().ToArray(); }
    public Match First(string pattern) { return All(pattern).FirstOrDefault(); }
    public Match Last(string pattern) { return All(pattern).LastOrDefault(); }
    public Match Wait(string pattern, double seconds)
    {
        var watch = Stopwatch.StartNew();
        while (true)
        {
            Match match = First(pattern);
            if (match != null) return match;
            if (watch.Elapsed.TotalSeconds > seconds) return null;
            Thread.Sleep(100);
        }
    }
    public Match Need(string pattern, double seconds, string what)
    {
        Match match = Wait(pattern, seconds);
        if (match == null) throw new Fail(what + " (not in " + Name + " within " + seconds + " s: " + pattern + ")");
        return match;
    }
}

// The last time the driver did anything. A call into Windows that never comes back (test182: light stood still for 36 minutes) is
// seen from another thread, which says where the driver stands and ends the run (Driver.Watch).
public static class Beat
{
    static long s_at = Stopwatch.GetTimestamp();
    public static void Touch() { Interlocked.Exchange(ref s_at, Stopwatch.GetTimestamp()); }
    public static double Quiet { get { return (Stopwatch.GetTimestamp() - Interlocked.Read(ref s_at)) / (double)Stopwatch.Frequency; } }
}

public static class Win
{
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)] public struct Point { public int X, Y; }
    [StructLayout(LayoutKind.Sequential)] struct PadState { public uint Packet; public ushort Buttons; public byte Lt, Rt; public short Lx, Ly, Rx, Ry; }
    [DllImport("user32.dll")] static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
    [DllImport("user32.dll")] static extern int GetWindowThreadProcessId(IntPtr window, out int process);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] static extern IntPtr WindowFromPoint(Point point);
    [DllImport("user32.dll")] static extern IntPtr GetAncestor(IntPtr window, int what);
    [DllImport("user32.dll")] static extern int GetSystemMetrics(int index);
    [DllImport("user32.dll")] static extern void keybd_event(byte key, byte scan, uint flags, UIntPtr extra);
    [DllImport("xinput1_4.dll")] static extern int XInputGetState(int user, out PadState state);

    public static void RealPixels() { try { SetProcessDPIAware(); } catch (EntryPointNotFoundException) { } }
    public static int Width { get { return GetSystemMetrics(0); } }
    public static int Height { get { return GetSystemMetrics(1); } }
    public static bool PadOn(int slot) { PadState state; return XInputGetState(slot, out state) == 0; }
    public static int Buttons(int slot) { PadState state; return XInputGetState(slot, out state) == 0 ? state.Buttons : -1; }

    static string ProcessName(IntPtr window)
    {
        int id;
        GetWindowThreadProcessId(window, out id);
        try { return Process.GetProcessById(id).ProcessName; } catch (Exception) { return "?"; }
    }
    public static string Front() { IntPtr window = GetForegroundWindow(); return window == IntPtr.Zero ? "nothing" : ProcessName(window); }

    // A key by its place on the keyboard, only into the game's own window.
    public static bool Key(byte scan, int milliseconds)
    {
        if (!Front().Equals("CrysisSplitScreen", StringComparison.OrdinalIgnoreCase)) return false;
        keybd_event(0, scan, 0x0008, UIntPtr.Zero);
        Thread.Sleep(milliseconds);
        keybd_event(0, scan, 0x0008 | 0x0002, UIntPtr.Zero);
        return true;
    }
    // The arrow keys need extended = true.
    public static void Hold(byte scan, int milliseconds, bool extended)
    {
        uint flags = 0x0008u | (extended ? 0x0001u : 0u);
        keybd_event(0, scan, flags, UIntPtr.Zero);
        Thread.Sleep(milliseconds);
        keybd_event(0, scan, flags | 0x0002u, UIntPtr.Zero);
    }
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);
    public static int FrontProcess() { int id; GetWindowThreadProcessId(GetForegroundWindow(), out id); return id; }
    // Windows lets a program change the window in front only after a key press of its own.
    public static bool Bring(Process process)
    {
        for (int i = 0; i < 5 && FrontProcess() != process.Id; ++i)
        {
            process.Refresh();
            keybd_event(0x12, 0x38, 0, UIntPtr.Zero);
            keybd_event(0x12, 0x38, 2, UIntPtr.Zero);
            SetForegroundWindow(process.MainWindowHandle);
            Thread.Sleep(400);
        }
        return FrontProcess() == process.Id;
    }
    // The window of one player, by the arguments that the launcher gave it. Player numbers are unique over both launchers.
    public static Process Player(int player)
    {
        foreach (Process process in Process.GetProcessesByName("CrysisSplitScreen"))
            if (Regex.IsMatch(CommandLine(process), @"-split_player\s+" + player + @"\b")) return process;
        throw new Fail("player " + player + " has no window");
    }
    // Straight from Windows, "" = it does not say. Up to test185 this was asked through WMI, the only part of the driver that uses COM:
    // light ended twice with an access violation in combase.dll at its third start, and a question once took very long.
    public static string CommandLine(Process process)
    {
        IntPtr handle = OpenProcess(0x1000, false, process.Id);   // only to ask
        if (handle == IntPtr.Zero) return "";
        IntPtr text = IntPtr.Zero;
        try
        {
            int length = 0;
            NtQueryInformationProcess(handle, 60, IntPtr.Zero, 0, out length);   // 60 = the command line, a UNICODE_STRING with its text behind it
            if (length <= 0) return "";
            text = Marshal.AllocHGlobal(length);
            if (NtQueryInformationProcess(handle, 60, text, length, out length) != 0) return "";
            IntPtr letters = Marshal.ReadIntPtr(text, IntPtr.Size);
            return letters == IntPtr.Zero ? "" : Marshal.PtrToStringUni(letters, (ushort)Marshal.ReadInt16(text) / 2);
        }
        finally { Marshal.FreeHGlobal(text); CloseHandle(handle); }
    }
    [DllImport("kernel32.dll")] static extern IntPtr OpenProcess(int access, bool inherit, int process);
    [DllImport("kernel32.dll")] static extern bool CloseHandle(IntPtr handle);
    [DllImport("ntdll.dll")] static extern int NtQueryInformationProcess(IntPtr process, int what, IntPtr text, int length, out int needed);
    public static void Shift(bool down) { keybd_event(0x10, 0x2A, down ? 0u : 2u, UIntPtr.Zero); }

    // What lies on top at the middle of a view: "" = a game window of just this place and size.
    public static string OnTop(Rectangle view)
    {
        Point middle = new Point { X = view.X + view.Width / 2, Y = view.Y + view.Height / 2 };
        IntPtr window = GetAncestor(WindowFromPoint(middle), 2);
        Rect rect;
        GetWindowRect(window, out rect);
        string name = ProcessName(window);
        if (!name.Equals("CrysisSplitScreen", StringComparison.OrdinalIgnoreCase)) return name;
        bool same = Math.Abs(rect.Left - view.X) <= 2 && Math.Abs(rect.Top - view.Y) <= 2 && Math.Abs(rect.Right - view.Right) <= 2 && Math.Abs(rect.Bottom - view.Bottom) <= 2;
        return same ? "" : "another player's window (" + rect.Left + "," + rect.Top + " to " + rect.Right + "," + rect.Bottom + ")";
    }
}

// The screen at one moment.
public class Picture : IDisposable
{
    readonly Bitmap m_picture;
    public Picture(int width, int height)
    {
        m_picture = new Bitmap(width, height, PixelFormat.Format32bppArgb);
        using (Graphics graphics = Graphics.FromImage(m_picture)) graphics.CopyFromScreen(0, 0, 0, 0, m_picture.Size);
    }
    public Picture(Bitmap picture) { m_picture = picture; }
    // Mean brightness (0-255) and its spread in a part of a view; the part in shares of the view.
    public void Light(Rectangle view, double x0, double y0, double x1, double y1, out double mean, out double spread)
    {
        double sum = 0, squares = 0;
        int count = 0;
        for (int i = 0; i < 40; ++i)
            for (int j = 0; j < 40; ++j)
            {
                int x = view.X + (int)(view.Width * (x0 + (x1 - x0) * (i + 0.5) / 40)), y = view.Y + (int)(view.Height * (y0 + (y1 - y0) * (j + 0.5) / 40));
                if (x < 0 || y < 0 || x >= m_picture.Width || y >= m_picture.Height) continue;
                Color c = m_picture.GetPixel(x, y);
                double light = 0.3 * c.R + 0.59 * c.G + 0.11 * c.B;
                sum += light; squares += light * light; ++count;
            }
        mean = count == 0 ? 0 : sum / count;
        spread = count == 0 ? 0 : Math.Sqrt(Math.Max(0, squares / count - mean * mean));
    }
    public string Save(string file, bool whole = false)
    {
        if (whole) { m_picture.Save(file, ImageFormat.Jpeg); return Path.GetFileName(file); }
        // Half size is enough to look at.
        using (var small = new Bitmap(m_picture, m_picture.Width / 2, m_picture.Height / 2)) small.Save(file, ImageFormat.Jpeg);
        return Path.GetFileName(file);
    }
    public void Dispose() { m_picture.Dispose(); }
}

// Where things stand on the setup screen, in its 800x600 layout: Code/SplitMenu.cpp (RowRect, PlayerRect) and SplitArt.h (ArrowMiddle).
public static class Setup
{
    public static double Square(double width, double height) { return height * 800 / (width * 600); }
    public static PointF Player(int players, int player, bool sideBySide)   // player from 0
    {
        const float x = 368, y = 92, w = 394, h = 234;
        if (players == 1) return new PointF(x + w / 2, y + h / 2);
        if (players == 2) return sideBySide ? new PointF(x + w * (0.25f + 0.5f * player), y + h / 2) : new PointF(x + w / 2, y + h * (0.25f + 0.5f * player));
        if (players == 3 && player == 0) return new PointF(x + w / 2, y + h * 0.25f);
        int quarter = players == 3 ? player + 1 : player;
        return new PointF(x + w * (0.25f + 0.5f * (quarter % 2)), y + h * (0.25f + 0.5f * (quarter / 2)));
    }
    public static PointF Tray(int pad) { return new PointF(360 + (410 - 398) * 0.5f + pad * 102 + 46, 371); }
    // The middle of the "<" or ">" of a row that shows this value.
    public static PointF Arrow(int row, string value, bool right, double square)
    {
        double letter = 19 * 0.5 * Math.Min(square, 1);
        int index = right ? 3 + value.Length + 2 : 0;
        return new PointF((float)(42 + (index + 0.5) * letter), 84 + row * 34.5f);   // kRowY, kRowH, kRowStep in SplitMenu.cpp
    }
    // Nothing to press here: below the rows and the pads, above START GAME.
    public static bool Empty(double x, double y) { return y > 404 && y < 490; }
}
}
