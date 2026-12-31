// Second by second, where the server and each window had the players, the cars they used and whoever is named: only the seconds
// in which somebody is off. For reading by a person; Sync.cs judges. Reads the files line by line, so they may be large. C# 5.
using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;

namespace SplitDrive
{
public static class Timeline
{
    class Second { public string Level; public bool Scene; public Dictionary<string, string[]> Things = new Dictionary<string, string[]>(); }
    static double D(string text) { double value; double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out value); return value; }
    static string Short(string text) { return D(text).ToString("0.0", CultureInfo.InvariantCulture); }

    static SortedDictionary<long, Second> Read(string path, HashSet<string> cars, Regex names)
    {
        var all = new SortedDictionary<long, Second>();
        if (!File.Exists(path)) return all;
        using (var reader = new StreamReader(new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete)))
        {
            string line;
            Second now = null;
            while ((line = reader.ReadLine()) != null)
            {
                if (line.Length < 3 || line[1] != ' ' || "TPAV".IndexOf(line[0]) < 0) continue;
                if (line[0] == 'A' && (names == null || !names.IsMatch(line))) continue;
                string[] part = line.Split(' ');
                if (line[0] == 'T')
                {
                    now = null;
                    long at;
                    // The first one of each second.
                    if (part.Length == 5 && long.TryParse(part[1], out at) && !all.ContainsKey(at / 1000)) all[at / 1000] = now = new Second { Level = part[2], Scene = part[3] != "0" };
                    continue;
                }
                if (now == null) continue;
                if (line[0] == 'P' && part.Length >= 13) { now.Things[part[1]] = new[] { part[2], part[3], part[4], part[9] == "none" ? "" : " in " + part[9] + "/" + part[10], part[5] == "1" ? " down" : "" }; if (part[9] != "none") cars.Add(part[9]); }
                else if (line[0] == 'A' && part.Length >= 9) now.Things[part[1]] = new[] { part[2], part[3], part[4], part[5] == "0" ? " dead" : "", "" };
                else if (line[0] == 'V' && part.Length >= 8) now.Things["car:" + part[1]] = new[] { part[2], part[3], part[4], "", "" };
            }
        }
        return all;
    }

    // files: name -> path, the server first. Returns how many lines it wrote.
    public static int Write(string output, string[] names, string[] paths, string also)
    {
        var cars = new HashSet<string>();
        Regex who = string.IsNullOrEmpty(also) ? null : new Regex(also);
        var files = paths.Select(p => Read(p, cars, who)).ToArray();
        int lines = 0;
        using (var writer = new StreamWriter(output))
        {
            writer.WriteLine("Seconds of the PC's clock. Only where a window is more than 1.5 m off or has another seat. Files: " + string.Join(", ", names.Select((n, i) => n + " " + files[i].Count + " s")));
            string level = "";
            var off = new Dictionary<string, int>();
            foreach (var moment in files[0])
            {
                if (moment.Value.Level != level) writer.WriteLine("== " + moment.Key + " " + (level = moment.Value.Level));
                foreach (var thing in moment.Value.Things)
                {
                    if (thing.Key.StartsWith("car:") && !cars.Contains(thing.Key.Substring(4))) continue;
                    string[] s = thing.Value;
                    string text = "";
                    for (int i = 1; i < files.Length; ++i)
                    {
                        Second there;
                        string[] m;
                        if (!files[i].TryGetValue(moment.Key, out there) || there.Level != level) continue;
                        if (!there.Things.TryGetValue(thing.Key, out m)) { text += " | " + names[i] + " MISSING"; continue; }
                        double way = Math.Sqrt(Enumerable.Range(0, 3).Sum(k => (D(s[k]) - D(m[k])) * (D(s[k]) - D(m[k]))));
                        if (way > 1.5 || s[3] != m[3]) text += " | " + names[i] + " " + way.ToString("0.0", CultureInfo.InvariantCulture) + " m off at " + Short(m[0]) + "," + Short(m[1]) + "," + Short(m[2]) + m[3] + m[4];
                    }
                    if (text == "") { off.Remove(thing.Key); continue; }
                    int count;
                    off.TryGetValue(thing.Key, out count);
                    off[thing.Key] = ++count;
                    // What lasts is written every fifth second only.
                    if (count > 5 && count % 5 != 0) continue;
                    ++lines;
                    writer.WriteLine(moment.Key + (moment.Value.Scene ? " (scene)" : "") + " " + thing.Key + " " + Short(s[0]) + "," + Short(s[1]) + "," + Short(s[2]) + s[3] + s[4] + text);
                }
            }
        }
        return lines;
    }
}
}
