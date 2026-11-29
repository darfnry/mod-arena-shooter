//! Pure math — a direct port of the C++ `MathUtils.h`. No FFI, no game access,
//! so this is safe to compile and unit-test in isolation.

use std::ops::{Add, Mul, Sub};

#[derive(Clone, Copy, Debug, Default, PartialEq)]
#[repr(C)]
pub struct Vec2 {
    pub x: f32,
    pub y: f32,
}

#[derive(Clone, Copy, Debug, Default, PartialEq)]
#[repr(C)]
pub struct Vec3 {
    pub x: f32,
    pub y: f32,
    pub z: f32,
}

impl Vec3 {
    pub const ZERO: Vec3 = Vec3 { x: 0.0, y: 0.0, z: 0.0 };

    #[inline]
    pub fn is_finite(self) -> bool {
        self.x.is_finite() && self.y.is_finite() && self.z.is_finite()
    }

    #[inline]
    pub fn distance(self, o: Vec3) -> f32 {
        let d = self - o;
        (d.x * d.x + d.y * d.y + d.z * d.z).sqrt()
    }
}

impl Add for Vec3 {
    type Output = Vec3;
    #[inline]
    fn add(self, o: Vec3) -> Vec3 {
        Vec3 { x: self.x + o.x, y: self.y + o.y, z: self.z + o.z }
    }
}
impl Sub for Vec3 {
    type Output = Vec3;
    #[inline]
    fn sub(self, o: Vec3) -> Vec3 {
        Vec3 { x: self.x - o.x, y: self.y - o.y, z: self.z - o.z }
    }
}
impl Mul<f32> for Vec3 {
    type Output = Vec3;
    #[inline]
    fn mul(self, s: f32) -> Vec3 {
        Vec3 { x: self.x * s, y: self.y * s, z: self.z * s }
    }
}

#[derive(Clone, Copy, Debug, PartialEq)]
#[repr(C)]
pub struct Quat {
    pub x: f32,
    pub y: f32,
    pub z: f32,
    pub w: f32,
}

impl Default for Quat {
    #[inline]
    fn default() -> Self {
        Quat { x: 0.0, y: 0.0, z: 0.0, w: 1.0 }
    }
}

impl Quat {
    pub const IDENTITY: Quat = Quat { x: 0.0, y: 0.0, z: 0.0, w: 1.0 };

    /// Hamilton product `self * b`.
    #[inline]
    pub fn mul(self, b: Quat) -> Quat {
        let a = self;
        Quat {
            x: a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            y: a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            z: a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            w: a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        }
    }

    /// Rotate vector `v` by this quaternion.
    #[inline]
    pub fn rotate(self, v: Vec3) -> Vec3 {
        let q = self;
        let tx = 2.0 * (q.y * v.z - q.z * v.y);
        let ty = 2.0 * (q.z * v.x - q.x * v.z);
        let tz = 2.0 * (q.x * v.y - q.y * v.x);

        let cx = q.y * tz - q.z * ty;
        let cy = q.z * tx - q.x * tz;
        let cz = q.x * ty - q.y * tx;

        Vec3 {
            x: v.x + q.w * tx + cx,
            y: v.y + q.w * ty + cy,
            z: v.z + q.w * tz + cz,
        }
    }
}

/// Unity 6 `TransformHierarchy` 48-byte TRS layout. Used when reading native
/// transforms via the mono reader (Stage 2).
#[derive(Clone, Copy, Debug, Default)]
#[repr(C)]
pub struct Trs {
    pub pos: Vec3,
    pub _pad0: f32,
    pub rot: Quat,
    pub scale: Vec3,
    pub _pad1: f32,
}
const _: () = assert!(core::mem::size_of::<Trs>() == 48, "Unity TRS must be 48 bytes");

/// Projects a world coordinate into 2D screen pixels using Unity's column-major
/// 4x4 view-projection matrix (`nativeCam + 0x0F8`). Returns `(screen, clip_w)`,
/// or `None` if behind the camera or non-finite.
#[inline]
pub fn world_to_screen(world: Vec3, vp: &[f32; 16], screen_w: f32, screen_h: f32) -> Option<(Vec2, f32)> {
    let clip_x = world.x * vp[0] + world.y * vp[4] + world.z * vp[8] + vp[12];
    let clip_y = world.x * vp[1] + world.y * vp[5] + world.z * vp[9] + vp[13];
    let clip_w = world.x * vp[3] + world.y * vp[7] + world.z * vp[11] + vp[15];

    if !clip_x.is_finite() || !clip_y.is_finite() || !clip_w.is_finite() {
        return None;
    }
    if clip_w <= 0.1 {
        return None;
    }

    let inv_w = 1.0 / clip_w;
    let ndc_x = clip_x * inv_w;
    let ndc_y = clip_y * inv_w;

    let screen = Vec2 {
        x: (ndc_x + 1.0) * 0.5 * screen_w,
        y: (1.0 - ndc_y) * 0.5 * screen_h,
    };
    Some((screen, clip_w))
}
