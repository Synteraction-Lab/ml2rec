using System.IO;
using System.Text;
using Ml2Rec.Native;
using UnityEngine;

namespace Ml2Rec
{
    /// <summary>Device probes: encoders, codec capabilities and Camera2 characteristics, as JSON.</summary>
    public static class Probes
    {
        public static int Encoders(string outDir) => NativeMethods.ml2rec_probe_encoders(outDir);

        public static int Camera2(string jsonPath) => NativeMethods.ml2rec_probe_camera2(jsonPath);

        /// <summary>Writes Android's MediaCodecList view of every video encoder.</summary>
        public static void CodecList(string jsonPath)
        {
            var sb = new StringBuilder("{\"probe\":\"media_codec_list\",\"encoders\":[");
            using (var list = new AndroidJavaObject("android.media.MediaCodecList", 1 /* ALL_CODECS */))
            {
                AndroidJavaObject[] infos = list.Call<AndroidJavaObject[]>("getCodecInfos");
                bool first = true;
                foreach (AndroidJavaObject info in infos)
                {
                    if (!info.Call<bool>("isEncoder")) continue;
                    foreach (string type in info.Call<string[]>("getSupportedTypes"))
                    {
                        if (!type.StartsWith("video/")) continue;
                        if (!first) sb.Append(',');
                        first = false;
                        AppendCodec(sb, info, type);
                    }
                }
            }
            sb.Append("]}");
            File.WriteAllText(jsonPath, sb.ToString());
        }

        static void AppendCodec(StringBuilder sb, AndroidJavaObject info, string type)
        {
            sb.Append("{\"name\":\"").Append(info.Call<string>("getName")).Append("\",\"type\":\"").Append(type).Append('"');
            sb.Append(",\"hardware\":").Append(info.Call<bool>("isHardwareAccelerated") ? "true" : "false");
            sb.Append(",\"software_only\":").Append(info.Call<bool>("isSoftwareOnly") ? "true" : "false");
            sb.Append(",\"vendor\":").Append(info.Call<bool>("isVendor") ? "true" : "false");
            using (AndroidJavaObject caps = info.Call<AndroidJavaObject>("getCapabilitiesForType", type))
            {
                sb.Append(",\"max_instances\":").Append(caps.Call<int>("getMaxSupportedInstances"));
                sb.Append(",\"color_formats\":[");
                int[] formats = caps.Get<int[]>("colorFormats");
                for (int i = 0; i < formats.Length; ++i) sb.Append(i > 0 ? "," : "").Append(formats[i]);
                sb.Append("],\"profile_levels\":[");
                AndroidJavaObject[] levels = caps.Get<AndroidJavaObject[]>("profileLevels");
                for (int i = 0; i < levels.Length; ++i)
                    sb.Append(i > 0 ? "," : "").Append('[').Append(levels[i].Get<int>("profile")).Append(',').Append(levels[i].Get<int>("level")).Append(']');
                sb.Append(']');
                using (AndroidJavaObject enc = caps.Call<AndroidJavaObject>("getEncoderCapabilities"))
                {
                    if (enc != null)
                    {
                        sb.Append(",\"bitrate_mode_cq\":").Append(enc.Call<bool>("isBitrateModeSupported", 0) ? "true" : "false");
                        sb.Append(",\"bitrate_mode_vbr\":").Append(enc.Call<bool>("isBitrateModeSupported", 1) ? "true" : "false");
                        sb.Append(",\"bitrate_mode_cbr\":").Append(enc.Call<bool>("isBitrateModeSupported", 2) ? "true" : "false");
                        using (AndroidJavaObject q = enc.Call<AndroidJavaObject>("getQualityRange"))
                            sb.Append(",\"quality_range\":\"").Append(q.Call<string>("toString")).Append('"');
                    }
                }
                using (AndroidJavaObject video = caps.Call<AndroidJavaObject>("getVideoCapabilities"))
                {
                    if (video != null)
                    {
                        using (AndroidJavaObject w = video.Call<AndroidJavaObject>("getSupportedWidths"))
                            sb.Append(",\"widths\":\"").Append(w.Call<string>("toString")).Append('"');
                        using (AndroidJavaObject h = video.Call<AndroidJavaObject>("getSupportedHeights"))
                            sb.Append(",\"heights\":\"").Append(h.Call<string>("toString")).Append('"');
                        using (AndroidJavaObject b = video.Call<AndroidJavaObject>("getBitrateRange"))
                            sb.Append(",\"bitrate_range\":\"").Append(b.Call<string>("toString")).Append('"');
                        using (AndroidJavaObject points = video.Call<AndroidJavaObject>("getSupportedPerformancePoints"))
                        {
                            if (points != null)
                            {
                                int n = points.Call<int>("size");
                                sb.Append(",\"performance_points\":[");
                                for (int i = 0; i < n; ++i)
                                    using (AndroidJavaObject p = points.Call<AndroidJavaObject>("get", i))
                                        sb.Append(i > 0 ? "," : "").Append('"').Append(p.Call<string>("toString")).Append('"');
                                sb.Append(']');
                            }
                        }
                    }
                }
            }
            sb.Append('}');
        }
    }
}
