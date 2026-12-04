using System;
using System.Collections;
using UnityEngine;
using UnityEngine.InputSystem;

namespace Ml2Rec.Samples
{
    /// <summary>
    /// Places the recorder's panel: in front of the wearer, its top edge a little above the eyes, at the start and with the
    /// controller's menu button; or pinned to a place in the wearer's view, as the chip is while recording. Says when the
    /// open panel has been out of view for a few seconds.
    /// </summary>
    public sealed class PanelPlace : MonoBehaviour
    {
        [SerializeField] Transform head;
        [Tooltip("Brings the panel in front of the wearer.")]
        [SerializeField] InputActionProperty recenter = new InputActionProperty(new InputAction("Recenter", InputActionType.Button, "<MagicLeapController>/menu"));
        [Tooltip("On while the controller is tracked, and its menu button can bring the panel in front.")]
        [SerializeField] InputActionProperty controllerTracked = new InputActionProperty(new InputAction("Controller Tracked", InputActionType.Button, "<MagicLeapController>/isTracked"));
        [Tooltip("The open panel has left the view once it has been out of view for this many seconds.")]
        [SerializeField] float leftViewAfterS = 3;
        [Tooltip("How far the panel's middle may be from the middle of the view, in degrees, and still count as in view.")]
        [SerializeField] float viewDegrees = 35;
        [SerializeField] float distance = 1.1f;
        [Tooltip("How far above the eyes the panel's top edge is, in metres.")]
        [SerializeField] float topAboveEyes = 0.08f;
        [Tooltip("Where the panel's top left corner is while pinned, in metres, in the head's space.")]
        [SerializeField] Vector3 pinnedPlace = new Vector3(-0.28f, 0.32f, 1.1f);

        Transform room;
        double seen;

        /// <summary>The panel was brought in front of the wearer: at the start, with the menu button, and by Recenter.</summary>
        public event Action Recentered;

        /// <summary>The open panel has been out of view for a few seconds; raised again every few seconds while it stays out.</summary>
        public event Action LeftView;

        public bool Pinned => transform.parent == head;

        /// <summary>True from LeftView until the panel is in view again or brought in front.</summary>
        public bool OutOfView { get; private set; }

        /// <summary>True once the wearer has pressed the controller's menu button.</summary>
        public bool MenuUsed { get; private set; }

        public bool ControllerTracked => controllerTracked.action.IsPressed();

        void Awake()
        {
            room = transform.parent;
            seen = Time.realtimeSinceStartupAsDouble;
        }

        void OnEnable()
        {
            recenter.action.Enable();
            controllerTracked.action.Enable();
        }

        void OnDisable()
        {
            recenter.action.Disable();
            controllerTracked.action.Disable();
        }

        IEnumerator Start()
        {
            // The head pose is not known on the first frames.
            yield return new WaitForSeconds(0.5f);
            Recenter();
        }

        void Update()
        {
            if (recenter.action.WasPressedThisFrame())
            {
                MenuUsed = true;
                Recenter();
            }
            double now = Time.realtimeSinceStartupAsDouble;
            var rect = (RectTransform)transform;
            if (Pinned || InView(head.position, head.forward, rect.TransformPoint(rect.rect.center), viewDegrees))
            {
                seen = now;
                OutOfView = false;
            }
            else if (now - seen > leftViewAfterS)
            {
                seen = now;
                OutOfView = true;
                LeftView?.Invoke();
            }
        }

        /// <summary>Whether a point is within degrees of the middle of the view of a head at a position looking along forward.</summary>
        public static bool InView(Vector3 headPosition, Vector3 headForward, Vector3 point, float degrees) =>
            Vector3.Angle(headForward, point - headPosition) <= degrees;

        /// <summary>Where the panel goes in front of a head at a position looking along forward.</summary>
        public static Pose InFront(Vector3 headPosition, Vector3 headForward, float distance, float topAboveEyes)
        {
            // Looking straight up or down leaves no level direction; the panel then goes along the room's forward axis.
            Vector3 ahead = Vector3.ProjectOnPlane(headForward, Vector3.up);
            ahead = ahead.sqrMagnitude > 1e-4f ? ahead.normalized : Vector3.forward;
            return new Pose(headPosition + ahead * distance + Vector3.up * topAboveEyes, Quaternion.LookRotation(ahead));
        }

        /// <summary>Brings the panel in front of the wearer, as the menu button does.</summary>
        public void Recenter()
        {
            Pin(false);
            Pose pose = InFront(head.position, head.forward, distance, topAboveEyes);
            transform.SetPositionAndRotation(pose.position, pose.rotation);
            seen = Time.realtimeSinceStartupAsDouble;
            OutOfView = false;
            Recentered?.Invoke();
        }

        /// <summary>
        /// Pinned, the panel is a child of the head, so that it moves with the head as rendered, as if drawn on the
        /// display. Unpinned, it stays where it is in the room, upright.
        /// </summary>
        public void Pin(bool on)
        {
            if (on == Pinned) return;
            // Pinned, the panel hangs from its top left corner, so that the chip grows to the right when it has problems to
            // show; in the room, from the middle of its top edge.
            ((RectTransform)transform).pivot = on ? new Vector2(0, 1) : new Vector2(0.5f, 1);
            if (on)
            {
                transform.SetParent(head, false);
                transform.SetLocalPositionAndRotation(pinnedPlace, Quaternion.LookRotation(pinnedPlace));
            }
            else
            {
                transform.SetParent(room, true);
                transform.rotation = Quaternion.LookRotation(transform.forward, Vector3.up);
            }
        }
    }
}
