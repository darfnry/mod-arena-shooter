//! Minimap radar overlay rendered in the top-right corner.
//! Ports the radar geometry, FOV cone, sweep trail, and blip projection from `src/Radar.h`.

use std::fmt::Write;

use hudhook::imgui;

use crate::game::Snapshot;
use crate::math::Vec3;
use crate::settings::Config;
use crate::theme::{with_alpha, ThemePalette};

/// Draw the circular minimap radar onto the background draw list.
pub fn draw_radar(
    ui: &imgui::Ui,
    cfg: &Config,
    pal: &ThemePalette,
    snap: &Snapshot,
    screen_w: f32,
    time_secs: f32,
    fmt_buf: &mut String,
) {
    if !cfg.radar_enable || !snap.camera.valid || screen_w < 120.0 {
        return;
    }

    let r = (cfg.radar_size * 0.5).clamp(45.0, 150.0);
    let cx = screen_w - r - 20.0;
    let cy = r + 20.0;
    let alpha = cfg.radar_alpha.clamp(0.15, 1.0);
    let dl = ui.get_background_draw_list();

    // Backdrop disc.
    dl.add_circle([cx, cy], r, with_alpha(pal.bg, 0.88 * alpha))
        .filled(true)
        .num_segments(56)
        .build();

    // View cone (oriented upward on the radar, matching camera forward).
    let hf = snap.camera.fov.clamp(30.0, 140.0);
    let cone_col = with_alpha(pal.accent, 0.13 * alpha);
    let cone_steps = 8;
    let start_deg = -90.0 - hf * 0.5;
    let step_deg = hf / cone_steps as f32;
    for i in 0..cone_steps {
        let a0 = (start_deg + i as f32 * step_deg).to_radians();
        let a1 = (start_deg + (i + 1) as f32 * step_deg).to_radians();
        let p1 = [cx + a0.cos() * r, cy + a0.sin() * r];
        let p2 = [cx + a1.cos() * r, cy + a1.sin() * r];
        dl.add_triangle([cx, cy], p1, p2, cone_col).filled(true).build();
    }

    // Sweep trail and leading beam.
    let ang = (time_secs * 80.0) % 360.0;
    for i in 0..6 {
        let seg_a = (6 - i) as f32 * 0.02 * alpha;
        let a0 = (ang - (i as f32 + 1.0) * 6.0).to_radians();
        let a1 = (ang - i as f32 * 6.0).to_radians();
        let p1 = [cx + a0.cos() * r, cy + a0.sin() * r];
        let p2 = [cx + a1.cos() * r, cy + a1.sin() * r];
        dl.add_triangle([cx, cy], p1, p2, with_alpha(pal.accent, seg_a))
            .filled(true)
            .build();
    }
    let sweep_rad = ang.to_radians();
    dl.add_line(
        [cx, cy],
        [cx + sweep_rad.cos() * r, cy + sweep_rad.sin() * r],
        with_alpha(pal.accent, 0.58 * alpha),
    )
    .thickness(1.2)
    .build();

    // Concentric rings, crosshairs, and outer rim.
    let grid_col = with_alpha(pal.muted, 0.25 * alpha);
    for k in 1..=2 {
        let rr = r * (k as f32 / 3.0);
        dl.add_circle([cx, cy], rr, grid_col)
            .num_segments(40)
            .thickness(1.0)
            .build();
    }
    dl.add_line([cx - r, cy], [cx + r, cy], grid_col).thickness(1.0).build();
    dl.add_line([cx, cy - r], [cx, cy + r], grid_col).thickness(1.0).build();
    dl.add_circle([cx, cy], r, with_alpha(pal.border, alpha))
        .num_segments(56)
        .thickness(1.4)
        .build();

    // Entity blips rotated into camera-yaw local space.
    let origin = if snap.player_pos != Vec3::ZERO {
        snap.player_pos
    } else {
        snap.camera.position
    };
    let yaw_rad = snap.camera.yaw.to_radians();
    let cy_yaw = yaw_rad.cos();
    let sy_yaw = yaw_rad.sin();
    let range = cfg.radar_range.max(1.0);

    for e in &snap.entities {
        if e.is_player || e.is_dead {
            continue;
        }
        let show = if e.is_hazard_prop {
            cfg.radar_hazards
        } else if e.is_training_dummy {
            cfg.radar_dummies
        } else {
            cfg.radar_bots
        };
        if !show {
            continue;
        }

        let dx = e.foot_pos.x - origin.x;
        let dz = e.foot_pos.z - origin.z;
        let mut rx = (dx * cy_yaw - dz * sy_yaw) / range;
        let mut fy = (dx * sy_yaw + dz * cy_yaw) / range;
        let d = (rx * rx + fy * fy).sqrt();
        let mut edge_fade = 1.0f32;
        if d > 1.0 {
            rx /= d;
            fy /= d;
            edge_fade = 0.45;
        }

        let px = cx + rx * (r - 5.0);
        let py = cy - fy * (r - 5.0);
        let mut blip_ang = (py - cy).atan2(px - cx).to_degrees();
        if blip_ang < 0.0 {
            blip_ang += 360.0;
        }
        let delta = (ang - blip_ang).rem_euclid(360.0);
        let ping = if delta < 70.0 { 1.0 - delta / 70.0 } else { 0.0 };

        let col = if e.is_hazard_prop {
            pal.prop
        } else if e.is_training_dummy {
            pal.dummy
        } else {
            pal.hostile
        };
        let dr = 2.8 + ping * 1.4;
        if ping > 0.01 {
            let halo_r = dr + 2.0 + (1.0 - ping) * 5.0;
            dl.add_circle([px, py], halo_r, with_alpha(col, 0.55 * ping * alpha * edge_fade))
                .num_segments(20)
                .thickness(1.0)
                .build();
        }
        dl.add_circle([px, py], dr + 1.2, with_alpha(pal.shadow, 0.9 * alpha))
            .filled(true)
            .num_segments(16)
            .build();
        dl.add_circle(
            [px, py],
            dr,
            with_alpha(col, (0.67 + 0.33 * ping) * alpha * edge_fade),
        )
        .filled(true)
        .num_segments(16)
        .build();
    }

    // Center player triangle.
    dl.add_triangle(
        [cx, cy - 6.0],
        [cx + 4.5, cy + 4.5],
        [cx - 4.5, cy + 4.5],
        with_alpha(pal.text, 0.94 * alpha),
    )
    .filled(true)
    .build();

    // Range indicator near bottom rim.
    fmt_buf.clear();
    let _ = write!(fmt_buf, "{:.0}m", range);
    let sz = ui.calc_text_size(&*fmt_buf);
    dl.add_text(
        [cx - sz[0] * 0.5, cy + r - sz[1] - 4.0],
        with_alpha(pal.muted, 0.85 * alpha),
        &*fmt_buf,
    );
}
