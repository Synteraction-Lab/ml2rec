using NUnit.Framework;

namespace Ml2Rec.Samples.Tests
{
    public class SwingPressTests
    {
        // How many presses and releases the values make.
        static (int presses, int releases) Count(SwingPress press, params float[] values)
        {
            int presses = 0, releases = 0;
            foreach (float value in values)
            {
                press.Next(value, out bool pressed, out bool released);
                if (pressed) ++presses;
                if (released) ++releases;
            }
            return (presses, releases);
        }

        [Test]
        public void ATriggerPressesAtHalfItsPullAndLetsGoAtHalfBack()
        {
            var trigger = new SwingPress(0.5f, 0.5f);
            Assert.AreEqual((0, 0), Count(trigger, 0, 0.3f, 0.49f));
            Assert.AreEqual((1, 0), Count(trigger, 0, 0.5f, 1, 0.6f));
            Assert.AreEqual((1, 1), Count(trigger, 0, 1, 0.5f));
        }

        [Test]
        public void EachPinchPressesWhereverTheHandRestsBetween()
        {
            // As logged on ML2: resting at 0.45 or 0.65 between pinches, 0.95 or more in one.
            var hand = new SwingPress(0.8f, 0.2f);
            Assert.AreEqual((3, 3), Count(hand, 0.45f, 0.95f, 0.65f, 0.98f, 0.65f, 0.66f, 0.97f, 0.45f));
        }

        [Test]
        public void AWobbleSmallerThanTheSwingIsNotASecondPinch()
        {
            var hand = new SwingPress(0.8f, 0.2f);
            Assert.AreEqual((1, 0), Count(hand, 0.45f, 0.95f, 0.83f, 0.99f, 0.85f));
        }

        [Test]
        public void ARiseThatStaysBelowPressAtNeverPresses()
        {
            var hand = new SwingPress(0.8f, 0.2f);
            Assert.AreEqual((0, 0), Count(hand, 0.1f, 0.7f, 0.2f, 0.75f));
        }
    }
}
