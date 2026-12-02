using System;
using System.Globalization;
using System.IO;
using System.Text;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;

namespace Ml2Rec
{
    /// <summary>Whether the people recorded agreed. Every recording says so.</summary>
    public enum Consent
    {
        Obtained,
        /// <summary>For example a test without participants.</summary>
        NotRequired,
    }

    // A recording's folder: recording.vrs, and session.json, which tells what it is without opening it.
    sealed class SessionFolder
    {
        public const string Recording = "recording.vrs";
        const string Sidecar = "session.json";

        public string Path { get; }
        readonly JObject info;

        SessionFolder(string path, JObject info)
        {
            Path = path;
            this.info = info;
        }

        /// <summary>UTC time, app and label, in letters, digits, '-' and '_'.</summary>
        public static string Name(DateTime utc, string app, string label)
        {
            string name = utc.ToString("yyyyMMdd'T'HHmmss'Z'", CultureInfo.InvariantCulture) + "_" + Safe(app);
            return string.IsNullOrEmpty(label) ? name : name + "_" + Safe(label);
        }

        static string Safe(string s)
        {
            var sb = new StringBuilder(s.Length);
            foreach (char c in s) sb.Append((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ? c : '_');
            return sb.ToString();
        }

        /// <summary>A new folder under root, with a number after its name if one of that name is there.</summary>
        public static SessionFolder Create(string root, DateTime utc, string app, string label, JObject info)
        {
            string name = System.IO.Path.Combine(root, Name(utc, app, label)), path = name;
            for (int i = 2; Directory.Exists(path); ++i) path = name + "_" + i.ToString(CultureInfo.InvariantCulture);
            Directory.CreateDirectory(path);
            info["version"] = 1;
            info["label"] = label ?? "";
            info["started_utc"] = utc.ToString("o", CultureInfo.InvariantCulture);
            var folder = new SessionFolder(path, info);
            folder.Write("recording");
            return folder;
        }

        /// <summary>
        /// `status` is "recording", "complete", "ended_by_sleep" or "failed". One left at "recording" was cut off.
        /// `asleepS`: after a sleep, how long it lasted.
        /// </summary>
        public void Write(string status, JArray streams = null, double? asleepS = null)
        {
            info["status"] = status;
            if (asleepS.HasValue) info["asleep_s"] = Math.Round(asleepS.Value, 3);
            if (status != "recording") info["stopped_utc"] = DateTime.UtcNow.ToString("o", CultureInfo.InvariantCulture);
            if (streams != null) info["streams"] = streams;
            var files = new JArray();
            foreach (string f in Directory.GetFiles(Path, Recording + "*")) files.Add(System.IO.Path.GetFileName(f));
            info["files"] = files;
            // Replaced whole: a crash leaves the old one or the new one.
            string file = System.IO.Path.Combine(Path, Sidecar), next = file + ".new";
            File.WriteAllText(next, info.ToString(Formatting.Indented));
            if (File.Exists(file)) File.Replace(next, file, null);
            else File.Move(next, file);
        }

        public void Delete() => Directory.Delete(Path, true);
    }
}
