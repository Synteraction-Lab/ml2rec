using NUnit.Framework;

namespace Ml2Rec.Samples.Tests
{
    public class HistoryTests
    {
        [Test]
        public void ValuesComeOldestFirstAndTheOldestGoWhenFull()
        {
            var history = new History(3);
            Assert.AreEqual(0, history.Count);
            Assert.AreEqual(0, history.Max());
            history.Add(1);
            history.Add(5);
            Assert.AreEqual(2, history.Count);
            Assert.AreEqual(1, history[0]);
            Assert.AreEqual(5, history[1]);
            history.Add(2);
            history.Add(3);
            Assert.AreEqual(3, history.Count);
            CollectionAssert.AreEqual(new[] { 5f, 2f, 3f }, new[] { history[0], history[1], history[2] });
            Assert.AreEqual(5, history.Max());
            history.Add(1);
            Assert.AreEqual(3, history.Max(), "5 is gone");
        }

        [Test]
        public void ClearForgetsEverything()
        {
            var history = new History(2);
            history.Add(4);
            history.Clear();
            Assert.AreEqual(0, history.Count);
            history.Add(7);
            Assert.AreEqual(7, history[0]);
        }
    }
}
