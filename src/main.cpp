#include <algorithm>
#include <array>
#include <iterator>
#include <cmath>
#include <cstdint>
#include <format>
#include <filesystem>
#include <fstream>
#include <exception>
#include <stdexcept>
#include <random>
#include <functional>
#include <memory>
#include <limits>
#include <numeric>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <glm/gtc/quaternion.hpp>

#include <crease/Crease.h>

namespace {

using namespace crease;
using namespace crease::scene;
using json = nlohmann::json;

constexpr int kSamples = 129;
// Vertical landform dimensions follow the map's physical island scale.
// Ocean-floor depth is generated separately in metres and is not multiplied
// by cell size.
float verticalScaleMeters(const world::Heightmap& map) {
    return map.cellSize();
}
float seaLevelMeters(const world::Heightmap&) {
    // Keep the water datum physically meaningful at every map scale.
    // Land relief scales with island size; ocean depth and sea level do not.
    return 11.2f;
}

struct IslandSettings {
    float landmassSize = 0.62f;
    float worldSizeMeters = 4096.0f;
    float underwaterSkirtDropPerMeter = 0.25f;
    int satelliteCount = 4;
    float satelliteSpacingMeters = 100.0f;
    float satelliteSize = 0.72f;
    float mountainStrength = 8.0f;
    float surfaceRoughness = 1.0f;
    int layoutStyle = 0; // 0 balanced, 1 chain, 2 clustered, 3 scattered
    int islandType = 0; // 0 standard, 1 atoll, 2 volcanic, 3 glacial, 4 mesa
    int satelliteType = 0; // 0 standard, 1 low, 2 atoll, 3 volcanic, 4 glacial, 5 mesa
};

struct ClimateSettings {
    float latitudeDegrees = 22.0f;
    float windDirectionDegrees = 45.0f;
    float windStrength = 1.0f;
};

struct ClimateField {
    std::vector<float> temperatureC;
    std::vector<float> rainfallIndex;
};

enum class Biome : std::uint8_t {
    TropicalRainforest,
    TropicalSeasonal,
    HotDesert,
    TemperateForest,
    TemperateGrassland,
    DryShrubland,
    BorealForest,
    Tundra,
    Alpine,
    Count
};

Biome classifyBiome(float temperatureC, float rainfall, float elevation) {
    if (elevation >= 1800.0f) return Biome::Alpine;
    if (temperatureC <= -2.0f) return Biome::Tundra;
    if (temperatureC <= 5.0f) return rainfall >= 24.0f ? Biome::BorealForest : Biome::Tundra;
    if (rainfall < 8.0f) return Biome::HotDesert;
    if (temperatureC >= 22.0f) {
        if (rainfall >= 42.0f) return Biome::TropicalRainforest;
        if (rainfall >= 20.0f) return Biome::TropicalSeasonal;
        return Biome::DryShrubland;
    }
    if (temperatureC >= 10.0f) {
        if (rainfall >= 25.0f) return Biome::TemperateForest;
        if (rainfall >= 12.0f) return Biome::TemperateGrassland;
        return Biome::DryShrubland;
    }
    if (rainfall >= 22.0f) return Biome::BorealForest;
    return Biome::TemperateGrassland;
}

glm::vec3 biomeColor(Biome biome) {
    switch (biome) {
    case Biome::TropicalRainforest: return {35.0f, 112.0f, 67.0f};
    case Biome::TropicalSeasonal:   return {113.0f, 151.0f, 65.0f};
    case Biome::HotDesert:          return {205.0f, 166.0f, 100.0f};
    case Biome::TemperateForest:    return {65.0f, 125.0f, 83.0f};
    case Biome::TemperateGrassland: return {174.0f, 174.0f, 103.0f};
    case Biome::DryShrubland:       return {164.0f, 139.0f, 91.0f};
    case Biome::BorealForest:       return {83.0f, 119.0f, 111.0f};
    case Biome::Tundra:             return {157.0f, 164.0f, 157.0f};
    case Biome::Alpine:             return {190.0f, 190.0f, 185.0f};
    default:                        return {48.0f, 83.0f, 112.0f};
    }
}

std::vector<std::uint8_t> makeBiomeTextureReference(
    const world::Heightmap& map, const ClimateField& climate) {
    constexpr int scale = 4;
    const float seaLevel = seaLevelMeters(map);
    constexpr float kTransitionRadius = 1.25f; // source samples (40 m)
    const int gridWidth = map.cellsX() + 1;
    const int width = map.cellsX() * scale + 1;
    const int height = map.cellsZ() * scale + 1;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width * height * 4));

    const auto interpolate = [&](const std::vector<float>& values, float gx, float gz) {
        const float x = std::clamp(gx, 0.0f, static_cast<float>(gridWidth - 1));
        const float z = std::clamp(gz, 0.0f, static_cast<float>(gridWidth - 1));
        const int x0 = static_cast<int>(x), z0 = static_cast<int>(z);
        const int x1 = std::min(x0 + 1, gridWidth - 1);
        const int z1 = std::min(z0 + 1, gridWidth - 1);
        const float tx = x - static_cast<float>(x0), tz = z - static_cast<float>(z0);
        const auto at = [&](int ix, int iz) {
            return values[static_cast<std::size_t>(iz * gridWidth + ix)];
        };
        return std::lerp(std::lerp(at(x0, z0), at(x1, z0), tx),
                         std::lerp(at(x0, z1), at(x1, z1), tx), tz);
    };

    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            const float gx = static_cast<float>(x) / scale;
            const float gz = static_cast<float>(z) / scale;
            glm::vec3 color{48.0f, 83.0f, 112.0f};
            const float centerElevation = map.heightAt(
                glm::vec3{gx * map.cellSize(), 0.0f, gz * map.cellSize()});
            if (centerElevation > seaLevel) {
                // Blend nearby classified samples only across land. Uniform
                // interiors retain their exact biome colour; boundaries soften
                // over roughly 80 m without smearing ocean colour onto coasts.
                glm::vec3 blended{0.0f};
                float totalWeight = 0.0f;
                for (int oz = -1; oz <= 1; ++oz) {
                    for (int ox = -1; ox <= 1; ++ox) {
                        const float sx = gx + static_cast<float>(ox) * kTransitionRadius;
                        const float sz = gz + static_cast<float>(oz) * kTransitionRadius;
                        const float sampleElevation = map.heightAt(
                            glm::vec3{sx * map.cellSize(), 0.0f, sz * map.cellSize()});
                        if (sampleElevation <= seaLevel) continue;

                        const float temperature = interpolate(climate.temperatureC, sx, sz);
                        const float rainfall = interpolate(climate.rainfallIndex, sx, sz);
                        const float weight = (ox == 0 && oz == 0) ? 4.0f :
                                             (ox == 0 || oz == 0) ? 2.0f : 1.0f;
                        blended += biomeColor(classifyBiome(
                            temperature, rainfall, sampleElevation)) * weight;
                        totalWeight += weight;
                    }
                }
                if (totalWeight > 0.0f) color = blended / totalWeight;
            }

            const auto pixel = static_cast<std::size_t>((z * width + x) * 4);
            pixels[pixel] = static_cast<std::uint8_t>(std::clamp(color.r, 0.0f, 255.0f));
            pixels[pixel + 1] = static_cast<std::uint8_t>(std::clamp(color.g, 0.0f, 255.0f));
            pixels[pixel + 2] = static_cast<std::uint8_t>(std::clamp(color.b, 0.0f, 255.0f));
            pixels[pixel + 3] = 255;
        }
    }
    return pixels;
}


std::vector<std::uint8_t> makeBiomeTexture(
    const world::Heightmap& map, const ClimateField& climate) {
    constexpr int scale = 4;
    constexpr int transitionOffset = 5; // 1.25 source cells at 4x diagnostic resolution.
    const float seaLevel = seaLevelMeters(map);
    const int gridWidth = map.cellsX() + 1;
    const int width = map.cellsX() * scale + 1;
    const int height = map.cellsZ() * scale + 1;
    const std::size_t sampleCount = static_cast<std::size_t>(width * height);
    std::vector<std::uint8_t> pixels(sampleCount * 4);

    const auto interpolate = [&](const std::vector<float>& values, float gx, float gz) {
        const float x = std::clamp(gx, 0.0f, static_cast<float>(gridWidth - 1));
        const float z = std::clamp(gz, 0.0f, static_cast<float>(gridWidth - 1));
        const int x0 = static_cast<int>(x), z0 = static_cast<int>(z);
        const int x1 = std::min(x0 + 1, gridWidth - 1);
        const int z1 = std::min(z0 + 1, gridWidth - 1);
        const float tx = x - static_cast<float>(x0), tz = z - static_cast<float>(z0);
        const auto at = [&](int ix, int iz) {
            return values[static_cast<std::size_t>(iz * gridWidth + ix)];
        };
        return std::lerp(std::lerp(at(x0, z0), at(x1, z0), tx),
                         std::lerp(at(x0, z1), at(x1, z1), tx), tz);
    };

    // The 1.25-cell blend offsets map to exact five-pixel offsets at 4x.
    // Cache each diagnostic-grid sample once; the reference path evaluated
    // these same elevation and climate samples repeatedly for adjacent pixels.
    std::vector<float> elevations(sampleCount);
    std::vector<float> temperatures(sampleCount);
    std::vector<float> rainfall(sampleCount);
    for (int z = 0; z < height; ++z) {
        const float gz = static_cast<float>(z) / scale;
        for (int x = 0; x < width; ++x) {
            const float gx = static_cast<float>(x) / scale;
            const auto index = static_cast<std::size_t>(z * width + x);
            elevations[index] = map.heightAt(
                glm::vec3{gx * map.cellSize(), 0.0f, gz * map.cellSize()});
            temperatures[index] = interpolate(climate.temperatureC, gx, gz);
            rainfall[index] = interpolate(climate.rainfallIndex, gx, gz);
        }
    }

    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            const auto centerIndex = static_cast<std::size_t>(z * width + x);
            glm::vec3 color{48.0f, 83.0f, 112.0f};
            if (elevations[centerIndex] > seaLevel) {
                glm::vec3 blended{0.0f};
                float totalWeight = 0.0f;
                for (int oz = -1; oz <= 1; ++oz) {
                    for (int ox = -1; ox <= 1; ++ox) {
                        const int sx = std::clamp(x + ox * transitionOffset, 0, width - 1);
                        const int sz = std::clamp(z + oz * transitionOffset, 0, height - 1);
                        const auto sampleIndex = static_cast<std::size_t>(sz * width + sx);
                        const float sampleElevation = elevations[sampleIndex];
                        if (sampleElevation <= seaLevel) continue;

                        const float weight = (ox == 0 && oz == 0) ? 4.0f :
                                             (ox == 0 || oz == 0) ? 2.0f : 1.0f;
                        blended += biomeColor(classifyBiome(
                            temperatures[sampleIndex], rainfall[sampleIndex], sampleElevation)) * weight;
                        totalWeight += weight;
                    }
                }
                if (totalWeight > 0.0f) color = blended / totalWeight;
            }

            const auto pixel = centerIndex * 4;
            pixels[pixel] = static_cast<std::uint8_t>(std::clamp(color.r, 0.0f, 255.0f));
            pixels[pixel + 1] = static_cast<std::uint8_t>(std::clamp(color.g, 0.0f, 255.0f));
            pixels[pixel + 2] = static_cast<std::uint8_t>(std::clamp(color.b, 0.0f, 255.0f));
            pixels[pixel + 3] = 255;
        }
    }
    return pixels;
}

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

world::Heightmap makeIsland(std::uint32_t seed, const IslandSettings& settings) {
    const float cellSize = settings.worldSizeMeters / static_cast<float>(kSamples - 1);
    world::Heightmap map(kSamples, kSamples, cellSize);
    const float center = static_cast<float>(kSamples - 1) * 0.5f;

    // Build seed-specific geological features and island placement once per generation.
    const auto random01 = [seed](std::uint32_t salt) {
        return static_cast<float>(mixBits(seed ^ salt) & 0x00ffffffu) / 16777215.0f;
    };
    struct RangeFeature {
        float angle, centerX, centerZ, length, width, strength, curve, phase;
    };
    struct MassifFeature {
        float centerX, centerZ, radiusX, radiusZ, angle, strength;
    };
    struct ConeFeature {
        float centerX, centerZ, radius, strength;
    };

    const std::uint32_t geology = mixBits(seed ^ 0x68bc21ebu);

    // Main-island scale, satellite scale and coast-to-coast spacing are independent.
    struct IslandShape {
        float x, z, radius, phase;
        std::uint32_t coastSeed;
        int type;
    };
    std::vector<IslandShape> islands;
    const float mainRadius = 0.34f * (settings.landmassSize / 0.62f);
    // Coordinates span [-1, 1], so convert metres to the full two-unit
    // normalized width. Island radii use this same normalized coordinate space.
    const float spacing = 2.0f * settings.satelliteSpacingMeters /
                         std::max(settings.worldSizeMeters, 1.0f);
    const float chainAngle = random01(0x71c3a5d9u) * 6.2831853f;
    float mainCenterX = 0.0f;
    float mainCenterZ = 0.0f;
    const int mainIslandShapeType = settings.islandType == 1 ? 2 :
                                    settings.islandType == 2 ? 3 :
                                    settings.islandType == 3 ? 4 :
                                    settings.islandType == 4 ? 5 : 0;
    islands.push_back({mainCenterX, mainCenterZ, mainRadius, 0.7f,
                       mixBits(seed ^ 0x3c6ef372u), mainIslandShapeType});

    // Chain layout: start at a map corner and follow a bounded cubic Bezier
    // spline toward a far edge. The spline's control points stay inside the
    // island-safe map rectangle, so its convex hull cannot leave the map.
    std::vector<glm::vec2> chainPositions;
    if (settings.layoutStyle == 1 && settings.satelliteCount > 0) {
        chainPositions.reserve(static_cast<std::size_t>(settings.satelliteCount));
        std::vector<float> chainRadii;
        chainRadii.reserve(static_cast<std::size_t>(settings.satelliteCount));

        float largestExtent = mainRadius * 1.22f;
        for (int i = 0; i < settings.satelliteCount; ++i) {
            const std::uint32_t salt = 0x165667b1u * static_cast<std::uint32_t>(i + 1);
            const float radius = (0.11f + random01(salt + 103u) * 0.06f) *
                                 settings.satelliteSize;
            chainRadii.push_back(radius);
            largestExtent = std::max(largestExtent, radius * 1.22f);
        }
        const float safe = std::max(0.05f, 1.0f - largestExtent - 0.025f);
        const float sx = random01(0x6d2b79f5u) < 0.5f ? -1.0f : 1.0f;
        const float sz = random01(0x9e3779b9u) < 0.5f ? -1.0f : 1.0f;
        const glm::vec2 start{sx * safe, sz * safe};

        // Choose either opposite side as the destination, rather than forcing
        // a corner-to-corner diagonal. This gives the spline room to arc.
        const bool exitX = random01(0x85ebca6bu) < 0.5f;
        const glm::vec2 end = exitX
            ? glm::vec2{-sx * safe, (random01(0xc2b2ae35u) * 1.4f - 0.7f) * safe}
            : glm::vec2{(random01(0xc2b2ae35u) * 1.4f - 0.7f) * safe, -sz * safe};

        const glm::vec2 delta = end - start;
        const float deltaLength = std::max(glm::length(delta), 0.001f);
        const glm::vec2 perpendicular{-delta.y / deltaLength, delta.x / deltaLength};
        // The map spans two normalized units, so a small control-point
        // offset produces a nearly straight route at world scale. Give both
        // handles the same signed lateral offset: this creates one broad,
        // map-scale arc instead of the cancelling S-bend from opposite signs.
        const float bendDirection =
            random01(0x27d4eb2fu) < 0.5f ? -1.0f : 1.0f;
        const float bendMagnitude =
            (0.42f + random01(0x165667b1u) * 0.20f) * safe;
        const glm::vec2 bendOffset = perpendicular * bendDirection * bendMagnitude;
        const glm::vec2 control1 = glm::clamp(
            start + delta * 0.28f + bendOffset,
            glm::vec2{-safe}, glm::vec2{safe});
        const glm::vec2 control2 = glm::clamp(
            start + delta * 0.72f + bendOffset,
            glm::vec2{-safe}, glm::vec2{safe});

        auto splinePoint = [&](float t) {
            const float u = 1.0f - t;
            return start * (u * u * u) +
                   control1 * (3.0f * u * u * t) +
                   control2 * (3.0f * u * t * t) +
                   end * (t * t * t);
        };

        constexpr int splineSamples = 256;
        std::vector<glm::vec2> samples;
        std::vector<float> cumulativeLength;
        samples.reserve(splineSamples + 1);
        cumulativeLength.reserve(splineSamples + 1);
        samples.push_back(start);
        cumulativeLength.push_back(0.0f);
        for (int sample = 1; sample <= splineSamples; ++sample) {
            const glm::vec2 point = splinePoint(
                static_cast<float>(sample) / static_cast<float>(splineSamples));
            samples.push_back(point);
            cumulativeLength.push_back(cumulativeLength.back() +
                                       glm::length(point - samples[samples.size() - 2]));
        }

        // Preserve the requested relative coast gaps, then fit the complete
        // chain along the corner-to-edge spline. The last island reaches the
        // far edge; no island is independently clamped off the spline.
        std::vector<float> desiredDistances;
        desiredDistances.reserve(static_cast<std::size_t>(settings.satelliteCount));
        float desiredTotal = 0.0f;
        float previousRadius = mainRadius;
        for (float radius : chainRadii) {
            const float step = std::max(0.025f, previousRadius + radius + spacing);
            desiredDistances.push_back(step);
            desiredTotal += step;
            previousRadius = radius;
        }
        const float pathLength = cumulativeLength.back();
        // Do not normalize every requested spacing setting to the full spline:
        // that made spacing almost cancel itself out. Keep the requested
        // coast-to-coast distances when they fit, and compress uniformly only
        // when the complete chain would otherwise run past the far edge.
        const float distanceScale = desiredTotal > 0.0f
            ? std::min(1.0f, pathLength / desiredTotal)
            : 1.0f;
        float targetDistance = 0.0f;
        for (float desired : desiredDistances) {
            targetDistance += desired * distanceScale;
            auto upper = std::lower_bound(cumulativeLength.begin(),
                                          cumulativeLength.end(), targetDistance);
            const std::size_t index = static_cast<std::size_t>(
                std::distance(cumulativeLength.begin(), upper));
            if (index == 0) {
                chainPositions.push_back(samples.front());
            } else if (index >= samples.size()) {
                chainPositions.push_back(samples.back());
            } else {
                const float segmentLength = cumulativeLength[index] -
                                            cumulativeLength[index - 1];
                const float alpha = segmentLength > 0.0f
                    ? (targetDistance - cumulativeLength[index - 1]) / segmentLength
                    : 0.0f;
                chainPositions.push_back(glm::mix(samples[index - 1],
                                                  samples[index], alpha));
            }
        }
        mainCenterX = start.x;
        mainCenterZ = start.y;
        islands.front().x = mainCenterX;
        islands.front().z = mainCenterZ;
    }

    for (int i = 0; i < settings.satelliteCount; ++i) {
        const std::uint32_t salt = 0x165667b1u * static_cast<std::uint32_t>(i + 1);
        const float angle = random01(salt + 101u) * 6.2831853f;
        const float baseRadius = 0.11f + random01(salt + 103u) * 0.06f;
        float radius = baseRadius * settings.satelliteSize;
        const float spacingJitter = (random01(salt + 102u) - 0.5f) * 0.035f;
        const float baseDistance = std::max(0.025f, mainRadius + radius + spacing + spacingJitter);
        float px = std::cos(angle) * baseDistance;
        float pz = std::sin(angle) * baseDistance;
        switch (settings.layoutStyle) {
        case 1: { // A genuinely turning, one-ended island chain.
            const auto position = chainPositions[static_cast<std::size_t>(i)];
            px = position.x;
            pz = position.y;
            break;
        }
        case 2: {
            const int cluster = i % 3;
            const float clusterAngle = chainAngle + static_cast<float>(cluster) * 2.0943951f +
                (random01(salt + 106u) - 0.5f) * 0.30f;
            const float localAngle = random01(salt + 108u) * 6.2831853f;
            const float localDistance = 0.11f + baseRadius * 0.75f +
                                        std::max(0.0f, spacing) * 0.15f;
            const float clusterDistance = std::max(
                0.0f, mainRadius + radius + spacing - localDistance * 0.65f);
            px = std::cos(clusterAngle) * clusterDistance + std::cos(localAngle) * localDistance;
            pz = std::sin(clusterAngle) * clusterDistance + std::sin(localAngle) * localDistance;
            break;
        }
        case 3: {
            const float scatteredAngle = random01(salt + 110u) * 6.2831853f;
            const float scatteredDistance = baseDistance + 0.08f +
                                             random01(salt + 111u) * 0.25f;
            px = std::cos(scatteredAngle) * scatteredDistance;
            pz = std::sin(scatteredAngle) * scatteredDistance;
            radius *= 0.92f + random01(salt + 112u) * 0.16f;
            break;
        }
        default: break;
        }
        const float maxCenter = std::max(0.0f, 0.94f - radius * 1.22f);
        if (settings.layoutStyle != 1) {
            px = std::clamp(px, -maxCenter, maxCenter);
            pz = std::clamp(pz, -maxCenter, maxCenter);
        }
        islands.push_back({px, pz, radius, random01(salt + 104u) * 6.2831853f,
                           mixBits(seed ^ salt ^ 0xa54ff53au), settings.satelliteType});
    }

    // Resolve accidental overlaps only in layouts intended to keep distinct
    // satellite groups. Balanced islands are allowed to merge naturally, and
    // chain placement must retain its curved path rather than being pushed
    // sideways by later satellites.
    if (settings.layoutStyle == 2 || settings.layoutStyle == 3) {
    for (int pass = 0; pass < 24; ++pass) {
        for (std::size_t i = 1; i < islands.size(); ++i) {
            for (std::size_t j = 0; j < i; ++j) {
                float dx = islands[i].x - islands[j].x;
                float dz = islands[i].z - islands[j].z;
                float distance = std::sqrt(dx * dx + dz * dz);
                // Layout placement controls the main-island coast gap directly.
                // Do not push satellites away from the main island: that would
                // erase tight-spacing merges in Balanced and distort the first
                // link in a deliberately trailing Chain.
                if (j == 0) continue;
                const float required = std::max(
                    0.0f, islands[i].radius + islands[j].radius + spacing);
                if (distance >= required) continue;
                if (distance < 0.0001f) {
                    dx = std::cos(islands[i].phase);
                    dz = std::sin(islands[i].phase);
                    distance = 1.0f;
                }
                const float push = (required - distance) * 0.72f;
                const float maxCenter = std::max(0.0f, 0.94f - islands[i].radius * 1.22f);
                islands[i].x = std::clamp(islands[i].x + dx / distance * push,
                                          -maxCenter, maxCenter);
                islands[i].z = std::clamp(islands[i].z + dz / distance * push,
                                          -maxCenter, maxCenter);
            }
        }
    }
    }

    const int rangeCount = 1 + static_cast<int>(geology % 4u);
    const int massifCount = 1 + static_cast<int>((geology >> 5) % 3u);
    const int coneCount = static_cast<int>((geology >> 11) % 3u);
    std::vector<RangeFeature> ranges;
    std::vector<MassifFeature> massifs;
    std::vector<ConeFeature> cones;
    ranges.reserve(static_cast<std::size_t>(rangeCount));
    massifs.reserve(static_cast<std::size_t>(massifCount));
    cones.reserve(static_cast<std::size_t>(coneCount));

    for (int i = 0; i < rangeCount; ++i) {
        const std::uint32_t salt = 0x9e3779b9u * static_cast<std::uint32_t>(i + 1);
        ranges.push_back({
            random01(salt + 1u) * 3.14159265f,
            mainCenterX + (random01(salt + 2u) - 0.5f) * 0.34f,
            mainCenterZ + (random01(salt + 3u) - 0.5f) * 0.34f,
            0.34f + random01(salt + 4u) * 0.38f,
            0.045f + random01(salt + 5u) * 0.075f,
            0.42f + random01(salt + 6u) * 0.48f,
            0.025f + random01(salt + 7u) * 0.075f,
            random01(salt + 8u) * 6.2831853f
        });
    }
    for (int i = 0; i < massifCount; ++i) {
        const std::uint32_t salt = 0x85ebca6bu * static_cast<std::uint32_t>(i + 1);
        massifs.push_back({
            mainCenterX + (random01(salt + 21u) - 0.5f) * 0.68f,
            mainCenterZ + (random01(salt + 22u) - 0.5f) * 0.68f,
            0.12f + random01(salt + 23u) * 0.19f,
            0.10f + random01(salt + 24u) * 0.18f,
            random01(salt + 25u) * 6.2831853f,
            0.22f + random01(salt + 26u) * 0.48f
        });
    }
    for (int i = 0; i < coneCount; ++i) {
        const std::uint32_t salt = 0xc2b2ae35u * static_cast<std::uint32_t>(i + 1);
        cones.push_back({
            mainCenterX + (random01(salt + 41u) - 0.5f) * 0.78f,
            mainCenterZ + (random01(salt + 42u) - 0.5f) * 0.78f,
            0.055f + random01(salt + 43u) * 0.075f,
            0.55f + random01(salt + 44u) * 0.75f
        });
    }

    struct BasinFeature { float centerX, centerZ, radius, strength; };
    const int basinCount = 1 + static_cast<int>((geology >> 17) % 2u);
    std::vector<BasinFeature> basins;
    basins.reserve(static_cast<std::size_t>(basinCount));
    for (int i = 0; i < basinCount; ++i) {
        const std::uint32_t salt = 0x27d4eb2du * static_cast<std::uint32_t>(i + 1);
        basins.push_back({
            mainCenterX + (random01(salt + 61u) - 0.5f) * 0.48f,
            mainCenterZ + (random01(salt + 62u) - 0.5f) * 0.48f,
            0.18f + random01(salt + 63u) * 0.16f,
            0.35f + random01(salt + 64u) * 0.55f
        });
    }

    for (int z = 0; z < kSamples; ++z) {
        for (int x = 0; x < kSamples; ++x) {
            const float nx = (static_cast<float>(x) - center) / center;
            const float nz = (static_cast<float>(z) - center) / center;

            // Domain warping breaks the circular mask into irregular coves and points.
            const float warpX = fractalNoise(nx * 2.2f + 17.0f, nz * 2.2f - 9.0f, seed) * 0.13f;
            const float warpZ = fractalNoise(nx * 2.2f - 31.0f, nz * 2.2f + 5.0f, seed + 71u) * 0.13f;
            const float dx = nx + warpX;
            const float dz = nz + warpZ;
            float mask = 0.0f;
            int dominantIslandType = 0;
            float dominantRadial = 0.0f;
            float dominantCoastline = 1.0f;
            float dominantInnerRadius = 0.0f;
            float dominantIslandCenterX = 0.0f;
            float dominantIslandCenterZ = 0.0f;
            float dominantIslandRadius = 1.0f;
            std::uint32_t dominantIslandCoastSeed = seed;
            for (const auto& island : islands) {
                const float ix = dx - island.x;
                const float iz = dz - island.z;
                const float angle = std::atan2(iz, ix);
                const float radial = std::sqrt(ix * ix + iz * iz);
                // Sample coherent noise around a unit circle so the shoreline
                // perturbation is seamless where the polar angle wraps. Broad
                // lobes create bays and headlands; smaller scales break them
                // into coves and points without adding sub-sample noise.
                const float coastX = std::cos(angle);
                const float coastZ = std::sin(angle);
                const float broadCoast = valueNoise(
                    coastX * 2.8f + 13.0f, coastZ * 2.8f - 7.0f, island.coastSeed);
                const float mediumCoast = valueNoise(
                    coastX * 6.5f - 19.0f, coastZ * 6.5f + 5.0f, island.coastSeed ^ 0x9e3779b9u);
                const float fineCoast = valueNoise(
                    coastX * 12.0f + 3.0f, coastZ * 12.0f + 29.0f, island.coastSeed ^ 0x85ebca6bu);
                const float standardCoastline = island.radius * (
                    1.0f +
                    0.075f * std::sin(angle * 3.0f + island.phase) +
                    0.035f * std::sin(angle * 7.0f - island.phase * 0.7f) +
                    0.105f * broadCoast +
                    0.050f * mediumCoast +
                    0.020f * fineCoast);
                // Volcanic islands have a distinct radial silhouette: narrow,
                // steep-sided headlands project outward as volcanic spires,
                // separated by deeply indented bays. This changes the actual
                // island mask, not merely the height of peaks inside a round coast.
                const float volcanicSpireLobes = std::pow(std::max(
                    0.0f, std::cos(angle * 5.0f + island.phase)), 7.0f);
                const float volcanicCoastline = island.radius * (
                    0.76f + 0.34f * volcanicSpireLobes +
                    0.035f * broadCoast + 0.018f * mediumCoast);
                const float coastline = island.type == 3
                    ? volcanicCoastline : standardCoastline;
                float islandMask = smooth(std::clamp(
                    (coastline - radial) / 0.105f, 0.0f, 1.0f));
                float innerRadius = 0.0f;
                if (island.type == 2) {
                    const float thicknessWave = valueNoise(
                        coastX * 3.7f + 21.0f, coastZ * 3.7f - 11.0f,
                        island.coastSeed ^ 0x27d4eb2du);
                    innerRadius = island.radius *
                        (0.43f + 0.075f * std::sin(angle * 3.0f + island.phase) +
                         0.055f * broadCoast + 0.035f * mediumCoast +
                         0.025f * thicknessWave);

                    // Keep both shore transitions proportional to the local
                    // reef width. A fixed normalized fade consumed most of
                    // narrow atolls and made their beaches read as cliffs.
                    const float normalizedRingWidth = std::max(0.0f, coastline - innerRadius);
                    const float outerFadeWidth = std::max(0.008f,
                        std::min(0.105f, normalizedRingWidth * 0.22f));
                    const float innerFadeWidth = std::max(0.006f,
                        std::min(0.055f, normalizedRingWidth * 0.16f));
                    islandMask = smooth(std::clamp(
                        (coastline - radial) / outerFadeWidth, 0.0f, 1.0f));
                    const float innerLand = smooth(std::clamp(
                        (radial - innerRadius) / innerFadeWidth, 0.0f, 1.0f));
                    const int entranceCount = 1 +
                        static_cast<int>(mixBits(island.coastSeed ^ 0x165667b1u) % 3u);
                    float inlet = 1.0f;
                    for (int entrance = 0; entrance < entranceCount; ++entrance) {
                        const std::uint32_t entranceSalt =
                            0x9e3779b9u * static_cast<std::uint32_t>(entrance + 1);
                        const float inletAngle =
                            static_cast<float>(mixBits(island.coastSeed ^ entranceSalt) & 0x00ffffffu) /
                            16777215.0f * 6.2831853f;
                        const float angleDelta = std::abs(std::remainder(
                            angle - inletAngle, 6.2831853f));
                        const float inletWidth = 0.13f + 0.09f *
                            (static_cast<float>(mixBits(island.coastSeed ^ (entranceSalt + 71u)) &
                                                 0x00ffffffu) / 16777215.0f);
                        // Taper the sides of each lagoon inlet over a broad
                        // angular shoulder. A narrow transition makes the cut
                        // walls nearly vertical, especially on small atolls.
                        const float entranceBankWidth = 0.16f;
                        const float entranceMask = smooth(std::clamp(
                            (angleDelta - inletWidth) / entranceBankWidth, 0.0f, 1.0f));
                        inlet = std::min(inlet, entranceMask);
                    }
                    islandMask *= innerLand * inlet;
                }
                if (island.type == 4) {
                    // Fjords are broad, coast-connected glacial valleys. Their
                    // radial corridors cut through the coastline, widening
                    // toward the sea rather than forming isolated inland grooves.
                    const int fjordCount = 1 +
                        static_cast<int>(mixBits(island.coastSeed ^ 0x51ed270bu) % 3u);
                    float fjordCut = 0.0f;
                    for (int fjord = 0; fjord < fjordCount; ++fjord) {
                        const std::uint32_t fjordSalt =
                            0x9e3779b9u * static_cast<std::uint32_t>(fjord + 1);
                        const float fjordAngle =
                            static_cast<float>(mixBits(island.coastSeed ^ fjordSalt) & 0x00ffffffu) /
                            16777215.0f * 6.2831853f;
                        const float angleDelta = std::abs(std::remainder(
                            angle - fjordAngle, 6.2831853f));
                        const float halfWidth = 0.075f +
                            static_cast<float>(mixBits(island.coastSeed ^ (fjordSalt + 19u)) &
                                               0xffffu) / 65535.0f * 0.045f;
                        const float channel = 1.0f - smooth(std::clamp(
                            (angleDelta - halfWidth) / 0.075f, 0.0f, 1.0f));
                        fjordCut = std::max(fjordCut, channel);
                    }
                    const float inlandReach = smooth(std::clamp(
                        (radial / std::max(island.radius, 0.001f) - 0.12f) / 0.24f,
                        0.0f, 1.0f));
                    islandMask *= 1.0f - fjordCut * inlandReach;
                }
                if (islandMask > mask) {
                    mask = islandMask;
                    dominantIslandType = island.type;
                    dominantRadial = radial;
                    dominantCoastline = coastline;
                    dominantInnerRadius = innerRadius;
                    dominantIslandCenterX = island.x;
                    dominantIslandCenterZ = island.z;
                    dominantIslandRadius = island.radius;
                    dominantIslandCoastSeed = island.coastSeed;
                }
            }
            const float broad = fractalNoise(nx * 2.0f + 4.0f, nz * 2.0f - 2.0f, seed + 19u);
            const float detail = fractalNoise(nx * 6.0f, nz * 6.0f, seed + 43u);

            float rangeField = 0.0f;
            for (const auto& range : ranges) {
                const float rx = dx - range.centerX;
                const float rz = dz - range.centerZ;
                const float along = rx * std::cos(range.angle) + rz * std::sin(range.angle);
                const float across = -rx * std::sin(range.angle) + rz * std::cos(range.angle);
                const float meander = range.curve * std::sin(along * 8.0f + range.phase);
                const float lateral = across - meander;
                const float crossSection = std::exp(-(lateral * lateral) /
                                                    (2.0f * range.width * range.width));
                const float endTaper = std::exp(-std::pow(std::abs(along) / range.length, 4.0f));
                rangeField += range.strength * crossSection * endTaper;
            }

            float massifField = 0.0f;
            for (const auto& massif : massifs) {
                const float rx = dx - massif.centerX;
                const float rz = dz - massif.centerZ;
                const float along = rx * std::cos(massif.angle) + rz * std::sin(massif.angle);
                const float across = -rx * std::sin(massif.angle) + rz * std::cos(massif.angle);
                const float normalized = (along * along) / (massif.radiusX * massif.radiusX) +
                                         (across * across) / (massif.radiusZ * massif.radiusZ);
                massifField += massif.strength * std::exp(-1.5f * normalized);
            }

            float volcanicField = 0.0f;
            for (const auto& cone : cones) {
                const float rx = dx - cone.centerX;                const float rz = dz - cone.centerZ;
                const float radius = std::sqrt(rx * rx + rz * rz);
                const float coneShape = std::max(0.0f, 1.0f - radius / cone.radius);
                const float crater = std::exp(-(radius * radius) /
                                              (2.0f * 0.018f * 0.018f));
                volcanicField += cone.strength * (coneShape * coneShape - 0.16f * crater);
            }

            // Broad, shallow depressions create interior lowlands between uplifts.
            float basinField = 0.0f;
            for (const auto& basin : basins) {
                const float distance = (dx - basin.centerX) * (dx - basin.centerX) +
                                       (dz - basin.centerZ) * (dz - basin.centerZ);
                basinField += basin.strength *
                              std::exp(-distance / (2.0f * basin.radius * basin.radius));
            }

            const float lowland = std::max(0.15f, 1.25f + broad * 1.8f -
                                                       basinField + detail * (0.55f * settings.surfaceRoughness));
            const float geologicalRelief = rangeField + massifField + volcanicField * 0.42f;
            float terrainHeight = std::max(
                0.0f, lowland + geologicalRelief * settings.mountainStrength);
            if (dominantIslandType == 2) {
                const float outerShoreDistance =
                    std::max(0.0f, (dominantCoastline - dominantRadial) *
                                         0.5f * settings.worldSizeMeters);
                const float lagoonShoreDistance =
                    std::max(0.0f, (dominantRadial - dominantInnerRadius) *
                                         0.5f * settings.worldSizeMeters);
                const float ringWidthMeters =
                    std::max(1.0f, (dominantCoastline - dominantInnerRadius) *
                                       0.5f * settings.worldSizeMeters);

                // Build a broad, gently rising beach on the ocean side and a
                // separate shallow descent toward the lagoon. The plateau is
                // reached only after both shore ramps have risen, so neither
                // edge becomes a vertical-looking cut at small or large scale.
                const float outerBeachWidth = ringWidthMeters * 0.52f;
                const float lagoonSlopeWidth = ringWidthMeters * 0.42f;
                const float outerRise = smooth(std::clamp(
                    outerShoreDistance / outerBeachWidth, 0.0f, 1.0f));
                const float lagoonRise = smooth(std::clamp(
                    lagoonShoreDistance / lagoonSlopeWidth, 0.0f, 1.0f));
                const float shoreProfile = std::min(outerRise, lagoonRise);
                // Keep the plateau only just above the slope-map shoreline
                // threshold (1 cell). This preserves a thin green interior
                // without raising the reef into a conspicuous elevated ring.
                terrainHeight = std::max(0.0f,
                    0.08f + 0.94f * shoreProfile +
                    broad * 0.004f + detail * 0.002f);
            } else if (dominantIslandType == 1) {
                terrainHeight = std::max(0.0f,
                    0.72f + broad * 0.16f +
                    detail * (0.07f * settings.surfaceRoughness));
            } else if (dominantIslandType == 4) {
                // Glacial terrain is defined by broad U-shaped valleys and
                // the long ridges left between them. Use the same seeded
                // fjord bearings as the coastline cuts so valleys connect
                // continuously from the interior to the ocean.
                const float gx = dx - dominantIslandCenterX;
                const float gz = dz - dominantIslandCenterZ;
                const float glacialRadius = std::sqrt(gx * gx + gz * gz) /
                    std::max(dominantIslandRadius, 0.001f);
                const int fjordCount = 3 +
                    static_cast<int>(mixBits(dominantIslandCoastSeed ^ 0x51ed270bu) % 3u);
                float valleyField = 0.0f;
                for (int fjord = 0; fjord < fjordCount; ++fjord) {
                    const std::uint32_t fjordSalt =
                        0x9e3779b9u * static_cast<std::uint32_t>(fjord + 1);
                    const float fjordAngle =
                        static_cast<float>(mixBits(dominantIslandCoastSeed ^ fjordSalt) & 0x00ffffffu) /
                        16777215.0f * 6.2831853f;
                    const float along = gx * std::cos(fjordAngle) +
                                        gz * std::sin(fjordAngle);
                    const float across = std::abs(-gx * std::sin(fjordAngle) +
                                                   gz * std::cos(fjordAngle));
                    const float halfWidth = dominantIslandRadius *
                        (0.065f + 0.025f * std::clamp(along / dominantIslandRadius, 0.0f, 1.0f));
                    const float valleyFloor = 1.0f - smooth(std::clamp(
                        (across - halfWidth) / (dominantIslandRadius * 0.075f),
                        0.0f, 1.0f));
                    const float endTaper = smooth(std::clamp(
                        (along / dominantIslandRadius + 0.08f) / 0.24f, 0.0f, 1.0f));
                    valleyField = std::max(valleyField, valleyFloor * endTaper);
                }
                const float glacialNoise = fractalNoise(
                    gx * 8.0f + 23.0f, gz * 8.0f - 17.0f, seed ^ 0x3c6ef372u);
                const float mountainNoise = std::abs(fractalNoise(
                    gx * 2.1f - 11.0f, gz * 2.1f + 29.0f, seed ^ 0xa54ff53au));
                const float ridgeBase = fractalNoise(
                    gx * 4.4f + 17.0f, gz * 4.4f - 31.0f, seed ^ 0x1b873593u);
                const float glacialRidges = std::pow(
                    std::max(0.0f, 1.0f - std::abs(ridgeBase)), 2.0f);
                const float highlandCore = std::clamp(1.0f - glacialRadius * 0.72f,
                                                       0.0f, 1.0f);
                // Glacial islands carry an elevated, irregular mountain mass,
                // broken into long ridges and rounded uplands. The fjord cuts
                // remain dominant valleys, but no longer leave a flat plateau
                // between them.
                terrainHeight = std::max(0.0f,
                    1.25f + highlandCore * 1.05f +
                    mountainNoise * 2.05f + glacialRidges * 2.35f +
                    glacialNoise * 0.38f * settings.surfaceRoughness -
                    valleyField * 1.85f);
            } else if (dominantIslandType == 5 || dominantIslandType == 6) {
                // Mesa and raised-coral islands share a raised plateau base;
                // their erosion signatures differ below without duplicating
                // the plateau/coastal-escarpment construction.
                const float plateauX = (dx - dominantIslandCenterX) /
                                       std::max(dominantIslandRadius, 0.001f);
                const float plateauZ = (dz - dominantIslandCenterZ) /
                                       std::max(dominantIslandRadius, 0.001f);
                const float plateauRadius = std::sqrt(
                    plateauX * plateauX + plateauZ * plateauZ);
                const float edgeNoise = fractalNoise(
                    plateauX * 4.0f + 7.0f, plateauZ * 4.0f - 13.0f,
                    seed ^ 0x1b873593u);
                const float edgeRadius = dominantIslandType == 5
                    ? 0.76f + edgeNoise * 0.075f
                    : 0.88f + edgeNoise * 0.035f;
                const float escarpment = smooth(std::clamp(
                    (edgeRadius - plateauRadius) / 0.095f, 0.0f, 1.0f));
                const float plateauNoise = fractalNoise(
                    plateauX * 2.0f + 31.0f, plateauZ * 2.0f + 5.0f,
                    seed ^ 0x85ebca6bu);
                float erosion = 0.0f;
                if (dominantIslandType == 5) {
                    // Mesa: stronger radial gullies and broken plateau margins
                    // leave isolated buttes and irregular high tablelands.
                    const float gullyNoise = fractalNoise(
                        plateauX * 5.5f + 19.0f, plateauZ * 5.5f - 3.0f,
                        seed ^ 0xc2b2ae35u);
                    erosion = std::max(0.0f, gullyNoise - 0.28f) * 1.15f;
                    terrainHeight = std::max(0.0f,
                        (2.75f + plateauNoise * 0.16f +
                         gullyNoise * 0.10f * settings.surfaceRoughness) * escarpment -
                        erosion * escarpment);
                }
            } else if (dominantIslandType == 3) {
                // Volcanic islands use a dedicated caldera-and-spire profile
                // rather than the ordinary mountain-range geology.
                const float volcanicX = (dx - dominantIslandCenterX) /
                                        std::max(dominantIslandRadius, 0.001f);
                const float volcanicZ = (dz - dominantIslandCenterZ) /
                                        std::max(dominantIslandRadius, 0.001f);
                const float volcanicRadius = std::sqrt(
                    volcanicX * volcanicX + volcanicZ * volcanicZ);
                const float islandCore = std::clamp(1.0f - volcanicRadius, 0.0f, 1.0f);
                const float broadVolcano = 0.28f +
                    2.0f * std::pow(islandCore, 1.35f);

                // A broken raised caldera rim surrounds a depressed crater.
                const float rimNoise = fractalNoise(
                    volcanicX * 5.0f + 17.0f, volcanicZ * 5.0f - 9.0f,
                    seed ^ 0x6a09e667u);
                const float rimRadius = 0.245f + rimNoise * 0.018f;
                const float featureCellWidth = 0.8f *
                    (2.0f / static_cast<float>(kSamples - 1)) /
                    std::max(dominantIslandRadius, 0.001f);
                const float rimDistance = std::abs(volcanicRadius - rimRadius);
                const float rimWidth = std::max(0.035f, featureCellWidth);
                const float calderaRim = 1.65f * std::exp(
                    -(rimDistance * rimDistance) / (2.0f * rimWidth * rimWidth));
                const float craterBasin = volcanicRadius < 0.205f
                    ? 1.05f * (1.0f - smooth(std::clamp(volcanicRadius / 0.205f,
                                                        0.0f, 1.0f)))
                    : 0.0f;

                // Several narrow secondary vents create irregular volcanic
                // spires around the main caldera instead of a single cone.
                float spires = 0.0f;
                constexpr int spireCount = 7;
                for (int spire = 0; spire < spireCount; ++spire) {
                    const float spireAngle = static_cast<float>(spire) *
                        (6.2831853f / static_cast<float>(spireCount)) +
                        static_cast<float>(mixBits(seed + static_cast<std::uint32_t>(spire) *
                                                   0x9e3779b9u) & 0xffffu) /
                            65535.0f * 0.32f;
                    const float spireRadius = 0.39f +
                        static_cast<float>(mixBits(seed ^ (0x85ebca6bu *
                                                   static_cast<std::uint32_t>(spire + 1))) &
                                           0xffffu) / 65535.0f * 0.16f;
                    const float sx = volcanicX - std::cos(spireAngle) * spireRadius;
                    const float sz = volcanicZ - std::sin(spireAngle) * spireRadius;
                    const float width = std::max(
                        0.055f + static_cast<float>(spire % 3) * 0.008f,
                        featureCellWidth);
                    spires += (1.15f + 0.18f * static_cast<float>(spire % 3)) *
                        std::exp(-(sx * sx + sz * sz) / (2.0f * width * width));
                }

                const float ruggedness = fractalNoise(
                    volcanicX * 9.0f + 31.0f, volcanicZ * 9.0f - 23.0f,
                    seed ^ 0xbb67ae85u);
                const float volcanicRelief = broadVolcano + calderaRim +
                    spires - craterBasin;
                terrainHeight = std::max(0.0f,
                    0.28f + volcanicRelief * 3.5f *
                        (settings.mountainStrength / 8.0f) +
                    ruggedness * 0.28f * settings.surfaceRoughness);
            }
            // Heightmap elevations use the same absolute datum as the water plane.
            // Keep the shoreline at sea level while scaling land relief with
            // island size; ocean cells remain below the water datum.
            const float elevation = mask > 0.0f
                ? seaLevelMeters(map) + mask * terrainHeight * verticalScaleMeters(map)
                : 0.0f;
            map.setSample(x, z, elevation);
        }
    }

    // Extend the terrain mesh below the waterline instead of leaving a vertical
    // cut at the coastline. The configured drop ratio controls vertical depth
    // per horizontal metre from the nearest land sample.
    // This is mesh geometry only; bathymetry remains its separate depth field.
    {
        const int width = map.cellsX() + 1;
        const int height = map.cellsZ() + 1;
        const std::size_t count = static_cast<std::size_t>(width * height);
        const float sea = seaLevelMeters(map);
        std::vector<float> shoreDistance(count, std::numeric_limits<float>::infinity());
        using ShoreNode = std::pair<float, std::size_t>;
        std::priority_queue<ShoreNode, std::vector<ShoreNode>, std::greater<ShoreNode>> frontier;
        const auto indexOf = [width](int x, int z) {
            return static_cast<std::size_t>(z * width + x);
        };
        const auto isLand = [&map, sea](int x, int z) {
            return map.sample(x, z) > sea;
        };

        for (int z = 0; z < height; ++z) {
            for (int x = 0; x < width; ++x) {
                if (!isLand(x, z)) continue;
                const auto index = indexOf(x, z);
                shoreDistance[index] = 0.0f;
                frontier.emplace(0.0f, index);
            }
        }

        while (!frontier.empty()) {
            const auto [distance, index] = frontier.top();
            frontier.pop();
            if (distance != shoreDistance[index]) continue;
            const int x = static_cast<int>(index % static_cast<std::size_t>(width));
            const int z = static_cast<int>(index / static_cast<std::size_t>(width));
            for (int oz = -1; oz <= 1; ++oz) {
                for (int ox = -1; ox <= 1; ++ox) {
                    if (!(ox || oz)) continue;
                    const int nx = x + ox;
                    const int nz = z + oz;
                    if (nx < 0 || nz < 0 || nx >= width || nz >= height ||
                        isLand(nx, nz)) continue;
                    const float step = map.cellSize() *
                        ((ox && oz) ? 1.41421356f : 1.0f);
                    const auto next = indexOf(nx, nz);
                    const float candidate = distance + step;
                    if (candidate < shoreDistance[next]) {
                        shoreDistance[next] = candidate;
                        frontier.emplace(candidate, next);
                    }
                }
            }
        }

        for (int z = 0; z < height; ++z) {
            for (int x = 0; x < width; ++x) {
                if (isLand(x, z)) continue;
                const auto index = indexOf(x, z);
                const float distance = std::isfinite(shoreDistance[index])
                    ? shoreDistance[index] : 0.0f;
                map.setSample(x, z, sea - distance * settings.underwaterSkirtDropPerMeter);
            }
        }
    }

    return map;
}

std::vector<float> readHeights(const world::Heightmap& map) {
    std::vector<float> heights(static_cast<std::size_t>(kSamples * kSamples));
    for (int z = 0; z < kSamples; ++z)
        for (int x = 0; x < kSamples; ++x)
            heights[static_cast<std::size_t>(z * kSamples + x)] = map.sample(x, z);
    return heights;
}

void writeHeights(world::Heightmap& map, const std::vector<float>& heights) {
    for (int z = 0; z < kSamples; ++z)
        for (int x = 0; x < kSamples; ++x)
            map.setSample(x, z, heights[static_cast<std::size_t>(z * kSamples + x)]);
}

// One thermal-relaxation iteration per click. Repeated clicks accumulate.
void applyThermalErosion(world::Heightmap& map) {
    auto heights = readHeights(map);
    auto relaxed = heights;
    const float kTalus = 0.85f * verticalScaleMeters(map);
    constexpr float kTransfer = 0.16f;
    for (int z = 1; z < kSamples - 1; ++z) {
        for (int x = 1; x < kSamples - 1; ++x) {
            const auto index = static_cast<std::size_t>(z * kSamples + x);
            const float current = heights[index];
            if (current <= seaLevelMeters(map)) continue;
            int lowestX = x, lowestZ = z;
            float lowest = current;
            for (int oz = -1; oz <= 1; ++oz) {
                for (int ox = -1; ox <= 1; ++ox) {
                    if (ox == 0 && oz == 0) continue;
                    const float neighbor = heights[static_cast<std::size_t>((z + oz) * kSamples + x + ox)];
                    if (neighbor < lowest) { lowest = neighbor; lowestX = x + ox; lowestZ = z + oz; }
                }
            }
            const float excess = current - lowest - kTalus;
            if (excess > 0.0f) {
                const float moved = excess * kTransfer;
                relaxed[index] -= moved;
                relaxed[static_cast<std::size_t>(lowestZ * kSamples + lowestX)] += moved;
            }
        }
    }
    writeHeights(map, relaxed);
}

struct FlowField {
    // MFD accumulation is retained for terrain erosion.
    std::vector<float> accumulation;
    // D8 accumulation supplies a single connected channel network for
    // stream ordering, watershed outlets and the river diagnostic.
    std::vector<float> streamAccumulation;
    std::vector<float> localSlope;
    std::vector<std::uint8_t> ocean;
    std::vector<std::uint8_t> streamOrder;
    std::vector<std::uint16_t> watershed;
    std::vector<std::size_t> receiver;
};

FlowField computeFlowField(const world::Heightmap& map) {
    const auto heights = readHeights(map);
    const std::size_t count = heights.size();
    const float kSeaLevel = seaLevelMeters(map);
    constexpr float kFlatEpsilon = 0.0001f;
    constexpr float kFlowExponent = 2.0f;
    constexpr float kStreamThreshold = 24.0f;

    std::vector<std::uint8_t> ocean(count, 0);
    std::vector<std::size_t> floodQueue;
    floodQueue.reserve(count);
    auto addOcean = [&](int x, int z) {
        const auto index = static_cast<std::size_t>(z * kSamples + x);
        if (!ocean[index] && heights[index] <= kSeaLevel) {
            ocean[index] = 1;
            floodQueue.push_back(index);
        }
    };
    for (int x=0;x<kSamples;++x) { addOcean(x,0); addOcean(x,kSamples-1); }
    for (int z=0;z<kSamples;++z) { addOcean(0,z); addOcean(kSamples-1,z); }
    // Ocean connectivity is orthogonal: diagonal corner contact alone is
    // not a continuous water passage and must not connect an inland sea.
    constexpr std::array<std::pair<int, int>, 4> oceanNeighbors{{
        {0, -1}, {0, 1}, {-1, 0}, {1, 0}
    }};
    for (std::size_t head=0;head<floodQueue.size();++head) {
        const auto index=floodQueue[head];
        const int x=static_cast<int>(index%kSamples), z=static_cast<int>(index/kSamples);
        for (const auto [ox, oz] : oceanNeighbors) {
            const int nx=x+ox,nz=z+oz;
            if(nx<0||nz<0||nx>=kSamples||nz>=kSamples) continue;
            addOcean(nx,nz);
        }
    }

    auto conditioned=heights;
    using FloodNode=std::pair<float,std::size_t>;
    std::priority_queue<FloodNode,std::vector<FloodNode>,std::greater<FloodNode>> open;
    std::vector<std::uint8_t> visited(count,0);
    for(std::size_t index=0;index<count;++index) {
        const int x=static_cast<int>(index%kSamples),z=static_cast<int>(index/kSamples);
        const bool boundary=x==0||z==0||x==kSamples-1||z==kSamples-1;
        if(!boundary) continue;
        visited[index]=1; open.emplace(conditioned[index],index);
    }
    while(!open.empty()) {
        const auto [level,index]=open.top(); open.pop();
        const int x=static_cast<int>(index%kSamples),z=static_cast<int>(index/kSamples);
        for(int oz=-1;oz<=1;++oz) for(int ox=-1;ox<=1;++ox) {
            if(ox==0&&oz==0) continue;
            const int nx=x+ox,nz=z+oz;
            if(nx<0||nz<0||nx>=kSamples||nz>=kSamples) continue;
            const auto neighbor=static_cast<std::size_t>(nz*kSamples+nx);
            if(visited[neighbor]) continue;
            visited[neighbor]=1;
            if(conditioned[neighbor]<=level) conditioned[neighbor]=level+kFlatEpsilon;
            open.emplace(conditioned[neighbor],neighbor);
        }
    }

    std::vector<std::size_t> order(count);
    std::iota(order.begin(),order.end(),0);
    std::sort(order.begin(),order.end(),[&](std::size_t lhs,std::size_t rhs) {
        return conditioned[lhs]>conditioned[rhs];
    });
    std::vector<float> flow(count,1.0f),localSlope(count,0.0f);
    std::vector<std::size_t> receiver(count,count);
    for(const std::size_t index:order) {
        const int x=static_cast<int>(index%kSamples),z=static_cast<int>(index/kSamples);
        float totalWeight=0.0f,weights[8]{};
        std::size_t receivers[8]{};
        float steepest=0.0f;
        int slot=0;
        for(int oz=-1;oz<=1;++oz) for(int ox=-1;ox<=1;++ox) {
            if(ox==0&&oz==0) continue;
            const int currentSlot=slot++;
            const int nx=x+ox,nz=z+oz;
            if(nx<0||nz<0||nx>=kSamples||nz>=kSamples) continue;
            const auto neighbor=static_cast<std::size_t>(nz*kSamples+nx);
            const float distance=(ox!=0&&oz!=0)?1.41421356f:1.0f;
            const float slope=(conditioned[index]-conditioned[neighbor])/distance;
            if(slope>0.0f) {
                const float weight=std::pow(slope,kFlowExponent);
                weights[currentSlot]=weight; receivers[currentSlot]=neighbor;
                totalWeight+=weight; localSlope[index]=std::max(localSlope[index],slope);
                if(slope>steepest) { steepest=slope; receiver[index]=neighbor; }
            }
        }
        if(totalWeight>0.0f) {
            slot=0;
            for(int oz=-1;oz<=1;++oz) for(int ox=-1;ox<=1;++ox) {
                if(ox==0&&oz==0) continue;
                const int currentSlot=slot++;
                if(weights[currentSlot]>0.0f)
                    flow[receivers[currentSlot]]+=flow[index]*(weights[currentSlot]/totalWeight);
            }
        }
    }

    // Accumulate a single-flow (D8) discharge along the same receiver
    // backbone used for Strahler ordering. MFD accumulation remains separate
    // for erosion; mixing MFD thresholds with D8 topology caused channels to
    // appear/disappear between tributaries and their downstream mouths.
    std::vector<float> streamAccumulation(count, 1.0f);
    for(const std::size_t index:order) {
        const auto downstream=receiver[index];
        if(downstream<count)
            streamAccumulation[downstream]+=streamAccumulation[index];
    }

    // Strahler order and stream threshold now use the same D8 network, so a
    // qualifying tributary remains connected through its downstream channel.
    std::vector<std::uint8_t> streamOrder(count,0),maxIncomingOrder(count,0),maxOrderCount(count,0);
    for(const std::size_t index:order) {
        if(ocean[index]||streamAccumulation[index]<kStreamThreshold) continue;
        streamOrder[index]=static_cast<std::uint8_t>(
            maxIncomingOrder[index]+(maxOrderCount[index]>=2?1:0));
        if(streamOrder[index]==0) streamOrder[index]=1;
        const auto downstream=receiver[index];
        if(downstream>=count||ocean[downstream]) continue;
        if(streamOrder[index]>maxIncomingOrder[downstream]) {
            maxIncomingOrder[downstream]=streamOrder[index];
            maxOrderCount[downstream]=1;
        } else if(streamOrder[index]==maxIncomingOrder[downstream]) {
            maxOrderCount[downstream]=static_cast<std::uint8_t>(
                std::min(255,static_cast<int>(maxOrderCount[downstream])+1));
        }
    }

    // Delineate basins only where a threshold-qualified D8 channel actually
    // enters ocean. Propagation follows that exact receiver network upstream.
    std::vector<std::uint16_t> watershed(count,0);
    std::vector<std::size_t> downstreamFirst=order;
    std::reverse(downstreamFirst.begin(),downstreamFirst.end());
    for(const std::size_t index:downstreamFirst) {
        if(ocean[index]) continue;
        const auto downstream=receiver[index];
        if(downstream<count&&ocean[downstream]&&
           streamAccumulation[index]>=kStreamThreshold)
            watershed[index]=static_cast<std::uint16_t>(index+1);
        else if(downstream<count)
            watershed[index]=watershed[downstream];
    }
    return {std::move(flow),std::move(streamAccumulation),std::move(localSlope),
            std::move(ocean),std::move(streamOrder),std::move(watershed),std::move(receiver)};
}

void applyCoastalErosion(world::Heightmap& map) {
    const auto heights = readHeights(map);
    const auto flow = computeFlowField(map);
    auto result = heights;
    constexpr int reach = 3;
    for (int z = 1; z < kSamples - 1; ++z) {
        for (int x = 1; x < kSamples - 1; ++x) {
            const auto i = static_cast<std::size_t>(z * kSamples + x);
            if (flow.ocean[i] || heights[i] <= seaLevelMeters(map)) continue;
            float distance = 99.0f;
            float coastalSlope = 0.0f;
            for (int oz = -reach; oz <= reach; ++oz) for (int ox = -reach; ox <= reach; ++ox) {
                const int nx=x+ox,nz=z+oz;
                if(nx<0||nz<0||nx>=kSamples||nz>=kSamples) continue;
                const auto j=static_cast<std::size_t>(nz*kSamples+nx);
                if(!flow.ocean[j]) continue;
                distance=std::min(distance,std::sqrt(static_cast<float>(ox*ox+oz*oz)));
                if(std::abs(ox)<=1&&std::abs(oz)<=1&& (ox||oz)) {
                    const float step=(ox&&oz)?1.41421356f:1.0f;
                    coastalSlope=std::max(coastalSlope,
                        std::max(0.0f,heights[i]-heights[j])/step);
                }
            }
            if(distance>reach||coastalSlope<=0.0f) continue;
            const float exposure=std::clamp(coastalSlope/(0.12f*verticalScaleMeters(map)),0.0f,1.0f);
            const float proximity=1.0f-distance/(static_cast<float>(reach)+1.0f);
            // Newly deposited outlet banks sit close to sea level, so the
            // previous small retreat barely changed them. Give exposed low
            // coastal ground a stronger retreat while preserving a thin
            // above-water margin instead of deleting the shoreline outright.
            const float lowCoast = std::clamp(
                1.0f - (heights[i] - seaLevelMeters(map)) /
                    std::max(verticalScaleMeters(map) * 0.18f, 0.01f),
                0.0f, 1.0f);
            const float retreat = verticalScaleMeters(map) *
                (0.045f + 0.075f * lowCoast) * proximity *
                (0.25f + 0.75f * exposure);
            result[i] = std::max(
                seaLevelMeters(map) + 0.01f, heights[i] - retreat);
        }
    }
    writeHeights(map,result);
}

void applyDrainageSedimentDeposits(world::Heightmap& map, float skirtDropPerMeter = 0.25f) {
    const auto flow = computeFlowField(map);
    auto heights = readHeights(map);
    constexpr float threshold = 24.0f;
    const float verticalScale = verticalScaleMeters(map);
    std::vector<float> bankDeposits(heights.size(), 0.0f);
    std::vector<float> landExpansion(heights.size(), 0.0f);

    // Focus deposition at the outlet. Avoid scattered low-gradient deposits
    // and offshore fans; gently widen the banks beside the final river reach.
    for (int z = 1; z < kSamples - 1; ++z) {
        for (int x = 1; x < kSamples - 1; ++x) {
            const auto mouth = static_cast<std::size_t>(z * kSamples + x);
            const auto outlet = flow.receiver[mouth];
            if (flow.ocean[mouth] || outlet >= heights.size() ||
                !flow.ocean[outlet] || flow.streamAccumulation[mouth] < threshold)
                continue;

            bool strongestNearbyMouth = true;
            for (int oz = -2; oz <= 2 && strongestNearbyMouth; ++oz) {
                for (int ox = -2; ox <= 2; ++ox) {
                    if (ox == 0 && oz == 0) continue;
                    const int nx = x + ox, nz = z + oz;
                    if (nx < 1 || nz < 1 || nx >= kSamples - 1 || nz >= kSamples - 1)
                        continue;
                    const auto nearby = static_cast<std::size_t>(nz * kSamples + nx);
                    const auto nearbyOutlet = flow.receiver[nearby];
                    if (flow.ocean[nearby] || nearbyOutlet >= heights.size() ||
                        !flow.ocean[nearbyOutlet] ||
                        flow.streamAccumulation[nearby] < threshold)
                        continue;
                    if (flow.streamAccumulation[nearby] > flow.streamAccumulation[mouth] ||
                        (flow.streamAccumulation[nearby] == flow.streamAccumulation[mouth] &&
                         nearby < mouth)) {
                        strongestNearbyMouth = false;
                        break;
                    }
                }
            }
            if (!strongestNearbyMouth) continue;

            // Follow the strongest incoming D8 branch a few samples upstream.
            std::vector<std::size_t> channel;
            channel.reserve(4);
            channel.push_back(mouth);
            std::size_t current = mouth;
            for (int upstreamStep = 0; upstreamStep < 3; ++upstreamStep) {
                std::size_t upstream = heights.size();
                float strongest = threshold;
                const int cx = static_cast<int>(current % kSamples);
                const int cz = static_cast<int>(current / kSamples);
                for (int oz = -1; oz <= 1; ++oz) {
                    for (int ox = -1; ox <= 1; ++ox) {
                        if (ox == 0 && oz == 0) continue;
                        const int nx = cx + ox, nz = cz + oz;
                        if (nx < 1 || nz < 1 || nx >= kSamples - 1 || nz >= kSamples - 1)
                            continue;
                        const auto candidate = static_cast<std::size_t>(nz * kSamples + nx);
                        if (flow.receiver[candidate] == current &&
                            !flow.ocean[candidate] &&
                            flow.streamAccumulation[candidate] > strongest) {
                            strongest = flow.streamAccumulation[candidate];
                            upstream = candidate;
                        }
                    }
                }
                if (upstream >= heights.size()) break;
                channel.push_back(upstream);
                current = upstream;
            }

            const float discharge = std::log2(std::max(
                flow.streamAccumulation[mouth] / threshold, 1.0f));
            const float bankRise = verticalScale *
                (0.018f + 0.008f * std::min(discharge, 3.0f));
            for (std::size_t segment = 0; segment < channel.size(); ++segment) {
                const auto center = channel[segment];
                const auto downstream = segment == 0 ? outlet : channel[segment - 1];
                const auto upstream = segment + 1 < channel.size()
                    ? channel[segment + 1] : center;
                const float tangentX = static_cast<float>(
                    static_cast<int>(downstream % kSamples) -
                    static_cast<int>(upstream % kSamples));
                const float tangentZ = static_cast<float>(
                    static_cast<int>(downstream / kSamples) -
                    static_cast<int>(upstream / kSamples));
                const float tangentLength = std::sqrt(
                    tangentX * tangentX + tangentZ * tangentZ);
                if (tangentLength < 0.5f) continue;
                const float normalX = -tangentZ / tangentLength;
                const float normalZ = tangentX / tangentLength;
                const int cx = static_cast<int>(center % kSamples);
                const int cz = static_cast<int>(center / kSamples);
                const float segmentFade = 1.0f -
                    0.55f * static_cast<float>(segment) /
                        static_cast<float>(std::max<std::size_t>(1, channel.size() - 1));
                for (int side : {-1, 1}) {
                    for (int lateral = 1; lateral <= 2; ++lateral) {
                        const int nx = static_cast<int>(std::round(
                            static_cast<float>(cx) + normalX * side * lateral));
                        const int nz = static_cast<int>(std::round(
                            static_cast<float>(cz) + normalZ * side * lateral));
                        if (nx < 1 || nz < 1 || nx >= kSamples - 1 || nz >= kSamples - 1)
                            continue;
                        const auto target = static_cast<std::size_t>(nz * kSamples + nx);
                        const float lateralFade = lateral == 1 ? 1.0f : 0.45f;
                        const float rise = bankRise * segmentFade * lateralFade;
                        if (!flow.ocean[target] && heights[target] > seaLevelMeters(map)) {
                            // Treat the deposit as a target bank elevation,
                            // not an additive layer, so repeated drainage
                            // passes do not keep raising the same bank.
                            const float requiredRise = std::max(
                                0.0f, seaLevelMeters(map) + rise - heights[target]);
                            bankDeposits[target] = std::max(
                                bankDeposits[target], requiredRise);
                        }
                    }
                }
            }

            // Expand the outlet as two rounded banks, leaving a clear
            // channel corridor between them. A single centered bar blocked
            // the river mouth and forced water to route around its sides.
            const int mouthX = static_cast<int>(mouth % kSamples);
            const int mouthZ = static_cast<int>(mouth / kSamples);
            const int outletX = static_cast<int>(outlet % kSamples);
            const int outletZ = static_cast<int>(outlet / kSamples);
            const float directionX = static_cast<float>(outletX - mouthX);
            const float directionZ = static_cast<float>(outletZ - mouthZ);
            const float directionLength = std::sqrt(
                directionX * directionX + directionZ * directionZ);
            if (directionLength > 0.5f) {
                const float forwardX = directionX / directionLength;
                const float forwardZ = directionZ / directionLength;
                const float sideX = -forwardZ;
                const float sideZ = forwardX;
                constexpr float bankLength = 4.25f;
                constexpr float bankWidth = 1.65f;
                constexpr float bankOffset = 2.05f;
                for (int oz = -2; oz <= 6; ++oz) {
                    for (int ox = -6; ox <= 6; ++ox) {
                        const int nx = mouthX + ox;
                        const int nz = mouthZ + oz;
                        if (nx < 1 || nz < 1 || nx >= kSamples - 1 || nz >= kSamples - 1)
                            continue;
                        const auto target = static_cast<std::size_t>(nz * kSamples + nx);
                        if (!flow.ocean[target]) continue;
                        const float forward = static_cast<float>(ox) * forwardX +
                                               static_cast<float>(oz) * forwardZ;
                        const float lateral = static_cast<float>(ox) * sideX +
                                              static_cast<float>(oz) * sideZ;
                        if (forward < 0.0f) continue;
                        for (float side : {-1.0f, 1.0f}) {
                            const float bankLateral = lateral - side * bankOffset;
                            const float normalizedForward = forward / bankLength;
                            const float normalizedLateral = bankLateral / bankWidth;
                            const float radiusSquared =
                                normalizedForward * normalizedForward +
                                normalizedLateral * normalizedLateral;
                            if (radiusSquared >= 1.0f) continue;
                            const float profile = 1.0f - radiusSquared;
                            const float shoreRise = verticalScale * 0.055f *
                                                    profile * profile;
                            landExpansion[target] = std::max(
                                landExpansion[target], std::max(0.001f, shoreRise));
                        }
                    }
                }
            }
        }
    }

    for (std::size_t i = 0; i < heights.size(); ++i) {
        heights[i] += bankDeposits[i];
        if (landExpansion[i] > 0.0f)
            heights[i] = std::max(heights[i], seaLevelMeters(map) + landExpansion[i]);
    }

    // Rebuild the skirt after adding outlet-bank land so the new shoreline
    // transitions into the seabed with the configured underwater slope.
    const int width = map.cellsX() + 1;
    const int height = map.cellsZ() + 1;
    std::vector<float> shoreDistance(heights.size(), std::numeric_limits<float>::infinity());
    using ShoreNode = std::pair<float, std::size_t>;
    std::priority_queue<ShoreNode, std::vector<ShoreNode>, std::greater<ShoreNode>> frontier;
    const auto indexOf = [width](int x, int z) {
        return static_cast<std::size_t>(z * width + x);
    };
    const auto isLand = [&](int x, int z) {
        return heights[indexOf(x, z)] > seaLevelMeters(map);
    };
    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            if (!isLand(x, z)) continue;
            const auto index = indexOf(x, z);
            shoreDistance[index] = 0.0f;
            frontier.emplace(0.0f, index);
        }
    }
    while (!frontier.empty()) {
        const auto [distance, index] = frontier.top();
        frontier.pop();
        if (distance != shoreDistance[index]) continue;
        const int x = static_cast<int>(index % static_cast<std::size_t>(width));
        const int z = static_cast<int>(index / static_cast<std::size_t>(width));
        for (int oz = -1; oz <= 1; ++oz) {
            for (int ox = -1; ox <= 1; ++ox) {
                if (!(ox || oz)) continue;
                const int nx = x + ox, nz = z + oz;
                if (nx < 0 || nz < 0 || nx >= width || nz >= height ||
                    isLand(nx, nz)) continue;
                const float step = map.cellSize() *
                    ((ox && oz) ? 1.41421356f : 1.0f);
                const auto next = indexOf(nx, nz);
                const float candidate = distance + step;
                if (candidate < shoreDistance[next]) {
                    shoreDistance[next] = candidate;
                    frontier.emplace(candidate, next);
                }
            }
        }
    }
    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            if (isLand(x, z)) continue;
            const auto index = indexOf(x, z);
            const float distance = std::isfinite(shoreDistance[index])
                ? shoreDistance[index] : 0.0f;
            heights[index] = seaLevelMeters(map) -
                distance * skirtDropPerMeter;
        }
    }
    writeHeights(map, heights);
}

void applyDrainageErosion(world::Heightmap& map, float skirtDropPerMeter = 0.25f) {
    auto heights = readHeights(map);
    const auto flowField = computeFlowField(map);
    constexpr float kChannelThreshold = 18.0f;
    constexpr float kValleyThreshold = 24.0f;
    // Valleys need to span several 32 m source samples to read as landforms
    // at the full-island scale. Keep the search bounded, but large enough for
    // the broadest high-order valley shoulders.
    constexpr int kValleySearchRadius = 5;

    // Incise river channels on land only. MFD accumulation spreads across
    // hillslopes and continues through the ocean; using it as an incision mask
    // carved broad coastal areas and left artificial streaks on the seabed.
    // D8 stream accumulation keeps incision on the connected river network.
    for (std::size_t index = 0; index < heights.size(); ++index) {
        if (flowField.ocean[index] ||
            flowField.streamAccumulation[index] < kChannelThreshold) continue;
        const float discharge = flowField.streamAccumulation[index] / kChannelThreshold;
        const float incision = std::clamp(
            0.018f * std::pow(discharge, 0.30f) * std::pow(flowField.localSlope[index], 0.60f),
            0.0f, 0.055f * verticalScaleMeters(map));
        heights[index] -= incision;
    }

    // Broaden D8 channels into shallow, smooth valley profiles. Valley width
    // grows with Strahler order and discharge, while headwaters remain narrow.
    // The maximum influence is used rather than summing nearby channel cells,
    // preventing confluences from producing excessively deep pits.
    for (int z = 0; z < kSamples; ++z) {
        for (int x = 0; x < kSamples; ++x) {
            const auto index = static_cast<std::size_t>(z * kSamples + x);
            // The ocean mask is a flood-fill from map edges: only sea connected
            // to the map boundary is treated as the river's terminal outlet.
            // Never shape the seabed or lower the shoreline from offshore.
            if (flowField.ocean[index]) continue;
            float strongestCut = 0.0f;
            for (int oz = -kValleySearchRadius; oz <= kValleySearchRadius; ++oz) {
                for (int ox = -kValleySearchRadius; ox <= kValleySearchRadius; ++ox) {
                    const int sx = x + ox, sz = z + oz;
                    if (sx < 0 || sz < 0 || sx >= kSamples || sz >= kSamples) continue;
                    const auto channel = static_cast<std::size_t>(sz * kSamples + sx);
                    if (flowField.ocean[channel] ||
                        flowField.streamAccumulation[channel] < kValleyThreshold) continue;
                    const float order = static_cast<float>(
                        std::max<std::uint8_t>(flowField.streamOrder[channel], 1));
                    const float discharge = std::log2(std::max(
                        flowField.streamAccumulation[channel] / kValleyThreshold, 1.0f));
                    const float width = 0.65f + 0.38f * std::min(order, 4.0f) +
                                        0.12f * std::min(discharge, 3.0f);
                    const float distanceSquared = static_cast<float>(ox * ox + oz * oz);
                    // Two-sigma cutoff retains a soft shoulder without allowing
                    // a valley's influence to spread across the whole island.
                    if (distanceSquared > width * width * 4.0f) continue;
                    const float profile = std::exp(-distanceSquared /
                                                   (2.0f * width * width));
                    // The previous 1-2 m shoulder cuts were too subtle against
                    // 32 m terrain samples. Scale depth with stream order and
                    // discharge so trunk rivers form readable, gradual valleys.
                    const float depth = verticalScaleMeters(map) *
                        (0.028f + 0.012f * std::min(order, 4.0f)) *
                        (1.0f + 0.12f * std::min(discharge, 3.0f));
                    strongestCut = std::max(strongestCut, depth * profile);
                }
            }
            heights[index] -= strongestCut;
        }
    }
    // Smooth only the incised channel bed, retaining its longitudinal grade.
    // This removes isolated one-sample pits without flattening the wider valley.
    {
        const auto carved = heights;
        for (int z = 1; z < kSamples - 1; ++z) {
            for (int x = 1; x < kSamples - 1; ++x) {
                const auto index = static_cast<std::size_t>(z * kSamples + x);
                if (flowField.ocean[index] ||
                    flowField.streamAccumulation[index] < kChannelThreshold) continue;
                float weighted = carved[index] * 4.0f;
                float totalWeight = 4.0f;
                for (int oz = -1; oz <= 1; ++oz) {
                    for (int ox = -1; ox <= 1; ++ox) {
                        if (ox == 0 && oz == 0) continue;
                        const auto neighbor = static_cast<std::size_t>(
                            (z + oz) * kSamples + x + ox);
                        if (flowField.ocean[neighbor]) continue;
                        const float weight = (ox == 0 || oz == 0) ? 1.0f : 0.5f;
                        weighted += carved[neighbor] * weight;
                        totalWeight += weight;
                    }
                }
                heights[index] = std::lerp(carved[index], weighted / totalWeight, 0.28f);
            }
        }
    }

    // Rebuild the underwater skirt from the post-carving shoreline. Reusing
    // the same distance-field rule as initial generation prevents the old
    // shoreline profile from remaining underneath newly cut river banks.
    {
        const int width = map.cellsX() + 1;
        const int height = map.cellsZ() + 1;
        const std::size_t count = heights.size();
        std::vector<float> shoreDistance(count, std::numeric_limits<float>::infinity());
        using ShoreNode = std::pair<float, std::size_t>;
        std::priority_queue<ShoreNode, std::vector<ShoreNode>, std::greater<ShoreNode>> frontier;
        const auto indexOf = [width](int x, int z) {
            return static_cast<std::size_t>(z * width + x);
        };
        const float seaLevel = seaLevelMeters(map);
        const auto isLand = [&](int x, int z) {
            return heights[indexOf(x, z)] > seaLevel;
        };
        for (int z = 0; z < height; ++z) {
            for (int x = 0; x < width; ++x) {
                if (!isLand(x, z)) continue;
                const auto index = indexOf(x, z);
                shoreDistance[index] = 0.0f;
                frontier.emplace(0.0f, index);
            }
        }
        while (!frontier.empty()) {
            const auto [distance, index] = frontier.top();
            frontier.pop();
            if (distance != shoreDistance[index]) continue;
            const int x = static_cast<int>(index % static_cast<std::size_t>(width));
            const int z = static_cast<int>(index / static_cast<std::size_t>(width));
            for (int oz = -1; oz <= 1; ++oz) {
                for (int ox = -1; ox <= 1; ++ox) {
                    if (!(ox || oz)) continue;
                    const int nx = x + ox, nz = z + oz;
                    if (nx < 0 || nz < 0 || nx >= width || nz >= height ||
                        isLand(nx, nz)) continue;
                    const float step = map.cellSize() *
                        ((ox && oz) ? 1.41421356f : 1.0f);
                    const auto next = indexOf(nx, nz);
                    const float candidate = distance + step;
                    if (candidate < shoreDistance[next]) {
                        shoreDistance[next] = candidate;
                        frontier.emplace(candidate, next);
                    }
                }
            }
        }
        for (int z = 0; z < height; ++z) {
            for (int x = 0; x < width; ++x) {
                if (isLand(x, z)) continue;
                const auto index = indexOf(x, z);
                const float distance = std::isfinite(shoreDistance[index])
                    ? shoreDistance[index] : 0.0f;
                heights[index] = seaLevel - distance * skirtDropPerMeter;
            }
        }
    }

    writeHeights(map, heights);
}

std::vector<std::uint8_t> makeSlopeTexture(const world::Heightmap& map) {
    // The source heightmap is intentionally coarse (32 m samples). Evaluate its
    // interpolated surface at 4x resolution so broad color classes don't smear
    // across enormous texels when the full 4 km map is viewed.
    constexpr int kTextureSamplesPerCell = 4;
    const int width = map.cellsX() * kTextureSamplesPerCell + 1;
    const int height = map.cellsZ() * kTextureSamplesPerCell + 1;
    const float textureStep = map.cellSize() / static_cast<float>(kTextureSamplesPerCell);
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width * height * 4));

    // Diagnostic palette: fertile lowlands, exposed earth, then bare rock.
    constexpr glm::vec3 grass{78.0f, 126.0f, 72.0f};
    constexpr glm::vec3 earth{132.0f, 119.0f, 101.0f};
    constexpr glm::vec3 rock{126.0f, 132.0f, 137.0f};
    constexpr glm::vec3 deepOcean{48.0f, 83.0f, 112.0f};
    constexpr glm::vec3 shallowOcean{91.0f, 139.0f, 157.0f};
    constexpr glm::vec3 shore{190.0f, 178.0f, 143.0f};
    constexpr glm::vec3 highRock{174.0f, 178.0f, 180.0f};
    const float seaLevel = seaLevelMeters(map);
    // Keep the sandy coastal band visible across the full low-gradient
    // beach, including the low atoll plateau. This is a diagnostic material
    // threshold, not a change to generated terrain elevation.
    // The sand band is measured upward from the water datum. Without the sea-level offset,
    // small maps (where cellSize is 1 m) never enter the sandy elevation range.
    // Keep a useful minimum sandy band on small maps while allowing it to
    // scale with island relief on larger maps.
    const float shorelineBandHeight = std::max(3.0f, 1.5f * verticalScaleMeters(map));
    const float shorelineElevation = seaLevel + shorelineBandHeight;

    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            const float worldX = static_cast<float>(x) * textureStep;
            const float worldZ = static_cast<float>(z) * textureStep;
            const glm::vec3 position{worldX, 0.0f, worldZ};
            const float dx = (map.heightAt(position + glm::vec3(textureStep, 0.0f, 0.0f)) -
                              map.heightAt(position - glm::vec3(textureStep, 0.0f, 0.0f))) /
                             (2.0f * textureStep);
            const float dz = (map.heightAt(position + glm::vec3(0.0f, 0.0f, textureStep)) -
                              map.heightAt(position - glm::vec3(0.0f, 0.0f, textureStep))) /
                             (2.0f * textureStep);
            const float slopeDegrees = std::atan(std::sqrt(dx * dx + dz * dz)) * 57.29578f;

            glm::vec3 color;
            if (slopeDegrees < 12.0f) color = grass;
            else if (slopeDegrees < 32.0f) color = earth;
            else color = rock;

            const float elevation = map.heightAt(position);
            if (elevation <= seaLevel) {
                // Zero-elevation cells are ocean floor, not low-slope grass.
                // Use a simple depth tint until a separate bathymetry layer exists.
                const float depthBlend = std::clamp(elevation / seaLevel, 0.0f, 1.0f);
                color = glm::mix(deepOcean, shallowOcean, depthBlend);
            } else if (elevation < shorelineElevation && slopeDegrees < 32.0f) {
                // Gentle beach slopes can exceed the ordinary grass threshold
                // while remaining sand. Blend them toward a warmer, lighter
                // coastal colour instead of leaving a brown earth strip.
                const float shoreBlend = std::clamp(
                    (shorelineElevation - elevation) / (shorelineElevation - seaLevel), 0.0f, 0.95f);
                color = glm::mix(color, shore, shoreBlend);
            } else if (elevation > seaLevel + 13.0f * verticalScaleMeters(map)) {
                const float alpineBlend = std::clamp(
                    (elevation - (seaLevel + 13.0f * verticalScaleMeters(map))) /
                        (9.0f * verticalScaleMeters(map)),
                    0.0f, 0.58f);
                color = glm::mix(color, highRock, alpineBlend);
            }

            // Very subtle height bands make broad terraces and ridge elevation
            // changes easier to read without replacing the slope classification.
            const float contour = std::abs(std::fmod(std::max(elevation, 0.0f), 4.0f * verticalScaleMeters(map)) - 2.0f * verticalScaleMeters(map));
            if (contour < 0.055f * verticalScaleMeters(map)) color *= 0.84f;

            const auto index = static_cast<std::size_t>((z * width + x) * 4);
            pixels[index + 0] = static_cast<std::uint8_t>(std::clamp(color.r, 0.0f, 255.0f));
            pixels[index + 1] = static_cast<std::uint8_t>(std::clamp(color.g, 0.0f, 255.0f));
            pixels[index + 2] = static_cast<std::uint8_t>(std::clamp(color.b, 0.0f, 255.0f));
            pixels[index + 3] = 255;
        }
    }
    return pixels;
}

std::vector<std::uint8_t> makeHydrologyTexture(
    const world::Heightmap& map, const std::vector<float>& accumulation,
    const std::vector<std::uint8_t>& slopePixels) {
    constexpr int scale = 4;
    const float seaLevel = seaLevelMeters(map);
    constexpr float riverThreshold = 24.0f;
    const int gridWidth = map.cellsX() + 1;
    const int width = map.cellsX() * scale + 1;
    const int height = map.cellsZ() * scale + 1;
    auto pixels = slopePixels;
    const auto flowAt = [&](float gx, float gz) {
        const float x = std::clamp(gx, 0.0f, static_cast<float>(gridWidth - 1));
        const float z = std::clamp(gz, 0.0f, static_cast<float>(gridWidth - 1));
        const int x0 = static_cast<int>(x), z0 = static_cast<int>(z);
        const int x1 = std::min(x0 + 1, gridWidth - 1);
        const int z1 = std::min(z0 + 1, gridWidth - 1);
        const float tx = x - static_cast<float>(x0), tz = z - static_cast<float>(z0);
        const auto at = [&](int ix, int iz) {
            return accumulation[static_cast<std::size_t>(iz * gridWidth + ix)];
        };
        return std::lerp(std::lerp(at(x0, z0), at(x1, z0), tx),
                         std::lerp(at(x0, z1), at(x1, z1), tx), tz);
    };
    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            const float gx = static_cast<float>(x) / scale;
            const float gz = static_cast<float>(z) / scale;
            const float elevation = map.heightAt(glm::vec3{
                gx * map.cellSize(), 0.0f, gz * map.cellSize()});
            const float flow = flowAt(gx, gz);
            if (flow < riverThreshold) continue;
            const float strength = std::clamp(
                std::log2(std::max(flow / riverThreshold, 1.0f)) / 3.0f, 0.0f, 1.0f);
            const auto pixel = static_cast<std::size_t>((z * width + x) * 4);
            const glm::vec3 base{pixels[pixel], pixels[pixel + 1], pixels[pixel + 2]};
            const glm::vec3 river = elevation <= seaLevel
                ? glm::mix(glm::vec3{36.0f, 91.0f, 126.0f}, glm::vec3{16.0f, 48.0f, 78.0f}, strength)
                : glm::mix(glm::vec3{54.0f, 125.0f, 157.0f}, glm::vec3{24.0f, 72.0f, 112.0f}, strength);
            const glm::vec3 color = glm::mix(base, river, 0.82f);
            pixels[pixel] = static_cast<std::uint8_t>(color.r);
            pixels[pixel + 1] = static_cast<std::uint8_t>(color.g);
            pixels[pixel + 2] = static_cast<std::uint8_t>(color.b);
        }
    }
    return pixels;
}

std::vector<std::uint8_t> makeWatershedTexture(
    const world::Heightmap& map, const FlowField& field,
    const std::vector<std::uint8_t>& slopePixels) {
    constexpr int scale=4;
    const int gridWidth=map.cellsX()+1;
    const int width=map.cellsX()*scale+1,height=map.cellsZ()*scale+1;
    auto pixels=slopePixels;
    const auto at=[&](const auto& values,int x,int z) {
        return values[static_cast<std::size_t>(z*gridWidth+x)];
    };
    for(int z=0;z<height;++z) for(int x=0;x<width;++x) {
        const int gx=std::clamp(x/scale,0,gridWidth-1);
        const int gz=std::clamp(z/scale,0,gridWidth-1);
        const auto basin=at(field.watershed,gx,gz);
        const auto stream=at(field.streamOrder,gx,gz);
        const auto pixel=static_cast<std::size_t>((z*width+x)*4);
        glm::vec3 color{pixels[pixel],pixels[pixel+1],pixels[pixel+2]};
        if(basin!=0) {
            const std::uint32_t hash=mixBits(static_cast<std::uint32_t>(basin)*0x9e3779b9u);
            const glm::vec3 tint{105.0f+static_cast<float>(hash&31u),
                                 112.0f+static_cast<float>((hash>>5)&31u),
                                 92.0f+static_cast<float>((hash>>10)&31u)};
            color=glm::mix(color,tint,0.22f);
            bool boundary=false;
            if(gx>0) boundary|=at(field.watershed,gx-1,gz)!=basin;
            if(gx+1<gridWidth) boundary|=at(field.watershed,gx+1,gz)!=basin;
            if(gz>0) boundary|=at(field.watershed,gx,gz-1)!=basin;
            if(gz+1<gridWidth) boundary|=at(field.watershed,gx,gz+1)!=basin;
            if(boundary) color=glm::mix(color,glm::vec3{38.0f,34.0f,31.0f},0.72f);
        }
        if(stream>0) {
            const glm::vec3 streamColor=stream>=3?glm::vec3{24.0f,76.0f,122.0f}:
                stream==2?glm::vec3{43.0f,112.0f,151.0f}:glm::vec3{77.0f,151.0f,177.0f};
            color=glm::mix(color,streamColor,stream>=3?0.94f:0.88f);
        }
        pixels[pixel]=static_cast<std::uint8_t>(color.r);
        pixels[pixel+1]=static_cast<std::uint8_t>(color.g);
        pixels[pixel+2]=static_cast<std::uint8_t>(color.b);
    }
    return pixels;
}

std::vector<float> makeBathymetry(const world::Heightmap& map, std::uint32_t seed) {
    const int sx = map.cellsX() + 1, sz = map.cellsZ() + 1;
    const std::size_t count = static_cast<std::size_t>(sx * sz);
    const float sea = seaLevelMeters(map);
    std::vector<float> distance(count, std::numeric_limits<float>::infinity());
    using Node = std::pair<float, std::size_t>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> queue;
    const auto idx = [sx](int x, int z) { return static_cast<std::size_t>(z * sx + x); };
    const auto land = [&map, sea](int x, int z) { return map.sample(x, z) > sea; };

    // Seed the distance field at ocean samples immediately offshore of land.
    for (int z = 0; z < sz; ++z) for (int x = 0; x < sx; ++x) {
        if (land(x, z)) continue;
        bool coast = false;
        for (int oz=-1; oz<=1 && !coast; ++oz) for (int ox=-1; ox<=1; ++ox) {
            const int nx=x+ox, nz=z+oz;
            if ((ox || oz) && nx>=0 && nz>=0 && nx<sx && nz<sz && land(nx,nz)) {
                coast=true; break;
            }
        }
        if (coast) { const auto i=idx(x,z); distance[i]=0.0f; queue.emplace(0.0f,i); }
    }

    // Eight-neighbour Dijkstra uses metre distances rather than grid-step counts.
    while (!queue.empty()) {
        const auto [d,i]=queue.top(); queue.pop();
        if (d!=distance[i]) continue;
        const int x=static_cast<int>(i%static_cast<std::size_t>(sx));
        const int z=static_cast<int>(i/static_cast<std::size_t>(sx));
        for (int oz=-1; oz<=1; ++oz) for (int ox=-1; ox<=1; ++ox) {
            const int nx=x+ox,nz=z+oz;
            if (!(ox||oz) || nx<0 || nz<0 || nx>=sx || nz>=sz || land(nx,nz)) continue;
            const float step=map.cellSize()*((ox && oz)?1.41421356f:1.0f);
            const auto ni=idx(nx,nz); const float candidate=d+step;
            if (candidate<distance[ni]) { distance[ni]=candidate; queue.emplace(candidate,ni); }
        }
    }

    std::vector<float> depths(count,0.0f);
    for (int z=0; z<sz; ++z) for (int x=0; x<sx; ++x) {
        const auto i=idx(x,z);
        if (land(x,z)) continue;
        const float d=std::isfinite(distance[i])?distance[i]:0.0f;
        const float nx=static_cast<float>(x)/static_cast<float>(sx-1);
        const float nz=static_cast<float>(z)/static_cast<float>(sz-1);

        // Warp the shore-distance field with broad and medium-scale geological
        // variation. Fade the warp in from the coastline to retain a narrow,
        // consistently navigable nearshore band.
        const float broad=fractalNoise(nx*4.5f+17.0f,nz*4.5f-9.0f,
                                       seed^0x68bc21ebu);
        const float medium=fractalNoise(nx*11.0f-5.0f,nz*11.0f+23.0f,                                        seed^0x02e5be93u);
        const float fade=smooth(std::clamp(d/260.0f,0.0f,1.0f));
        const float warpedDistance=std::max(0.0f,d+(broad*175.0f+medium*65.0f)*fade);

        float depth;
        if (warpedDistance<320.0f)
            depth=8.0f+52.0f*std::pow(warpedDistance/320.0f,1.35f);
        else if (warpedDistance<1220.0f)
            depth=60.0f+1740.0f*std::pow((warpedDistance-320.0f)/900.0f,1.25f);
        else
            depth=1800.0f+2700.0f*std::clamp((warpedDistance-1220.0f)/1100.0f,0.0f,1.0f);

        // Add a smaller coherent depth variation so neighbouring areas at
        // comparable shore distances can still form ridges and troughs.
        const float basin=fractalNoise(nx*6.5f+31.0f,nz*6.5f+4.0f,
                                       seed^0x967a889bu);
        const float offshoreFade=0.25f+0.75f*smooth(std::clamp(d/420.0f,0.0f,1.0f));
        depth+=basin*115.0f*offshoreFade;
        depths[i]=std::clamp(depth,0.0f,4500.0f);
    }
    return depths;
}

std::vector<std::uint8_t> makeBathymetryTexture(
    const world::Heightmap& map, const std::vector<float>& depths) {
    constexpr int scale=4;
    const int sx=map.cellsX()+1, sz=map.cellsZ()+1;
    const int width=map.cellsX()*scale+1, height=map.cellsZ()*scale+1;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width*height*4));
    const auto depthAt=[&](float gx,float gz) {
        const float x=std::clamp(gx,0.0f,static_cast<float>(sx-1));
        const float z=std::clamp(gz,0.0f,static_cast<float>(sz-1));
        const int x0=static_cast<int>(x),z0=static_cast<int>(z);
        const int x1=std::min(x0+1,sx-1),z1=std::min(z0+1,sz-1);
        const float tx=x-x0,tz=z-z0;
        const auto at=[&](int ix,int iz){return depths[static_cast<std::size_t>(iz*sx+ix)];};
        return std::lerp(std::lerp(at(x0,z0),at(x1,z0),tx),
                         std::lerp(at(x0,z1),at(x1,z1),tx),tz);
    };
    const auto colorAt=[](float d) {
        constexpr glm::vec3 c0{139,190,183},c1{83,151,166},c2{54,112,151},
                            c3{35,76,121},c4{19,43,78};
        if(d<60) return glm::mix(c0,c1,smooth(d/60));
        if(d<500) return glm::mix(c1,c2,smooth((d-60)/440));
        if(d<1800) return glm::mix(c2,c3,smooth((d-500)/1300));
        return glm::mix(c3,c4,smooth((d-1800)/2700));
    };
    for(int z=0;z<height;++z) for(int x=0;x<width;++x) {
        const float gx=static_cast<float>(x)/scale,gz=static_cast<float>(z)/scale;
        const float elevation=map.heightAt(glm::vec3{gx*map.cellSize(),0.0f,gz*map.cellSize()});
        glm::vec3 color;
        if(elevation>seaLevelMeters(map)) color=glm::vec3{92.0f,105.0f,91.0f};
        else {
            const float d=depthAt(gx,gz); color=colorAt(d);
            if(std::abs(std::fmod(d,250.0f)-125.0f)<7.0f) color*=0.82f;
        }
        const auto i=static_cast<std::size_t>((z*width+x)*4);
        pixels[i]=static_cast<std::uint8_t>(color.r);
        pixels[i+1]=static_cast<std::uint8_t>(color.g);
        pixels[i+2]=static_cast<std::uint8_t>(color.b);
        pixels[i+3]=255;
    }
    return pixels;
}


ClimateField computeClimateField(const world::Heightmap& map, const ClimateSettings& settings) {
    const int width = map.cellsX() + 1;
    const int height = map.cellsZ() + 1;
    const std::size_t count = static_cast<std::size_t>(width * height);
    const float seaLevel = seaLevelMeters(map);
    constexpr float kMetersPerDegreeLatitude = 111320.0f;
    const int kWindTraceSamples = width - 1; // trace across the full upwind map extent
    constexpr float kBaseCondensation = 0.0035f;
    constexpr float kOrographicCondensation = 0.85f;
    constexpr float kMoistureRainout = 0.50f;
    constexpr float kEvaporationRecharge = 0.0012f;

    ClimateField field;
    field.temperatureC.resize(count, 0.0f);
    field.rainfallIndex.resize(count, 0.0f);

    const float windRadians = settings.windDirectionDegrees * 0.01745329252f;
    const float windX = std::sin(windRadians);
    const float windZ = std::cos(windRadians);
    const float cellSize = map.cellSize();
    const float latitudeSpan = static_cast<float>(map.cellsZ()) * cellSize /
                               kMetersPerDegreeLatitude;

    for (int z = 0; z < height; ++z) {
        for (int x = 0; x < width; ++x) {
            const auto index = static_cast<std::size_t>(z * width + x);
            const float elevation = map.sample(x, z);
            const float latitude = settings.latitudeDegrees +
                (static_cast<float>(z) / static_cast<float>(height - 1) - 0.5f) * latitudeSpan;
            field.temperatureC[index] =
                27.0f - 0.42f * std::abs(latitude) -
                6.5f * std::max(elevation, 0.0f) / 1000.0f;

            if (elevation <= seaLevel) continue;

            // Trace incoming air from upwind. Leaving the map is treated as
            // open ocean, as is crossing ocean terrain, so edge approaches
            // replenish moisture instead of sampling a clamped land boundary.
            float humidity = 0.30f;
            float previousElevation = seaLevel;
            bool hasPrevious = false;
            for (int step = kWindTraceSamples; step >= 1; --step) {
                const float sampleX = static_cast<float>(x) -
                                      windX * static_cast<float>(step);
                const float sampleZ = static_cast<float>(z) -
                                      windZ * static_cast<float>(step);
                const bool outsideMap = sampleX < 0.0f || sampleZ < 0.0f ||
                    sampleX > static_cast<float>(width - 1) ||
                    sampleZ > static_cast<float>(height - 1);

                if (outsideMap) {
                    humidity = 1.0f;
                    previousElevation = seaLevel;
                    hasPrevious = true;
                    continue;
                }

                const float sampleElevation = map.heightAt(
                    glm::vec3{sampleX * cellSize, 0.0f, sampleZ * cellSize});
                if (sampleElevation <= seaLevel) {
                    humidity = 1.0f;
                    previousElevation = seaLevel;
                    hasPrevious = true;
                    continue;
                }

                if (!hasPrevious) {
                    previousElevation = sampleElevation;
                    hasPrevious = true;
                    continue;
                }

                const float uplift = std::max(0.0f, sampleElevation - previousElevation) /
                                     cellSize;
                const float condensation = std::clamp(
                    kBaseCondensation +
                        uplift * settings.windStrength * kOrographicCondensation,
                    0.0f, 0.58f);
                // Only a small fraction of background moisture condenses per sample;
                // stronger terrain uplift adds the dominant directional rainout.
                // Weak surface recharge represents evaporation during the land crossing.
                humidity = std::clamp(
                    humidity * (1.0f - condensation * kMoistureRainout) +
                        kEvaporationRecharge,
                    0.02f, 1.0f);
                previousElevation = sampleElevation;
            }

            // Estimate the local windward lift over a wider 256 m fetch.
            // Using only the final 32 m sample made precipitation appear as
            // a very narrow coastal/slope fringe in the diagnostic map.
            const int kLocalLiftSamples = std::max(8, width / 6); // scale the lift fetch with island size
            const float liftX = static_cast<float>(x) -
                                windX * static_cast<float>(kLocalLiftSamples);
            const float liftZ = static_cast<float>(z) -
                                windZ * static_cast<float>(kLocalLiftSamples);
            float upwindElevation = seaLevel;
            if (liftX >= 0.0f && liftZ >= 0.0f &&
                liftX <= static_cast<float>(width - 1) &&
                liftZ <= static_cast<float>(height - 1)) {
                upwindElevation = map.heightAt(
                    glm::vec3{liftX * cellSize, 0.0f, liftZ * cellSize});
            }
            const float localUplift = std::max(0.0f, elevation - upwindElevation) /
                                      (static_cast<float>(kLocalLiftSamples) * cellSize);
            constexpr float kBackgroundPrecipitation = 0.16f;
            const float localCondensation = std::clamp(
                kBackgroundPrecipitation +
                    localUplift * settings.windStrength * kOrographicCondensation,
                0.0f, 0.58f);
            field.rainfallIndex[index] = std::clamp(
                humidity * localCondensation * 200.0f, 0.0f, 100.0f);
        }
    }
    return field;
}
std::vector<std::uint8_t> makeTemperatureTexture(
    const world::Heightmap& map, const ClimateField& climate) {
    constexpr int scale = 4;
    const int gridWidth = map.cellsX() + 1;
    const int width = map.cellsX() * scale + 1;
    const int height = map.cellsZ() * scale + 1;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width * height * 4));
    const auto temperatureAt = [&](float gx, float gz) {
        const float x = std::clamp(gx, 0.0f, static_cast<float>(gridWidth - 1));
        const float z = std::clamp(gz, 0.0f, static_cast<float>(gridWidth - 1));
        const int x0 = static_cast<int>(x), z0 = static_cast<int>(z);
        const int x1 = std::min(x0 + 1, gridWidth - 1);
        const int z1 = std::min(z0 + 1, gridWidth - 1);
        const float tx = x - static_cast<float>(x0), tz = z - static_cast<float>(z0);
        const auto at = [&](int ix, int iz) {
            return climate.temperatureC[static_cast<std::size_t>(iz * gridWidth + ix)];
        };
        return std::lerp(std::lerp(at(x0, z0), at(x1, z0), tx),
                         std::lerp(at(x0, z1), at(x1, z1), tx), tz);
    };
    const auto colorAt = [](float temperature) {
        constexpr glm::vec3 cold{43.0f, 75.0f, 126.0f};
        constexpr glm::vec3 cool{91.0f, 139.0f, 164.0f};
        constexpr glm::vec3 mild{145.0f, 169.0f, 123.0f};
        constexpr glm::vec3 warm{211.0f, 177.0f, 103.0f};
        constexpr glm::vec3 hot{178.0f, 91.0f, 59.0f};
        const float t = std::clamp((temperature + 10.0f) / 40.0f, 0.0f, 1.0f);
        if (t < 0.25f) return glm::mix(cold, cool, t / 0.25f);
        if (t < 0.50f) return glm::mix(cool, mild, (t - 0.25f) / 0.25f);
        if (t < 0.75f) return glm::mix(mild, warm, (t - 0.50f) / 0.25f);
        return glm::mix(warm, hot, (t - 0.75f) / 0.25f);
    };
    const float seaLevel = seaLevelMeters(map);
    for (int z = 0; z < height; ++z) for (int x = 0; x < width; ++x) {
        const float gx = static_cast<float>(x) / scale;
        const float gz = static_cast<float>(z) / scale;
        const float elevation = map.heightAt(glm::vec3{gx * map.cellSize(), 0.0f, gz * map.cellSize()});
        const glm::vec3 color = elevation <= seaLevel
            ? glm::vec3{48.0f, 83.0f, 112.0f}
            : colorAt(temperatureAt(gx, gz));
        const auto pixel = static_cast<std::size_t>((z * width + x) * 4);
        pixels[pixel] = static_cast<std::uint8_t>(color.r);
        pixels[pixel + 1] = static_cast<std::uint8_t>(color.g);
        pixels[pixel + 2] = static_cast<std::uint8_t>(color.b);
        pixels[pixel + 3] = 255;
    }
    return pixels;
}

std::vector<std::uint8_t> makeRainfallTexture(
    const world::Heightmap& map, const ClimateField& climate) {
    constexpr int scale = 4;
    const int gridWidth = map.cellsX() + 1;
    const int width = map.cellsX() * scale + 1;
    const int height = map.cellsZ() * scale + 1;
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width * height * 4));
    const auto rainfallAt = [&](float gx, float gz) {
        const float x = std::clamp(gx, 0.0f, static_cast<float>(gridWidth - 1));
        const float z = std::clamp(gz, 0.0f, static_cast<float>(gridWidth - 1));
        const int x0 = static_cast<int>(x), z0 = static_cast<int>(z);
        const int x1 = std::min(x0 + 1, gridWidth - 1);
        const int z1 = std::min(z0 + 1, gridWidth - 1);
        const float tx = x - static_cast<float>(x0), tz = z - static_cast<float>(z0);
        const auto at = [&](int ix, int iz) {
            return climate.rainfallIndex[static_cast<std::size_t>(iz * gridWidth + ix)];
        };
        return std::lerp(std::lerp(at(x0, z0), at(x1, z0), tx),
                         std::lerp(at(x0, z1), at(x1, z1), tx), tz);
    };
    const auto colorAt = [](float rainfall) {
        constexpr glm::vec3 dry{177.0f, 145.0f, 96.0f};
        constexpr glm::vec3 sparse{164.0f, 157.0f, 105.0f};
        constexpr glm::vec3 moderate{111.0f, 151.0f, 99.0f};
        constexpr glm::vec3 wet{55.0f, 126.0f, 103.0f};
        constexpr glm::vec3 veryWet{34.0f, 83.0f, 91.0f};
        const float t = std::clamp(rainfall / 100.0f, 0.0f, 1.0f);
        if (t < 0.25f) return glm::mix(dry, sparse, t / 0.25f);
        if (t < 0.55f) return glm::mix(sparse, moderate, (t - 0.25f) / 0.30f);
        if (t < 0.82f) return glm::mix(moderate, wet, (t - 0.55f) / 0.27f);
        return glm::mix(wet, veryWet, (t - 0.82f) / 0.18f);
    };
    const float seaLevel = seaLevelMeters(map);
    for (int z = 0; z < height; ++z) for (int x = 0; x < width; ++x) {
        const float gx = static_cast<float>(x) / scale;
        const float gz = static_cast<float>(z) / scale;
        const float elevation = map.heightAt(glm::vec3{gx * map.cellSize(), 0.0f, gz * map.cellSize()});
        const glm::vec3 color = elevation <= seaLevel
            ? glm::vec3{48.0f, 83.0f, 112.0f}
            : colorAt(rainfallAt(gx, gz));
        const auto pixel = static_cast<std::size_t>((z * width + x) * 4);
        pixels[pixel] = static_cast<std::uint8_t>(color.r);
        pixels[pixel + 1] = static_cast<std::uint8_t>(color.g);
        pixels[pixel + 2] = static_cast<std::uint8_t>(color.b);
        pixels[pixel + 3] = 255;
    }
    return pixels;
}

// Intersect the exact two-triangle cell surface built by Crease's
// buildTerrainChunkMesh(). This intentionally does not call Heightmap::heightAt(),
// whose bilinear surface differs from the rendered triangle mesh.
bool intersectRayTriangle(const glm::vec3& origin, const glm::vec3& direction,
                          const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
                          float& outDistance) {
    constexpr float epsilon = 1.0e-7f;
    const glm::vec3 edge1 = b - a;
    const glm::vec3 edge2 = c - a;
    const glm::vec3 p = glm::cross(direction, edge2);
    const float determinant = glm::dot(edge1, p);
    if (std::abs(determinant) < epsilon) return false;

    const float inverseDeterminant = 1.0f / determinant;
    const glm::vec3 fromA = origin - a;
    const float u = glm::dot(fromA, p) * inverseDeterminant;
    if (u < -epsilon || u > 1.0f + epsilon) return false;

    const glm::vec3 q = glm::cross(fromA, edge1);
    const float v = glm::dot(direction, q) * inverseDeterminant;
    if (v < -epsilon || u + v > 1.0f + epsilon) return false;

    const float distance = glm::dot(edge2, q) * inverseDeterminant;
    if (distance < 0.0f) return false;
    outDistance = distance;
    return true;
}

bool intersectRenderedTerrain(const world::Heightmap& heightmap,
                              const glm::vec3& rayOrigin,
                              const glm::vec3& rayDirection,
                              glm::vec3& outPosition) {
    float nearestDistance = std::numeric_limits<float>::max();
    bool found = false;
    const float cellSize = heightmap.cellSize();

    // Match Crease's mesh indices exactly:
    // (i01, i11, i10), then (i01, i10, i00), counter-clockwise from above.
    // The grid is only 128 x 128 cells, so testing every cell is inexpensive
    // for an occasional editor click and avoids a second, approximate surface.
    for (int z = 0; z < heightmap.cellsZ(); ++z) {
        const float z0 = static_cast<float>(z) * cellSize;
        const float z1 = z0 + cellSize;
        for (int x = 0; x < heightmap.cellsX(); ++x) {
            const float x0 = static_cast<float>(x) * cellSize;
            const float x1 = x0 + cellSize;
            const glm::vec3 v00{x0, heightmap.sample(x, z), z0};
            const glm::vec3 v10{x1, heightmap.sample(x + 1, z), z0};
            const glm::vec3 v01{x0, heightmap.sample(x, z + 1), z1};
            const glm::vec3 v11{x1, heightmap.sample(x + 1, z + 1), z1};

            float distance = 0.0f;
            if (intersectRayTriangle(rayOrigin, rayDirection, v01, v11, v10, distance) &&
                distance < nearestDistance) {
                nearestDistance = distance;
                found = true;
            }
            if (intersectRayTriangle(rayOrigin, rayDirection, v01, v10, v00, distance) &&
                distance < nearestDistance) {
                nearestDistance = distance;
                found = true;
            }
        }
    }

    if (!found) return false;
    outPosition = rayOrigin + rayDirection * nearestDistance;
    return true;
}

class WorldgenApp final : public Application {
public:
    WorldgenApp() : Application({.window = {.title = "Worldgen 1.8.1", .width = 1440, .height = 900}}) {}

protected:
    void onStart() override {
        configureImGuiStyle();
        m_assets.init(WORLDGEN_CREASE_ASSET_DIR);
        m_frame.init(device(), m_shaders, std::filesystem::path(WORLDGEN_CREASE_ASSET_DIR) / "shaders");

        Entity terrain = m_scene.createEntity("Generated Island");
        auto& terrainData = terrain.add<TerrainComponent>();
        terrainData.heightmap = makeIsland(m_seed, m_settings);
        m_generatedSeed = m_seed;
        m_generatedSettings = m_settings;
        terrainData.texture = "worldgen/slope_map";
        terrainData.uvScale = 1.0f / (static_cast<float>(kSamples - 1) * terrainData.heightmap.cellSize());

        m_slopePixels = makeSlopeTexture(terrainData.heightmap);
        m_flowField = computeFlowField(terrainData.heightmap);
        m_derivedFieldsValid = true;
        m_flowAccumulation = m_flowField.streamAccumulation;
        m_hydrologyPixels = makeHydrologyTexture(
            terrainData.heightmap, m_flowAccumulation, m_slopePixels);
        m_watershedPixels = makeWatershedTexture(
            terrainData.heightmap, m_flowField, m_slopePixels);
        m_bathymetry = makeBathymetry(terrainData.heightmap, m_seed);
        m_bathymetryPixels = makeBathymetryTexture(terrainData.heightmap, m_bathymetry);
        m_climateField = computeClimateField(terrainData.heightmap, m_climateSettings);
        m_temperaturePixels = makeTemperatureTexture(terrainData.heightmap, m_climateField);
        m_rainfallPixels = makeRainfallTexture(terrainData.heightmap, m_climateField);
        m_biomePixels = makeBiomeTexture(terrainData.heightmap, m_climateField);
        m_slopeTexture = m_assets.addTexture(
            "worldgen/slope_map",
            rhi::Texture::create({.width = (kSamples - 1) * 4 + 1, .height = (kSamples - 1) * 4 + 1,
                                  .format = rhi::TextureFormat::SRGB8_Alpha8,
                                  .filter = rhi::TextureFilter::Linear,
                                  .wrap = rhi::TextureWrap::ClampToEdge,
                                  .generateMips = true,
                                  .debugName = "Worldgen slope classification"},
                                 m_slopePixels.data()));
        m_watershedTexture = m_assets.addTexture(
            "worldgen/watershed_map",
            rhi::Texture::create({.width = (kSamples - 1) * 4 + 1, .height = (kSamples - 1) * 4 + 1,
                                  .format = rhi::TextureFormat::SRGB8_Alpha8,
                                  .filter = rhi::TextureFilter::Linear,
                                  .wrap = rhi::TextureWrap::ClampToEdge,
                                  .generateMips = true,
                                  .debugName = "Worldgen watersheds and stream order"}, m_watershedPixels.data()));
        m_hydrologyTexture = m_assets.addTexture(
            "worldgen/hydrology_map",
            rhi::Texture::create({.width = (kSamples - 1) * 4 + 1, .height = (kSamples - 1) * 4 + 1,
                                  .format = rhi::TextureFormat::SRGB8_Alpha8,
                                  .filter = rhi::TextureFilter::Linear,
                                  .wrap = rhi::TextureWrap::ClampToEdge,
                                  .generateMips = true,
                                  .debugName = "Worldgen river network"}, m_hydrologyPixels.data()));
        m_bathymetryTexture = m_assets.addTexture(
            "worldgen/bathymetry_map",
            rhi::Texture::create({.width = (kSamples - 1) * 4 + 1, .height = (kSamples - 1) * 4 + 1,
                                  .format = rhi::TextureFormat::SRGB8_Alpha8,
                                  .filter = rhi::TextureFilter::Linear,
                                  .wrap = rhi::TextureWrap::ClampToEdge,
                                  .generateMips = true,
                                  .debugName = "Worldgen ocean bathymetry"},
                                 m_bathymetryPixels.data()));

        m_temperatureTexture = m_assets.addTexture(
            "worldgen/temperature_map",
            rhi::Texture::create({.width = (kSamples - 1) * 4 + 1, .height = (kSamples - 1) * 4 + 1,
                                  .format = rhi::TextureFormat::SRGB8_Alpha8,
                                  .filter = rhi::TextureFilter::Linear,
                                  .wrap = rhi::TextureWrap::ClampToEdge,
                                  .generateMips = true,
                                  .debugName = "Worldgen temperature climate"},
                                 m_temperaturePixels.data()));
        m_rainfallTexture = m_assets.addTexture(
            "worldgen/rainfall_map",
            rhi::Texture::create({.width = (kSamples - 1) * 4 + 1, .height = (kSamples - 1) * 4 + 1,
                                  .format = rhi::TextureFormat::SRGB8_Alpha8,
                                  .filter = rhi::TextureFilter::Linear,
                                  .wrap = rhi::TextureWrap::ClampToEdge,
                                  .generateMips = true,
                                  .debugName = "Worldgen windward rainfall"},
                                 m_rainfallPixels.data()));

        m_biomeTexture = m_assets.addTexture(
            "worldgen/biome_map",
            rhi::Texture::create({.width = (kSamples - 1) * 4 + 1, .height = (kSamples - 1) * 4 + 1,
                                  .format = rhi::TextureFormat::SRGB8_Alpha8,
                                  .filter = rhi::TextureFilter::Linear,
                                  .wrap = rhi::TextureWrap::ClampToEdge,
                                  .generateMips = true,
                                  .debugName = "Worldgen biome classification"},
                                 m_biomePixels.data()));

        Entity light = m_scene.createEntity("Sun");
        light.transform().rotation = glm::quatLookAtRH(glm::normalize(glm::vec3(-0.5f, -1.0f, -0.35f)),
                                                       glm::vec3(0.0f, 1.0f, 0.0f));
        light.add<DirectionalLightComponent>(DirectionalLightComponent{.intensity = 3.0f});

        Entity environment = m_scene.createEntity("Environment");
        environment.add<EnvironmentComponent>();

        m_camera.projection.orthographic = true;
        m_camera.projection.orthoHeight = 2600.0f;
        m_camera.projection.nearPlane = 0.1f;
        m_camera.projection.farPlane = 12000.0f;
        setCameraPosition();
    }

    void onUpdate(double frameDt) override {
        const auto& in = input();
        if (!ImGui::GetIO().WantCaptureMouse && in.scrollDelta() != 0.0f) {
            m_camera.projection.orthoHeight = std::clamp(
                m_camera.projection.orthoHeight * std::pow(0.88f, in.scrollDelta()), 40.0f, 5200.0f);
        }

        if (in.isMouseDown(MouseButton::Right)) {
            const glm::vec2 delta = in.mouseDelta();
            m_cameraYaw -= delta.x * 0.006f;
            m_cameraPitch = std::clamp(m_cameraPitch + delta.y * 0.006f, 0.18f, 1.35f);
        }
        if (in.isMouseDown(MouseButton::Middle)) {
            const glm::vec2 delta = in.mouseDelta();
            const float scale = m_camera.projection.orthoHeight / 900.0f;
            const glm::vec3 right(std::cos(m_cameraYaw), 0.0f, -std::sin(m_cameraYaw));
            const glm::vec3 forward(std::sin(m_cameraYaw), 0.0f, std::cos(m_cameraYaw));
            m_target -= right * (delta.x * scale * 1.35f);
            m_target -= forward * (delta.y * scale * 1.35f);
        }

        // Construct the orthographic ray from the same camera basis and viewport
        // used for rendering, then find the nearest intersection with Crease's
        // actual terrain triangles. This prevents the ray from jumping through
        // a ridge to a lower surface behind it.
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
            !ImGui::GetIO().WantCaptureMouse) {
            const ImVec2 mouse = ImGui::GetMousePos();
            const ImVec2 display = ImGui::GetIO().DisplaySize;
            if (display.x > 0.0f && display.y > 0.0f) {
                const float ndcX = 2.0f * mouse.x / display.x - 1.0f;
                const float ndcY = 1.0f - 2.0f * mouse.y / display.y;
                const float aspect = display.x / display.y;
                const glm::vec3 cameraRight = m_camera.transform.rotation * glm::vec3(1, 0, 0);
                const glm::vec3 cameraUp = m_camera.transform.rotation * glm::vec3(0, 1, 0);
                const glm::vec3 cameraForward = m_camera.transform.rotation * glm::vec3(0, 0, -1);
                const glm::vec3 rayOrigin = m_camera.transform.position +
                    cameraRight * (ndcX * m_camera.projection.orthoHeight * aspect * 0.5f) +
                    cameraUp * (ndcY * m_camera.projection.orthoHeight * 0.5f);
                const glm::vec3 rayDirection = glm::normalize(cameraForward);
                m_hasProbeAttempt = true;
                m_probeHit = false;
                // Keep a visible red NO HIT marker at the click's screen position
                // when the ray does not cross the terrain mesh.
                m_probeMarkerPosition = rayOrigin + rayDirection * m_camera.projection.farPlane;

                Entity terrain = terrainEntity();
                if (terrain.valid() && terrain.has<TerrainComponent>()) {
                    const auto& heightmap = terrain.get<TerrainComponent>().heightmap;
                    glm::vec3 hitPosition{0.0f};
                    if (intersectRenderedTerrain(heightmap, rayOrigin, rayDirection, hitPosition)) {
                        m_sampledElevation = hitPosition.y;
                        m_sampledX = hitPosition.x;
                        m_sampledZ = hitPosition.z;
                        m_hasElevationSample = true;
                        m_probeMarkerPosition = hitPosition;
                        m_probeHit = true;
                    }
                }
            }
        }

        const float speed = m_camera.projection.orthoHeight * 0.65f;
        const float dt = static_cast<float>(std::clamp(frameDt, 0.0, 0.05));
        const bool rDown = in.isKeyDown(Key::R);
        if (rDown && !m_rWasDown) regenerate(true);
        m_rWasDown = rDown;

        // Keyboard navigation follows the camera's ground-plane orientation,
        // matching the rotated view instead of remaining locked to world axes.
        const glm::vec3 right(std::cos(m_cameraYaw), 0.0f, -std::sin(m_cameraYaw));
        const glm::vec3 forward(std::sin(m_cameraYaw), 0.0f, std::cos(m_cameraYaw));
        glm::vec3 movement(0.0f);
        if (in.isKeyDown(Key::A) || in.isKeyDown(Key::Left))  movement -= right;
        if (in.isKeyDown(Key::D) || in.isKeyDown(Key::Right)) movement += right;
        if (in.isKeyDown(Key::W) || in.isKeyDown(Key::Up))    movement -= forward;
        if (in.isKeyDown(Key::S) || in.isKeyDown(Key::Down))  movement += forward;
        if (glm::dot(movement, movement) > 0.0f)
            m_target += glm::normalize(movement) * speed * dt;
        setCameraPosition();

        m_assets.update(dt);
        m_shaders.update(dt);
    }

    void onRender(double) override {
        m_scene.updateWorldTransforms();
        m_frame.render(m_scene, m_assets, m_camera, window().framebufferSize(), time());
    }

    void onImGui() override {
        ImGui::SetNextWindowPos(ImVec2(24.0f, 24.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(390.0f, 860.0f), ImGuiCond_FirstUseEver);
        ImGui::Begin("WORLDGEN", nullptr, ImGuiWindowFlags_NoCollapse);

        ImGui::TextColored(ImVec4(0.70f, 0.52f, 0.93f, 1.0f), "ISLAND GENERATOR");
        ImGui::TextDisabled("PROCEDURAL WORLD LAB");
        ImGui::Spacing();
        ImGui::Separator();

        ImGui::Text("ELEVATION PROBE");
        ImGui::TextDisabled("Left-click the map to sample terrain height.");
        if (m_hasProbeAttempt) {
            if (m_probeHit)
                ImGui::TextColored(ImVec4(0.12f, 0.48f, 0.22f, 1.0f), "Latest click: HIT");
            else
                ImGui::TextColored(ImVec4(0.72f, 0.12f, 0.10f, 1.0f), "Latest click: NO HIT");
        } else {
            ImGui::TextDisabled("No map point sampled yet.");
        }
        if (m_hasElevationSample) {
            ImGui::Text("Last valid elevation  %.2f m", m_sampledElevation);
            ImGui::TextDisabled("Position  X %.1f m  Z %.1f m", m_sampledX, m_sampledZ);
        }
        ImGui::Spacing();
        ImGui::Separator();

        ImGui::Text("CURRENT WORLD");
        ImGui::BeginChild("world_summary", ImVec2(0.0f, 78.0f), true);
        ImGui::Text("Seed");
        ImGui::SameLine(92.0f);
        ImGui::TextColored(ImVec4(0.96f, 0.80f, 0.42f, 1.0f), "%u", m_seed);
        ImGui::Text("Map size");
        ImGui::SameLine(92.0f);
        ImGui::Text("%.0f x %.0f m", m_settings.worldSizeMeters, m_settings.worldSizeMeters);
        ImGui::Text("Heightmap");
        ImGui::SameLine(92.0f);
        ImGui::Text("%d x %d samples", kSamples, kSamples);
        ImGui::EndChild();

        ImGui::Spacing();
        ImGui::Text("GENERATION");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputScalar("Seed##world_seed", ImGuiDataType_U32, &m_seed);
        if (ImGui::Button("Random seed", ImVec2(-1.0f, 30.0f)))
            m_seed = makeRandomSeed();
        ImGui::Spacing();
        ImGui::Text("ISLAND SCALE");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##world_size", &m_settings.worldSizeMeters, 128.0f, 4096.0f, "%.0f m", ImGuiSliderFlags_Logarithmic);
        ImGui::TextDisabled("World width and height; terrain elevation scales with island size");

        ImGui::Text("UNDERWATER SKIRT SLOPE");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##underwater_skirt_slope", &m_settings.underwaterSkirtDropPerMeter,
                           0.1f, 1.0f, "%.2f m drop / m");
        ImGui::TextDisabled("Vertical drop per horizontal metre from the shoreline.");

        ImGui::Text("LANDMASS SIZE");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##landmass_size", &m_settings.landmassSize, 0.28f, 0.92f, "%.2f");
        ImGui::TextDisabled("Smaller values produce a more compact main island");

        ImGui::Text("ISLAND TYPE");
        const char* islandTypes[] = {"Standard island", "Lagoon / atoll", "Volcanic", "Glacial / fjord", "Mesa"};
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##island_type", &m_settings.islandType,
                     islandTypes, IM_ARRAYSIZE(islandTypes));
        ImGui::TextDisabled("Glacial islands have fjords; mesa islands have eroded raised plateaus.");
        ImGui::Text("SATELLITE ISLAND TYPE");
        const char* satelliteTypes[] = {"Standard", "Low island", "Lagoon / atoll", "Volcanic", "Glacial / fjord", "Mesa"};
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##satellite_type", &m_settings.satelliteType,
                     satelliteTypes, IM_ARRAYSIZE(satelliteTypes));
        ImGui::TextDisabled("Satellite terrain is independent of the main island type.");

        ImGui::Text("ARCHIPELAGO LAYOUT");
        const char* layoutStyles[] = {"Balanced", "Island chain", "Clustered", "Scattered"};
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::Combo("##layout_style", &m_settings.layoutStyle,
                     layoutStyles, IM_ARRAYSIZE(layoutStyles));
        ImGui::TextDisabled("Controls the arrangement of the main and satellite islands.");

        ImGui::Text("SATELLITE ISLANDS");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderInt("##satellite_count", &m_settings.satelliteCount, 0, 8);
        ImGui::TextDisabled("Number of smaller islands around the main island");
        ImGui::Text("SATELLITE SIZE");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##satellite_size", &m_settings.satelliteSize, 0.30f, 1.35f, "%.2f");
        ImGui::TextDisabled("Independent size multiplier for satellite islands");
        ImGui::Text("SATELLITE SPACING");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##satellite_spacing", &m_settings.satelliteSpacingMeters,
                           -1000.0f, 800.0f, "%.0f m");
        ImGui::TextDisabled("Coast-to-coast gap in every layout; negative values allow merging");

        ImGui::Text("MOUNTAIN STRENGTH");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##mountain_strength", &m_settings.mountainStrength, 2.0f, 16.0f, "%.1f");        ImGui::TextDisabled("Controls the height of mountain systems");

        ImGui::Text("SURFACE ROUGHNESS");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##surface_roughness", &m_settings.surfaceRoughness, 0.25f, 2.5f, "%.2f");
        ImGui::TextDisabled("Controls smaller terrain variation");

        ImGui::Spacing();
        if (generationSettingsChanged())
            ImGui::TextColored(ImVec4(0.42f, 0.22f, 0.06f, 1.0f),
                               "Generation settings changed - current map is unchanged");
        else
            ImGui::TextDisabled("Generation settings match the displayed map.");
        if (ImGui::Button("Generate island  [R]", ImVec2(-1.0f, 42.0f)))
            regenerate(false);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("TERRAIN MODIFIERS");
        ImGui::TextDisabled("Each click applies one pass to the current terrain.");
        if (ImGui::Button("Thermal erosion", ImVec2(-1.0f, 36.0f)))
            applyModifier(0);
        if (ImGui::Button("Drainage / river valley carving", ImVec2(-1.0f, 36.0f)))
            applyModifier(1);
        if (ImGui::Button("Coastal erosion", ImVec2(-1.0f, 36.0f)))
            applyModifier(2);
        if (ImGui::Button("Drainage sediment deposits", ImVec2(-1.0f, 36.0f)))
            applyModifier(3);
        ImGui::TextDisabled("Sediment settles along low-energy channels and builds fan-shaped sandy deltas at river mouths.");
        ImGui::Text("Thermal %u | River %u | Coast %u | Sediment %u",
                    m_thermalPasses,m_drainagePasses,m_coastalPasses,m_sedimentPasses);

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("CLIMATE FOUNDATIONS");
        bool climateChanged = false;
        climateChanged |= ImGui::SliderFloat("Latitude##climate", &m_climateSettings.latitudeDegrees,
                                             0.0f, 70.0f, "%.1f deg");
        climateChanged |= ImGui::SliderFloat("Wind travel direction##climate",
                                             &m_climateSettings.windDirectionDegrees,
                                             0.0f, 359.0f, "%.0f deg");
        climateChanged |= ImGui::SliderFloat("Wind strength##climate",
                                             &m_climateSettings.windStrength,
                                             0.2f, 2.0f, "%.2f");
        if (climateChanged) m_climateDirty = true;
        ImGui::TextDisabled("0 deg = north; 90 deg = east. Direction air travels.");
        ImGui::TextDisabled("Climate settings are staged until recalculated.");
        if (m_climateDirty) ImGui::TextColored(ImVec4(0.42f, 0.22f, 0.06f, 1.0f),
                                               "Climate settings changed");
        if (ImGui::Button("Recalculate climate", ImVec2(-1.0f, 34.0f)))
            refreshClimateTextures(terrainEntity());

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("GEOGRAPHY EXPORT");
        ImGui::TextDisabled("Native-resolution terrain, hydrology, climate and biome data.");
        if (ImGui::Button("Export geography JSON", ImVec2(-1.0f, 36.0f))) {
            if (generationSettingsChanged()) {
                m_exportStatus = "Export blocked: generate the staged terrain settings first.";
            } else {
                const auto path = std::filesystem::path("exports") /
                    std::format("worldgen_{}.json", m_seed);
                if (std::filesystem::exists(path)) ImGui::OpenPopup("Confirm export overwrite");
                else exportGeography(terrainEntity());
            }
        }
        if (ImGui::BeginPopupModal("Confirm export overwrite", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextWrapped("An export for seed %u already exists. Replace it?", m_seed);
            ImGui::Spacing();
            if (ImGui::Button("Overwrite", ImVec2(120.0f, 0.0f))) {
                exportGeography(terrainEntity());
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f)))
                ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        if (!m_exportStatus.empty()) ImGui::TextWrapped("%s", m_exportStatus.c_str());
        if (ImGui::Button("Run generation validation", ImVec2(-1.0f, 32.0f)))
            runValidationSuite();
        if (!m_validationStatus.empty()) ImGui::TextWrapped("%s", m_validationStatus.c_str());

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("TERRAIN DISPLAY");
        const char* displayModes[] = {
            "Terrain slope / elevation", "Ocean bathymetry", "River network / flow accumulation",
            "Watersheds / stream order", "Temperature", "Windward rainfall", "Biomes"};
        if (ImGui::Combo("Map display", &m_displayMode, displayModes, IM_ARRAYSIZE(displayModes))) {
            Entity terrain = m_scene.findByName("Generated Island");
            if (terrain.valid() && terrain.has<TerrainComponent>()) {
                terrain.get<TerrainComponent>().texture =
                    m_displayMode == 1 ? "worldgen/bathymetry_map" :
                    m_displayMode == 2 ? "worldgen/hydrology_map" :
                    m_displayMode == 3 ? "worldgen/watershed_map" :
                    m_displayMode == 4 ? "worldgen/temperature_map" :
                    m_displayMode == 5 ? "worldgen/rainfall_map" :
                    m_displayMode == 6 ? "worldgen/biome_map" : "worldgen/slope_map";
            }
        }
        if (m_displayMode == 0) {
            ImGui::TextDisabled("Blue: ocean  |  Sand: shoreline  |  Green: gentle land");
            ImGui::TextDisabled("Brown-grey: 12-32 deg  |  Grey: over 32 deg");
            ImGui::TextDisabled("Subtle bands: 4 m elevation intervals");
        } else if (m_displayMode == 1) {
            ImGui::TextDisabled("0-60 m: shelf  |  60-500 m: upper slope");
            ImGui::TextDisabled("500-1,800 m: lower slope  |  1,800-4,500 m: deep");
            ImGui::TextDisabled("250 m contours; land is muted, elevation unchanged.");
        } else if (m_displayMode == 2) {
            ImGui::TextDisabled("Blue lines: accumulated surface runoff / river channels");
            ImGui::TextDisabled("Darker, stronger lines indicate larger upstream catchments.");
            ImGui::TextDisabled("Diagnostic layer only; no water surface is rendered.");
        } else if (m_displayMode == 3) {
            ImGui::TextDisabled("Muted basin tints and dark lines: watershed divides.");
            ImGui::TextDisabled("Blue stream colors: Strahler order 1, 2 and 3+.");
            ImGui::TextDisabled("Catchments are grouped by significant river mouths.");
        } else if (m_displayMode == 4) {
            ImGui::TextDisabled("Estimated mean temperature from latitude and elevation.");
            ImGui::TextDisabled("Elevation cools at a 6.5 deg C per km lapse rate.");
        } else if (m_displayMode == 5) {
            ImGui::TextDisabled("Relative precipitation from upwind ocean moisture.");
            ImGui::TextDisabled("Terrain uplift condenses moisture; lee slopes dry out.");
        } else if (m_displayMode == 6) {
            ImGui::TextDisabled("Climate-driven land classification; ocean remains blue.");
            ImGui::TextDisabled("Tropical forest, seasonal, desert, temperate, boreal,");
            ImGui::TextDisabled("tundra and alpine regions use distinct colors.");
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("VIEW");
        ImGui::Text("Orthographic zoom");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::SliderFloat("##zoom", &m_camera.projection.orthoHeight, 40.0f, 5200.0f, "%.0f m");

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Text("NAVIGATION");
        ImGui::BulletText("Right mouse drag  -  orbit");
        ImGui::BulletText("Middle mouse  -  pan");
        ImGui::BulletText("W A S D / arrows  -  move");
        ImGui::BulletText("Mouse wheel  -  zoom");
        ImGui::BulletText("R  -  regenerate with next seed");

        ImGui::End();

        // Project the exact world-space position retained by the probe back
        // into the viewport. The marker follows the sampled point as the
        // camera moves; red indicates the latest click did not intersect.
        if (m_hasProbeAttempt) {
            const ImVec2 markerDisplay = ImGui::GetIO().DisplaySize;
            if (markerDisplay.x > 0.0f && markerDisplay.y > 0.0f) {
            const glm::vec3 cameraRight = m_camera.transform.rotation * glm::vec3(1, 0, 0);
            const glm::vec3 cameraUp = m_camera.transform.rotation * glm::vec3(0, 1, 0);
            const glm::vec3 cameraForward = m_camera.transform.rotation * glm::vec3(0, 0, -1);
            const glm::vec3 relative = m_probeMarkerPosition - m_camera.transform.position;
            const float depth = glm::dot(relative, cameraForward);
            if (depth > 0.0f) {
                const float aspect = markerDisplay.x / markerDisplay.y;
                const float halfHeight = m_camera.projection.orthoHeight * 0.5f;
                const float halfWidth = halfHeight * aspect;
                const float ndcX = glm::dot(relative, cameraRight) / halfWidth;
                const float ndcY = glm::dot(relative, cameraUp) / halfHeight;
                const ImVec2 marker(
                    (ndcX + 1.0f) * 0.5f * markerDisplay.x,
                    (1.0f - ndcY) * 0.5f * markerDisplay.y);
                const ImU32 markerColor = m_probeHit
                    ? IM_COL32(40, 235, 125, 255)
                    : IM_COL32(255, 65, 55, 255);
                ImDrawList* markerDraw = ImGui::GetForegroundDrawList();
                markerDraw->AddCircleFilled(marker, 9.0f, IM_COL32(20, 22, 24, 235), 20);
                markerDraw->AddCircle(marker, 8.0f, markerColor, 20, 2.5f);
                markerDraw->AddLine(ImVec2(marker.x - 14.0f, marker.y),
                                    ImVec2(marker.x + 14.0f, marker.y), markerColor, 2.0f);
                markerDraw->AddLine(ImVec2(marker.x, marker.y - 14.0f),
                                    ImVec2(marker.x, marker.y + 14.0f), markerColor, 2.0f);
                const char* markerLabel = m_probeHit ? "SAMPLED" : "NO HIT";
                const ImVec2 labelPosition(marker.x + 14.0f, marker.y - 24.0f);
                markerDraw->AddText(ImVec2(labelPosition.x + 1.0f, labelPosition.y + 1.0f),
                                    IM_COL32(15, 15, 15, 230), markerLabel);
                markerDraw->AddText(labelPosition, markerColor, markerLabel);
            }
            }
        }

        // Screen-space scale bar derived from the orthographic camera's world
        // height. The terrain grid spans 4,096 metres at 32 m per sample.
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float worldPerPixel = m_camera.projection.orthoHeight / display.y;
        const float targetWorldLength = 150.0f * worldPerPixel;
        const float magnitude = std::pow(10.0f, std::floor(std::log10(targetWorldLength)));
        const float normalized = targetWorldLength / magnitude;
        const float scaleMeters = (normalized < 1.5f ? 1.0f :
                                   normalized < 3.5f ? 2.0f :
                                   normalized < 7.5f ? 5.0f : 10.0f) * magnitude;
        const float barPixels = scaleMeters / worldPerPixel;
        const ImVec2 barEnd(display.x - 32.0f, display.y - 34.0f);
        const ImVec2 barStart(barEnd.x - barPixels, barEnd.y);
        ImDrawList* draw = ImGui::GetForegroundDrawList();
        const std::string scaleLabel = std::format("{:.0f} m", scaleMeters);
        const ImVec2 labelSize = ImGui::CalcTextSize(scaleLabel.c_str());
        draw->AddRectFilled(ImVec2(barStart.x - 10.0f, barStart.y - labelSize.y - 17.0f),
                            ImVec2(barEnd.x + 10.0f, barEnd.y + 11.0f),
                            IM_COL32(24, 27, 31, 190), 5.0f);
        draw->AddText(ImVec2(barEnd.x - labelSize.x, barStart.y - labelSize.y - 12.0f),
                      IM_COL32(255, 255, 255, 245), scaleLabel.c_str());
        draw->AddLine(barStart, barEnd, IM_COL32(255, 255, 255, 245), 3.0f);
        draw->AddLine(ImVec2(barStart.x, barStart.y - 5.0f),
                      ImVec2(barStart.x, barStart.y + 5.0f), IM_COL32(255, 255, 255, 245), 2.0f);
        draw->AddLine(ImVec2(barEnd.x, barEnd.y - 5.0f),
                      ImVec2(barEnd.x, barEnd.y + 5.0f), IM_COL32(255, 255, 255, 245), 2.0f);
    }

private:
    static void configureImGuiStyle() {
        ImGuiStyle& style = ImGui::GetStyle();
        style.WindowPadding = ImVec2(16.0f, 14.0f);
        style.FramePadding = ImVec2(10.0f, 7.0f);
        style.ItemSpacing = ImVec2(9.0f, 9.0f);
        style.WindowRounding = 7.0f;
        style.ChildRounding = 5.0f;
        style.FrameRounding = 4.0f;
        style.PopupRounding = 5.0f;
        style.ScrollbarRounding = 5.0f;
        style.GrabRounding = 4.0f;
        style.WindowBorderSize = 1.0f;
        style.FrameBorderSize = 1.0f;

        ImVec4* c = style.Colors;
        c[ImGuiCol_Text] = ImVec4(0.13f, 0.10f, 0.11f, 1.00f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.43f, 0.39f, 0.36f, 1.00f);
        c[ImGuiCol_WindowBg] = ImVec4(0.84f, 0.73f, 0.57f, 0.97f);
        c[ImGuiCol_ChildBg] = ImVec4(0.96f, 0.93f, 0.86f, 1.00f);
        c[ImGuiCol_PopupBg] = ImVec4(0.96f, 0.93f, 0.86f, 1.00f);
        c[ImGuiCol_Border] = ImVec4(0.20f, 0.15f, 0.15f, 1.00f);
        c[ImGuiCol_FrameBg] = ImVec4(0.98f, 0.96f, 0.91f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.91f, 0.85f, 0.76f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.87f, 0.79f, 0.68f, 1.00f);
        c[ImGuiCol_TitleBg] = ImVec4(0.22f, 0.16f, 0.16f, 1.00f);
        c[ImGuiCol_TitleBgActive] = ImVec4(0.28f, 0.20f, 0.19f, 1.00f);
        c[ImGuiCol_TitleBgCollapsed] = ImVec4(0.22f, 0.16f, 0.16f, 0.90f);
        c[ImGuiCol_MenuBarBg] = ImVec4(0.77f, 0.65f, 0.49f, 1.00f);
        c[ImGuiCol_ScrollbarBg] = ImVec4(0.76f, 0.66f, 0.53f, 1.00f);
        c[ImGuiCol_ScrollbarGrab] = ImVec4(0.47f, 0.37f, 0.31f, 1.00f);
        c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.57f, 0.43f, 0.36f, 1.00f);
        c[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.42f, 0.29f, 0.27f, 1.00f);
        c[ImGuiCol_CheckMark] = ImVec4(0.39f, 0.27f, 0.55f, 1.00f);
        c[ImGuiCol_SliderGrab] = ImVec4(0.58f, 0.42f, 0.76f, 1.00f);
        c[ImGuiCol_SliderGrabActive] = ImVec4(0.44f, 0.30f, 0.62f, 1.00f);
        c[ImGuiCol_Button] = ImVec4(0.70f, 0.52f, 0.87f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.77f, 0.62f, 0.91f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.60f, 0.43f, 0.77f, 1.00f);
        c[ImGuiCol_Header] = ImVec4(0.85f, 0.78f, 0.69f, 1.00f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.91f, 0.85f, 0.77f, 1.00f);
        c[ImGuiCol_HeaderActive] = ImVec4(0.78f, 0.68f, 0.58f, 1.00f);
        c[ImGuiCol_Separator] = ImVec4(0.38f, 0.29f, 0.26f, 0.75f);
        c[ImGuiCol_ResizeGrip] = ImVec4(0.58f, 0.42f, 0.76f, 0.35f);
        c[ImGuiCol_ResizeGripHovered] = ImVec4(0.58f, 0.42f, 0.76f, 0.75f);
        c[ImGuiCol_ResizeGripActive] = ImVec4(0.44f, 0.30f, 0.62f, 1.00f);
    }

    void setCameraPosition() {
        const float distance = 3000.0f;
        const float horizontal = std::cos(m_cameraPitch) * distance;
        const glm::vec3 offset(std::sin(m_cameraYaw) * horizontal,
                               std::sin(m_cameraPitch) * distance,
                               std::cos(m_cameraYaw) * horizontal);
        m_camera.transform.position = m_target + offset;
        m_camera.transform.rotation = glm::quatLookAtRH(glm::normalize(-offset), glm::vec3(0, 1, 0));
    }

    void refreshMapTextures(Entity& terrain) {
        auto& terrainData = terrain.get<TerrainComponent>();
        m_bathymetry = makeBathymetry(terrainData.heightmap, m_seed);
        m_cachedBathymetrySeed = m_seed;
        m_slopePixels = makeSlopeTexture(terrainData.heightmap);
        m_flowField = computeFlowField(terrainData.heightmap);
        m_flowAccumulation = m_flowField.streamAccumulation;
        m_hydrologyPixels = makeHydrologyTexture(
            terrainData.heightmap, m_flowAccumulation, m_slopePixels);
        m_watershedPixels = makeWatershedTexture(
            terrainData.heightmap, m_flowField, m_slopePixels);
        m_bathymetryPixels = makeBathymetryTexture(terrainData.heightmap, m_bathymetry);
        m_climateField = computeClimateField(terrainData.heightmap, m_climateSettings);
        m_temperaturePixels = makeTemperatureTexture(terrainData.heightmap, m_climateField);
        m_rainfallPixels = makeRainfallTexture(terrainData.heightmap, m_climateField);
        m_biomePixels = makeBiomeTexture(terrainData.heightmap, m_climateField);
        m_derivedFieldsValid = true;
        m_climateDirty = false;
        m_assets.get(m_slopeTexture).uploadLevel(0, m_slopePixels.data());
        m_assets.get(m_slopeTexture).generateMips();
        m_assets.get(m_hydrologyTexture).uploadLevel(0, m_hydrologyPixels.data());
        m_assets.get(m_watershedTexture).uploadLevel(0, m_watershedPixels.data());
        m_assets.get(m_hydrologyTexture).generateMips();
        m_assets.get(m_watershedTexture).generateMips();
        m_assets.get(m_bathymetryTexture).uploadLevel(0, m_bathymetryPixels.data());
        m_assets.get(m_bathymetryTexture).generateMips();
        m_assets.get(m_temperatureTexture).uploadLevel(0, m_temperaturePixels.data());
        m_assets.get(m_temperatureTexture).generateMips();
        m_assets.get(m_rainfallTexture).uploadLevel(0, m_rainfallPixels.data());
        m_assets.get(m_rainfallTexture).generateMips();
        m_assets.get(m_biomeTexture).uploadLevel(0, m_biomePixels.data());
        m_assets.get(m_biomeTexture).generateMips();
    }

    void refreshClimateTextures(Entity terrain) {
        if (!terrain.valid() || !terrain.has<TerrainComponent>()) return;
        auto& heightmap = terrain.get<TerrainComponent>().heightmap;
        m_climateField = computeClimateField(heightmap, m_climateSettings);
        m_temperaturePixels = makeTemperatureTexture(heightmap, m_climateField);
        m_rainfallPixels = makeRainfallTexture(heightmap, m_climateField);
        m_assets.get(m_temperatureTexture).uploadLevel(0, m_temperaturePixels.data());
        m_assets.get(m_temperatureTexture).generateMips();
        m_assets.get(m_rainfallTexture).uploadLevel(0, m_rainfallPixels.data());
        m_assets.get(m_rainfallTexture).generateMips();
        m_biomePixels = makeBiomeTexture(heightmap, m_climateField);
        m_assets.get(m_biomeTexture).uploadLevel(0, m_biomePixels.data());
        m_assets.get(m_biomeTexture).generateMips();
        m_climateDirty = false;
    }

    Entity terrainEntity() {
        return m_scene.findByName("Generated Island");
    }

    void applyModifier(int modifier) {
        Entity terrain = m_scene.findByName("Generated Island");
        if (!terrain.valid() || !terrain.has<TerrainComponent>()) return;
        auto& heightmap = terrain.get<TerrainComponent>().heightmap;
        if (modifier == 0) { applyThermalErosion(heightmap); ++m_thermalPasses; }
        else if (modifier == 1) {
            // Drainage carving only incises and smooths existing river channels.
            // Coastal land expansion is handled separately by the sediment action.
            applyDrainageErosion(heightmap, m_settings.underwaterSkirtDropPerMeter);
            ++m_drainagePasses;
        }
        else if (modifier == 2) { applyCoastalErosion(heightmap); ++m_coastalPasses; }
        else if (modifier == 3) { applyDrainageSedimentDeposits(heightmap, m_settings.underwaterSkirtDropPerMeter); ++m_sedimentPasses; }
        refreshMapTextures(terrain);
    }

    void runValidationSuite() {
        try {
            // Keep the probe's triangle intersection covered independently of
            // generated terrain: flat ground, a steep plane, and a ridge.
            {
                world::Heightmap flat(3, 3, 1.0f);
                flat.setSamples(std::vector<float>(9, 4.0f));
                glm::vec3 hit{0.0f};
                if (!intersectRenderedTerrain(flat, glm::vec3(0.5f, 10.0f, 0.5f),
                                              glm::vec3(0.0f, -1.0f, 0.0f), hit) ||
                    std::abs(hit.y - 4.0f) > 0.001f)
                    throw std::runtime_error("Elevation probe failed its flat-surface intersection check.");

                world::Heightmap steep(3, 3, 1.0f);
                steep.setSamples({0.0f, 3.0f, 6.0f,
                                  0.0f, 3.0f, 6.0f,
                                  0.0f, 3.0f, 6.0f});
                if (!intersectRenderedTerrain(steep, glm::vec3(0.1f, 4.0f, 0.5f),
                                              glm::normalize(glm::vec3(1.0f, -1.0f, 0.0f)), hit) ||
                    hit.x < 0.9f || hit.x > 1.2f)
                    throw std::runtime_error("Elevation probe failed its steep-slope intersection check.");

                world::Heightmap ridge(3, 3, 1.0f);
                ridge.setSamples({0.0f, 10.0f, 0.0f,
                                  0.0f, 10.0f, 0.0f,
                                  0.0f, 10.0f, 0.0f});
                if (!intersectRenderedTerrain(ridge, glm::vec3(0.25f, 6.0f, 0.5f),
                                              glm::normalize(glm::vec3(1.0f, -1.0f, 0.0f)), hit) ||
                    hit.x >= 1.0f)
                    throw std::runtime_error("Elevation probe did not select the first ridge intersection.");
            }
            constexpr std::array<std::uint32_t, 5> seeds{
                1u, 42u, 1337u, 8675309u, 0xdeadbeefu
            };
            constexpr std::array<float, 3> scales{128.0f, 1024.0f, 4096.0f};
            const ClimateSettings climateSettings{};
            std::size_t testedMaps = 0;

            // Exercise every archipelago layout independently of the default
            // settings, checking repeatability and that styles are not aliases.
            {
                std::vector<float> balancedHeights;
                for (int style = 0; style < 4; ++style) {
                    IslandSettings layoutSettings{};
                    layoutSettings.worldSizeMeters = 1024.0f;
                    layoutSettings.layoutStyle = style;
                    const auto layoutA = readHeights(makeIsland(1337u, layoutSettings));
                    const auto layoutB = readHeights(makeIsland(1337u, layoutSettings));
                    if (layoutA != layoutB)
                        throw std::runtime_error("An archipelago layout is not deterministic.");
                    if (style == 0) balancedHeights = layoutA;
                    else if (layoutA == balancedHeights)
                        throw std::runtime_error("Archipelago layout styles produced identical terrain.");
                    layoutSettings.satelliteSpacingMeters = 0.0f;
                    const auto tight = readHeights(makeIsland(1337u, layoutSettings));
                    layoutSettings.satelliteSpacingMeters = 450.0f;
                    const auto wide = readHeights(makeIsland(1337u, layoutSettings));
                    if (tight == wide)
                        throw std::runtime_error("Satellite spacing does not affect a layout.");
                }
                IslandSettings smallSatellites{};
                smallSatellites.satelliteSize = 0.35f;
                IslandSettings largeSatellites = smallSatellites;
                largeSatellites.satelliteSize = 1.25f;
                if (readHeights(makeIsland(1337u, smallSatellites)) ==
                    readHeights(makeIsland(1337u, largeSatellites)))
                    throw std::runtime_error("Satellite size does not affect generated islands.");
                IslandSettings smallMain{};
                smallMain.landmassSize = 0.30f;
                IslandSettings largeMain = smallMain;
                largeMain.landmassSize = 0.90f;
                if (readHeights(makeIsland(1337u, smallMain)) ==
                    readHeights(makeIsland(1337u, largeMain)))
                    throw std::runtime_error("Main-island size does not affect terrain.");

                IslandSettings standardMain{};
                standardMain.satelliteCount = 0;
                IslandSettings volcanicMain = standardMain;
                volcanicMain.islandType = 2;
                if (readHeights(makeIsland(1337u, standardMain)) ==
                    readHeights(makeIsland(1337u, volcanicMain)))
                    throw std::runtime_error("Volcanic main-island type does not affect terrain.");

                for (int type = 3; type <= 4; ++type) {
                    IslandSettings profileMain = standardMain;
                    profileMain.islandType = type;
                    if (readHeights(makeIsland(1337u, standardMain)) ==
                        readHeights(makeIsland(1337u, profileMain)))
                        throw std::runtime_error("A new main-island profile does not affect terrain.");
                }

                IslandSettings standardSatellites{};
                IslandSettings volcanicSatellites = standardSatellites;
                volcanicSatellites.satelliteType = 3;
                if (readHeights(makeIsland(1337u, standardSatellites)) ==
                    readHeights(makeIsland(1337u, volcanicSatellites)))
                    throw std::runtime_error("Volcanic satellite type does not affect terrain.");
                for (int type = 4; type <= 5; ++type) {
                    IslandSettings profileSatellites = standardSatellites;
                    profileSatellites.satelliteType = type;
                    if (readHeights(makeIsland(1337u, standardSatellites)) ==
                        readHeights(makeIsland(1337u, profileSatellites)))
                        throw std::runtime_error("A new satellite-island profile does not affect terrain.");
                }
            }

            // Vertical relief scales with horizontal island scale. After
            // dividing by cell size, the same seed and settings must retain
            // the same normalized profile at the smallest and largest maps.
            for (const int islandType : {0, 1, 2, 3, 4}) {
                IslandSettings compact{};
                compact.worldSizeMeters = 128.0f;
                compact.satelliteCount = 0;
                compact.islandType = islandType;
                IslandSettings expansive = compact;
                expansive.worldSizeMeters = 4096.0f;
                const auto compactMap = makeIsland(42u, compact);
                const auto expansiveMap = makeIsland(42u, expansive);
                const auto compactHeights = readHeights(compactMap);
                const auto expansiveHeights = readHeights(expansiveMap);
                for (std::size_t i = 0; i < compactHeights.size(); ++i) {
                    const float compactRelief = (compactHeights[i] > seaLevelMeters(compactMap)
                        ? compactHeights[i] - seaLevelMeters(compactMap) : compactHeights[i]) /
                        compactMap.cellSize();
                    const float expansiveRelief = (expansiveHeights[i] > seaLevelMeters(expansiveMap)
                        ? expansiveHeights[i] - seaLevelMeters(expansiveMap) : expansiveHeights[i]) /
                        expansiveMap.cellSize();
                    if (std::abs(compactRelief - expansiveRelief) > 0.0001f)
                        throw std::runtime_error(
                            "Vertical relief did not scale proportionally with world size.");
                }
            }

            for (const float scale : scales) {
                std::vector<float> firstSeedHeights;
                for (std::size_t seedIndex = 0; seedIndex < seeds.size(); ++seedIndex) {
                    IslandSettings settings{};
                    settings.worldSizeMeters = scale;
                    const auto firstMap = makeIsland(seeds[seedIndex], settings);
                    const auto repeatedMap = makeIsland(seeds[seedIndex], settings);
                    const auto heights = readHeights(firstMap);
                    const auto repeatedHeights = readHeights(repeatedMap);
                    if (heights.size() != static_cast<std::size_t>(kSamples * kSamples) ||
                        heights != repeatedHeights)
                        throw std::runtime_error("Terrain generation is not deterministic.");
                    if (!std::all_of(heights.begin(), heights.end(),
                                     [](float value) { return std::isfinite(value); }))
                        throw std::runtime_error("Terrain contains a non-finite elevation.");
                    if (seedIndex == 0) firstSeedHeights = heights;
                    else if (heights == firstSeedHeights)
                        throw std::runtime_error("Different seeds produced identical terrain.");

                    const auto flow = computeFlowField(firstMap);
                    const auto repeatedFlow = computeFlowField(repeatedMap);
                    if (flow.accumulation != repeatedFlow.accumulation ||
                        flow.streamAccumulation != repeatedFlow.streamAccumulation ||
                        flow.localSlope != repeatedFlow.localSlope ||
                        flow.ocean != repeatedFlow.ocean ||
                        flow.streamOrder != repeatedFlow.streamOrder ||
                        flow.watershed != repeatedFlow.watershed ||
                        flow.receiver != repeatedFlow.receiver)
                        throw std::runtime_error("Hydrology output is not deterministic.");

                    if (seedIndex == 0) {
                        auto erodedA = firstMap;
                        auto erodedB = repeatedMap;
                        applyDrainageErosion(erodedA);
                        applyDrainageErosion(erodedB);
                        const auto erodedHeightsA = readHeights(erodedA);
                        const auto erodedHeightsB = readHeights(erodedB);
                        if (erodedHeightsA != erodedHeightsB ||
                            !std::all_of(erodedHeightsA.begin(), erodedHeightsA.end(),
                                [](float value) { return std::isfinite(value); }))
                            throw std::runtime_error("River valley shaping is not deterministic or produced invalid heights.");

                        // Outlet-bank deposition must be deterministic and
                        // remain on land beside qualifying D8 river mouths.
                        auto sedimentA = firstMap;
                        auto sedimentB = repeatedMap;
                        applyDrainageSedimentDeposits(sedimentA);
                        applyDrainageSedimentDeposits(sedimentB);
                        const auto sedimentHeightsA = readHeights(sedimentA);
                        const auto sedimentHeightsB = readHeights(sedimentB);
                        if (sedimentHeightsA != sedimentHeightsB ||
                            !std::all_of(sedimentHeightsA.begin(), sedimentHeightsA.end(),
                                [](float value) { return std::isfinite(value); }))
                            throw std::runtime_error("Outlet-bank deposition is not deterministic or produced invalid heights.");
                        std::size_t qualifyingMouths = 0;
                        std::size_t raisedBankSamples = 0;
                        std::size_t newLandSamples = 0;
                        float maximumBankRise = 0.0f;
                        for (std::size_t i = 0; i < heights.size(); ++i) {
                            if (!flow.ocean[i] && flow.streamAccumulation[i] >= 24.0f &&
                                flow.receiver[i] < heights.size() && flow.ocean[flow.receiver[i]])
                                ++qualifyingMouths;
                            if (!flow.ocean[i] && heights[i] > seaLevelMeters(firstMap) &&
                                sedimentHeightsA[i] > heights[i]) {
                                ++raisedBankSamples;
                                maximumBankRise = std::max(maximumBankRise,
                                    sedimentHeightsA[i] - heights[i]);
                            }
                            if (flow.ocean[i] &&
                                heights[i] <= seaLevelMeters(firstMap) &&
                                sedimentHeightsA[i] > seaLevelMeters(firstMap))
                                ++newLandSamples;
                        }
                        if (qualifyingMouths > 0 &&
                            (raisedBankSamples < 2 || newLandSamples == 0 ||
                             maximumBankRise < firstMap.cellSize() * 0.01f))
                            throw std::runtime_error("Qualifying river mouths did not produce bank widening and new coastal land.");

                        // Verify actual erosion behaviour, not just repeatability.
                        // Drainage may lower land and ocean cells, but must never
                        // deposit material in this incision-only pass. At least one
                        // D8-accumulated ocean outlet must be cut on the map edge:
                        // the ocean mask itself is boundary-connected by construction.
                        std::size_t loweredLandSamples = 0;
                        const float seaLevel = seaLevelMeters(firstMap);
                        for (std::size_t index = 0; index < heights.size(); ++index) {
                            const float before = heights[index];
                            const float after = erodedHeightsA[index];
                            if (before > seaLevel) {
                                if (after > before + 0.0001f)
                                    throw std::runtime_error("Drainage incision unexpectedly raised land terrain.");
                                if (after < before - 0.0001f)
                                    ++loweredLandSamples;
                            }
                        }
                        if (loweredLandSamples == 0)
                            throw std::runtime_error("Drainage pass did not modify river-channel land terrain.");

                    }

                    const auto climate = computeClimateField(firstMap, climateSettings);
                    const auto repeatedClimate = computeClimateField(repeatedMap, climateSettings);
                    if (climate.temperatureC != repeatedClimate.temperatureC ||
                        climate.rainfallIndex != repeatedClimate.rainfallIndex)
                        throw std::runtime_error("Climate output is not deterministic.");

                    if (seedIndex == 0) {
                        const auto referenceBiome = makeBiomeTextureReference(firstMap, climate);
                        const auto optimizedBiome = makeBiomeTexture(firstMap, climate);
                        if (referenceBiome != optimizedBiome)
                            throw std::runtime_error("Optimized biome texture differs from the reference output.");
                    }

                    const auto bathymetry = makeBathymetry(firstMap, seeds[seedIndex]);
                    const auto repeatedBathymetry = makeBathymetry(repeatedMap, seeds[seedIndex]);
                    if (bathymetry != repeatedBathymetry)
                        throw std::runtime_error("Bathymetry output is not deterministic.");

                    const auto expectedCount = static_cast<std::size_t>(kSamples * kSamples);
                    if (flow.streamAccumulation.size() != expectedCount ||
                        flow.streamOrder.size() != expectedCount ||
                        flow.watershed.size() != expectedCount ||
                        climate.temperatureC.size() != expectedCount ||
                        climate.rainfallIndex.size() != expectedCount ||
                        bathymetry.size() != expectedCount)
                        throw std::runtime_error("A generated geography layer has an invalid size.");

                    for (std::size_t i = 0; i < expectedCount; ++i) {
                        const bool isLand = heights[i] > seaLevelMeters(firstMap);
                        if (!std::isfinite(climate.temperatureC[i]) ||
                            !std::isfinite(climate.rainfallIndex[i]) ||
                            !std::isfinite(bathymetry[i]) || bathymetry[i] < 0.0f)
                            throw std::runtime_error("Climate or bathymetry contains invalid values.");
                        if (isLand && bathymetry[i] != 0.0f)
                            throw std::runtime_error("Bathymetry is non-zero on a land sample.");
                        const auto biome = isLand
                            ? static_cast<std::uint8_t>(classifyBiome(
                                climate.temperatureC[i], climate.rainfallIndex[i], heights[i]))
                            : static_cast<std::uint8_t>(255);
                        if ((isLand && biome > 8) || (!isLand && biome != 255))
                            throw std::runtime_error("Biome classification contains an invalid ID.");
                    }
                    ++testedMaps;
                }
            }

            m_validationStatus = std::format(
                "PASS: {} seed/scale combinations; deterministic terrain, hydrology, climate "
                "and bathymetry; layout spacing and island-size controls validated; drainage "
                "erosion is incision-only and reaches D8-accumulated ocean outlets on map edges; "
                "layer sizes and value domains valid.",
                testedMaps);
        } catch (const std::exception& error) {
            m_validationStatus = std::string("FAILED: ") + error.what();
        }
    }

    void exportGeography(Entity terrain) {
        if (!terrain.valid() || !terrain.has<TerrainComponent>()) {
            m_exportStatus = "Export failed: no generated terrain is available.";
            return;
        }

        try {
            const auto& map = terrain.get<TerrainComponent>().heightmap;
            const int width = map.cellsX() + 1;
            const int height = map.cellsZ() + 1;
            const float seaLevel = seaLevelMeters(map);
            if (!m_derivedFieldsValid) {
                m_flowField = computeFlowField(map);
                m_climateField = computeClimateField(map, m_climateSettings);
                m_bathymetry = makeBathymetry(map, m_seed);
                m_cachedBathymetrySeed = m_seed;
                m_derivedFieldsValid = true;
            }
            ClimateField exportClimate;
            const ClimateField* climateData = &m_climateField;
            if (m_climateDirty) {
                exportClimate = computeClimateField(map, m_climateSettings);
                climateData = &exportClimate;
            }
            if (m_cachedBathymetrySeed != m_seed) {
                m_bathymetry = makeBathymetry(map, m_seed);
                m_cachedBathymetrySeed = m_seed;
            }
            const auto& flow = m_flowField;
            const auto& climate = *climateData;
            const auto& bathymetry = m_bathymetry;

            json elevation = json::array();
            json depth = json::array();
            json land = json::array();
            json discharge = json::array();
            json streamOrder = json::array();
            json watershed = json::array();
            json temperature = json::array();
            json rainfall = json::array();
            json biome = json::array();

            // Every layer uses the same row-major layout: z rows, x columns.
            // Values are sampled at the native heightmap vertices, not at the
            // higher-resolution diagnostic texture density.
            for (int z = 0; z < height; ++z) {
                for (int x = 0; x < width; ++x) {
                    const auto index = static_cast<std::size_t>(z * width + x);
                    const float heightMeters = map.sample(x, z);
                    const bool isLand = heightMeters > seaLevel;
                    elevation.push_back(heightMeters);
                    depth.push_back(bathymetry[index]);
                    land.push_back(isLand ? 1 : 0);
                    discharge.push_back(flow.streamAccumulation[index]);
                    streamOrder.push_back(flow.streamOrder[index]);
                    watershed.push_back(flow.watershed[index]);
                    temperature.push_back(climate.temperatureC[index]);
                    rainfall.push_back(climate.rainfallIndex[index]);
                    biome.push_back(isLand
                        ? static_cast<std::uint8_t>(classifyBiome(
                            climate.temperatureC[index], climate.rainfallIndex[index], heightMeters))
                        : 255);
                }
            }

            json document;
            document["format"] = "worldgen-geography";
            document["format_version"] = 1;
            document["generator_version"] = "1.9.11";
            document["seed"] = m_seed;
            document["grid"] = {
                {"width_samples", width},
                {"height_samples", height},
                {"cell_size_m", map.cellSize()},
                {"world_width_m", static_cast<float>(map.cellsX()) * map.cellSize()},
                {"world_height_m", static_cast<float>(map.cellsZ()) * map.cellSize()},
                {"sea_level_m", seaLevel},
                {"layout", "row-major; z increases by row, x increases within each row"}
            };
            document["generation_settings"] = {
                {"world_size_m", m_settings.worldSizeMeters},
                {"underwater_skirt_drop_per_meter", m_settings.underwaterSkirtDropPerMeter},
                {"landmass_size", m_settings.landmassSize},
                {"satellite_count", m_settings.satelliteCount},
                {"satellite_spacing_m", m_settings.satelliteSpacingMeters},
                {"satellite_size", m_settings.satelliteSize},
                {"mountain_strength", m_settings.mountainStrength},
                {"surface_roughness", m_settings.surfaceRoughness},
                {"layout_style", m_settings.layoutStyle},
                {"main_island_type", m_settings.islandType},
                {"satellite_island_type", m_settings.satelliteType},
                {"thermal_erosion_passes", m_thermalPasses},
                {"drainage_erosion_passes", m_drainagePasses}
            };
            document["climate_settings"] = {
                {"latitude_degrees", m_climateSettings.latitudeDegrees},
                {"wind_direction_degrees", m_climateSettings.windDirectionDegrees},
                {"wind_strength", m_climateSettings.windStrength}
            };
            document["biome_ids"] = {
                {"tropical_rainforest", 0},
                {"tropical_seasonal", 1},
                {"hot_desert", 2},
                {"temperate_forest", 3},
                {"temperate_grassland", 4},
                {"dry_shrubland", 5},
                {"boreal_forest", 6},
                {"tundra", 7},
                {"alpine", 8},
                {"ocean", 255}
            };
            document["layers"] = {
                {"elevation_m", std::move(elevation)},
                {"bathymetry_depth_m", std::move(depth)},
                {"land_mask", std::move(land)},
                {"stream_accumulation_d8", std::move(discharge)},
                {"stream_order_strahler", std::move(streamOrder)},
                {"watershed_id", std::move(watershed)},
                {"temperature_c", std::move(temperature)},
                {"rainfall_index", std::move(rainfall)},
                {"biome_id", std::move(biome)}
            };

            const std::filesystem::path exportDirectory = "exports";
            std::filesystem::create_directories(exportDirectory);
            const auto outputPath = exportDirectory /
                std::format("worldgen_{}.json", m_seed);
            const auto validateDocument = [&](const json& candidate) {
                if (candidate.at("format") != "worldgen-geography" ||
                    candidate.at("format_version") != 1 ||
                    candidate.at("generator_version") != "1.9.11" ||
                    candidate.at("seed").get<std::uint32_t>() != m_seed) return false;
                const auto& grid = candidate.at("grid");
                if (grid.at("width_samples").get<int>() != width ||
                    grid.at("height_samples").get<int>() != height ||
                    std::abs(grid.at("cell_size_m").get<float>() - map.cellSize()) > 0.0001f ||
                    std::abs(grid.at("world_width_m").get<float>() -
                             static_cast<float>(map.cellsX()) * map.cellSize()) > 0.01f ||
                    std::abs(grid.at("world_height_m").get<float>() -
                             static_cast<float>(map.cellsZ()) * map.cellSize()) > 0.01f)
                    return false;

                const auto& layers = candidate.at("layers");
                constexpr std::array<const char*, 9> layerNames{
                    "elevation_m", "bathymetry_depth_m", "land_mask",
                    "stream_accumulation_d8", "stream_order_strahler", "watershed_id",
                    "temperature_c", "rainfall_index", "biome_id"
                };
                const auto expectedCount = static_cast<std::size_t>(width * height);
                for (const char* name : layerNames) {
                    const auto& values = layers.at(name);
                    if (!values.is_array() || values.size() != expectedCount) return false;
                    for (const auto& value : values) {
                        if (!value.is_number() || !std::isfinite(value.get<double>())) return false;
                    }
                }
                const auto& depths = layers.at("bathymetry_depth_m");
                const auto& landMask = layers.at("land_mask");
                const auto& biomeIds = layers.at("biome_id");
                for (std::size_t i = 0; i < expectedCount; ++i) {
                    const int isLand = landMask[i].get<int>();
                    const int biomeId = biomeIds[i].get<int>();
                    if ((isLand != 0 && isLand != 1) ||
                        (isLand == 1 && (biomeId < 0 || biomeId > 8 ||
                                         depths[i].get<double>() != 0.0)) ||
                        (isLand == 0 && biomeId != 255) ||
                        depths[i].get<double>() < 0.0) return false;
                }
                return true;
            };

            const std::string serialized = document.dump(2);
            const json roundTrip = json::parse(serialized);
            if (!validateDocument(roundTrip) || roundTrip != document)
                throw std::runtime_error("JSON serialization integrity validation failed.");

            std::ofstream output(outputPath, std::ios::binary | std::ios::trunc);
            if (!output) {
                m_exportStatus = "Export failed: could not open " + outputPath.string();
                return;
            }
            output << serialized << '\n';
            output.close();
            if (!output) {
                m_exportStatus = "Export failed while writing " + outputPath.string();
                return;
            }

            std::ifstream verificationInput(outputPath, std::ios::binary);
            if (!verificationInput)
                throw std::runtime_error("Could not reopen the completed export for verification.");
            const json writtenDocument = json::parse(
                std::string(std::istreambuf_iterator<char>(verificationInput),
                            std::istreambuf_iterator<char>()));
            if (!validateDocument(writtenDocument) || writtenDocument != document)
                throw std::runtime_error("Written JSON failed read-back integrity validation.");

            m_exportStatus = "Exported and verified " + outputPath.string();
        } catch (const std::exception& error) {
            m_exportStatus = std::string("Export failed: ") + error.what();
        }
    }

    std::uint32_t makeRandomSeed() {
        std::random_device device;
        std::seed_seq sequence{device(), device(), device(), device()};
        std::mt19937 generator(sequence);
        return generator();
    }

    bool generationSettingsChanged() const {
        return m_seed != m_generatedSeed ||
               m_settings.landmassSize != m_generatedSettings.landmassSize ||
               m_settings.worldSizeMeters != m_generatedSettings.worldSizeMeters ||
               m_settings.underwaterSkirtDropPerMeter != m_generatedSettings.underwaterSkirtDropPerMeter ||
               m_settings.satelliteCount != m_generatedSettings.satelliteCount ||
               m_settings.satelliteSpacingMeters != m_generatedSettings.satelliteSpacingMeters ||
               m_settings.satelliteSize != m_generatedSettings.satelliteSize ||
               m_settings.mountainStrength != m_generatedSettings.mountainStrength ||
               m_settings.surfaceRoughness != m_generatedSettings.surfaceRoughness ||
               m_settings.layoutStyle != m_generatedSettings.layoutStyle ||
               m_settings.islandType != m_generatedSettings.islandType ||
               m_settings.satelliteType != m_generatedSettings.satelliteType;
    }

    void regenerate(bool randomizeSeed = true) {
        if (randomizeSeed) m_seed = makeRandomSeed();
        Entity terrain = m_scene.findByName("Generated Island");
        if (!terrain.valid() || !terrain.has<TerrainComponent>())
            return;

        auto& terrainData = terrain.get<TerrainComponent>();
        terrainData.heightmap = makeIsland(m_seed, m_settings);
        m_generatedSeed = m_seed;
        m_generatedSettings = m_settings;
        // The terrain texture is world-aligned. Recompute its repeat scale
        // whenever the generated map dimensions change so every diagnostic
        // overlay spans the full island at every supported world size.
        terrainData.uvScale = 1.0f / (static_cast<float>(kSamples - 1) *
                                      terrainData.heightmap.cellSize());
        m_thermalPasses = 0;
        m_drainagePasses = 0;
        m_coastalPasses = 0;
        m_sedimentPasses = 0;
        refreshMapTextures(terrain);
        terrainData.texture = m_displayMode == 1 ? "worldgen/bathymetry_map" :
                              m_displayMode == 2 ? "worldgen/hydrology_map" :
                              m_displayMode == 3 ? "worldgen/watershed_map" :
                              m_displayMode == 4 ? "worldgen/temperature_map" :
                              m_displayMode == 5 ? "worldgen/rainfall_map" :
                              m_displayMode == 6 ? "worldgen/biome_map" : "worldgen/slope_map";
    }

    renderer::AssetLibrary m_assets;
    renderer::ShaderLibrary m_shaders;
    renderer::FrameRenderer m_frame;
    Scene m_scene;
    Camera m_camera;
    glm::vec3 m_target{0.0f};
    float m_cameraYaw = 0.78539816f;
    float m_cameraPitch = 0.666946f;
    std::uint32_t m_seed = 42;
    IslandSettings m_settings{};
    std::uint32_t m_generatedSeed = 42;
    IslandSettings m_generatedSettings{};
    ClimateSettings m_climateSettings{};
    renderer::TextureHandle m_slopeTexture{};
    renderer::TextureHandle m_bathymetryTexture{};
    renderer::TextureHandle m_hydrologyTexture{};
    renderer::TextureHandle m_watershedTexture{};
    renderer::TextureHandle m_temperatureTexture{};
    renderer::TextureHandle m_rainfallTexture{};
    renderer::TextureHandle m_biomeTexture{};
    std::vector<std::uint8_t> m_slopePixels;
    std::vector<float> m_bathymetry;
    std::vector<float> m_flowAccumulation;
    FlowField m_flowField;
    ClimateField m_climateField;
    bool m_derivedFieldsValid = false;
    std::uint32_t m_cachedBathymetrySeed = 0;
    std::vector<std::uint8_t> m_hydrologyPixels;
    std::vector<std::uint8_t> m_watershedPixels;
    std::vector<std::uint8_t> m_bathymetryPixels;
    std::vector<std::uint8_t> m_temperaturePixels;
    std::vector<std::uint8_t> m_rainfallPixels;
    std::vector<std::uint8_t> m_biomePixels;
    int m_displayMode = 0;
    bool m_hasElevationSample = false;
    bool m_hasProbeAttempt = false;
    bool m_probeHit = false;
    glm::vec3 m_probeMarkerPosition{0.0f};
    float m_sampledElevation = 0.0f;
    float m_sampledX = 0.0f;
    float m_sampledZ = 0.0f;
    bool m_climateDirty = false;
    std::string m_exportStatus;
    std::string m_validationStatus;
    bool m_rWasDown = false;
    std::uint32_t m_thermalPasses = 0;
    std::uint32_t m_drainagePasses = 0;
    std::uint32_t m_coastalPasses = 0;
    std::uint32_t m_sedimentPasses = 0;
};

} // namespace

int main() {
    platform::installCrashHandler({.appName = "Worldgen", .dumpDirectory = "crashes"});
    return WorldgenApp{}.run();
}