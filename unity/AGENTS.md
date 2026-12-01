# Unity (C#) instructions

This directory holds the Unity package (`Packages/`) and the sample recorder app. C# owns configuration, lifecycle and control. It does not read sensor data: the native core reads the OpenXR streams (eye tracker, head pose, and later calibration, face, controller and hands) through the handles `Ml2RecFeature` hands over, and everything high-bandwidth lives in `native/`.

## Capture path rules
- Never subscribe to `MLCamera.OnRawVideoFrameAvailable`. In SDK 2.6.0 it allocates a managed `byte[]` per plane per frame and copies the pixels into it. Use `OnRawVideoFrameAvailable_NativeCallbackThread` and pass `DataPtr` to native code inside the callback, or capture natively.
- Pixel Sensor: pass the `XrPixelSensorFrame*` from the low-level `GetSensorData` overload straight to native code. Avoid the convenience overload: it copies and allocates metadata on every call.
- Audio: never use `MLAudioBuffer`, which allocates a `float[]` per buffer. Audio is captured natively.
- Structs that cross into native code are blittable, `[StructLayout(LayoutKind.Sequential)]`, and mirrored exactly by a C struct in `native/`. Field order, types and padding are part of the ABI. A test checks the sizes on both sides.
- Callbacks called from native code are static and marked `[AOT.MonoPInvokeCallback]` (IL2CPP).
- No LINQ, `foreach` over interfaces, boxing, string interpolation, or closures in per-frame code. Allocate in `Start` or on session start.
- One native call per Unity frame (`Recorder.WriteFrame`) records that frame and makes no runtime call; a core thread reads the eye tracker and the head pose. Never read sensor data in C# to pass it down.

## Tests
Edit mode tests (the resolver), in batch mode; results in the XML:
`Unity -batchmode -projectPath unity -runTests -testPlatform EditMode -testResults artifacts/editmode.xml -logFile artifacts/editmode.log`

## Style
- Use the standard .NET naming conventions.
- Each module gets one assembly definition. Runtime code never references `UnityEditor`.
- Doc comments (`///`) go on public API only. Follow the root comment policy otherwise.

## Platform
Tested on Unity 6000.0.37f1, Magic Leap Unity SDK 2.6.0, OpenXR plugin 1.14.3, IL2CPP, Android x86-64, API 29. The SDK source is in `Library/PackageCache/com.magicleap.unitysdk@*`. Read it before trusting SDK behaviour: several timing and copying details are only visible there.
