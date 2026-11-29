//! quartz-loader — GUI front-end (egui/eframe).
//!
//! Branding, background-polled live game status, and one button that launches
//! the game (if needed) and loads `quartz_rs.dll` directly into the process.

#![windows_subsystem = "windows"]

use eframe::egui;
use hudhook::inject::Process;
use std::path::PathBuf;
use std::process::Command;
use std::sync::{Arc, Mutex};
use std::thread;
use std::time::{Duration, Instant};

const TARGET: &str = "ModArenaShooter.exe";
const DLL: &str = "quartz_rs.dll";

const ACCENT: egui::Color32 = egui::Color32::from_rgb(84, 186, 240);
const GOOD: egui::Color32 = egui::Color32::from_rgb(70, 214, 130);
const WARN: egui::Color32 = egui::Color32::from_rgb(240, 186, 70);
const BAD: egui::Color32 = egui::Color32::from_rgb(236, 96, 96);
const INK: egui::Color32 = egui::Color32::from_rgb(230, 234, 240);
const MUTED: egui::Color32 = egui::Color32::from_rgb(138, 146, 160);
const CARD: egui::Color32 = egui::Color32::from_rgb(22, 25, 32);
const CARD_BORDER: egui::Color32 = egui::Color32::from_rgb(42, 46, 58);

#[derive(Clone)]
enum Status {
    Idle,
    Working(String),
    Ok(String),
    Err(String),
}

struct Shared {
    status: Status,
    busy: bool,
    running: bool,
}

fn is_running() -> bool {
    Process::by_name(TARGET).is_ok()
}

fn resolve_dll() -> Option<PathBuf> {
    let mut d = std::env::current_exe().ok()?;
    d.pop();
    d.push(DLL);
    d.exists().then_some(d)
}

fn find_game() -> Option<PathBuf> {
    let mut roots: Vec<PathBuf> = Vec::new();
    if let Ok(exe) = std::env::current_exe() {
        if let Some(p) = exe.parent() {
            roots.push(p.to_path_buf());
        }
    }
    if let Ok(cwd) = std::env::current_dir() {
        roots.push(cwd);
    }
    for r in roots {
        let mut dir = Some(r.as_path());
        while let Some(d) = dir {
            let c = d.join("Build").join(TARGET);
            if c.exists() {
                return Some(c);
            }
            let local = d.join(TARGET);
            if local.exists() {
                return Some(local);
            }
            dir = d.parent();
        }
    }
    None
}

struct LoaderApp {
    shared: Arc<Mutex<Shared>>,
    dll: Option<PathBuf>,
    game: Option<PathBuf>,
}

impl LoaderApp {
    fn new(ctx: &egui::Context) -> Self {
        let shared = Arc::new(Mutex::new(Shared {
            status: Status::Idle,
            busy: false,
            running: is_running(),
        }));

        // Poll game process state on a background thread so UI updates never stall.
        let poll_shared = Arc::clone(&shared);
        let poll_ctx = ctx.clone();
        thread::spawn(move || loop {
            thread::sleep(Duration::from_millis(750));
            let running = is_running();
            let changed = {
                let mut s = poll_shared.lock().unwrap();
                if s.running != running {
                    s.running = running;
                    true
                } else {
                    false
                }
            };
            if changed {
                poll_ctx.request_repaint();
            }
        });

        LoaderApp {
            shared,
            dll: resolve_dll(),
            game: find_game(),
        }
    }

    fn start(&self, ctx: &egui::Context) {
        let dll = match &self.dll {
            Some(d) => d.clone(),
            None => {
                self.shared.lock().unwrap().status =
                    Status::Err(format!("{DLL} not found — build with: cargo build --release"));
                ctx.request_repaint();
                return;
            }
        };
        let game = self.game.clone();
        let shared = Arc::clone(&self.shared);
        {
            let mut s = shared.lock().unwrap();
            if s.busy {
                return;
            }
            s.busy = true;
            s.status = Status::Working("starting…".into());
        }
        ctx.request_repaint();

        let worker_ctx = ctx.clone();
        thread::spawn(move || {
            let set = |st: Status| {
                shared.lock().unwrap().status = st;
                worker_ctx.request_repaint();
            };

            if !is_running() {
                match &game {
                    Some(g) => {
                        set(Status::Working("launching game…".into()));
                        let mut c = Command::new(g);
                        if let Some(dir) = g.parent() {
                            c.current_dir(dir);
                        }
                        if let Err(e) = c.spawn() {
                            set(Status::Err(format!("launch failed: {e}")));
                            shared.lock().unwrap().busy = false;
                            worker_ctx.request_repaint();
                            return;
                        }
                    }
                    None => {
                        set(Status::Err(
                            "game not running, and the game exe wasn't found nearby".into(),
                        ));
                        shared.lock().unwrap().busy = false;
                        worker_ctx.request_repaint();
                        return;
                    }
                }
            }

            set(Status::Working("waiting for game…".into()));
            let deadline = Instant::now() + Duration::from_secs(40);
            let proc = loop {
                if let Ok(p) = Process::by_name(TARGET) {
                    break Some(p);
                }
                if Instant::now() >= deadline {
                    break None;
                }
                thread::sleep(Duration::from_millis(400));
            };
            let proc = match proc {
                Some(p) => p,
                None => {
                    set(Status::Err("game process didn't appear".into()));
                    shared.lock().unwrap().busy = false;
                    worker_ctx.request_repaint();
                    return;
                }
            };

            set(Status::Working("waiting for D3D12 renderer…".into()));
            thread::sleep(Duration::from_millis(1500));

            set(Status::Working("attaching overlay…".into()));
            match proc.inject(dll) {
                Ok(()) => set(Status::Ok("attached — press Insert in game".into())),
                Err(e) => set(Status::Err(format!("attach failed: {e:?}"))),
            }
            shared.lock().unwrap().busy = false;
            worker_ctx.request_repaint();
        });
    }
}

fn configure_style(ctx: &egui::Context) {
    use egui::{Color32, Margin, Rounding, Stroke};
    let mut style = (*ctx.style()).clone();

    style.spacing.item_spacing = egui::vec2(10.0, 10.0);
    style.spacing.button_padding = egui::vec2(16.0, 9.0);
    style.spacing.window_margin = Margin::same(20.0);
    style.spacing.interact_size.y = 28.0;

    let v = &mut style.visuals;
    v.dark_mode = true;
    v.window_rounding = Rounding::same(10.0);
    v.window_fill = Color32::from_rgb(13, 15, 20);
    v.panel_fill = Color32::from_rgb(13, 15, 20);
    v.extreme_bg_color = Color32::from_rgb(9, 10, 14);
    v.override_text_color = Some(INK);
    v.window_stroke = Stroke::new(1.0_f32, CARD_BORDER);
    v.selection.bg_fill = ACCENT.linear_multiply(0.35);
    v.selection.stroke = Stroke::new(1.0_f32, ACCENT);
    v.hyperlink_color = ACCENT;

    let r = Rounding::same(7.0);
    v.widgets.noninteractive.rounding = r;
    v.widgets.noninteractive.bg_fill = CARD;
    v.widgets.noninteractive.fg_stroke = Stroke::new(1.0_f32, INK);

    v.widgets.inactive.rounding = r;
    v.widgets.inactive.bg_fill = Color32::from_rgb(32, 36, 46);
    v.widgets.inactive.weak_bg_fill = Color32::from_rgb(32, 36, 46);
    v.widgets.inactive.fg_stroke = Stroke::new(1.0_f32, INK);

    v.widgets.hovered.rounding = r;
    v.widgets.hovered.bg_fill = Color32::from_rgb(42, 47, 58);
    v.widgets.hovered.weak_bg_fill = Color32::from_rgb(42, 47, 58);
    v.widgets.hovered.bg_stroke = Stroke::new(1.0_f32, ACCENT.linear_multiply(0.6));
    v.widgets.hovered.fg_stroke = Stroke::new(1.0_f32, Color32::WHITE);

    v.widgets.active.rounding = r;
    v.widgets.active.bg_fill = ACCENT;
    v.widgets.active.weak_bg_fill = ACCENT;
    v.widgets.active.fg_stroke = Stroke::new(1.0_f32, Color32::BLACK);

    v.widgets.open.rounding = r;

    ctx.set_style(style);
}

fn draw_crystal_badge(ui: &mut egui::Ui) {
    let (rect, _) = ui.allocate_exact_size(egui::vec2(38.0, 38.0), egui::Sense::hover());
    ui.painter()
        .rect_filled(rect, egui::Rounding::same(9.0), CARD);
    ui.painter().rect_stroke(
        rect,
        egui::Rounding::same(9.0),
        egui::Stroke::new(1.0_f32, CARD_BORDER),
    );

    let c = rect.center();
    let rx = 8.5;
    let ry = 11.0;
    let pts = vec![
        egui::pos2(c.x, c.y - ry),
        egui::pos2(c.x + rx, c.y),
        egui::pos2(c.x, c.y + ry),
        egui::pos2(c.x - rx, c.y),
    ];
    ui.painter()
        .add(egui::Shape::convex_polygon(pts, ACCENT, egui::Stroke::NONE));
}

fn status_pill(ui: &mut egui::Ui, running: bool) {
    let (bg, fg, label) = if running {
        (
            GOOD.linear_multiply(0.16),
            GOOD,
            "● RUNNING",
        )
    } else {
        (
            egui::Color32::from_rgb(32, 36, 44),
            MUTED,
            "○ OFFLINE",
        )
    };
    egui::Frame::none()
        .fill(bg)
        .stroke(egui::Stroke::new(1.0_f32, fg.linear_multiply(0.45)))
        .rounding(egui::Rounding::same(12.0))
        .inner_margin(egui::Margin::symmetric(9.0, 4.0))
        .show(ui, |ui| {
            ui.label(egui::RichText::new(label).size(10.5).strong().color(fg));
        });
}

impl eframe::App for LoaderApp {
    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        let (status, busy, running) = {
            let s = self.shared.lock().unwrap();
            (s.status.clone(), s.busy, s.running)
        };
        if busy {
            ctx.request_repaint_after(Duration::from_millis(50));
        }

        egui::CentralPanel::default().show(ctx, |ui| {
            // --- header ---
            ui.horizontal(|ui| {
                draw_crystal_badge(ui);
                ui.add_space(6.0);
                ui.vertical(|ui| {
                    ui.add_space(1.0);
                    ui.label(
                        egui::RichText::new("QUARTZ")
                            .size(21.0)
                            .strong()
                            .color(INK),
                    );
                    ui.label(
                        egui::RichText::new("internal overlay loader")
                            .size(11.5)
                            .color(MUTED),
                    );
                });
            });

            ui.add_space(14.0);

            // --- game card ---
            egui::Frame::none()
                .fill(CARD)
                .stroke(egui::Stroke::new(1.0_f32, CARD_BORDER))
                .rounding(egui::Rounding::same(10.0))
                .inner_margin(egui::Margin::symmetric(14.0, 12.0))
                .show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    ui.horizontal(|ui| {
                        ui.vertical(|ui| {
                            ui.label(egui::RichText::new("Mod Arena Shooter").size(15.5).strong());
                            ui.label(
                                egui::RichText::new("Unity 6 · Direct3D 12 · Mono")
                                    .size(11.5)
                                    .color(MUTED),
                            );
                        });
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            status_pill(ui, running);
                        });
                    });

                    ui.add_space(8.0);
                    ui.separator();
                    ui.add_space(4.0);

                    match &self.game {
                        Some(path) => {
                            let display = path.to_string_lossy();
                            ui.label(
                                egui::RichText::new(format!("Target: {display}"))
                                    .size(10.5)
                                    .color(MUTED),
                            );
                        }
                        None => {
                            ui.label(
                                egui::RichText::new(
                                    "Target executable not found locally (start game manually to attach)",
                                )
                                .size(10.5)
                                .color(WARN),
                            );
                        }
                    }
                });

            ui.add_space(10.0);

            // --- DLL status ---
            ui.horizontal(|ui| match &self.dll {
                Some(_) => {
                    ui.colored_label(GOOD, "●");
                    ui.label(
                        egui::RichText::new("quartz_rs.dll ready")
                            .size(11.5)
                            .color(MUTED),
                    );
                }
                None => {
                    ui.colored_label(BAD, "✕");
                    ui.colored_label(
                        BAD,
                        egui::RichText::new("quartz_rs.dll missing — run cargo build --release")
                            .size(11.5),
                    );
                }
            });

            ui.add_space(12.0);

            // --- primary action ---
            let enabled = !busy && self.dll.is_some();
            let label = if running {
                "Attach Overlay"
            } else {
                "Launch & Attach"
            };
            let btn = egui::Button::new(
                egui::RichText::new(label)
                    .size(14.5)
                    .strong()
                    .color(egui::Color32::BLACK),
            )
            .fill(ACCENT)
            .rounding(egui::Rounding::same(9.0))
            .min_size(egui::vec2(ui.available_width(), 42.0));
            if ui.add_enabled(enabled, btn).clicked() {
                self.start(ctx);
            }

            ui.add_space(12.0);

            // --- status footer ---
            egui::Frame::none()
                .fill(egui::Color32::from_rgb(17, 19, 25))
                .stroke(egui::Stroke::new(1.0_f32, CARD_BORDER))
                .rounding(egui::Rounding::same(8.0))
                .inner_margin(egui::Margin::symmetric(12.0, 9.0))
                .show(ui, |ui| {
                    ui.set_width(ui.available_width());
                    match status {
                        Status::Idle => {
                            ui.label(
                                egui::RichText::new("Ready — press Insert in-game after attaching.")
                                    .size(11.5)
                                    .color(MUTED),
                            );
                        }
                        Status::Working(m) => {
                            ui.horizontal(|ui| {
                                ui.spinner();
                                ui.label(egui::RichText::new(m).size(11.5).color(INK));
                            });
                        }
                        Status::Ok(m) => {
                            ui.colored_label(
                                GOOD,
                                egui::RichText::new(format!("✓  {m}")).size(11.5),
                            );
                        }
                        Status::Err(m) => {
                            ui.colored_label(BAD, egui::RichText::new(format!("✕  {m}")).size(11.5));
                        }
                    }
                });
        });
    }
}

fn main() -> eframe::Result {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([440.0, 350.0])
            .with_resizable(false)
            .with_title("Quartz Loader"),
        ..Default::default()
    };
    eframe::run_native(
        "Quartz Loader",
        options,
        Box::new(|cc| {
            configure_style(&cc.egui_ctx);
            Ok(Box::new(LoaderApp::new(&cc.egui_ctx)))
        }),
    )
}
