using System.Linq;
using NUnit.Framework;
using UnityEngine;

namespace Ml2Rec.Samples.Tests
{
    public class ConfigChoicesTests
    {
        RecordingConfigAsset asset;

        [SetUp]
        public void MakeAsset()
        {
            asset = ScriptableObject.CreateInstance<RecordingConfigAsset>();
            asset.name = "head_120hz";
            asset.Json = "{\"version\": 1, \"preset\": \"gaze_only\", \"streams\": {\"head_pose\": {\"rate_hz\": 120}}}";
        }

        [TearDown]
        public void DestroyAsset() => Object.DestroyImmediate(asset);

        [Test]
        public void ThePresetsComeFirstThenTheAssetsByName()
        {
            var choices = new ConfigChoices(RecordingConfig.Presets, new[] { null, asset });
            string[] presets = RecordingConfig.Presets.ToArray();
            Assert.AreEqual(presets.Length + 1, choices.Count);
            for (int i = 0; i < presets.Length; ++i) Assert.AreEqual(presets[i], choices.Name(i));
            Assert.AreEqual("head_120hz", choices.Name(presets.Length));
            Assert.AreEqual(presets.Length, choices.IndexOf("head_120hz"));
            Assert.AreEqual(-1, choices.IndexOf("no_such_preset"));
        }

        [Test]
        public void EachChoiceResolvesToItsConfiguration()
        {
            var choices = new ConfigChoices(new[] { "cv_mr" }, new[] { asset });
            Assert.AreEqual("cv_mr", choices.Config(0).Resolve().Preset);
            ResolvedConfig fromAsset = choices.Config(1).Resolve();
            Assert.AreEqual("gaze_only", fromAsset.Preset);
            StringAssert.IsMatch("\"head_pose\":\\{[^}]*\"rate_hz\":120(\\.0)?[,}]", fromAsset.Json);
        }

        [Test]
        public void TheSummarySaysWhatIsRecordedInAFewWords()
        {
            Assert.AreEqual("Video with and without the app, eyes, head, IMU", ConfigChoices.Summary(RecordingConfig.FromPreset("cv_mr").Resolve()));
            Assert.AreEqual("Video without the app, eyes, head, IMU", ConfigChoices.Summary(RecordingConfig.FromPreset("cv_only").Resolve()));
            Assert.AreEqual("Eyes, head, IMU", ConfigChoices.Summary(RecordingConfig.FromPreset("gaze_only").Resolve()));
            Assert.AreEqual("Eyes, head at 120 Hz, IMU", ConfigChoices.Summary(asset.ToConfig().Resolve()), "a rate set in the configuration");
        }

        [Test]
        public void TheFactsSayWhatItCostsAndWhatItAsksFor()
        {
            ResolvedConfig video = RecordingConfig.FromPreset("cv_mr").Resolve();
            StringAssert.IsMatch(@"^\d+\.\d MB/s$", ConfigChoices.Rate(video));
            StringAssert.IsMatch(@"^about \d+\.\d GB an hour\. Asks for the camera, eye tracking and pupil size\.$", ConfigChoices.Facts(video));
            StringAssert.IsMatch(@"^about \d+\.\d GB an hour\. Asks for eye tracking and pupil size\.$",
                ConfigChoices.Facts(RecordingConfig.FromPreset("gaze_only").Resolve()));
        }

        [Test]
        public void TheFactsSayHowLongTheFreeStorageLasts()
        {
            const double megabyte = 1024 * 1024;
            ResolvedConfig gaze = RecordingConfig.FromPreset("gaze_only").Resolve();
            StringAssert.IsMatch(@"^about \d+\.\d GB an hour; 52\.0 GB free, 5 h 54 min at this rate\. Asks for eye tracking and pupil size\.$",
                ConfigChoices.Facts(gaze, ConfigChoices.Room(52L << 30, 2.5 * megabyte, out bool low)));
            Assert.IsFalse(low);
            Assert.AreEqual("400 MB free, 2 min at this rate", ConfigChoices.Room(400L << 20, 2.5 * megabyte, out low));
            Assert.IsTrue(low, "under the low storage mark");
            ConfigChoices.Room(10L << 30, 20 * megabyte, out low);
            Assert.IsTrue(low, "under 15 minutes");
            Assert.AreEqual("10.0 GB free", ConfigChoices.Room(10L << 30, 0, out _));
            Assert.IsNull(ConfigChoices.Room(-1, 2.5 * megabyte, out low));
            Assert.IsFalse(low);
        }

        [Test]
        public void EachStreamSaysWhyItIsRecorded()
        {
            ResolvedConfig gaze = RecordingConfig.FromPreset("gaze_only").Resolve();
            Assert.AreEqual("asked for", ConfigChoices.Why(gaze, Streams.EyeGaze));
            Assert.AreEqual("in every recording", ConfigChoices.Why(gaze, "events"));
            foreach (string stream in gaze.Streams)
                StringAssert.IsMatch("^(asked for|in every recording|added for [a-z0-9_]+)$", ConfigChoices.Why(gaze, stream), stream);
        }

        [Test]
        public void UnknownPermissionsKeepTheirAndroidName()
        {
            Assert.AreEqual("eye tracking", ConfigChoices.PermissionName(Permissions.EyeTracking));
            Assert.AreEqual("android.permission.RECORD_AUDIO", ConfigChoices.PermissionName("android.permission.RECORD_AUDIO"));
        }
    }
}
