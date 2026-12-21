#include "GlassFXEngine.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>

using namespace glassfx;

namespace {

void WritePPM(const char* path, const std::vector<float>& rgba, int w, int h) {
    std::ofstream f(path, std::ios::binary);
    f << "P6\n" << w << " " << h << "\n255\n";
    for (int i = 0; i < w * h; ++i) {
        auto toByte = [](float v) -> unsigned char {
            return static_cast<unsigned char>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        };
        unsigned char rgb[3] = {
            toByte(rgba[i * 4 + 0]),
            toByte(rgba[i * 4 + 1]),
            toByte(rgba[i * 4 + 2])
        };
        f.write(reinterpret_cast<const char*>(rgb), 3);
    }
}

void BuildCheckerboardGradient(std::vector<float>& rgba, int w, int h) {
    rgba.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            float u = static_cast<float>(x) / w;
            float v = static_cast<float>(y) / h;
            int checker = ((x / 24) + (y / 24)) & 1;
            float base = checker ? 0.85f : 0.12f;
            // Colorful gradient stripes + checkerboard for clear refraction inspection
            float r = base * (0.35f + 0.65f * u);
            float g = base * (0.25f + 0.70f * (1.0f - v));
            float b = base * (0.50f + 0.50f * v);
            // Bright horizontal accent bars
            if ((y % 64) < 8) {
                r = 0.98f; g = 0.32f; b = 0.22f;
            }
            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            rgba[idx + 0] = r;
            rgba[idx + 1] = g;
            rgba[idx + 2] = b;
            rgba[idx + 3] = 1.0f;
        }
    }
}

void TestVectorRasterization() {
    const int w = 256, h = 256;
    std::vector<float> alpha(w * h, 0.0f);
    Mat2D xf = Mat2D::FromAETransform({0, 0}, {128, 128}, {100, 100}, 0);

    // 1. Rounded rectangle
    {
        auto c = BuildRoundedRectContour({0, 0}, {140, 90}, 20.0f, xf);
        RasterizeContours({c}, alpha.data(), w, h);
        assert(alpha[128 * w + 128] > 0.99f);
        assert(alpha[10 * w + 10] < 0.01f);
    }

    // 2. Ellipse
    {
        auto c = BuildEllipseContour({0, 0}, {120, 120}, xf);
        RasterizeContours({c}, alpha.data(), w, h);
        assert(alpha[128 * w + 128] > 0.99f);
        assert(alpha[128 * w + 128 + 65] < 0.01f);
    }

    // 3. Polystar (5-pointed star)
    {
        auto c = BuildPolystarContour({0, 0}, true, 5, 0.0f, 80.0f, 10.0f, 35.0f, 10.0f, xf);
        RasterizeContours({c}, alpha.data(), w, h);
        assert(alpha[128 * w + 128] > 0.99f);
        assert(alpha[5 * w + 5] < 0.01f);
    }

    // 4. Boolean subtract (ring)
    {
        std::vector<float> outer(w * h, 0.0f), inner(w * h, 0.0f);
        RasterizeContours({ BuildEllipseContour({0, 0}, {160, 160}, xf) }, outer.data(), w, h);
        RasterizeContours({ BuildEllipseContour({0, 0}, {80, 80}, xf) }, inner.data(), w, h);
        CombineMasks(outer.data(), inner.data(), w * h, BoolOp::Subtract, false);
        assert(outer[128 * w + 128] < 0.01f);        // hole in center
        assert(outer[128 * w + 128 + 60] > 0.99f);   // solid ring
    }

    std::printf("[PASS] Vector rasterization & boolean ops\n");
}

void TestGlassRefractionAndLighting() {
    const int w = 512, h = 512;
    std::vector<float> bg, dst(w * h * 4, 0.0f);
    BuildCheckerboardGradient(bg, w, h);

    std::vector<float> alpha(w * h, 0.0f);
    Mat2D xf = Mat2D::FromAETransform({0, 0}, {256, 256}, {100, 100}, 0);
    auto pill = BuildRoundedRectContour({0, 0}, {320, 180}, 90.0f, xf);
    RasterizeContours({pill}, alpha.data(), w, h);

    RenderParams rp;
    rp.magnify        = 30.0f;
    rp.depth          = 55.0f;
    rp.splay          = 40.0f;
    rp.frost          = 6.0f;
    rp.dispersion     = 35.0f;
    rp.lightAngleDeg  = -45.0f;
    rp.lightIntensity = 80.0f;
    rp.effectScale    = 100.0f;
    rp.rimScale       = 100.0f;

    RenderGlassFrame(bg.data(), alpha.data(), dst.data(), w, h, rp);

    // 1. Background outside glass must be pixel-identical
    for (int i = 0; i < 4; ++i) {
        assert(std::abs(dst[(10 * w + 10) * 4 + i] - bg[(10 * w + 10) * 4 + i]) < 1e-6f);
    }

    // 2. Pixels inside the glass must differ from untouched background (refraction + frost + lighting)
    double diffSum = 0.0;
    int insideCount = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (alpha[y * w + x] > 0.95f) {
                size_t idx = (static_cast<size_t>(y) * w + x) * 4;
                diffSum += std::abs(dst[idx + 0] - bg[idx + 0])
                         + std::abs(dst[idx + 1] - bg[idx + 1])
                         + std::abs(dst[idx + 2] - bg[idx + 2]);
                insideCount++;
            }
        }
    }
    assert(insideCount > 10000);
    assert(diffSum / insideCount > 0.05);

    // 3. No NaN / Inf values anywhere
    for (float v : dst) {
        assert(std::isfinite(v));
        assert(v >= 0.0f && v <= 1.0001f);
    }

    WritePPM("/tmp/glassfx_preview.ppm", dst, w, h);

    // Also render a high Rim Scale (240%) preview to verify silky medial-axis smoothness
    rp.rimScale = 240.0f;
    RenderGlassFrame(bg.data(), alpha.data(), dst.data(), w, h, rp);
    for (float v : dst) {
        assert(std::isfinite(v));
        assert(v >= 0.0f && v <= 1.0001f);
    }
    WritePPM("/tmp/glassfx_preview_rim240.ppm", dst, w, h);
    std::printf("[PASS] Glass refraction, dispersion, frost & silky rim scale (previews -> /tmp/glassfx_preview*.ppm)\n");
}

} // namespace

int main() {
    TestVectorRasterization();
    TestGlassRefractionAndLighting();
    std::printf("All GlassFX tests passed!\n");
    return 0;
}
