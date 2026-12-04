using NUnit.Framework;
using UnityEngine;

namespace Ml2Rec.Samples.Tests
{
    public class PanelPlaceTests
    {
        [Test]
        public void ThePanelGoesLevelInFrontWithItsTopEdgeAboveTheEyes()
        {
            Vector3 head = new Vector3(1, 1.6f, 2);
            Vector3 lookingDownRight = Quaternion.Euler(30, 90, 0) * Vector3.forward;
            Pose pose = PanelPlace.InFront(head, lookingDownRight, 1.1f, 0.08f);
            AssertNear(head + new Vector3(1.1f, 0.08f, 0), pose.position);
            AssertNear(Vector3.right, pose.rotation * Vector3.forward);
            AssertNear(Vector3.up, pose.rotation * Vector3.up);
        }

        [Test]
        public void LookingStraightDownPutsItAlongTheRoomsForwardAxis()
        {
            Pose pose = PanelPlace.InFront(Vector3.zero, Vector3.down, 1.1f, 0.08f);
            AssertNear(new Vector3(0, 0.08f, 1.1f), pose.position);
        }

        [Test]
        public void APanelCountsAsInViewNearTheMiddleOfTheView()
        {
            Vector3 head = new Vector3(0, 1.6f, 0);
            Vector3 ahead = head + Quaternion.Euler(-20, 25, 0) * Vector3.forward;
            Assert.IsTrue(PanelPlace.InView(head, Vector3.forward, ahead, 35));
            Vector3 behind = head + Vector3.back;
            Assert.IsFalse(PanelPlace.InView(head, Vector3.forward, behind, 35));
            Vector3 aside = head + Quaternion.Euler(0, 40, 0) * Vector3.forward;
            Assert.IsFalse(PanelPlace.InView(head, Vector3.forward, aside, 35));
        }

        static void AssertNear(Vector3 expected, Vector3 actual) =>
            Assert.Less(Vector3.Distance(expected, actual), 1e-4f, $"{expected} != {actual}");
    }
}
