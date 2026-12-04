using NUnit.Framework;

namespace Ml2Rec.Samples.Tests
{
    public class MinuteWindowTests
    {
        [Test]
        public void NothingChangesBeforeTheFirstValues()
        {
            var window = new MinuteWindow(1);
            Assert.AreEqual(0, window.Change(0));
            Assert.AreEqual(0, window.Seconds);
            Assert.AreEqual(0, window.LastStep(0));
        }

        [Test]
        public void AChangeIsOverAboutTheLastMinute()
        {
            var window = new MinuteWindow(1);
            var value = new double[1];
            // A counter that grows by 1 a second, looked at twice a second for two minutes.
            for (int i = 0; i <= 240; ++i)
            {
                value[0] = i / 2.0;
                window.Add(i / 2.0, value);
            }
            Assert.AreEqual(60, window.Seconds, 0.001);
            Assert.AreEqual(60, window.Change(0), 0.001);
            Assert.AreEqual(2, window.LastStepSeconds, 0.001);
            Assert.AreEqual(2, window.LastStep(0), 0.001);
        }

        [Test]
        public void TheLatestValuesCountBetweenSnapshots()
        {
            var window = new MinuteWindow(2);
            Assert.IsTrue(window.Add(0, new double[] { 0, 10 }));
            Assert.IsFalse(window.Add(1, new double[] { 5, 4 }));
            Assert.AreEqual(5, window.Change(0));
            Assert.AreEqual(-6, window.Change(1), "a value may go down, like the managed heap");
            Assert.AreEqual(1, window.Seconds);
            Assert.AreEqual(0, window.LastStep(0), "one snapshot so far");
            Assert.IsTrue(window.Add(2, new double[] { 7, 4 }));
            Assert.AreEqual(7, window.LastStep(0));
        }

        [Test]
        public void ClearStartsAfresh()
        {
            var window = new MinuteWindow(1);
            window.Add(0, new double[] { 3 });
            window.Add(2, new double[] { 9 });
            window.Clear();
            Assert.AreEqual(0, window.Seconds);
            Assert.IsTrue(window.Add(3, new double[] { 10 }));
            window.Add(4, new double[] { 12 });
            Assert.AreEqual(2, window.Change(0));
        }

        [Test]
        public void DropsOlderThanAMinuteAreForgotten()
        {
            var window = new MinuteWindow(1);
            var dropped = new double[1];
            for (int t = 0; t <= 100; t += 2)
            {
                if (t == 10) dropped[0] = 12;
                window.Add(t, dropped);
            }
            Assert.AreEqual(0, window.Change(0));
        }
    }
}
