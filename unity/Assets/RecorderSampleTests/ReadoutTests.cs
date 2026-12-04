using NUnit.Framework;

namespace Ml2Rec.Samples.Tests
{
    public class ReadoutTests
    {
        const double Megabyte = 1024 * 1024;

        [TestCase(0, "0:00")]
        [TestCase(161.9, "2:41")]
        [TestCase(3599, "59:59")]
        [TestCase(3852, "1:04:12")]
        [TestCase(-3, "0:00")]
        public void AClockShowsMinutesAndSecondsThenHours(double seconds, string expected)
        {
            Assert.AreEqual(expected, Readout.Clock(seconds));
        }

        [Test]
        public void SizesAreInMegabytesThenGigabytes()
        {
            Assert.AreEqual("412 MB", Readout.Size(412 * Megabyte));
            Assert.AreEqual("999 MB", Readout.Size(999 * Megabyte));
            Assert.AreEqual("1.5 GB", Readout.Size(1536 * Megabyte));
            Assert.AreEqual("2.5 MB/s", Readout.Rate(2.5 * Megabyte));
            Assert.AreEqual("about 8.8 GB an hour", Readout.PerHour(2.5 * Megabyte));
        }

        [TestCase(30, "under a minute")]
        [TestCase(2700, "45 min")]
        [TestCase(11400, "3 h 10 min")]
        public void ASpanIsRough(double seconds, string expected)
        {
            Assert.AreEqual(expected, Readout.Span(seconds));
        }

        [Test]
        public void TheThermalStatusHasAndroidsNames()
        {
            Assert.AreEqual("none", Readout.Thermal(0));
            Assert.AreEqual("moderate", Readout.Thermal(2));
            Assert.AreEqual("emergency", Readout.Thermal(5));
            Assert.AreEqual("unknown", Readout.Thermal(-1));
        }

        [Test]
        public void TheStorageLastsAsLongAsTheRateLets()
        {
            Assert.AreEqual(100, Readout.SecondsLeft(1000, 10));
            Assert.AreEqual(double.PositiveInfinity, Readout.SecondsLeft(1000, 0));
            Assert.IsNaN(Readout.SecondsLeft(-1, 10));
        }

        [Test]
        public void AListEndsWithAnd()
        {
            Assert.AreEqual("", Readout.List(new string[0]));
            Assert.AreEqual("a", Readout.List(new[] { "a" }));
            Assert.AreEqual("a and b", Readout.List(new[] { "a", "b" }));
            Assert.AreEqual("a, b and c", Readout.List(new[] { "a", "b", "c" }));
        }
    }
}
