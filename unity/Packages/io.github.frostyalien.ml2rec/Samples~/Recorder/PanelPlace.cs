using System;
using System.Collections;
using UnityEngine;
using UnityEngine.InputSystem;

namespace Ml2Rec.Samples
{
    /// <summary>
    /// Places the recorder's panel: in front of the wearer, its top edge a little above the eyes, at the start and with
    /// the controller's menu button; or pinned to a place in the wearer's view, as the chip is while recording.
    /// </summary>
    public sealed class PanelPlace : MonoBehaviour
    {
        [SerializeField] Transform head;
        [Tooltip("Brings the panel in front of the wearer.")]
        [SerializeField] InputActionProperty recenter = new InputActionProperty(new InputAction("Recenter", InputActionType.Button, "<MagicLeapController>/menu"));
        [SerializeField] float distance = 1.1f;
        [Tooltip("How far above the eyes the panel's top edge is, in metres. The panel's pivot is its top edge.")]
        [SerializeField] float topAboveEyes = 0.08f;
        [Tooltip("Where the panel's top edge is while pinned, in metres, in the head's space.")]
        [SerializeField] Vector3 pinnedPlace = new Vector3(-0.17f, 0.32f, 1.1f);

        Transform room;

        /// <summary>The panel was brought in front of the wearer: at the start, with the menu button, and by Recenter.</summary>
        public event Action Recentered;

        public bool Pinned => transform.parent == head;

        void Awake() => room = transform.parent;

        void OnEnable() => recenter.action.Enable();

        void OnDisable() => recenter.action.Disable();

        IEnumerator Start()
        {
            // The head pose is not known on the first frames.
            yield return new WaitForSeconds(0.5f);
            Recenter();
        }

        void Update()
        {
            if (recenter.action.WasPressedThisFrame()) Recenter();
        }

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
            Recentered?.Invoke();
        }

        /// <summary>
        /// Pinned, the panel is a child of the head, so that it moves with the head as rendered, as if drawn on the
        /// display. Unpinned, it stays where it is in the room, upright.
        /// </summary>
        public void Pin(bool on)
        {
            if (on == Pinned) return;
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
