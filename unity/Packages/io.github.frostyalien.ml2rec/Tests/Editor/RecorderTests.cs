using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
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
        public void TheDriverStopsWhenTheAppQuits()
        {
            Recorder recorder = Started(new FakeSession(), root);
            var go = new UnityEngine.GameObject("driver");
            try
            {
                var driver = go.AddComponent<RecorderDriver>();
                driver.Recorder = recorder;
                typeof(RecorderDriver).GetMethod("OnApplicationQuit", BindingFlags.Instance | BindingFlags.NonPublic).Invoke(driver, null);
                Assert.IsFalse(recorder.IsRunning);
                Assert.AreEqual("complete", (string)Sidecar(recorder.FolderPath)["status"]);
            }
            finally
            {
                UnityEngine.Object.DestroyImmediate(go);
            }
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

        [Test]
        public void EndingSpanZeroSaysNo()
        {
            Recorder recorder = Started(new FakeSession(), root);
            Assert.IsFalse(recorder.EndSpan(0));
            Assert.IsTrue(recorder.EndSpan(recorder.BeginSpan("x")));
            Assert.Throws<ArgumentException>(() => recorder.EndSpan(7));
            recorder.Dispose();
        }

        [Test]
        public void DisposeDoesNotTellAFailedStopAgain()
        {
            var fake = new FakeSession { StopStatus = (int)Status.IO };
            Recorder recorder = Started(fake, root);
            Assert.Throws<InvalidOperationException>(() => recorder.Stop());
            Assert.AreEqual("failed", (string)Sidecar(recorder.FolderPath)["status"]);
            Assert.DoesNotThrow(() => recorder.Dispose());
            Assert.IsTrue(fake.Destroyed);
        }

        [Test]
        public void DisposeTellsTheFailureOfTheStopItMakes()
        {
            var fake = new FakeSession { StopStatus = (int)Status.IO };
            Recorder recorder = Started(fake, root);
            Assert.Throws<InvalidOperationException>(() => recorder.Dispose());
            Assert.IsTrue(fake.Destroyed);
        }

        [Test]
        public void DisposeWaitsForACallUnderWay()
        {
            var fake = new FakeSession { MarkGate = new ManualResetEventSlim() };
            Recorder recorder = Started(fake, root);
            Task<bool> mark = Task.Run(() => recorder.Mark("x"));
            Assert.IsTrue(fake.MarkEntered.Wait(5000));
            Task dispose = Task.Run(() => recorder.Dispose());
            Assert.IsFalse(dispose.Wait(200));
            Assert.IsFalse(fake.Destroyed);
            fake.MarkGate.Set();
            Assert.IsTrue(mark.Result);
            Assert.IsTrue(dispose.Wait(5000));
            Assert.IsTrue(fake.Destroyed);
        }

        [Test]
        public void AfterDisposeTheAnyThreadCallsSayNo()
        {
            var fake = new FakeSession();
            Recorder recorder = Started(fake, root);
            recorder.Dispose();
            Assert.IsFalse(recorder.Mark("x"));
            Assert.AreEqual(0, recorder.BeginSpan("x"));
            Assert.IsFalse(recorder.EndSpan(1));
            Assert.IsFalse(recorder.TryGetLatestGaze(out _));
            Assert.IsFalse(recorder.TryGetGazeAt(1, out _));
            Assert.IsFalse(recorder.TryGetHealth(out _));
            recorder.NoteState("pause");
            recorder.DiscardAsync().Wait();
            recorder.Dispose();
            Assert.AreEqual(0, fake.UsedAfterDestroy);
            CollectionAssert.AreEqual(new[] { "start", "stop", "destroy" }, fake.Lifecycle);
        }
    }

    // Records the lifecycle calls; one stream, labelled "imu".
    sealed unsafe class FakeSession : INativeSession
    {
        public int StopStatus;
        // Stop waits for it, if it is set.
        public ManualResetEventSlim StopGate;
        public readonly List<string> Lifecycle = new List<string>();
        public volatile bool Destroyed;
        public int UsedAfterDestroy;
        // Mark sets the first and waits for the second, if it is set.
        public readonly ManualResetEventSlim MarkEntered = new ManualResetEventSlim();
        public ManualResetEventSlim MarkGate;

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

        public int Mark(string name, string payloadJson, long tNs)
        {
            MarkEntered.Set();
            MarkGate?.Wait();
            return Use();
        }

        public int BeginSpan(string name, string payloadJson, long tNs, out long id)
        {
            id = 1;
            return Use();
        }

        public int EndSpan(long id, string payloadJson, long tNs) => id == 1 ? Use() : (int)Status.InvalidArg;
        public int NoteState(string name) => Use();

        int Use()
        {
            if (Destroyed) Interlocked.Increment(ref UsedAfterDestroy);
            return 0;
        }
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
            return Use();
        }

        public int LatestGaze(NativeGazeSample* sample) => Use();
        public int GazeAt(long tNs, NativeGazeSample* sample) => Use();
        public string LastError() => "";

        public void Destroy()
        {
            Note("destroy");
            Destroyed = true;
        }
    }
}
