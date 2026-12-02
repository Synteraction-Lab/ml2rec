using System.Collections.Generic;
using UnityEngine;
using UnityEngine.UI;

namespace Ml2Rec.Samples
{
    /// <summary>The panel's widgets. RecorderSample says what to show; this class only draws it.</summary>
    public sealed class RecorderPanel : MonoBehaviour
    {
        [SerializeField] Button previous, next, start, stop, discard;
        [SerializeField] Text choice, summary, consent, status, writer;
        [SerializeField] Image writerLamp;
        [Tooltip("REC and the time, on the panel and fixed to the wearer's view.")]
        [SerializeField] GameObject[] recording;
        [SerializeField] Text[] recordingTime;
        [Tooltip("A stream's row: children Lamp (Image), Label and Detail (Text). Copied for every stream.")]
        [SerializeField] RectTransform streamRow;
        [SerializeField] float rowHeight = 28;

        readonly List<RectTransform> rows = new List<RectTransform>();
        readonly List<(Image lamp, Text detail)> streams = new List<(Image, Text)>();
        int shownSeconds = int.MinValue;

        public Button Previous => previous;
        public Button Next => next;
        public Button StartButton => start;
        public Button StopButton => stop;
        public Button DiscardButton => discard;

        public void ShowChoice(string name, string description)
        {
            choice.text = name;
            summary.text = description;
        }

        public void ShowConsent(string text) => consent.text = text;

        public void Say(string message) => status.text = message;

        public void Enable(bool choose, bool canStart, bool canStop, bool canDiscard)
        {
            previous.interactable = choose;
            next.interactable = choose;
            start.interactable = canStart;
            stop.interactable = canStop;
            discard.interactable = canDiscard;
        }

        public void ShowRecording(bool on, double seconds)
        {
            int shown = on ? (int)seconds : -1;
            if (shown == shownSeconds) return;
            shownSeconds = shown;
            foreach (GameObject indicator in recording) indicator.SetActive(on);
            if (!on) return;
            string time = $"REC {shown / 60:00}:{shown % 60:00}";
            foreach (Text text in recordingTime) text.text = time;
        }

        public void ShowStreams(IReadOnlyList<string> labels)
        {
            foreach (RectTransform row in rows) Destroy(row.gameObject);
            rows.Clear();
            streams.Clear();
            for (int i = 0; i < labels.Count; ++i)
            {
                RectTransform row = Instantiate(streamRow, streamRow.parent);
                row.gameObject.SetActive(true);
                row.anchoredPosition = streamRow.anchoredPosition + Vector2.down * rowHeight * i;
                row.Find("Label").GetComponent<Text>().text = labels[i];
                rows.Add(row);
                streams.Add((row.Find("Lamp").GetComponent<Image>(), row.Find("Detail").GetComponent<Text>()));
                ShowStream(i, Lamp.Waiting, "");
            }
        }

        public void ShowStream(int stream, Lamp lamp, string detail)
        {
            streams[stream].lamp.color = ColorOf(lamp);
            streams[stream].detail.text = detail;
        }

        public void ShowWriter(Lamp lamp, string text)
        {
            writerLamp.color = ColorOf(lamp);
            writer.text = text;
        }

        static Color ColorOf(Lamp lamp)
        {
            switch (lamp)
            {
                case Lamp.Waiting: return new Color(0.45f, 0.6f, 0.9f);
                case Lamp.Green: return new Color(0.2f, 0.85f, 0.3f);
                case Lamp.Orange: return new Color(1f, 0.6f, 0.1f);
                case Lamp.Red: return new Color(1f, 0.2f, 0.2f);
                default: return new Color(0.35f, 0.35f, 0.35f);
            }
        }
    }
}
