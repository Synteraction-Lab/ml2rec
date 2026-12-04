using System;
using System.Collections.Generic;

namespace Ml2Rec.Samples
{
    /// <summary>Something about a recording that the wearer should see, and its lamp.</summary>
    public readonly struct Problem
    {
        public readonly Lamp Lamp;
        public readonly string Text;

        public Problem(Lamp lamp, string text)
        {
            Lamp = lamp;
            Text = text;
        }
    }

    /// <summary>What is wrong with a recording, worst first. While recording, the panel shows only this.</summary>
    public static class Problems
    {
        /// <summary>
        /// Android's thermal status from which the headset is hot (moderate) and too hot (critical). The recorder warns
        /// in the file from moderate and stops at emergency.
        /// </summary>
        public const int Hot = 2, TooHot = 4;

        /// <summary>Free storage that is low: the recorder warns below 512 MB and stops below 128 MB.</summary>
        public const long LowStorageBytes = 512L << 20;

        /// <summary>Storage that fills within this many seconds at the rate written is low too.</summary>
        public const double LowStorageSeconds = 15 * 60;

        const double Megabyte = 1024 * 1024;

        /// <summary>
        /// Fills found with the problems, the red ones first, and returns how many streams have none. droppedLastMinute
        /// holds what each stream dropped in about the last minute; health and device are null when not known.
        /// starting is how many streams wait for their first sample.
        /// </summary>
        public static int Find(IReadOnlyList<string> labels, IReadOnlyList<StreamStats> stats, IReadOnlyList<double> droppedLastMinute,
            Health? health, bool fileFailed, DeviceStatus? device, double bytesPerSecond, List<Problem> found, out int starting)
        {
            found.Clear();
            int red = 0, ok = 0;
            starting = 0;

            void Add(Lamp lamp, string text)
            {
                if (lamp == Lamp.Red) found.Insert(red++, new Problem(lamp, text));
                else found.Add(new Problem(lamp, text));
            }

            if (fileFailed || health?.FileFailed == true) Add(Lamp.Red, "The file cannot be written: nothing more is recorded");
            for (int i = 0; i < stats.Count; ++i)
            {
                switch (stats[i].State)
                {
                    case StreamState.Failed:
                        Add(Lamp.Red, labels[i] + " failed");
                        break;
                    case StreamState.Lost:
                        Add(Lamp.Orange, labels[i] + " lost: no samples for 2 s or more");
                        break;
                    case StreamState.Waiting:
                        ++starting;
                        break;
                    case StreamState.Running:
                        if (droppedLastMinute[i] > 0)
                            Add(Lamp.Orange, FormattableString.Invariant($"{labels[i]} dropped {droppedLastMinute[i]:F0} in the last minute"));
                        else
                            ++ok;
                        break;
                }
            }
            if (health is Health h && h.WriterLimitBytes > 0)
            {
                if (h.WriterBacklogBytes >= h.WriterLimitBytes)
                    Add(Lamp.Red, "The writer is behind: video is dropped");
                else if (h.WriterBacklogBytes * 2 >= h.WriterLimitBytes)
                    Add(Lamp.Orange, FormattableString.Invariant($"The writer is behind: {h.WriterBacklogBytes / Megabyte:F0} of {h.WriterLimitBytes / Megabyte:F0} MB"));
            }
            if (health?.SyncFailed == true) Add(Lamp.Orange, "A sync to the disk failed: a power cut may lose data");
            if (device is DeviceStatus d)
            {
                if (d.ThermalStatus >= Hot)
                    Add(d.ThermalStatus >= TooHot ? Lamp.Red : Lamp.Orange, "The headset is hot: thermal status " + Readout.Thermal(d.ThermalStatus));
                double left = Readout.SecondsLeft(d.FreeStorageBytes, bytesPerSecond);
                if (d.FreeStorageBytes >= 0 && d.FreeStorageBytes < LowStorageBytes)
                    Add(Lamp.Orange, Readout.Size(d.FreeStorageBytes) + " of storage left");
                else if (left < LowStorageSeconds)
                    Add(Lamp.Orange, "The storage is full in " + Readout.Span(left));
            }
            return ok;
        }

        /// <summary>The line under the problems: "19 streams OK", "18 other streams OK, 1 starting".</summary>
        public static string Summary(int ok, int starting, bool problems)
        {
            string streams = ok == 1 ? "stream" : "streams";
            string line = problems ? $"{ok} other {streams} OK" : $"{ok} {streams} OK";
            return starting > 0 ? $"{line}, {starting} starting" : line;
        }
    }
}
