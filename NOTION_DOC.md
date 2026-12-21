# GlassFX Documentation

by Ryan Ziyuan Wang

> **Download**: [GlassFX v1.0.0 (macOS Apple Silicon)](https://github.com/ryanwzy-code/GlassFX/releases/latest) · **Menu**: `Effect > GlassFX > GlassFX`

---

## Table of Contents

- [Quick Overview](#quick-overview)
- [Things to be aware of 🚨](#things-to-be-aware-of-)
- [Installation](#installation)
- [Refraction](#refraction)
- [Light](#light)
- [Adjustments](#adjustments)
- [Build from Source](#build-from-source)

---

# Quick Overview

GlassFX is a native After Effects effect plugin (`GlassFX.plugin`) that renders physically inspired optical glass refraction through **Shape**, **Text**, **Mask**, and **Solid** layers.

Put it on any shape, text, masked solid, or vector layer and turn on the layer's **Adjustment Layer** switch (the half-moon icon in the timeline) — GlassFX reads the layer's exact geometry and refracts everything below through it.

The effect is organized into three main sections:

1. **Refraction** — Optical lens magnification, curved bevel depth, edge splay, frosted Gaussian diffusion, and prismatic chromatic dispersion
2. **Light** — Directional specular rim catchlight, opposite-side transmitted inner caustic glow, and Fresnel edge sheen
3. **Adjustments** — Global effect scaling and independent rim width scaling

---

# Things to be aware of 🚨

> 🚨 **Turn on the Adjustment Layer switch.** To refract the layers underneath through your shape, text, or mask, enable the layer's Adjustment Layer switch (half-moon icon) in the timeline. If the switch is off, GlassFX falls back to using the layer's own alpha channel.

> 🚨 **Install into `Plug-ins/Effects/`, not MediaCore.** Copy `GlassFX.plugin` into `/Applications/Adobe After Effects <version>/Plug-ins/Effects/`, then quit After Effects completely and reopen it.

> 💡 **Supported Shape Layer features.** Works with Rectangle (including Roundness), Ellipse, Polystar (Polygon & Star with Inner/Outer Roundness), custom Bezier Paths, nested Groups & Group Transforms, and Merge Paths (Add, Subtract, Intersect, Exclude).

---

# Installation

1. Download and unzip `GlassFX-v1.0.0-macOS-arm64.zip` from [Releases](https://github.com/ryanwzy-code/GlassFX/releases/latest).
2. Copy `GlassFX.plugin` into `/Applications/Adobe After Effects <version>/Plug-ins/Effects/`.
3. Quit After Effects completely, reopen it, and apply `Effect > GlassFX > GlassFX`.

---

# Refraction

Controls how light bends, magnifies, diffuses, and splits through the glass volume and bevel.

### Magnify
Optical lens magnification inside the glass body (`-100%` to `200%`, default `25%`). Positive values act like a convex magnifying lens; negative values act like a concave lens.

### Depth
Controls the thickness and curvature strength of the glass bevel (`0%` to `200%`, default `40%`). Higher values create stronger edge bending around the silhouette.

### Splay
Controls how far inward the curved bevel spreads and splays light across the rim (`0%` to `200%`, default `35%`).

### Frost
Gaussian blur radius applied to the refracted background (`0` to `100`, default `8`). Set to `0` for crystal-clear optical glass.

### Dispersion
Chromatic aberration along the curved glass rim (`0%` to `100%`, default `20%`). Separates red, green, and blue refraction indices for realistic prismatic edge fringing.

---

# Light

Adds directional specular highlights, opposite-edge caustic transmission, and Fresnel rim sheen.

### Light Angle
Direction of the key light source in degrees (default `-45°`). Keyframeable for animated light sweeps across the glass rim.

### Light Intensity
Overall brightness of the specular catchlight, opposite-side transmitted rim glow, and Fresnel edge highlight (`0%` to `300%`, default `60%`). Set to `0%` for pure refraction with no surface specular.

---

# Adjustments

Global scaling controls so a look transfers cleanly across resolutions and shape sizes.

### Effect Scale
Scales bevel thickness, refraction displacement, and frost radius together (`10%` to `400%`, default `100%`).

### Rim Scale
Independently widens or narrows the curved bevel rim zone (`10%` to `400%`, default `100%`) without changing frost blur.

---

# Build from Source

```bash
git clone https://github.com/ryanwzy-code/GlassFX.git
cd GlassFX
./scripts/build_mac.sh
./scripts/install_mac.sh
```

The repository includes `third_party/ae_sdk` and `shared/AE_PluginDataCompat.h`, so it compiles standalone with Apple Clang (`arm64`, C++17, `-O3`) and supports After Effects Multi-Frame Rendering (MFR).
