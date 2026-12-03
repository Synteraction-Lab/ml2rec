using NUnit.Framework;
using UnityEngine;

namespace Ml2Rec.Tests
{
    public sealed class WorldSpaceTests
    {
        static void AreClose(Vector3 a, Vector3 b) => Assert.Less((a - b).magnitude, 1e-5f, $"{a} {b}");

        // A quarter turn left about y, in OpenXR's axes: -z (forwards) to -x.
        static readonly Pose AppInWorld = new Pose(new Vector3(1, 0, -2), new Quaternion(0, Mathf.Sin(Mathf.PI / 4), 0, Mathf.Cos(Mathf.PI / 4)));

        [Test]
        public void WithoutAnXrOriginUnitysWorldIsTheTrackingSpace()
        {
            AreClose(new Vector3(1, 2, -3), WorldSpace.FromUnity(new Vector3(1, 2, 3), null, new Pose(Vector3.zero, Quaternion.identity)));
        }

        [Test]
        public void GoesThroughTheTrackingSpaceAndTheAppSpace()
        {
            var offset = new GameObject("Camera Offset");
            try
            {
                offset.transform.SetPositionAndRotation(new Vector3(0, 1, 0), Quaternion.Euler(0, 90, 0));
                // (1, 2, 3) is (-3, 1, 1) in the tracking space, (-3, 1, -1) in the app's OpenXR space, and
                // (-1, 1, 3) once turned, plus where the app space lies.
                AreClose(new Vector3(0, 1, 1), WorldSpace.FromUnity(new Vector3(1, 2, 3), offset.transform, AppInWorld));
                // Looking along the tracking space's forwards is looking along the app space's -z.
                Pose looking = WorldSpace.FromUnity(new Pose(new Vector3(1, 2, 3), offset.transform.rotation), offset.transform, AppInWorld);
                AreClose(new Vector3(-1, 0, 0), looking.rotation * Vector3.back);
            }
            finally
            {
                Object.DestroyImmediate(offset);
            }
        }

        [Test]
        public void TurnsWorldBackIntoUnity()
        {
            var offset = new GameObject("Camera Offset");
            try
            {
                offset.transform.SetPositionAndRotation(new Vector3(0, 1, 0), Quaternion.Euler(0, 90, 0));
                // The reverse of the case above.
                AreClose(new Vector3(1, 2, 3), WorldSpace.ToUnity(new Vector3(0, 1, 1), offset.transform, AppInWorld));
                Ray gaze = WorldSpace.ToUnity(new Ray(new Vector3(0, 1, 1), new Vector3(-1, 0, 0)), offset.transform, AppInWorld);
                AreClose(new Vector3(1, 2, 3), gaze.origin);
                AreClose(offset.transform.forward, gaze.direction);
                var pose = new Pose(new Vector3(0.5f, -1, 2), Quaternion.Euler(10, 20, 30));
                Pose back = WorldSpace.FromUnity(WorldSpace.ToUnity(pose, offset.transform, AppInWorld), offset.transform, AppInWorld);
                AreClose(pose.position, back.position);
                Assert.Less(Quaternion.Angle(pose.rotation, back.rotation), 1e-3f);
                AreClose(new Vector3(3, -1, 2), WorldSpace.ToUnity(new Vector3(3, -1, -2), null, new Pose(Vector3.zero, Quaternion.identity)));
            }
            finally
            {
                Object.DestroyImmediate(offset);
            }
        }

        [Test]
        public void IsUnknownOutsideAPlayer()
        {
            Assert.IsFalse(WorldSpace.TryFromUnity(Vector3.one, null, out _));
            Assert.IsFalse(WorldSpace.TryToUnity(Vector3.one, null, out _));
        }
    }
}
