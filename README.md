# GlassFX

Optical glass refraction for Shape, Text, Mask, and Solid layers in After Effects. Menu: `Effect > GlassFX > GlassFX`.

Documentation: [GlassFX on Notion](https://app.notion.com/p/43d410167c658193b038cc532353d69f)

## Install

1. Download [`GlassFX-v1.0.0-macOS-arm64.zip`](https://github.com/ryanwzy-code/GlassFX/releases/latest/download/GlassFX-v1.0.0-macOS-arm64.zip), or open [Releases](https://github.com/ryanwzy-code/GlassFX/releases).
2. Unzip it and copy `GlassFX.plugin` into `/Applications/Adobe After Effects <version>/Plug-ins/Effects/`.
3. Quit After Effects completely, reopen it, and search for **GlassFX**.

The download is macOS Apple Silicon (arm64).

## Use

Apply **GlassFX** to any Shape, Text, Masked Solid, or Solid layer and **turn on the layer's Adjustment Layer switch** (the half-moon icon in the timeline). GlassFX reads the layer's shape geometry and refracts everything underneath through it.

Supported shapes include Rectangle (with Roundness), Ellipse, Polystar (Polygon & Star with Inner/Outer Roundness), custom Bezier Paths, nested Groups & Transforms, Merge Paths (Add, Subtract, Intersect, Exclude), Layer Masks, Text layers, and Solids.

### Refraction

- **Magnify** (`-100%` to `200%`, default `25%`): Optical lens magnification inside the glass body. Positive values magnify (convex); negative values demagnify (concave).
- **Depth** (`0%` to `200%`, default `40%`): Thickness and bending strength of the curved glass bevel.
- **Splay** (`0%` to `200%`, default `35%`): Controls how far inward the rim bevel spreads and splays refraction.
- **Frost** (`0` to `100`, default `8`): Frosted-glass Gaussian blur applied to the refracted background. Set to `0` for crystal-clear glass.
- **Dispersion** (`0%` to `100%`, default `20%`): Chromatic aberration separating R/G/B refraction indices along the curved rim.

### Light

- **Light Angle** (default `-45°`): Direction of the key light illuminating the glass rim. Keyframeable.
- **Light Intensity** (`0%` to `300%`, default `60%`): Strength of the specular catchlight, opposite-side transmitted inner rim glow, and Fresnel edge sheen.

### Adjustments

- **Effect Scale** (`10%` to `400%`, default `100%`): Global multiplier for bevel width, refraction offset, and frost radius.
- **Rim Scale** (`10%` to `400%`, default `100%`): Independently scales the width of the curved rim bevel.

## Build from source

```bash
./scripts/build_mac.sh
./scripts/install_mac.sh
```

`install_mac.sh` copies `GlassFX.plugin` into every After Effects `Plug-ins/Effects` folder on this Mac. The repo includes `third_party/ae_sdk` and `shared/AE_PluginDataCompat.h`, so a single clone builds on its own.

---

# 中文

为 After Effects 的形状图层、文字图层、蒙版和纯色图层提供光学玻璃折射效果。菜单路径：`Effect > GlassFX > GlassFX`。

说明文档：[Notion 上的 GlassFX](https://app.notion.com/p/43d410167c658193b038cc532353d69f)

## 下载安装

1. 下载 [`GlassFX-v1.0.0-macOS-arm64.zip`](https://github.com/ryanwzy-code/GlassFX/releases/latest/download/GlassFX-v1.0.0-macOS-arm64.zip)，或打开 [Releases](https://github.com/ryanwzy-code/GlassFX/releases)。
2. 解压得到 `GlassFX.plugin`，复制到 `/Applications/Adobe After Effects <版本>/Plug-ins/Effects/`。
3. 完全退出 After Effects 再打开，在效果菜单里搜索 **GlassFX**。

当前安装包是 macOS Apple Silicon（arm64）。

## 使用

把 **GlassFX** 加到任意形状图层、文字图层、带蒙版的图层或纯色图层上，并**打开该图层的调整图层开关**（时间线上的半月图标）。GlassFX 会读取图层自身的几何形状，并将下方所有画面透过该形状折射出来。

支持矩形（含圆角）、椭圆、多边形/星形（含内外圆角）、自定义贝塞尔路径、嵌套组与变换、合并路径（加/减/交集/排除）、图层蒙版、文字图层与纯色图层。

### 折射（Refraction）

- **Magnify**（`-100%`–`200%`，默认 `25%`）：玻璃主体的光学放大倍率。正值为凸透镜放大，负值为凹透镜缩小。
- **Depth**（`0%`–`200%`，默认 `40%`）：玻璃边缘倒角的厚度与折射弯折强度。
- **Splay**（`0%`–`200%`，默认 `35%`）：控制边缘折射向内部延展的曲率与散射范围。
- **Frost**（`0`–`100`，默认 `8`）：磨砂玻璃高斯模糊半径，设为 `0` 时为完全透明的清玻璃。
- **Dispersion**（`0%`–`100%`，默认 `20%`）：边缘色散，按 RGB 折射率分离产生棱镜彩边。

### 光照（Light）

- **Light Angle**（默认 `-45°`）：主光源照射角度，可打关键帧做扫光动画。
- **Light Intensity**（`0%`–`300%`，默认 `60%`）：控制主高光、对侧透射焦散亮边以及菲涅尔轮廓反光强度。

### 调整（Adjustments）

- **Effect Scale**（`10%`–`400%`，默认 `100%`）：全局缩放倒角宽度、折射位移与磨砂模糊半径。
- **Rim Scale**（`10%`–`400%`，默认 `100%`）：单独缩放玻璃边缘倒角的宽度。

## 从源码编译

```bash
./scripts/build_mac.sh
./scripts/install_mac.sh
```

`install_mac.sh` 会把 `GlassFX.plugin` 自动复制到本机所有 After Effects 的 `Plug-ins/Effects` 目录。仓库内已自带 `third_party/ae_sdk` 与 `shared/AE_PluginDataCompat.h`，单次克隆即可独立编译。
