using UnityEngine;
using UnityEngine.UI;

namespace Ml2Rec.Samples
{
    /// <summary>
    /// A History as bars, the newest on the right, with a dashed line across at a mark such as a budget. Bars above the
    /// mark take another colour. The mesh is made again only when Show is called.
    /// </summary>
    [RequireComponent(typeof(CanvasRenderer))]
    public sealed class BarGraph : MaskableGraphic
    {
        [SerializeField] Color barColor = Palette.Half;
        [Tooltip("For bars above the mark.")]
        [SerializeField] Color overColor = Palette.Amber;
        [SerializeField] Color markColor = Palette.Amber;
        [Tooltip("Canvas units between bars.")]
        [SerializeField] float gap = 1;

        History history;
        float top, mark;

        /// <summary>Draws values on a scale from 0 to top, values above it cut at the top, and the dashed line at mark.</summary>
        public void Show(History values, float scaleTop, float markAt)
        {
            history = values;
            top = scaleTop;
            mark = markAt;
            SetVerticesDirty();
        }

        protected override void OnPopulateMesh(VertexHelper vh)
        {
            vh.Clear();
            Rect r = GetPixelAdjustedRect();
            Quad(vh, r.xMin, r.yMin, r.xMax, r.yMin + 1, barColor);
            if (history == null || top <= 0) return;
            float step = r.width / history.Capacity;
            int empty = history.Capacity - history.Count;
            for (int i = 0; i < history.Count; ++i)
            {
                float value = history[i];
                float height = Mathf.Clamp01(value / top) * r.height;
                if (height <= 0) continue;
                float x = r.xMin + (empty + i) * step;
                Quad(vh, x, r.yMin, x + step - gap, r.yMin + Mathf.Max(height, 1), mark > 0 && value > mark ? overColor : barColor);
            }
            if (mark <= 0 || mark > top) return;
            float y = r.yMin + mark / top * r.height;
            for (float x = r.xMin; x < r.xMax; x += 6) Quad(vh, x, y - 0.75f, Mathf.Min(x + 3, r.xMax), y + 0.75f, markColor);
        }

        static void Quad(VertexHelper vh, float x0, float y0, float x1, float y1, Color32 color)
        {
            int first = vh.currentVertCount;
            vh.AddVert(new Vector3(x0, y0), color, Vector2.zero);
            vh.AddVert(new Vector3(x0, y1), color, Vector2.zero);
            vh.AddVert(new Vector3(x1, y1), color, Vector2.zero);
            vh.AddVert(new Vector3(x1, y0), color, Vector2.zero);
            vh.AddTriangle(first, first + 1, first + 2);
            vh.AddTriangle(first + 2, first + 3, first);
        }
    }
}
