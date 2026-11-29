//! Game snapshot data — port of the structs in the C++ `MonoHelper.h`.
//! These are plain, engine-agnostic data holders the mono reader (Stage 1) fills
//! and the ESP / menu / aim code consumes. No FFI here.

use std::sync::Arc;

use crate::math::{Quat, Vec3};

/// Body-part index into [`BodySkeleton::parts`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum BodyPart {
    Head = 0,
    Torso = 1,
    LeftArm = 2,
    RightArm = 3,
    LeftLeg = 4,
    RightLeg = 5,
}
pub const PART_COUNT: usize = 6;

#[derive(Clone, Copy, Debug, Default)]
pub struct BodyPartBox {
    pub center: Vec3,
    pub half_extents: Vec3,
    pub rotation: Quat,
    pub top_joint: Vec3,
    pub bottom_joint: Vec3,
}

/// Articulated hitbox + joints, from the `BuildHumanoidTargetMesh` hierarchy.
#[derive(Clone, Debug, Default)]
pub struct BodySkeleton {
    pub has_body_parts: bool,
    pub parts: [BodyPartBox; PART_COUNT],
    pub head_center: Vec3,
    pub eye_visor_pos: Vec3,
    pub neck_pos: Vec3,
    pub chest_core_pos: Vec3,
    pub pelvis_pos: Vec3,
    pub left_shoulder: Vec3,
    pub left_elbow: Vec3,
    pub left_hand: Vec3,
    pub right_shoulder: Vec3,
    pub right_elbow: Vec3,
    pub right_hand: Vec3,
    pub muzzle_pos: Vec3,
    pub left_hip: Vec3,
    pub left_knee: Vec3,
    pub left_foot: Vec3,
    pub right_hip: Vec3,
    pub right_knee: Vec3,
    pub right_foot: Vec3,
}

#[derive(Clone, Debug)]
pub struct EntityData {
    /// Native address of the managed entity (for cache keying / debugging).
    pub address: usize,
    pub name: Arc<str>,
    pub is_player: bool,
    pub is_training_dummy: bool,
    pub is_hazard_prop: bool,
    pub is_dead: bool,
    pub health: f32,
    pub max_health: f32,
    pub shield: f32,
    pub max_shield: f32,
    pub foot_pos: Vec3,
    pub head_pos: Vec3,
    pub skeleton: BodySkeleton,
    /// Distance from the local player, metres.
    pub distance: f32,
}

impl Default for EntityData {
    fn default() -> Self {
        EntityData {
            address: 0,
            name: Arc::from(""),
            is_player: false,
            is_training_dummy: false,
            is_hazard_prop: false,
            is_dead: false,
            health: 0.0,
            max_health: 0.0,
            shield: 0.0,
            max_shield: 0.0,
            foot_pos: Vec3::ZERO,
            head_pos: Vec3::ZERO,
            skeleton: BodySkeleton::default(),
            distance: 0.0,
        }
    }
}

#[derive(Clone, Debug)]
pub struct CameraData {
    pub valid: bool,
    pub position: Vec3,
    pub yaw: f32,
    pub pitch: f32,
    pub fov: f32,
    pub aspect: f32,
    /// Column-major 4x4 view-projection matrix (`nativeCam + 0x0F8`).
    pub view_proj: [f32; 16],
}

impl Default for CameraData {
    fn default() -> Self {
        CameraData {
            valid: false,
            position: Vec3::ZERO,
            yaw: 0.0,
            pitch: 0.0,
            fov: 68.0,
            aspect: 16.0 / 9.0,
            view_proj: [0.0; 16],
        }
    }
}

/// One frame of resolved game state. The mono reader produces this; everything
/// else reads it.
#[derive(Clone, Debug, Default)]
pub struct Snapshot {
    pub camera: CameraData,
    pub player_pos: Vec3,
    pub entities: Vec<EntityData>,
}
