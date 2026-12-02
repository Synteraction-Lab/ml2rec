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
        public void TheDescriptionSaysWhatIsRecordedWhatItCostsAndWhatItAsksFor()
        {
            string gaze = ConfigChoices.Describe(RecordingConfig.FromPreset("gaze_only").Resolve());
            StringAssert.StartsWith("Records ", gaze);
            StringAssert.Contains("eye_gaze", gaze);
            StringAssert.Contains("GB an hour", gaze);
            StringAssert.IsMatch("\nAsks for [a-z ,]*eye tracking", gaze);
            StringAssert.DoesNotContain("encoder", gaze);
            StringAssert.DoesNotContain("the camera", gaze);

            string video = ConfigChoices.Describe(RecordingConfig.FromPreset("cv_mr").Resolve());
            StringAssert.Contains("rgb_cv", video);
            StringAssert.Contains("video encoder sessions", video);
            StringAssert.Contains("the camera", video);
            Assert.IsFalse(video.EndsWith("\n"));
        }

        [Test]
        public void UnknownPermissionsKeepTheirAndroidName()
        {
            Assert.AreEqual("eye tracking", ConfigChoices.PermissionName(Permissions.EyeTracking));
            Assert.AreEqual("android.permission.RECORD_AUDIO", ConfigChoices.PermissionName("android.permission.RECORD_AUDIO"));
        }
    }
}
