using System.Collections.Generic;
using System.IO;
using System.Linq;
using Newtonsoft.Json.Linq;
using NUnit.Framework;

namespace Ml2Rec.Tests
{
    // The cases that the Python resolver runs too.
    public sealed class ResolverTests
    {
        static string Package => UnityEditor.PackageManager.PackageInfo.FindForAssembly(typeof(Recorder).Assembly).resolvedPath;

        static string RegistryFolder => Path.Combine(Package, "..", "..", "..", "registry");

        static IEnumerable<TestCaseData> Cases()
        {
            JObject cases = JObject.Parse(File.ReadAllText(Path.Combine(RegistryFolder, "resolver_cases.json")));
            foreach (JToken c in cases["cases"]) yield return new TestCaseData(c).SetName((string)c["name"]);
        }

        [TestCaseSource(nameof(Cases))]
        public void ResolvesAsTheSharedCaseSays(JToken c)
        {
            RecordingConfig config = RecordingConfig.FromJson(c["config"].ToString());
            if (c["errors"] != null)
            {
                var e = Assert.Throws<ConfigException>(() => config.Resolve());
                CollectionAssert.AreEqual(c["errors"].Values<string>(), e.Errors);
                return;
            }
            JObject resolved = JObject.Parse(config.Resolve().Json);
            Assert.AreEqual(c["resolved"].ToString(), resolved.ToString());
        }

        [TestCase("registry.json")]
        [TestCase("presets.json")]
        public void ThePackageHasTheRegistry(string name)
        {
            Assert.AreEqual(File.ReadAllText(Path.Combine(RegistryFolder, name)),
                File.ReadAllText(Path.Combine(Package, "Runtime", "Resources", "ml2rec", name)));
        }

        [Test]
        public void TheBuilderMakesTheSameDocumentAsJson()
        {
            string built = RecordingConfig.FromPreset("cv_mr").Disable(Streams.RgbMr).Enable(Streams.RenderedPose)
                .Set(Streams.HeadPose, "rate_hz", 500).Want("gaze_ray_in_world").ToJson();
            var expected = JObject.Parse(@"{'version': 1, 'preset': 'cv_mr', 'outputs': ['gaze_ray_in_world'], 'streams': {
                'rgb_mr': {'enabled': false}, 'rendered_pose': {'enabled': true}, 'head_pose': {'rate_hz': 500}}}");
            Assert.IsTrue(JToken.DeepEquals(expected, JObject.Parse(built)), built);
        }

        [Test]
        public void TheStreamsAreTheRegistrysAndNamedInFull()
        {
            var config = new RecordingConfig().Enable(Streams.RgbCv).Enable(Streams.RgbMr).Enable(Streams.EyeGaze)
                .Enable(Streams.GazeBehavior).Enable(Streams.HeadPose).Enable(Streams.RenderedPose).Enable(Streams.Imu);
            string[] all = config.Resolve().Streams.ToArray();
            JObject registry = JObject.Parse(File.ReadAllText(Path.Combine(RegistryFolder, "registry.json")));
            CollectionAssert.AreEqual(((JObject)registry["streams"]).Properties().Select(p => p.Name), all);
        }

        [Test]
        public void TellsThePermissions()
        {
            CollectionAssert.AreEqual(new[] { Permissions.Camera, Permissions.EyeTracking, Permissions.PupilSize },
                RecordingConfig.FromPreset("cv_mr").Resolve().Permissions);
            CollectionAssert.IsEmpty(new RecordingConfig().Enable(Streams.Imu).Resolve().Permissions);
        }

        [Test]
        public void AKeyGivenTwiceIsRefused()
        {
            Assert.Catch(() => RecordingConfig.FromJson("{\"version\": 1, \"streams\": {}, \"streams\": {}}"));
        }
    }
}
