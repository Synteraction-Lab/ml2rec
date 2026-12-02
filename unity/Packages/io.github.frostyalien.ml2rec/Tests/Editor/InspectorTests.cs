using System.Linq;
using Newtonsoft.Json.Linq;
using NUnit.Framework;
using Inspector = Ml2Rec.Editor.RecordingConfigAssetEditor;

namespace Ml2Rec.Tests
{
    // What the RecordingConfig asset's Inspector shows and writes.
    public sealed class InspectorTests
    {
        static JObject Json(string json) => JObject.Parse(json);

        static bool Records(JObject json, string stream) => RecordingConfig.FromJson(json.ToString()).Resolve().Streams.Contains(stream);

        [Test]
        public void SwitchesAPresetsStreamOffAndOnAgain()
        {
            JObject json = Json("{'version': 1, 'preset': 'cv_mr'}");
            Assert.IsTrue(Inspector.IsEnabled(json, Streams.RgbMr));
            Inspector.SetEnabled(json, Streams.RgbMr, false);
            Assert.IsFalse(Inspector.IsEnabled(json, Streams.RgbMr));
            Assert.IsFalse(Records(json, Streams.RgbMr));
            Inspector.SetEnabled(json, Streams.RgbMr, true);
            Assert.IsTrue(JToken.DeepEquals(Json("{'version': 1, 'preset': 'cv_mr', 'streams': {}}"), json), json.ToString());
        }

        [Test]
        public void SwitchesAStreamOffAfterItsOptionsChanged()
        {
            JObject json = Json("{'version': 1, 'streams': {}}");
            Inspector.SetEnabled(json, Streams.RgbCv, true);
            Inspector.SetOption(json, Streams.RgbCv, "width", 1280);
            Inspector.SetEnabled(json, Streams.RgbCv, false);
            Assert.IsFalse(Inspector.IsEnabled(json, Streams.RgbCv));
            Assert.IsFalse(Records(json, Streams.RgbCv));

            json = Json("{'version': 1, 'preset': 'cv_mr'}");
            Inspector.SetOption(json, Streams.RgbMr, "width", 1280);
            Inspector.SetEnabled(json, Streams.RgbMr, false);
            Assert.IsFalse(Inspector.IsEnabled(json, Streams.RgbMr));
            Assert.IsFalse(Records(json, Streams.RgbMr));
        }

        [Test]
        public void ShowsThePresetsSessionOptions()
        {
            Assert.AreEqual("app", (string)Inspector.SessionValue(Json("{'version': 1, 'preset': 'cv_only'}"), "main_camera_owner"));
            JObject json = Json("{'version': 1, 'preset': 'cv_only', 'main_camera_owner': 'library'}");
            Assert.AreEqual("library", (string)Inspector.SessionValue(json, "main_camera_owner"));
        }

        [Test]
        public void ShowsTheAssetsValueOverThePresetsAndTheRegistrys()
        {
            JObject json = Json("{'version': 1, 'streams': {'head_pose': {'rate_hz': 120}}}");
            Assert.AreEqual(120, (int)Inspector.OptionValue(json, Streams.HeadPose, "rate_hz"));
            Assert.AreEqual(1440, (int)Inspector.OptionValue(json, Streams.RgbCv, "width"));
            Assert.AreEqual("library", (string)Inspector.SessionValue(json, "main_camera_owner"));
        }
    }
}
