using System.Collections.Generic;
using NUnit.Framework;

namespace Ml2Rec.Samples.Tests
{
    public class AdbCommandTests
    {
        static bool Parse(out AdbCommand command, out string error, params string[] extras)
        {
            var given = new Dictionary<string, string>();
            for (int i = 0; i < extras.Length; i += 2) given[extras[i]] = extras[i + 1];
            return AdbCommand.TryParse(key => given.TryGetValue(key, out string value) ? value : null, out command, out error);
        }

        [Test]
        public void StartTakesAPresetAndALabel()
        {
            Assert.IsTrue(Parse(out AdbCommand command, out string error, "ml2rec_cmd", "start", "preset", "cv_mr", "label", "p01"));
            Assert.IsNull(error);
            Assert.AreEqual(AdbCommand.Kind.Start, command.What);
            Assert.AreEqual("cv_mr", command.Preset);
            Assert.AreEqual("p01", command.Label);
        }

        [Test]
        public void StartWithoutAPresetKeepsThePanelsChoice()
        {
            Assert.IsTrue(Parse(out AdbCommand command, out _, "ml2rec_cmd", "start", "preset", " "));
            Assert.IsNull(command.Preset);
            Assert.IsNull(command.Label);
        }

        [Test]
        public void StopAndDiscardIgnoreTheOtherExtras()
        {
            Assert.IsTrue(Parse(out AdbCommand stop, out _, "ml2rec_cmd", " Stop ", "preset", "cv_mr"));
            Assert.AreEqual(AdbCommand.Kind.Stop, stop.What);
            Assert.IsNull(stop.Preset);
            Assert.IsTrue(Parse(out AdbCommand discard, out _, "ml2rec_cmd", "discard"));
            Assert.AreEqual(AdbCommand.Kind.Discard, discard.What);
        }

        [Test]
        public void NoCommandIsNotAnError()
        {
            Assert.IsFalse(Parse(out _, out string error));
            Assert.IsNull(error);
            Assert.IsFalse(Parse(out _, out error, "ml2rec_cmd", ""));
            Assert.IsNull(error);
            Assert.IsFalse(Parse(out _, out error, "preset", "cv_mr"));
            Assert.IsNull(error);
        }

        [Test]
        public void AnUnknownCommandSaysWhichOnesExist()
        {
            Assert.IsFalse(Parse(out _, out string error, "ml2rec_cmd", "pause"));
            Assert.AreEqual("Unknown ml2rec_cmd 'pause': use start, stop or discard.", error);
        }
    }
}
