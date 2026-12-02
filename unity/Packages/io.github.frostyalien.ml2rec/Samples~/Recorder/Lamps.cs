using System;
using Ml2Rec.Native;

namespace Ml2Rec.Samples
{
    /// <summary>The colour of a light on the panel.</summary>
    public enum Lamp
    {
        /// <summary>Nothing is recorded.</summary>
        Off,
        /// <summary>Started, no sample yet.</summary>
        Waiting,
        Green,
        Orange,
        Red,
    }

    /// <summary>What the panel's lights and their text say, from the recorder's counters.</summary>
    public static class Lamps
    {
        const double Megabyte = 1024 * 1024;

        /// <summary>
        /// A stream's light: green while it runs, orange while it drops samples or has lost them, red once it has
        /// failed. droppedSince is how many samples it dropped since the last look.
        /// </summary>
        public static Lamp ForStream(StreamState state, ulong droppedSince)
        {
            switch (state)
            {
                case StreamState.Waiting: return Lamp.Waiting;
                case StreamState.Running: return droppedSince > 0 ? Lamp.Orange : Lamp.Green;
                case StreamState.Lost: return Lamp.Orange;
                case StreamState.Failed: return Lamp.Red;
                default: return Lamp.Off;
            }
        }

        public static string StreamText(StreamStats stats)
        {
            string counts = stats.FramesDropped > 0
                ? FormattableString.Invariant($"{stats.FramesWritten} written, {stats.FramesDropped} dropped")
                : FormattableString.Invariant($"{stats.FramesWritten} written");
            switch (stats.State)
            {
                case StreamState.Waiting: return "waiting for its first sample";
                case StreamState.Running: return FormattableString.Invariant($"{stats.RateHz:F0} Hz, {counts}");
                case StreamState.Lost: return "LOST, " + counts;
                case StreamState.Failed: return "FAILED, " + counts;
                default: return counts;
            }
        }

        /// <summary>
        /// The file writer's light: red once a write has failed or when it is so far behind that video is dropped,
        /// orange half way there or once a sync to the disk has failed. health is null when nothing is recorded.
        /// </summary>
        public static Lamp ForWriter(Health? health, bool fileFailed)
        {
            if (fileFailed) return Lamp.Red;
            if (health == null) return Lamp.Off;
            Health h = health.Value;
            if (h.FileFailed != 0) return Lamp.Red;
            if (h.WriterLimitBytes > 0 && h.WriterBacklogBytes >= h.WriterLimitBytes) return Lamp.Red;
            if (h.SyncFailed != 0) return Lamp.Orange;
            if (h.WriterLimitBytes > 0 && h.WriterBacklogBytes * 2 >= h.WriterLimitBytes) return Lamp.Orange;
            return Lamp.Green;
        }

        public static string WriterText(Health? health, bool fileFailed)
        {
            if (fileFailed || health?.FileFailed > 0) return "the file cannot be written: nothing more is recorded";
            if (health == null) return "not writing";
            Health h = health.Value;
            string text = FormattableString.Invariant($"{h.WriterBacklogBytes / Megabyte:F1} MB to write; video is dropped from {h.WriterLimitBytes / Megabyte:F0} MB");
            return h.SyncFailed != 0 ? text + "; a sync failed, a power cut may lose data" : text;
        }
    }
}
