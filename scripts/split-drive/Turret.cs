// Groups turret and turretonline: in a tank, an APC and the hovercraft one player drives and another has the turret
// (Code/SplitTurret.cpp), in splitscreen and with two launchers as two PCs. C# 5.
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public partial class Driver
{
    static readonly string[] TurretKinds = { "US_tank", "Asian_tank", "US_apc" };   // Asian_apc and US_hovercraft are in no chapter of the campaign
    static bool Splits(Thing vehicle) { return TurretKinds.Contains(vehicle.Class); }

    // One line "[SplitTest] TURRET": what the server or a window says about a vehicle, twice a second.
    class TurretGun { public string Class, Owner; public int Ammo, Shots; }
    class TurretNow
    {
        public string Aims, Drives;
        public double Yaw, Pitch, Hull, X, Y, LookYaw, LookPitch;
        public int Role;
        public readonly List<TurretGun> Guns = new List<TurretGun>();
        public string Who { get { return "turret " + Aims + ", wheel " + Drives; } }
        public bool Owned(string owner) { return Guns.Count > 0 && Guns.All(g => g.Owner == owner); }
    }
    static double Apart(double a, double b) { double d = Math.Abs(a - b) % 360; return d > 180 ? 360 - d : d; }
    TurretNow TurretOf(string file, Thing vehicle, string who)
    {
        var log = new Log(file);
        log.Mark();
        Match m = log.Wait(@"\[SplitTest\] TURRET id=" + vehicle.Id + @" class=\S+ aims=(\S+) drives=(\S+) yaw=(-?[\d.]+) pitch=(-?[\d.]+) hull=(-?[\d.]+) pos=(-?[\d.]+),(-?[\d.]+) role=(\d) look=(-?[\d.]+),(-?[\d.]+) guns=(.*?)\r?\n", 6);
        if (m == null) throw new Fail(who + " says nothing about the turret of " + vehicle.Class);
        var now = new TurretNow
        {
            Aims = m.Groups[1].Value, Drives = m.Groups[2].Value, Yaw = Number(m.Groups[3].Value), Pitch = Number(m.Groups[4].Value), Hull = Number(m.Groups[5].Value), X = Number(m.Groups[6].Value), Y = Number(m.Groups[7].Value),
            Role = int.Parse(m.Groups[8].Value), LookYaw = Number(m.Groups[9].Value), LookPitch = Number(m.Groups[10].Value)
        };
        foreach (string gun in m.Groups[11].Value.Split(new[] { ' ' }, StringSplitOptions.RemoveEmptyEntries))
        {
            string[] part = gun.Split(':');
            if (part.Length == 5) now.Guns.Add(new TurretGun { Class = part[0], Owner = part[1], Ammo = int.Parse(part[2]), Shots = int.Parse(part[4]) });
        }
        return now;
    }
    TurretNow TurretServer(Thing vehicle) { return TurretOf(Path.Combine(m_data, "Server", "CoopServer.log"), vehicle, "the server"); }
    // Up to test194 the server wrote its line only while two sat in the vehicle: null then, and the windows alone have to do.
    bool m_serverMute;
    TurretNow TurretServerAlone(Thing vehicle)
    {
        if (m_serverMute) return null;
        try { return TurretServer(vehicle); }
        catch (Fail) { m_serverMute = true; return null; }
    }
    string MuteNote { get { return m_serverMute ? "(only the windows: this build's server says nothing about a driver alone) " : ""; } }
    TurretNow TurretWindow(Thing vehicle, int player) { return TurretOf(m_player[player].FullName, vehicle, "player " + player + "'s window"); }

    // Does everybody say the same: who has the turret, who the wheel, whose guns they are, and (at rest) where it points?
    string TurretAgree(Thing vehicle, int aims, int drives, int owner, params int[] without)
    {
        string bad = "", a = aims == 0 ? "none" : "Player" + aims, d = drives == 0 ? "none" : "Player" + drives;
        TurretNow server = aims == 0 ? TurretServerAlone(vehicle) : TurretServer(vehicle);
        var all = new List<KeyValuePair<string, TurretNow>>();
        if (server != null) all.Add(new KeyValuePair<string, TurretNow>("the server", server));
        else if (owner > 0) server = TurretWindow(vehicle, owner);
        foreach (int p in All.Except(without)) if (aims != 0 || p == owner || !m_serverMute) all.Add(new KeyValuePair<string, TurretNow>("window " + p, TurretWindow(vehicle, p)));
        foreach (var one in all)
        {
            if (one.Value.Aims != a || one.Value.Drives != d) bad += one.Key + " says " + one.Value.Who + " instead of turret " + a + ", wheel " + d + "; ";
            if (owner > 0 && !one.Value.Owned("Player" + owner)) bad += one.Key + " gives the guns to " + string.Join(",", one.Value.Guns.Select(g => g.Owner)) + " instead of player " + owner + "; ";
            double off = Math.Max(Apart(one.Value.Yaw, server.Yaw), Apart(one.Value.Pitch, server.Pitch));
            if (off > 3) bad += one.Key + " has the turret " + Text(off) + " degrees off; ";
        }
        return bad;
    }

    class TurretTry { public double Turned, Looked; public int[] Shots; public string Text; }
    // Right stick to one side for 1.5 s, then the fire button for 2 s, and the second weapon's for 2 s. Counted in that player's own window.
    TurretTry TurretUse(Thing vehicle, int player, bool right, string picture)
    {
        TurretNow before = TurretWindow(vehicle, player), serverBefore = TurretServerAlone(vehicle);
        m_pads.RightStick(Slot(player), right ? 1 : -1, 0);
        Thread.Sleep(1500);
        m_pads.RightStick(Slot(player), 0, 0);
        Thread.Sleep(1200);
        TurretNow turned = TurretWindow(vehicle, player);
        m_pads.Trigger(Slot(player), true, true);
        Thread.Sleep(2000);
        string shot = picture == "" ? "" : ", picture " + Shot(picture);
        m_pads.Trigger(Slot(player), true, false);
        Thread.Sleep(600);
        m_pads.Set(Slot(player), Xbox360Button.RightShoulder, true);
        Thread.Sleep(2000);
        m_pads.Set(Slot(player), Xbox360Button.RightShoulder, false);
        Thread.Sleep(1200);
        TurretNow after = TurretWindow(vehicle, player), serverAfter = TurretServerAlone(vehicle);
        var tried = new TurretTry { Turned = Apart(before.Yaw, turned.Yaw), Looked = Apart(before.LookYaw - before.Hull, turned.LookYaw - turned.Hull), Shots = after.Guns.Select((g, i) => i < before.Guns.Count ? g.Shots - before.Guns[i].Shots : 0).ToArray() };
        tried.Text = "player " + player + ": turret turned " + Text(tried.Turned) + " degrees, look " + Text(tried.Looked) + ", shots " + string.Join(", ", after.Guns.Select((g, i) => g.Class + " " + tried.Shots[i])) +
            (serverBefore == null || serverAfter == null ? "" : ", the server saw " + string.Join(", ", serverAfter.Guns.Select((g, i) => i < serverBefore.Guns.Count ? g.Shots - serverBefore.Guns[i].Shots : 0))) + shot;
        return tried;
    }
    // Rockets may want a target first: their number is only told.
    bool TurretWorks(Thing vehicle, TurretTry tried) { return tried.Turned > 8 && tried.Shots.Length > 0 && tried.Shots[0] > 0 && (!vehicle.Class.EndsWith("tank") || tried.Shots.Length > 1 && tried.Shots[1] > 0); }
    void Empty(Thing vehicle, params int[] stay)
    {
        Spot[] now = Spots();
        foreach (int p in All) if (now[p].Vehicle != "none" && !(now[p].Vehicle == vehicle.Name && stay.Contains(p))) { Use(p); Thread.Sleep(2500); }
    }
    void Sit(Thing vehicle, int player, int seat)
    {
        string bad = Put(player, vehicle, seat);
        if (bad != "") throw new NotRun(bad);
        Thread.Sleep(2500);
    }

    bool m_turretLeft;   // leaving the game in the seat: once, it takes a minute
    void TurretChecks(string at, Thing vehicle)
    {
        string name = at + " " + vehicle.Class + ": ";
        Log whole = ServerNow();
        PlaceIt(vehicle);
        vehicle = Again(vehicle);
        int[] pads = PadsFirst.Where(p => !OnKeys(p)).ToArray();
        if (pads.Length < 2) throw new NotRun("needs two players with a controller");
        int one = pads[0], two = pads[1], wheel = vehicle.Wheel.Number;
        int second = vehicle.Seats.Where(s => !s.Driver && !s.Locked).Select(s => s.Number).First();
        Server("split_test beside 1 " + vehicle.Id + " 2 25");   // the third player watches from behind, out of the line of fire
        Action crew = () => { Ready(vehicle); Empty(vehicle, one, two); Sit(vehicle, one, wheel); Sit(vehicle, two, second); };

        Point(name + "alone the driver has both", () =>
        {
            Ready(vehicle);
            Empty(vehicle, one);
            // On test196 they were hundreds of metres away: a window does not keep a vehicle up to date that far off.
            Server("split_test beside " + two + " " + vehicle.Id + " 2 32");
            Sit(vehicle, one, wheel);
            TurretTry tried = TurretUse(vehicle, one, true, "");
            // Player 4 stands where the chapter began, 450 m away (test198): judged once they are here too.
            int[] far = All.Where(p => p != 1 && p != one && p != two).ToArray();
            string bad = TurretAgree(vehicle, 0, 0, one, far);
            Check(name + "alone the driver has both", TurretWorks(vehicle, tried) && bad == "", MuteNote + tried.Text + "; " + bad);
            if (far.Length == 0) return;
            string before = "";
            foreach (int p in far)
            {
                before += "player " + p + " from afar " + Text(Apart(TurretWindow(vehicle, p).Yaw, TurretWindow(vehicle, one).Yaw)) + " degrees off; ";
                Server("split_test beside " + p + " " + vehicle.Id + " 2 39");
            }
            Thread.Sleep(6000);
            bad = TurretAgree(vehicle, 0, 0, one);
            Check(name + "whoever comes near sees the turret right", bad == "", before + "then beside it: " + (bad == "" ? "right" : bad));
        });
        Point(name + "the driver only looks around", () =>
        {
            crew();
            string bad = TurretAgree(vehicle, two, one, two);
            TurretTry tried = TurretUse(vehicle, one, true, vehicle.Class + "-driver-looks");
            Check(name + "the driver only looks around", bad == "" && tried.Turned < 2 && tried.Looked > 20 && tried.Shots.All(s => s == 0), tried.Text + "; " + bad);
        });
        Point(name + "the second player has the turret", () =>
        {
            crew();
            TurretNow driver = TurretWindow(vehicle, one);
            TurretTry tried = TurretUse(vehicle, two, false, vehicle.Class + "-gunner-fires");
            Thread.Sleep(1500);
            TurretNow later = TurretWindow(vehicle, one);
            double pulled = Apart(driver.LookYaw - driver.Hull, later.LookYaw - later.Hull);
            string bad = TurretAgree(vehicle, two, one, two);
            Check(name + "the second player has the turret", bad == "" && TurretWorks(vehicle, tried) && pulled < 3, tried.Text + "; the driver's look was pulled along " + Text(pulled) + " degrees; " + bad);
        });
        // B changes the view: both of them from inside and from outside. For a person to look at.
        Point(name + "both views", () =>
        {
            crew();
            string first = Shot(vehicle.Class + "-view-a");
            foreach (int p in new[] { one, two }) m_pads.Tap(Slot(p), Xbox360Button.B, 150);
            Thread.Sleep(2500);
            Result(name + "both views", "LOOK", "pictures " + first + " and " + Shot(vehicle.Class + "-view-b"));
            foreach (int p in new[] { one, two }) m_pads.Tap(Slot(p), Xbox360Button.B, 150);
        });
        Point(name + "drives while the other aims", () =>
        {
            crew();
            TurretNow before = TurretWindow(vehicle, two);
            string windows;
            double way = 0;
            bool same = Same(name + "drives while the other aims", vehicle, () => { way = Ride(one, vehicle, true, 8); }, out windows);
            Thread.Sleep(1000);
            TurretNow after = TurretWindow(vehicle, two);
            double moved = Math.Max(Apart(before.Yaw, after.Yaw), Apart(before.Pitch, after.Pitch));
            string bad = TurretAgree(vehicle, two, one, two);
            Check(name + "drives while the other aims", way >= 10 && moved < 3 && same && bad == "", Text(way) + " m, the turret moved " + Text(moved) + " degrees on the hull; " + windows + "; " + bad);
        });
        Point(name + "they change places", () =>
        {
            crew();
            Sit(vehicle, one, second);
            string bad = TurretAgree(vehicle, one, two, one);
            TurretTry tried = TurretUse(vehicle, one, false, "");
            Check(name + "they change places", bad == "" && TurretWorks(vehicle, tried), tried.Text + "; " + bad);
        });
        Point(name + "nobody at the wheel", () =>
        {
            crew();
            Use(one);
            Thread.Sleep(4000);
            string bad = TurretAgree(vehicle, two, 0, two);
            TurretTry tried = TurretUse(vehicle, two, true, "");
            Check(name + "nobody at the wheel", bad == "" && TurretWorks(vehicle, tried), tried.Text + "; " + bad);
            string where;
            bool beside = Stands(two, vehicle, out where) == "";
            Check(name + "the last one gets out from behind the gun", beside, where);
        });
        Point(name + "the second player gets out", () =>
        {
            crew();
            string where, bad = Stands(two, vehicle, out where);
            if (bad != "") bad = "player " + two + " " + bad + "; ";
            Thread.Sleep(1000);
            bad += TurretAgree(vehicle, 0, 0, one);
            TurretTry tried = TurretUse(vehicle, one, false, "");
            Check(name + "the second player gets out", bad == "" && TurretWorks(vehicle, tried), MuteNote + "player " + two + " " + where + "; " + tried.Text + "; " + bad);
            bool beside = Stands(one, vehicle, out where) == "";
            Check(name + "then the driver gets out", beside, where);
        });
        Point(name + "the second player dies", () =>
        {
            crew();
            Server("split_test kill " + two);
            Thread.Sleep(5000);
            string bad = TurretAgree(vehicle, 0, 0, one);
            TurretTry tried = TurretUse(vehicle, one, true, "");
            Check(name + "the second player dies", bad == "" && TurretWorks(vehicle, tried), MuteNote + tried.Text + "; " + bad);
        });
        if (!m_turretLeft) Point(name + "the second player leaves the game", () =>
        {
            crew();
            m_turretLeft = true;
            Leave(two);
            Thread.Sleep(9000);
            string bad = "";
            TurretTry tried;
            try
            {
                TurretNow server = TurretServerAlone(vehicle), window = TurretWindow(vehicle, one);
                foreach (TurretNow now in new[] { server, window }) if (now != null && (now.Aims != "none" || !now.Owned("Player" + one))) bad += now.Who + "; ";
                tried = TurretUse(vehicle, one, false, "");
            }
            finally
            {
                // Whatever went wrong: without them everything after this would fail too (test192).
                m_player[two].Fresh(DateTime.UtcNow);
                m_pads.Tap(Slot(two), Xbox360Button.Start, 200);
                if (m_player[two].Wait(@"\[SplitTest\] HANDS (?!no player)(\w+)", 180) == null) Say("player " + two + " did not come back");
                Thread.Sleep(15000);
            }
            Check(name + "the second player leaves the game", bad == "" && TurretWorks(vehicle, tried), MuteNote + tried.Text + "; " + bad);
        });
        Empty(vehicle);
        // The server's safety net hides a cause that is still there.
        Match[] caught = whole.All(@"VEHICLE exit: [^\r\n]* is in or under [^\r\n]*");
        if (caught.Length > 0) Result(name + "caught by the safety net", "LOOK", caught.Length + "x in or under it and put beside it, first: " + caught[0].Value);
        Spot[] left = Spots();
        bool armed = All.Where(p => left[p].Alive).All(p => Holds(Hands(p)));
        Check(name + "weapon back in the hands", armed, string.Join(", ", All.Select(p => "player " + p + " " + Hands(p))));
    }
    void TurretTour(string group)
    {
        m_turretLeft = m_serverMute = false;
        var done = new HashSet<string>();
        var refused = new Dictionary<string, string>();
        EachLevel(group, level =>
        {
            string at = group + " " + level;
            Spot[] now = Spots();
            foreach (int p in All) if (now[p].Vehicle != "none") { Use(p); Thread.Sleep(2000); }
            foreach (Thing vehicle in Fresh(done, refused, level).Where(Splits).ToList())
            {
                Thing one = vehicle;
                NoScene();
                if (Point(at + " " + one.Class, () => TurretChecks(at, one))) done.Add(one.Class);
                else refused[one.Class] = level + ": see its line above";
            }
        }, () => TurretKinds.All(done.Contains));
        foreach (string kind in TurretKinds.Where(k => !done.Contains(k))) { string why; Result(group + " " + kind, "NOT RUN", refused.TryGetValue(kind, out why) ? why : "in none of the chapters that were looked at: " + string.Join(", ", ChosenLevels)); }
    }
    void TurretGroup() { Together("turret start", 3, () => TurretTour("turret")); }
    void TurretOnlineGroup() { TwoPcs("turretonline start", (a, b, c, guest) =>
    {
        SyncStart(a, b, guest, "Recovery");
        SetLink(Links[Connection]);
        Server("split_test safe 1");
        TurretTour("turret online " + m_link.Name);
    }); }
}
}
