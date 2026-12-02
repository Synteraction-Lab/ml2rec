using NUnit.Framework;
using UnityEngine;

namespace Ml2Rec.Samples.Tests
{
    public class PanelHitTests
    {
        static readonly Rect Square = new Rect(-1, -1, 2, 2);

        [Test]
        public void ARayFromTheFrontHitsThePanel()
        {
            Assert.IsTrue(PanelHit.TryHit(new Ray(new Vector3(0.5f, -0.25f, -2), Vector3.forward), Matrix4x4.identity, Square, out Vector2 local, out float distance));
            Assert.AreEqual(new Vector2(0.5f, -0.25f), local);
            Assert.AreEqual(2, distance, 1e-6);
        }

        [Test]
        public void ARayFromBehindParallelOrAwayMisses()
        {
            Assert.IsFalse(PanelHit.TryHit(new Ray(new Vector3(0, 0, 2), Vector3.back), Matrix4x4.identity, Square, out _, out _), "from behind");
            Assert.IsFalse(PanelHit.TryHit(new Ray(new Vector3(0, 0, -2), Vector3.right), Matrix4x4.identity, Square, out _, out _), "parallel");
            Assert.IsFalse(PanelHit.TryHit(new Ray(new Vector3(0, 0, -2), Vector3.back), Matrix4x4.identity, Square, out _, out _), "away");
        }

        [Test]
        public void ARayBesideTheRectangleMissesButSaysWhere()
        {
            Assert.IsFalse(PanelHit.TryHit(new Ray(new Vector3(3, 0, -1), Vector3.forward), Matrix4x4.identity, Square, out Vector2 local, out _));
            Assert.AreEqual(new Vector2(3, 0), local);
        }

        [Test]
        public void AScaledTurnedPanelGivesCanvasUnitsAndMetres()
        {
            // A canvas of millimetres, a metre to the right, turned to face the origin.
            Quaternion facing = Quaternion.LookRotation(Vector3.right);
            Matrix4x4 worldToLocal = Matrix4x4.TRS(new Vector3(1, 0, 0), facing, Vector3.one * 0.001f).inverse;
            var canvas = new Rect(-450, -310, 900, 620);
            Vector3 target = new Vector3(1, 0.1f, 0) + facing * new Vector3(0.2f, 0, 0);
            Assert.IsTrue(PanelHit.TryHit(new Ray(Vector3.zero, target), worldToLocal, canvas, out Vector2 local, out float distance));
            Assert.AreEqual(200, local.x, 1e-2);
            Assert.AreEqual(100, local.y, 1e-2);
            Assert.AreEqual(target.magnitude, distance, 1e-5);
        }

        [Test]
        public void AButtonsRectTransformIsHitWhereItIsDrawn()
        {
            var canvas = new GameObject("Canvas", typeof(RectTransform));
            var button = new GameObject("Button", typeof(RectTransform));
            try
            {
                var panel = (RectTransform)canvas.transform;
                panel.sizeDelta = new Vector2(900, 620);
                panel.localScale = Vector3.one * 0.001f;
                panel.position = new Vector3(0, 0, 1);
                // 128 by 60, its top left corner 24 right of and 432 below the panel's top left corner.
                var rect = (RectTransform)button.transform;
                rect.SetParent(panel, false);
                rect.anchorMin = rect.anchorMax = rect.pivot = new Vector2(0, 1);
                rect.anchoredPosition = new Vector2(24, -432);
                rect.sizeDelta = new Vector2(128, 60);
                // The button's centre: x = -450 + 24 + 64, y = 310 - 432 - 30 in the panel's units.
                Vector3 centre = panel.TransformPoint(new Vector3(-362, -152, 0));
                Ray aim = new Ray(Vector3.zero, centre);
                Assert.IsTrue(PanelHit.TryHit(aim, rect.worldToLocalMatrix, rect.rect, out Vector2 local, out _));
                Assert.AreEqual(64, local.x, 1e-2);
                Assert.AreEqual(-30, local.y, 1e-2);
                Vector3 beside = panel.TransformPoint(new Vector3(-362 + 70, -152, 0));
                Assert.IsFalse(PanelHit.TryHit(new Ray(Vector3.zero, beside), rect.worldToLocalMatrix, rect.rect, out _, out _));
            }
            finally
            {
                Object.DestroyImmediate(button);
                Object.DestroyImmediate(canvas);
            }
        }
    }
}
