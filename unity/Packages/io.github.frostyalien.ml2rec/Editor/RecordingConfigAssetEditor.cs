using System;
using System.Globalization;
using System.Linq;
using Newtonsoft.Json;
using Newtonsoft.Json.Linq;
using UnityEditor;
using UnityEngine;

namespace Ml2Rec.Editor
{
    // Every stream of the registry with its options, and, live, what the configuration records and costs.
    [CustomEditor(typeof(RecordingConfigAsset))]
    sealed class RecordingConfigAssetEditor : UnityEditor.Editor
    {
        bool showJson;

        public override void OnInspectorGUI()
        {
            var asset = (RecordingConfigAsset)target;
            JObject json;
            try
            {
                json = Registry.Parse(asset.Json);
            }
            catch (Exception e)
            {
                EditorGUILayout.HelpBox("Not a JSON object: " + e.Message, MessageType.Error);
                DrawDefaultInspector();
                return;
            }
            EditorGUI.BeginChangeCheck();
            DrawPreset(json);
            DrawSession(json);
            JObject presetStreams = Registry.Presets[(string)json["preset"] ?? ""]?["streams"] as JObject ?? new JObject();
            foreach (JProperty entry in ((JObject)Registry.Document["streams"]).Properties())
                if ((bool?)entry.Value["always"] != true) DrawStream(json, entry, presetStreams);
            DrawOutputs(json);
            if (EditorGUI.EndChangeCheck())
            {
                Undo.RecordObject(asset, "Change recording config");
                asset.Json = json.ToString(Formatting.None);
                EditorUtility.SetDirty(asset);
            }
            EditorGUILayout.Space();
            DrawResolved(asset);
            showJson = EditorGUILayout.Foldout(showJson, "JSON");
            if (showJson) DrawDefaultInspector();
        }

        static JObject Streams(JObject json) => json["streams"] as JObject ?? (JObject)(json["streams"] = new JObject());

        static void DrawPreset(JObject json)
        {
            string[] names = new[] { "(none)" }.Concat(RecordingConfig.Presets).ToArray();
            int index = Math.Max(0, Array.IndexOf(names, (string)json["preset"]));
            int chosen = EditorGUILayout.Popup("Preset", index, names);
            if (chosen == 0) json.Remove("preset");
            else json["preset"] = names[chosen];
        }

        static void DrawSession(JObject json)
        {
            foreach (JProperty option in ((JObject)Registry.Document["session"]).Properties())
            {
                JToken value = json[option.Name] ?? option.Value["default"];
                JToken chosen = OptionField(ObjectNames.NicifyVariableName(option.Name), option.Value, value);
                if (!JToken.DeepEquals(chosen, value)) json[option.Name] = chosen;
            }
        }

        static void DrawStream(JObject json, JProperty entry, JObject presetStreams)
        {
            JObject streams = Streams(json);
            var own = streams[entry.Name] as JObject;
            bool inPreset = presetStreams[entry.Name] != null;
            bool enabled = own != null ? (bool?)own["enabled"] ?? true : inPreset;
            bool now = EditorGUILayout.ToggleLeft(entry.Name, enabled, EditorStyles.boldLabel);
            if (now != enabled)
            {
                if (own == null) streams[entry.Name] = own = new JObject();
                if (now == inPreset) own.Remove("enabled");
                else own["enabled"] = now;
                if (!own.HasValues) streams.Remove(entry.Name);
            }
            if (!now || !(entry.Value["options"] is JObject options)) return;
            EditorGUI.indentLevel++;
            foreach (JProperty option in options.Properties())
            {
                JToken value = own?[option.Name] ?? presetStreams[entry.Name]?[option.Name] ?? option.Value["default"];
                JToken chosen = OptionField(option.Name, option.Value, value);
                if (JToken.DeepEquals(chosen, value)) continue;
                if (own == null) streams[entry.Name] = own = new JObject();
                own[option.Name] = chosen;
            }
            EditorGUI.indentLevel--;
        }

        static JToken OptionField(string label, JToken option, JToken value)
        {
            switch ((string)option["type"])
            {
                case "choice":
                    string[] choices = option["choices"].Values<string>().ToArray();
                    return choices[EditorGUILayout.Popup(label, Math.Max(0, Array.IndexOf(choices, (string)value)), choices)];
                case "integer":
                    return Math.Clamp(EditorGUILayout.LongField(label, (long)value), (long)option["min"], (long)option["max"]);
                default:
                    return Math.Clamp(EditorGUILayout.DoubleField(label, (double)value), (double)option["min"], (double)option["max"]);
            }
        }

        static void DrawOutputs(JObject json)
        {
            EditorGUILayout.LabelField("Wanted outputs", EditorStyles.boldLabel);
            var wanted = json["outputs"] as JArray ?? new JArray();
            foreach (JProperty output in ((JObject)Registry.Document["outputs"]).Properties())
            {
                bool was = wanted.Any(o => (string)o == output.Name);
                bool now = EditorGUILayout.ToggleLeft(output.Name, was);
                if (now && !was) wanted.Add(output.Name);
                if (!now && was) wanted.Remove(wanted.First(o => (string)o == output.Name));
            }
            if (wanted.Count > 0) json["outputs"] = wanted;
            else json.Remove("outputs");
        }

        static void DrawResolved(RecordingConfigAsset asset)
        {
            ResolvedConfig resolved;
            try
            {
                resolved = asset.ToConfig().Resolve();
            }
            catch (ConfigException e)
            {
                EditorGUILayout.HelpBox(string.Join("\n", e.Errors), MessageType.Error);
                return;
            }
            EditorGUILayout.LabelField("Records", EditorStyles.boldLabel);
            foreach (string stream in resolved.Streams)
            {
                string why = resolved.Added.TryGetValue(stream, out string reason) ? "added: " + reason : "";
                EditorGUILayout.LabelField(stream, why);
            }
            EditorGUILayout.LabelField("Outputs it supports", string.Join(", ", resolved.SupportedOutputs));
            foreach (var missing in resolved.UnsupportedOutputs)
                EditorGUILayout.LabelField("Not " + missing.Key, "lacks " + string.Join(", ", missing.Value));
            foreach (string warning in resolved.Warnings) EditorGUILayout.HelpBox(warning, MessageType.Warning);
            double mb = resolved.BytesPerSecond / 1e6;
            EditorGUILayout.HelpBox(string.Format(CultureInfo.InvariantCulture,
                "About {0:F1} MB/s, {1:F1} GB/h, {2} hardware encoder sessions. Estimated from the registry, not measured: " +
                "a preset file says what was measured.", mb, mb * 3.6, resolved.EncoderSessions), MessageType.Info);
        }
    }
}
