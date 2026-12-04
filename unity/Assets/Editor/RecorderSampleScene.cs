// Writes the recorder sample's scene, the pictures its panel is drawn with (Sprites/*.png), its pointer material and
// its example configuration into the sample's folder (Assets/RecorderSample links to the package's Samples~/Recorder).
// The layout and the pictures live here so that they can be reviewed and changed as code; after a change, run it and
// commit what it writes:
//   Unity -batchmode -quit -projectPath unity -executeMethod Ml2Rec.RecorderSampleScene.Create
using System;
using System.IO;
using Ml2Rec.Samples;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.XR;
using UnityEngine.SceneManagement;
using UnityEngine.UI;
using Object = UnityEngine.Object;

namespace Ml2Rec
{
    public static class RecorderSampleScene
    {
        public const string Folder = "Assets/RecorderSample";
        public const string ScenePath = Folder + "/RecorderSample.unity";
        // 25 canvas units to a degree at the panel's 1.1 m, as in the design sketches: the panel is 540 wide, 22°.
        const float Scale = 0.000768f;
        // Type sizes in canvas units. ML2's docs give no text sizes; Microsoft's guidance for see-through headsets finds
        // 0.6-0.8 degrees comfortable to read. At 1.1 m, text to read is 0.68 degrees or more, and nothing is below 0.64.
        const int SmallSize = 16, BodySize = 17, LineSize = 18;
        // The card is at 1 m, nearer than the panel, at about 22.7 units to a degree.
        const int CardNameSize = 15, CardValueSize = 16;
        // Pixels to a canvas unit in the pictures, so that their edges stay smooth when mipmapped.
        const int Px = 4;

        static Font body, control, figures, signs;
        static Sprite frame, fill, pill, pillFill, disc;

        [MenuItem("ml2rec/Create recorder sample scene")]
        public static void Create()
        {
            body = AssetDatabase.LoadAssetAtPath<Font>(Folder + "/Fonts/Barlow-Medium.ttf");
            control = AssetDatabase.LoadAssetAtPath<Font>(Folder + "/Fonts/Barlow-SemiBold.ttf");
            figures = AssetDatabase.LoadAssetAtPath<Font>(Folder + "/Fonts/BarlowCondensed-SemiBold.ttf");
            signs = AssetDatabase.LoadAssetAtPath<Font>(Folder + "/Fonts/BarlowCondensed-Bold.ttf");
            DrawPictures();
            Material line = PointerMaterial();
            RecordingConfigAsset example = ExampleConfig();
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);

            var origin = new GameObject("XR Origin").transform;
            var head = new GameObject("Main Camera") { tag = "MainCamera" };
            head.transform.SetParent(origin, false);
            var camera = head.AddComponent<Camera>();
            camera.clearFlags = CameraClearFlags.SolidColor;
            camera.backgroundColor = Color.clear;  // transparent on ML2's additive display
            camera.nearClipPlane = 0.1f;
            var headPose = head.AddComponent<TrackedPoseDriver>();
            headPose.positionInput = Action("Head Position", "<XRHMD>/centerEyePosition", "Vector3");
            headPose.rotationInput = Action("Head Rotation", "<XRHMD>/centerEyeRotation", "Quaternion");

            // The panel grows down from its top edge, and takes the size of the view it shows.
            RectTransform panel = NewCanvas("Panel", origin, new Vector3(0, 0, 1.1f));
            panel.pivot = new Vector2(0.5f, 1);
            Group<VerticalLayoutGroup>(panel, new RectOffset(), 0, TextAnchor.UpperCenter);
            var fitter = panel.gameObject.AddComponent<ContentSizeFitter>();
            fitter.horizontalFit = fitter.verticalFit = ContentSizeFitter.FitMode.PreferredSize;
            GameObject outline = Backdrop(panel, "Frame", frame, Palette.Half).gameObject;

            // Ready: the presets, what the chosen one costs, Record, and the last recording.
            RectTransform ready = Column(panel, "Ready", Pad(26, 22), 16);
            Fixed(ready, 540);
            RectTransform header = Row(ready, "Header", 14);
            Label(header, "Brand", signs, 28, Palette.Full, "ml2rec");
            RectTransform sign = Row(header, "Sign", 0, TextAnchor.MiddleCenter, Pad(10, 3));
            Backdrop(sign, "Outline", frame, Palette.Half);
            Text readySign = Caps(sign, "Text", SmallSize, Palette.Half, "READY", 0.14f);
            RectTransform presets = Column(ready, "Presets", Pad(0, 0), 4);
            RectTransform preset = Column(presets, "Preset", Pad(14, 9), 2);
            Control(preset, frame, Palette.Full).transform.Find("Outline").gameObject.SetActive(false);
            Label(preset, "Name", figures, 19, Palette.Half, "");
            Label(preset, "Description", body, BodySize, Palette.Half, "").gameObject.SetActive(false);
            preset.gameObject.SetActive(false);
            // What the chosen configuration costs, then the consent and protocol the recording will carry.
            RectTransform about = Column(ready, "About", Pad(0, 0), 4);
            Text facts = Label(about, "Facts", body, BodySize, Palette.Half, "");
            facts.supportRichText = true;
            Text readyConsent = Label(about, "Consent", body, SmallSize, Palette.Half, "");
            Text warnings = Label(ready, "Warnings", body, BodySize, Palette.Amber, "");
            RectTransform recordRow = Row(ready, "Record", 12, TextAnchor.MiddleCenter);
            Fixed(recordRow, -1, 58);
            Button record = Control(recordRow, frame, Palette.Full);
            Picture(recordRow, "Lamp", disc, Palette.Red, 16);
            Caps(recordRow, "Text", 22, Palette.Full, "RECORD", 0.12f);
            // Under Record, so that a message, such as the one Record brings, does not move it.
            Text readyMessage = Label(ready, "Message", body, BodySize, Palette.Half, "");
            // The last recording: what was saved, the folder it is in, whose long name Condensed keeps on one line, and how
            // it went. Discard is under it, at the foot.
            RectTransform last = Column(ready, "Last", Pad(0, 0), 4);
            Text lastRecording = Label(last, "Text", body, BodySize, Palette.Half, "");
            Text lastFolder = Label(last, "Folder", figures, BodySize, Palette.Full, "");
            Text verdict = Line(last, "Verdict", BodySize);
            RectTransform readyFoot = Row(ready, "Foot", 6);
            Button readyDiscard = Link(readyFoot, "Discard");
            // Level with the text above it.
            readyDiscard.GetComponent<VerticalLayoutGroup>().padding = new RectOffset(0, 6, 3, 3);
            Spacer(readyFoot);
            Button readyDetails = Link(readyFoot, "Details");
            // The card is for developers: at the foot, beside Details, as it is in Details.
            Button readyCardToggle = Link(readyFoot, "Show performance");

            // Recording, opened: the time, Stop and Details, then what is wrong. The controls come first, so that problems
            // coming and going do not move them under the ray. Discard is not here: it deletes, so it waits until the
            // recording is saved, beside the saved line, away from Stop.
            RectTransform recording = Column(panel, "Recording", Pad(20, 18), 12);
            Fixed(recording, 380);
            RectTransform top = Row(recording, "Top", 12);
            RectTransform lit = Row(top, "Sign", 0, TextAnchor.MiddleCenter, Pad(10, 3));
            Backdrop(lit, "Fill", fill, Palette.Red);
            Caps(lit, "Text", SmallSize, Color.white, "REC", 0.14f);
            ClockFace recordingClock = Clock(top, "Time", figures, 34);
            Spacer(top);
            Button hide = Link(top, "Hide");
            RectTransform actions = Row(recording, "Actions", 12);
            RectTransform stopRow = Row(actions, "Stop", 0, TextAnchor.MiddleCenter);
            Fixed(stopRow, -1, 48, 1);
            Button stop = Control(stopRow, frame, Palette.Full);
            Caps(stopRow, "Text", 19, Palette.Full, "STOP", 0.12f);
            Button recordingDetails = Link(actions, "Details");
            Text sizeAndPreset = Label(recording, "Size", body, BodySize, Palette.Half, "");
            var problemRows = new Object[4];
            for (int i = 0; i < problemRows.Length; ++i) problemRows[i] = Line(recording, "Problem " + (i + 1), LineSize).rectTransform.parent;
            Text okText = Line(recording, "OK", LineSize);
            okText.color = Palette.Half;
            Image okLamp = okText.transform.parent.Find("Lamp").GetComponent<Image>();
            Text recordingMessage = Label(recording, "Message", body, BodySize, Palette.Half, "");

            // Details: every stream, the writer, and the session.
            RectTransform details = Column(panel, "Details", Pad(26, 22), 10);
            Fixed(details, 540);
            RectTransform detailsHeader = Row(details, "Header", 14);
            Text detailsTitle = Label(detailsHeader, "Title", signs, 28, Palette.Full, "Streams");
            Spacer(detailsHeader);
            Button back = Link(detailsHeader, "Back");
            // The streams scroll when there are more than RecorderPanel shows at once: RayPointer drags the list while the
            // trigger or a pinch is held on it. The bar at its right shows where the list is.
            RectTransform streams = Node(details, "Streams");
            Fixed(streams);
            var streamList = streams.gameObject.AddComponent<ScrollRect>();
            RectTransform viewport = Node(streams, "Viewport");
            viewport.anchorMin = Vector2.zero;
            viewport.anchorMax = Vector2.one;
            viewport.offsetMin = Vector2.zero;
            viewport.offsetMax = new Vector2(-14, 0);
            viewport.gameObject.AddComponent<RectMask2D>();
            RectTransform list = Column(viewport, "List", Pad(0, 0), 2);
            list.anchorMin = new Vector2(0, 1);
            list.anchorMax = Vector2.one;
            list.pivot = new Vector2(0.5f, 1);
            list.sizeDelta = Vector2.zero;
            list.gameObject.AddComponent<ContentSizeFitter>().verticalFit = ContentSizeFitter.FitMode.PreferredSize;
            RectTransform stream = StreamRow(list, "Stream", "");
            stream.gameObject.SetActive(false);
            streamList.viewport = viewport;
            streamList.content = list;
            streamList.horizontal = false;
            streamList.movementType = ScrollRect.MovementType.Clamped;
            streamList.inertia = false;
            streamList.verticalScrollbar = Bar(streams);
            streamList.verticalScrollbarVisibility = ScrollRect.ScrollbarVisibility.AutoHide;
            Text noStreams = Label(details, "None", body, BodySize, Palette.Half, "Nothing recorded yet.");
            RectTransform writerRow = StreamRow(details, "Writer", "file writer");
            Image writerLamp = writerRow.Find("Lamp").GetComponent<Image>();
            Text writer = writerRow.Find("Detail").GetComponent<Text>();
            Text session = Label(details, "Session", body, SmallSize, Palette.Half, "");
            RectTransform detailsFoot = Row(details, "Foot", 6);
            Spacer(detailsFoot);
            Button detailsCardToggle = Link(detailsFoot, "Show performance");

            // The chip that the panel shrinks to while recording: a stop button and the time, then how many problems, in
            // the worst one's colour, only while there are any. Pressed, it opens the panel in front of the wearer.
            RectTransform chip = Row(panel, "Chip", 12, TextAnchor.MiddleLeft, new RectOffset(6, 24, 0, 0));
            Fixed(chip, -1, 56);
            Control(chip, pill, Palette.Half, pillFill);
            // The stop button is the red dot with a white stop square in it, its light a disc round the pill's left end.
            RectTransform chipStopRect = Row(chip, "Stop", 0, TextAnchor.MiddleCenter);
            Fixed(chipStopRect, 44, 44);
            Button chipStop = Control(chipStopRect, null, default, disc);
            Image stopDot = Picture(chipStopRect, "Dot", disc, Palette.Red, 30);
            var stopSquare = Node(stopDot.transform, "Square").gameObject.AddComponent<Image>();
            stopSquare.color = Color.white;
            stopSquare.raycastTarget = false;
            stopSquare.rectTransform.sizeDelta = new Vector2(10, 10);
            // The time keeps a slot of fixed width, so that the chip does not move as it changes.
            RectTransform timeSlot = Row(chip, "Time Slot", 0, TextAnchor.MiddleCenter);
            Fixed(timeSlot, 3.06f * 34, 1.2f * 34);
            ClockFace chipClock = Clock(timeSlot, "Time", figures, 34);
            Text chipWord = Label(chip, "Word", figures, 19, Palette.Full, "");
            chipWord.gameObject.SetActive(false);

            // While recording, the chip is the recording's sign, pinned at the top left of the view: its top left corner
            // about 14 degrees left and 16 degrees up, inside the worst field of view Magic Leap gives for a good fit (41 by
            // 49 degrees, 51 diagonally) and clear of the middle of the view.
            var place = panel.gameObject.AddComponent<PanelPlace>();
            Set(place, "head", head.transform);
            Set(place, "pinnedPlace", new Vector3(-0.28f, 0.32f, 1.1f));

            // The performance card, for developers, pinned to the view at the top right as a child of the head: from about 4
            // to 17 degrees right and 5.5 to 16 degrees up, clear of the middle of the view and, as the left eye sees it,
            // inside the worst field of view; its top about level with the chip's, and its foot clear of the panel's top edge
            // when the panel is in front. Off until the panel turns it on. It has no GPU row: FrameTiming's GPU time is 0 on
            // ML2, as Recorder.WriteFrame notes.
            RectTransform card = NewCanvas("Performance Card", head.transform, new Vector3(0.182f, 0.188f, 1));
            card.localRotation = Quaternion.LookRotation(card.localPosition);
            Group<VerticalLayoutGroup>(card, Pad(14, 10), 4, TextAnchor.UpperLeft);
            Fixed(card, 308);
            var cardFitter = card.gameObject.AddComponent<ContentSizeFitter>();
            cardFitter.horizontalFit = cardFitter.verticalFit = ContentSizeFitter.FitMode.PreferredSize;
            Backdrop(card, "Frame", frame, Palette.Half);
            Text frameRate = CardRow(card, "Frame rate", out BarGraph frameRateGraph);
            Text cpu = CardRow(card, "CPU main", out BarGraph cpuGraph);
            Text recorder = CardRow(card, "Recorder", out BarGraph recorderGraph);
            Text dataRate = CardRow(card, "Writing", out BarGraph dataRateGraph);
            Set(dataRateGraph, "overColor", Palette.Half);
            Set(dataRateGraph, "markColor", Palette.Half);
            Text backlog = CardRow(card, "Writer behind", out RectTransform backlogSlot);
            // An outlined track, as the controls are, with the backlog as a bar inside.
            RectTransform track = Node(backlogSlot, "Track");
            Fixed(track, -1, 10, 1);
            Backdrop(track, "Outline", frame, Palette.Half);
            Image backlogBar = Picture(track, "Bar", null, Palette.Half, 4);
            Stretch(backlogBar, 3);
            backlogBar.rectTransform.anchorMax = new Vector2(0, 1);
            Text drops = CardRow(card, "Drops, 1 min");
            Text heap = CardRow(card, "C# heap");
            Text storage = CardRow(card, "Storage");
            Text battery = CardRow(card, "Battery");
            var performance = card.gameObject.AddComponent<PerformanceCard>();
            Set(performance, "frameRate", frameRate);
            Set(performance, "frameRateGraph", frameRateGraph);
            Set(performance, "cpu", cpu);
            Set(performance, "cpuGraph", cpuGraph);
            Set(performance, "recorder", recorder);
            Set(performance, "recorderGraph", recorderGraph);
            Set(performance, "dataRate", dataRate);
            Set(performance, "dataRateGraph", dataRateGraph);
            Set(performance, "backlog", backlog);
            Set(performance, "backlogBar", backlogBar);
            Set(performance, "drops", drops);
            Set(performance, "heap", heap);
            Set(performance, "storage", storage);
            Set(performance, "battery", battery);
            card.gameObject.SetActive(false);

            // While the open panel is out of view and the menu button has not been used yet, a line pinned to the view says
            // how to bring the panel back: about 11 degrees below the middle of the view, within about 8 degrees either side.
            RectTransform menuHint = NewCanvas("Menu Hint", head.transform, new Vector3(0, -0.21f, 1.1f));
            menuHint.localRotation = Quaternion.LookRotation(menuHint.localPosition);
            Group<VerticalLayoutGroup>(menuHint, Pad(0, 0), 0, TextAnchor.MiddleCenter);
            var hintFitter = menuHint.gameObject.AddComponent<ContentSizeFitter>();
            hintFitter.horizontalFit = hintFitter.verticalFit = ContentSizeFitter.FitMode.PreferredSize;
            Label(menuHint, "Text", body, LineSize, Palette.Full, "Press the menu button to bring the panel back", TextAnchor.MiddleCenter);
            menuHint.gameObject.SetActive(false);

            // The controller points with its pointer pose and presses with the trigger; each hand, through OpenXR's Hand
            // Interaction Profile, points with its aim pose and presses with a pinch.
            RayPointer controller = Pointer(origin, panel, line, "Controller", "<MagicLeapController>", "trigger");
            RayPointer leftHand = Pointer(origin, panel, line, "Left Hand", "<HandInteraction>{LeftHand}", "pinchValue");
            RayPointer rightHand = Pointer(origin, panel, line, "Right Hand", "<HandInteraction>{RightHand}", "pinchValue");
            Set(leftHand, "controller", controller);
            Set(rightHand, "controller", controller);

            var view = panel.gameObject.AddComponent<RecorderPanel>();
            Set(view, "ready", ready.gameObject);
            Set(view, "recording", recording.gameObject);
            Set(view, "details", details.gameObject);
            Set(view, "chip", chip.gameObject);
            Set(view, "frame", outline);
            Set(view, "place", place);
            Set(view, "sign", readySign);
            Set(view, "presetRow", preset);
            Set(view, "facts", facts);
            Set(view, "readyConsent", readyConsent);
            Set(view, "warnings", warnings);
            Set(view, "readyMessage", readyMessage);
            Set(view, "record", record);
            Set(view, "last", last.gameObject);
            Set(view, "lastRecording", lastRecording);
            Set(view, "lastFolder", lastFolder);
            Set(view, "verdictLamp", verdict.transform.parent.Find("Lamp").GetComponent<Image>());
            Set(view, "verdictText", verdict);
            Set(view, "readyDiscard", readyDiscard);
            Set(view, "readyDetails", readyDetails);
            Set(view, "clocks", chipClock, recordingClock);
            Set(view, "chipWord", chipWord);
            Set(view, "chipStop", chipStop);
            Set(view, "sizeAndPreset", sizeAndPreset);
            Set(view, "problemRows", problemRows);
            Set(view, "okLamp", okLamp);
            Set(view, "okText", okText);
            Set(view, "recordingMessage", recordingMessage);
            Set(view, "stop", stop);
            Set(view, "recordingDetails", recordingDetails);
            Set(view, "hide", hide);
            Set(view, "streamRow", stream);
            Set(view, "streamList", streamList);
            Set(view, "noStreams", noStreams.gameObject);
            Set(view, "detailsTitle", detailsTitle);
            Set(view, "writerLamp", writerLamp);
            Set(view, "writer", writer);
            Set(view, "session", session);
            Set(view, "back", back);
            Set(view, "cardToggles", readyCardToggle, detailsCardToggle);
            Set(view, "card", performance);
            Set(view, "menuHint", menuHint.gameObject);
            var sample = panel.gameObject.AddComponent<RecorderSample>();
            Set(sample, "configs", example);

            EditorSceneManager.SaveScene(SceneManager.GetActiveScene(), ScenePath);
            Debug.Log("[ml2rec] wrote " + ScenePath);
        }

        // A pointer at the panel with its ray and its dot, moved by a device's pointer pose: the controller's, or a hand's aim.
        static RayPointer Pointer(Transform origin, RectTransform panel, Material line, string name, string device, string press)
        {
            var go = new GameObject(name);
            go.transform.SetParent(origin, false);
            var pose = go.AddComponent<TrackedPoseDriver>();
            pose.positionInput = Action(name + " Position", device + "/pointerPosition", "Vector3");
            pose.rotationInput = Action(name + " Rotation", device + "/pointerRotation", "Quaternion");
            pose.trackingStateInput = Action(name + " Tracking State", device + "/trackingState", "Integer");
            var ray = go.AddComponent<LineRenderer>();
            ray.sharedMaterial = line;
            ray.positionCount = 2;
            ray.widthMultiplier = 0.002f;
            ray.startColor = new Color(1, 1, 1, 0.8f);
            ray.endColor = new Color(1, 1, 1, 0.1f);
            ray.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
            ray.receiveShadows = false;
            ray.enabled = false;
            Image dot = Picture(panel, name + " Dot", disc, Palette.Full, 10);
            dot.GetComponent<LayoutElement>().ignoreLayout = true;
            dot.rectTransform.sizeDelta = new Vector2(10, 10);
            dot.gameObject.SetActive(false);
            var pointer = go.AddComponent<RayPointer>();
            Set(pointer, "panel", panel);
            Set(pointer, "dot", dot.rectTransform);
            Set(pointer, "ray", ray);
            Set(pointer, "press", RayPointer.ButtonAction(name + " Press", device + "/" + press));
            Set(pointer, "tracked", RayPointer.ButtonAction(name + " Tracked", device + "/isTracked"));
            return pointer;
        }

        static InputActionProperty Action(string name, string binding, string controlType) =>
            new InputActionProperty(new InputAction(name, InputActionType.Value, binding, expectedControlType: controlType));

        static Material PointerMaterial()
        {
            string path = Folder + "/Pointer.mat";
            var material = AssetDatabase.LoadAssetAtPath<Material>(path);
            if (material != null) return material;
            material = new Material(Shader.Find("Sprites/Default"));
            AssetDatabase.CreateAsset(material, path);
            return material;
        }

        static RecordingConfigAsset ExampleConfig()
        {
            string path = Folder + "/gaze_only_head_120hz.asset";
            var config = AssetDatabase.LoadAssetAtPath<RecordingConfigAsset>(path);
            if (config != null) return config;
            config = ScriptableObject.CreateInstance<RecordingConfigAsset>();
            config.Json = "{\"version\": 1, \"preset\": \"gaze_only\", \"streams\": {\"head_pose\": {\"rate_hz\": 120}}}";
            AssetDatabase.CreateAsset(config, path);
            return config;
        }

        // ---- Pictures: white shapes with smooth edges, tinted by their Images -----------------------------------

        static void DrawPictures()
        {
            string folder = Folder + "/Sprites";
            Directory.CreateDirectory(folder);
            const float stroke = 1.5f * Px;
            // A rounded corner of 5 units, for 9-slicing: the outline round a view or a control, and its fill.
            const float corner = 5 * Px;
            int box = 2 * ((int)corner + 2) + 2;
            Draw(folder + "/Frame.png", box, (x, y) => Band(Box(x, y, box, corner), stroke));
            Draw(folder + "/Fill.png", box, (x, y) => Inside(Box(x, y, box, corner)));
            // The chip's outline, 56 units high with round ends.
            const float end = 27.5f * Px;
            int ends = 2 * ((int)end + 1) + 2;
            Draw(folder + "/Pill.png", ends, (x, y) => Band(Box(x, y, ends, end), stroke));
            Draw(folder + "/Pill Fill.png", ends, (x, y) => Inside(Box(x, y, ends, end)));
            Draw(folder + "/Disc.png", 64, (x, y) => Inside(Vector2.Distance(new Vector2(x, y), new Vector2(32, 32)) - 31));
            AssetDatabase.Refresh();
            frame = Import(folder + "/Frame.png", (int)corner + 2);
            fill = Import(folder + "/Fill.png", (int)corner + 2);
            pill = Import(folder + "/Pill.png", (int)end + 1);
            pillFill = Import(folder + "/Pill Fill.png", (int)end + 1);
            disc = Import(folder + "/Disc.png", 0);
        }

        // Writes a size x size picture whose alpha is coverage at each pixel's centre.
        static void Draw(string path, int size, Func<float, float, float> coverage)
        {
            var pixels = new Color32[size * size];
            for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                pixels[y * size + x] = new Color32(255, 255, 255, (byte)Mathf.RoundToInt(Mathf.Clamp01(coverage(x + 0.5f, y + 0.5f)) * 255));
            var texture = new Texture2D(size, size, TextureFormat.RGBA32, false);
            texture.SetPixels32(pixels);
            File.WriteAllBytes(path, texture.EncodeToPNG());
            Object.DestroyImmediate(texture);
        }

        static Sprite Import(string path, int border)
        {
            var importer = (TextureImporter)AssetImporter.GetAtPath(path);
            importer.textureType = TextureImporterType.Sprite;
            importer.spriteImportMode = SpriteImportMode.Single;
            // A canvas draws 100 sprite pixels to a unit at a multiplier of 1.
            importer.spritePixelsPerUnit = 100 * Px;
            importer.spriteBorder = new Vector4(border, border, border, border);
            importer.mipmapEnabled = true;
            importer.filterMode = FilterMode.Trilinear;
            importer.wrapMode = TextureWrapMode.Clamp;
            importer.alphaIsTransparency = true;
            importer.textureCompression = TextureImporterCompression.Uncompressed;
            importer.SaveAndReimport();
            return AssetDatabase.LoadAssetAtPath<Sprite>(path);
        }

        // Signed distance to a box filling a size x size picture but for a pixel's margin, with rounded corners.
        static float Box(float x, float y, int size, float radius)
        {
            float half = size / 2f - 1;
            float qx = Mathf.Abs(x - size / 2f) - (half - radius), qy = Mathf.Abs(y - size / 2f) - (half - radius);
            return new Vector2(Mathf.Max(qx, 0), Mathf.Max(qy, 0)).magnitude + Mathf.Min(Mathf.Max(qx, qy), 0) - radius;
        }

        static float Inside(float distance) => Mathf.Clamp01(0.5f - distance);

        // A band of the given width just inside the edge.
        static float Band(float distance, float width) => Mathf.Clamp01(0.5f - distance) * Mathf.Clamp01(0.5f + distance + width);

        // ---- Layout -------------------------------------------------------------------------------------------

        static RectTransform NewCanvas(string name, Transform parent, Vector3 position)
        {
            var go = new GameObject(name, typeof(RectTransform), typeof(Canvas), typeof(CanvasScaler));
            go.GetComponent<Canvas>().renderMode = RenderMode.WorldSpace;
            // Text is drawn at two pixels to a unit, about what ML2 shows at 1.1 m.
            go.GetComponent<CanvasScaler>().dynamicPixelsPerUnit = 2;
            var rect = (RectTransform)go.transform;
            rect.SetParent(parent, false);
            rect.localScale = Vector3.one * Scale;
            rect.localPosition = position;
            return rect;
        }

        static RectTransform Node(Transform parent, string name)
        {
            var rect = (RectTransform)new GameObject(name, typeof(RectTransform)).transform;
            rect.SetParent(parent, false);
            return rect;
        }

        static RectOffset Pad(int x, int y) => new RectOffset(x, x, y, y);

        static void Group<T>(RectTransform rect, RectOffset padding, float spacing, TextAnchor alignment) where T : HorizontalOrVerticalLayoutGroup
        {
            var group = rect.gameObject.AddComponent<T>();
            group.padding = padding;
            group.spacing = spacing;
            group.childAlignment = alignment;
            group.childControlWidth = true;
            group.childControlHeight = true;
            // A column gives its children its width; a row gives them what they ask for.
            group.childForceExpandWidth = group is VerticalLayoutGroup;
            group.childForceExpandHeight = false;
        }

        static RectTransform Column(Transform parent, string name, RectOffset padding, float spacing)
        {
            RectTransform rect = Node(parent, name);
            Group<VerticalLayoutGroup>(rect, padding, spacing, TextAnchor.UpperLeft);
            return rect;
        }

        static RectTransform Row(Transform parent, string name, float spacing, TextAnchor alignment = TextAnchor.MiddleLeft, RectOffset padding = null)
        {
            RectTransform rect = Node(parent, name);
            Group<HorizontalLayoutGroup>(rect, padding ?? new RectOffset(), spacing, alignment);
            return rect;
        }

        static LayoutElement Fixed(Component component, float width = -1, float height = -1, float flexibleWidth = -1)
        {
            if (!component.TryGetComponent(out LayoutElement element)) element = component.gameObject.AddComponent<LayoutElement>();
            // A size given is also the least: a row whose text asks for more than there is shrinks its children
            // towards their least sizes, and a text's is 0.
            element.minWidth = width;
            element.minHeight = height;
            element.preferredWidth = width;
            element.preferredHeight = height;
            element.flexibleWidth = flexibleWidth;
            return element;
        }

        static void Spacer(Transform row) => Fixed(Node(row, "Space"), -1, -1, 1);

        static Text Label(Transform parent, string name, Font font, int size, Color color, string text, TextAnchor alignment = TextAnchor.MiddleLeft)
        {
            var label = Node(parent, name).gameObject.AddComponent<Text>();
            label.font = font;
            label.fontSize = size;
            label.color = color;
            label.text = text;
            label.alignment = alignment;
            label.supportRichText = false;
            label.horizontalOverflow = HorizontalWrapMode.Wrap;
            label.verticalOverflow = VerticalWrapMode.Overflow;
            label.raycastTarget = false;
            return label;
        }

        // Spaced capitals: the sign and the buttons' words.
        static Text Caps(Transform parent, string name, int size, Color color, string text, float tracking)
        {
            Text caps = Label(parent, name, signs, size, color, text, TextAnchor.MiddleCenter);
            caps.horizontalOverflow = HorizontalWrapMode.Overflow;
            Set(caps.gameObject.AddComponent<Tracking>(), "em", tracking);
            return caps;
        }

        // A lamp and a line of text beside it, which wraps; returns the text. The lamp is as tall as a line of the text
        // and keeps its round shape in it, so that it stays level with the first line.
        static Text Line(Transform parent, string name, int size)
        {
            RectTransform row = Row(parent, name, 10, TextAnchor.UpperLeft);
            Image lamp = Picture(row, "Lamp", disc, Palette.Unlit, 12);
            lamp.preserveAspect = true;
            Fixed(lamp, 12, size * 1.2f);
            Text text = Label(row, "Text", body, size, Palette.Full, "");
            Fixed(text, 0, -1, 1);
            return text;
        }

        // A row of the performance card: its name, a value, and room for a graph or a bar; returns the value.
        static Text CardRow(Transform card, string name, out RectTransform slot)
        {
            RectTransform row = Row(card, name, 8);
            Fixed(row, -1, 20);
            Fixed(Label(row, "Name", body, CardNameSize, Palette.Half, name), 96);
            Text value = Label(row, "Value", figures, CardValueSize, Palette.Full, "–");
            Fixed(value, 104);
            slot = Row(row, "Graph", 0);
            Fixed(slot, -1, 20, 1);
            return value;
        }

        static Text CardRow(Transform card, string name, out BarGraph graph)
        {
            Text value = CardRow(card, name, out RectTransform slot);
            graph = Node(slot, "Bars").gameObject.AddComponent<BarGraph>();
            graph.raycastTarget = false;
            Stretch(graph);
            return value;
        }

        // A row of the performance card with text only, one line high whatever the text, so that the card keeps its height.
        static Text CardRow(Transform card, string name)
        {
            RectTransform row = Row(card, name, 8);
            Fixed(row, -1, 20);
            Fixed(Label(row, "Name", body, CardNameSize, Palette.Half, name), 96);
            Text value = Label(row, "Value", figures, CardValueSize, Palette.Full, "–");
            value.verticalOverflow = VerticalWrapMode.Truncate;
            Fixed(value, 0, 20, 1);
            return value;
        }

        // A lamp, a name and what it says: a stream's row in Details, and the writer's.
        static RectTransform StreamRow(Transform parent, string name, string label)
        {
            RectTransform row = Row(parent, name, 10);
            // A fixed height, which RecorderPanel sizes the list by.
            Fixed(row, -1, 21);
            Picture(row, "Lamp", disc, Palette.Unlit, 10);
            Fixed(Label(row, "Label", body, BodySize, Palette.Full, label), 210);
            Fixed(Label(row, "Detail", body, BodySize, Palette.Half, ""), 0, -1, 1);
            return row;
        }

        // A list's scroll bar at its right edge: a Half line, with the part of the list in view in Full. It only shows where
        // the list is; RayPointer drags the list itself.
        static Scrollbar Bar(RectTransform list)
        {
            RectTransform rect = Node(list, "Bar");
            rect.anchorMin = new Vector2(1, 0);
            rect.anchorMax = Vector2.one;
            rect.pivot = new Vector2(1, 0.5f);
            rect.sizeDelta = new Vector2(3, 0);
            rect.anchoredPosition = Vector2.zero;
            var track = Node(rect, "Track").gameObject.AddComponent<Image>();
            track.color = Palette.Half;
            track.raycastTarget = false;
            track.rectTransform.anchorMin = new Vector2(0.5f, 0);
            track.rectTransform.anchorMax = new Vector2(0.5f, 1);
            track.rectTransform.sizeDelta = new Vector2(1.5f, 0);
            var thumb = Node(rect, "Thumb").gameObject.AddComponent<Image>();
            thumb.color = Palette.Full;
            thumb.raycastTarget = false;
            thumb.rectTransform.sizeDelta = Vector2.zero;
            var bar = rect.gameObject.AddComponent<Scrollbar>();
            bar.handleRect = thumb.rectTransform;
            bar.direction = Scrollbar.Direction.BottomToTop;
            bar.transition = Selectable.Transition.None;
            bar.navigation = new Navigation { mode = Navigation.Mode.None };
            bar.interactable = false;
            return bar;
        }

        static Image Picture(Transform parent, string name, Sprite sprite, Color color, float size)
        {
            var image = Node(parent, name).gameObject.AddComponent<Image>();
            image.sprite = sprite;
            image.color = color;
            image.raycastTarget = false;
            image.rectTransform.sizeDelta = new Vector2(size, size);
            Fixed(image, size, size);
            return image;
        }

        // Fills its parent, inset by a margin, outside of the parent's layout.
        static void Stretch(Graphic graphic, float inset = 0)
        {
            RectTransform rect = graphic.rectTransform;
            rect.anchorMin = Vector2.zero;
            rect.anchorMax = Vector2.one;
            rect.offsetMin = new Vector2(inset, inset);
            rect.offsetMax = new Vector2(-inset, -inset);
            Fixed(graphic).ignoreLayout = true;
        }

        static Image Backdrop(Transform parent, string name, Sprite sprite, Color color)
        {
            var image = Node(parent, name).gameObject.AddComponent<Image>();
            image.sprite = sprite;
            image.type = Image.Type.Sliced;
            image.color = color;
            image.raycastTarget = false;
            Stretch(image);
            return image;
        }

        // A control: a light behind its content while the ray is on it, in the control's shape, an outline if it has one,
        // and a CanvasGroup that RecorderPanel dims it with when it cannot be used.
        static Button Control(RectTransform rect, Sprite outline, Color outlineColor, Sprite shape = null)
        {
            Image hover = Backdrop(rect, "Hover", shape != null ? shape : fill, Color.white);
            if (outline != null) Backdrop(rect, "Outline", outline, outlineColor);
            var button = rect.gameObject.AddComponent<Button>();
            button.targetGraphic = hover;
            // RayPointer sends the pointer events; there is no EventSystem to navigate with.
            button.navigation = new Navigation { mode = Navigation.Mode.None };
            button.colors = new ColorBlock
            {
                normalColor = new Color(1, 1, 1, 0),
                highlightedColor = new Color(1, 1, 1, 0.14f),
                pressedColor = new Color(1, 1, 1, 0.28f),
                selectedColor = new Color(1, 1, 1, 0),
                disabledColor = new Color(1, 1, 1, 0),
                colorMultiplier = 1,
                fadeDuration = 0.08f,
            };
            rect.gameObject.AddComponent<CanvasGroup>();
            return button;
        }

        // An underlined word that acts.
        static Button Link(Transform parent, string text)
        {
            RectTransform rect = Column(parent, text, Pad(6, 3), 1);
            // A column asks for all the width it can get; a link takes only its word's.
            Fixed(rect, -1, -1, 0);
            Button button = Control(rect, null, default);
            Label(rect, "Text", control, BodySize, Palette.Full, text);
            var underline = Node(rect, "Underline").gameObject.AddComponent<Image>();
            underline.color = Palette.Full;
            underline.raycastTarget = false;
            Fixed(underline, -1, 1);
            return button;
        }

        // The running time in cells of fixed width; ClockFace lays them out.
        static ClockFace Clock(Transform parent, string name, Font font, int size)
        {
            RectTransform rect = Node(parent, name);
            Fixed(rect, 2.28f * size, 1.2f * size);
            var cells = new Object[7];
            string[] shown = { "0", ":", "0", "0", ":", "0", "0" };
            for (int i = 0; i < cells.Length; ++i)
            {
                Text cell = Label(rect, "Cell " + i, font, size, Palette.Full, shown[i], TextAnchor.MiddleCenter);
                cell.horizontalOverflow = HorizontalWrapMode.Overflow;
                cells[i] = cell;
            }
            var face = rect.gameObject.AddComponent<ClockFace>();
            Set(face, "cells", cells);
            return face;
        }

        static void Set(Object target, string field, params Object[] values)
        {
            var serialized = new SerializedObject(target);
            SerializedProperty property = serialized.FindProperty(field);
            if (property.isArray)
            {
                property.arraySize = values.Length;
                for (int i = 0; i < values.Length; ++i) property.GetArrayElementAtIndex(i).objectReferenceValue = values[i];
            }
            else
            {
                property.objectReferenceValue = values[0];
            }
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }

        static void Set(Object target, string field, Color value)
        {
            var serialized = new SerializedObject(target);
            serialized.FindProperty(field).colorValue = value;
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }

        static void Set(Object target, string field, float value)
        {
            var serialized = new SerializedObject(target);
            serialized.FindProperty(field).floatValue = value;
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }

        static void Set(Object target, string field, InputActionProperty value)
        {
            var serialized = new SerializedObject(target);
            serialized.FindProperty(field).boxedValue = value;
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }

        static void Set(Object target, string field, Vector3 value)
        {
            var serialized = new SerializedObject(target);
            serialized.FindProperty(field).vector3Value = value;
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }
    }
}
