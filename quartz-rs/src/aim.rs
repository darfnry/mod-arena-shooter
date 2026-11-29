//! Aim assist — port of the C++ `OverlayWindow::runAimAssist`.
//!
//! Same algorithm: among targets whose chosen bone is inside the circular FOV,
//! pick the one closest to the player (with lock hysteresis), then nudge the
//! mouse toward it with a stable exponential pull plus a self-calibrating
//! velocity lead. Internal build still drives the physical mouse via `SendInput`
//! (deterministic angle-writing can come later).

use std::collections::HashMap;
use std::f32::consts::PI;
use std::time::Instant;

use windows_sys::Win32::UI::Input::KeyboardAndMouse::{
    GetAsyncKeyState, SendInput, INPUT, INPUT_MOUSE, MOUSEEVENTF_MOVE, MOUSEINPUT,
};

use crate::game::Snapshot;
use crate::math::{world_to_screen, Vec3};
use crate::settings::Config;

struct Track {
    pos: Vec3,
    vel: Vec3,
    tick: u64,
    seq: u64,
}

pub struct AimAssist {
    start: Instant,
    last: Option<Instant>,
    lock_addr: usize,
    acc_x: f64,
    acc_y: f64,
    ff_scale: f32,
    tick_id: u64,
    track: HashMap<usize, Track>,
    /// Pixel radius of the aim FOV last frame (for the menu's FOV circle).
    pub last_radius_px: f32,
}

impl AimAssist {
    pub fn new() -> Self {
        AimAssist {
            start: Instant::now(),
            last: None,
            lock_addr: 0,
            acc_x: 0.0,
            acc_y: 0.0,
            ff_scale: 1.0,
            tick_id: 0,
            track: HashMap::new(),
            last_radius_px: 0.0,
        }
    }

    fn reset(&mut self) {
        self.lock_addr = 0;
        self.acc_x = 0.0;
        self.acc_y = 0.0;
    }

    /// Pixel radius of the FOV given the horizontal game FOV and screen width.
    pub fn fov_radius_px(cfg: &Config, cam_fov: f32, w: f32) -> f32 {
        let fov_h = if cam_fov > 1.0 && cam_fov < 179.0 { cam_fov } else { 100.0 };
        let focal = (w * 0.5) / (fov_h * 0.5 * PI / 180.0).tan();
        focal * (cfg.aim_fov_deg * PI / 180.0).tan()
    }

    pub fn run(&mut self, cfg: &Config, snap: &Snapshot, w: f32, h: f32, focused: bool) {
        if !cfg.aim_enable || !snap.camera.valid || !focused {
            self.reset();
            return;
        }
        if !key_held(cfg.aim_key) {
            self.reset();
            return;
        }

        let now = Instant::now();
        let dtf = match self.last {
            Some(t) => {
                let d = now.duration_since(t).as_secs_f32();
                if d <= 0.0 || d > 0.05 {
                    0.05
                } else {
                    d
                }
            }
            None => 0.05,
        };
        self.last = Some(now);

        if cfg.aim_fov_deg <= 0.01 {
            return;
        }
        let cam = &snap.camera;
        let radius_px = Self::fov_radius_px(cfg, cam.fov, w);
        self.last_radius_px = radius_px;
        let pick_r2 = radius_px * radius_px;

        self.tick_id += 1;
        let cx = w * 0.5;
        let cy = h * 0.5;
        let predict_s = cfg.aim_predict_ms / 1000.0;
        let now_tick = self.start.elapsed().as_millis() as u64;
        let vp = &cam.view_proj;

        let mut sel_addr = 0usize;
        let mut sel_dist = f32::MAX;
        let mut sel_pos = Vec3::ZERO;
        let mut sel_vel = Vec3::ZERO;
        let mut have_sel = false;
        let mut lock_hit = false;
        let mut lock_pos = Vec3::ZERO;
        let mut lock_vel = Vec3::ZERO;

        for e in &snap.entities {
            if e.is_player || e.is_hazard_prop {
                continue;
            }
            if cfg.aim_ignore_dead && e.is_dead {
                continue;
            }

            // Smoothed world velocity from consecutive-tick foot deltas.
            let mut vel = Vec3::ZERO;
            if e.address != 0 {
                if let Some(t) = self.track.get(&e.address) {
                    if t.seq + 1 == self.tick_id {
                        let iv = (e.foot_pos - t.pos) * (1.0 / dtf);
                        vel = t.vel + (iv - t.vel) * 0.2;
                    } else {
                        vel = t.vel;
                    }
                }
                self.track.insert(
                    e.address,
                    Track { pos: e.foot_pos, vel, tick: now_tick, seq: self.tick_id },
                );
            }

            // Candidate bone(s) nearest the crosshair, after prediction.
            let mut bases = [Vec3::ZERO; 6];
            let mut base_count = 0usize;
            if cfg.aim_bone <= 5 {
                bases[0] = if e.skeleton.has_body_parts {
                    e.skeleton.parts[cfg.aim_bone].center
                } else if cfg.aim_bone == 0 {
                    e.head_pos
                } else {
                    e.foot_pos
                };
                base_count = 1;
            } else if e.skeleton.has_body_parts {
                for p in &e.skeleton.parts {
                    bases[base_count] = p.center;
                    base_count += 1;
                }
            } else {
                bases[0] = e.head_pos;
                bases[1] = e.foot_pos;
                base_count = 2;
            }

            let mut best_d2 = f32::MAX;
            let mut best_pos = Vec3::ZERO;
            let mut hit = false;
            for &b in &bases[..base_count] {
                if let Some((d2, p)) =
                    project_eval(b, vel, predict_s, vp, w, h, cx, cy, cfg.aim_visible_only)
                {
                    if d2 < best_d2 {
                        best_d2 = d2;
                        best_pos = p;
                        hit = true;
                    }
                }
            }
            if !hit {
                continue;
            }

            if best_d2 <= pick_r2 {
                if e.distance < sel_dist {
                    sel_dist = e.distance;
                    sel_addr = e.address;
                    sel_pos = best_pos;
                    sel_vel = vel;
                    have_sel = true;
                }
                if e.address != 0 && e.address == self.lock_addr {
                    lock_hit = true;
                    lock_pos = best_pos;
                    lock_vel = vel;
                }
            }
        }

        if self.track.len() > 96 {
            self.track.retain(|_, t| now_tick.saturating_sub(t.tick) <= 800);
        }

        // Hysteresis: hold the locked target while it stays in FOV.
        let (addr, pos, vel) = if lock_hit {
            (self.lock_addr, lock_pos, lock_vel)
        } else if have_sel {
            (sel_addr, sel_pos, sel_vel)
        } else {
            self.lock_addr = 0;
            return;
        };
        if addr != self.lock_addr {
            self.lock_addr = addr;
            self.acc_x = 0.0;
            self.acc_y = 0.0;
        }

        let (sc, cw) = match world_to_screen(pos, vp, w, h) {
            Some(v) => v,
            None => return,
        };
        if cw <= 0.25 {
            return;
        }

        // Target's own on-screen motion this frame (feed-forward lead).
        let mut ffx = 0.0f32;
        let mut ffy = 0.0f32;
        let ahead = pos + vel * dtf;
        if let Some((sca, cwa)) = world_to_screen(ahead, vp, w, h) {
            if cwa > 0.25 {
                ffx = sca.x - sc.x;
                ffy = sca.y - sc.y;
            }
        }

        let errx = sc.x - cx;
        let erry = sc.y - cy;

        let s = cfg.aim_smooth.max(1.0);
        let rate = 3400.0 / s;
        let mut alpha = 1.0 - (-rate * dtf).exp();
        if alpha > 0.85 {
            alpha = 0.85;
        }

        // Self-calibrating lead scale (learns the game's sensitivity).
        let speed = (vel.x * vel.x + vel.y * vel.y + vel.z * vel.z).sqrt();
        let fmag2 = ffx * ffx + ffy * ffy;
        let emag2 = errx * errx + erry * erry;
        if speed > 0.45 && fmag2 > 4.0 && emag2 < (radius_px * 0.35) * (radius_px * 0.35) {
            let along = ((errx * ffx + erry * ffy) / fmag2).clamp(-0.35, 0.35);
            self.ff_scale = (self.ff_scale + along * 0.02).clamp(0.0, 2.5);
        }
        let ff_gain = if speed > 0.3 { self.ff_scale } else { 0.0 };

        let kmax = 300.0f32;
        let move_x = (ffx * ff_gain + errx * alpha).clamp(-kmax, kmax);
        let move_y = (ffy * ff_gain + erry * alpha).clamp(-kmax, kmax);

        // Carry the sub-pixel remainder so a gentle pull still lands on centre.
        self.acc_x += move_x as f64;
        self.acc_y += move_y as f64;
        let idx = if self.acc_x >= 0.0 { self.acc_x.floor() } else { self.acc_x.ceil() } as i32;
        let idy = if self.acc_y >= 0.0 { self.acc_y.floor() } else { self.acc_y.ceil() } as i32;
        self.acc_x -= idx as f64;
        self.acc_y -= idy as f64;
        if idx == 0 && idy == 0 {
            return;
        }

        send_mouse_move(idx, idy);
    }
}

/// Project a world point (after prediction) and return `(dist², point)` from the
/// crosshair, or `None` if off-screen/behind.
#[allow(clippy::too_many_arguments)]
fn project_eval(
    base: Vec3,
    vel: Vec3,
    predict_s: f32,
    vp: &[f32; 16],
    w: f32,
    h: f32,
    cx: f32,
    cy: f32,
    visible_only: bool,
) -> Option<(f32, Vec3)> {
    let p = base + vel * predict_s;
    let (sc, cw) = world_to_screen(p, vp, w, h)?;
    if cw <= 0.25 {
        return None;
    }
    if visible_only && (sc.x < 0.0 || sc.x > w || sc.y < 0.0 || sc.y > h) {
        return None;
    }
    let dx = sc.x - cx;
    let dy = sc.y - cy;
    Some((dx * dx + dy * dy, p))
}

fn key_held(vk: i32) -> bool {
    if vk == 0 {
        return false;
    }
    // SAFETY: GetAsyncKeyState is a simple key-state query.
    unsafe { (GetAsyncKeyState(vk) as u16 & 0x8000) != 0 }
}

fn send_mouse_move(dx: i32, dy: i32) {
    // SAFETY: zeroed INPUT, then the mouse union variant is filled before use.
    let mut input: INPUT = unsafe { std::mem::zeroed() };
    input.r#type = INPUT_MOUSE;
    unsafe {
        input.Anonymous.mi = MOUSEINPUT {
            dx,
            dy,
            mouseData: 0,
            dwFlags: MOUSEEVENTF_MOVE,
            time: 0,
            dwExtraInfo: 0,
        };
        SendInput(1, &input, std::mem::size_of::<INPUT>() as i32);
    }
}
