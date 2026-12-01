using System;
using System.IO;
using Newtonsoft.Json.Linq;
using NUnit.Framework;

namespace Ml2Rec.Tests
{
    public sealed class SessionFolderTests
    {
        static readonly DateTime Time = new DateTime(2026, 1, 2, 3, 4, 5, DateTimeKind.Utc);
        string root;

        [SetUp]
        public void SetUp()
        {
            root = Path.Combine(Path.GetTempPath(), "ml2rec_" + Guid.NewGuid());
            Directory.CreateDirectory(root);
        }

        [TearDown]
        public void TearDown() => Directory.Delete(root, true);

        static JObject Read(SessionFolder folder) => JObject.Parse(File.ReadAllText(Path.Combine(folder.Path, "session.json")));

        [TestCase("app", "p01", "20260102T030405Z_app_p01")]
        [TestCase("com.x.app", "../p 01", "20260102T030405Z_com_x_app____p_01")]
        [TestCase("app", "", "20260102T030405Z_app")]
        [TestCase("app", null, "20260102T030405Z_app")]
        public void IsNamedAfterTheTimeTheAppAndTheLabel(string app, string label, string expected)
        {
            Assert.AreEqual(expected, SessionFolder.Name(Time, app, label));
        }

        [Test]
        public void NeverReusesAFolder()
        {
            SessionFolder a = SessionFolder.Create(root, Time, "app", "x", new JObject());
            SessionFolder b = SessionFolder.Create(root, Time, "app", "x", new JObject());
            Assert.AreEqual(a.Path + "_2", b.Path);
        }

        [Test]
        public void TellsWhatItIsWhileRecordingAndAfter()
        {
            SessionFolder folder = SessionFolder.Create(root, Time, "app", "x", new JObject { ["preset"] = "cv_mr" });
            JObject info = Read(folder);
            Assert.AreEqual("recording", (string)info["status"]);
            Assert.AreEqual("cv_mr", (string)info["preset"]);
            Assert.IsNull(info["stopped_utc"]);
            foreach (string part in new[] { "recording.vrs", "recording.vrs_1" }) File.WriteAllText(Path.Combine(folder.Path, part), "");
            folder.Write("complete", new JArray(new JObject { ["label"] = "rgb_cv" }));
            info = Read(folder);
            Assert.AreEqual("complete", (string)info["status"]);
            Assert.AreEqual("rgb_cv", (string)info["streams"][0]["label"]);
            CollectionAssert.AreEquivalent(new[] { "recording.vrs", "recording.vrs_1" }, info["files"].ToObject<string[]>());
            Assert.IsNotNull(info["stopped_utc"]);
            Assert.AreEqual(3, Directory.GetFiles(folder.Path).Length, "no temporary file is left");
        }

        [Test]
        public void DeletesEverything()
        {
            SessionFolder folder = SessionFolder.Create(root, Time, "app", "x", new JObject());
            File.WriteAllText(Path.Combine(folder.Path, "recording.vrs"), "");
            folder.Delete();
            Assert.IsFalse(Directory.Exists(folder.Path));
        }
    }
}
