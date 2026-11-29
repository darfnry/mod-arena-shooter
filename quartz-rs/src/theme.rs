//! Quartz crystal theme definitions and ImGui styling.
//! Ports the 7 crystal palettes and dark/light appearance model from `src/Theme.h`.

use hudhook::imgui::{self, StyleColor};

pub type Rgba = [f32; 4];

#[derive(Clone, Copy)]
pub struct ThemeDef {
    pub name: &'static str,
    pub accent: Rgba,
    pub hostile: Rgba,
    pub dummy: Rgba,
    pub mono: bool,
}

#[inline]
const fn rgb(r: u8, g: u8, b: u8) -> Rgba {
    [r as f32 / 255.0, g as f32 / 255.0, b as f32 / 255.0, 1.0]
}

#[inline]
const fn rgba(r: u8, g: u8, b: u8, a: f32) -> Rgba {
    [r as f32 / 255.0, g as f32 / 255.0, b as f32 / 255.0, a]
}

#[inline]
pub fn with_alpha(c: Rgba, alpha: f32) -> Rgba {
    [c[0], c[1], c[2], alpha.clamp(0.0, 1.0)]
}

#[inline]
fn mix(a: Rgba, b: Rgba, t: f32) -> Rgba {
    let t = t.clamp(0.0, 1.0);
    [
        a[0] + (b[0] - a[0]) * t,
        a[1] + (b[1] - a[1]) * t,
        a[2] + (b[2] - a[2]) * t,
        a[3] + (b[3] - a[3]) * t,
    ]
}

#[inline]
fn luminance(c: Rgba) -> f32 {
    0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]
}

pub const THEMES: [ThemeDef; 7] = [
    ThemeDef {
        name: "Mono",
        accent: rgb(17, 18, 23),
        hostile: rgb(255, 64, 80),
        dummy: rgb(64, 170, 255),
        mono: true,
    },
    ThemeDef {
        name: "Rose Quartz",
        accent: rgb(232, 70, 108),
        hostile: rgb(255, 72, 88),
        dummy: rgb(96, 196, 255),
        mono: false,
    },
    ThemeDef {
        name: "Garnet",
        accent: rgb(222, 44, 56),
        hostile: rgb(255, 70, 70),
        dummy: rgb(90, 170, 255),
        mono: false,
    },
    ThemeDef {
        name: "Amethyst",
        accent: rgb(140, 96, 248),
        hostile: rgb(255, 76, 104),
        dummy: rgb(90, 200, 255),
        mono: false,
    },
    ThemeDef {
        name: "Clear Quartz",
        accent: rgb(84, 186, 240),
        hostile: rgb(255, 80, 96),
        dummy: rgb(120, 236, 190),
        mono: false,
    },
    ThemeDef {
        name: "Citrine",
        accent: rgb(234, 174, 44),
        hostile: rgb(255, 78, 84),
        dummy: rgb(96, 190, 255),
        mono: false,
    },
    ThemeDef {
        name: "Aventurine",
        accent: rgb(52, 196, 126),
        hostile: rgb(255, 82, 96),
        dummy: rgb(255, 204, 90),
        mono: false,
    },
];

pub struct ThemePalette {
    pub accent: Rgba,
    pub accent_dim: Rgba,
    pub accent_hov: Rgba,
    pub on_accent: Rgba,
    pub hostile: Rgba,
    pub dummy: Rgba,
    pub prop: Rgba,
    pub bg: Rgba,
    pub sidebar: Rgba,
    pub card: Rgba,
    pub card_hi: Rgba,
    pub elem: Rgba,
    pub elem_hi: Rgba,
    pub border: Rgba,
    pub text: Rgba,
    pub muted: Rgba,
    pub good: Rgba,
    pub warn: Rgba,
    pub danger: Rgba,
    pub shadow: Rgba,
}

impl ThemePalette {
    /// Build a complete UI & ESP palette for the given crystal theme index and appearance mode.
    pub fn build(theme_idx: usize, light: bool) -> Self {
        let def = THEMES[theme_idx.min(THEMES.len() - 1)];
        let accent = if def.mono {
            if light {
                def.accent
            } else {
                rgb(240, 240, 244)
            }
        } else {
            def.accent
        };

        let on_accent = if luminance(accent) > 0.62 {
            rgb(17, 18, 23)
        } else {
            rgb(255, 255, 255)
        };

        if light {
            let bg = with_alpha(mix(rgb(247, 248, 250), accent, 0.014), 0.97);
            ThemePalette {
                accent,
                accent_dim: with_alpha(accent, 0.22),
                accent_hov: with_alpha(accent, 0.40),
                on_accent,
                hostile: def.hostile,
                dummy: def.dummy,
                prop: rgb(255, 176, 60),
                bg,
                sidebar: mix(rgb(240, 242, 247), accent, 0.025),
                card: rgb(255, 255, 255),
                card_hi: mix(rgb(236, 239, 246), accent, 0.04),
                elem: rgb(235, 238, 245),
                elem_hi: rgb(222, 226, 236),
                border: rgb(218, 222, 232),
                text: rgb(17, 18, 23),
                muted: rgb(100, 106, 120),
                good: rgb(22, 163, 74),
                warn: rgb(217, 119, 6),
                danger: rgb(225, 45, 68),
                shadow: rgba(5, 5, 7, 0.85),
            }
        } else {
            let bg = with_alpha(mix(rgb(11, 12, 16), accent, 0.015), 0.96);
            ThemePalette {
                accent,
                accent_dim: with_alpha(accent, 0.25),
                accent_hov: with_alpha(accent, 0.45),
                on_accent,
                hostile: def.hostile,
                dummy: def.dummy,
                prop: rgb(255, 176, 60),
                bg,
                sidebar: mix(rgb(15, 16, 21), accent, 0.03),
                card: mix(rgb(20, 22, 28), accent, 0.015),
                card_hi: mix(rgb(28, 30, 38), accent, 0.04),
                elem: rgb(32, 35, 44),
                elem_hi: rgb(44, 48, 60),
                border: rgb(42, 45, 56),
                text: rgb(236, 238, 242),
                muted: rgb(140, 146, 160),
                good: rgb(70, 214, 130),
                warn: rgb(240, 186, 70),
                danger: rgb(236, 72, 84),
                shadow: rgba(5, 5, 7, 0.85),
            }
        }
    }
}

/// Apply the Quartz studio style and palette colors to the ImGui context.
pub fn apply_imgui_style(ctx: &mut imgui::Context, pal: &ThemePalette) {
    let style = ctx.style_mut();
    style.window_rounding = 10.0;
    style.child_rounding = 8.0;
    style.frame_rounding = 6.0;
    style.popup_rounding = 6.0;
    style.grab_rounding = 6.0;
    style.scrollbar_rounding = 6.0;
    style.window_border_size = 1.0;
    style.child_border_size = 1.0;
    style.frame_border_size = 0.0;
    style.window_padding = [12.0, 12.0];
    style.frame_padding = [10.0, 6.0];
    style.item_spacing = [10.0, 8.0];
    style.item_inner_spacing = [8.0, 6.0];
    style.indent_spacing = 16.0;
    style.grab_min_size = 12.0;
    style.scrollbar_size = 10.0;
    style.window_title_align = [0.5, 0.5];

    style[StyleColor::Text] = pal.text;
    style[StyleColor::TextDisabled] = pal.muted;
    style[StyleColor::WindowBg] = pal.bg;
    style[StyleColor::ChildBg] = pal.card;
    style[StyleColor::PopupBg] = pal.card;
    style[StyleColor::Border] = pal.border;
    style[StyleColor::BorderShadow] = [0.0, 0.0, 0.0, 0.0];
    style[StyleColor::FrameBg] = pal.elem;
    style[StyleColor::FrameBgHovered] = pal.elem_hi;
    style[StyleColor::FrameBgActive] = pal.accent_dim;
    style[StyleColor::TitleBg] = pal.sidebar;
    style[StyleColor::TitleBgActive] = pal.sidebar;
    style[StyleColor::TitleBgCollapsed] = pal.sidebar;
    style[StyleColor::Header] = pal.accent_dim;
    style[StyleColor::HeaderHovered] = pal.accent_hov;
    style[StyleColor::HeaderActive] = pal.accent;
    style[StyleColor::Button] = pal.elem;
    style[StyleColor::ButtonHovered] = pal.elem_hi;
    style[StyleColor::ButtonActive] = pal.accent;
    style[StyleColor::CheckMark] = pal.accent;
    style[StyleColor::SliderGrab] = pal.accent;
    style[StyleColor::SliderGrabActive] = pal.accent;
    style[StyleColor::Separator] = pal.border;
    style[StyleColor::SeparatorHovered] = pal.accent_hov;
    style[StyleColor::SeparatorActive] = pal.accent;
    style[StyleColor::ScrollbarBg] = [0.0, 0.0, 0.0, 0.0];
    style[StyleColor::ScrollbarGrab] = pal.elem;
    style[StyleColor::ScrollbarGrabHovered] = pal.elem_hi;
    style[StyleColor::ScrollbarGrabActive] = pal.accent;
    style[StyleColor::PlotLines] = pal.accent;
    style[StyleColor::PlotLinesHovered] = pal.good;
    style[StyleColor::TextSelectedBg] = pal.accent_dim;
}

#[cfg(test)]
mod tests {
    use super::*;

    fn valid_rgba(c: Rgba) -> bool {
        c.iter().all(|&v| v.is_finite() && (0.0..=1.0).contains(&v))
    }

    #[test]
    fn all_themes_produce_valid_colors_in_dark_and_light() {
        for idx in 0..THEMES.len() {
            for light in [false, true] {
                let p = ThemePalette::build(idx, light);
                assert!(valid_rgba(p.accent));
                assert!(valid_rgba(p.accent_dim));
                assert!(valid_rgba(p.accent_hov));
                assert!(valid_rgba(p.on_accent));
                assert!(valid_rgba(p.hostile));
                assert!(valid_rgba(p.dummy));
                assert!(valid_rgba(p.prop));
                assert!(valid_rgba(p.bg));
                assert!(valid_rgba(p.sidebar));
                assert!(valid_rgba(p.card));
                assert!(valid_rgba(p.elem));
                assert!(valid_rgba(p.border));
                assert!(valid_rgba(p.text));
                assert!(valid_rgba(p.muted));
            }
        }
    }
}
