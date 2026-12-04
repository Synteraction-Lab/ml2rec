using NUnit.Framework;

namespace Ml2Rec.Samples.Tests
{
    public class PerformanceCardTests
    {
        const long Megabyte = 1024 * 1024;

        [Test]
        public void RatesAndTimesAreShort()
        {
            Assert.AreEqual("60 fps", PerformanceCard.FrameRate(59.6f));
            Assert.AreEqual("9.8 ms", PerformanceCard.Cpu(9.84f));
            Assert.AreEqual("0.21 of 0.5 ms", PerformanceCard.RecorderCost(0.2149f));
            Assert.AreEqual("12 / 256 MB", PerformanceCard.Backlog(new Health { WriterBacklogBytes = 12 * Megabyte, WriterLimitBytes = 256 * Megabyte }));
            Assert.AreEqual("–", PerformanceCard.Backlog(null));
        }

        [Test]
        public void DropsNameTheStreamThatDroppedMost()
        {
            Assert.AreEqual("none", PerformanceCard.Drops(0, null));
            Assert.AreEqual("14, most rgb_mr", PerformanceCard.Drops(14, "rgb_mr"));
        }

        [Test]
        public void TheHeapSaysHowFastItGrowsOnceThatIsKnown()
        {
            Assert.AreEqual("41 MB", PerformanceCard.Heap(41 * Megabyte, double.NaN));
            Assert.AreEqual("41 MB, +0.2 MB/min", PerformanceCard.Heap(41 * Megabyte, 0.2 * Megabyte));
            Assert.AreEqual("41 MB, −1.5 MB/min", PerformanceCard.Heap(41 * Megabyte, -1.5 * Megabyte));
        }

        [Test]
        public void StorageSaysWhenItIsFullAtTheRateWritten()
        {
            Assert.AreEqual("–", PerformanceCard.Storage(-1, 0));
            Assert.AreEqual("10.0 GB", PerformanceCard.Storage(10L << 30, 0));
            Assert.AreEqual("10.0 GB, full in 1 h 8 min", PerformanceCard.Storage(10L << 30, 2.5 * Megabyte));
        }

        [Test]
        public void TheBatteryLeavesOutWhatTheDeviceDidNotSay()
        {
            Assert.AreEqual("–", PerformanceCard.Battery(null));
            var status = new DeviceStatus { BatteryTemperatureDegC = 34.4f, BatteryPercent = 80, Plugged = 2 };
            Assert.AreEqual("34 °C, 80 %, plugged in", PerformanceCard.Battery(status));
            status = new DeviceStatus { BatteryTemperatureDegC = float.NaN, BatteryPercent = 55, Plugged = 0 };
            Assert.AreEqual("55 %", PerformanceCard.Battery(status));
            status = new DeviceStatus { BatteryTemperatureDegC = float.NaN, BatteryPercent = float.NaN, Plugged = -1 };
            Assert.AreEqual("–", PerformanceCard.Battery(status));
        }
    }
}
