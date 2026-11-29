//! Runtime config for the overlay (aim, visuals, radar, style).

pub const BONE_NAMES: [&str; 7] = ["Head", "Chest", "L Arm", "R Arm", "L Leg", "R Leg", "Nearest"];
pub const FILTER_NAMES: [&str; 3] = ["Bots + Dummies", "Bots Only", "Everything"];

/// VK_RBUTTON — default aim hold key (hold right mouse to aim, like ADS).
pub const VK_RBUTTON: i32 = 0x02;

#[derive(Clone)]
pub struct Config {
    // --- Aim assist ---
    pub aim_enable: bool,
    pub aim_key: i32,
    pub aim_fov_deg: f32,
    pub aim_smooth: f32,
    pub aim_predict_ms: f32,
    pub aim_bone: usize, // 0..=5 specific bone, 6 = nearest
    pub aim_visible_only: bool,
    pub aim_ignore_dead: bool,
    pub aim_show_fov: bool,

    // --- ESP / Visuals ---
    pub esp_enable: bool,
    pub esp_corner_boxes: bool,
    pub esp_boxes: bool,
    pub esp_names: bool,
    pub esp_distance: bool,
    pub esp_health: bool,
    pub esp_skeleton: bool,
    pub esp_snaplines: bool,
    pub target_filter: usize, // 0 = Bots + Dummies, 1 = Bots Only, 2 = Everything
    pub max_distance: f32,
    pub thickness: f32,
    pub show_hazards: bool,

    // --- Radar ---
    pub radar_enable: bool,
    pub radar_bots: bool,
    pub radar_dummies: bool,
    pub radar_hazards: bool,
    pub radar_range: f32,
    pub radar_size: f32,
    pub radar_alpha: f32,

    // --- Style ---
    pub theme_idx: usize,
    pub light_mode: bool,
}

impl Default for Config {
    fn default() -> Self {
        Config {
            aim_enable: false,
            aim_key: VK_RBUTTON,
            aim_fov_deg: 6.0,
            aim_smooth: 8.0,
            aim_predict_ms: 0.0,
            aim_bone: 0,
            aim_visible_only: false,
            aim_ignore_dead: true,
            aim_show_fov: true,

            esp_enable: true,
            esp_corner_boxes: true,
            esp_boxes: true,
            esp_names: true,
            esp_distance: true,
            esp_health: true,
            esp_skeleton: false,
            esp_snaplines: false,
            target_filter: 0,
            max_distance: 300.0,
            thickness: 1.5,
            show_hazards: false,

            radar_enable: true,
            radar_bots: true,
            radar_dummies: true,
            radar_hazards: false,
            radar_range: 80.0,
            radar_size: 156.0,
            radar_alpha: 0.85,

            theme_idx: 4, // Clear Quartz
            light_mode: false,
        }
    }
}

impl Config {
    /// Restore all overlay settings to defaults.
    pub fn reset(&mut self) {
        *self = Self::default();
    }
}
