// Writes the recorder sample's scene, its pointer material and its example configuration into the sample's folder
// (Assets/RecorderSample links to the package's Samples~/Recorder). The layout lives here so that it can be
// reviewed and changed as code; after a change, run it and commit what it writes:
//   Unity -batchmode -quit -projectPath unity -executeMethod Ml2Rec.RecorderSampleScene.Create
using Ml2Rec.Samples;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.InputSystem;
using UnityEngine.InputSystem.XR;
using UnityEngine.SceneManagement;
using UnityEngine.UI;

namespace Ml2Rec
{
    public static class RecorderSampleScene
    {
        public const string Folder = "Assets/RecorderSample";
        public const string ScenePath = Folder + "/RecorderSample.unity";
        // One canvas unit is a millimetre.
        const float Scale = 0.001f;

        static Font font;
        static Sprite knob, rounded;

        [MenuItem("ml2rec/Create recorder sample scene")]
        public static void Create()
        {
            font = Resources.GetBuiltinResource<Font>("LegacyRuntime.ttf");
            knob = AssetDatabase.GetBuiltinExtraResource<Sprite>("UI/Skin/Knob.psd");
            rounded = AssetDatabase.GetBuiltinExtraResource<Sprite>("UI/Skin/UISprite.psd");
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

            RectTransform panel = NewCanvas("Panel", origin, new Vector2(900, 620), new Vector3(0, 0, 1.1f));
            Image background = Box(panel, "Background", 0, 0, 900, 620).gameObject.AddComponent<Image>();
            background.sprite = rounded;
            background.type = Image.Type.Sliced;
            background.color = new Color(0.06f, 0.07f, 0.09f, 0.92f);
            background.raycastTarget = false;

            Label(panel, "Title", 24, 18, 300, 40, 30, "ml2rec recorder").fontStyle = FontStyle.Bold;
            RectTransform panelRecording = Box(panel, "Recording", 310, 22, 140, 34);
            NewLamp(panelRecording, "Lamp", 0, 7, 20).color = Color.red;
            Text panelTime = Label(panelRecording, "Time", 28, 0, 112, 34, 24, "REC 00:00");
            panelTime.color = new Color(1, 0.35f, 0.35f);
            panelRecording.gameObject.SetActive(false);

            Button previous = NewButton(panel, "Previous", 24, 70, 56, 56, "<");
            Text choice = Label(panel, "Choice", 90, 70, 280, 56, 26, "", TextAnchor.MiddleCenter);
            Button next = NewButton(panel, "Next", 380, 70, 56, 56, ">");
            Text summary = Label(panel, "Summary", 24, 140, 412, 250, 17, "");
            Text consent = Label(panel, "Consent", 24, 398, 412, 26, 16, "");
            consent.color = new Color(0.7f, 0.7f, 0.7f);
            Button start = NewButton(panel, "Start", 24, 432, 128, 60, "Start");
            Button stop = NewButton(panel, "Stop", 166, 432, 128, 60, "Stop");
            Button discard = NewButton(panel, "Discard", 308, 432, 128, 60, "Discard");
            Text status = Label(panel, "Status", 24, 506, 412, 100, 17, "");
            status.color = new Color(1, 0.9f, 0.6f);

            Image writerLamp = NewLamp(panel, "Writer Lamp", 460, 24, 20);
            Text writer = Label(panel, "Writer", 488, 20, 400, 44, 16, "not writing");
            Label(panel, "Streams", 460, 72, 400, 28, 18, "Streams").fontStyle = FontStyle.Bold;
            RectTransform row = Box(panel, "Stream", 460, 104, 420, 26);
            NewLamp(row, "Lamp", 0, 4, 18);
            Label(row, "Label", 26, 0, 170, 26, 16, "");
            Label(row, "Detail", 198, 0, 222, 26, 14, "");
            row.gameObject.SetActive(false);

            var dot = (RectTransform)NewLamp(panel, "Pointer Dot", 0, 0, 14).transform;
            dot.anchorMin = dot.anchorMax = dot.pivot = new Vector2(0.5f, 0.5f);
            dot.GetComponent<Image>().color = new Color(0.4f, 0.9f, 1f);
            dot.gameObject.SetActive(false);

            RectTransform indicator = NewCanvas("Recording Indicator", head.transform, new Vector2(200, 44), new Vector3(-0.17f, 0.15f, 1));
            NewLamp(indicator, "Lamp", 8, 12, 20).color = Color.red;
            Text indicatorTime = Label(indicator, "Time", 36, 4, 160, 36, 26, "REC 00:00");
            indicatorTime.color = new Color(1, 0.35f, 0.35f);
            indicator.gameObject.SetActive(false);

            var recorderPanel = panel.gameObject.AddComponent<RecorderPanel>();
            Set(recorderPanel, "previous", previous);
            Set(recorderPanel, "next", next);
            Set(recorderPanel, "start", start);
            Set(recorderPanel, "stop", stop);
            Set(recorderPanel, "discard", discard);
            Set(recorderPanel, "choice", choice);
            Set(recorderPanel, "summary", summary);
            Set(recorderPanel, "consent", consent);
            Set(recorderPanel, "status", status);
            Set(recorderPanel, "writer", writer);
            Set(recorderPanel, "writerLamp", writerLamp);
            Set(recorderPanel, "recording", panelRecording.gameObject, indicator.gameObject);
            Set(recorderPanel, "recordingTime", panelTime, indicatorTime);
            Set(recorderPanel, "streamRow", row);
            Set(recorderPanel, "rowHeight", 26f);
            var sample = panel.gameObject.AddComponent<RecorderSample>();
            Set(sample, "configs", example);

            var controller = new GameObject("Controller");
            controller.transform.SetParent(origin, false);
            var controllerPose = controller.AddComponent<TrackedPoseDriver>();
            controllerPose.positionInput = Action("Controller Position", "<MagicLeapController>/pointerPosition", "Vector3");
            controllerPose.rotationInput = Action("Controller Rotation", "<MagicLeapController>/pointerRotation", "Quaternion");
            controllerPose.trackingStateInput = Action("Controller Tracking State", "<MagicLeapController>/trackingState", "Integer");
            var ray = controller.AddComponent<LineRenderer>();
            ray.sharedMaterial = line;
            ray.positionCount = 2;
            ray.widthMultiplier = 0.002f;
            ray.startColor = new Color(1, 1, 1, 0.8f);
            ray.endColor = new Color(1, 1, 1, 0.1f);
            ray.shadowCastingMode = UnityEngine.Rendering.ShadowCastingMode.Off;
            ray.receiveShadows = false;
            ray.enabled = false;
            var pointer = controller.AddComponent<ControllerPointer>();
            Set(pointer, "panel", panel);
            Set(pointer, "dot", dot);
            Set(pointer, "ray", ray);

            EditorSceneManager.SaveScene(SceneManager.GetActiveScene(), ScenePath);
            Debug.Log("[ml2rec] wrote " + ScenePath);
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

        static RectTransform NewCanvas(string name, Transform parent, Vector2 size, Vector3 position)
        {
            var go = new GameObject(name, typeof(RectTransform), typeof(Canvas), typeof(CanvasScaler));
            go.GetComponent<Canvas>().renderMode = RenderMode.WorldSpace;
            // Sharper text up close.
            go.GetComponent<CanvasScaler>().dynamicPixelsPerUnit = 3;
            var rect = (RectTransform)go.transform;
            rect.SetParent(parent, false);
            rect.sizeDelta = size;
            rect.localScale = Vector3.one * Scale;
            rect.localPosition = position;
            return rect;
        }

        // x and y from the parent's top left corner, in canvas units.
        static RectTransform Box(Transform parent, string name, float x, float y, float width, float height)
        {
            var rect = (RectTransform)new GameObject(name, typeof(RectTransform)).transform;
            rect.SetParent(parent, false);
            rect.anchorMin = rect.anchorMax = rect.pivot = new Vector2(0, 1);
            rect.anchoredPosition = new Vector2(x, -y);
            rect.sizeDelta = new Vector2(width, height);
            return rect;
        }

        static Text Label(Transform parent, string name, float x, float y, float width, float height, int size, string text,
            TextAnchor alignment = TextAnchor.UpperLeft)
        {
            var label = Box(parent, name, x, y, width, height).gameObject.AddComponent<Text>();
            label.font = font;
            label.fontSize = size;
            label.text = text;
            label.alignment = alignment;
            label.color = Color.white;
            label.horizontalOverflow = HorizontalWrapMode.Wrap;
            label.verticalOverflow = VerticalWrapMode.Truncate;
            label.raycastTarget = false;
            return label;
        }

        static Image NewLamp(Transform parent, string name, float x, float y, float size)
        {
            var lamp = Box(parent, name, x, y, size, size).gameObject.AddComponent<Image>();
            lamp.sprite = knob;
            lamp.color = new Color(0.35f, 0.35f, 0.35f);
            lamp.raycastTarget = false;
            return lamp;
        }

        static Button NewButton(Transform parent, string name, float x, float y, float width, float height, string text)
        {
            RectTransform rect = Box(parent, name, x, y, width, height);
            var image = rect.gameObject.AddComponent<Image>();
            image.sprite = rounded;
            image.type = Image.Type.Sliced;
            var button = rect.gameObject.AddComponent<Button>();
            button.targetGraphic = image;
            // ControllerPointer sends the pointer events; there is no EventSystem to navigate with.
            button.navigation = new Navigation { mode = Navigation.Mode.None };
            button.colors = new ColorBlock
            {
                normalColor = new Color(0.22f, 0.26f, 0.34f),
                highlightedColor = new Color(0.3f, 0.45f, 0.75f),
                pressedColor = new Color(0.45f, 0.65f, 1f),
                selectedColor = new Color(0.22f, 0.26f, 0.34f),
                disabledColor = new Color(0.12f, 0.12f, 0.14f, 0.7f),
                colorMultiplier = 1,
                fadeDuration = 0.05f,
            };
            Label(rect, "Text", 0, 0, width, height, 22, text, TextAnchor.MiddleCenter);
            return button;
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

        static void Set(Object target, string field, float value)
        {
            var serialized = new SerializedObject(target);
            serialized.FindProperty(field).floatValue = value;
            serialized.ApplyModifiedPropertiesWithoutUndo();
        }
    }
}
