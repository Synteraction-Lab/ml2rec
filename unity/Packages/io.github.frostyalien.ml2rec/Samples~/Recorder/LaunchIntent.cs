using UnityEngine;

namespace Ml2Rec.Samples
{
    /// <summary>
    /// Takes the adb command from the intent the activity got last. Unity's activity is singleTask and keeps each new
    /// intent (onNewIntent calls setIntent), so an <c>adb shell am start</c> sent while the app runs replaces it without
    /// restarting the app.
    /// </summary>
    public static class LaunchIntent
    {
        /// <summary>
        /// The command, if the intent has one, which it then removes so that it runs once. False when there is none;
        /// error says why a command could not be read.
        /// </summary>
        public static bool TryTake(out AdbCommand command, out string error)
        {
            command = default;
            error = null;
#if UNITY_ANDROID && !UNITY_EDITOR
            using (var player = new AndroidJavaClass("com.unity3d.player.UnityPlayer"))
            using (AndroidJavaObject activity = player.GetStatic<AndroidJavaObject>("currentActivity"))
            using (AndroidJavaObject intent = activity.Call<AndroidJavaObject>("getIntent"))
            {
                if (intent == null) return false;
                bool found = AdbCommand.TryParse(key => intent.Call<string>("getStringExtra", key), out command, out error);
                if (found || error != null) intent.Call("removeExtra", AdbCommand.CommandKey);
                return found;
            }
#else
            return false;
#endif
        }
    }
}
