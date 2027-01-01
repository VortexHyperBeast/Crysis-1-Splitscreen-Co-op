// Group chat: the text chat of online co-op (docs/chat-check.md). Two launchers on this PC: players 1 (keyboard) and 2 on the host's
// side, 3 (keyboard) and 4 join. What is typed goes through the game's own input (PlayerN/chat.txt, Code/SplitChat.cpp). C# 5.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using Nefarius.ViGEm.Client.Targets.Xbox360;

namespace SplitDrive
{
public partial class Driver
{
    string ChatFolder(int player) { return player > 2 ? Path.Combine(m_guestData, "Player" + (player - 2)) : Path.Combine(m_data, "Player" + player); }
    void Feed(string folder, Log log, string[] lines)
    {
        string file = Path.Combine(folder, "chat.txt");
        for (int i = 0; File.Exists(file); ++i) { if (i > 40) throw new NotRun("the window does not take chat.txt: is this build older than the text chat?"); Thread.Sleep(100); }
        // Its echo in the log says that all of it was done.
        string end = "wait " + (1 + ++m_chatCount % 40);
        log.Mark();
        File.WriteAllText(file + ".new", string.Join("\n", lines) + "\n" + end + "\n", Encoding.GetEncoding(28591));
        File.Move(file + ".new", file);
        double waits = lines.Where(l => l.StartsWith("wait ")).Sum(l => int.Parse(l.Substring(5))) / 1000.0;
        log.Need(@"\[SplitTest\] CHAT DID " + end + Eol, 10 + waits + lines.Length * 0.3, "chat.txt was not done");
    }
    int m_chatCount;
    const string Eol = @"(?=\r?\n|\z)";
    void Keys(int player, params string[] lines) { Feed(ChatFolder(player), new Log(m_player[player].FullName), lines); Thread.Sleep(400); }
    // ~XX for everything that is not ASCII, as SplitChat::Encode writes it.
    static string Coded(string text) { return string.Concat(text.Select(c => c < 127 && c != '~' ? c.ToString() : "~" + ((int)c).ToString("X2"))); }
    Match ChatState(int player) { var log = new Log(m_player[player].FullName); return log.Last(@"\[SplitTest\] CHAT state=(\d) exclusive=(\d) moves=(\d) health=(-?\d+) menu=(\d) seen=(\d) line="); }
    string ChatIs(int player) { Match state = ChatState(player); return state == null ? "no state" : state.Value.Trim(); }
    bool ChatClosed(int player) { Match state = ChatState(player); return state != null && state.Groups[1].Value == "0" && state.Groups[2].Value == "0"; }
    void MarkAll() { foreach (int p in new[] { 1, 2, 3, 4 }) m_player[p].Mark(); }
    // Every window has the message, from that player.
    string Everywhere(int from, string text)
    {
        string missing = "";
        foreach (int p in new[] { 1, 2, 3, 4 })
            if (m_player[p].Wait(@"\[SplitTest\] CHAT GOT number=" + from + @" name=[^\r\n]*? length=\d+ text=" + Regex.Escape(Coded(text)) + Eol, 5) == null) missing += (missing == "" ? "" : ", ") + "player " + p + " (" + Line(m_player[p].Last(@"CHAT GOT"), "nothing came") + ")";
        return missing;
    }
    void Said(string point, int from, string text, string picture)
    {
        string missing = Everywhere(from, text);
        Check(point, missing == "" && ChatClosed(from), (missing == "" ? "all four windows have it" : "MISSING at " + missing) + "; player " + from + ": " + ChatIs(from) + (picture == null ? "" : "; picture " + Shot(picture)));
    }
    // W, S, A and D still move this player: the keys are the game's.
    string Moves(int player)
    {
        foreach (string key in new[] { "w", "s", "a", "d" })
        {
            m_player[player].Mark();
            Keys(player, "down " + key, "wait 1200", "up " + key);
            if (m_player[player].First(@"CHAT state=0 exclusive=0 moves=1") != null) return "";
        }
        return "the keys do NOT move player " + player + " (" + ChatIs(player) + ")";
    }

    void ChatGroup()
    {
        m_guestKeyboard = m_wholePictures = true;
        try { TwoPcs("chat start", ChatChecks); m_guestKeyboard = false; ChatLobby(); } finally { m_guestKeyboard = m_wholePictures = false; }
    }
    void ChatChecks(string a, string b, string c, Log guest)
    {
        m_guest = guest; m_guestData = b;
        foreach (string folder in new[] { a, b }) foreach (int p in new[] { 1, 2 }) File.Delete(Path.Combine(folder, "Player" + p, "chat.cfg"));
        File.WriteAllText(Path.Combine(a, "Player1", "name.cfg"), "VORTEX\n");
        File.WriteAllText(Path.Combine(b, "Player1", "name.cfg"), "ALEX\n");
        StartFour(a, b, guest, "Recovery");
        Thread.Sleep(3000);

        Point("chat 1 host writes", () =>
        {
            MarkAll();
            // The US keyboard by name: on "US international" ~ waits for the next letter (test176 took that for a fault).
            Keys(1, "layout 00000409", "key y", "wait 500", "type Hello ~ who takes the boat?");
            string typed = ChatIs(1), picture = Shot("chat-typing");
            Keys(1, "key enter", "layout 0");
            Said("chat 1 host writes", 1, "Hello ~ who takes the boat?", "chat-in-game");
            Say("while typing: " + typed + ", picture " + picture);
        });
        Point("chat 1 joiner writes", () =>
        {
            MarkAll();
            Keys(3, "key y", "wait 500", "type I do!", "key enter");
            Said("chat 1 joiner writes", 3, "I do!", "chat-two-players");
        });
        Point("chat 2 the game ignores the keys", () =>
        {
            string before = Moves(1);
            if (before != "") throw new NotRun(before + " before the chat was opened");
            m_player[1].Mark();
            MarkAll();
            // W is down when the chat opens, and never comes up for the game.
            Keys(1, "down w", "wait 600", "key y", "wait 1500");
            Place from = Places()[1];
            Keys(1, "type wasd efg 123 mp", "down s", "wait 1500", "up s", "key i", "key f", "key g", "wait 500");
            Place to = Places()[1];
            string state = ChatIs(1);
            bool still = Way(from, to) < 0.3, typed = state.Contains("line=wasd efg 123 mp") && !state.Contains("line=y");
            Keys(1, "up w", "key escape", "wait 600");
            string after = Moves(1);
            Check("chat 2 the game ignores the keys", still && typed && after == "" && ChatClosed(1), "moved " + Text(Way(from, to)) + " m while typing; " + state + "; afterwards " + (after == "" ? "the keys move the player" : after));
        });
        Point("chat 3 ESC only closes the line", () =>
        {
            MarkAll();
            Keys(1, "key y", "wait 300", "type not sent", "down escape", "wait 250", "up escape", "wait 1000");
            bool closed = ChatClosed(1), menu = ChatIs(1).Contains("menu=1") || m_player[1].First("Pause menu opened") != null;
            bool sent = m_player[2].First("CHAT GOT") != null;
            Keys(1, "key y", "down escape", "wait 1200", "up escape", "wait 600");   // held for longer
            bool held = ChatClosed(1) && !ChatIs(1).Contains("menu=1");
            Check("chat 3 ESC only closes the line", closed && !menu && !sent && held, "closed: " + closed + ", a menu opened: " + menu + ", sent: " + sent + ", ESC held for 1.2 s: " + (held ? "no menu" : "MENU or still open") + "; " + ChatIs(1));
        });
        Point("chat 4 while driving", () =>
        {
            Ready();
            Log log = ServerNow();
            Server("split_test flat 1");
            if (log.Wait(@"\[SplitTest\] flat: Player1 with (\S+)", 10) == null) throw new NotRun(Line(log.Last(@"\[SplitTest\] flat"), "no answer to \"flat\""));
            log.Need("ride seated=1", 10, "player 1 did not get the driver's seat");
            Thread.Sleep(2500);
            MarkAll();
            Place start = Places()[1];
            Keys(1, "down w", "wait 2000", "key y", "wait 300", "type I am driving");
            string picture = Shot("chat-driving");
            Keys(1, "wait 3000");
            Place first = Places()[1];
            Keys(1, "wait 2000");
            Place second = Places()[1];
            Keys(1, "up w", "key enter", "wait 600");
            string missing = Everywhere(1, "I am driving");
            Place before = Places()[1];
            Keys(1, "down s", "wait 2500", "up s", "wait 500");
            Place after = Places()[1];
            bool drove = Way(start, first) > 3, rolled = Way(first, second) < 6, again = Way(before, after) > 1;
            Check("chat 4 while driving", drove && rolled && again && missing == "" && after.Vehicle != "none", "drove " + Text(Way(start, first)) + " m, then only " + Text(Way(first, second)) + " m in 2.5 s of typing, after the chat S drives it " + Text(Way(before, after)) + " m; message " + (missing == "" ? "everywhere" : "MISSING at " + missing) + "; picture " + picture);
            KeyOne(0x21, 200, false);
            Thread.Sleep(2500);
        });
        Point("chat 5 while down", () =>
        {
            Ready();
            Log log = ServerNow();
            Server("split_test down 3");
            log.Need("lethal hit on Player3" + @": health=\d+ down=1", 10, "player 3 did not go down");
            Thread.Sleep(2000);
            MarkAll();
            Keys(3, "key y", "wait 300", "type Help, I am down");
            string picture = Shot("chat-down");
            Keys(3, "key enter");
            string missing = Everywhere(3, "Help, I am down");
            Check("chat 5 while down", missing == "" && ChatClosed(3), (missing == "" ? "all four windows have it" : "MISSING at " + missing) + "; picture " + picture);
            Server("split_test revive 3");
            Thread.Sleep(2500);
        });
        Point("chat 6 in a scene", () =>
        {
            StartScene();
            Thread.Sleep(2000);
            MarkAll();
            // One of the two windows with a keyboard shows the scene; the other one lies behind it.
            int who = m_player[1].Last("Chat not opened") == null ? 1 : 3;
            Keys(who, "key y", "wait 400", "type Nice view here");
            if (ChatClosed(who)) { who = 4 - who; Keys(who, "key y", "wait 400", "type Nice view here"); }
            string picture = Shot("chat-scene");
            Keys(who, "key enter");
            string missing = Everywhere(who, "Nice view here");
            SkipByAll();
            Settle();
            string after = Moves(who);
            Check("chat 6 in a scene", missing == "" && after == "", "player " + who + " wrote; " + (missing == "" ? "all four windows have it" : "MISSING at " + missing) + "; skipped by all afterwards, " + (after == "" ? "the keys move the player" : after) + "; picture " + picture);
        });
        Point("chat 7 other keyboards", () =>
        {
            string text = "";
            Action<string, string, string[]> on = (name, layout, keys) =>
            {
                MarkAll();
                string wanted = keys[0];
                Keys(1, new[] { "layout " + layout, "key y", "wait 200" }.Concat(keys.Skip(1)).Concat(new[] { "wait 200", "key enter", "wait 300", "layout 0", "wait 1300" }).ToArray());
                string missing = Everywhere(1, wanted);
                text += name + ": " + (missing == "" ? "right" : "WRONG, " + Line(m_player[1].Last("CHAT GOT"), "nothing came")) + "; ";
            };
            on("German", "00000407", new[] { "Zoe: \u00e4\u00f6\u00fc\u00df \u00c4 @ {x}", "type Zoe: \u00e4\u00f6\u00fc\u00df \u00c4 @ {x}" });
            on("German dead key", "00000407", new[] { "caf\u00e9", "type caf", "scan 0d", "type e" });
            on("French", "0000040c", new[] { "\u00e9\u00e0\u00e7 \u00ea, azerty!", "type \u00e9\u00e0\u00e7 ", "scan 1a", "type e, azerty!" });
            on("Polish", "00000415", new[] { "zolw", "scan 38", "scan 2c", "scan 18", "scan 26", "scan 11" });
            on("Russian", "00000419", new[] { "hi 1", "scan 23", "scan 17", "scan 39", "scan 02" });
            on("US", "00000409", new[] { "It's #1 ~ \\o/ (ok)", "type It's #1 ~ \\o/ (ok)" });
            Check("chat 7 other keyboards", !text.Contains("WRONG"), text);
        });
        Point("chat 8 what another PC could send", () =>
        {
            string text = "";
            Thread.Sleep(5500);
            MarkAll();
            Keys(3, "burst 10", "wait 1500");
            int got = m_player[1].All(@"CHAT GOT number=3 [^\r\n]*text=burst ").Length;
            text += "10 at once: " + got + " came; ";
            bool good = got == 4;
            Thread.Sleep(5500);
            MarkAll();
            Keys(3, "text " + new string('x', 300), "text ~0AVORTEX: ~24" + "4red$1 ~00~1B[2J", "text %s%n%x ~FF", "wait 1000");
            Match lengthy = m_player[1].First(@"CHAT GOT number=3 [^\r\n]*length=(\d+) text=x");
            bool cut = lengthy != null && lengthy.Groups[1].Value == "96", clean = m_player[1].First(@"CHAT GOT number=3 name=\S+ length=\d+ text=VORTEX: 4red1 \[2J" + Eol) != null, plain = m_player[1].First(@"CHAT GOT number=3 [^\r\n]*text=%s%n%x ~FF" + Eol) != null;
            text += "300 letters: " + Line(lengthy, "nothing").Trim() + "; control characters and colours: " + (clean ? "gone" : "NOT as expected, " + Line(m_player[1].Last("CHAT GOT"), "nothing came")) + "; % signs: " + (plain ? "only text" : "NOT as expected") + "; ";
            Log log = ServerNow();
            MarkAll();
            Keys(3, "forge Player1", "wait 1500");
            bool refused = log.First("the game's own message is not passed on") != null && m_player[2].First("CHAT GOT") == null;
            Check("chat 8 what another PC could send", good && cut && clean && plain && refused, text + "the game's own chat in player 1's name: " + (refused ? "not passed on" : "NOT refused"));
        });
        Point("chat 9 settings page with the keyboard", () =>
        {
            m_player[1].Mark();
            KeyOne(0x3C, 120, false);
            m_player[1].Need("Pause menu opened", 5, "F2 did not open the keyboard player's pause menu");
            Thread.Sleep(800);
            KeyOne(0x48, 120, true); KeyOne(0x48, 120, true);
            m_player[1].Need(@"PAUSE open=1 [^\r\n]*item=CHAT", 4, "two rows up is not CHAT");
            KeyOne(0x1C, 120, false);
            m_player[1].Need("CHATPAGE open=1 row=0", 4, "ENTER did not open the page");
            Thread.Sleep(500);
            string picture = Shot("chat-page");
            KeyOne(0x1C, 120, false);
            m_player[1].Need("CHATPAGE open=1 row=0 waits=1", 4, "ENTER on CHAT KEY does not wait for a key");
            Thread.Sleep(300);
            KeyOne(0x11, 120, false);
            bool refused = m_player[1].Wait(@"CHATPAGE open=1 row=0 waits=1 [^\r\n]*message=W IS ALREADY", 4) != null;
            KeyOne(0x25, 120, false);
            bool taken = m_player[1].Wait(@"CHATPAGE open=1 row=0 waits=0 [^\r\n]*message=K OPENS THE CHAT", 4) != null;
            KeyOne(0x50, 120, true); KeyOne(0x4D, 120, true); KeyOne(0x4D, 120, true); KeyOne(0x4D, 120, true);
            bool corner = m_player[1].Wait("CHATPAGE open=1 row=1 waits=0 corner=3", 4) != null;
            KeyOne(0x50, 120, true); KeyOne(0x4B, 120, true); KeyOne(0x4B, 120, true); KeyOne(0x4B, 120, true);
            bool opacity = m_player[1].Wait("CHATPAGE open=1 row=2 waits=0 corner=3 opacity=50", 4) != null;
            string changed = Shot("chat-page-changed");
            KeyOne(0x01, 120, false); Thread.Sleep(300); KeyOne(0x01, 120, false); Thread.Sleep(800);
            string file = Path.Combine(a, "Player1", "chat.cfg"), kept = File.Exists(file) ? File.ReadAllText(file).Replace("\r", "").Replace("\n", " ") : "no file";
            MarkAll();
            Keys(1, "key y", "wait 400");
            bool old = !ChatClosed(1);
            if (old) Keys(1, "key escape", "wait 500");
            Keys(1, "key k", "wait 400", "type Top right", "key enter");
            string missing = Everywhere(1, "Top right"), moved = Shot("chat-top-right");
            Check("chat 9 settings page with the keyboard", refused && taken && corner && opacity && kept.Contains("key k corner 3 opacity 50 hide 1") && !old && missing == "",
                "W refused: " + refused + ", K taken: " + taken + ", corner: " + corner + ", opacity: " + opacity + ", kept: " + kept + "; Y opens it still: " + old + ", K sends: " + (missing == "") + "; pictures " + picture + ", " + changed + ", " + moved);
        });
        Point("chat 9 by mouse, and standard settings", () =>
        {
            m_player[1].Mark();
            KeyOne(0x3C, 120, false);
            m_player[1].Need("Pause menu opened", 5, "F2 did not open the keyboard player's pause menu");
            Thread.Sleep(800);
            KeyOne(0x48, 120, true); KeyOne(0x48, 120, true); KeyOne(0x1C, 120, false);
            m_player[1].Need("CHATPAGE open=1", 4, "ENTER did not open the page");
            Action<string> click = where =>
            {
                WriteWhole(Path.Combine(a, "Player1", "mouse.txt"), "feed click " + where + "\r\n");
                m_player[1].Need(@"\[SplitTest\] MOUSE feed click " + where + "[^\\r\\n]*sent", 6, "the click was not sent");
                Thread.Sleep(500);
            };
            click("chat3");
            bool hide = m_player[1].Wait("CHATPAGE open=1 row=3 [^\\r\\n]*hide=0", 3) != null;
            click("chat2");
            bool opacity = m_player[1].Wait("CHATPAGE open=1 row=2 [^\\r\\n]*opacity=60", 3) != null;
            click("chat4");
            bool standard = m_player[1].Wait("CHATPAGE open=1 row=4 waits=0 corner=0 opacity=80 hide=1", 3) != null;
            click("chat5");
            bool closed = m_player[1].Wait("CHATPAGE open=0", 3) != null;
            KeyOne(0x01, 120, false);
            Thread.Sleep(800);
            Check("chat 9 by mouse, and standard settings", hide && opacity && standard && closed, "auto-hide: " + hide + ", opacity: " + opacity + ", standard settings: " + standard + ", back: " + closed);
        });
        Point("chat 9 settings page with the controller, kept after a restart", () =>
        {
            Action open = () =>
            {
                m_player[4].Mark();
                m_pads.Tap(Slot(4), Xbox360Button.Back);
                m_player[4].Need("Pause menu opened", 5, "BACK did not open the pause menu");
                Thread.Sleep(900);
                m_pads.Tap(Slot(4), Xbox360Button.Up); m_pads.Tap(Slot(4), Xbox360Button.Up);
                m_player[4].Need(@"PAUSE open=1 [^\r\n]*item=CHAT", 4, "two rows up is not CHAT");
                m_pads.Tap(Slot(4), Xbox360Button.A);
                m_player[4].Need("CHATPAGE open=1 row=1", 4, "A did not open the page on PLACE");
            };
            open();
            m_pads.Tap(Slot(4), Xbox360Button.Right);
            bool corner = m_player[4].Wait("CHATPAGE open=1 row=1 waits=0 corner=1", 4) != null;
            string picture = Shot("chat-page-controller");
            m_pads.Tap(Slot(4), Xbox360Button.B); Thread.Sleep(500); m_pads.Tap(Slot(4), Xbox360Button.B); Thread.Sleep(800);
            guest.Mark();
            Leave(4);
            guest.Need("Player 4 left", 40, "the guest's launcher did not see player 4 leave");
            Thread.Sleep(4000);
            m_player[4].Fresh(DateTime.UtcNow);
            m_pads.Tap(Slot(4), Xbox360Button.Start, 200);
            m_player[4].Need(@"\[SplitTest\] HANDS (?!no player|nothing)(\w+)", 180, "player 4 did not come back");
            Thread.Sleep(10000);
            open();
            bool kept = m_player[4].Wait("CHATPAGE open=1 row=1 waits=0 corner=1", 3) != null;
            m_pads.Tap(Slot(4), Xbox360Button.B); Thread.Sleep(500); m_pads.Tap(Slot(4), Xbox360Button.B);
            Check("chat 9 settings page with the controller, kept after a restart", corner && kept, "corner changed: " + corner + ", the same in a new window: " + kept + "; picture " + picture);
        });
        Point("chat 10 fades out after 6 seconds", () =>
        {
            MarkAll();
            Keys(1, "key y", "wait 200", "type Fades out", "key enter");
            m_player[3].Need("CHAT GOT", 5, "the message did not come");   // only windows with a keyboard write "CHAT state"
            var watch = Stopwatch.StartNew();
            string seen = Shot("chat-shown");
            bool on = m_player[3].Wait("CHAT state=0 [^\\r\\n]*seen=1", 3) != null, off = m_player[3].Wait("CHAT state=0 [^\\r\\n]*seen=0", 10) != null;
            double after = watch.Elapsed.TotalSeconds;
            Keys(1, "key y", "wait 9000");
            bool typing = ChatState(1).Groups[1].Value == "2";
            string open = Shot("chat-stays-while-typing");
            Keys(1, "key escape", "wait 500");
            Check("chat 10 fades out after 6 seconds", on && off && after > 4.5 && after < 9 && typing, "gone after " + Text(after) + " s; 9 s of typing: " + (typing ? "still open" : "CLOSED") + "; pictures " + seen + ", " + open);
        });
        Point("chat 11 another window in front", () =>
        {
            if (!Win.Bring(Win.Player(3))) throw new NotRun("player 3's window does not come to the front on this PC");
            Thread.Sleep(800);
            m_player[3].Mark();
            Keys(3, "key y", "wait 400", "type half a line");
            bool open = !ChatClosed(3);
            Win.Bring(Win.Player(1));
            Thread.Sleep(1000);
            bool closed = m_player[3].Wait("Chat closed: the window is not in front", 4) != null;
            Thread.Sleep(400);
            closed &= ChatClosed(3);
            Win.Bring(Win.Player(3));
            Thread.Sleep(600);
            string after = Moves(3);
            // What was typed is there again. Then a window of the same PC comes to the front for a moment: the line waits.
            Keys(3, "key y", "wait 400");
            bool kept = ChatIs(3).Contains("line=half a line");
            m_player[3].Mark();
            Win.Bring(Win.Player(4));
            bool back = m_player[3].Wait("Keyboard focus taken back", 5) != null;
            Thread.Sleep(3500);
            bool waits = !ChatClosed(3) && m_player[3].First("Chat closed: ") == null;
            Keys(3, "key escape", "wait 500");
            Check("chat 11 another window in front", open && closed && after == "" && kept && back && waits, "open: " + open + ", closed by it: " + closed + "; " + (after == "" ? "the keys move the player" : after) + "; the text is there again: " + kept + "; window of player 4 in front: taken back " + back + ", the line stays open " + waits);
        });
        Point("chat 11 lost connection", () =>
        {
            m_player[3].Mark();
            guest.Mark();
            Keys(3, "key y", "wait 400", "type half a line");
            WriteLink("break 8");
            guest.Need("TEST CONNECTION break", 10, "the guest's launcher did not take the break");
            bool closed = m_player[3].Wait("Chat closed: no answer from the host", 12) != null;
            Thread.Sleep(9000);
            MarkAll();
            string after = Moves(3);
            Keys(3, "key y", "wait 300", "key escape", "wait 700", "key y", "wait 300", "type Here again", "key enter");
            string missing = Everywhere(3, "Here again");
            Check("chat 11 lost connection", closed && after == "" && missing == "", "closed by it: " + closed + "; " + (after == "" ? "the keys move the player" : after) + "; chat afterwards: " + (missing == "" ? "works" : "MISSING at " + missing));
        });
        Point("chat 11 checkpoint", () =>
        {
            Ready();
            MarkAll();
            Log log = ServerNow();
            // Typing when the team comes back at its checkpoint: open a line again and again until it does.
            Server("split_test safe 0\r\n" + string.Join("\r\n", Enumerable.Range(1, 4).Select(p => "split_test kill " + p)));
            var watch = Stopwatch.StartNew();
            Match wipe = null;
            while (wipe == null && watch.Elapsed.TotalSeconds < 90)
            {
                if (ChatClosed(1)) try { Keys(1, "key y", "wait 200", "type dead"); } catch (Fail) { }
                wipe = log.Wait("COOP wipe complete", 1);
            }
            if (wipe == null) throw new NotRun("no restart at the checkpoint within 90 s");
            bool closed = m_player[1].Wait("Chat closed: ", 5) != null;
            Thread.Sleep(6000);
            bool still = ChatClosed(1);
            string after = Moves(1);
            Check("chat 11 checkpoint", closed && still && after == "", Line(m_player[1].Last("Chat closed: "), "NOT closed") + "; " + (after == "" ? "the keys move the player" : after));
            Server("split_test safe 1");
        });
        Point("chat 11 level change", () =>
        {
            Ready();
            MarkAll();
            Keys(1, "key y", "wait 300", "type half a line");
            Keys(3, "key y", "wait 300", "type half a line");
            m_server.Mark();
            m_scenes.Clear();
            Server("split_test next village");
            bool first = m_player[1].Wait("Chat closed: ", 90) != null, second = m_player[3].Wait("Chat closed: ", 60) != null;
            m_server.Need("SKIP begin", 300, "the next chapter did not begin");
            Thread.Sleep(6000);
            SceneOn();
            SkipByAll();
            Settle();
            MarkAll();
            string one = Moves(1), three = Moves(3);
            Keys(3, "key y", "wait 300", "key escape", "wait 700", "key y", "wait 300", "type New chapter", "key enter");
            string missing = Everywhere(3, "New chapter");
            Check("chat 11 level change", first && second && one == "" && three == "" && missing == "", "closed: " + first + " and " + second + "; " + (one + three == "" ? "the keys move both players" : one + " " + three) + "; chat in the new chapter: " + (missing == "" ? "works" : "MISSING at " + missing) + "; picture " + Shot("chat-new-chapter"));
        });
        Point("chat errors in the logs", () =>
        {
            string odd = string.Join(" / ", Enumerable.Range(1, 4).SelectMany(p => new Log(m_player[p].FullName).All(@"(The console opened while[^\r\n]*|Chat not opened: console|Picture [^\r\n]*NOT loaded|CHAT DID [^\r\n]*NOT UNDERSTOOD|Malformed packet)").Select(m => "player " + p + ": " + m.Value)).Take(6));
            Check("chat errors in the logs", odd == "", odd == "" ? "none" : odd);
        });
    }

    // The lobby: the real menu hosts, the other PC is a launcher whose menu is this script.
    void ChatLobby()
    {
        if (m_pads.Most < 2) throw new NotRun("needs 2 free controller places");
        m_pads.Connect(2);
        string b = m_data + " B";
        Directory.CreateDirectory(Path.Combine(b, "Player1"));
        foreach (string file in new[] { "chat.cfg", "Player1\\chat.cfg" }) File.Delete(Path.Combine(m_data, file));
        File.WriteAllText(Path.Combine(m_data, "online.cfg"), "players 2\nlayout 0\nkeyboard 1\nsubtitles 0\npad1 " + m_pads.Place(0) + "\npad2 " + m_pads.Place(1) + "\npad3 -1\npad4 -1\nonlinesplit 1\n");
        File.WriteAllText(Path.Combine(b, "Player1", "name.cfg"), "BO\n");
        foreach (string file in new[] { "lobby-ask.txt", "lobby-chat-ask.txt", "lobby-chat.cfg", "link.txt" }) File.Delete(Path.Combine(b, file));
        var guest = new Log(Path.Combine(b, "Launcher.log"));
        Process other = null;
        Point("chat 12 in the lobby", () =>
        {
            Launch(LauncherExe, "-TestHelpers");
            OpenOnline();
            HostFromMenu(true, 2);
            guest.Mark();
            other = StartOther("-Join " + HostCode() + " -Lobby -WaitForPid " + OwnPid() + " -Players 1 -KeyboardPlayer 1 -Pads x -Subtitles 0 -TestHelpers -TestData B -TestPads x");
            guest.Need("In the game as player 3", 60, "the guest did not get in");
            if (State("lobby=open host=1 in=3 ", 10) == null) throw new Fail("the lobby does not show the guest");
            Action<string[]> keys = lines => { Feed(m_data, new Log(m_menu.FullName), lines); Thread.Sleep(300); };
            keys(new[] { "layout 00000409", "key y", "wait 300", "type Hi, chapter 3 ~ 4?" });
            string typing = Shot("lobby-chat-typing");
            keys(new[] { "key enter", "layout 0", "wait 1500" });
            string chat = Path.Combine(b, "lobby-chat.cfg");
            bool there = false;
            for (int i = 0; i < 20 && !there; ++i) { there = File.Exists(chat) && Regex.IsMatch(File.ReadAllText(chat), @"^\d+ 1 Hi, chapter 3 ~7E 4\?", RegexOptions.Multiline); Thread.Sleep(300); }
            m_menu.Mark();
            File.WriteAllText(Path.Combine(b, "lobby-chat-ask.txt"), "1 ~0A$4Chapter 4, f~FCr mich\nend\n");
            bool back = m_menu.Wait(@"LOBBYCHAT GOT number=3 name=BO text=4Chapter 4, f~FCr mich", 10) != null;
            string picture = Shot("lobby-chat");
            // ESC closes the line and not the lobby.
            keys(new[] { "key y", "wait 200", "type no", "key escape", "wait 700" });
            bool open = Newest().Contains("page=lobby");
            Check("chat 12 in the lobby", there && back && open, "the guest's PC has it: " + there + ", the guest's answer is in the lobby: " + back + ", ESC leaves the lobby open: " + open + "; pictures " + typing + ", " + picture);
        });
        if (other != null && !other.HasExited) { File.WriteAllText(Path.Combine(b, "lobby-ask.txt"), "leave 1\nend\n"); if (!other.WaitForExit(10000)) other.Kill(); }
        CloseGame();
    }
}
}
