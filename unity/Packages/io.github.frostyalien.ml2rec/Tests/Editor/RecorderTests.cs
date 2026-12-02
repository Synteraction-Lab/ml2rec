using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Ml2Rec.Native;
using Newtonsoft.Json.Linq;
using NUnit.Framework;

namespace Ml2Rec.Tests
{
    // The recorder's lifecycle, with a stand-in for the native core.
    public sealed class RecorderTests
    {
        string root;

        [SetUp]
        public void SetUp()
        {
            root = Path.Combine(Path.GetTempPath(), "ml2rec_" + Guid.NewGuid());
            Directory.CreateDirectory(root);
        }

        [TearDown]
        public void TearDown() => Directory.Delete(root, true);

        static Recorder Started(FakeSession fake, string root)
        {
            var recorder = new Recorder(fake);
            recorder.SetConsent(Consent.NotRequired, "test");
            Assert.AreEqual(Status.Ok, recorder.StartSession(root, "x"));
            return recorder;
        }

        static JObject Sidecar(string folder) => JObject.Parse(File.ReadAllText(Path.Combine(folder, "session.json")));

        [Test]
        public void StopTellsTheFolderTheRecordingIsComplete()
        {
            var fake = new FakeSession();
            Recorder recorder = Started(fake, root);
            Assert.IsTrue(recorder.IsRunning);
            recorder.Stop();
            Assert.AreEqual("complete", (string)Sidecar(recorder.FolderPath)["status"]);
            Assert.AreEqual("imu", (string)Sidecar(recorder.FolderPath)["streams"][0]["label"]);
            recorder.Dispose();
            CollectionAssert.AreEqual(new[] { "start", "stop", "destroy" }, fake.Lifecycle);
        }

        [Test]
        public void DiscardAfterStopDeletesTheRecording()
        {
            var fake = new FakeSession();
            Recorder recorder = Started(fake, root);
            recorder.StopAsync().Wait();
            recorder.DiscardAsync().Wait();
            Assert.IsFalse(Directory.Exists(recorder.FolderPath));
            CollectionAssert.AreEqual(new[] { "start", "stop", "discard" }, fake.Lifecycle);
        }

        [Test]
        public void DiscardWaitsForAStopUnderWay()
        {
            var fake = new FakeSession { StopGate = new ManualResetEventSlim() };
            Recorder recorder = Started(fake, root);
            Task stop = recorder.StopAsync();
            Task discard = recorder.DiscardAsync();
            Assert.IsFalse(discard.Wait(100));
            fake.StopGate.Set();
            Assert.IsTrue(discard.Wait(5000));
            Assert.IsTrue(stop.IsCompleted);
            Assert.IsFalse(Directory.Exists(recorder.FolderPath));
            CollectionAssert.AreEqual(new[] { "start", "stop", "discard" }, fake.Lifecycle);
        }
    }

    // Records the lifecycle calls; one stream, labelled "imu".
    sealed unsafe class FakeSession : INativeSession
    {
        public int StopStatus;
        // Stop waits for it, if it is set.
        public ManualResetEventSlim StopGate;
        public readonly List<string> Lifecycle = new List<string>();
        public bool Destroyed { get; private set; }

        void Note(string call)
        {
            lock (Lifecycle) Lifecycle.Add(call);
        }

        public int SetTag(string key, string value) => 0;
        public int Configure(string json) => 0;

        public int Start(string vrsPath)
        {
            Note("start");
            return 0;
        }

        public int Stop()
        {
            StopGate?.Wait();
            Note("stop");
            return StopStatus;
        }

        public int Discard()
        {
            Note("discard");
            return 0;
        }

        public int WriteFrame(FrameInput* input) => 0;
        public int Mark(string name, string payloadJson, long tNs) => 0;

        public int BeginSpan(string name, string payloadJson, long tNs, out long id)
        {
            id = 1;
            return 0;
        }

        public int EndSpan(long id, string payloadJson, long tNs) => id == 1 ? 0 : (int)Status.InvalidArg;
        public int NoteState(string name) => 0;
        public int StreamCount() => 1;

        public int StreamLabel(int stream, byte* label, uint capacity)
        {
            label[0] = (byte)'i';
            label[1] = (byte)'m';
            label[2] = (byte)'u';
            label[3] = 0;
            return 0;
        }

        public int GetStats(int stream, out StreamStats stats)
        {
            stats = default;
            return 0;
        }

        public int GetHealth(out Health health)
        {
            health = default;
            return 0;
        }

        public int LatestGaze(NativeGazeSample* sample) => (int)Status.State;
        public int GazeAt(long tNs, NativeGazeSample* sample) => (int)Status.State;
        public string LastError() => "";

        public void Destroy()
        {
            Note("destroy");
            Destroyed = true;
        }
    }
}
