# UI Customization Guide

All colors, fonts, and layout constants live cleanly inside `src/ui/`.

## Theme Colors (`src/ui/theme.mm`)
| Function | Default Hex | Role |
|---|---|---|
| `primary()` | `#D0BCFF` | Active controls, switch track, radio dot, slider track |
| `primary_container()` | `#4F378B` | Active tab fill |
| `on_primary_container()` | `#EADDFF` | Active tab text |
| `surface()` | `#141218` | Base menu background |
| `surface_highest()` | `#36343B` | Cards and FPS capsule |
| `on_surface_variant()` | `#CAC4D0` | Secondary text and inactive borders |
| `outline_variant()` | `#49454F` | Dividers and inactive slider track |
| `error()` | `#F2B8B5` | Low FPS (`< 30`) and warnings |
| `fps_good()` | `#80E0A1` | FPS `>= 55` |
| `fps_medium()` | `#FFC46B` | FPS `30 .. < 55` |

## Layout Tweaks
- **Typography (`src/ui/theme.mm`):** Edit `font(Type)` (`16pt` title, `14pt` body/mono, `12pt` caption/mono).
- **FPS capsule (`src/ui/metalrtx_fps_capsule.mm`):** Edit corner radius (`12.0`), constraints (`6` / `12` pt), format string, or `55.0` / `30.0` thresholds.
- **Controls (`src/ui/metalrtx_controls.mm`):** Edit `MetalRTXSwitch` (`52×48pt`), `MetalRTXRadio` (`20×20pt`), `MetalRTXSlider` (`48pt`), or `MetalRTXTabs` (`48pt`).
- **Pack browser & settings (`src/ui/metalrtx_content.mm`):** Add new toggles, sliders, or tabs backed by `NSUserDefaults`.
