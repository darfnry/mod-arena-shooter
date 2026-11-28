using UnityEngine;

namespace ModArena.Player
{
    /// <summary>
    /// Smooth 3D over-the-shoulder third-person camera with ADS zoom, V shoulder-swap,
    /// wall collision spherecast, recoil kick/recovery, sprint FOV boost, and live settings.
    /// </summary>
    public class ThirdPersonCamera : MonoBehaviour
    {
        public Transform FollowTarget;
        public Vector3 PivotOffset = new Vector3(0f, 1.55f, 0f);
        public float ShoulderOffset = 0.68f;
        public float DefaultDistance = 3.8f;
        public float AdsDistance = 2.05f;
        public float DefaultFov = 68f;
        public float AdsFovMultiplier = 0.78f;
        public float SprintFovBonus = 7f;
        public float MouseSensitivity = 2.2f;
        public float AdsSensitivityMultiplier = 0.68f;
        public bool InvertY = false;
        public float MinPitch = -68f;
        public float MaxPitch = 78f;
        public LayerMask CollisionMask = ~0;

        public bool IsAiming { get; private set; }
        public bool IsRightShoulder => _shoulderSide > 0f;
        public float Yaw { get; private set; }
        public float Pitch { get; private set; }
        public Vector3 AimWorldPoint { get; private set; }

        private Camera _cam;
        private float _shoulderSide = 1f;
        private float _currentShoulderSide = 1f;
        private float _currentDistance;
        private Vector2 _recoilAngles;
        private Vector2 _recoilVelocity;
        private float _customAdsZoom = 1f;

        public static bool CursorUnlockedForMenu = false;

        private void Awake()
        {
            _cam = GetComponent<Camera>();
            if (_cam == null) _cam = gameObject.AddComponent<Camera>();
            _currentDistance = DefaultDistance;
            LockCursor(true);
        }

        public static void LockCursor(bool locked)
        {
            CursorUnlockedForMenu = !locked;
            Cursor.lockState = locked ? CursorLockMode.Locked : CursorLockMode.None;
            Cursor.visible = !locked;
        }

        public void SetInitialYaw(float yaw)
        {
            Yaw = yaw;
            Pitch = 8f;
        }

        public void SetShoulderRight(bool right)
        {
            _shoulderSide = right ? 1f : -1f;
        }

        public void SetWeaponAdsZoom(float zoomFactor)
        {
            _customAdsZoom = Mathf.Clamp(zoomFactor, 0.35f, 1.0f);
        }

        public void AddRecoil(float verticalKick, float horizontalKick)
        {
            _recoilVelocity.y += verticalKick;
            _recoilVelocity.x += horizontalKick;
        }

        private void LateUpdate()
        {
            if (FollowTarget == null) return;

            float dt = Time.unscaledDeltaTime;

            if (!CursorUnlockedForMenu)
            {
                if (Input.GetKeyDown(KeyCode.V))
                {
                    _shoulderSide = -_shoulderSide;
                }

                IsAiming = Input.GetMouseButton(1);

                float sens = IsAiming ? MouseSensitivity * AdsSensitivityMultiplier : MouseSensitivity;
                float mx = Input.GetAxisRaw("Mouse X") * sens;
                float my = Input.GetAxisRaw("Mouse Y") * sens * (InvertY ? -1f : 1f);

                Yaw += mx;
                Pitch = Mathf.Clamp(Pitch - my, MinPitch, MaxPitch);
            }
            else
            {
                IsAiming = false;
            }

            // Smooth recoil spring
            _recoilAngles += _recoilVelocity * (dt * 14f);
            _recoilVelocity = Vector2.Lerp(_recoilVelocity, Vector2.zero, dt * 18f);
            _recoilAngles = Vector2.Lerp(_recoilAngles, Vector2.zero, dt * 10f);

            float finalYaw = Yaw + _recoilAngles.x;
            float finalPitch = Mathf.Clamp(Pitch - _recoilAngles.y, MinPitch, MaxPitch);

            _currentShoulderSide = Mathf.Lerp(_currentShoulderSide, _shoulderSide, dt * 12f);

            Quaternion rot = Quaternion.Euler(finalPitch, finalYaw, 0f);
            Vector3 pivot = FollowTarget.position + PivotOffset;
            float shoulderDist = (IsAiming ? ShoulderOffset * 0.82f : ShoulderOffset) * _currentShoulderSide;
            Vector3 shoulderPivot = pivot + (rot * Vector3.right) * shoulderDist;

            float desiredDist = IsAiming ? AdsDistance : DefaultDistance;
            _currentDistance = Mathf.Lerp(_currentDistance, desiredDist, dt * 14f);

            Vector3 backDir = rot * Vector3.back;
            float actualDist = _currentDistance;

            if (Physics.SphereCast(pivot, 0.22f, (shoulderPivot + backDir * _currentDistance - pivot).normalized,
                out RaycastHit camHit, _currentDistance + 0.45f, CollisionMask, QueryTriggerInteraction.Ignore))
            {
                if (!camHit.transform.IsChildOf(FollowTarget))
                {
                    actualDist = Mathf.Max(0.55f, camHit.distance - 0.35f);
                }
            }

            transform.position = Vector3.Lerp(pivot, shoulderPivot, actualDist / Mathf.Max(0.6f, _currentDistance)) + backDir * actualDist;
            transform.rotation = rot;

            // Dynamic FOV
            bool sprinting = Input.GetKey(KeyCode.LeftShift) && !IsAiming && Input.GetAxisRaw("Vertical") > 0.2f;
            float targetFov = IsAiming
                ? DefaultFov * AdsFovMultiplier * _customAdsZoom
                : (DefaultFov + (sprinting ? SprintFovBonus : 0f));
            _cam.fieldOfView = Mathf.Lerp(_cam.fieldOfView, targetFov, dt * 12f);

            // Compute exact center-screen aim point in 3D world
            Ray centerRay = _cam.ViewportPointToRay(new Vector3(0.5f, 0.5f, 0f));
            AimWorldPoint = centerRay.GetPoint(140f);
            RaycastHit[] hits = Physics.RaycastAll(centerRay, 180f, CollisionMask, QueryTriggerInteraction.Ignore);
            float closest = float.MaxValue;
            for (int i = 0; i < hits.Length; i++)
            {
                if (hits[i].transform.IsChildOf(FollowTarget)) continue;
                if (hits[i].distance < 1.2f) continue;
                if (hits[i].distance < closest)
                {
                    closest = hits[i].distance;
                    AimWorldPoint = hits[i].point;
                }
            }
        }
    }
}
