using Ml2Rec.Native;
using UnityEngine;

namespace Ml2Rec
{
    /// <summary>One gaze sample, in Unity's axes.</summary>
    public struct GazeSample
    {
        /// <summary>When the eyes were there, on Clock's clock.</summary>
        public long TNs;
        /// <summary>Whether the tracker gave a gaze. An unworn headset gives valid gaze at low confidence.</summary>
        public bool Valid;
        /// <summary>0 low, 1 medium, 2 high.</summary>
        public int Confidence;
        /// <summary>In the head's frame: the camera's, for a camera that the head pose drives.</summary>
        public Vector3 OriginInHead, DirectionInHead;
        /// <summary>In the XR Origin's tracking space. With an XR Origin that is moved, transform it by that.</summary>
        public Vector3 OriginInTrackingSpace, DirectionInTrackingSpace;
        /// <summary>Whether the two above are known: false while the app's space is not located.</summary>
        public bool TrackingSpaceValid;
        /// <summary>NaN if not valid. About 80 ms older than the gaze: the tracker's eye data comes later.</summary>
        public float LeftOpenness, RightOpenness;
        /// <summary>Like the openness. Its unit is not documented by the SDK.</summary>
        public float LeftPupilDiameter, RightPupilDiameter;

        internal static unsafe GazeSample From(in NativeGazeSample n)
        {
            fixed (NativeGazeSample* p = &n)
            {
                return new GazeSample
                {
                    TNs = p->TNs,
                    Valid = (p->Flags & 1) != 0,
                    TrackingSpaceValid = (p->Flags & 2) != 0,
                    Confidence = (int)p->Confidence,
                    OriginInHead = Coordinates.FromOpenXr(p->OriginInHeadM),
                    DirectionInHead = Coordinates.FromOpenXr(p->DirectionInHead),
                    OriginInTrackingSpace = Coordinates.FromOpenXr(p->OriginInWorldM),
                    DirectionInTrackingSpace = Coordinates.FromOpenXr(p->DirectionInWorld),
                    LeftOpenness = p->Openness[0],
                    RightOpenness = p->Openness[1],
                    LeftPupilDiameter = p->PupilDiameter[0],
                    RightPupilDiameter = p->PupilDiameter[1],
                };
            }
        }
    }

    /// <summary>Between OpenXR's axes, which recordings have, and Unity's: z is the other way round.</summary>
    public static class Coordinates
    {
        /// <summary>A position or a direction. The same in either direction.</summary>
        public static Vector3 Convert(Vector3 v) => new Vector3(v.x, v.y, -v.z);

        /// <summary>The same in either direction.</summary>
        public static Quaternion Convert(Quaternion q) => new Quaternion(-q.x, -q.y, q.z, q.w);

        internal static unsafe Vector3 FromOpenXr(float* v) => new Vector3(v[0], v[1], -v[2]);
    }
}
