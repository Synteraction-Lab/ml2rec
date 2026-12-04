using UnityEngine;
using UnityEngine.EventSystems;
using UnityEngine.InputSystem;
using UnityEngine.UI;

namespace Ml2Rec.Samples
{
    /// <summary>
    /// Points at a world-space panel with the controller's ray and presses its buttons with the trigger. A
    /// TrackedPoseDriver on the same object moves it with the controller. The buttons get the pointer events a mouse
    /// gives them, so the panel needs no EventSystem input module.
    /// </summary>
    public sealed class ControllerPointer : MonoBehaviour
    {
        [SerializeField] RectTransform panel;
        [Tooltip("Shows where the ray meets the panel; a child of the panel.")]
        [SerializeField] RectTransform dot;
        [SerializeField] LineRenderer ray;
        [Tooltip("Presses the button pointed at.")]
        [SerializeField] InputActionProperty press = ButtonAction("Press", "<MagicLeapController>/trigger");
        [Tooltip("On while the controller is tracked.")]
        [SerializeField] InputActionProperty tracked = ButtonAction("Tracked", "<MagicLeapController>/isTracked");
        [SerializeField] float rayLength = 2;

        Selectable[] buttons;
        Selectable hovered, pressed;
        PointerEventData pointer;

        /// <summary>True while the tracked controller's ray is on the panel.</summary>
        public bool Pointing { get; private set; }

        void OnEnable()
        {
            press.action.Enable();
            tracked.action.Enable();
        }

        void OnDisable()
        {
            press.action.Disable();
            tracked.action.Disable();
        }

        void Start()
        {
            buttons = panel.GetComponentsInChildren<Selectable>(true);
            pointer = new PointerEventData(EventSystem.current) { button = PointerEventData.InputButton.Left };
        }

        void Update()
        {
            if (buttons == null) return;
            bool shown = tracked.action.IsPressed();
            var aim = new Ray(transform.position, transform.forward);
            bool onPanel = PanelHit.TryHit(aim, panel.worldToLocalMatrix, panel.rect, out Vector2 local, out float distance) && shown;
            Pointing = onPanel;
            ray.enabled = shown;
            ray.SetPosition(0, aim.origin);
            ray.SetPosition(1, aim.GetPoint(onPanel ? distance : rayLength));
            dot.gameObject.SetActive(onPanel);
            dot.localPosition = local;

            Hover(onPanel ? ButtonAt(aim) : null);
            if (press.action.WasPressedThisFrame() && hovered != null)
            {
                pressed = hovered;
                ExecuteEvents.Execute(pressed.gameObject, pointer, ExecuteEvents.pointerDownHandler);
            }
            if (press.action.WasReleasedThisFrame() && pressed != null)
            {
                ExecuteEvents.Execute(pressed.gameObject, pointer, ExecuteEvents.pointerUpHandler);
                if (pressed == hovered) ExecuteEvents.Execute(pressed.gameObject, pointer, ExecuteEvents.pointerClickHandler);
                pressed = null;
            }
        }

        Selectable ButtonAt(Ray aim)
        {
            foreach (Selectable button in buttons)
            {
                var rect = (RectTransform)button.transform;
                if (button.isActiveAndEnabled && PanelHit.TryHit(aim, rect.worldToLocalMatrix, rect.rect, out _, out _)) return button;
            }
            return null;
        }

        void Hover(Selectable button)
        {
            if (button == hovered) return;
            if (hovered != null) ExecuteEvents.Execute(hovered.gameObject, pointer, ExecuteEvents.pointerExitHandler);
            hovered = button;
            if (hovered != null) ExecuteEvents.Execute(hovered.gameObject, pointer, ExecuteEvents.pointerEnterHandler);
        }

        static InputActionProperty ButtonAction(string name, string binding) => new InputActionProperty(new InputAction(name, InputActionType.Button, binding));
    }
}
