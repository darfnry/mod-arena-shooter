//! Quartz — internal (injected DLL) overlay for Mod Arena Shooter.
//!
//! D3D12 `Present` hook (hudhook) + per-frame cached in-process Mono reader,
//! ESP, minimap radar, multi-page Quartz studio menu, and aim assist.
//!
//! Target: ModArenaShooter.exe — Unity 6000.6.11f1, Direct3D 12, Mono.
#![allow(dead_code)]

mod aim;
mod game;
mod math;
mod mem;
mod mono;
mod radar;
mod settings;
mod theme;

use std::fmt::Write;
use std::time::{Duration, Instant};

use hudhook::hooks::dx12::ImguiDx12Hooks;
use hudhook::imgui::{self, Condition, FontSource, StyleColor, WindowFlags};
use hudhook::{ImguiRenderLoop, MessageFilter, RenderContext};

use windows_sys::Win32::System::Threading::GetCurrentProcessId;
use windows_sys::Win32::UI::Input::KeyboardAndMouse::GetAsyncKeyState;
use windows_sys::Win32::UI::WindowsAndMessaging::{
    ClipCursor, GetForegroundWindow, GetWindowThreadProcessId,
};

use aim::AimAssist;
use game::Snapshot;
use math::{world_to_screen, Vec3};
use mono::MonoReader;
use settings::Config;
use theme::{with_alpha, ThemePalette, THEMES};

const VK_ESCAPE: i32 = 0x1B;
const VK_INSERT: i32 = 0x2D;

const PAGE_NAMES: [&str; 5] = ["Visuals", "Combat", "Radar", "Style", "System"];

struct Quartz {
    reader: MonoReader,
    snapshot: Snapshot,
    aim: AimAssist,
    cfg: Config,
    menu_open: bool,
    was_menu_open: bool,
    active_page: usize,
    insert_down: bool,
    esc_down: bool,
    init_tries: u32,
    last_init_try: Option<Instant>,
    start_time: Instant,
    last_frame: Option<Instant>,
    fps_ema: f32,
    frame_ms_ema: f32,
    fps_history: [f32; 90],
    fps_cursor: usize,
    fps_sample_acc: f32,
    applied_theme: (usize, bool),
    fmt_buf: String,
}

impl Quartz {
    fn new() -> Self {
        let cfg = Config::default();
        let applied_theme = (cfg.theme_idx, cfg.light_mode);
        Quartz {
            reader: MonoReader::new(),
            snapshot: Snapshot::default(),
            aim: AimAssist::new(),
            cfg,
            menu_open: true,
            was_menu_open: false,
            active_page: 0,
            insert_down: false,
            esc_down: false,
            init_tries: 0,
            last_init_try: None,
            start_time: Instant::now(),
            last_frame: None,
            fps_ema: 0.0,
            frame_ms_ema: 0.0,
            fps_history: [0.0; 90],
            fps_cursor: 0,
            fps_sample_acc: 0.0,
            applied_theme,
            fmt_buf: String::with_capacity(64),
        }
    }

    fn tick(&mut self) {
        if !self.reader.is_initialized() {
            let now = Instant::now();
            let should_try = match self.last_init_try {
                Some(prev) => now.duration_since(prev) >= Duration::from_millis(300),
                None => true,
            };
            if should_try {
                self.last_init_try = Some(now);
                self.init_tries = self.init_tries.saturating_add(1);
                self.reader.initialize();
            }
            return;
        }
        self.reader.update_snapshot_into(&mut self.snapshot);
    }

    fn update_perf_metrics(&mut self) {
        let now = Instant::now();
        if let Some(prev) = self.last_frame {
            let dt = now.duration_since(prev).as_secs_f32();
            if dt > 0.0001 && dt < 0.5 {
                let ms = dt * 1000.0;
                let fps = 1.0 / dt;
                if self.fps_ema == 0.0 {
                    self.fps_ema = fps;
                    self.frame_ms_ema = ms;
                } else {
                    self.fps_ema = self.fps_ema * 0.90 + fps * 0.10;
                    self.frame_ms_ema = self.frame_ms_ema * 0.90 + ms * 0.10;
                }
                self.fps_sample_acc += dt;
                if self.fps_sample_acc >= 0.05 {
                    self.fps_sample_acc = 0.0;
                    self.fps_history[self.fps_cursor] = self.fps_ema;
                    self.fps_cursor = (self.fps_cursor + 1) % self.fps_history.len();
                }
            }
        }
        self.last_frame = Some(now);
    }
}

impl ImguiRenderLoop for Quartz {
    fn initialize<'a>(
        &'a mut self,
        ctx: &mut imgui::Context,
        _render_context: &'a mut dyn RenderContext,
    ) {
        ctx.set_ini_filename(None);
        if let Ok(font_bytes) = std::fs::read("C:\\Windows\\Fonts\\segoeui.ttf") {
            let fonts = ctx.fonts();
            fonts.clear();
            fonts.add_font(&[FontSource::TtfData {
                data: &font_bytes,
                size_pixels: 16.0,
                config: None,
            }]);
        }
        let pal = ThemePalette::build(self.cfg.theme_idx, self.cfg.light_mode);
        theme::apply_imgui_style(ctx, &pal);
        self.applied_theme = (self.cfg.theme_idx, self.cfg.light_mode);
    }

    fn before_render<'a>(
        &'a mut self,
        ctx: &mut imgui::Context,
        _render_context: &'a mut dyn RenderContext,
    ) {
        let current_theme = (self.cfg.theme_idx, self.cfg.light_mode);
        if self.applied_theme != current_theme {
            let pal = ThemePalette::build(current_theme.0, current_theme.1);
            theme::apply_imgui_style(ctx, &pal);
            self.applied_theme = current_theme;
        }
        ctx.io_mut().mouse_draw_cursor = self.menu_open;
        if self.menu_open && !self.was_menu_open {
            // Release any game cursor confinement when opening the overlay menu.
            unsafe {
                ClipCursor(std::ptr::null());
            }
        }
        self.was_menu_open = self.menu_open;
    }

    fn message_filter(&self, _io: &imgui::Io) -> MessageFilter {
        if self.menu_open {
            MessageFilter::InputAll
        } else {
            MessageFilter::empty()
        }
    }

    fn render(&mut self, ui: &mut imgui::Ui) {
        if key_edge(VK_INSERT, &mut self.insert_down) {
            self.menu_open = !self.menu_open;
        }
        if key_edge(VK_ESCAPE, &mut self.esc_down) && self.menu_open {
            self.menu_open = false;
        }

        self.update_perf_metrics();
        mem::begin_frame();
        self.tick();

        let focused = game_focused();
        let [w, h] = ui.io().display_size;
        let pal = ThemePalette::build(self.cfg.theme_idx, self.cfg.light_mode);

        // Aim runs off the fresh snapshot when focused and the menu is closed.
        self.aim
            .run(&self.cfg, &self.snapshot, w, h, focused && !self.menu_open);

        draw_esp(ui, &self.cfg, &pal, &self.snapshot, w, h, &mut self.fmt_buf);
        radar::draw_radar(
            ui,
            &self.cfg,
            &pal,
            &self.snapshot,
            w,
            self.start_time.elapsed().as_secs_f32(),
            &mut self.fmt_buf,
        );
        draw_fov_circle(ui, &self.cfg, &pal, &self.snapshot, w, h);

        if self.menu_open {
            self.draw_menu(ui, &pal, focused);
        }
    }
}

impl Quartz {
    fn draw_menu(&mut self, ui: &imgui::Ui, pal: &ThemePalette, focused: bool) {
        ui.window("Quartz##main")
            .flags(
                WindowFlags::NO_TITLE_BAR
                    | WindowFlags::NO_COLLAPSE
                    | WindowFlags::NO_SCROLLBAR
                    | WindowFlags::NO_SCROLL_WITH_MOUSE,
            )
            .size([700.0, 480.0], Condition::FirstUseEver)
            .position([36.0, 36.0], Condition::FirstUseEver)
            .build(|| {
                self.draw_header(ui, pal);
                ui.separator();
                ui.spacing();

                let [avail_w, avail_h] = ui.content_region_avail();
                let sidebar_w = 152.0;
                let content_w = (avail_w - sidebar_w - 10.0).max(200.0);

                // Left navigation rail.
                {
                    let _sb_bg = ui.push_style_color(StyleColor::ChildBg, pal.sidebar);
                    ui.child_window("##sidebar")
                        .size([sidebar_w, avail_h])
                        .border(true)
                        .flags(WindowFlags::NO_SCROLLBAR)
                        .build(|| {
                            self.draw_sidebar(ui, pal);
                        });
                }

                ui.same_line();

                // Right page area.
                {
                    let _ct_bg = ui.push_style_color(StyleColor::ChildBg, [0.0, 0.0, 0.0, 0.0]);
                    ui.child_window("##content")
                        .size([content_w, avail_h])
                        .border(false)
                        .build(|| {
                            self.draw_active_page(ui, pal, focused);
                        });
                }
            });
    }

    fn draw_header(&mut self, ui: &imgui::Ui, pal: &ThemePalette) {
        let [sx, sy] = ui.cursor_screen_pos();
        let dl = ui.get_window_draw_list();

        // Crystal diamond emblem.
        let cx = sx + 10.0;
        let cy = sy + 11.0;
        let r = 8.0;
        dl.add_triangle([cx, cy - r], [cx + r * 0.78, cy], [cx, cy + r], pal.accent)
            .filled(true)
            .build();
        dl.add_triangle(
            [cx, cy - r],
            [cx, cy + r],
            [cx - r * 0.78, cy],
            with_alpha(pal.accent, 0.70),
        )
        .filled(true)
        .build();

        ui.set_cursor_pos([ui.cursor_pos()[0] + 24.0, ui.cursor_pos()[1] + 2.0]);
        ui.text_colored(pal.accent, "QUARTZ");
        ui.same_line();
        ui.text_colored(pal.muted, "internal");

        // Right-aligned live FPS readout, hotkey hint, and close button.
        let avail_x = ui.window_content_region_max()[0];
        self.fmt_buf.clear();
        let _ = write!(self.fmt_buf, "{:.0} FPS", self.fps_ema.max(0.0));
        let fps_w = ui.calc_text_size(&self.fmt_buf)[0];
        let hint = "[Ins] menu  [Esc] close";
        let hint_w = ui.calc_text_size(hint)[0];
        let right_block_w = fps_w + hint_w + 54.0;

        ui.same_line_with_pos((avail_x - right_block_w).max(180.0));
        ui.text_colored(pal.good, &self.fmt_buf);
        ui.same_line();
        ui.text_colored(pal.muted, hint);
        ui.same_line();

        let _btn_bg = ui.push_style_color(StyleColor::Button, pal.elem);
        let _btn_hov = ui.push_style_color(StyleColor::ButtonHovered, pal.danger);
        if ui.button_with_size("×##close", [24.0, 22.0]) {
            self.menu_open = false;
        }
    }

    fn draw_sidebar(&mut self, ui: &imgui::Ui, pal: &ThemePalette) {
        ui.text_colored(pal.muted, "PREFERENCES");
        ui.spacing();

        for (idx, &label) in PAGE_NAMES.iter().enumerate() {
            let active = self.active_page == idx;
            let [bx, by] = ui.cursor_screen_pos();
            let _bg = ui.push_style_color(
                StyleColor::Button,
                if active { pal.accent_dim } else { [0.0, 0.0, 0.0, 0.0] },
            );
            let _hov = ui.push_style_color(
                StyleColor::ButtonHovered,
                if active { pal.accent_hov } else { pal.card_hi },
            );
            let _txt = ui.push_style_color(
                StyleColor::Text,
                if active { pal.text } else { pal.muted },
            );

            if ui.button_with_size(label, [-1.0, 32.0]) {
                self.active_page = idx;
            }
            if active {
                let dl = ui.get_window_draw_list();
                dl.add_rect([bx + 2.0, by + 5.0], [bx + 5.0, by + 27.0], pal.accent)
                    .filled(true)
                    .rounding(2.0)
                    .build();
            }
        }

        // Anchor diagnostics & Eject button near bottom of sidebar.
        let avail_h = ui.content_region_avail()[1];
        if avail_h > 88.0 {
            ui.set_cursor_pos([ui.cursor_pos()[0], ui.cursor_pos()[1] + avail_h - 86.0]);
        }

        ui.separator();
        ui.spacing();

        let mono_ok = self.reader.is_initialized();
        let cam_ok = self.snapshot.camera.valid;
        ui.text_colored(
            if mono_ok { pal.good } else { pal.warn },
            if mono_ok { "● Mono ready" } else { "○ Mono wait" },
        );
        ui.text_colored(
            if cam_ok { pal.good } else { pal.muted },
            if cam_ok { "● Camera OK" } else { "○ Camera --" },
        );
        ui.spacing();

        let _eb = ui.push_style_color(StyleColor::Button, pal.elem);
        let _eh = ui.push_style_color(StyleColor::ButtonHovered, pal.danger);
        let _et = ui.push_style_color(StyleColor::Text, pal.danger);
        if ui.button_with_size("Eject DLL", [-1.0, 28.0]) {
            hudhook::eject();
        }
    }

    fn draw_active_page(&mut self, ui: &imgui::Ui, pal: &ThemePalette, focused: bool) {
        ui.text_colored(pal.accent, PAGE_NAMES[self.active_page]);
        ui.separator();
        ui.spacing();

        match self.active_page {
            0 => self.draw_visuals_page(ui, pal),
            1 => self.draw_combat_page(ui, pal),
            2 => self.draw_radar_page(ui, pal),
            3 => self.draw_style_page(ui, pal),
            _ => self.draw_system_page(ui, pal, focused),
        }
    }

    fn draw_visuals_page(&mut self, ui: &imgui::Ui, pal: &ThemePalette) {
        let cfg = &mut self.cfg;
        draw_card(ui, "##card_vis_disp", 172.0, pal, || {
            ui.text_colored(pal.muted, "DISPLAY");
            ui.spacing();
            ui.checkbox("Enable ESP", &mut cfg.esp_enable);
            ui.same_line_with_pos(220.0);
            ui.checkbox("Corner Boxes", &mut cfg.esp_corner_boxes);

            ui.checkbox("Boxes", &mut cfg.esp_boxes);
            ui.same_line_with_pos(220.0);
            ui.checkbox("Names", &mut cfg.esp_names);

            ui.checkbox("Distance", &mut cfg.esp_distance);
            ui.same_line_with_pos(220.0);
            ui.checkbox("Health Bar", &mut cfg.esp_health);

            ui.checkbox("Skeleton", &mut cfg.esp_skeleton);
            ui.same_line_with_pos(220.0);
            ui.checkbox("Snaplines", &mut cfg.esp_snaplines);
        });

        ui.spacing();

        draw_card(ui, "##card_vis_filter", 156.0, pal, || {
            ui.text_colored(pal.muted, "FILTERING & GEOMETRY");
            ui.spacing();
            ui.combo_simple_string("Target Filter", &mut cfg.target_filter, &settings::FILTER_NAMES);
            ui.checkbox("Show Hazards", &mut cfg.show_hazards);
            ui.slider("Max Distance (m)", 10.0, 300.0, &mut cfg.max_distance);
            ui.slider("Line Weight", 1.0, 3.0, &mut cfg.thickness);
        });
    }

    fn draw_combat_page(&mut self, ui: &imgui::Ui, pal: &ThemePalette) {
        let cfg = &mut self.cfg;
        draw_card(ui, "##card_combat_aim", 242.0, pal, || {
            ui.text_colored(pal.muted, "AIM ASSIST");
            ui.spacing();
            ui.checkbox("Enable Aim Assist (Hold RMB)", &mut cfg.aim_enable);
            ui.combo_simple_string("Target Bone", &mut cfg.aim_bone, &settings::BONE_NAMES);
            ui.slider("FOV (deg)", 0.0, 30.0, &mut cfg.aim_fov_deg);
            ui.slider("Smoothness", 1.0, 30.0, &mut cfg.aim_smooth);
            ui.slider("Prediction (ms)", 0.0, 500.0, &mut cfg.aim_predict_ms);
            ui.checkbox("Visible Only", &mut cfg.aim_visible_only);
            ui.same_line_with_pos(220.0);
            ui.checkbox("Ignore Dead", &mut cfg.aim_ignore_dead);
            ui.checkbox("Show FOV Circle", &mut cfg.aim_show_fov);
        });
    }

    fn draw_radar_page(&mut self, ui: &imgui::Ui, pal: &ThemePalette) {
        let cfg = &mut self.cfg;
        draw_card(ui, "##card_radar", 206.0, pal, || {
            ui.text_colored(pal.muted, "MINIMAP OVERLAY");
            ui.spacing();
            ui.checkbox("Enable Minimap Radar", &mut cfg.radar_enable);
            ui.checkbox("Show Bots", &mut cfg.radar_bots);
            ui.same_line_with_pos(170.0);
            ui.checkbox("Show Dummies", &mut cfg.radar_dummies);
            ui.same_line_with_pos(330.0);
            ui.checkbox("Show Hazards", &mut cfg.radar_hazards);

            ui.spacing();
            ui.slider("Range (m)", 20.0, 200.0, &mut cfg.radar_range);
            ui.slider("Size (px)", 100.0, 260.0, &mut cfg.radar_size);
            ui.slider("Opacity", 0.2, 1.0, &mut cfg.radar_alpha);
        });
    }

    fn draw_style_page(&mut self, ui: &imgui::Ui, pal: &ThemePalette) {
        draw_card(ui, "##card_style_app", 84.0, pal, || {
            ui.text_colored(pal.muted, "APPEARANCE");
            ui.spacing();
            let half_w = (ui.content_region_avail()[0] - 10.0) * 0.5;

            let dark_active = !self.cfg.light_mode;
            {
                let _bg = ui.push_style_color(
                    StyleColor::Button,
                    if dark_active { pal.accent } else { pal.elem },
                );
                let _hov = ui.push_style_color(
                    StyleColor::ButtonHovered,
                    if dark_active { pal.accent } else { pal.elem_hi },
                );
                let _txt = ui.push_style_color(
                    StyleColor::Text,
                    if dark_active { pal.on_accent } else { pal.text },
                );
                if ui.button_with_size("Dark", [half_w, 30.0]) {
                    self.cfg.light_mode = false;
                }
            }
            ui.same_line();
            let light_active = self.cfg.light_mode;
            {
                let _bg = ui.push_style_color(
                    StyleColor::Button,
                    if light_active { pal.accent } else { pal.elem },
                );
                let _hov = ui.push_style_color(
                    StyleColor::ButtonHovered,
                    if light_active { pal.accent } else { pal.elem_hi },
                );
                let _txt = ui.push_style_color(
                    StyleColor::Text,
                    if light_active { pal.on_accent } else { pal.text },
                );
                if ui.button_with_size("Light", [half_w, 30.0]) {
                    self.cfg.light_mode = true;
                }
            }
        });

        ui.spacing();

        draw_card(ui, "##card_style_themes", 278.0, pal, || {
            ui.text_colored(pal.muted, "CRYSTAL ACCENT");
            ui.spacing();
            for (idx, def) in THEMES.iter().enumerate() {
                let selected = self.cfg.theme_idx == idx;
                let swatch = if def.mono {
                    if self.cfg.light_mode {
                        def.accent
                    } else {
                        [0.94, 0.94, 0.96, 1.0]
                    }
                } else {
                    def.accent
                };

                let [sx, sy] = ui.cursor_screen_pos();
                let dl = ui.get_window_draw_list();
                dl.add_rect([sx + 2.0, sy + 3.0], [sx + 20.0, sy + 21.0], swatch)
                    .filled(true)
                    .rounding(4.0)
                    .build();
                dl.add_rect([sx + 2.0, sy + 3.0], [sx + 20.0, sy + 21.0], pal.border)
                    .rounding(4.0)
                    .thickness(1.0)
                    .build();

                ui.set_cursor_pos([ui.cursor_pos()[0] + 28.0, ui.cursor_pos()[1]]);
                let _bg = ui.push_style_color(
                    StyleColor::Button,
                    if selected { pal.accent_dim } else { pal.elem },
                );
                let _hov = ui.push_style_color(
                    StyleColor::ButtonHovered,
                    if selected { pal.accent_hov } else { pal.elem_hi },
                );
                if ui.button_with_size(def.name, [-1.0, 24.0]) {
                    self.cfg.theme_idx = idx;
                }
            }
        });
    }

    fn draw_system_page(&mut self, ui: &imgui::Ui, pal: &ThemePalette, focused: bool) {
        let mut max_fps = 60.0f32;
        for &v in &self.fps_history {
            if v > max_fps {
                max_fps = v;
            }
        }
        let scale_max = (max_fps * 1.15).max(60.0);

        draw_card(ui, "##card_sys_perf", 128.0, pal, || {
            ui.text_colored(pal.muted, "PERFORMANCE");
            ui.spacing();

            self.fmt_buf.clear();
            let _ = write!(
                self.fmt_buf,
                "Framerate: {:.0} FPS   |   Frame time: {:.2} ms",
                self.fps_ema, self.frame_ms_ema
            );
            ui.text_colored(pal.good, &self.fmt_buf);
            ui.plot_lines("##fps_plot", &self.fps_history)
                .values_offset(self.fps_cursor)
                .scale_min(0.0)
                .scale_max(scale_max)
                .graph_size([-1.0, 56.0])
                .build();
        });

        ui.spacing();

        let (mut bots, mut dummies, mut hazards) = (0usize, 0usize, 0usize);
        for e in &self.snapshot.entities {
            if e.is_player {
                continue;
            }
            if e.is_hazard_prop {
                hazards += 1;
            } else if e.is_training_dummy {
                dummies += 1;
            } else {
                bots += 1;
            }
        }

        draw_card(ui, "##card_sys_diag", 204.0, pal, || {
            ui.text_colored(pal.muted, "DIAGNOSTICS");
            ui.spacing();

            if self.reader.is_initialized() {
                ui.text_colored(pal.good, "Mono runtime: initialized");
            } else {
                self.fmt_buf.clear();
                let _ = write!(self.fmt_buf, "Mono runtime: waiting ({} tries)", self.init_tries);
                ui.text_colored(pal.warn, &self.fmt_buf);
            }

            let cam = &self.snapshot.camera;
            if cam.valid {
                self.fmt_buf.clear();
                let _ = write!(
                    self.fmt_buf,
                    "Camera: valid  (yaw {:.1}  pitch {:.1}  fov {:.0})",
                    cam.yaw, cam.pitch, cam.fov
                );
                ui.text_colored(pal.good, &self.fmt_buf);
            } else {
                ui.text_colored(pal.danger, "Camera: invalid");
            }

            self.fmt_buf.clear();
            let _ = write!(
                self.fmt_buf,
                "Entities: {} bots · {} dummies · {} hazards",
                bots, dummies, hazards
            );
            ui.text(&self.fmt_buf);

            ui.text_colored(
                if focused { pal.good } else { pal.muted },
                if focused { "Focus: active window" } else { "Focus: background" },
            );

            ui.spacing();
            let half_w = (ui.content_region_avail()[0] - 10.0) * 0.5;
            if ui.button_with_size("Reset Defaults", [half_w, 28.0]) {
                self.cfg.reset();
            }
            ui.same_line();
            let _eh = ui.push_style_color(StyleColor::ButtonHovered, pal.danger);
            let _et = ui.push_style_color(StyleColor::Text, pal.danger);
            if ui.button_with_size("Eject DLL", [half_w, 28.0]) {
                hudhook::eject();
            }
        });
    }
}

fn draw_card<F: FnOnce()>(ui: &imgui::Ui, id: &str, height: f32, pal: &ThemePalette, body: F) {
    let _bg = ui.push_style_color(StyleColor::ChildBg, pal.card);
    ui.child_window(id)
        .size([0.0, height])
        .border(true)
        .flags(WindowFlags::NO_SCROLLBAR)
        .build(body);
}

// --- ESP ----------------------------------------------------------------------

#[inline]
fn project(world: Vec3, vp: &[f32; 16], w: f32, h: f32) -> Option<[f32; 2]> {
    world_to_screen(world, vp, w, h).map(|(s, _)| [s.x, s.y])
}

fn draw_esp(
    ui: &imgui::Ui,
    cfg: &Config,
    pal: &ThemePalette,
    snap: &Snapshot,
    w: f32,
    h: f32,
    fmt_buf: &mut String,
) {
    if !cfg.esp_enable || !snap.camera.valid {
        return;
    }
    let vp = &snap.camera.view_proj;
    let dl = ui.get_background_draw_list();

    for e in &snap.entities {
        if e.is_player {
            continue;
        }
        if e.is_hazard_prop {
            if cfg.target_filter != 2 && !cfg.show_hazards {
                continue;
            }
        } else if e.is_training_dummy && cfg.target_filter == 1 {
            continue;
        }
        if e.distance > cfg.max_distance {
            continue;
        }

        let foot = match project(e.foot_pos, vp, w, h) {
            Some(p) => p,
            None => continue,
        };
        let head = match project(e.head_pos, vp, w, h) {
            Some(p) => p,
            None => continue,
        };

        let box_h = (foot[1] - head[1]).abs().max(6.0);
        let box_w = box_h * 0.45;
        let cxp = foot[0];
        let (x0, x1) = (cxp - box_w * 0.5, cxp + box_w * 0.5);
        let (y0, y1) = (head[1].min(foot[1]), head[1].max(foot[1]));

        let low_hp = e.max_health > 0.0 && e.health < e.max_health * 0.35;
        let col = if low_hp {
            pal.danger
        } else if e.is_hazard_prop {
            pal.prop
        } else if e.is_training_dummy {
            pal.dummy
        } else {
            pal.hostile
        };

        if cfg.esp_snaplines {
            dl.add_line([w * 0.5, h], [cxp, y1], col).thickness(1.0).build();
        }

        if cfg.esp_boxes {
            if cfg.esp_corner_boxes {
                draw_corner_box(&dl, x0, y0, x1, y1, col, pal.shadow, cfg.thickness);
            } else {
                dl.add_rect([x0 - 1.0, y0 - 1.0], [x1 + 1.0, y1 + 1.0], pal.shadow)
                    .thickness(cfg.thickness + 1.0)
                    .build();
                dl.add_rect([x0, y0], [x1, y1], col).thickness(cfg.thickness).build();
            }
        }

        if cfg.esp_health && e.max_health > 0.0 {
            let frac = (e.health / e.max_health).clamp(0.0, 1.0);
            let bx = x0 - 5.0;
            let hp_col = [1.0 - frac, frac, 0.25, 1.0];
            dl.add_rect([bx - 1.0, y0 - 1.0], [bx + 2.0, y1 + 1.0], pal.shadow)
                .filled(true)
                .build();
            let top = y1 - (y1 - y0) * frac;
            dl.add_rect([bx, top], [bx + 1.0, y1], hp_col).filled(true).build();
        }

        if cfg.esp_skeleton && e.skeleton.has_body_parts {
            draw_skeleton(&dl, &e.skeleton, vp, w, h, col);
        }

        if cfg.esp_names {
            let label = &*e.name;
            let sz = ui.calc_text_size(label);
            let tx = cxp - sz[0] * 0.5;
            let ty = y0 - sz[1] - 3.0;
            dl.add_text([tx + 1.0, ty + 1.0], pal.shadow, label);
            dl.add_text([tx, ty], [0.95, 0.96, 0.98, 1.0], label);
        }

        if cfg.esp_distance {
            fmt_buf.clear();
            let _ = write!(fmt_buf, "{:.0}m", e.distance);
            let sz = ui.calc_text_size(&*fmt_buf);
            let tx = cxp - sz[0] * 0.5;
            dl.add_text([tx + 1.0, y1 + 3.0], pal.shadow, &*fmt_buf);
            dl.add_text([tx, y1 + 2.0], [0.80, 0.84, 0.88, 1.0], &*fmt_buf);
        }
    }
}

fn draw_corner_box(
    dl: &imgui::draw_list::DrawListMut,
    x0: f32,
    y0: f32,
    x1: f32,
    y1: f32,
    col: [f32; 4],
    shadow: [f32; 4],
    thickness: f32,
) {
    let bw = ((x1 - x0) * 0.26).clamp(4.0, 18.0);
    let bh = ((y1 - y0) * 0.22).clamp(4.0, 18.0);
    let corners: [([f32; 2], [f32; 2], [f32; 2]); 4] = [
        ([x0, y0 + bh], [x0, y0], [x0 + bw, y0]),
        ([x1 - bw, y0], [x1, y0], [x1, y0 + bh]),
        ([x0, y1 - bh], [x0, y1], [x0 + bw, y1]),
        ([x1 - bw, y1], [x1, y1], [x1, y1 - bh]),
    ];
    for &(a, b, c) in &corners {
        dl.add_line(a, b, shadow).thickness(thickness + 1.5).build();
        dl.add_line(b, c, shadow).thickness(thickness + 1.5).build();
        dl.add_line(a, b, col).thickness(thickness).build();
        dl.add_line(b, c, col).thickness(thickness).build();
    }
}

fn draw_skeleton(
    dl: &imgui::draw_list::DrawListMut,
    s: &game::BodySkeleton,
    vp: &[f32; 16],
    w: f32,
    h: f32,
    col: [f32; 4],
) {
    let chain: [(Vec3, Vec3); 13] = [
        (s.head_center, s.neck_pos),
        (s.neck_pos, s.chest_core_pos),
        (s.chest_core_pos, s.pelvis_pos),
        (s.neck_pos, s.left_shoulder),
        (s.left_shoulder, s.left_elbow),
        (s.left_elbow, s.left_hand),
        (s.neck_pos, s.right_shoulder),
        (s.right_shoulder, s.right_elbow),
        (s.right_elbow, s.right_hand),
        (s.pelvis_pos, s.left_knee),
        (s.pelvis_pos, s.right_knee),
        (s.left_knee, s.left_foot),
        (s.right_knee, s.right_foot),
    ];
    for (a, b) in chain {
        if let (Some(pa), Some(pb)) = (project(a, vp, w, h), project(b, vp, w, h)) {
            dl.add_line(pa, pb, col).thickness(1.2).build();
        }
    }
}

fn draw_fov_circle(
    ui: &imgui::Ui,
    cfg: &Config,
    pal: &ThemePalette,
    snap: &Snapshot,
    w: f32,
    h: f32,
) {
    if !cfg.aim_enable || !cfg.aim_show_fov || !snap.camera.valid {
        return;
    }
    let r = AimAssist::fov_radius_px(cfg, snap.camera.fov, w);
    if r < 2.0 {
        return;
    }
    let dl = ui.get_background_draw_list();
    dl.add_circle([w * 0.5, h * 0.5], r, with_alpha(pal.accent, 0.45))
        .num_segments(64)
        .thickness(1.2)
        .build();
}

// --- helpers ------------------------------------------------------------------

fn key_edge(vk: i32, was_down: &mut bool) -> bool {
    let down = unsafe { (GetAsyncKeyState(vk) as u16 & 0x8000) != 0 };
    let pressed = down && !*was_down;
    *was_down = down;
    pressed
}

fn game_focused() -> bool {
    unsafe {
        let fg = GetForegroundWindow();
        if fg.is_null() {
            return false;
        }
        let mut pid = 0u32;
        GetWindowThreadProcessId(fg, &mut pid);
        pid == GetCurrentProcessId()
    }
}

hudhook::hudhook!(ImguiDx12Hooks, Quartz::new());
