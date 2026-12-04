using NUnit.Framework;
using UnityEngine;

namespace Ml2Rec.Samples.Tests
{
    public class OneEuroTests
    {
        const float Frame = 1f / 60, MinHz = 1.5f, Beta = 3;

        [Test]
        public void TheFirstValuePassesAsItIs()
        {
            var filter = new OneEuro();
            Assert.AreEqual(new Vector3(1, 2, 3), filter.Filter(new Vector3(1, 2, 3), Frame, MinHz, Beta));
            filter.Filter(Vector3.zero, Frame, MinHz, Beta);
            filter.Reset();
            Assert.AreEqual(new Vector3(4, 5, 6), filter.Filter(new Vector3(4, 5, 6), Frame, MinHz, Beta), "after Reset");
        }

        [Test]
        public void ShakingAtRestIsSteadied()
        {
            var filter = new OneEuro();
            float largest = 0;
            for (int i = 0; i < 120; ++i)
            {
                Vector3 shaken = new Vector3(i % 2 == 0 ? -0.01f : 0.01f, 0, 0);
                float x = Mathf.Abs(filter.Filter(shaken, Frame, MinHz, Beta).x);
                if (i >= 60) largest = Mathf.Max(largest, x);
            }
            Assert.Less(largest, 0.001f, "a tenth of the shaking, or less");
        }

        [Test]
        public void AMoveIsFollowedClosely()
        {
            var filter = new OneEuro();
            Vector3 filtered = Vector3.zero;
            for (int i = 0; i <= 60; ++i) filtered = filter.Filter(new Vector3(0, i * Frame, 0), Frame, MinHz, Beta);
            Assert.AreEqual(1, filtered.y, 0.03, "at 1 unit a second, within 3% of a second's move");
        }
    }
}
