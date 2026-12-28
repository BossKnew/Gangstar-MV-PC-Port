#include "d3d12/renderer.hpp"
#include "guest/scene_camera.hpp"
#include "guest/scene_actors.hpp"
#include "guest/reflection.hpp"
#include "guest/sea_extension.hpp"
#include <windows.h>
#include <DirectXPackedVector.h>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
void expect(bool pass, const char* what) {
    if (!pass)
        throw std::runtime_error(what);
}

constexpr wire::Matrix4 view{0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 10, -20, 30, 1};
constexpr wire::Matrix4 nearPass{1.2f, 0, 0, 0, 0, 2.1f, 0, 0, 0, 0, 1.0022247f, 1, 0, 0, -100.11124f, 0};
constexpr wire::Matrix4 farPass{1.2f, 0, 0, 0, 0, 2.1f, 0, 0, 0, 0, 3, 1, 0, 0, -180000, 0};

wire::SceneCamera testCamera() {
    guest::SceneCameraCapture capture;
    auto object = view;
    object[12] = 5000;
    capture.loadModelView(0x4ff270, object);
    capture.draw(&object, &nearPass, 0);
    expect(!capture.finish().available(), "object matrix mistaken for a camera");
    capture.loadModelView(0x50a6d1, view);
    expect(capture.worldSpace(&view) && !capture.worldSpace(&object) && !capture.worldSpace(nullptr),
           "distant lighting accepted a model transform");
    capture.draw(&view, &farPass, .4997221f);
    capture.loadModelView(0x4ff270, object);
    capture.draw(&object, &nearPass, 0);
    capture.draw(&view, &nearPass, 0);
    capture.loadModelView(0x4fe142, object); // subsequent HUD pass
    const auto c = capture.finish();
    expect(c.valid() && c.available() && c.view == view && c.projection == nearPass && c.viewDraws == 2 &&
               c.sceneDraws == 3,
           "lost original camera or near pass");
    expect(c.eye() == std::array<float, 3>{20, 10, -30}, "wrong camera translation or transpose");
    const auto p = c.unifiedProjection();
    expect(p[0] == 1.2f && p[5] == 2.1f && p[10] == 0 && p[11] == 1 && p[14] == 1 && p[15] == 0,
           "unified projection differs from reverse-Z convention");
    expect(!capture.finish().available(), "stale camera at swap");
    capture.loadModelView(0x4fe142, view);
    capture.draw(&view, &nearPass, 0);
    capture.clear();
    expect(!capture.finish().available(), "discarded color retained its camera");
    auto bad = nearPass;
    bad[0] *= 2;
    capture.draw(&view, &nearPass, 0);
    capture.draw(&view, &bad, 0);
    expect(!capture.finish().available(), "mixed field of view accepted");
    bad = farPass;
    bad[11] = -1;
    capture.draw(&view, &bad, 0);
    expect(!capture.finish().available(), "negative clip W convention accepted");

    wire::Packet packet;
    wire::begin(packet, wire::Op::swap, 4);
    const auto ok = [&] { return wire::valid(packet, wire::Op::swap, 4); };
    auto& data = packet.swap.sceneCamera;
    data = c;
    expect(ok(), "valid camera IPC rejected");
    data.view[0] = std::numeric_limits<float>::quiet_NaN();
    expect(!ok(), "non-finite camera accepted");
    data = c;
    data.view[1] = 2;
    expect(!ok(), "scaled basis accepted");
    data = c;
    data.viewDraws = data.sceneDraws + 1;
    expect(!ok(), "invalid camera counts accepted");
    return c;
}

void testReflections(bool hardware) {
    guest::SeaBounds bounds;
    expect(bounds.include({0, 0, 1}) && !bounds.large() && bounds.include({5000, 0, -50}) && bounds.large() &&
               !bounds.include({0, 0, 51}),
           "sea extent or elevation test");
    auto scale = view;
    scale[1] = 2;
    const guest::NormalTransform normals(scale);
    wire::GlossVertex packed{};
    expect(normals.encode({1, 1, 0, 1}, {.25f, .5f, 0, 2}, packed) && (packed.normal & 1023) < 65 &&
               ((packed.normal >> 10) & 1023) > 730 &&
               DirectX::PackedVector::XMConvertHalfToFloat(packed.v) == .25f,
           "inverse-transpose or UV divide");
    expect(!normals.encode({0, 0, 0, 1}, {0, 0, 0, 1}, packed) &&
               !normals.encode({1, 0, 0, 1}, {0, 0, 0, 0}, packed),
           "invalid reflection vertex");
    constexpr wire::Matrix4 oceanView{1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, -180, 0, 1};
    const wire::SceneCamera camera{oceanView, nearPass, 4, 1};
    const wire::Swap swap{wire::Phase::story, 0, {}, 1, camera};
    gpu::Renderer renderer(!hardware, hardware, false, gpu::Renderer::Mode::movie);
    renderer.loading(true, false);
    constexpr wire::Display mode{640, 480};
    wire::Graphics options{wire::AntiAliasing::off};
    std::vector<uint32_t> pixels(mode.w * mode.h);
    // A white base texture and a BC3 environment map with a red highlight.
    std::vector<uint8_t> map(128 * 4);
    for (size_t i = 0; i < map.size(); i += 16) {
        map[i] = 255;
        map[i + 9] = 0x30;
    }
    wire::UiBatch b{};
    b.layer = wire::Layer::scene;
    b.texture = b.revision = b.w = b.h = 1;
    b.mode = 5;
    b.vertexCount = b.indexCount = 4;
    b.indices = {0, 1, 2, 3};
    b.writeMask = 15;
    b.depthFunc = 2;
    b.x1 = mode.w;
    b.y1 = mode.h;
    const guest::NormalTransform basis(oceanView);
    // A grazing paint normal reflects the wall to the right of the car.
    for (unsigned i = 0; i < 4; ++i)
        expect(basis.encode({1.f, -.035f, 0, 1}, {.5f, .5f, 0, 1}, b.gloss[i]), "paint normal");
    const uint8_t white[]{255};
    bool baseCached = false, glossCached = false;
    auto quad = [&](float distance, float ndc, uint32_t color, wire::Reflector type) {
        b.reflector = options.enhancements.reflections ? type : wire::Reflector::none;
        b.blend = b.depthWrite = type == wire::Reflector::sea ? 0u : 1u;
        b.environment = {};
        std::span<const uint8_t> upload;
        if (b.reflector == wire::Reflector::vehicle) {
            if (!glossCached)
                upload = map;
            b.environment = {2, 1, 128, 4, UINT(upload.size())};
            glossCached = true;
        } else if (!baseCached) {
            upload = white;
            baseCached = true;
        }
        b.dataBytes = UINT(upload.size());
        for (unsigned i = 0; i < 4; ++i)
            b.vertices[i] = {i & 1 ? distance : -distance,
                             i & 2 ? -distance : distance,
                             ndc * distance,
                             distance,
                             0,
                             0,
                             color};
        renderer.drawUi(b, upload);
    };
    auto draw = [&](bool enable, uint32_t wall, bool withCamera, float distance = 3200.f) {
        options.enhancements.reflections = enable;
        renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
        b.x0 = b.y0 = 0;
        b.x1 = mode.w;
        b.y1 = mode.h;
        quad(distance, .9f, wall, wire::Reflector::none);
        // The paint fallback samples near x=390. Keep it neutral so only
        // a real ray hit (around x=435) can follow the changing wall color.
        b.x0 = 360;
        b.x1 = 408;
        quad(distance - 10, .85f, 0xff202020, wire::Reflector::none);
        b.x0 = 0;
        b.x1 = mode.w;
        b.y0 = 244;
        quad(700, .6f, 0xff202020, wire::Reflector::sea);
        b.x0 = 144;
        b.x1 = 240;
        b.y0 = 160;
        b.y1 = 240;
        quad(500, .4f, 0xff202020, wire::Reflector::vehicle);
        b.x0 = 300;
        b.x1 = 340;
        b.y0 = 350;
        b.y1 = 380;
        quad(200, .2f, 0xff101010, wire::Reflector::none);
        renderer.clear({0x100, 0, 1, {}, mode, options}, false); // Late HUD depth clear.
        renderer.finishUI(pixels, withCamera ? swap : wire::Swap{});
        expect(renderer.sceneFrame().reflected == (enable && withCamera), "reflection dispatch");
        expect(pixels[360 * mode.w + 320] == 0xff101010, "foreground over water was reflected");
        return std::array{pixels[210 * mode.w + 190], pixels[360 * mode.w + 450], pixels[360 * mode.w + 536]};
    };
    constexpr uint32_t green = 0xff00ff00, blue = 0xffff0000;
    auto original = draw(false, green, true);
    auto paint = draw(true, green, false);
    expect((paint[0] & 255) > (original[0] & 255) && paint[1] == original[1], "environment fallback");
    for (const auto aa : wire::Graphics::aaModes) {
        options.aa = aa;
        const auto greenFrame = draw(true, green, true);
        const auto blueFrame = draw(true, blue, true);
        std::printf("Reflections AA %u: paint %08x -> %08x, sea %08x -> %08x\n",
                    unsigned(aa), greenFrame[0], blueFrame[0], greenFrame[1], blueFrame[1]);
        for (unsigned i = 0; i < 2; ++i) {
            const auto greenChannel = (greenFrame[i] >> 8) & 255, blueChannel = (blueFrame[i] >> 16) & 255;
            expect(greenChannel > 45 && blueChannel > 45 && greenChannel > ((blueFrame[i] >> 8) & 255) + 12 &&
                       blueChannel > ((greenFrame[i] >> 16) & 255) + 12,
                   i ? "sea missed reflected wall" : "paint missed reflected wall");
        }
    }
    options.aa = wire::AntiAliasing::off;
    // An oblique ray needs more than 950 m of travel to reach a skyline
    // at 890 m in view Z. Check that it still sees the full reflection.
    const auto distant = draw(true, green, true, 89000.f);
    expect(((distant[2] >> 8) & 255) > 85, "oblique water ray cut off the skyline");
    expect(draw(false, green, true) == original, "reflections survived OFF");
    // Simulate a turn where the original renderer submits sky and a bank,
    // but no water triangles. Only the exposed lower sky can become water.
    auto backdrop = [&](wire::Display size) {
        auto sky = b;
        sky.reflector = wire::Reflector::none;
        sky.environment = {};
        sky.texture = UINT32_MAX;
        sky.dataBytes = 1;
        sky.x0 = sky.y0 = 0;
        sky.x1 = size.w;
        sky.y1 = size.h;
        sky.mode = 4;
        sky.vertexCount = 20;
        sky.indexCount = 6;
        sky.indices = {0, 1, 2, 2, 1, 3};
        for (unsigned i = 0; i < sky.vertexCount; ++i)
            sky.vertices[i] = {i & 1 ? 90000.f : -90000.f, i & 2 ? -90000.f : 90000.f, 89999.f,
                               90000.f, 0, 0, 0xff202020};
        return sky;
    };
    auto gap = [&](uint32_t wall, bool enabled, bool withCamera) {
        options.enhancements.reflections = enabled;
        renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
        renderer.drawUi(backdrop(mode), white);
        b.x0 = 0;
        b.x1 = mode.w;
        b.y0 = 12;
        b.y1 = 240;
        quad(3200, .8f, wall, wire::Reflector::none);
        b.x0 = 300;
        b.x1 = 340;
        b.y0 = 350;
        b.y1 = 380;
        quad(200, .2f, 0xff101010, wire::Reflector::none);
        renderer.finishUI(pixels, withCamera ? swap : wire::Swap{});
        expect(pixels[360 * mode.w + 320] == 0xff101010 && pixels[5 * mode.w + 450] == 0xff202020,
               "missing sea covered the bridge or the sky");
        return pixels[360 * mode.w + 450];
    };
    for (auto aa : wire::Graphics::aaModes) {
        options.aa = aa;
        const auto without = gap(green, false, true);
        const auto a = gap(green, true, true);
        const auto b2 = gap(blue, true, true);
        expect(((a >> 8) & 255) > ((b2 >> 8) & 255) + 12 && ((b2 >> 16) & 255) > ((a >> 16) & 255) + 12,
               "culled sea lost its reflected bank");
        expect(gap(green, true, false) == without, "filled sea without a camera");
    }
    // Remove an entire visible ocean draw between two views. A saturated
    // sunset must not replace the blue tile below the horizon.
    std::vector<uint8_t> ocean(512 * 512);
    for (size_t i = 0; i < ocean.size(); i += 16) {
        ocean[i] = 255;
        ocean[i + 8] = 0x96;
        ocean[i + 9] = 0x3c;
    }
    auto coast = [&](bool mesh) {
        renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
        auto sky = backdrop(mode);
        for (auto& v : sky.vertices)
            v.color = 0xff4080ff;
        renderer.drawUi(sky, white);
        if (mesh) {
            auto water = sky;
            water.reflector = wire::Reflector::sea;
            water.texture = 7;
            water.w = water.h = 512;
            water.format = wire::ImageFormat::bc3;
            water.dataBytes = UINT(ocean.size());
            water.vertexCount = 4;
            water.repeat = 3;
            water.depthWrite = water.blend = 0;
            for (unsigned i = 0; i < 4; ++i) {
                const float x = i & 1 ? 5000.f : -5000.f, y = i & 2 ? 400.f : 8000.f;
                water.vertices[i] = {x * nearPass[0], -180 * nearPass[5], .6f * y,   y,
                                     y / 4700.f,      x / 4700.f,         0xffffffff};
            }
            renderer.drawUi(water, ocean);
        }
        renderer.finishUI(pixels, swap);
        expect(pixels[80 * mode.w + 450] == 0xff4080ff, "ocean changed the upper sky");
        return pixels[460 * mode.w + 450];
    };
    for (auto aa : wire::Graphics::aaModes) {
        options.aa = aa;
        const auto visible = coast(true), missing = coast(false);
        std::printf("Sea cull AA %u: %08x -> %08x\n", unsigned(aa), visible, missing);
        expect(((missing >> 16) & 255) > (missing & 255) + 50, "sky gradient leaked into water");
        for (int shift : {0, 8, 16})
            expect(std::abs(int(visible >> shift & 255) - int(missing >> shift & 255)) <= 12,
                   "ocean tint jumped when the last sector disappeared");
    }
    options.enhancements.ssao = options.enhancements.bloom = 1;
    options.aa = wire::AntiAliasing::msaa;
    auto combined = draw(true, green, true);
    expect(renderer.sceneFrame().ssao && renderer.sceneFrame().bloom && (combined[0] & 0xff00) > 0x3000 &&
               (combined[2] & 0xff00) > 0x3000,
           "MSAA post-processing lost the reflection output");

    // Compare the native path against the synchronous motion-vector path.
    // Use paint rather than animated water for a deterministic pixel check.
    const wire::Display output = hardware ? wire::Display{2560, 1440} : mode;
    options.anisotropy = 16;
    options.enhancements.fog = options.enhancements.dynamicShadows = 1;
    auto scene = [&](bool paintCar, std::span<uint32_t> readback) {
        renderer.clear({0x4100, 0, 1, {}, output, options}, false);
        b.x0 = b.y0 = 0;
        b.x1 = output.w;
        b.y1 = output.h;
        quad(3200, .9f, green, wire::Reflector::none);
        b.x0 = output.w / 4;
        b.y0 = output.h / 3;
        b.x1 = output.w / 2;
        b.y1 = output.h / 2;
        b.caster = wire::Caster::vehicle;
        quad(500, .4f, 0xff202020, paintCar ? wire::Reflector::vehicle : wire::Reflector::none);
        b.caster = wire::Caster::none;
        renderer.finishUI(readback, swap);
        const auto& info = renderer.sceneFrame();
        expect(info.reflected == paintCar && info.ssao && info.bloom && info.fog && info.shadows,
               "missing effect during native rendering");
    };
    std::vector<uint32_t> reference(size_t(output.w) * output.h), actual(reference.size());
    std::vector<float> depth(reference.size()), nativeDepth(reference.size());
    for (auto aa : {wire::AntiAliasing::smaa, wire::AntiAliasing::msaa}) {
        options.aa = aa;
        renderer.loading(true, true);
        scene(true, reference);
        renderer.readSceneDepth(depth);
        renderer.loading(true, false);
        for (unsigned i = 0; i < 6; ++i)
            scene(i % 2 == 0, {});
        scene(true, actual);
        renderer.readSceneDepth(nativeDepth);
        expect(reference == actual && nativeDepth == depth, "native rendering changed scene color or depth");
        renderer.loading(true, true);
        scene(true, actual);
        expect(reference == actual, "returning to motion capture changed the image");
        std::printf("%s %ux%u: identical native and capture color/depth\n",
                    aa == wire::AntiAliasing::smaa ? "SMAA" : "MSAA", output.w, output.h);
    }

    if (!hardware)
        return;
    // The distant panorama is alpha blended over the sky. Two white and
    // two black columns per BC3 block expose shimmer at subpixel offsets.
    constexpr wire::Display screen{1280, 720};
    std::vector<uint8_t> stripes(1024 * 1024);
    for (size_t i = 0; i < stripes.size(); i += 16) {
        stripes[i] = stripes[i + 8] = stripes[i + 9] = 255;
        std::fill_n(&stripes[i + 12], 4, uint8_t{0x50});
    }
    std::vector<uint32_t> previous(screen.w * screen.h), current(previous.size());
    auto sky = backdrop(screen);
    sky.instance = 42; // The sky shell stays fixed on screen even during a turn.
    auto skyline = sky;
    skyline.texture = 3;
    skyline.format = wire::ImageFormat::bc3;
    skyline.w = skyline.h = 1024;
    skyline.linear = 1;
    skyline.depthRange = {.4997221f, 1};
    skyline.depthFunc = 4;
    skyline.blend = skyline.depthWrite = 0;
    skyline.y1 = screen.h / 2;
    skyline.vertexCount = 4;
    for (unsigned i = 0; i < 4; ++i) {
        auto& v = skyline.vertices[i];
        v.z = .6f * v.w;
        v.u = i & 1 ? 1.f : 0.f;
        v.v = i & 2 ? 1.f : 0.f;
        v.color = 0xffb0b0b0;
    }
    options = {};
    options.enhancements.reflections = 1;
    for (auto method : wire::providers) {
        if (!renderer.capabilities().sr(method))
            continue;
        options.sr = method;
        auto frame = [&](float pan, bool upload) {
            renderer.clear({0x4100, 0, 1, {}, screen, options}, false);
            sky.dataBytes = UINT(upload);
            renderer.drawUi(sky, {white, sky.dataBytes});
            skyline.dataBytes = upload ? UINT(stripes.size()) : 0;
            renderer.drawUi(skyline, {stripes.data(), skyline.dataBytes});
            // The left half has a sea mesh. The right relies on gap filling.
            b.x0 = 0;
            b.y0 = screen.h / 2;
            b.x1 = screen.w / 2;
            b.y1 = screen.h;
            quad(700, .6f, 0xff202020, wire::Reflector::sea);
            b.x0 = 600;
            b.x1 = 680;
            b.y0 = 480;
            quad(200, .2f, 0xff101010, wire::Reflector::none);
            auto moved = swap;
            moved.sceneCamera.view[12] += pan;
            renderer.finishUI(current, moved);
            expect(renderer.sceneFrame().upscaled && renderer.sceneFrame().reflected, "SR sea not rendered");
        };
        auto difference = [&](unsigned y) {
            unsigned sum = 0;
            for (unsigned x = 128; x < 512; ++x) {
                const auto i = y * screen.w + x;
                sum += std::abs(int(current[i] & 255) - int(previous[i] & 255));
            }
            return double(sum) / 384;
        };
        double facade = 0, sea = 0;
        for (unsigned i = 0; i < 54; ++i) {
            frame(0, !i);
            if (i >= 18) {
                facade += difference(200);
                sea += difference(372);
            }
            current.swap(previous);
        }
        std::printf("%s mean frame delta: skyline %.3f, water %.3f\n", wire::providerNames[method],
                    facade / 36, sea / 36);
        expect(facade / 36 < 4 && sea / 36 < 4, "unstable SR skyline or distant sea");
        // A flat color or a missing reflection would also pass the delta check.
        auto contrast = [&](unsigned y) {
            unsigned low = 255, high = 0;
            for (unsigned x = 128; x < 512; ++x) {
                const auto value = previous[y * screen.w + x] & 255;
                low = std::min(low, value);
                high = std::max(high, value);
            }
            return high - low;
        };
        expect(contrast(200) > 40 && contrast(372) > 5, "SR lost the panorama or its reflection");
        frame(5, false);
        const auto& info = renderer.sceneFrame();
        depth.resize(size_t(info.width) * info.height);
        std::vector<uint32_t> motion(depth.size());
        renderer.readSceneDepth(depth);
        renderer.readSceneMotion(motion);
        const unsigned y = 3 * info.height / 4;
        const float z = (2 * (y + .5f - info.jitterY) / info.height - 1) / (nearPass[5] * 180);
        for (unsigned x : {info.width / 4, 3 * info.width / 4}) {
            const auto i = y * info.width + x;
            const auto dx = DirectX::PackedVector::XMConvertHalfToFloat(uint16_t(motion[i]));
            expect(std::abs(depth[i] - z) < 1.e-7f &&
                       std::abs(dx + 5 * nearPass[0] * info.width * .5f * z) < .01f,
                   "SR reprojected the geometry behind water");
        }
        expect(depth[y * info.width + info.width / 2] == 1.f / 200 &&
                   std::abs(depth[info.width * 50 + 100] - 1.f / 90000) < 1.e-8f,
               "water depth leaked into the foreground or sky");
        const auto skyMotion =
            DirectX::PackedVector::XMConvertHalfToFloat(uint16_t(motion[info.width * 50 + 100]));
        expect(std::abs(skyMotion + 5 * nearPass[0] * info.width * .5f / 90000) < .001f,
               "static sky shell masked the panorama's motion");
        frame(5000, false);
        renderer.readSceneMotion(motion);
        expect(!info.previous.available() && !motion[y * info.width + info.width / 4],
               "water motion survived a camera cut");
    }
}

void testCoverage(bool hardware) {
    constexpr wire::Display mode{640, 480};
    const wire::Swap swap{wire::Phase::story, 0, {}, 1, {view, nearPass, 1, 1}};
    gpu::Renderer renderer(!hardware, hardware, false, gpu::Renderer::Mode::movie);
    renderer.loading(true, false);
    std::vector<uint32_t> pixels(mode.w * mode.h);
    wire::UiBatch quad{};
    quad.texture = quad.w = quad.h = quad.revision = 1;
    quad.dataBytes = 4;
    quad.format = wire::ImageFormat::rgba;
    quad.mode = 5;
    quad.vertexCount = quad.indexCount = 4;
    quad.indices = {0, 1, 2, 3};
    quad.x1 = mode.w;
    quad.y1 = mode.h;
    quad.writeMask = 15;
    quad.blend = quad.depthWrite = 1;
    quad.depthFunc = 2;
    quad.alphaRef = .4f;
    quad.alphaFunc = 5;
    expect(!quad.coverageCandidate(), "A2C on HUD");
    quad.layer = wire::Layer::scene;
    expect(quad.coverageCandidate(), "missing cutout");
    quad.blend = 0;
    expect(!quad.coverageCandidate(), "A2C on blended surface");
    quad.blend = 1;
    quad.depthWrite = 0;
    expect(!quad.coverageCandidate(), "A2C without depth writes");
    quad.depthWrite = 1;
    quad.alphaFunc = 0;
    expect(!quad.coverageCandidate(), "A2C on opaque scene");
    quad.alphaFunc = 5;
    const uint8_t texel[] = {255, 255, 255, 128};
    for (unsigned i = 0; i < 4; ++i)
        quad.vertices[i] = {i & 1 ? 100.f : -100.f, i & 2 ? -100.f : 100.f, 50, 100, 0, 0, 0xffffffff};
    using AA = wire::AntiAliasing;
    wire::Graphics options{AA::msaa};
    auto draw = [&] {
        const auto count = renderer.coverageBatches();
        renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
        renderer.drawUi(quad, {texel, quad.dataBytes});
        quad.dataBytes = 0;
        renderer.finishUI(pixels, swap);
        expect(renderer.coverageBatches() == count + (options.samples() == 4 && quad.coverageCandidate()),
               "wrong coverage pipeline");
        return int(pixels[240 * 640 + 320] & 255);
    };
    const int partial = draw();
    expect(partial > 0 && partial < 255, "MSAA did not resolve partial alpha coverage");
    quad.alphaRef = .6f;
    expect(draw() == 0, "A2C bypassed native alpha test");
    quad.alphaRef = .4f;
    quad.alphaFunc = 0;
    expect(draw() == 255, "coverage state leaked to opaque draw");
    quad.alphaFunc = 5;
    options.enhancements.reflections = 1;
    expect(draw() == partial, "MRT changed MSAA coverage");
    std::vector<float> depth(pixels.size());
    renderer.readSceneDepth(depth);
    expect(std::abs(depth[240 * 640 + 320] - .01f) < 1.e-6f,
           "native depth-only resolve lost a partially covered foreground");
    options.enhancements.reflections = 0;
    for (auto aa : {AA::off, AA::smaa}) {
        options.aa = aa;
        expect(draw() == 255, "A2C applied without MSAA");
    }
    options.aa = AA::msaa;
    expect(draw() == partial, "A2C did not return with MSAA");
    std::printf("MSAA 4x cutout: 255 -> %d; alpha test retained\n", partial);
}

void testExtendedSea() {
    using Sea = guest::SeaExtension;
    wire::UiBatch batch{};
    batch.layer = wire::Layer::scene;
    batch.reflector = wire::Reflector::sea;
    batch.depthFunc = 2;
    batch.writeMask = 7;
    batch.dataBytes = 256;
    batch.vertexCount = 4;
    std::array<Sea::Point, 4> p{};
    for (int i = 0; i < 4; ++i) {
        const float x = Sea::east - (i & 1 ? 10000.f : 0.f), y = (i & 2 ? -10000.f : 0.f);
        p[i] = {x, y, 0, 1};
        batch.vertices[i] = {0, 0, 0, 0, x / 1000 + 2, y / 2000 - 3, 0x60987654u};
    }
    auto extend = [&](wire::UiBatch& b, wire::Matrix4 projection) {
        return Sea::build(b, p, view, projection, false,
                          [](const wire::Matrix4*, Sea::Point pos) { return pos; });
    };
    auto sea = batch;
    auto distant = farPass;
    distant[14] *= 4;
    expect(extend(sea, distant) && sea.indexCount == 24 && sea.vertexCount == 16 && !sea.dataBytes &&
               sea.reflector == wire::Reflector::sea && !sea.depthWrite,
           "four sea strips and texture reuse");
    for (uint32_t i = 0; i < sea.vertexCount; ++i) {
        const auto& v = sea.vertices[i];
        expect((v.x <= Sea::west || v.x >= Sea::east || v.y <= Sea::south || v.y >= Sea::north) &&
                   v.color == 0x60987654u && std::abs(v.u - v.x / 1000 - 2) < .001f &&
                   std::abs(v.v - v.y / 2000 + 3) < .001f,
               "sea covered land or broke wave coordinates");
    }
    sea = batch;
    expect(!extend(sea, nearPass), "extended an invisible horizon");
    sea = batch;
    sea.vertices[2].u += 5;
    expect(!extend(sea, distant), "non-affine UV accepted");
    p[0][2] = 50;
    expect(!extend(batch, distant), "raised surface extended");
    p[0][2] = 0;
    for (auto& v : p)
        v[0] -= 50000;
    expect(!extend(batch, distant), "interior surface extended");
}

void testShoreFoam() {
    using guest::CitySun;
    wire::UiBatch strip{};
    strip.layer = wire::Layer::scene;
    strip.mode = strip.depthFunc = 4;
    strip.writeMask = 15;
    strip.format = wire::ImageFormat::bc3;
    strip.w = strip.h = 256;
    strip.repeat = 3;
    strip.vertexCount = 4;
    for (unsigned i = 0; i < strip.vertexCount; ++i) {
        strip.vertices[i].u = (i & 1) ? 3.56f : -1.1f;
        strip.vertices[i].v = (i & 2) ? .96f : -.03f;
    }
    expect(CitySun::shoreFoam(strip), "beach foam missed");
    for (unsigned i = 0; i < strip.vertexCount; ++i)
        strip.vertices[i].v += 2.75f;
    expect(CitySun::shoreFoam(strip), "animated foam lost lighting as UVs scrolled");
    strip.vertices[2].v += 1;
    expect(!CitySun::shoreFoam(strip), "foam lighting on a repeating surface");
    strip.vertices[2].v -= 1;
    strip.reflector = wire::Reflector::sea;
    expect(!CitySun::shoreFoam(strip), "foam lighting on reflected water");
    strip.reflector = wire::Reflector::none;
    strip.w = strip.h = 512;
    expect(!CitySun::shoreFoam(strip), "foam lighting on tiled sea");
    strip.w = strip.h = 256;
    strip.blend = 3;
    expect(!CitySun::shoreFoam(strip), "foam lighting on an additive light");
    strip.blend = 0;
    strip.layer = wire::Layer::overlay;
    expect(!CitySun::shoreFoam(strip), "foam lighting on the HUD");
    strip.layer = wire::Layer::scene;
    for (unsigned i = 0; i < strip.vertexCount; ++i)
        strip.vertices[i].u = float(i & 1);
    expect(!CitySun::shoreFoam(strip), "foam lighting on a sprite");

    CitySun sun{{.212f, .196f, .412f, 1}, {.44f, .70f, .91f, 1}, {-.48f, -.795f, .37f, 0}};
    constexpr uint32_t white = 0x91ffffff;
    const auto foam = [&](unsigned minutes) {
        return sun.shadeFoam(white, guest::SceneActors::nightAmount(minutes * 60000));
    };
    const auto full = foam(0);
    expect(foam(6 * 60 + 15) == white && foam(17 * 60 + 45) == white && foam(19 * 60 + 15) == full &&
               foam(4 * 60 + 45) == full && foam(5 * 60 + 30) == foam(18 * 60 + 30) &&
               (full & 255) < (foam(5 * 60 + 30) & 255) && (foam(5 * 60 + 30) & 255) < 255 &&
               (full >> 24) == (white >> 24) && ((full >> 16) & 255) > (full & 255),
           "foam lost its tint, day colour, alpha or continuous dusk/dawn transition");
}

void testActors() {
    struct World {
        std::unordered_map<uint32_t, uint32_t> words;
        bool tryRead(uint64_t p, void* out, size_t n) const {
            if (p > UINT32_MAX || !words.contains(uint32_t(p)) || n > sizeof(uint32_t))
                return false;
            std::memcpy(out, &words.at(uint32_t(p)), n);
            return true;
        }
    } world;
    // Player is separate from the two linked world objects. Each root
    // has a mesh child. The player also owns an original shadow decal.
    world.words = {
        {0x68551c, 0x1000}, {0x63e174, 0x2000}, {0x689ea8, 0x3000}, {0x141c, 0x4000},   {0x400c, 0x5000},
        {0x4024, 1},        {0x5024, 2},        {0x2001, 8},        {0x2002, 3},        {0x3014, 0x6000},
        {0x4010, 0x7000},   {0x5010, 0x8000},   {0x60fc, 0x9000},   {0x61d8, 0x6200},   {0x71d8, 0x7200},
        {0x81d8, 0x8200},   {0x62d8, 0x6000},   {0x72d8, 0x7000},   {0x82d8, 0x8000},   {0x83d8, 0x8400},
        {0x84d8, 0x8500},   {0x85d8, 0x8200},   {0x86d8, 0x8700},   {0x87d8, 0x8200},   {0x6000, 0x668a5c},
        {0x7000, 0x668a5c}, {0x8000, 0x668a5c}, {0x8500, 0x668ffc}, {0x6200, 0x668ffc}, {0x7200, 0x668ffc},
        {0x8200, 0x668ffc}, {0x8400, 0x668ffc}, {0x6100, 0x669cbc}, {0x7100, 0x669cbc}, {0x8100, 0x669cbc},
        {0x8300, 0x6648bc}, {0x8600, 0x6648bc}, {0x8700, 0x123456}, {0x8800, 0x6648bc}, {0x88d8, 0x6200},
        {0x32f4, 0xa000},   {0xa0d8, 0x6000},   {0xb0d8, 0xb000}};
    guest::SceneActors actors;
    auto classify = [&](uint32_t mesh, bool decal = false, bool normals = true, uint32_t blend = 1,
                        uint32_t alpha = 0, uint32_t mode = 4) {
        world.words[0x909c] = mesh;
        wire::UiBatch batch{};
        batch.depthFunc = 4;
        batch.mode = mode;
        batch.alphaFunc = alpha;
        batch.blend = blend;
        batch.depthWrite = !decal;
        batch.writeMask = 7;
        const auto skip = actors.classify(world, batch, normals);
        return std::pair{batch.caster, skip};
    };
    using C = wire::Caster;
    expect(classify(0x8300, false, false).first == C::none && classify(0x8800).first == C::none &&
               classify(0x8600).first == C::none && classify(0x8700).first == C::none,
           "objective, accessory or unrelated subtree cast a shadow");
    expect(classify(0x8300, false, true, 3).first == C::none &&
               classify(0x8300, false, true, 1, 5).first == C::none &&
               classify(0x8300, false, true, 1, 0, 5).first == C::none &&
               classify(0x8300, true).first == C::none,
           "light, cutout, billboard or transparent batch cast a shadow");
    expect(!classify(0xa000, true).second, "hidden owner lost its fallback shadow");
    expect(classify(0x6100).first == C::person && classify(0x7100).first == C::person &&
               classify(0x8100).first == C::vehicle && classify(0x8300).first == C::vehicle,
           "missing player, pedestrian or vehicle");
    expect(classify(0xa000, true).second, "duplicate player contact shadow");
    expect(classify(0xb000).first == C::none, "unrelated cyclic tree cast a shadow");
    // Both the actor and its shadow share one envelope. The contact
    // disappears only if a replacement dynamic shadow was submitted.
    using namespace std::chrono;
    auto now = steady_clock::time_point{};
    actors.fades.advance(true, now);
    actors.fades.born(0x5000);
    auto advance = [&](int ticks) {
        for (int i = 0; i < ticks; ++i)
            actors.fades.advance(true, now += milliseconds(100));
    };
    advance(5);
    actors.clear();
    wire::UiBatch fading{};
    world.words[0x909c] = 0x8300;
    expect(!actors.classify(world, fading, true, false) && fading.caster == C::none &&
               std::abs(fading.opacity - .5f) < .001f,
           "NPC fade depended on dynamic shadows");
    world.words[0x909c] = 0x6100;
    actors.classify(world, fading, true);
    expect(fading.opacity == 1, "NPC fade affected the player");
    advance(6);
    expect(actors.fades.deferRemoval(0x5000), "abrupt removal");
    advance(2);
    expect(actors.fades.opacity(0x5000) < .9f, "no fade out");
    advance(4);
    expect(actors.fades.opacity(0x5000) == 1, "abandoned removal did not recover");
    for (int i = 0; i < 10; ++i) {
        expect(actors.fades.deferRemoval(0x5000), "premature removal");
        advance(1);
    }
    expect(!actors.fades.deferRemoval(0x5000) && actors.fades.opacity(0x5000) == 1,
           "expired fade was retained");
    actors.fades.born(0x4000);
    actors.fades.advance(false, now);
    expect(actors.fades.opacity(0x4000) == 1, "disabled fade persisted");
    world.words[0x949a60] = 0xc000;
    world.words[0xc0d8] = 0xc100;
    world.words[0xc148] = 0x40800000; // +4.0
    wire::SceneCamera camera{};
    guest::SceneActors::sky(world, camera);
    expect(camera.celestial == std::array{0.f, 0.f, 1.f, 1.f}, "sky anchor");
    world.words[0x949a64] = 0xc000;
    world.words.erase(0x949a60);
    guest::SceneActors::sky(world, camera);
    expect(camera.celestial[3] == -1, "moon anchor");
    auto night = [](unsigned hour) { return guest::SceneActors::nightAmount(hour * 3600000); };
    expect(night(12) == 0 && night(0) == 1 && night(18) > 0 && night(18) < night(19) &&
               night(5) == night(19) && night(7) == 0,
           "city lights did not follow dawn and dusk");
    wire::UiBatch city{};
    city.w = 512;
    city.mode = city.depthFunc = 4;
    city.blend = 3;
    world.words[0x909c] = 0x8300;
    actors.city(world, city);
    expect(city.cityLight == wire::CityLight::none, "objective glow mistaken for street lamp");
    world.words[0x909c] = 0xd000;
    world.words[0xd000] = 0x656b7c;
    actors.city(world, city);
    expect(city.cityLight == wire::CityLight::lamp, "static street lamp missing");
    city = {};
    city.w = 128;
    city.mode = city.depthFunc = 4;
    city.blend = city.depthWrite = 1;
    expect(actors.city(world, city, true) == 1 && city.cityLight == wire::CityLight::none,
           "night road missing or classified as a window");
    auto cutout = city;
    cutout.layer = wire::Layer::scene;
    cutout.texture = 25;
    cutout.depthFunc = 2;
    cutout.alphaFunc = 5;
    cutout.alphaRef = .5f;
    cutout.writeMask = 15;
    expect(actors.city(world, cutout, true) == 1 && cutout.coverageCandidate() &&
               cutout.alphaRef == .5f && cutout.cityLight == wire::CityLight::none,
           "static leaves lost night lighting or alpha coverage");
    expect(!actors.city(world, cutout) && cutout.cityLight == wire::CityLight::none,
           "double lighting on a night atlas");
    cutout.alphaFunc = 0;
    expect(!actors.city(world, cutout, true), "non-cutout LESS draw shaded as foliage");
    cutout.alphaFunc = 5;
    cutout.blend = 0;
    expect(!actors.city(world, cutout, true), "transparent effect shaded as foliage");
    cutout.blend = 1;
    world.words[0x909c] = 0x8300;
    expect(!actors.city(world, cutout, true), "cutout lighting leaked onto a mission object");
    world.words[0x909c] = 0xd000;
    guest::CitySun sun{{.2f, .2f, .4f, 1}, {.2f, .4f, .2f, 1}, {0, 0, 1, 0}};
    expect(sun.valid() && sun.shade(0x7fffffff, {0, 0, 127}, 1) == 0x7f999966 &&
               sun.shade(0x7fffffff, {0, 0, -127}, 1) == 0x7f663333 &&
               sun.shade(0x7fffc080, {0, 0, 127}, 0) == 0x7fffc080,
           "city normal, day colour or alpha lost");
    const auto invalid = std::numeric_limits<float>::quiet_NaN();
    expect(sun.cutoutLight().shadeFloat(0x7fffffff, {0, 0, 1}, 1) == sun.shade(0x7fffffff, {0, 0, 127}, 1) &&
               sun.shadeFloat(0x7fffffff, {0, 0, invalid}, 1) == sun.shade(0x7fffffff, {}, 1) &&
               sun.shadeFloat(0x7fffc080, {0, 0, 1}, 0) == 0x7fffc080,
           "float normals changed distant shading, ambient fallback or daytime alpha");
    // LIGHT0 switches at 03:00. The rising sun is still below the road,
    // even though its red diffuse component already exceeds one.
    guest::CitySun dawn{
        {.212f, .196f, .412f, 1}, {1.067f, .557f, .176f, 1}, {-.81803f, -.31870f, -.47881f, 0}};
    expect(dawn.valid() && actors.city(world, city, dawn.valid()) == 1 &&
               dawn.shade(0x7fffffff, {0, 0, 127}, 1) == 0x7f693236 &&
               (dawn.shade(0x7fffffff, {-127, 0, 0}, 1) & 255) == 255,
           "pre-dawn diffuse light disabled or overflowed road shading");
    expect(dawn.cutoutLight().shade(0x7fffffff, {-127, 0, 0}, 1) == 0x7f693236 &&
               dawn.cutoutLight().shadeFloat(0x7fffffff, {-1, 0, 0}, 1) == 0x7f693236,
           "a below-horizon sun lit near or distant tree cards");
    dawn.diffuse[0] = std::numeric_limits<float>::infinity();
    expect(!dawn.valid(), "non-finite city light accepted");
    world.words[0x909c] = 0x8300;
    expect(!actors.city(world, city, true), "road shading leaked onto a mission object");
    actors.clear();
    world.words.erase(0x141c);
    expect(!classify(0xa000, true).second && classify(0x8100).first == C::none, "stale owner");
}

wire::UiBatch skyGradient(wire::Display mode) {
    wire::UiBatch quad{};
    quad.layer = wire::Layer::scene;
    quad.texture = UINT32_MAX;
    quad.revision = quad.w = quad.h = quad.dataBytes = 1;
    quad.mode = 4;
    quad.vertexCount = 20;
    quad.indexCount = 6;
    quad.indices = {0, 1, 2, 2, 1, 3};
    quad.writeMask = 15;
    quad.blend = quad.depthWrite = 1;
    quad.depthFunc = 2;
    quad.x1 = mode.w;
    quad.y1 = mode.h;
    for (unsigned i = 0; i < 4; ++i)
        quad.vertices[i].w = 1;
    return quad;
}

void testSkyAndNight(bool hardware) {
    using L = wire::CityLight;
    constexpr wire::Display mode{640, 480};
    gpu::Renderer renderer(!hardware, hardware, false, gpu::Renderer::Mode::movie);
    renderer.loading(true, false);
    std::vector<uint32_t> pixels(mode.w * mode.h);
    wire::Graphics options{wire::AntiAliasing::off};
    wire::Swap swap{wire::Phase::story, 0, {}, 1, {view, nearPass, 2, 1}};
    auto& camera = swap.sceneCamera;
    auto quad = skyGradient(mode);
    auto shape = [&](float size, uint32_t color) {
        for (unsigned i = 0; i < 4; ++i)
            quad.vertices[i] = {(i & 1) ? size : -size, (i & 2) ? -size : size, .4f,  1,
                                float(i & 1),           float(i >> 1),          color};
    };
    auto pixel = [&](int x) { return pixels[240 * mode.w + x]; };
    auto red = [&](int x) { return int(pixel(x) & 255); };
    auto sky = [&](float sun, bool cover = false) {
        camera.celestial = {0, 0, 1, sun};
        renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
        shape(1, 0xff302010);
        quad.vertexCount = 20;
        const uint8_t white[]{255};
        renderer.drawUi(quad, {white, quad.dataBytes});
        quad.dataBytes = 0;
        if (cover) {
            quad.vertexCount = 4;
            shape(.08f, 0xff101010);
            quad.depthFunc = 0;
            renderer.drawUi(quad, {});
            quad.depthFunc = 2;
        }
        renderer.finishUI(pixels, swap);
    };
    for (auto aa : wire::Graphics::aaModes) {
        options.aa = aa;
        options.enhancements.dayNightLighting = 0;
        sky(1);
        expect(red(320) == 16 && !renderer.sceneFrame().sky, "sun while disabled");
        options.enhancements.dayNightLighting = 1;
        sky(1);
        expect(renderer.sceneFrame().disc && red(320) > 235 && red(340) > 35 && red(440) == 16,
               "solar disc or halo missing");
        sky(-1);
        expect(red(320) > 155 && ((pixel(320) >> 16) & 255) > (pixel(320) & 255), "moon not silver");
        sky(-1, true);
        expect(red(320) == 16, "sky leaked through the skyline");
        camera.view[10] = -1;
        sky(1);
        expect(red(320) == 16 && !renderer.sceneFrame().disc, "sun behind camera");
        camera.view = view;
    }
    options.aa = wire::AntiAliasing::off;
    options.enhancements.dayNightLighting = 0;
    quad.texture = 7;
    quad.vertexCount = 4;
    quad.format = wire::ImageFormat::rgba;
    quad.w = quad.h = 32;
    std::array<uint32_t, 32 * 32> wall{};
    wall.fill(0xff302010);
    for (int y = 12; y < 20; ++y)
        for (int x = 12; x < 20; ++x)
            wall[32 * y + x] = 0xff4674a0;
    quad.dataBytes = sizeof wall;
    auto night = [&](L material, bool on) {
        options.enhancements.dayNightLighting = on;
        renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
        shape(1, 0xffffffff);
        quad.depthWrite = material != L::lamp;
        quad.blend = material == L::lamp ? 3 : 1;
        quad.cityLight = material;
        quad.night = material == L::none ? 0.f : 1.f;
        renderer.drawUi(quad, {reinterpret_cast<const uint8_t*>(wall.data()), quad.dataBytes});
        quad.dataBytes = 0;
        renderer.finishUI(pixels, swap);
        return red(320);
    };
    expect(night(L::facade, false) == 160 && night(L::none, true) == 160, "night light spill");
    expect(night(L::facade, true) > 195 && red(50) == 16, "window or unlit wall wrong");
    const auto lampReference = night(L::lamp, false);
    expect(night(L::lamp, true) > lampReference, "city lamp unchanged");
}

void testLighting(bool hardware) {
    constexpr wire::Display mode{640, 480};
    gpu::Renderer renderer(!hardware, hardware, false, gpu::Renderer::Mode::movie);
    renderer.loading(true, false);
    std::vector<uint32_t> pixels(mode.w * mode.h);
    wire::Graphics options{wire::AntiAliasing::off};
    wire::Swap swap{wire::Phase::story, 0, {}, 1, {view, nearPass, 2, 1}};
    auto& camera = swap.sceneCamera;
    camera.projection[0] = camera.projection[5] = 1;
    wire::UiBatch quad{};
    quad.texture = quad.revision = quad.w = quad.h = quad.dataBytes = 1;
    quad.mode = 5;
    quad.vertexCount = quad.indexCount = 4;
    quad.indices = {0, 1, 2, 3};
    quad.writeMask = 15;
    quad.blend = 1;
    quad.x1 = mode.w;
    quad.y1 = mode.h;
    float opacity = 1;
    auto rectangle = [&](float x, float y, float w, float h, float z, wire::Caster kind, bool hud = false,
                         float slopeX = 0, float slopeY = 0) {
        quad.layer = hud ? wire::Layer::overlay : wire::Layer::scene;
        quad.opacity = kind == wire::Caster::none ? 1 : opacity;
        quad.caster = kind;
        quad.depthWrite = !hud;
        quad.depthFunc = hud ? 0 : 2;
        for (unsigned i = 0; i < 4; ++i) {
            const float dx = i & 1 ? w : -w, dy = i & 2 ? -h : h;
            const float depth = z + slopeX * dx + slopeY * dy;
            quad.vertices[i] = {x + dx,
                                y + dy,
                                (kind == wire::Caster::none ? .8f : .4f) * depth,
                                depth,
                                0,
                                0,
                                hud ? 0xffffffffu : 0xff606060u};
        }
        const uint8_t white[]{255};
        renderer.drawUi(quad, {white, quad.dataBytes});
        quad.dataBytes = 0;
    };
    auto red = [&](unsigned x, unsigned y) { return int(pixels[y * mode.w + x] & 255); };
    auto sky = skyGradient(mode);
    auto draw = [&](float z, float x, wire::Caster kind, bool tracked = true) {
        const wire::Clear clear{0x4100, 0, 1, {}, mode, options};
        renderer.clear(clear, false);
        if (camera.celestial[3]) {
            const uint8_t white[]{255};
            renderer.drawUi(sky, {white, sky.dataBytes});
            sky.dataBytes = 0;
        }
        rectangle(0, 0, z, z, z, wire::Caster::none);
        if (kind != wire::Caster::none)
            rectangle(x, 0, 55, 28, 800, kind);
        auto hud = clear;
        hud.mask = 0x100;
        renderer.clear(hud, false);
        rectangle(-.6f, .6f, .1f, .1f, 1, wire::Caster::none, true);
        renderer.finishUI(pixels, tracked ? swap : wire::Swap{});
        const auto& info = renderer.sceneFrame();
        expect(info.shadows ==
                       (options.enhancements.dynamicShadows && kind != wire::Caster::none && tracked) &&
                   info.fog == (options.enhancements.fog && tracked),
               "wrong shadow/fog dispatch");
        expect(red(128, 96) == 255, "scene lighting affected the HUD");
        return red(320, 240);
    };
    // Look down from 10 m at a 2 m tall object. At noon its shadow is
    // displaced north, outside the visible footprint of the caster.
    camera.view = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, -1, 0, 0, 0, 1000, 1};
    for (auto aa : wire::Graphics::aaModes) {
        options.aa = aa;
        options.enhancements.dynamicShadows = 1;
        expect(draw(1000, 0, wire::Caster::person) == 96 && red(320, 224) < 72,
               "missing projected shadow or self-shadowing");
        opacity = 0;
        draw(1000, 0, wire::Caster::person);
        expect(red(320, 224) == 96, "fully faded actor still cast a shadow");
        opacity = 1;
        draw(1000, 200, wire::Caster::vehicle);
        expect(red(320, 224) == 96 && red(384, 224) < 72, "stale or stationary vehicle shadow");
        camera.timeMs = 0;
        draw(1000, 0, wire::Caster::person);
        expect(red(320, 224) == 96 && red(320, 256) < 90, "light did not follow game time");
        camera.timeMs = 12 * 3600000;
        draw(1000, 0, wire::Caster::none);
        expect(red(320, 224) == 96, "shadow left by a departed actor");
        draw(1000, 0, wire::Caster::person, false);
        expect(red(320, 224) == 96, "shadow leaked across camera cut");

        // A sunlit car panel slopes across both shadow-map axes. Check many
        // sub-texel positions, then cast a nearby part's shadow onto the panel.
        camera.timeMs = 6 * 3600000;
        auto panel = [&](bool occluder) {
            renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
            rectangle(0, 0, 120, 85, 300, wire::Caster::vehicle, false, -.17f, .55f);
            if (occluder)
                rectangle(21, 0, 9, 12, 288, wire::Caster::vehicle);
            renderer.finishUI(pixels, swap);
        };
        panel(false);
        int darkest = 255;
        for (unsigned y = 200; y < 280; ++y)
            for (unsigned x = 240; x < 400; ++x)
                darkest = std::min(darkest, red(x, y));
        panel(true);
        std::printf("Shadow AA %u: lit panel minimum %d, occluded %d\n", unsigned(aa), darkest,
                    red(320, 240));
        expect(darkest == 96, "self-shadow stripes on inclined vehicle panel");
        expect(red(320, 240) < 78, "nearby part failed to shadow the vehicle panel");

        camera.timeMs = 12 * 3600000;
        options.enhancements.dynamicShadows = 0;
        draw(1000, 0, wire::Caster::person);
        expect(red(320, 224) == 96, "shadow did not switch off");
    }
    options.aa = wire::AntiAliasing::off;
    // Keep a caster still near the opening street, hundreds of metres from
    // world zero. Over these frames the noon shadow should move only a
    // fraction of a pixel. Measure the exposed strip just above the caster.
    options.enhancements.dynamicShadows = 1;
    camera.view[12] = 41342.4f;
    camera.view[13] = -75314.5f;
    constexpr int stripW = 50, stripH = 16;
    using Strip = std::array<int, stripW * stripH>;
    auto strip = [&](int offset) {
        Strip values{};
        for (int y = 0; y < stripH; ++y)
            for (int x = 0; x < stripW; ++x)
                values[y * stripW + x] = red(295 + x - offset, 215 + y);
        return values;
    };
    auto difference = [](const Strip& a, const Strip& b) {
        int sum = 0;
        for (unsigned i = 0; i < a.size(); ++i)
            sum += std::abs(a[i] - b[i]);
        return float(sum) / a.size();
    };
    draw(1000, 0, wire::Caster::person);
    const auto initial = strip(0);
    expect(red(320, 224) < 72, "missing shadow in stability test");
    float drift = 0, pan = 0;
    for (int i = 1; i <= 12; ++i) {
        camera.timeMs += 2000;
        draw(1000, 0, wire::Caster::person);
        drift = std::max(drift, difference(initial, strip(0)));
    }
    const auto fixed = strip(0);
    for (int i = 1; i <= 6; ++i) {
        // A one-pixel pan on the ground at 10 metres. Move the caster in
        // view space by the same number of centimetres to keep it stationary.
        camera.view[12] -= 3.125f;
        draw(1000, -3.125f * i, wire::Caster::person);
        pan = std::max(pan, difference(fixed, strip(i)));
    }
    // Repeat with the stepped sky rig, then switch to the opposing moon.
    // A new light must cast immediately, with no trail left by the old one.
    options.enhancements.dayNightLighting = 1;
    const float altitude = std::sqrt(1.f - .31f * .31f);
    auto sunlight = [&](float angle) {
        camera.celestial = {std::sin(angle) * .31f, -std::cos(angle) * .31f, altitude, 1};
        draw(1000, 0, wire::Caster::person);
        expect(renderer.sceneFrame().sky && red(320, 224) < 72, "sun failed to cast");
    };
    sunlight(0);
    const auto sun = strip(0);
    float skyDrift = 0;
    for (int i = 1; i <= 12; ++i) {
        camera.timeMs += 2000;
        sunlight(.002f * (i / 5));
        skyDrift = std::max(skyDrift, difference(sun, strip(0)));
    }
    std::printf("Shadow stability: clock %.3f, pan %.3f, sky %.3f\n", drift, pan, skyDrift);
    expect(drift < .5f && pan < .15f, "shadow texels swam across a stationary caster");
    expect(skyDrift < .5f, "sky step disturbed the entire shadow");
    camera.celestial = {0, .31f, altitude, -1};
    draw(1000, 0, wire::Caster::person);
    expect(red(320, 224) == 96 && red(320, 256) < 72, "stale shadow after light change");
    camera.celestial = {};
    options.enhancements.dayNightLighting = 0;
    options.enhancements.dynamicShadows = 0;
    camera.timeMs = 12 * 3600000;
    // Horizontal camera, metres above the water. Same geometry and color.
    camera.view = {1, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, -400, 0, 1};
    auto plane = [&](float z) { return draw(z, 0, wire::Caster::none); };
    options.enhancements.fog = 1;
    const int close = plane(500), middle = plane(10000), distant = plane(30000);
    expect(close == 96 && middle > close + 10 && distant > middle + 10, "distance fog lost its gradient");
    camera.view[13] = -8000;
    expect(plane(10000) < middle - 6, "haze did not thin out with altitude");
    expect(draw(10000, 0, wire::Caster::none, false) == 96, "fog without a valid camera");
    options.enhancements.fog = 0;
    expect(plane(30000) == 96, "fog did not switch off");
}

void testPostProcess(bool hardware) {
    constexpr wire::Display mode{640, 480};
    const wire::SceneCamera camera{view, nearPass, 3, 1};
    const wire::Swap swap{wire::Phase::story, 0, {}, 1, camera};
    gpu::Renderer renderer(!hardware, hardware, false, gpu::Renderer::Mode::movie);
    renderer.loading(true, false);
    wire::Graphics options{wire::AntiAliasing::off};
    std::vector<uint32_t> pixels(mode.w * mode.h);
    wire::UiBatch quad{};
    quad.texture = quad.revision = quad.w = quad.h = quad.dataBytes = 1;
    quad.mode = 5;
    quad.vertexCount = quad.indexCount = 4;
    quad.indices = {0, 1, 2, 3};
    quad.writeMask = 15;
    quad.blend = 1;
    auto rectangle = [&](UINT x, UINT y, UINT w, UINT h, float z, float clip, uint32_t color) {
        quad.x0 = x;
        quad.y0 = y;
        quad.x1 = x + w;
        quad.y1 = y + h;
        for (unsigned i = 0; i < 4; ++i)
            quad.vertices[i] = {i & 1 ? z : -z, i & 2 ? -z : z, clip * z, z, 0, 0, color};
        const uint8_t white[]{255};
        renderer.drawUi(quad, {white, quad.dataBytes});
        quad.dataBytes = 0;
    };
    auto sample = [&](unsigned x, unsigned y) { return int(pixels[y * mode.w + x] & 255); };
    auto draw = [&](bool ao, bool bloom, bool withCamera = true) {
        options.enhancements.ssao = ao;
        options.enhancements.bloom = bloom;
        renderer.clear({0x4100, 0, 1, {}, mode, options}, false);
        quad.layer = wire::Layer::scene;
        quad.depthFunc = 2;
        quad.depthWrite = 1;
        // Same paint on the two planes. Only their 35 cm separation can
        // produce a contact shadow. The white patch has no depth step.
        rectangle(0, 0, mode.w, mode.h, 500, .8f, 0xff808080);
        rectangle(160, 130, 140, 220, 465, .6f, 0xff808080);
        rectangle(440, 180, 56, 120, 500, .7f, 0xffffffff);
        renderer.clear({0x100, 0, 1, {}, mode, options}, false);
        quad.layer = wire::Layer::overlay;
        quad.depthFunc = quad.depthWrite = 0;
        rectangle(60, 60, 36, 36, 1, .1f, 0xffffffff);
        renderer.finishUI(pixels, withCamera ? swap : wire::Swap{});
        auto& frame = renderer.sceneFrame();
        expect(frame.ssao == (ao && withCamera) && frame.bloom == bloom, "wrong post-process dispatch");
        expect(sample(80, 80) == 255 && sample(100, 80) == 128, "HUD affected scene lighting");
        expect(sample(290, 240) == 128, "occlusion leaked onto the foreground plane");
        return std::array{sample(306, 240), sample(504, 240), sample(460, 210)};
    };
    const auto off = draw(false, false);
    expect(off == std::array{128, 128, 255}, "unexpected post-process baseline");
    const auto ao = draw(true, false);
    const auto bloom = draw(false, true);
    expect(ao[0] < off[0] - 8 && ao[1] == off[1], "SSAO did not isolate the contact edge");
    expect(bloom[1] > off[1] + 4 && bloom[0] == off[0] && bloom[2] == 255, "Bloom missed the highlight");
    expect(draw(true, true, false) == bloom, "missing camera retained SSAO or disabled Bloom");
    expect(draw(true, false, false) == off, "no camera SSAO fallback");
    for (auto aa : wire::Graphics::aaModes) {
        options.aa = aa;
        const auto both = draw(true, true);
        std::printf("Post AA %u: contact %d, halo %d, peak %d\n", unsigned(aa), both[0], both[1], both[2]);
        expect(both[0] < 120 && both[1] > 132 && both[2] == 255, "AA lost scene effects");
        const auto finished = pixels;
        renderer.finishUI(pixels);
        expect(!renderer.sceneFrame().ssao && !renderer.sceneFrame().bloom && pixels == finished,
               "post-processing accumulated on repeat swap");
    }
    options.aa = wire::AntiAliasing::off;
    expect(draw(false, false) == off, "post-processing survived OFF");
}

// On hardware exercise the actual swap-chain copy, without showing a
// window, taking focus, or sending input to any other process.
HWND testHotkey(gpu::Renderer& renderer) {
    renderer.loading(true);
    renderer.enterMenu(true);
    HWND window = nullptr;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND hwnd, LPARAM address) -> BOOL {
            wchar_t cls[80]{};
            if (!GetClassNameW(hwnd, cls, 80) || std::wstring_view(cls) != L"GMV-DXGI-Probe")
                return TRUE;
            *reinterpret_cast<HWND*>(address) = hwnd;
            return FALSE;
        },
        reinterpret_cast<LPARAM>(&window));
    expect(window && !IsWindowVisible(window), "expected hidden scene test window");
    SendMessageW(window, WM_KEYDOWN, VK_F6, 1);
    SendMessageW(window, WM_KEYDOWN, VK_F6, 0x40000001);
    SendMessageW(window, WM_KEYUP, VK_F6, 0);
    expect(renderer.depthView() == gpu::DepthView::grayscale, "F6 repeat changed the selection");
    SendMessageW(window, WM_KEYDOWN, VK_F6, 1);
    SendMessageW(window, WM_KEYUP, VK_F6, 0);
    expect(renderer.depthView() == gpu::DepthView::camera, "F6 camera view");
    expect(renderer.nextInput().kind == wire::InputKind::none, "debug key leaked into game");
    return window;
}

void testDepth(bool hardware, bool fgOnly) {
    const auto camera = testCamera();
    gpu::Renderer renderer(!hardware, hardware, false,
                           hardware ? gpu::Renderer::Mode::hiddenMovie : gpu::Renderer::Mode::movie);
    expect(renderer.depthView() == gpu::DepthView::off, "depth preview enabled by default");
    const auto window = hardware ? testHotkey(renderer) : nullptr;
    wire::UiBatch b{};
    b.layer = wire::Layer::scene;
    b.texture = b.revision = b.w = b.h = b.dataBytes = 1;
    b.mode = 5;
    b.vertexCount = b.indexCount = 4;
    b.indices = {0, 1, 2, 3};
    b.writeMask = 15;
    b.blend = b.depthWrite = 1;
    b.depthFunc = 2;
    const uint8_t white[]{255};
    auto quad = [&](float distance, float ndc, uint32_t color) {
        for (unsigned i = 0; i < 4; ++i)
            b.vertices[i] = {i & 1 ? distance : -distance,
                             i & 2 ? -distance : distance,
                             ndc * distance,
                             distance,
                             0,
                             0,
                             color};
        renderer.drawUi(b, {white, b.dataBytes});
        b.dataBytes = 0;
    };
    wire::Swap swap{wire::Phase::story, 0, {}, 1, camera};
    uint64_t frame = 0;
    for (auto aa : wire::Graphics::aaModes) {
        const bool msaa = aa == wire::AntiAliasing::msaa;
        wire::Display mode = hardware && msaa ? wire::Display{2560, 1440} : wire::Display{641, 481};
        const wire::Graphics options{aa};
        b.x1 = mode.w;
        b.y1 = mode.h;
        std::vector<uint32_t> pixels(size_t(mode.w) * mode.h), preview(pixels.size());
        std::vector<float> depth(pixels.size());
        auto index = [&](unsigned x) { return mode.w * (mode.h / 2) + x; };
        const auto left = index(40), right = index(mode.w - 40);
        auto clear = [&](uint32_t mask) { renderer.clear({mask, 0, 1, {}, mode, options}, false); };
        clear(0x4100);
        b.depthRange = {.4997221f, 1};
        quad(65536, .01f, 0xff0000ff);
        b.depthRange = {0, .4997221f};
        b.x1 = mode.w / 2;
        quad(512, .99f, 0xff00ff00);
        b.x1 = mode.w;
        b.depthRange = {.4997221f, 1};
        quad(4096, .3f, 0xff008888); // depth test fails, despite closer W
        b.depthRange = {0, .4997221f};
        b.alphaFunc = 5; // GREATER
        b.alphaRef = .5f;
        quad(32, .10f, 0x000000ff);
        b.alphaFunc = 0;
        b.depthWrite = 0;
        quad(64, .20f, 0xffff0000);
        b.depthWrite = 1;
        clear(0x100);
        b.layer = wire::Layer::overlay;
        quad(1, .05f, 0xffffffff);
        b.layer = wire::Layer::scene;
        renderer.finishUI(pixels, swap);
        const auto& info = renderer.sceneFrame();
        expect(info.hasDepth && info.current.view == view && !info.previous.available() &&
                   info.number == ++frame,
               "bad initial camera history");
        expect(pixels[left] == 0xffffffff && pixels[right] == 0xffffffff, "HUD composition changed");
        renderer.readSceneDepth(depth);
        std::printf("AA %u: near %.9g, far %.9g\n", unsigned(aa), depth[left], depth[right]);
        expect(depth[left] == 1.f / 512 && depth[right] == 1.f / 65536,
               "scene depth order, alpha test, non-writer or HUD isolation");
        renderer.readDepthView(gpu::DepthView::grayscale, preview);
        expect((preview[left] & 255) > (preview[right] & 255) && (preview[right] & 255) > 0,
               "wrong grayscale depth scale");
        renderer.readDepthView(gpu::DepthView::camera, preview);
        expect((preview[right] & 255) != ((preview[right] >> 8) & 255), "missing false color");
        clear(0x4100);
        b.x1 = mode.w / 2;
        quad(256, .5f, 0xff00ff00);
        b.x1 = mode.w;
        auto next = swap;
        next.sceneCamera.view[12] += 1;
        renderer.finishUI(pixels, next);
        expect(info.number == ++frame && info.previous.view == view &&
                   info.current.view == next.sceneCamera.view,
               "camera history did not advance once per scene");
        renderer.readSceneDepth(depth);
        expect(depth[left] == 1.f / 256 && depth[right] == 0, "stale depth after full clear");
        expect(pixels[left] == 0xff00ff00 && pixels[right] == 0, "debug changed normal image");
        clear(0x100);
        renderer.finishUI({});
        expect(!info.hasDepth && !info.current.available() && !info.previous.available() &&
                   info.number == frame,
               "UI-only swap advanced camera history");
        clear(0x4100);
        b.depthRange = {0, 1};
        for (unsigned i = 0; i < 4; ++i) {
            const float z = i & 1 ? 2048.f : 256.f;
            b.vertices[i] = {i & 1 ? z : -z, i & 2 ? -z : z, z * .5f, z, 0, 0, 0xffffffff};
        }
        renderer.drawUi(b, {});
        renderer.finishUI({}, swap);
        renderer.readSceneDepth(depth);
        const float t = (mode.w / 2 + .5f) / mode.w;
        const float expected = (1 - t) / 256 + t / 2048;
        expect(std::abs(depth[index(mode.w / 2)] - expected) < 1.e-6f,
               "depth interpolation is not perspective-correct");
        expect(info.number == ++frame && !info.previous.available(), "history after overlay-only swap");
        if (msaa) {
            // Cut directly through the middle of a pixel. Two samples are
            // covered, so averaging would make the edge appear twice as far.
            clear(0x4100);
            const float edge = 2.f * t - 1;
            for (unsigned i = 0; i < 4; ++i)
                b.vertices[i] = {
                    i & 1 ? 512.f * edge : -512.f, i & 2 ? -512.f : 512.f, 256, 512, 0, 0, 0xffffffff};
            renderer.drawUi(b, {});
            renderer.finishUI(pixels, swap);
            renderer.readSceneDepth(depth);
            const auto mid = index(mode.w / 2);
            const auto covered = pixels[mid] & 255;
            expect(covered > 120 && covered < 136 && depth[mid] == 1.f / 512 && depth[mid + 1] == 0,
                   "MSAA resolve did not select the nearest covered sample");
            ++frame;
        }
    }
    if (window) {
        SendMessageW(window, WM_KEYDOWN, VK_F6, 1);
        SendMessageW(window, WM_KEYUP, VK_F6, 0);
        expect(renderer.depthView() == gpu::DepthView::off && !IsWindowVisible(window),
               "F6 did not return to normal rendering");
    }
    // A point moving right and down must point back left and up in the
    // previous frame. Camera-only pixels on the other side move differently.
    b.layer = wire::Layer::scene;
    b.depthRange = {0, 1};
    auto velocity = [](uint32_t pixel, bool y = false) {
        return DirectX::PackedVector::XMConvertHalfToFloat(static_cast<uint16_t>(pixel >> (y ? 16 : 0)));
    };
    const wire::Display mode{1280, 720};
    b.x1 = mode.w;
    b.y1 = mode.h;
    std::vector<uint32_t> vectors(size_t(mode.w) * mode.h);
    // Compare native frames to the capture path while rotating upload slots,
    // changing texture revisions and switching AA with work still in flight.
    std::vector<uint32_t> reference(vectors.size());
    for (auto aa : wire::Graphics::aaModes) {
        const wire::Clear clear{0x4100, 0, 1, {}, mode, {aa, 16, 0}};
        auto draw = [&](unsigned n, std::span<uint32_t> pixels) {
            renderer.clear(clear, false);
            b.x1 = 500 + n;
            ++b.revision;
            b.dataBytes = 1;
            quad(512, .2f, 0xff00ff00);
            b.x1 = mode.w;
            quad(4096, .8f, 0xff0000ff);
            renderer.finishUI(pixels, swap);
            renderer.present();
        };
        renderer.loading(true, true);
        draw(5, reference);
        expect(renderer.sceneFrame().hasDepth, "capture depth missing");
        renderer.loading(true, false);
        for (unsigned n = 0; n < 5; ++n)
            draw(n, {});
        draw(5, vectors);
        expect(!renderer.sceneFrame().hasDepth && vectors == reference, "native render changed color or depth");
        draw(6, {});
    }
    renderer.loading(true, true);
    auto mesh = [&](unsigned id, float x, float y, bool deform = false) {
        b.instance = id;
        for (unsigned i = 0; i < 4; ++i) {
            const float dx = deform && (i & 2) ? 2 * x : x;
            b.vertices[i] = {((i & 1 ? 1.f : -1.f) + 2 * dx / mode.w) * 256,
                             ((i & 2 ? -1.f : 1.f) - 2 * y / mode.h) * 256,
                             128,
                             256,
                             0,
                             0,
                             0xff00ff00};
        }
        renderer.drawUi(b, {});
    };
    auto moving = swap;
    moving.sceneCamera.view[12] += 2;
    for (auto aa : {wire::AntiAliasing::off, wire::AntiAliasing::msaa}) {
        const wire::Clear clear{0x4100, 0, 1, {}, mode, {aa}};
        renderer.clear(clear, false);
        b.x1 = 640;
        mesh(1, 0, 0);
        b.x0 = 640;
        b.x1 = 1280;
        mesh(2, 0, 0);
        renderer.finishUI({}, swap);
        renderer.readSceneMotion(vectors);
        expect(vectors[360 * 1280 + 100] == 0, "nonzero velocity after resize");
        renderer.clear(clear, false);
        mesh(2, -4, 3);
        b.x0 = 0;
        b.x1 = 640;
        mesh(1, 8, 2, true);
        b.x1 = 1280;
        renderer.finishUI({}, moving);
        renderer.readSceneMotion(vectors);
        auto left = vectors[360 * 1280 + 200], right = vectors[360 * 1280 + 1000];
        expect(std::abs(velocity(left) + 12) < .1f && std::abs(velocity(left, true) + 2) < .05f &&
                   std::abs(velocity(right) - 4) < .05f && std::abs(velocity(right, true) + 3) < .05f &&
                   renderer.sceneFrame().matched == 2,
               "per-vertex motion, direction or instance matching");
        renderer.clear(clear, false);
        mesh(3, 0, 0);
        renderer.finishUI({}, swap);
        renderer.readSceneMotion(vectors);
        expect(std::abs(velocity(vectors[360 * 1280 + 200]) - 6) < .01f && renderer.sceneFrame().matched == 0,
               "camera-only reprojection of newly visible geometry");
        renderer.clear(clear, false);
        mesh(3, 4, 0);
        mesh(3, 8, 0);
        renderer.finishUI({}, swap);
        renderer.readSceneMotion(vectors);
        expect(renderer.sceneFrame().matched == 0 && vectors[360 * 1280 + 300] == 0,
               "ambiguous instance reused velocity");
        auto cut = swap;
        cut.sceneCamera.view[12] += 5000;
        renderer.clear(clear, false);
        mesh(3, 20, 30);
        renderer.finishUI({}, cut);
        renderer.readSceneMotion(vectors);
        expect(!renderer.sceneFrame().previous.available() && !vectors[360 * 1280 + 200],
               "teleport retained history");
    }
    if (window) {
        for (auto viewMode : {gpu::DepthView::motion, gpu::DepthView::objects, gpu::DepthView::off}) {
            SendMessageW(window, WM_KEYDOWN, VK_F7, 1);
            SendMessageW(window, WM_KEYDOWN, VK_F7, 0x40000001);
            SendMessageW(window, WM_KEYUP, VK_F7, 0);
            expect(renderer.depthView() == viewMode && renderer.nextInput().kind == wire::InputKind::none,
                   "F7 navigation");
        }
    }
    renderer.loading(true, false);
    const auto caps = renderer.capabilities();
    expect(caps.valid(), "invalid backend capabilities");
    const auto& info = renderer.sceneFrame();
    std::printf("Capabilities 0x%x\n", caps.bits);
    if (!fgOnly)
        for (auto method : wire::providers) {
            if (!caps.sr(method)) {
                renderer.clear({0x4100, 0, 1, {}, mode, {wire::AntiAliasing::msaa, 4, 1, method, 1}}, false);
                mesh(1, 0, 0);
                renderer.finishUI({}, swap);
                expect(!renderer.graphicsMode().upscale() && !renderer.upscaledFrames(method) &&
                           renderer.graphicsMode().samples() == 4,
                       "unsupported SR did not restore selected AA");
                continue;
            }
            const auto resets = renderer.historyResets();
            for (auto quality : {0u, 1u, 2u, 3u}) {
                const wire::Display screen{2560, 1440};
                wire::Clear clear{
                    0x4100,
                    0,
                    1,
                    {},
                    screen,
                    {wire::AntiAliasing::msaa, 4, 1, quality ? method : wire::Off, std::max(1u, quality)}};
                clear.graphics.enhancements.reflections = quality == 1;
                b.x1 = screen.w;
                b.y1 = screen.h;
                renderer.clear(clear, false);
                mesh(10, 0, 0);
                renderer.finishUI({}, swap);
                if (window)
                    renderer.present();
                const std::array<unsigned, 4> widths{2560, 1706, 1505, 1280};
                const std::array<unsigned, 4> heights{1440, 960, 847, 720};
                std::printf("%s (SDK %s) mode %u: %ux%u -> %ux%u\n", wire::providerNames[method],
                            renderer.providerVersion(method).c_str(), quality, info.width, info.height,
                            screen.w, screen.h);
                if (!quality) {
                    expect(!info.upscaled && info.width == screen.w && info.height == screen.h &&
                               !info.jitterX && !info.jitterY && renderer.graphicsMode().samples() == 4,
                           "OFF failed to restore native rendering");
                    continue;
                }
                expect(info.provider == method && info.upscaled && !info.previous.available() &&
                           std::abs(int(info.width) - int(widths[quality])) <= 1 &&
                           std::abs(int(info.height) - int(heights[quality])) <= 1 &&
                           renderer.graphicsMode().samples() == 1,
                       "wrong SR size, AA or history");
                const auto x = info.jitterX, y = info.jitterY;
                if (quality == 1) {
                    // Alternate between the reflection output and the direct
                    // scene without a CPU readback, reusing both SRV slots.
                    for (unsigned i = 0; i < 4; ++i) {
                        renderer.clear(clear, false);
                        mesh(10, 0, 0);
                        if (!(i & 1)) {
                            b.reflector = wire::Reflector::sea;
                            b.blend = b.depthWrite = 0;
                            quad(700, .9f, 0xff202020);
                            b.reflector = wire::Reflector::none;
                            b.blend = b.depthWrite = 1;
                        }
                        renderer.finishUI({}, swap);
                        if (window)
                            renderer.present();
                        expect(info.reflected == !(i & 1) && info.provider == method &&
                                   info.previous.available() && info.matched == 1,
                               "lost SR input or motion history between queued frames");
                    }
                }
                std::vector<uint32_t> image(size_t(screen.w) * screen.h);
                renderer.clear(clear, false);
                mesh(10, 0, 0);
                // One output-pixel HUD strip, impossible to reproduce if upscaled.
                b.layer = wire::Layer::overlay;
                b.x0 = 100;
                b.x1 = 101;
                b.depthFunc = 0;
                quad(1, .05f, 0xff0000ff);
                b.layer = wire::Layer::scene;
                b.depthFunc = 2;
                b.x0 = 0;
                b.x1 = screen.w;
                renderer.finishUI(image, swap);
                if (window)
                    renderer.present();
                const auto center = screen.w * (screen.h / 2) + 100;
                expect(info.upscaled && info.previous.available() &&
                           (x != info.jitterX || y != info.jitterY) && image[center] == 0xff0000ff &&
                           (image[center - 1] & 0x00ff00) >= 0x00fb00 &&
                           (image[center + 1] & 0x00ff00) >= 0x00fb00,
                       "SR jitter or full-resolution HUD composition");
                vectors.resize(size_t(info.width) * info.height);
                renderer.readSceneMotion(vectors);
                const auto mid = vectors[info.width * (info.height / 2) + info.width / 2];
                expect(std::abs(velocity(mid)) < .01f && std::abs(velocity(mid, true)) < .01f,
                       "jitter in motion vectors");
                renderer.readDepthView(gpu::DepthView::motion, image);
                expect((image[center] & 0xffffff) == 0, "incorrect motion preview scaling");
                renderer.clear({0x100, 0, 1, {}, screen, clear.graphics}, false);
                renderer.finishUI({}, swap);
                if (window)
                    renderer.present();
                expect(!info.upscaled && !info.hasDepth, "overlay-only swap dispatched SR");
            }
            expect(renderer.upscaledFrames(method) == 10 && renderer.historyResets() == resets + 3,
                   "unbalanced SR resets");
        }
    if (!window)
        return;
    // The synthetic, hidden window is deliberately never in the foreground.
    renderer.enterMenu(false);
    b.x1 = mode.w;
    b.y1 = mode.h;
    for (auto method : wire::providers) {
        if (!caps.maximum(method))
            continue;
        wire::Graphics opt{wire::AntiAliasing::off, 4, 0, wire::Off, 1, method, 2};
        auto target = mode;
        auto draw = [&](unsigned i, bool paused = false) {
            renderer.beginInput();
            b.x1 = target.w;
            b.y1 = target.h;
            renderer.clear({0x4100, 0, 1, {}, target, opt}, false);
            mesh(1, float(i), 0);
            auto current = swap;
            current.camera = paused ? 0 : 1;
            renderer.finishUI({}, current);
            renderer.present();
            Sleep(16);
        };
        for (unsigned i = 0; i < 18; ++i)
            draw(i);
        const auto count = renderer.generatedFrames(method);
        std::printf("%s FG maximum %u, generated %llu\n", wire::providerNames[method], caps.maximum(method),
                    count);
        expect(renderer.graphicsMode().fg == method && count, "no generated frames");
        draw(18, true);
        draw(19, true);
        expect(renderer.generatedFrames(method) == count, "generated during pause");
        // Match the saved desktop resolution with AA and VSync active.
        target = {2560, 1440};
        opt.aa = wire::AntiAliasing::msaa;
        opt.vsync = 1;
        for (unsigned i = 20; i < 31; ++i)
            draw(i);
        expect(renderer.graphicsMode().fg == method && renderer.generatedFrames(method) > count,
               "frame generation did not resume after resize");
        opt.fg = wire::Off;
        draw(31);
        expect(!IsWindowVisible(window) && !renderer.graphicsMode().fg, "swap chain restore failed");
    }
}
} // namespace

int main(int argc, char** argv) {
    try {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        bool fgOnly = argc == 2 && std::string_view(argv[1]) == "--fg";
        const bool hardware = argc == 2 && std::string_view(argv[1]) == "--hardware";
        if (!fgOnly) {
            testReflections(hardware);
            testPostProcess(hardware);
            testActors();
            testShoreFoam();
            testExtendedSea();
            testCoverage(hardware);
            testSkyAndNight(hardware);
            testLighting(hardware);
        }
        testDepth(fgOnly || hardware, fgOnly);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
