#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <memory>

#include <imgui.h>

#include <glm/gtc/quaternion.hpp>

#include <crease/Crease.h>

namespace {

using namespace crease;
using namespace crease::scene;

constexpr int kSamples = 129;
constexpr float kIslandRadius = 48.0f;

std::uint32_t mixBits(std::uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

float lattice(int x, int z, std::uint32_t seed) {
    const auto h = mixBits(static_cast<std::uint32_t>(x) * 0x9e3779b9u ^
                           static_cast<std::uint32_t>(z) * 0x85ebca6bu ^ seed);
    return static_cast<float>(h & 0x00ffffffu) / 8388607.5f - 1.0f;
}

float smooth(float t) { return t * t * (3.0f - 2.0f * t); }

float valueNoise(float x, float z, std::uint32_t seed) {
    const int ix = static_cast<int>(std::floor(x));
    const int iz = static_cast<int>(std::floor(z));
    const float fx = smooth(x - static_cast<float>(ix));
    const float fz = smooth(z - static_cast<float>(iz));
    const float a = std::lerp(lattice(ix, iz, seed), lattice(ix + 1, iz, seed), fx);
    const float b = std::lerp(lattice(ix, iz + 1, seed), lattice(ix + 1, iz + 1, seed), fx);
    return std::lerp(a, b, fz);
}

float fractalNoise(float x, float z, std::uint32_t seed) {
    float sum = 0.0f;
    float amplitude = 1.0f;
    float total = 0.0f;
    for (int octave = 0; octave < 5; ++octave) {
        sum += valueNoise(x, z, seed + static_cast<std::uint32_t>(octave) * 1013u) * amplitude;
        total += amplitude;
        x *= 2.0f;
        z *= 2.0f;
        amplitude *= 0.5f;
    }
    return sum / total;
}

world::Heightmap makeIsland(std::uint32_t seed) {
    world::Heightmap map(kSamples, kSamples, 1.0f);
    const float center = static_cast<float>(kSamples - 1) * 0.5f;

    for (int z = 0; z < kSamples; ++z) {
        for (int x = 0; x < kSamples; ++x) {
            const float nx = (static_cast<float>(x) - center) / center;
            const float nz = (static_cast<float>(z) - center) / center;

            // Domain warping breaks the circular mask into irregular coves and points.
            const float warpX = fractalNoise(nx * 2.2f + 17.0f, nz * 2.2f - 9.0f, seed) * 0.13f;
            const float warpZ = fractalNoise(nx * 2.2f - 31.0f, nz * 2.2f + 5.0f, seed + 71u) * 0.13f;
            const float dx = nx + warpX;
            const float dz = nz + warpZ;
            const float angle = std::atan2(dz, dx);
            const float radial = std::sqrt(dx * dx + dz * dz);
            const float coastline = 0.78f + 0.10f * std::sin(angle * 3.0f + 0.7f) +
                                    0.055f * std::sin(angle * 7.0f - 1.1f);
            const float edge = std::clamp((coastline - radial) / 0.22f, 0.0f, 1.0f);
            const float mask = smooth(edge);
            const float broad = fractalNoise(nx * 2.0f + 4.0f, nz * 2.0f - 2.0f, seed + 19u);
            const float detail = fractalNoise(nx * 6.0f, nz * 6.0f, seed + 43u);
            const float ridges = 1.0f - std::abs(fractalNoise(nx * 3.2f + 13.0f, nz * 3.2f, seed + 97u));
            const float elevation = mask * std::max(0.0f, 1.5f + broad * 5.5f +
                                                           ridges * 8.0f + detail * 1.4f);
            map.setSample(x, z, elevation);
        }
    }
    return map;
}

class WorldgenApp final : public Application {
public:
    WorldgenApp() : Application({.window = {.title = "Worldgen 0.1", .width = 1440, .height = 900}}) {}

protected:
    void onStart() override {
        m_assets.init(WORLDGEN_CREASE_ASSET_DIR);
        m_frame.init(device(), m_shaders, std::filesystem::path(WORLDGEN_CREASE_ASSET_DIR) / "shaders");

        Entity terrain = m_scene.createEntity("Generated Island");
        auto& terrainData = terrain.add<TerrainComponent>();
        terrainData.heightmap = makeIsland(m_seed);
        terrainData.texture = "white";
        terrainData.uvScale = 0.04f;

        Entity light = m_scene.createEntity("Sun");
        light.transform().rotation = glm::quatLookAtRH(glm::normalize(glm::vec3(-0.5f, -1.0f, -0.35f)),
                                                       glm::vec3(0.0f, 1.0f, 0.0f));
        light.add<DirectionalLightComponent>(DirectionalLightComponent{.intensity = 3.0f});

        Entity environment = m_scene.createEntity("Environment");
        environment.add<EnvironmentComponent>();

        m_camera.projection.orthographic = true;
        m_camera.projection.orthoHeight = 105.0f;
        m_camera.projection.nearPlane = 0.1f;
        m_camera.projection.farPlane = 500.0f;
        setCameraPosition();
    }

    void onUpdate(double frameDt) override {
        const auto& in = input();
        if (in.wasKeyPressed(Key::R)) regenerate();

        if (in.scrollDelta() != 0.0f) {
            m_camera.projection.orthoHeight = std::clamp(
                m_camera.projection.orthoHeight * std::pow(0.88f, in.scrollDelta()), 18.0f, 260.0f);
        }

        if (in.isMouseDown(MouseButton::Middle)) {
            const glm::vec2 delta = in.mouseDelta();
            const float scale = m_camera.projection.orthoHeight / 900.0f;
            m_target.x -= delta.x * scale * 1.35f;
            m_target.z += delta.y * scale * 1.35f;
        }

        const float speed = m_camera.projection.orthoHeight * 0.65f;
        const float dt = static_cast<float>(std::clamp(frameDt, 0.0, 0.05));
        if (in.isKeyDown(Key::A) || in.isKeyDown(Key::Left))  m_target.x -= speed * dt;
        if (in.isKeyDown(Key::D) || in.isKeyDown(Key::Right)) m_target.x += speed * dt;
        if (in.isKeyDown(Key::W) || in.isKeyDown(Key::Up))    m_target.z -= speed * dt;
        if (in.isKeyDown(Key::S) || in.isKeyDown(Key::Down))  m_target.z += speed * dt;
        setCameraPosition();

        m_assets.update(dt);
        m_shaders.update(dt);
    }

    void onRender(double) override {
        m_scene.updateWorldTransforms();
        m_frame.render(m_scene, m_assets, m_camera, window().framebufferSize(), time());
    }

    void onImGui() override {
        ImGui::Begin("Worldgen");
        ImGui::Text("Procedural island prototype");
        ImGui::Text("Seed: %u", m_seed);
        ImGui::Text("Resolution: %d x %d", kSamples, kSamples);
        ImGui::Text("Pan: middle mouse or WASD");
        ImGui::Text("Zoom: mouse wheel");
        ImGui::Text("Regenerate: R");
        ImGui::SliderFloat("Zoom", &m_camera.projection.orthoHeight, 18.0f, 260.0f, "%.1f m");
        if (ImGui::Button("Regenerate island")) regenerate();
        ImGui::End();
    }

private:
    void setCameraPosition() {
        const glm::vec3 offset(78.0f, 88.0f, 78.0f);
        m_camera.transform.position = m_target + offset;
        m_camera.transform.rotation = glm::quatLookAtRH(glm::normalize(-offset), glm::vec3(0, 1, 0));
    }

    void regenerate() {
        ++m_seed;
        Entity terrain = m_scene.findByName("Generated Island");
        if (terrain.valid() && terrain.has<TerrainComponent>())
            terrain.get<TerrainComponent>().heightmap = makeIsland(m_seed);
    }

    renderer::AssetLibrary m_assets;
    renderer::ShaderLibrary m_shaders;
    renderer::FrameRenderer m_frame;
    Scene m_scene;
    Camera m_camera;
    glm::vec3 m_target{0.0f};
    std::uint32_t m_seed = 42;
};

} // namespace

int main() {
    platform::installCrashHandler({.appName = "Worldgen", .dumpDirectory = "crashes"});
    return WorldgenApp{}.run();
}
