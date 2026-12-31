// The page CONTROLS and what the game does with a player's own buttons. Group "controls". docs/controls-check.md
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
    // The rows of the page ON FOOT, as in Code/SplitPads.h.
    const int RowFire = 0, RowJump = 4, RowCrouch = 5, RowNight = 22;

    string ControlsFile(int player, string name) { return Path.Combine(m_data, "Player" + player, name); }
    string KeptAs(int player, string key)
    {
        string file = ControlsFile(player, "controls.cfg");
        string line = File.Exists(file) ? File.ReadAllLines(file).FirstOrDefault(l => l.StartsWith(key + " ")) : null;
        return line == null ? "nothing" : line.Substring(key.Length + 1);
    }
    // The last state of the page in this log.
    static Match PageNow(Log log) { return log.Last(@"\[SplitTest\] CONTROLS open=(\d) player=(\d) tab=(\w+) row=(\d+) mode=(\w+) choice=(\d) item=([^\r\n]*?) value="); }
    void PageRow(Log log, int slot, int row)
    {
        for (int i = 0; i < 40; ++i)
        {
            Match at = PageNow(log);
            if (at == null || at.Groups[1].Value != "1") throw new Fail("the controls page is not open");
            int now = int.Parse(at.Groups[4].Value);
            if (now == row) return;
            m_pads.Tap(slot, now < row ? Xbox360Button.Down : Xbox360Button.Up);
            Thread.Sleep(120);
        }
        throw new Fail("the controls page does not go to row " + row);
    }
    void PageTab(Log log, int slot, string tab)
    {
        for (int i = 0; i < 6; ++i)
        {
            Match at = PageNow(log);
            if (at != null && at.Groups[3].Value == tab) return;
            m_pads.Tap(slot, Xbox360Button.RightShoulder);
            Thread.Sleep(250);
        }
        throw new Fail("the controls page has no page " + tab);
    }
    void OpenOwn(int player)
    {
        m_player[player].Mark();
        m_pads.Tap(Slot(player), Xbox360Button.Back);
        m_player[player].Need("Pause menu opened", 5, "BACK did not open the pause menu of player " + player);
        Thread.Sleep(1000);
        PauseRow(player, "CONTROLS");
        m_pads.Tap(Slot(player), Xbox360Button.A);
        m_player[player].Need(@"\[SplitTest\] CONTROLS open=1 player=" + player + " tab=foot", 4, "A on CONTROLS did not open the page");
        Thread.Sleep(400);
    }
    void CloseOwn(int player)
    {
        m_pads.Tap(Slot(player), Xbox360Button.B);
        m_player[player].Need(@"\[SplitTest\] CONTROLS open=0", 4, "B did not close the page");
        Thread.Sleep(400);
        m_pads.Tap(Slot(player), Xbox360Button.B);
        m_player[player].Need("Pause menu closed", 4, "B did not close the pause menu");
        Thread.Sleep(600);
    }
    // A on the selected row and the new button; the page is back in its list after it, or asks.
    void Give(Log log, int slot, Action<bool> button, int milliseconds)
    {
        m_pads.Tap(slot, Xbox360Button.A);
        log.Need(@"CONTROLS open=1 [^\r\n]*mode=capture", 4, "A did not wait for a button");
        Thread.Sleep(400);
        button(true); Thread.Sleep(milliseconds); button(false);
        Thread.Sleep(500);
    }
    Action<bool> Button(int slot, Xbox360Button button) { return down => m_pads.Set(slot, button, down); }
    Action<bool> RightTrigger(int slot) { return down => m_pads.Trigger(slot, true, down); }
    Action<bool> LeftTrigger(int slot) { return down => m_pads.Trigger(slot, false, down); }
    // True when the state shows up while the button is held (or shortly after a tap).
    bool Brings(int player, Action<bool> button, int milliseconds, string pattern)
    {
        m_player[player].Mark();
        button(true); Thread.Sleep(milliseconds);
        button(false);
        return m_player[player].Wait(@"\[SplitTest\] CONTROLS " + pattern, 1.5) != null;
    }
    double Turn(int player)
    {
        m_player[player].Mark();
        m_pads.RightStick(Slot(player), 1, 0);
        Thread.Sleep(1500);
        m_pads.RightStick(Slot(player), 0, 0);
        return Number(m_player[player].Need(@"\[SplitTest\] CONTROLS turned (\d+)", 4, "the right stick did not turn the view").Groups[1].Value);
    }

    void ControlsGroup()
    {
        var files = new List<string>();
        for (int p = 1; p <= 4; ++p) foreach (string name in new[] { "controls.cfg", "buttons.cfg", "pausemenu.cfg" }) files.Add(ControlsFile(p, name));
        string own = Path.Combine(m_data, "Player1");
        files.AddRange(Directory.GetFiles(own, "actionmaps.xml", SearchOption.AllDirectories));
        Dictionary<string, byte[]> kept = files.Where(File.Exists).ToDictionary(f => f, f => File.ReadAllBytes(f));
        try
        {
            foreach (string file in files) if (file.EndsWith(".cfg") && File.Exists(file)) File.Delete(file);
            m_pads.Connect(2);
            Settings(2, 0, 0, 1);
            bool started = false;
            Point("controls 1 setup screen", () =>
            {
                Launch(LauncherExe, "-TestHelpers");
                MenuUp();
                OpenSetup();
                m_menu.Mark();
                m_pads.Tap(0, Xbox360Button.Right);
                State("row=CONTROLS ", 4);
                m_pads.Tap(0, Xbox360Button.A);
                m_menu.Need(@"CONTROLS open=1 player=1 tab=foot row=0", 4, "A on CONTROLS did not open the page for player 1");
                Thread.Sleep(500);
                string first = Shot("controls-setup-xbox");
                m_pads.Tap(0, Xbox360Button.Y);
                m_menu.Need(@"CONTROLS open=1 player=2", 4, "Y did not go on to player 2");
                Thread.Sleep(300);
                PageRow(m_menu, 0, RowJump);
                Give(m_menu, 0, Button(0, Xbox360Button.X), 120);
                bool asks = m_menu.Wait(@"mode=conflict", 2) != null;
                string question = Shot("controls-setup-in-use");
                m_pads.Tap(0, Xbox360Button.A);   // SWAP
                Thread.Sleep(500);
                Check("controls 1 a button in use: asked, swapped, kept for player 2 only", asks && KeptAs(2, "jump") == "X" && KeptAs(2, "use") == "A" && !File.Exists(ControlsFile(1, "controls.cfg")),
                    "asked: " + asks + ", jump " + KeptAs(2, "jump") + ", use " + KeptAs(2, "use") + ", player 1 has a file: " + File.Exists(ControlsFile(1, "controls.cfg")) + "; pictures " + first + ", " + question);
                Match picture = m_menu.Wait(@"Controller picture [^\r\n]*", 1), missing = m_menu.Wait(@"Controller picture [^\r\n]*NOT loaded", 0.2);
                Result("controls 1 pictures", missing == null ? "LOOK" : "FAIL", "the controller has to be Vortex's picture, upright: " + first + (picture == null ? "" : "; " + picture.Value));
                m_pads.Tap(0, Xbox360Button.B);
                m_menu.Need(@"CONTROLS open=0", 4, "B did not close the page");
                Thread.Sleep(700);
                m_pads.Tap(0, Xbox360Button.Left);
                State("row=START ", 4);
                m_menu.Mark();
                m_pads.Tap(0, Xbox360Button.A);
                m_menu.Need(@"\[SplitScreen\] Menu START:", 6, "START GAME did not start");
                InGame(2);
                SkipByAll();
                Settle();
                started = true;
            });
            if (!started)
            {
                CloseGame();
                Play(2, "Horizontal", 0, m_pads.List(2));
                SkipByAll();
                Settle();
            }
            Point("controls 2 own buttons", () =>
            {
                bool changed = Brings(2, Button(1, Xbox360Button.X), 120, "pad 4000 0 0 game 1000 0 0"), other = Brings(1, Button(0, Xbox360Button.X), 120, "pad 4000 0 0 game 4000 0 0");
                Check("controls 2 player 2's X is the game's A, player 1's X stays X", changed && other, "player 2: " + changed + ", player 1: " + other);
            });
            Point("controls 3 page in the game", () =>
            {
                OpenOwn(1);
                string picture = Shot("controls-in-game");
                bool free = Brings(2, Button(1, Xbox360Button.B), 120, "state lying=0 crouched=1");
                Brings(2, Button(1, Xbox360Button.B), 120, "state lying=0 crouched=0");
                // BACK can't be given away: it cancels.
                PageRow(m_player[1], 0, RowFire);
                m_player[1].Mark();
                Give(m_player[1], 0, Button(0, Xbox360Button.Back), 120);
                bool cancelled = m_player[1].Wait(@"CONTROLS open=1 [^\r\n]*mode=browse [^\r\n]*item=fire value=RT", 3) != null;
                m_player[1].Mark();
                Give(m_player[1], 0, Button(0, Xbox360Button.RightShoulder), 120);
                m_player[1].Need("mode=conflict", 3, "RB is in use, but the page did not say so");
                m_pads.Tap(0, Xbox360Button.A);
                Thread.Sleep(400);
                PageRow(m_player[1], 0, RowCrouch);
                Give(m_player[1], 0, Button(0, Xbox360Button.X), 1000);
                PageRow(m_player[1], 0, RowNight);
                Give(m_player[1], 0, Button(0, Xbox360Button.Right), 120);
                string later = Shot("controls-in-game-changed");
                CloseOwn(1);
                Check("controls 3 page in player 1's view while player 2 plays on", free && cancelled && KeptAs(1, "fire") == "RB" && KeptAs(1, "aim") == "RT" && KeptAs(1, "crouch") == "X hold" && KeptAs(1, "prone") == "B hold" && KeptAs(1, "nightvision") == "RIGHT",
                    "player 2 crouched meanwhile: " + free + ", BACK cancels: " + cancelled + ", fire " + KeptAs(1, "fire") + ", aim " + KeptAs(1, "aim") + ", crouch " + KeptAs(1, "crouch") + ", lie down " + KeptAs(1, "prone") + ", night vision " + KeptAs(1, "nightvision") + "; pictures " + picture + ", " + later);
            });
            Point("controls 4 the game follows", () =>
            {
                bool fire = Brings(1, Button(0, Xbox360Button.RightShoulder), 150, @"pad 0200 0 0 game 0000 0 255");
                Thread.Sleep(1500);   // the game refuses to aim while the shot is still running
                Match before = m_player[1].Last(@"CONTROLS state [^\r\n]*");
                bool asGame = Brings(1, RightTrigger(0), 900, @"pad 0000 0 255 game 0200 0 0");
                bool aim = m_player[1].Wait(@"CONTROLS state [^\r\n]*zoom=1", 1.5) != null;
                Thread.Sleep(600);
                if (PagedState(1, "zoom") == "1") { m_pads.Trigger(0, true, true); Thread.Sleep(200); m_pads.Trigger(0, true, false); Thread.Sleep(600); }
                bool tap = Brings(1, Button(0, Xbox360Button.X), 120, @"state lying=0 crouched=1");
                bool hold = Brings(1, Button(0, Xbox360Button.X), 900, @"state lying=0 crouched=1");
                Thread.Sleep(400);
                bool lying = Brings(1, Button(0, Xbox360Button.B), 900, @"state lying=1");
                Thread.Sleep(400);
                bool up = Brings(1, Button(0, Xbox360Button.B), 900, @"state lying=0");
                bool night = Brings(1, Button(0, Xbox360Button.Right), 120, @"action hud_night_vision");
                Thread.Sleep(1500);
                string picture = Shot("controls-night-vision");
                Brings(1, Button(0, Xbox360Button.Right), 120, @"action hud_night_vision");
                Check("controls 4 fire on RB, aim on RT", fire && asGame && aim, "fire: " + fire + ", RT is the game's RB: " + asGame + ", zoom: " + aim + "; before it: " + Line(before, "no state in the log"));
                Check("controls 4 hold X crouches, a tap does not; hold B lies down and gets up", !tap && hold && lying && up, "tap crouched: " + tap + ", hold crouched: " + hold + ", lies down: " + lying + ", gets up: " + up);
                Result("controls 4 night vision on D-pad right", night ? "LOOK" : "FAIL", "raised: " + night + "; player 1's view must be green: " + picture);
            });
            Point("controls 5 layout and look speed", () =>
            {
                double before = Turn(1);
                OpenOwn(1);
                PageTab(m_player[1], 0, "sticks");
                PageRow(m_player[1], 0, 1);
                for (int i = 0; i < 20; ++i) { m_pads.Tap(0, Xbox360Button.Right, 60); }
                string sticks = Shot("controls-sticks");
                PageTab(m_player[1], 0, "layouts");
                PageRow(m_player[1], 0, 1);
                m_pads.Tap(0, Xbox360Button.A); Thread.Sleep(400);
                m_pads.Tap(0, Xbox360Button.A); Thread.Sleep(400);
                CloseOwn(1);
                double after = Turn(1);
                bool aim = Brings(1, LeftTrigger(0), 900, @"state [^\r\n]*zoom=1");
                int look = (int)Number(KeptAs(1, "lookx"));
                Check("controls 5 left/right look speed", look >= 180 && after > before * 1.5, "lookx " + look + " %: " + before + " -> " + after + " degrees a second; picture " + sticks);
                Check("controls 5 layout MODERN SHOOTER: aim on LT", aim && KeptAs(1, "aim") == "LT" && KeptAs(1, "fire") == "RT", "zoom: " + aim + ", aim " + KeptAs(1, "aim") + ", fire " + KeptAs(1, "fire"));
            });
            Point("controls 6 leave and come back", () =>
            {
                Leave(2);
                m_launcher.Need("Player 2 left", 30, "the launcher did not see player 2 leave");
                Thread.Sleep(3000);
                m_player[2].Fresh(DateTime.UtcNow);
                m_pads.Tap(1, Xbox360Button.Start, 200);
                m_launcher.Need("player 2 joins", 15, "START did not bring player 2 back");
                m_player[2].Need(@"\[SplitTest\] HANDS (?!no player|nothing)(\w+)", 150, "player 2 came back without anything in the hands");
                Thread.Sleep(3000);
                Check("controls 6 player 2 still has their buttons after coming back", Brings(2, Button(1, Xbox360Button.X), 120, "pad 4000 0 0 game 1000 0 0"), "X must be the game's A");
            });
            Point("controls 7 driving with the triggers", () =>
            {
                OpenOwn(1);
                PageTab(m_player[1], 0, "layouts");
                PageRow(m_player[1], 0, 5);
                m_pads.Tap(0, Xbox360Button.A); Thread.Sleep(400);
                m_pads.Tap(0, Xbox360Button.A); Thread.Sleep(400);
                CloseOwn(1);
                Log server = ServerNow();
                Server("split_test flat 1");
                m_player[1].Need(@"CONTROLS state [^\r\n]*vehicle=1", 20, "player 1 did not get into a car");
                Thread.Sleep(3000);
                server.Mark();
                m_pads.Trigger(0, true, true);
                Server("split_test speed 1");
                Thread.Sleep(5000);
                Match[] lines = server.All(@"\[SplitTest\] speed Player1 [^\r\n]*speed=(-?[\d.]+)");
                m_pads.Trigger(0, true, false);
                double most = lines.Length == 0 ? 0 : lines.Max(m => Math.Abs(Number(m.Groups[1].Value)));
                Check("controls 7 RT accelerates a car", most > 4, "fastest " + most + "; " + Line(lines.LastOrDefault(), "no speed in the log"));
            });
            CloseGame();
            Point("controls 8 keyboard keys", () =>
            {
                Play(2, "Horizontal", 1, m_pads.List(2));
                SkipByAll();
                Settle();
                m_player[1].Mark();
                KeyOne(0x3C, 120, false);   // F2
                m_player[1].Need("Pause menu opened", 5, "F2 did not open the pause menu of player 1");
                Thread.Sleep(1000);
                PauseRow(1, "CONTROLS");
                KeyOne(0x1C, 100, false);
                m_player[1].Need(@"CONTROLS open=1 player=1", 4, "ENTER on CONTROLS did not open the page");
                for (int i = 0; i < 4; ++i) KeyOne(0x0F, 100, false);   // TAB
                m_player[1].Need(@"tab=keys row=0 [^\r\n]*item=FORWARD", 4, "there is no page KEYBOARD");
                string picture = Shot("controls-keyboard");
                for (int i = 0; i < 4; ++i) KeyOne(0x50, 80, true);
                m_player[1].Need(@"tab=keys row=4 [^\r\n]*item=JUMP", 4, "the arrow keys do not go to JUMP");
                KeyOne(0x1C, 100, false);
                m_player[1].Need("mode=keywait", 3, "ENTER did not wait for a key");
                Thread.Sleep(500);
                KeyOne(0x25, 100, false);   // K
                bool shown = m_player[1].Wait(@"item=JUMP value=K", 3) != null, saved = m_player[1].Wait("Keys kept=1", 3) != null;
                string[] maps = Directory.GetFiles(own, "actionmaps.xml", SearchOption.AllDirectories);
                string jumps = string.Join(" | ", maps.Select(f => Regex.Match(File.ReadAllText(f), "<[^>]*\"jump\"[^>]*>(\\s*<[^>]*>){0,2}").Value));
                Check("controls 8 JUMP on K", shown && saved, "shown: " + shown + ", kept: " + saved + ", " + maps.Length + " actionmaps.xml: " + jumps + "; picture " + picture);
                KeyOne(0x01, 100, false); KeyOne(0x01, 100, false);   // ESC, ESC
                Check("controls 8 ESC closes the page and the pause menu", m_player[1].Wait("Pause menu closed", 4) != null, "one after the other");
            });
            CloseGame();
            Point("controls 9 four players", () =>
            {
                if (m_pads.Most < 3) throw new NotRun("needs 3 free controller places");
                m_pads.Connect(3);
                m_online = true;   // player 1 on the keyboard, 2 to 4 on the three pads
                try
                {
                    Play(4, "Horizontal", 1, "x," + m_pads.List(3));
                    SkipByAll();
                    Settle();
                    m_player[1].Mark();
                    KeyOne(0x3C, 120, false);   // F2: is JUMP still on K after a new start?
                    m_player[1].Need("Pause menu opened", 5, "F2 did not open the pause menu of player 1");
                    Thread.Sleep(1000);
                    for (int i = 0; i < 10; ++i)   // player 1 has no pad here
                    {
                        Match at = m_player[1].Last(@"\[SplitTest\] PAUSE open=1 [^\r\n]*item=([^\r\n]*?) buttons=");
                        if (at != null && at.Groups[1].Value.StartsWith("CONTROLS")) break;
                        KeyOne(0x50, 80, true);
                        Thread.Sleep(250);
                    }
                    KeyOne(0x1C, 100, false);
                    m_player[1].Need(@"CONTROLS open=1 player=1", 4, "ENTER on CONTROLS did not open the page");
                    for (int i = 0; i < 4; ++i) KeyOne(0x0F, 100, false);
                    m_player[1].Need(@"tab=keys row=0 ", 4, "there is no page KEYBOARD");
                    for (int i = 0; i < 4; ++i) KeyOne(0x50, 80, true);
                    Match jump = m_player[1].Wait(@"tab=keys row=4 [^\r\n]*item=JUMP value=[^\r\n]*", 4);
                    Check("controls 9 JUMP is still on K after a new start", jump != null && Regex.IsMatch(jump.Value, @"value=K\b"), Line(jump, "the arrow keys do not go to JUMP"));
                    OpenOwn(2); OpenOwn(3); OpenOwn(4);
                    PageRow(m_player[2], Slot(2), RowCrouch);
                    PageTab(m_player[3], Slot(3), "sticks");
                    PageTab(m_player[4], Slot(4), "layouts");
                    Thread.Sleep(500);
                    Result("controls 9 the page in a quarter of the screen", "LOOK", "readable, controller beside the list: " + Shot("controls-quarter"));
                }
                finally { CloseGame(); m_online = false; }
            });
        }
        finally
        {
            CloseGame();
            foreach (string file in files.Concat(Directory.GetFiles(own, "actionmaps.xml", SearchOption.AllDirectories)).Distinct()) if (!kept.ContainsKey(file) && File.Exists(file)) File.Delete(file);
            foreach (var old in kept) File.WriteAllBytes(old.Key, old.Value);
        }
    }
    string PagedState(int player, string word)
    {
        Match state = m_player[player].Last(@"\[SplitTest\] CONTROLS state [^\r\n]*" + word + @"=(\d)");
        return state == null ? "?" : state.Groups[1].Value;
    }
}
}
