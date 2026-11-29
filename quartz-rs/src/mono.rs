//! Mono/Unity reader — a faithful, offset-for-offset port of the C++
//! `MonoHelper.cpp`, with external `ReadProcessMemory` replaced by the guarded
//! in-process reads in [`crate::mem`]. The offsets are already verified against
//! this exact build (Unity 6000.6.11f1, `mono-2.0-bdwgc.dll` MonoBleedingEdge),
//! so we reproduce the known-good walk rather than re-deriving it.
//!
//! Much of this walks *native* UnityPlayer structures (transform hierarchy,
//! `Unity::Camera` view-proj at `+0xF8`) that no managed `mono_*` API exposes, so
//! calling mono exports would only replace the class/static-field lookup — a
//! possible later cleanup, noted but not done, to keep behaviour identical first.

use std::collections::HashMap;
use std::f32::consts::PI;
use std::sync::Arc;

use crate::game::{BodyPart, BodyPartBox, BodySkeleton, CameraData, EntityData, Snapshot};
use crate::math::{Trs, Vec3};
use crate::mem;

/// Verified RVAs/offsets (see `MonoHelper.cpp` `namespace offsets`).
mod off {
    // mono-2.0-bdwgc.dll RVAs
    pub const MONO_ROOT_DOMAIN_RVA: usize = 0x740FA0;
    pub const MONO_ASSEMBLIES_RVA: usize = 0x740FB0;
    // Mono internal structs
    pub const DOMAIN_ID: usize = 0x94;
    pub const ASSEMBLY_IMAGE: usize = 0x60;
    pub const IMAGE_NAME: usize = 0x30;
    pub const IMAGE_CLASS_BUCKETS: usize = 0x4E8;
    pub const IMAGE_CLASS_TABLE: usize = 0x4F0;
    pub const CLASS_NAME: usize = 0x48;
    pub const CLASS_VTABLE_SIZE: usize = 0x5C;
    pub const CLASS_RUNTIME_INFO: usize = 0xD0;
    pub const CLASS_NEXT_CACHE: usize = 0x108;
    pub const VTABLE_STATIC_PTR_OFF: usize = 0x48;
    // Managed List<T> + System.Array
    pub const LIST_ITEMS: usize = 0x10;
    pub const LIST_SIZE: usize = 0x18;
    pub const ARRAY_FIRST_ELEM: usize = 0x20;
    // ModArena.Core.HealthComponent
    pub const HC_CACHED_PTR: usize = 0x10;
    pub const HC_ENTITY_NAME: usize = 0x20;
    pub const HC_HEAD_TRANSFORM: usize = 0x28;
    pub const HC_DYNAMIC_BLOCK_START: usize = 0x58;
    // ModArena.Player.ThirdPersonMotor
    pub const MOTOR_CAMERA_RIG: usize = 0x28;
    // ModArena.Player.ThirdPersonCamera
    pub const TPCAM_UNITY_CAM: usize = 0x28;
    pub const TPCAM_DEFAULT_FOV: usize = 0x48;
    pub const TPCAM_YAW: usize = 0x70;
    pub const TPCAM_PITCH: usize = 0x74;
    // Native Unity 6 structs (UnityPlayer.dll)
    pub const COMP_GC_HANDLE: usize = 0x20;
    pub const COMP_GAMEOBJECT: usize = 0x28;
    pub const GO_COMPONENTS_ARR: usize = 0x28;
    pub const GO_COMPONENTS_COUNT: usize = 0x38;
    pub const TR_HIERARCHY: usize = 0x30;
    pub const TR_INDEX: usize = 0x38;
    pub const HIER_TRS_ARR: usize = 0x18;
    pub const HIER_PARENT_ARR: usize = 0x20;
    // Native Unity::Camera
    pub const NATIVE_CAM_PROJ_M11: usize = 0x0CC;
    pub const NATIVE_CAM_VIEW_PROJ: usize = 0x0F8;
    pub const NATIVE_CAM_WORLD_POS: usize = 0x454;
    pub const NATIVE_CAM_ASPECT: usize = 0x4F0;
}

/// Parsed HealthComponent dynamic block (37 bytes at `hc + 0x58`).
struct Dyn {
    is_player: u8,
    is_training_dummy: u8,
    max_health: f32,
    current_health: f32,
    max_shield: f32,
    current_shield: f32,
    is_dead: u8,
}

impl Dyn {
    fn parse(b: &[u8; 0x25]) -> Dyn {
        let f = |i: usize| f32::from_le_bytes([b[i], b[i + 1], b[i + 2], b[i + 3]]);
        Dyn {
            is_player: b[0x00],
            is_training_dummy: b[0x01],
            max_health: f(0x04),
            current_health: f(0x08),
            max_shield: f(0x0C),
            current_shield: f(0x10),
            is_dead: b[0x24],
        }
    }
}

struct CachedMeta {
    name: Arc<str>,
    native_hc: usize,
    root_tr: usize,
    native_head_tr: usize,
    is_player: u8,
    is_training_dummy: u8,
    refresh_ticks: u8,
}

#[derive(Default)]
pub struct MonoReader {
    initialized: bool,
    mono_base: usize,
    root_domain: usize,
    domain_id: i32,
    csharp_image: usize,
    hc_class: usize,
    hc_static_data: usize,
    tp_motor_class: usize,
    cached_native_cam: usize,
    cached_tp_cam_managed: usize,
    entity_cache: HashMap<usize, CachedMeta>,
    ptr_bytes: Vec<u8>,
}

impl MonoReader {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn is_initialized(&self) -> bool {
        self.initialized
    }

    pub fn reset(&mut self) {
        *self = Self::default();
    }

    /// Resolve the Mono root domain, Assembly-CSharp image and HealthComponent
    /// statics. Returns false (and can be retried next frame) until the game has
    /// loaded far enough.
    pub fn initialize(&mut self) -> bool {
        self.reset();
        let base = match mem::module_base("mono-2.0-bdwgc.dll") {
            Some(b) => b,
            None => return false,
        };
        self.mono_base = base;

        self.root_domain = mem::read_ptr(base + off::MONO_ROOT_DOMAIN_RVA);
        if self.root_domain == 0 {
            return false;
        }
        self.domain_id = mem::read_or::<i32>(self.root_domain + off::DOMAIN_ID, 0);

        // Walk the GList of loaded assemblies for Assembly-CSharp.
        let mut node = mem::read_ptr(base + off::MONO_ASSEMBLIES_RVA);
        let mut guard = 0;
        while node != 0 && guard < 512 {
            let assembly = mem::read_ptr(node);
            let image = if assembly != 0 {
                mem::read_ptr(assembly + off::ASSEMBLY_IMAGE)
            } else {
                0
            };
            if image != 0 {
                let name = mem::read_cstr(mem::read_ptr(image + off::IMAGE_NAME), 64);
                if name == "Assembly-CSharp" {
                    self.csharp_image = image;
                    break;
                }
            }
            node = mem::read_ptr(node + 8);
            guard += 1;
        }
        if self.csharp_image == 0 {
            return false;
        }

        self.hc_class = Self::find_class_in_image(self.csharp_image, "HealthComponent");
        self.tp_motor_class = Self::find_class_in_image(self.csharp_image, "ThirdPersonMotor");
        if self.hc_class == 0 {
            return false;
        }

        self.hc_static_data = self.get_static_field_data(self.hc_class);
        if self.hc_static_data == 0 {
            return false;
        }

        self.initialized = true;
        true
    }

    fn find_class_in_image(image: usize, target: &str) -> usize {
        if image == 0 {
            return 0;
        }
        let num_buckets = match mem::read::<i32>(image + off::IMAGE_CLASS_BUCKETS) {
            Some(n) if n > 0 && n <= 4096 => n as usize,
            _ => return 0,
        };
        let table_ptr = mem::read_ptr(image + off::IMAGE_CLASS_TABLE);
        if table_ptr == 0 {
            return 0;
        }
        let mut bytes = vec![0u8; num_buckets * 8];
        if !mem::read_bytes(table_ptr, &mut bytes) {
            return 0;
        }
        for i in 0..num_buckets {
            let mut klass = usize::from_le_bytes(bytes[i * 8..i * 8 + 8].try_into().unwrap());
            let mut guard = 0;
            while klass != 0 && guard < 128 {
                let cn = mem::read_cstr(mem::read_ptr(klass + off::CLASS_NAME), 96);
                if cn == target {
                    return klass;
                }
                klass = mem::read_ptr(klass + off::CLASS_NEXT_CACHE);
                guard += 1;
            }
        }
        0
    }

    fn get_static_field_data(&self, klass: usize) -> usize {
        if klass == 0 {
            return 0;
        }
        let vtable_size = match mem::read::<i32>(klass + off::CLASS_VTABLE_SIZE) {
            Some(v) if (0..=4096).contains(&v) => v as usize,
            _ => return 0,
        };
        let runtime_info = mem::read_ptr(klass + off::CLASS_RUNTIME_INFO);
        if runtime_info == 0 {
            return 0;
        }
        let vtable = mem::read_ptr(runtime_info + 8 + self.domain_id as usize * 8);
        if vtable == 0 {
            return 0;
        }
        mem::read_ptr(vtable + off::VTABLE_STATIC_PTR_OFF + vtable_size * 8)
    }

    /// Walk the native TransformHierarchy parent chain to a world position.
    fn read_transform_pos(native_tr: usize) -> Option<Vec3> {
        if native_tr == 0 {
            return None;
        }
        let hierarchy = mem::read_ptr(native_tr + off::TR_HIERARCHY);
        if hierarchy == 0 {
            return None;
        }
        let index = mem::read::<i32>(native_tr + off::TR_INDEX)?;
        if !(0..=65535).contains(&index) {
            return None;
        }
        let trs_arr = mem::read_ptr(hierarchy + off::HIER_TRS_ARR);
        let parent_arr = mem::read_ptr(hierarchy + off::HIER_PARENT_ARR);
        if trs_arr == 0 || parent_arr == 0 {
            return None;
        }

        let self_trs: Trs = mem::read(trs_arr + index as usize * 48)?;
        let mut world = self_trs.pos;
        let mut parent = mem::read::<i32>(parent_arr + index as usize * 4)?;

        let mut step = 0;
        while parent >= 0 && step < 32 {
            if parent > 65535 {
                return None;
            }
            let p: Trs = mem::read(trs_arr + parent as usize * 48)?;
            world.x *= p.scale.x;
            world.y *= p.scale.y;
            world.z *= p.scale.z;
            world = p.rot.rotate(world) + p.pos;
            parent = mem::read::<i32>(parent_arr + parent as usize * 4)?;
            step += 1;
        }

        if !world.is_finite() {
            return None;
        }
        Some(world)
    }

    /// Extract all 6 body-part hitboxes + articulated joints from the
    /// BuildHumanoidTargetMesh hierarchy. Returns `(skeleton, foot, head)`.
    fn read_body_parts(native_head_tr: usize) -> Option<(BodySkeleton, Vec3, Vec3)> {
        if native_head_tr == 0 {
            return None;
        }
        let hierarchy = mem::read_ptr(native_head_tr + off::TR_HIERARCHY);
        if hierarchy == 0 {
            return None;
        }
        let head_idx = mem::read::<i32>(native_head_tr + off::TR_INDEX)?;
        if !(8..=65500).contains(&head_idx) {
            return None;
        }
        let trs_arr = mem::read_ptr(hierarchy + off::HIER_TRS_ARR);
        let parent_arr = mem::read_ptr(hierarchy + off::HIER_PARENT_ARR);
        if trs_arr == 0 || parent_arr == 0 {
            return None;
        }

        let vis_idx = head_idx - 8;
        let node_parents: [i32; 11] = mem::read_array(parent_arr + vis_idx as usize * 4)?;
        let local_nodes: [Trs; 11] = mem::read_array(trs_arr + vis_idx as usize * 48)?;

        // Verify the expected BuildHumanoidTargetMesh layout.
        if node_parents[2] != vis_idx || node_parents[8] != vis_idx || node_parents[9] != head_idx {
            return None;
        }

        let mut vis_pos = local_nodes[0].pos;
        let mut vis_rot = local_nodes[0].rot;
        let mut vis_scale = local_nodes[0].scale;

        let mut parent = node_parents[0];
        let mut step = 0;
        while parent >= 0 && step < 32 {
            if parent > 65535 {
                return None;
            }
            let p: Trs = mem::read(trs_arr + parent as usize * 48)?;
            vis_pos.x *= p.scale.x;
            vis_pos.y *= p.scale.y;
            vis_pos.z *= p.scale.z;
            vis_pos = p.rot.rotate(vis_pos) + p.pos;
            vis_rot = p.rot.mul(vis_rot);
            vis_scale.x *= p.scale.x;
            vis_scale.y *= p.scale.y;
            vis_scale.z *= p.scale.z;
            parent = mem::read::<i32>(parent_arr + parent as usize * 4)?;
            step += 1;
        }

        if !vis_pos.is_finite() {
            return None;
        }

        let to_world = |local: Vec3| -> Vec3 {
            let scaled = Vec3 {
                x: local.x * vis_scale.x,
                y: local.y * vis_scale.y,
                z: local.z * vis_scale.z,
            };
            vis_pos + vis_rot.rotate(scaled)
        };
        let make_part = |node: &Trs| -> BodyPartBox {
            let rotation = vis_rot.mul(node.rot);
            let half_extents = Vec3 {
                x: (node.scale.x * vis_scale.x).abs() * 0.5,
                y: (node.scale.y * vis_scale.y).abs() * 0.5,
                z: (node.scale.z * vis_scale.z).abs() * 0.5,
            };
            let center = to_world(node.pos);
            let up_half = rotation.rotate(Vec3 { x: 0.0, y: half_extents.y, z: 0.0 });
            BodyPartBox {
                center,
                half_extents,
                rotation,
                top_joint: center + up_half,
                bottom_joint: center - up_half,
            }
        };

        let mut skel = BodySkeleton::default();
        skel.parts[BodyPart::Torso as usize] = make_part(&local_nodes[2]);
        skel.parts[BodyPart::LeftLeg as usize] = make_part(&local_nodes[4]);
        skel.parts[BodyPart::RightLeg as usize] = make_part(&local_nodes[5]);
        skel.parts[BodyPart::LeftArm as usize] = make_part(&local_nodes[6]);
        skel.parts[BodyPart::RightArm as usize] = make_part(&local_nodes[7]);
        skel.parts[BodyPart::Head as usize] = make_part(&local_nodes[8]);

        let head_box = skel.parts[BodyPart::Head as usize];
        let torso_box = skel.parts[BodyPart::Torso as usize];
        let l_arm = skel.parts[BodyPart::LeftArm as usize];
        let r_arm = skel.parts[BodyPart::RightArm as usize];
        let l_leg = skel.parts[BodyPart::LeftLeg as usize];
        let r_leg = skel.parts[BodyPart::RightLeg as usize];

        skel.head_center = head_box.center;
        skel.eye_visor_pos = head_box.center
            + head_box.rotation.rotate(Vec3 {
                x: local_nodes[9].pos.x * head_box.half_extents.x * 2.0,
                y: local_nodes[9].pos.y * head_box.half_extents.y * 2.0,
                z: local_nodes[9].pos.z * head_box.half_extents.z * 2.0,
            });
        skel.neck_pos = torso_box.top_joint;
        skel.chest_core_pos = to_world(local_nodes[3].pos);
        skel.pelvis_pos = torso_box.bottom_joint;
        skel.left_shoulder = l_arm.top_joint;
        skel.left_elbow = l_arm.center;
        skel.left_hand = l_arm.bottom_joint;
        skel.right_shoulder = r_arm.top_joint;
        skel.right_elbow = r_arm.center;
        skel.right_hand = r_arm.bottom_joint;
        skel.muzzle_pos = to_world(local_nodes[10].pos);
        skel.left_hip = l_leg.top_joint;
        skel.left_knee = l_leg.center;
        skel.left_foot = l_leg.bottom_joint;
        skel.right_hip = r_leg.top_joint;
        skel.right_knee = r_leg.center;
        skel.right_foot = r_leg.bottom_joint;
        skel.has_body_parts = true;

        let foot = vis_pos;
        let head = skel.head_center;
        Some((skel, foot, head))
    }

    fn get_gameobject_root_transform(native_comp: usize) -> usize {
        if native_comp == 0 {
            return 0;
        }
        let go = mem::read_ptr(native_comp + off::COMP_GAMEOBJECT);
        if go == 0 {
            return 0;
        }
        let comp_arr = mem::read_ptr(go + off::GO_COMPONENTS_ARR);
        let comp_count = mem::read_or::<i32>(go + off::GO_COMPONENTS_COUNT, 0);
        if comp_arr == 0 || comp_count <= 0 || comp_count > 128 {
            return 0;
        }
        mem::read_ptr(comp_arr + 8)
    }

    fn find_tp_motor_on_player(&self, native_player_hc: usize) -> usize {
        if native_player_hc == 0 {
            return 0;
        }
        let go = mem::read_ptr(native_player_hc + off::COMP_GAMEOBJECT);
        if go == 0 {
            return 0;
        }
        let comp_arr = mem::read_ptr(go + off::GO_COMPONENTS_ARR);
        let comp_count = mem::read_or::<i32>(go + off::GO_COMPONENTS_COUNT, 0);
        if comp_arr == 0 || comp_count <= 0 || comp_count > 64 {
            return 0;
        }
        for c in 0..comp_count as usize {
            let entry = comp_arr + c * 16;
            let class_id = mem::read_or::<i32>(entry, 0);
            let native_comp = mem::read_ptr(entry + 8);
            if class_id != 66 || native_comp == 0 {
                continue;
            }
            let gc_handle = mem::read_ptr(native_comp + off::COMP_GC_HANDLE);
            let managed = if gc_handle != 0 { mem::read_ptr(gc_handle) } else { 0 };
            let vtable = if managed != 0 { mem::read_ptr(managed) } else { 0 };
            let klass = if vtable != 0 { mem::read_ptr(vtable) } else { 0 };
            if klass == 0 {
                continue;
            }
            if self.tp_motor_class != 0 && klass == self.tp_motor_class {
                return managed;
            }
            if mem::read_cstr(mem::read_ptr(klass + off::CLASS_NAME), 64) == "ThirdPersonMotor" {
                return managed;
            }
        }
        0
    }

    fn read_camera_from_motor(&mut self, tp_motor_managed: usize) -> Option<CameraData> {
        let mut tp_cam = self.cached_tp_cam_managed;
        if tp_motor_managed != 0 {
            let rig = mem::read_ptr(tp_motor_managed + off::MOTOR_CAMERA_RIG);
            if rig != 0 {
                tp_cam = rig;
            }
        }
        if tp_cam == 0 {
            return None;
        }

        let mut native_cam = self.cached_native_cam;
        if native_cam == 0 {
            let cam_managed = mem::read_ptr(tp_cam + off::TPCAM_UNITY_CAM);
            native_cam = if cam_managed != 0 {
                mem::read_ptr(cam_managed + off::HC_CACHED_PTR)
            } else {
                0
            };
        }
        if native_cam == 0 {
            return None;
        }

        let pos: Vec3 = match mem::read(native_cam + off::NATIVE_CAM_WORLD_POS) {
            Some(p) if Vec3::is_finite(p) => p,
            _ => {
                self.cached_native_cam = 0;
                self.cached_tp_cam_managed = 0;
                return None;
            }
        };
        let view_proj: [f32; 16] = match mem::read_array(native_cam + off::NATIVE_CAM_VIEW_PROJ) {
            Some(v) => v,
            None => {
                self.cached_native_cam = 0;
                self.cached_tp_cam_managed = 0;
                return None;
            }
        };

        self.cached_tp_cam_managed = tp_cam;
        self.cached_native_cam = native_cam;

        let mut cam = CameraData {
            position: pos,
            view_proj,
            yaw: mem::read_or::<f32>(tp_cam + off::TPCAM_YAW, 0.0),
            pitch: mem::read_or::<f32>(tp_cam + off::TPCAM_PITCH, 0.0),
            ..CameraData::default()
        };

        if let Some(a) = mem::read::<f32>(native_cam + off::NATIVE_CAM_ASPECT) {
            if a.is_finite() && a > 0.2 && a < 10.0 {
                cam.aspect = a;
            }
        }

        let default_fov = mem::read_or::<f32>(tp_cam + off::TPCAM_DEFAULT_FOV, 68.0);
        match mem::read::<f32>(native_cam + off::NATIVE_CAM_PROJ_M11) {
            Some(m11) if m11.is_finite() && m11 > 0.05 => {
                cam.fov = 2.0 * (1.0 / m11).atan() * (180.0 / PI);
            }
            _ => {
                if default_fov.is_finite() && default_fov > 10.0 && default_fov < 170.0 {
                    cam.fov = default_fov;
                }
            }
        }

        cam.valid = true;
        Some(cam)
    }

    /// Update `snap` in place with one frame's game state. Returns `false` if this
    /// frame couldn't be read (preserving the previous `snap` to avoid flickering).
    pub fn update_snapshot_into(&mut self, snap: &mut Snapshot) -> bool {
        if !self.initialized {
            return false;
        }

        // Static List<HealthComponent> ActiveEntities.
        let mut list_obj = mem::read_ptr(self.hc_static_data);
        if list_obj == 0 {
            self.hc_static_data = self.get_static_field_data(self.hc_class);
            list_obj = mem::read_ptr(self.hc_static_data);
            if list_obj == 0 {
                return false;
            }
        }

        let items_arr = mem::read_ptr(list_obj + off::LIST_ITEMS);
        if items_arr == 0 {
            return false;
        }
        let count = match mem::read::<i32>(list_obj + off::LIST_SIZE) {
            Some(c) => c,
            None => return false,
        };

        if self.entity_cache.len() > 512 {
            self.entity_cache.clear();
        }

        if count <= 0 {
            snap.entities.clear();
            snap.player_pos = Vec3::ZERO;
            snap.camera.valid = false;
            if let Some(c) = self.read_camera_from_motor(0) {
                snap.camera = c;
            }
            return true;
        }
        let count = count.min(256) as usize;

        self.ptr_bytes.resize(count * 8, 0);
        if !mem::read_bytes(items_arr + off::ARRAY_FIRST_ELEM, &mut self.ptr_bytes) {
            return false;
        }

        // Only mutate `snap` once `ActiveEntities` has been read cleanly.
        snap.entities.clear();
        snap.player_pos = Vec3::ZERO;
        snap.camera.valid = false;

        let mut has_player = false;
        let mut player_native_hc = 0usize;

        for i in 0..count {
            let hc_ptr = usize::from_le_bytes(self.ptr_bytes[i * 8..i * 8 + 8].try_into().unwrap());
            if hc_ptr == 0 {
                continue;
            }

            let block: [u8; 0x25] = match mem::read(hc_ptr + off::HC_DYNAMIC_BLOCK_START) {
                Some(b) => b,
                None => continue,
            };
            let dynb = Dyn::parse(&block);
            if dynb.is_dead != 0 {
                continue;
            }

            // Ensure cache entry.
            if !self.entity_cache.contains_key(&hc_ptr) {
                let native_hc = mem::read_ptr(hc_ptr + off::HC_CACHED_PTR);
                if native_hc == 0 {
                    continue;
                }
                let raw_name = mem::read_mono_string(mem::read_ptr(hc_ptr + off::HC_ENTITY_NAME));
                let name: Arc<str> = if raw_name.is_empty() {
                    Arc::from("Entity")
                } else {
                    Arc::from(raw_name)
                };
                let root_tr = Self::get_gameobject_root_transform(native_hc);
                let head_managed = mem::read_ptr(hc_ptr + off::HC_HEAD_TRANSFORM);
                let native_head_tr = if head_managed != 0 {
                    mem::read_ptr(head_managed + off::HC_CACHED_PTR)
                } else {
                    0
                };
                self.entity_cache.insert(
                    hc_ptr,
                    CachedMeta {
                        name,
                        native_hc,
                        root_tr,
                        native_head_tr,
                        is_player: dynb.is_player,
                        is_training_dummy: dynb.is_training_dummy,
                        refresh_ticks: 0,
                    },
                );
            } else {
                let meta = self.entity_cache.get_mut(&hc_ptr).unwrap();
                if meta.native_head_tr == 0 && meta.refresh_ticks < 8 && dynb.is_player == 0 {
                    meta.refresh_ticks += 1;
                    let updated =
                        mem::read_mono_string(mem::read_ptr(hc_ptr + off::HC_ENTITY_NAME));
                    if !updated.is_empty() {
                        meta.name = Arc::from(updated);
                    }
                    let head_managed = mem::read_ptr(hc_ptr + off::HC_HEAD_TRANSFORM);
                    if head_managed != 0 {
                        meta.native_head_tr = mem::read_ptr(head_managed + off::HC_CACHED_PTR);
                    }
                }
            }

            let (name, native_hc, root_tr, native_head_tr) = {
                let meta = &self.entity_cache[&hc_ptr];
                (Arc::clone(&meta.name), meta.native_hc, meta.root_tr, meta.native_head_tr)
            };
            if root_tr == 0 {
                continue;
            }

            let mut ent = EntityData {
                address: hc_ptr,
                name,
                is_player: dynb.is_player != 0,
                is_training_dummy: dynb.is_training_dummy != 0,
                max_health: dynb.max_health,
                health: dynb.current_health,
                max_shield: dynb.max_shield,
                shield: dynb.current_shield,
                ..EntityData::default()
            };

            let mut got_parts = false;
            if !ent.is_player && native_head_tr != 0 {
                if let Some((skel, foot, head)) = Self::read_body_parts(native_head_tr) {
                    ent.skeleton = skel;
                    ent.foot_pos = foot;
                    ent.head_pos = head;
                    got_parts = true;
                }
            }
            if !got_parts {
                match Self::read_transform_pos(root_tr) {
                    Some(foot) => ent.foot_pos = foot,
                    None => {
                        self.entity_cache.remove(&hc_ptr);
                        continue;
                    }
                }
                let head = if native_head_tr != 0 {
                    Self::read_transform_pos(native_head_tr)
                } else {
                    None
                };
                match head {
                    Some(h) => ent.head_pos = h,
                    None => {
                        ent.head_pos = ent.foot_pos + Vec3 { x: 0.0, y: 1.45, z: 0.0 };
                        if !ent.is_player && !ent.is_training_dummy {
                            ent.is_hazard_prop = true;
                        }
                    }
                }
            }

            if ent.is_player {
                snap.player_pos = ent.foot_pos;
                has_player = true;
                player_native_hc = native_hc;
            }

            snap.entities.push(ent);
        }

        // Camera: fast cached path, else resolve via the player's ThirdPersonMotor.
        if self.cached_native_cam != 0 {
            if let Some(c) = self.read_camera_from_motor(0) {
                snap.camera = c;
            }
        }
        if !snap.camera.valid && player_native_hc != 0 {
            let tp_motor = self.find_tp_motor_on_player(player_native_hc);
            if let Some(c) = self.read_camera_from_motor(tp_motor) {
                snap.camera = c;
            }
        }

        let origin = if snap.camera.valid {
            snap.camera.position
        } else if has_player {
            snap.player_pos
        } else {
            Vec3::ZERO
        };
        if snap.camera.valid || has_player {
            for ent in &mut snap.entities {
                ent.distance = origin.distance(ent.foot_pos);
            }
        }

        true
    }
}
