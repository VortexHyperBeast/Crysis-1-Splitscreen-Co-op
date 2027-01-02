// Groups vehlist, vehicles and vehdeath: every kind of vehicle of the campaign with four players in splitscreen (player 1 on the
// keyboard, 2 to 4 on this driver's pads). Uses the commands of Code/SplitTestVehicles.inc; without them only vehlist works. C# 5.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public partial class Driver
{
    // From split-drive.ps1: only these levels (all if empty), and how many play.
    public string[] Levels = new string[0];
    public string[] Kinds = new string[0];   // only these classes of vehicles
    public int Count = 4;

    class SeatOf { public int Number; public bool Driver, Gunner, Locked; public string Weapons, Label, Passenger; }
    class Thing
    {
        public string Id, Class, Kind, Name;
        public bool Placed, Hidden, Wreck, Attached;
        public double X, Y, Z;
        public readonly List<SeatOf> Seats = new List<SeatOf>();
        public bool Empty { get { return Seats.All(s => s.Passenger == "none"); } }
        public SeatOf Wheel { get { return Seats.FirstOrDefault(s => s.Driver); } }
        public string SyncName { get { return Name.Replace(' ', '_') + "#"; } }
        public override string ToString() { return Class + " \"" + Name + "\" (" + Kind + ", " + Seats.Count + " seats" + (Hidden ? ", hidden" : "") + ")"; }
    }
    class Gun { public string Id, Class, Name, Owner; public bool Hidden, Attached; }
    static readonly string[] AllLevels = { "village", "rescue", "harbor", "tank", "mine", "core", "ice", "sphere", "ascension", "fleet" };
    string[] ChosenLevels { get { return Levels.Length > 0 ? AllLevels.Where(l => Levels.Contains(l, StringComparer.OrdinalIgnoreCase)).ToArray() : AllLevels; } }

    // ---- What there is

    List<Gun> m_guns = new List<Gun>();
    List<Thing> Vehicles()
    {
        Log log = ServerNow();
        Server("split_test vehicles");
        Match end = log.Wait(@"\[SplitTest\] (vehicles=\d+ mounts=\d+|unknown: )", 15);
        if (end == null || end.Groups[1].Value.StartsWith("unknown")) throw new NotRun("this build has no \"split_test vehicles\"");
        var all = new List<Thing>();
        foreach (Match m in log.All(@"\[SplitTest\] VEHICLE id=(\d+) class=(\S+) type=(\S+) placed=(\d) hidden=(\d) destroyed=(\d) attached=(\d) seats=\d+ pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) name=([^\r\n]*)"))
            all.Add(new Thing { X = Number(m.Groups[8].Value), Y = Number(m.Groups[9].Value), Z = Number(m.Groups[10].Value), Id = m.Groups[1].Value, Class = m.Groups[2].Value, Kind = m.Groups[3].Value, Placed = m.Groups[4].Value == "1", Hidden = m.Groups[5].Value == "1", Wreck = m.Groups[6].Value == "1", Attached = m.Groups[7].Value == "1", Name = m.Groups[11].Value.Trim() });
        foreach (Match m in log.All(@"\[SplitTest\] VSEAT id=(\d+) seat=(\d+) driver=(\d) gunner=(\d) locked=(\d) weapons=(\S+) label=(.*?) passenger=([^\r\n]*)"))
        {
            Thing owner = all.FirstOrDefault(v => v.Id == m.Groups[1].Value);
            if (owner != null) owner.Seats.Add(new SeatOf { Number = int.Parse(m.Groups[2].Value), Driver = m.Groups[3].Value == "1", Gunner = m.Groups[4].Value == "1", Locked = m.Groups[5].Value == "1", Weapons = m.Groups[6].Value, Label = m.Groups[7].Value, Passenger = m.Groups[8].Value.Trim() });
        }
        m_guns = log.All(@"\[SplitTest\] MOUNT id=(\d+) class=(\S+) hidden=(\d) attached=(\d) pos=\S+ owner=(.*?) name=([^\r\n]*)")
            .Select(m => new Gun { Id = m.Groups[1].Value, Class = m.Groups[2].Value, Hidden = m.Groups[3].Value == "1", Attached = m.Groups[4].Value == "1", Owner = m.Groups[5].Value, Name = m.Groups[6].Value.Trim() }).ToList();
        return all;
    }
    Thing Again(Thing vehicle) { Thing now = Vehicles().FirstOrDefault(v => v.Id == vehicle.Id); if (now == null) throw new Fail(vehicle + " is no longer in the level"); return now; }

    // ---- The game: <players> in splitscreen, all of them writing down what they have

    string m_more = "";   // further options for the launcher
    void Together(string point, int players, Action test)
    {
        Point(point, () =>
        {
            bool keys = players > 1;
            int pads = keys ? players - 1 : 1;
            if (m_pads.Most < pads) throw new NotRun("needs " + pads + " free controller places");
            m_pads.Connect(pads);
            m_online = keys;   // player 1 on the keyboard; alone they have a pad
            try
            {
                m_syncServer = new SyncFile("server", Path.Combine(m_data, "Server", "sync.txt"));
                m_syncWindow = Enumerable.Range(1, players).Select(p => new SyncFile("window " + p, Path.Combine(m_data, "Player" + p, "sync.txt"))).ToArray();
                m_syncServer.Delete();
                foreach (SyncFile file in m_syncWindow) file.Delete();
                m_scenes.Clear();
                m_link = new Link { Name = "splitscreen" };
                Play(players, "Horizontal", keys ? 1 : 0, (keys ? "x," : "") + m_pads.List(pads), m_more);
                SkipByAll();
                Settle();
                Server("split_test sync 28800\r\nsplit_test safe 1");   // enemies are not what is tested here; older builds don't know "safe"
                Thread.Sleep(6000);
                if (m_syncServer.Newest() == null || m_syncWindow.Any(w => w.Newest() == null)) throw new NotRun("not everybody writes sync.txt");
                test();
            }
            finally { CloseGame(); m_online = false; m_pads.ConnectAll(); }
        });
    }
    // Through the chosen levels; one that fails to load ends it.
    void EachLevel(string group, Action<string> test) { EachLevel(group, test, () => false); }
    void EachLevel(string group, Action<string> test, Func<bool> enough)   // enough: the next chapters are not needed
    {
        string level = m_syncServer.Newest().Level;
        foreach (string next in ChosenLevels)
        {
            if (enough()) return;
            // The game starts in village.
            if (!(next == "village" && level.IndexOf("village", StringComparison.OrdinalIgnoreCase) >= 0))
            {
                Server("split_test next " + next);
                var watch = Stopwatch.StartNew();
                while (true)
                {
                    SyncFrame server = m_syncServer.Newest();
                    var windows = m_syncWindow.Select(w => w.Newest()).ToArray();
                    if (server != null && server.Level != level && Sync.Now - server.At < 3000 && windows.All(w => w != null && w.Level == server.Level && Sync.Now - w.At < 3000)) { level = server.Level; break; }
                    if (watch.Elapsed.TotalSeconds > 420) throw new Fail(group + ": " + next + " is not loaded everywhere after 7 minutes: server " + (server == null ? "?" : server.Level) + ", windows " + string.Join(",", windows.Select(w => w == null ? "?" : w.Level)));
                    Thread.Sleep(1000);
                }
                Thread.Sleep(8000);
                m_scenes.Clear();
            }
            NoScene();
            string now = next;
            Point(group + " " + now, () => test(now));
        }
    }

    // ---- Players and seats

    class Spot : Place { public bool Alive { get { return Health > 0; } } }
    Spot[] Spots()
    {
        Log log = ServerNow();
        Server("split_test status");
        var spots = new Spot[5];
        for (int p = 1; p <= m_players; ++p)
        {
            Match line = log.Need(@"\[SplitTest\] player Player" + p + @" channel=\d+ health=(-?\d+) .*?pos=(-?[\d.]+),(-?[\d.]+),(-?[\d.]+) fromRespawn=\S+ vehicle=(.*?)(?: seat=(\d+) driver=\d seats=[^\r\n]*)?\r?$", 12, "the server does not list player " + p);
            spots[p] = new Spot { Health = int.Parse(line.Groups[1].Value), X = Number(line.Groups[2].Value), Y = Number(line.Groups[3].Value), Z = Number(line.Groups[4].Value), Vehicle = line.Groups[5].Value.Trim(), Seat = line.Groups[6].Success ? int.Parse(line.Groups[6].Value) : 0 };
        }
        return spots;
    }
    IEnumerable<int> All { get { return Enumerable.Range(1, m_players); } }
    // The pads first: they are the ones the guns are tried with.
    int[] PadsFirst { get { return All.OrderBy(p => m_online && p == 1).ToArray(); } }
    bool OnKeys(int player) { return m_online && player == 1; }
    void Use(int player) { if (OnKeys(player)) KeyOne(0x21, 200, false); else m_pads.Tap(Slot(player), Xbox360Button.X, 200); }
    void Go(int player, bool forward, int milliseconds)
    {
        if (OnKeys(player)) { KeyOne(forward ? (byte)0x11 : (byte)0x1F, milliseconds, false); return; }
        m_pads.LeftStick(Slot(player), 0, forward ? 1 : -1);
        Thread.Sleep(milliseconds);
        m_pads.LeftStick(Slot(player), 0, 0);
    }
    // What killed or hurt a player since the mark, from the server's log. "" = no hit.
    static string Why(Log log, int player)
    {
        Match[] hits = log.All(@"\[SplitTest\] hit player=Player" + player + @" shooter=(\S+) type=(\S*) damage=(\S+) protection=\S+ health=(-?\d+)\S*?->(-?\d+)");
        return string.Join(", ", hits.GroupBy(h => (h.Groups[2].Value == "" ? "no type" : h.Groups[2].Value) + " by " + (h.Groups[1].Value == "Player" + player ? "itself" : h.Groups[1].Value)).Select(g => g.Count() + "x " + g.Key + " (" + g.First().Groups[4].Value + " -> " + g.Last().Groups[5].Value + ")"));
    }
    // "punish" = ForbiddenArea.lua, the mission's edge. With "split_test edge" its lists go into edge.txt; the answer is the short form.
    string Edge(int player)
    {
        Log log = ServerNow();
        Server("split_test edge " + player);
        Match end = log.Wait(@"\[SplitTest\] EDGE areas=(\d+) .*? forbidden=(\d)", 6);
        if (end == null) return "this build cannot say where the edge is";
        File.AppendAllLines(Path.Combine(m_out, "edge.txt"), new[] { "", DateTime.Now.ToString("HH:mm:ss") + " player " + player }.Concat(log.All(@"\[SplitTest\] EDGE ").Select(m => m.Value)));
        return (end.Groups[2].Value == "1" ? "the spot IS outside the mission" : "the spot is INSIDE the mission by our own check") + ", " + end.Groups[1].Value + " areas in edge.txt";
    }
    // Before a step: everybody lives, and nobody is being hurt. One death must not spoil what comes after it.
    void Ready(Thing vehicle)
    {
        Log log = ServerNow();
        bool good;
        string back = BackAgain(All.ToArray(), 60, out good);
        if (!good) throw new NotRun("a player stays dead: " + back);
        Spot[] now = Spots();
        foreach (int p in All.Where(p => now[p].Health < 60)) { Thread.Sleep(3000); string why = Why(log, p); if (why.Contains("punish")) throw new NotRun("player " + p + " is being hurt here: " + why + "; " + Edge(p)); }
        if (vehicle != null && Again(vehicle).Wreck) throw new NotRun("the vehicle is a wreck by now");
    }
    // On foot beside it, X. First where the seat is, then side by side until they are in. False = nowhere.
    bool GetIn(int player, Thing vehicle, int seat, out string how)
    {
        how = "";
        m_player[player].Mark();
        foreach (int side in new[] { 4, 0, 1, 2, 3 })
        {
            Server("split_test beside " + player + " " + vehicle.Id + " " + side + " 0.9 " + seat);
            Thread.Sleep(3500);
            Use(player);
            Thread.Sleep(2500);
            Spot at = Spots()[player];
            if (at.Vehicle == vehicle.Name) { how = "player " + player + " on seat " + at.Seat + (side == 4 ? "" : " (only from side " + side + ")"); return true; }
            if (at.Vehicle != "none") { how = "player " + player + " got into " + at.Vehicle + " instead"; return false; }
        }
        // The window's own words: what the game offered at the last press, whether the vehicle was looked at, whether it asked the server.
        how = "player " + player + " does NOT get in from any side (" + Line(m_player[player].Last(@"VEHICLE use on foot "), "its window saw no press beside a vehicle") + ")";
        return false;
    }
    // player -> seat, all at once. "" = everybody sits there.
    string Seat(Thing vehicle, Dictionary<int, int> wishes)
    {
        Log log = ServerNow();
        Server(string.Join("\r\n", wishes.Select(w => "split_test seat " + w.Key + " " + vehicle.Id + " " + w.Value)));
        string bad = "";
        foreach (var wish in wishes)
        {
            Match answer = log.Wait(@"\[SplitTest\] SEAT Player" + wish.Key + @" vehicle=\d+ seat=" + wish.Value + @" ok=(\d) ([^\r\n]*)", 12);
            if (answer == null) bad += "player " + wish.Key + ", seat " + wish.Value + ": no answer; ";
            else if (answer.Groups[1].Value != "1") bad += "player " + wish.Key + ", seat " + wish.Value + ": " + answer.Groups[2].Value + "; ";
        }
        return bad;
    }
    // One player to one seat; whoever sits there changes places with them.
    string Put(int player, Thing vehicle, int seat)
    {
        Spot[] now = Spots();
        if (now[player].Vehicle == vehicle.Name && now[player].Seat == seat) return "";
        var wishes = new Dictionary<int, int> { { player, seat } };
        foreach (int other in All)
            if (other != player && now[other].Vehicle == vehicle.Name && now[other].Seat == seat)
            {
                int free = now[player].Vehicle == vehicle.Name ? now[player].Seat : vehicle.Seats.Where(s => !s.Locked && !All.Any(p => now[p].Vehicle == vehicle.Name && now[p].Seat == s.Number)).Select(s => s.Number).FirstOrDefault();
                // The only seat: whoever has it gets out and stays out.
                if (free == 0) { Use(other); Thread.Sleep(3000); if (Spots()[other].Vehicle == vehicle.Name) return "seat " + seat + " is taken, no other is free and player " + other + " does not get out; "; continue; }
                wishes[other] = free;
            }
        return Seat(vehicle, wishes);
    }
    // Everything else in the level goes into the file only; the players and this vehicle decide.
    bool Same(string name, Thing vehicle, Action action, out string text)
    {
        m_syncServer.Mark();
        foreach (SyncFile file in m_syncWindow) file.Mark();
        long from = Sync.Now;
        action();
        Thread.Sleep(4000);
        SyncReport report = Sync.Compare(m_syncServer.Read(), m_syncWindow.Select(w => new KeyValuePair<string, List<SyncFrame>>(w.Name, w.Read())), m_link.Delay + m_link.Jitter, from, Sync.Now);
        string file_ = "sync-" + (++m_syncCount).ToString("00") + ".txt";
        File.WriteAllLines(Path.Combine(m_out, file_), new[] { name + ", " + m_link.Name }.Concat(report.Numbers).Concat(report.Differences.OrderByDescending(d => d.Seconds).Select(SyncReport.Line)));
        if (report.Compared == 0) throw new NotRun("nothing to compare (a scene, or no window wrote)");
        var ours = report.Differences.Where(d => d.Key.StartsWith("Player") || (vehicle != null && d.Key.StartsWith(vehicle.SyncName))).OrderByDescending(d => d.Seconds).ToList();
        text = ours.Count == 0 ? "all windows agree" : ours.Count + " differences between the windows: " + string.Join("; ", ours.Take(3).Select(SyncReport.Line)) + "; all in " + file_;
        return ours.Count == 0;
    }

    // ---- One gun: the pad's right stick and RT for 3 s, then the same straight to the vehicle (split_test gun)

    void TryGun(string name, int player)
    {
        var own = new Log(m_player[player].FullName);
        own.Mark();
        Server("split_test gun " + player);
        Thread.Sleep(15000);
        Match[] lines = own.All(@"\[SplitTest\] GUN t=(-?[\d.]+) seat=(\d+)\S* driver=\d gunner=\d weapon=(\S+) part=.*? yaw=(-?[\d.]+) pitch=\S+ shots=(\d+) firing=\d canfire=(\d) ammo=(-?\d+) lowered=(\d) current=(\d)");
        Match[] used = lines.Where(l => l.Groups[9].Value == "1").ToArray();
        if (used.Length == 0) { Result(name, lines.Length == 0 ? "FAIL" : "LOOK", lines.Length == 0 ? "the player's own window knows no weapon here: " + Line(own.Last(@"\[SplitTest\] GUN"), "no line at all") : "none of its weapons is the current one: " + lines.Last().Value); return; }
        Func<double, double, Match[]> between = (from, to) => used.Where(l => Number(l.Groups[1].Value) >= from && Number(l.Groups[1].Value) < to).ToArray();
        Func<Match[], int> shots = some => some.Length == 0 ? 0 : some.Max(l => int.Parse(l.Groups[5].Value));
        Func<Match[], double> turn = some => some.Length == 0 ? 0 : some.Max(l => Number(l.Groups[4].Value)) - some.Min(l => Number(l.Groups[4].Value));
        // From 6.5 s and 10.7 s on a silent gun is pressed by itself, past the vehicle: those shots don't count.
        int byPad = shots(between(0, 5)), all = own.Last("GUN silent: " + used[0].Groups[3].Value + " ") != null ? shots(between(0, 6.5)) : shots(between(0, 9));
        string text = "player " + player + ", " + used[0].Groups[3].Value + ": " + byPad + " shots by RT, " + (all - byPad) + " straight to the vehicle, the gun turned " + Text(turn(between(0, 5))) + " degrees by the stick, ammunition " + used[0].Groups[7].Value + " -> " + used.Last().Groups[7].Value;
        if (all == 0) text += "; " + Line(own.Last(@"GUN silent: [^\r\n]*"), "") + " " + Line(own.Last(@"GUN pressed the weapon itself: [^\r\n]*"), "");
        if (used.Any(l => l.Groups[8].Value == "1")) text += "; lowered (aimed at a teammate) in " + used.Count(l => l.Groups[8].Value == "1") + " of " + used.Length + " lines";
        // The button of SECOND WEAPON (RB unless the player moved it), 9 to 11 s. Missiles may want a target first: for a person to look at.
        foreach (var second in lines.Where(l => l.Groups[9].Value != "1" && Number(l.Groups[1].Value) < 10.7).GroupBy(l => l.Groups[3].Value))
            Result(name + ", second weapon " + second.Key, shots(second.ToArray()) > 0 ? "PASS" : "LOOK", shots(second.ToArray()) + " shots, its button held for 2 s; ammunition " + second.First().Groups[7].Value + " -> " + second.Last().Groups[7].Value + ", can fire: " + second.Last().Groups[6].Value + (shots(second.ToArray()) > 0 ? "" : "; " + Line(own.Last("GUN silent: " + second.Key + " [^\\r\\n]*"), "") + " " + Line(own.Last("GUN pressed the weapon itself: " + second.Key + " [^\\r\\n]*"), "")));
        if (byPad > 0) Result(name, "PASS", text);
        else if (used.All(l => l.Groups[6].Value == "0")) Result(name, "LOOK", text + "; it says all the time that it cannot fire");
        else Result(name, "FAIL", text);
    }

    // ---- vehlist

    // For builds without the command. No semicolons: the console might cut the line there.
    const string LuaList = "#for i,e in pairs(System.GetEntities()) do if e.vehicle and e.Seats then local n=0 local p=e:GetWorldPos() for j,s in pairs(e.Seats) do n=n+1 end local k=\"?\" " +
        "if e.vehicle.GetMovementType then k=tostring(e.vehicle:GetMovementType()) end System.LogAlways(string.format(\"[SplitTest] LUAVEHICLE class=%s type=%s hidden=%s seats=%d pos=%.1f,%.1f,%.1f name=%s\"," +
        "tostring(e.class),k,tostring(e:IsHidden()),n,p.x,p.y,p.z,e:GetName())) end end System.LogAlways(\"[SplitTest] luavehicles done\")";
    void VehicleListGroup() { Together("vehlist start", Math.Min(Count, 2), () =>
    {
        string file = Path.Combine(m_out, "vehicles.txt");
        var kinds = new SortedDictionary<string, string>();
        EachLevel("vehlist", level =>
        {
            var text = new List<string> { "", "== " + level + " (" + m_syncServer.Newest().Level + ")" };
            string sum;
            try
            {
                List<Thing> all = Vehicles();
                foreach (Thing v in all.OrderBy(v => v.Class).ThenBy(v => v.Name))
                {
                    text.Add(v + (v.Wreck ? " WRECK" : "") + (v.Attached ? " attached" : "") + (v.Placed ? "" : " spawned"));
                    foreach (SeatOf s in v.Seats) text.Add("    seat " + s.Number + " " + s.Label + (s.Driver ? " DRIVER" : "") + (s.Gunner ? " GUNNER" : "") + (s.Locked ? " locked" : "") + ", weapons " + s.Weapons + (s.Passenger == "none" ? "" : ", in it: " + s.Passenger));
                    string where;
                    kinds[v.Class] = (kinds.TryGetValue(v.Class, out where) ? where + (where.EndsWith(level) ? "" : " " + level) : v.Kind + ", " + v.Seats.Count + " seats, " + v.Seats.Count(s => s.Weapons != "none") + " with weapons: " + level);
                }
                foreach (Gun g in m_guns.OrderBy(g => g.Class)) text.Add("fixed gun " + g.Class + " \"" + g.Name + "\"" + (g.Hidden ? " hidden" : "") + (g.Attached ? " attached" : "") + (g.Owner == "none" ? "" : ", at it: " + g.Owner));
                sum = all.Count + " vehicles of " + all.Select(v => v.Class).Distinct().Count() + " kinds, " + m_guns.Count + " fixed guns";
            }
            catch (NotRun)
            {
                Log log = ServerNow();
                Server(LuaList);
                if (log.Wait(@"\[SplitTest\] luavehicles done", 15) == null) throw new NotRun("neither \"split_test vehicles\" nor the script list answers: " + Line(log.Last("rror"), "no error in the log"));
                Match[] found = log.All(@"\[SplitTest\] LUAVEHICLE class=(\S+) type=(\S+) hidden=\S+ seats=(\d+)");
                foreach (Match m in found) { text.Add(m.Value); string where; kinds[m.Groups[1].Value] = (kinds.TryGetValue(m.Groups[1].Value, out where) ? where + (where.EndsWith(level) ? "" : " " + level) : m.Groups[2].Value + ", " + m.Groups[3].Value + " seats: " + level); }
                sum = found.Length + " vehicles by script (no seats in detail, no fixed guns: older build)";
            }
            File.AppendAllLines(file, text);
            Result("vehlist " + level, "PASS", sum);
        });
        File.AppendAllLines(file, new[] { "", "== every kind" }.Concat(kinds.Select(k => k.Key + ": " + k.Value)));
        foreach (var kind in kinds) Say("KIND " + kind.Key + ": " + kind.Value);
        Result("vehlist", "PASS", kinds.Count + " kinds; all in vehicles.txt");
    }); }

    // ---- vehicles

    static bool Usable(Thing v) { return v.Placed && !v.Wreck && !v.Attached && v.Empty && v.Seats.Count > 0 && v.Seats.Any(s => !s.Locked); }
    // The best one of every kind that has not had its turn. What cannot be used is kept with the reason until another level has a better one.
    IEnumerable<Thing> Fresh(HashSet<string> done, Dictionary<string, string> refused, string level)
    {
        foreach (var kind in Vehicles().Where(v => !done.Contains(v.Class)).GroupBy(v => v.Class).ToList())
        {
            Thing best = kind.Where(Usable).OrderBy(v => v.Name.StartsWith("Background_")).ThenBy(v => v.Hidden).ThenBy(v => v.Seats.Count(s => s.Locked)).FirstOrDefault();
            if (best != null) { yield return best; continue; }
            Thing one = kind.First();
            refused[one.Class] = level + ": " + (kind.All(v => v.Wreck) ? "only wrecks" : kind.All(v => !v.Empty) ? "somebody sits in all of them" : kind.All(v => v.Seats.Count == 0) ? "no seats" : kind.All(v => v.Seats.All(s => s.Locked)) ? "all seats locked" : "attached, spawned by the story or taken");
        }
    }
    string PlaceIt(Thing vehicle) { return PlaceIt(vehicle, false); }
    string PlaceIt(Thing vehicle, bool spot)   // spot: it is not going to be driven
    {
        Log log = ServerNow();
        Server("split_test place " + vehicle.Id + (spot ? " spot" : ""));
        Match placed = log.Wait(@"\[SplitTest\] place: (ok|no)[^\r\n]*", 40);
        if (placed == null || placed.Groups[1].Value != "ok") throw new NotRun(vehicle + ": " + Line(placed, "no answer to \"place\""));
        Thread.Sleep(5000);
        return placed.Value;
    }
    void AllOut(string name, Thing vehicle)
    {
        Point(name, () =>
        {
            string text = "";
            bool good = true;
            Spot[] before = Spots();
            int[] inside = All.Where(p => before[p].Vehicle == vehicle.Name).ToArray();
            if (inside.Length == 0) throw new NotRun("nobody is in it");
            foreach (int p in inside)
            {
                string where, bad = Stands(p, vehicle, out where);
                good = good && bad == "";
                text += "player " + p + " (seat " + before[p].Seat + ") " + where + "; ";
            }
            Check(name, good, text);
        });
        // Nobody stays behind in it for the next check.
        Spot[] left = Spots();
        foreach (int p in All) if (left[p].Vehicle == vehicle.Name) { Say("player " + p + " is still in it: X once more"); Use(p); Thread.Sleep(2000); }
    }
    // X, and where are they then? "" = beside it on the ground, or in the water.
    string Stands(int p, Thing vehicle, out string where)
    {
        Log getsOut = ServerNow();
        Use(p);
        Thread.Sleep(3000);
        Log log = ServerNow();
        Server("split_test stands " + p + " " + vehicle.Id);
        Match at = log.Need(@"\[SplitTest\] STANDS Player" + p + @" health=(-?\d+) invehicle=(\d) inside=(\d) away=(-?[\d.]+) above=(-?[\d.]+) overterrain=(-?[\d.]+) underwater=(-?[\d.]+)(?: touches=(\d))?", 10, "no answer to \"stands\"");
        string bad = at.Groups[2].Value == "1" ? "X did NOT let them out" : int.Parse(at.Groups[1].Value) <= 0 ? "DIED" : (at.Groups[8].Success ? at.Groups[8].Value : at.Groups[3].Value) == "1" ? "stands IN or UNDER it" + (at.Groups[8].Success ? "" : " (by its box, which holds rotors, wings and masts: this build cannot say more exactly)") :
            Number(at.Groups[6].Value) < -1 && Number(at.Groups[5].Value) > 3 ? "is UNDER the ground" : Number(at.Groups[5].Value) > 2 && Number(at.Groups[7].Value) < 0.2 ? "hangs " + at.Groups[5].Value + " m above the floor" : "";
        // On the deck of a boat is a place to stand; on the roof of anything else it is not.
        if (bad == "" && at.Groups[8].Value == "2" && vehicle.Kind != "sea") bad = "stands ON it";
        // The server's safety net (UpdateGotOut) must not hide why it was needed.
        Match net = getsOut.First(@"VEHICLE exit: Player" + p + @" is in or under [^\r\n]*");
        if (bad == "" && net != null) bad = "was IN or UNDER it, only the safety net put them beside it (" + net.Value + ")";
        where = (bad == "" && at.Groups[8].Value == "2" ? "on its deck" : bad == "" ? "fine, " + at.Groups[4].Value + " m from it" + (Number(at.Groups[7].Value) > 0.2 ? ", swims" : "") : bad);
        return bad;
    }
    static double Moved(Thing a, Thing b) { return Math.Sqrt((a.X - b.X) * (a.X - b.X) + (a.Y - b.Y) * (a.Y - b.Y)); }
    // Until the vehicle is 50 m away or the time is over: only the first 100 m are known to be free and inside the mission.
    // Measured at the vehicle: a driver who dies comes back somewhere else.
    double Ride(int driver, Thing vehicle, bool forward, double seconds)
    {
        if (vehicle.Kind == "air") return Fly(driver, vehicle, forward, seconds);
        double way = 0;
        var watch = Stopwatch.StartNew();
        while (watch.Elapsed.TotalSeconds < seconds && way < 50) { Go(driver, forward, 1500); way = Math.Max(way, Moved(vehicle, Again(vehicle))); }
        if (way >= 20) Go(driver, !forward, 1200);
        return way;
    }
    // Up first, then in short pushes with half the stick: a full stick for 9 s flew the Ascension VTOLs into the valley (test162).
    // On the pad the VTOL climbs by the D-pad (v_moveup); the left stick lifts the helicopter (VehicleClient.cpp, eVAI_XIMoveY).
    // The keyboard: Space, a guess; the metres climbed are in the result.
    double Fly(int pilot, Thing vehicle, bool forward, double seconds)
    {
        bool lifts = vehicle.Class == "Asian_helicopter";
        double climbed = 0, way = 0;
        for (int i = 0; i < 4 && climbed < 15; ++i)
        {
            if (OnKeys(pilot)) KeyOne(lifts ? (byte)0x11 : (byte)0x39, 1500, false);
            else if (lifts) Go(pilot, true, 1500);
            else { m_pads.Set(Slot(pilot), Xbox360Button.Up, true); Thread.Sleep(1500); m_pads.Set(Slot(pilot), Xbox360Button.Up, false); }
            climbed = Again(vehicle).Z - vehicle.Z;
        }
        Say("player " + pilot + " climbed " + Text(climbed) + " m in " + vehicle.Class);
        m_climbed = climbed;
        if (lifts) return Math.Max(Moved(vehicle, Again(vehicle)), climbed);
        // Without height no flight, or it ends in the next hill.
        if (climbed < 5) return Moved(vehicle, Again(vehicle));
        var watch = Stopwatch.StartNew();
        while (watch.Elapsed.TotalSeconds < seconds && way < 30)
        {
            if (OnKeys(pilot)) KeyOne(forward ? (byte)0x11 : (byte)0x1F, 400, false);
            else { m_pads.LeftStick(Slot(pilot), 0, forward ? 0.5 : -0.5); Thread.Sleep(800); m_pads.LeftStick(Slot(pilot), 0, 0); }
            Thread.Sleep(300);
            way = Math.Max(way, Moved(vehicle, Again(vehicle)));
        }
        return Math.Max(way, climbed);
    }
    double m_climbed;
    void DriveIt(string name, Thing vehicle, int driver)
    {
        Point(name, () =>
        {
            string text = "";
            Log log = ServerNow();
            vehicle = Again(vehicle);
            Spot[] before = Spots(), after = before;
            double way = 0;
            m_player[driver].Mark();
            bool same = Same(name, vehicle, () => { way = Ride(driver, vehicle, true, vehicle.Kind == "air" ? 6 : 10); }, out text);
            Thing now = Again(vehicle);
            way = Math.Max(way, Moved(vehicle, now));
            if (way < 10)
            {
                double back = Ride(driver, now, false, 6);
                text += "; backwards " + Text(back) + " m";
                way = Math.Max(way, back);
                if (way < 10)
                {
                    Log speed = ServerNow();
                    m_player[driver].Mark();
                    Server("split_test speed " + driver);
                    Thread.Sleep(1500);
                    text += "; the server: " + Line(speed.Last(@"\[SplitTest\] (?i:speed)"), "nothing about its speed") + "; the driver's window: " + Line(m_player[driver].Last(@"\[SplitTest\] (?i:speed)"), "nothing");
                    // What is in its way (test197: both tanks of the chapter's start, once each, after their guns had turned).
                    Thing stuck = Again(vehicle);
                    Thing beside = Vehicles().Where(v => v.Id != vehicle.Id).OrderBy(v => Moved(stuck, v)).FirstOrDefault();
                    text += "; it stands " + Text(Moved(vehicle, stuck)) + " m from where the drive began; the nearest vehicle: " + (beside == null ? "none" : beside + ", " + Text(Moved(stuck, beside)) + " m") + (vehicle.Kind == "air" ? "" : "; picture " + Shot("stuck"));
                }
            }
            after = Spots();
            if (Again(vehicle).Wreck) text += "; IT IS A WRECK NOW";
            string lost = string.Join(", ", All.Where(p => before[p].Vehicle == vehicle.Name && after[p].Vehicle != vehicle.Name).Select(p =>
            {
                string why = Why(log, p);
                return "player " + p + (after[p].Alive && why == "" ? " fell out" : " died or was hurt: " + (why == "" ? "no hit in the server's log" : why) + (why.Contains("punish") ? ", " + Edge(p) : ""));
            }));
            text = "player " + driver + " moved it " + Text(way) + " m " + (vehicle.Kind == "air" ? "(climbed " + Text(m_climbed) + " m) " : "") + "with " + All.Count(p => before[p].Vehicle == vehicle.Name) + " aboard" + (lost == "" ? "" : "; " + "LOST: " + lost) + "; " + text;
            // What does not move in the air is for a person to look at.
            if (way < 10 && vehicle.Kind == "air") Result(name, "LOOK", text + "; picture " + Shot("air"));
            else Check(name, way >= 10 && same && lost == "", text);
        });
    }
    // The game took players for outside the mission: with "safe" that does no harm, but somebody has to look why.
    void EdgeNote(string name, Log since)
    {
        Match[] hits = since.All(@"\[SplitTest\] edge hit player=Player(\d) pos=(\S+) kept off(?:, our own check: (\w+))?");
        if (hits.Length == 0) return;
        Match last = hits.Last();
        Result(name + "mission's edge", "LOOK", "the game takes players for outside the mission: " + string.Join(", ", hits.GroupBy(h => h.Groups[1].Value).Select(g => "player " + g.Key + " " + g.Count() + "x")) + ", last at " + last.Groups[2].Value + "; our own check at the moment of the hits: " +
            hits.Count(h => h.Groups[3].Value == "outside") + "x outside, " + hits.Count(h => h.Groups[3].Value == "INSIDE") + "x INSIDE (then \"EDGE\" lines in the server's log); where player " + last.Groups[1].Value + " is now, maybe moved: " + Edge(int.Parse(last.Groups[1].Value)));
    }
    void VehicleChecks(string at, Thing vehicle)
    {
        string name = at + " " + vehicle.Class + ": ";
        string place = PlaceIt(vehicle);
        Say(vehicle + ", " + place);
        vehicle = Again(vehicle);
        int open = vehicle.Seats.Count(s => !s.Locked), boarding = Math.Min(open, m_players);
        // The driver first, then one after the other to the next seat.
        int[] doors = vehicle.Seats.Where(s => !s.Locked).OrderBy(s => !s.Driver).ThenBy(s => s.Number).Select(s => s.Number).ToArray();
        Point(name + "get in by X", () =>
        {
            Ready(vehicle);
            string text = "";
            int inside = 0;
            Log log = ServerNow();
            foreach (int p in PadsFirst.Take(boarding)) { string how; if (GetIn(p, vehicle, doors[inside], out how)) ++inside; text += how + "; "; }
            Spot[] spots = Spots();
            foreach (int p in All) { string why = Why(log, p); if (!spots[p].Alive || why != "") text += "player " + p + (spots[p].Alive ? " hurt: " : " DIED: ") + why + (why.Contains("punish") ? ", " + Edge(p) : "") + "; "; }
            Check(name + "get in by X", inside == boarding, text + inside + " of " + boarding + " in; picture " + Shot(vehicle.Class));
        });
        Point(name + "every seat", () =>
        {
            Ready(vehicle);
            string text = "";
            bool good = true;
            int[] seats = vehicle.Seats.Where(s => !s.Locked).Select(s => s.Number).ToArray();
            for (int i = 0; i < seats.Length; i += m_players)
            {
                var wishes = new Dictionary<int, int>();
                int[] players = PadsFirst;
                for (int k = 0; k < m_players && i + k < seats.Length; ++k) wishes[players[k]] = seats[i + k];
                string bad = "", windows;
                bool same = Same(name + "seats " + string.Join(",", wishes.Values), vehicle, () => { bad = Seat(vehicle, wishes); }, out windows);
                good = good && bad == "" && same;
                text += "seats " + string.Join(",", wishes.Values) + ": " + (bad == "" ? "" : bad) + windows + "; ";
            }
            int locked = vehicle.Seats.Count(s => s.Locked);
            Check(name + "every seat", good, text + (locked > 0 ? locked + " locked seats left out" : ""));
        });
        foreach (SeatOf seat in vehicle.Seats.Where(s => !s.Locked && s.Weapons != "none"))
        {
            string gun = name + "gun of seat " + seat.Number + " (" + (seat.Driver ? "driver" : seat.Label) + ")";
            Point(gun, () =>
            {
                Ready(vehicle);
                int player = PadsFirst[seat.Number % Math.Max(1, m_players - (m_online ? 1 : 0))];
                string bad = Put(player, vehicle, seat.Number);
                if (bad != "") throw new Fail(bad);
                if (Splits(vehicle)) Empty(vehicle, player);   // with a second player in it the driver has no gun (Turret.cs)
                TryGun(gun, player);
            });
        }
        // An aircraft is in the air after the flight: out of it before, while it still stands.
        bool air = vehicle.Kind == "air";
        Action crew = () =>
        {
            Ready(vehicle);
            var wishes = new Dictionary<int, int>();
            for (int i = 0; i < doors.Length && i < m_players; ++i) wishes[PadsFirst[i]] = doors[i];
            // Fewer seats than players: whoever has one and is not meant to makes room.
            Spot[] sit = Spots();
            foreach (int p in All) if (!wishes.ContainsKey(p) && sit[p].Vehicle == vehicle.Name) { Use(p); Thread.Sleep(2500); }
            string bad = Seat(vehicle, wishes);
            if (bad != "") throw new Fail(bad);
        };
        if (air && Point(name + "get out", crew)) AllOut(name + "get out", vehicle);
        if (vehicle.Wheel != null && !vehicle.Wheel.Locked && Point(name + "drive", crew)) DriveIt(name + "drive", vehicle, PadsFirst[0]);
        Thread.Sleep(3000);
        if (!air) { AllOut(name + "get out", vehicle); return; }
        // Down again with everybody, then out without a check. An older build refuses: they jump, and Ready waits for them.
        Server("split_test place " + vehicle.Id + " crew");
        Thread.Sleep(5000);
        Spot[] left = Spots();
        foreach (int p in All) if (left[p].Vehicle == vehicle.Name) { Use(p); Thread.Sleep(2000); }
    }
    // Onslaught and Ascension put the players into vehicles themselves: those are tried as they sit.
    void AsSeated(string at)
    {
        Spot[] now = Spots();
        if (All.All(p => now[p].Vehicle == "none")) return;
        List<Thing> all = Vehicles();
        foreach (Thing vehicle in all.Where(v => All.Any(p => now[p].Vehicle == v.Name)))
        {
            string name = at + " " + vehicle.Class + " \"" + vehicle.Name + "\" as the chapter seats them: ";
            int[] inside = All.Where(p => now[p].Vehicle == vehicle.Name).ToArray();
            Point(name + "seats", () => { string text; bool same = Same(name + "seats", vehicle, () => Thread.Sleep(3000), out text); Check(name + "seats", same, string.Join(", ", inside.Select(p => "player " + p + " seat " + now[p].Seat)) + "; " + text); });
            foreach (int p in inside.Where(p => !OnKeys(p)))
                if (vehicle.Seats.Any(s => s.Number == now[p].Seat && s.Weapons != "none" && !(s.Driver && Splits(vehicle) && inside.Length > 1))) { 
                    int player = p;
                    Point(name + "gun of player " + p, () =>
                    {
                        Thing before = Again(vehicle);
                        TryGun(name + "gun of player " + player, player);
                        // In the tank chapter's tunnel the barrel pushed the tank across the track (test197, test198).
                        double way = Moved(before, Again(vehicle));
                        Check(name + "the gun of player " + player + " leaves the vehicle where it is", way < 1, "moved " + Text(way) + " m, nobody drove; the turret: " + Line(new Log(m_player[player].FullName).Last(@"TURRET of \S+ stops at a wall[^\r\n]*"), "touched nothing") + "; picture " + Shot("gun"));
                    });
                }
            int driver = inside.FirstOrDefault(p => vehicle.Wheel != null && now[p].Seat == vehicle.Wheel.Number);
            if (driver > 0) DriveIt(name + "drive", vehicle, driver);
        }
    }
    void VehicleGroup() { Together("vehicles start", Count, () => VehicleTour("vehicles" + (Count == 4 ? "" : " " + Count + "P"), VehicleChecks)); }
    // Every kind once, in the first level that has a free one.
    void VehicleTour(string group, Action<string, Thing> test)
    {
        Vehicles();   // NOT RUN at once in an older build
        var done = new HashSet<string>();
        var refused = new Dictionary<string, string>();
        EachLevel(group, level =>
        {
            string at = group + " " + level;
            AsSeated(at);
            Spot[] now = Spots();
            foreach (int p in All) if (now[p].Vehicle != "none") { Use(p); Thread.Sleep(2000); }
            now = Spots();
            if (All.Any(p => now[p].Vehicle != "none")) { Result(at, "LOOK", "the chapter keeps the players in their vehicles: its other vehicles were not tried"); return; }
            var fresh = Fresh(done, refused, level).Where(v => Kinds.Length == 0 || Kinds.Contains(v.Class, StringComparer.OrdinalIgnoreCase)).ToList();
            foreach (Thing vehicle in fresh)
            {
                Thing one = vehicle;
                NoScene();
                if (Point(at + " " + one.Class, () => { Log edge = ServerNow(); try { test(at, one); } finally { EdgeNote(at + " " + one.Class + ": ", edge); } })) { done.Add(one.Class); refused.Remove(one.Class); }
                else refused[one.Class] = level + ": see its line above";
            }
            Result(at, "PASS", fresh.Count + " kinds had their turn here");
        });
        foreach (var left in refused.Where(r => !done.Contains(r.Key))) Result(group + " " + left.Key, "NOT RUN", left.Value);
        Say(group + ": done " + string.Join(", ", done.OrderBy(d => d)));
    }

    // ---- vehdeath

    string Hands(int player) { Match hands = m_player[player].Last(@"\[SplitTest\] HANDS (.*?) health="); return hands == null ? "?" : hands.Groups[1].Value.Trim(); }
    static bool Holds(string hands) { return hands != "?" && !hands.StartsWith("nothing") && !hands.StartsWith("no player"); }
    // Until all of them live and stand on their own feet.
    string BackAgain(int[] players, int seconds, out bool good)
    {
        var watch = Stopwatch.StartNew();
        Spot[] now = Spots();
        while (watch.Elapsed.TotalSeconds < seconds && players.Any(p => !now[p].Alive)) { Thread.Sleep(1500); now = Spots(); }
        Spot[] at = now;
        good = players.All(p => at[p].Alive);
        return string.Join(", ", players.Select(p => "player " + p + (at[p].Alive ? " alive" : " STILL DEAD"))) + " after " + (int)watch.Elapsed.TotalSeconds + " s";
    }
    void DieIn(string name, Thing vehicle, int player, int seat)
    {
        Point(name, () =>
        {
            string bad = Put(player, vehicle, seat);
            if (bad != "") throw new NotRun(bad);
            Spot[] before = Spots();
            int[] others = All.Where(p => p != player && before[p].Vehicle == vehicle.Name).ToArray();
            var log = new Log(Path.Combine(m_data, "Server", "CoopServer.log"));
            log.Mark();
            Server("split_test kill " + player);
            log.Need(@"\[SplitTest\] lethal hit on Player" + player + @": health=(-?\d+)", 10, "no answer to \"kill\"");
            Thread.Sleep(3000);
            bool dead = !Spots()[player].Alive, good;
            if (!dead && log.First("respawn") == null) throw new Fail("the lethal hit did not kill player " + player + " in the seat");
            string back = BackAgain(new[] { player }, 60, out good);
            Thread.Sleep(8000);
            Spot[] after = Spots();
            string hands = Hands(player), lost = string.Join(", ", others.Where(p => after[p].Vehicle != vehicle.Name).Select(p => "player " + p + " is OUT of it"));
            string windows;
            bool same = Same(name, vehicle, () => Thread.Sleep(2000), out windows);
            bool stuck = after[player].Vehicle == vehicle.Name;
            Check(name, good && !stuck && lost == "" && Holds(hands) && same, back + (stuck ? ", but STILL IN THE SEAT" : "") + ", holds " + hands + ", " + Text(Way(after[player], after[others.Length > 0 ? others[0] : player])) + " m from the vehicle; the others: " + (lost == "" ? "still in" : lost) + "; " + windows);
        });
    }
    // Hurt to the end in a seat: out beside the vehicle and down there, where a teammate can help (CoopRevive.cpp, LeaveSeat).
    // Aircraft and boats let nobody out; there it stays the normal death.
    void DownFrom(string name, Thing vehicle, int player, int seat)
    {
        Point(name, () =>
        {
            string bad = Put(player, vehicle, seat);
            if (bad != "") throw new NotRun(bad);
            var log = new Log(Path.Combine(m_data, "Server", "CoopServer.log"));
            log.Mark();
            Server("split_test down " + player);
            bool left = log.Wait("REVIVE out of the seat", 5) != null, down = log.Wait("REVIVE down channel=", 4) != null;
            string skipped = Line(log.Last("REVIVE skipped [^\\r\\n]*"), "");
            Thread.Sleep(2500);
            string picture = Shot("hurt-" + vehicle.Class);
            Spot lying = Spots()[player];
            Server("split_test revive " + player);
            bool good;
            string back = BackAgain(new[] { player }, 60, out good);
            Thread.Sleep(4000);
            Spot after = Spots()[player];
            string hands = Hands(player), text = "out of the seat: " + left + ", down: " + down + " " + skipped + "; " + back + ", holds " + hands + ", vehicle " + after.Vehicle + ", picture " + picture;
            if (!left) Result(name, good ? "LOOK" : "FAIL", "died in the seat; right only for aircraft, boats and vehicles of a scripted ride. " + text);
            else Check(name, down && lying.Alive && lying.Vehicle == "none" && good && after.Vehicle == "none" && Holds(hands), text);
        });
    }
    void DeathChecks(string at, Thing vehicle)
    {
        string name = at + " " + vehicle.Class + ": ";
        // Nothing here drives: without room near it, it is tried where the level has it.
        try { PlaceIt(vehicle, true); }
        catch (NotRun error) { if (vehicle.Hidden || !error.Message.Contains("flat open ground")) throw; Say(name + "stays where the level has it"); }
        vehicle = Again(vehicle);
        int[] crew = PadsFirst.Where(p => p != 1 || m_players == 1).ToArray();
        SeatOf[] open = vehicle.Seats.Where(s => !s.Locked).ToArray();
        // Player 1 stays away and alive: with everybody dead the chapter would go back to its last save.
        if (m_players > 1) { Server("split_test beside 1 " + vehicle.Id + " 1 35"); Thread.Sleep(2500); }
        Action aboard = () =>
        {
            var wishes = new Dictionary<int, int>();
            for (int i = 0; i < crew.Length && i < open.Length; ++i) wishes[crew[i]] = open[i].Number;
            string bad = Seat(vehicle, wishes);
            if (bad != "") throw new NotRun(bad);
        };
        if (!Point(name + "crew", aboard)) return;
        Action crewBack = aboard;
        aboard = () => { Ready(vehicle); crewBack(); };
        SeatOf wheel = open.FirstOrDefault(s => s.Driver), gunner = open.FirstOrDefault(s => !s.Driver && s.Weapons != "none"), rider = open.LastOrDefault(s => !s.Driver && s.Weapons == "none");
        if (m_players > 1 && wheel != null) DieIn(name + "the driver dies", vehicle, crew[0], wheel.Number);
        if (m_players > 1 && gunner != null) { Point(name + "crew again", aboard); DieIn(name + "the gunner dies", vehicle, crew[crew.Length > 1 ? 1 : 0], gunner.Number); }
        if (m_players > 1 && rider != null) { Point(name + "crew again", aboard); DieIn(name + "a passenger dies", vehicle, crew[crew.Length - 1], rider.Number); }
        SeatOf hurt = wheel ?? gunner ?? rider;
        if (m_players > 1 && hurt != null) { Point(name + "crew again", aboard); DownFrom(name + "badly hurt in the seat", vehicle, crew[0], hurt.Number); }
        string wreck = name + "destroyed with the crew in it";
        Point(wreck, () =>
        {
            aboard();
            Spot[] before = Spots();
            int[] inside = All.Where(p => before[p].Vehicle == vehicle.Name).ToArray();
            Log log = ServerNow();
            Server("split_test wreck " + vehicle.Id);
            Match broken = log.Need(@"\[SplitTest\] wreck: id=\d+ destroyed=(\d)(.*)", 10, "no answer to \"wreck\"");
            if (broken.Groups[1].Value != "1") Thread.Sleep(1000);   // the lines after it
            if (broken.Groups[1].Value != "1") throw new NotRun("it cannot be destroyed, not by hits nor by an explosion (" + broken.Groups[2].Value.Trim() + "); " + string.Join("; ", log.All(@"\[SplitTest\] wreck: [^\r\n]*(part|cannot)").Select(m => m.Value.Replace("[SplitTest] wreck: ", "")).ToArray()));
            string picture = "";
            Thread.Sleep(1500);
            picture = Shot("wreck-" + vehicle.Class);
            Thread.Sleep(2500);
            bool good;
            string back = BackAgain(inside, 75, out good);
            Thread.Sleep(8000);
            Spot[] after = Spots();
            string text, stuck = string.Join(", ", inside.Where(p => after[p].Vehicle != "none").Select(p => "player " + p + " is STILL IN " + after[p].Vehicle));
            string empty = string.Join(", ", inside.Where(p => !Holds(Hands(p))).Select(p => "player " + p + " holds NOTHING"));
            bool same = Same(wreck, vehicle, () => Thread.Sleep(2000), out text);
            Check(wreck, good && stuck == "" && empty == "" && same, back + (stuck == "" ? "" : ", " + stuck) + (empty == "" ? "" : ", " + empty) + "; " + text + "; picture " + picture);
        });
    }
    void VehicleDeathGroup() { Together("vehdeath start", Count, () => VehicleTour("vehdeath" + (Count == 4 ? "" : " " + Count + "P"), DeathChecks)); }
}
}
