using System;
using System.Collections.Generic;
using UnityEngine.Android;

namespace Ml2Rec
{
    /// <summary>Requests the runtime permissions the configured streams need.</summary>
    public static class Permissions
    {
        public const string Camera = "android.permission.CAMERA";
        public const string EyeTracking = "com.magicleap.permission.EYE_TRACKING";
        public const string PupilSize = "com.magicleap.permission.PUPIL_SIZE";

        /// <summary>Asks for every missing permission, then calls done with the ones granted.</summary>
        public static void Request(string[] wanted, Action<HashSet<string>> done)
        {
            var granted = new HashSet<string>();
            var missing = new List<string>();
            foreach (string p in wanted)
            {
                if (Permission.HasUserAuthorizedPermission(p)) granted.Add(p);
                else missing.Add(p);
            }
            if (missing.Count == 0)
            {
                done(granted);
                return;
            }
            int pending = missing.Count;
            var callbacks = new PermissionCallbacks();
            void Answer(string p, bool ok)
            {
                if (ok) granted.Add(p);
                if (--pending == 0) done(granted);
            }
            callbacks.PermissionGranted += p => Answer(p, true);
            callbacks.PermissionDenied += p => Answer(p, false);
            callbacks.PermissionDeniedAndDontAskAgain += p => Answer(p, false);
            Permission.RequestUserPermissions(missing.ToArray(), callbacks);
        }
    }
}
