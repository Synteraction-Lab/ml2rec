using System;
using System.Collections.Generic;
using System.Text;

namespace Ml2Rec.Samples
{
    /// <summary>The configurations to choose from: the registry's presets, then the app's own assets.</summary>
    public sealed class ConfigChoices
    {
        readonly List<string> names = new List<string>();
        // Null for a preset.
        readonly List<RecordingConfigAsset> assets = new List<RecordingConfigAsset>();

        public ConfigChoices(IEnumerable<string> presets, IEnumerable<RecordingConfigAsset> configs)
        {
            foreach (string preset in presets)
            {
                names.Add(preset);
                assets.Add(null);
            }
            foreach (RecordingConfigAsset config in configs)
            {
                if (config == null) continue;
                names.Add(config.name);
                assets.Add(config);
            }
        }

        public int Count => names.Count;

        public string Name(int choice) => names[choice];

        /// <summary>The choice with this name, or -1.</summary>
        public int IndexOf(string name) => names.IndexOf(name);

        public RecordingConfig Config(int choice) => assets[choice] != null ? assets[choice].ToConfig() : RecordingConfig.FromPreset(names[choice]);

        /// <summary>What a configuration records, what it costs and what it asks for.</summary>
        public static string Describe(ResolvedConfig config)
        {
            var text = new StringBuilder();
            text.Append("Records ").Append(string.Join(", ", config.Streams)).Append('\n');
            foreach (KeyValuePair<string, string> added in config.Added)
                text.Append("Added ").Append(added.Key).Append(": ").Append(added.Value).Append('\n');
            double megabytes = config.BytesPerSecond / (1024 * 1024);
            text.Append(FormattableString.Invariant($"About {megabytes:F1} MB/s, {megabytes * 3600 / 1024:F1} GB an hour"));
            if (config.EncoderSessions > 0) text.Append(", ").Append(config.EncoderSessions).Append(" video encoder sessions");
            text.Append('\n');
            if (config.Permissions.Length > 0)
            {
                var asked = new string[config.Permissions.Length];
                for (int i = 0; i < asked.Length; ++i) asked[i] = PermissionName(config.Permissions[i]);
                text.Append("Asks for ").Append(string.Join(", ", asked)).Append('\n');
            }
            foreach (string warning in config.Warnings) text.Append("Warning: ").Append(warning).Append('\n');
            return text.ToString().TrimEnd('\n');
        }

        /// <summary>A permission's name for people.</summary>
        public static string PermissionName(string permission)
        {
            switch (permission)
            {
                case Permissions.Camera: return "the camera";
                case Permissions.EyeTracking: return "eye tracking";
                case Permissions.PupilSize: return "pupil size";
                default: return permission;
            }
        }
    }
}
