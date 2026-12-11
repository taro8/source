#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <DirectXMath.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <memory>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <vector>

#include "GltfSoldier.h"
#include "Animation Control.h"
#include "Animation Data.h"
#include "FileMan.h"
#include "Soldier Control.h"
#include "himage.h"
#include "vobject.h"

namespace
{
using namespace DirectX;

constexpr auto configPath = "ANIMS\\Gltf\\Soldiers.txt";
constexpr UINT32 maxFileSize = 32 * 1024 * 1024;
constexpr int imageSize = 256;
constexpr int imageOrigin = imageSize / 2;

std::vector<BYTE> ReadFile(std::string path)
{
    if (!FileExists(path.data()))
        return {};
    const HWFILE file = FileOpen(path.data(), FILE_ACCESS_READ);
    if (!file)
        return {};
    const UINT32 size = FileGetSize(file);
    std::vector<BYTE> bytes;
    if (size && size <= maxFileSize)
    {
        bytes.resize(size);
        UINT32 read = 0;
        if (!FileRead(file, bytes.data(), size, &read) || read != size)
            bytes.clear();
    }
    FileClose(file);
    return bytes;
}

struct Asset
{
    explicit Asset(const std::string& path) : bytes(ReadFile(path))
    {
        cgltf_options options{};
        cgltf_data* parsed = nullptr;
        if (!bytes.empty() &&
            cgltf_parse(&options, bytes.data(), bytes.size(), &parsed) == cgltf_result_success)
        {
            if (parsed->file_type == cgltf_file_type_glb && parsed->buffers_count <= 1 &&
                (!parsed->buffers_count || !parsed->buffers[0].uri) &&
                parsed->extensions_required_count == 0 &&
                cgltf_load_buffers(&options, parsed, nullptr) == cgltf_result_success &&
                cgltf_validate(parsed) == cgltf_result_success)
                data.reset(parsed);
            else
                cgltf_free(parsed);
        }
    }

    std::vector<BYTE> bytes;
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data{nullptr, cgltf_free};
};

struct Clip
{
    std::string path;
    std::string name;
    float samplesPerSecond = 0;
    float startTime = 0;
    std::optional<UINT16> surface;
};

struct Gear
{
    unsigned slot;
    unsigned item;
    std::string path;
    std::string socket;
};

struct DirectionalLight
{
    XMFLOAT3 towardLight;
    float strength;
};

struct LightingTone
{
    float shadow = 0.30f;
    float midtone = 0.65f;
    float highlight = 1.f;

    float Evaluate(float incoming) const
    {
        const float amount = 1.f - 1.f / (1.f + incoming);
        if (amount <= 0.5f)
            return shadow + (midtone - shadow) * (2.f * amount);
        return midtone + (highlight - midtone) * (2.f * amount - 1.f);
    }
};

struct Config
{
    Config()
    {
        const auto bytes = ReadFile(configPath);
        std::istringstream input(std::string(bytes.begin(), bytes.end()));
        for (std::string line; std::getline(input, line);)
        {
            std::istringstream row(line);
            std::string kind;
            row >> kind;
            if (kind == "camera")
            {
                float newScale, newYaw, newElevation, newX, newY;
                if (row >> newScale >> newYaw >> newElevation >> newX >> newY &&
                    newScale > 0 && newScale <= 2000 &&
                    std::isfinite(newYaw) && std::isfinite(newElevation) &&
                    std::abs(newX) < imageOrigin && std::abs(newY) < imageOrigin)
                {
                    scale = newScale;
                    yaw = XMConvertToRadians(newYaw);
                    elevation = XMConvertToRadians(newElevation);
                    offsetX = newX;
                    offsetY = newY;
                    float newDirectionStep;
                    if (row >> newDirectionStep && std::isfinite(newDirectionStep))
                        directionStep = XMConvertToRadians(newDirectionStep);
                }
            }
            else if (kind == "outline")
            {
                float widthOrStrength;
                if (!(row >> widthOrStrength) || !std::isfinite(widthOrStrength))
                    continue;

                row >> std::ws;
                if (row.eof() || row.peek() == '#')
                {
                    // Older manifests supply only the strength of the one-pixel outline.
                    outlineWidth = 1.f;
                    outlineStrength = std::clamp(widthOrStrength, 0.f, 1.f);
                }
                else
                {
                    float strength;
                    if (!(row >> strength) || !std::isfinite(strength))
                        continue;
                    outlineWidth = std::clamp(widthOrStrength, 0.f, static_cast<float>(imageSize));
                    outlineStrength = std::clamp(strength, 0.f, 1.f);
                }
            }
            else if (kind == "tone")
            {
                LightingTone candidate;
                if (row >> candidate.shadow >> candidate.midtone >> candidate.highlight &&
                    candidate.shadow >= 0.f && candidate.midtone >= candidate.shadow &&
                    candidate.highlight >= candidate.midtone && std::isfinite(candidate.highlight))
                    lightingTone = candidate;
            }
            else if (kind == "skin_brightness")
            {
                float multiplier;
                if (row >> multiplier && multiplier > 0.f && std::isfinite(multiplier))
                    skinBrightness = std::pow(multiplier, 1.f / 2.2f);
            }
            else if (kind == "material_color")
            {
                std::string name;
                unsigned red, green, blue;
                if (row >> std::quoted(name) >> red >> green >> blue &&
                    !name.empty() && red <= 255 && green <= 255 && blue <= 255)
                    materialColors[name] = FROMRGB(red, green, blue);
            }
            else if (kind == "light")
            {
                float x, y, z, strength;
                if (row >> x >> y >> z >> strength && std::isfinite(x) && std::isfinite(y) &&
                    std::isfinite(z) && std::isfinite(strength) && strength > 0)
                {
                    x = XMConvertToRadians(x);
                    y = XMConvertToRadians(y);
                    z = XMConvertToRadians(z);
                    // Blender XYZ Euler rotates the Sun's local +Z toward the source.
                    const float bx = std::sin(y) * std::cos(x);
                    const float by = -std::sin(x);
                    lights.push_back({{std::cos(z) * bx - std::sin(z) * by,
                                       std::cos(y) * std::cos(x),
                                      -std::sin(z) * bx - std::cos(z) * by}, strength});
                }
            }
            else if (kind == "body")
            {
                unsigned id;
                std::string path;
                if (row >> id >> std::quoted(path, '"', '|') && id <= REGFEMALE && !path.empty())
                    bodies[id] = path;
            }
            else if (kind == "clip")
            {
                unsigned state;
                Clip clip;
                if (row >> state >> std::quoted(clip.path, '"', '|') >> std::quoted(clip.name) >>
                    clip.samplesPerSecond && state < NUMANIMATIONSTATES &&
                    clip.samplesPerSecond > 0 && std::isfinite(clip.samplesPerSecond))
                {
                    float startTime;
                    if (row >> startTime)
                    {
                        if (startTime < 0 || !std::isfinite(startTime))
                            continue;
                        clip.startTime = startTime;
                        row >> std::ws;
                        if (!row.eof() && row.peek() != '#')
                        {
                            unsigned surface;
                            if (!(row >> surface) || surface >= NUMANIMATIONSURFACETYPES)
                                continue;
                            clip.surface = static_cast<UINT16>(surface);
                        }
                    }
                    clips[state] = clip;
                }
            }
            else if (kind == "rig")
                row >> std::quoted(rigPath, '"', '|');
            else if (kind == "gear")
            {
                Gear gear{};
                if (row >> gear.slot >> gear.item >> std::quoted(gear.path, '"', '|') >>
                    std::quoted(gear.socket) && gear.item && !gear.path.empty())
                    equipment.push_back(std::move(gear));
            }
        }
    }

    const cgltf_data* Load(const std::string& path)
    {
        auto found = assets.find(path);
        if (found == assets.end())
            found = assets.emplace(path, std::make_unique<Asset>(path)).first;
        return found->second->data.get();
    }

    float scale = 40;
    float yaw = XM_PIDIV4;
    float elevation = std::atan(0.5f);
    float directionStep = XM_PIDIV4;
    float offsetX = 0;
    float offsetY = 0;
    float outlineWidth = 1.f;
    float outlineStrength = 0;
    LightingTone lightingTone;
    float skinBrightness = 1.f;
    std::vector<DirectionalLight> lights;
    std::unordered_map<std::string, UINT32> materialColors;
    std::string rigPath;
    std::unordered_map<unsigned, std::string> bodies;
    std::unordered_map<unsigned, Clip> clips;
    std::vector<Gear> equipment;
    std::unordered_map<std::string, std::unique_ptr<Asset>> assets;
};

const cgltf_accessor* Attribute(const cgltf_primitive& primitive, cgltf_attribute_type type)
{
    for (size_t i = 0; i < primitive.attributes_count; ++i)
        if (primitive.attributes[i].type == type && primitive.attributes[i].index == 0)
            return primitive.attributes[i].data;
    return nullptr;
}

bool Sample(const cgltf_animation_sampler& sampler, float time, bool rotation, float* value)
{
    const auto* input = sampler.input;
    const auto* output = sampler.output;
    const size_t count = input->count;
    if (!count || sampler.interpolation == cgltf_interpolation_type_cubic_spline)
        return false;

    size_t low = 0;
    size_t high = count;
    while (low < high)
    {
        const size_t mid = low + (high - low) / 2;
        float timestamp = 0;
        if (!cgltf_accessor_read_float(input, mid, &timestamp, 1))
            return false;
        if (timestamp <= time)
            low = mid + 1;
        else
            high = mid;
    }
    const size_t first = low ? low - 1 : 0;
    const size_t second = low < count ? low : first;
    const size_t width = rotation ? 4 : 3;
    if (!cgltf_accessor_read_float(output, first, value, width))
        return false;
    if (first == second || sampler.interpolation == cgltf_interpolation_type_step)
        return true;

    float start = 0, end = 0, next[4]{};
    if (!cgltf_accessor_read_float(input, first, &start, 1) ||
        !cgltf_accessor_read_float(input, second, &end, 1) ||
        !cgltf_accessor_read_float(output, second, next, width) || !(end > start))
        return false;
    const float fraction = (time - start) / (end - start);
    if (rotation)
    {
        const XMFLOAT4 a(value), b(next);
        XMFLOAT4 result;
        XMStoreFloat4(&result, XMQuaternionSlerp(XMLoadFloat4(&a), XMLoadFloat4(&b), fraction));
        value[0] = result.x;
        value[1] = result.y;
        value[2] = result.z;
        value[3] = result.w;
    }
    else
        for (size_t i = 0; i < width; ++i)
            value[i] += (next[i] - value[i]) * fraction;
    return true;
}

bool MakePose(const cgltf_data& model, const cgltf_animation& clip, float time,
              std::vector<cgltf_node>& pose)
{
    pose.assign(model.nodes, model.nodes + model.nodes_count);
    std::unordered_map<std::string, cgltf_node*> named;
    for (auto& node : pose)
    {
        if (node.parent)
            node.parent = &pose[node.parent - model.nodes];
        if (node.name && *node.name && !named.emplace(node.name, &node).second)
            named[node.name] = nullptr;
    }
    bool animated = false;
    for (size_t i = 0; i < clip.channels_count; ++i)
    {
        const auto& channel = clip.channels[i];
        const auto* source = channel.target_node;
        if (!source || !source->name || channel.target_path == cgltf_animation_path_type_weights)
            return false;
        const auto match = named.find(source->name);
        if (match == named.end() || !match->second || match->second->has_matrix)
            return false;
        auto& target = *match->second;
        if ((source->parent == nullptr) != (target.parent == nullptr) ||
            (source->parent && (!source->parent->name || !target.parent->name ||
             std::string(source->parent->name) != target.parent->name)))
            return false;

        float* property = nullptr;
        switch (channel.target_path)
        {
            case cgltf_animation_path_type_translation: property = target.translation; break;
            case cgltf_animation_path_type_rotation: property = target.rotation; break;
            case cgltf_animation_path_type_scale: property = target.scale; break;
            default: return false;
        }
        if (!Sample(*channel.sampler, time, channel.target_path == cgltf_animation_path_type_rotation,
                    property))
            return false;
        animated = true;
    }
    return animated;
}

XMMATRIX WorldMatrix(const cgltf_node& node)
{
    XMFLOAT4X4 matrix;
    cgltf_node_transform_world(&node, &matrix.m[0][0]);
    return XMLoadFloat4x4(&matrix);
}

const cgltf_node* FindNode(const std::vector<cgltf_node>& pose, const char* name)
{
    if (!name || !*name)
        return nullptr;
    const cgltf_node* result = nullptr;
    for (const auto& node : pose)
        if (node.name && std::strcmp(node.name, name) == 0)
        {
            if (result)
                return nullptr;
            result = &node;
        }
    return result;
}

struct Pixel
{
    float depth = -std::numeric_limits<float>::infinity();
    UINT16 color = 0;
};

struct Image
{
    std::array<Pixel, imageSize * imageSize> pixels;
    int left = imageSize, top = imageSize, right = 0, bottom = 0;
};

using Rgb = std::array<float, 3>;
using BodyColors = std::array<std::optional<UINT16>, 4>;
using PaletteRamp = std::array<UINT16, 256>;

const PaletteReplacementType* FindPaletteReplacement(const PaletteRepID& id)
{
    if (!gpPalRep || !id[0])
        return nullptr;

    PaletteRepID mutableId{};
    std::copy_n(id, sizeof(mutableId), mutableId);
    UINT8 index = 0;
    if (!GetPaletteRepIndexFromID(mutableId, &index) || !gpPalRep[index].ubPaletteSize)
        return nullptr;
    return &gpPalRep[index];
}

std::optional<UINT16> PaletteMidtone(const PaletteReplacementType* palette)
{
    if (!palette)
        return std::nullopt;
    const auto middle = palette->ubPaletteSize / 2;
    return Get16BPPColor(FROMRGB(palette->r[middle], palette->g[middle], palette->b[middle]));
}

int Brightness(const Rgb& rgb)
{
    const float value = 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
    return std::isnan(value) ? 0 : static_cast<int>(std::lround(255.f * std::clamp(value, 0.f, 1.f)));
}

PaletteRamp MakePaletteRamp(const PaletteReplacementType& palette)
{
    PaletteRamp ramp{};
    std::array<int, 256> distance;
    distance.fill(256);
    for (unsigned i = 0; i < palette.ubPaletteSize; ++i)
    {
        const auto color = Get16BPPColor(FROMRGB(palette.r[i], palette.g[i], palette.b[i]));
        const int brightness = Brightness({palette.r[i] / 255.f, palette.g[i] / 255.f, palette.b[i] / 255.f});
        for (int level = 0; level < static_cast<int>(ramp.size()); ++level)
        {
            const int error = std::abs(brightness - level);
            if (error < distance[level])
            {
                distance[level] = error;
                ramp[level] = color;
            }
        }
    }
    return ramp;
}

bool IsSkinMaterial(const cgltf_material* material)
{
    if (!material || !material->name)
        return false;
    const auto* name = material->name;
    return _stricmp(name, "skin") == 0 || _stricmp(name, "body") == 0 || _stricmp(name, "face") == 0;
}

std::optional<UINT16> BodyMaterialColor(const cgltf_material* material, const BodyColors* colors)
{
    if (!colors || !material || !material->name)
        return std::nullopt;
    const auto* name = material->name;
    if (_stricmp(name, "pants") == 0)
        return (*colors)[0];
    if (_stricmp(name, "shirt") == 0 || _stricmp(name, "vest") == 0)
        return (*colors)[1];
    if (IsSkinMaterial(material))
        return (*colors)[2];
    if (_stricmp(name, "hair") == 0)
        return (*colors)[3];
    return std::nullopt;
}

UINT16 PackColor(const Rgb& rgb)
{
    const auto channel = [](float value) {
        return std::isfinite(value) ? static_cast<int>(255 * std::clamp(value, 0.f, 1.f)) : 0;
    };
    return Get16BPPColor(FROMRGB(channel(rgb[0]), channel(rgb[1]), channel(rgb[2])));
}

float DisplayColor(float linear)
{
    return linear <= 0.0031308f ? 12.92f * linear : 1.055f * std::pow(linear, 1.f / 2.4f) - 0.055f;
}

std::array<UINT8, 256> MakeOutlineRamp(float coverage)
{
    // FullBodyGroup Darken color in the Photobooth compositor, in linear RGB.
    constexpr float outlineGray = 0.01639115f;
    std::array<UINT8, 256> ramp{};
    for (size_t i = 0; i < ramp.size(); ++i)
    {
        const float display = i / 255.f;
        const float linear = display <= 0.04045f
            ? display / 12.92f : std::pow((display + 0.055f) / 1.055f, 2.4f);
        const float darkened = linear + coverage * ((std::min)(outlineGray, linear) - linear);
        ramp[i] = static_cast<UINT8>(std::lround(DisplayColor(darkened) * 255.f));
    }
    return ramp;
}

void ApplyOutline(Image& image, int width, const std::array<UINT8, 256>& fullRamp,
                  const std::array<UINT8, 256>& fringeRamp, bool hasFringe)
{
    const int columns = image.right - image.left;
    const int rows = image.bottom - image.top;
    const int stride = columns + 2;
    std::vector<UINT16> distance(stride * (rows + 2), 0);

    // Empty pixels and the padded border are zero. Two sweeps find the nearest empty pixel.
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x)
        {
            const auto& pixel = image.pixels[(image.top + y) * imageSize + image.left + x];
            const int index = (y + 1) * stride + x + 1;
            if (std::isfinite(pixel.depth))
                distance[index] = 1 + (std::min)(distance[index - 1], distance[index - stride]);
        }

    for (int y = rows - 1; y >= 0; --y)
        for (int x = columns - 1; x >= 0; --x)
        {
            const int index = (y + 1) * stride + x + 1;
            auto& depth = distance[index];
            if (!depth)
                continue;
            const auto neighbor = 1 + (std::min)(distance[index + 1], distance[index + stride]);
            depth = (std::min)(depth, static_cast<UINT16>(neighbor));
            if (depth > width && (!hasFringe || depth != width + 1))
                continue;

            const auto& ramp = depth <= width ? fullRamp : fringeRamp;
            auto& pixel = image.pixels[(image.top + y) * imageSize + image.left + x];
            const auto rgb = GetRGBColor(pixel.color);
            pixel.color = Get16BPPColor(FROMRGB(ramp[SGPGetRValue(rgb)],
                                               ramp[SGPGetGValue(rgb)],
                                               ramp[SGPGetBValue(rgb)]));
        }
}

float Edge(const XMFLOAT3& a, const XMFLOAT3& b, float x, float y)
{
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
}

void RasterTriangle(Image& image, const XMFLOAT3& a, const XMFLOAT3& b,
                    const XMFLOAT3& c, UINT16 color, const Rgb* colors, const PaletteRamp* paletteRamp)
{
    const float area = Edge(a, b, c.x, c.y);
    if (!std::isfinite(area) || std::abs(area) < 0.001f)
        return;
    const auto bound = [](float coordinate) {
        return static_cast<int>(std::clamp(coordinate, 0.f, static_cast<float>(imageSize)));
    };
    const int left = bound(std::floor((std::min)({a.x, b.x, c.x})));
    const int right = bound(std::ceil((std::max)({a.x, b.x, c.x})));
    const int top = bound(std::floor((std::min)({a.y, b.y, c.y})));
    const int bottom = bound(std::ceil((std::max)({a.y, b.y, c.y})));
    for (int y = top; y < bottom; ++y)
        for (int x = left; x < right; ++x)
        {
            const float wa = Edge(b, c, x + 0.5f, y + 0.5f) / area;
            const float wb = Edge(c, a, x + 0.5f, y + 0.5f) / area;
            const float wc = 1.f - wa - wb;
            if (wa < 0 || wb < 0 || wc < 0)
                continue;
            const float z = a.z * wa + b.z * wb + c.z * wc;
            auto& pixel = image.pixels[y * imageSize + x];
            if (z <= pixel.depth)
                continue;
            UINT16 shaded = color;
            if (colors)
            {
                Rgb interpolated{};
                for (size_t component = 0; component < interpolated.size(); ++component)
                    interpolated[component] = wa * colors[0][component] + wb * colors[1][component] +
                                              wc * colors[2][component];
                shaded = paletteRamp ? (*paletteRamp)[Brightness(interpolated)] : PackColor(interpolated);
            }
            pixel = {z, shaded};
            image.left = (std::min)(image.left, x);
            image.top = (std::min)(image.top, y);
            image.right = (std::max)(image.right, x + 1);
            image.bottom = (std::max)(image.bottom, y + 1);
        }
}

bool DrawMesh(Image& image, const cgltf_data& asset, const cgltf_node* meshNodes,
              const std::vector<cgltf_node>& bodyPose, const cgltf_node* socket,
              const Config& config, unsigned direction, const BodyColors* bodyColors = nullptr,
              const PaletteRamp* pantsRamp = nullptr)
{
    const auto rotation = XMMatrixRotationY(config.yaw + direction * config.directionStep) *
                          XMMatrixRotationX(config.elevation);
    // The Photobooth angles are given in the rear-view reference orientation.
    const auto lightView = XMMatrixRotationY(config.yaw + NORTHWEST * config.directionStep) *
                           XMMatrixRotationX(config.elevation);
    std::vector<DirectionalLight> viewLights = config.lights;
    for (auto& light : viewLights)
        XMStoreFloat3(&light.towardLight, XMVector3TransformNormal(XMLoadFloat3(&light.towardLight), lightView));

    bool hasMesh = false;
    for (size_t meshIndex = 0; meshIndex < asset.nodes_count; ++meshIndex)
    {
        const auto& node = meshNodes[meshIndex];
        if (!node.mesh)
            continue;
        if ((node.skin != nullptr) == (socket != nullptr))
            continue;
        hasMesh = true;
        std::vector<XMMATRIX> joints;
        std::vector<XMMATRIX> jointNormals;
        const auto rigidTransform = socket ? WorldMatrix(node) * WorldMatrix(*socket) : XMMatrixIdentity();
        const auto rigidNormal = socket && !viewLights.empty()
            ? XMMatrixTranspose(XMMatrixInverse(nullptr, rigidTransform)) : XMMatrixIdentity();
        for (size_t i = 0; node.skin && i < node.skin->joints_count; ++i)
        {
            XMFLOAT4X4 inverseBind;
            XMStoreFloat4x4(&inverseBind, XMMatrixIdentity());
            if (node.skin->inverse_bind_matrices &&
                !cgltf_accessor_read_float(node.skin->inverse_bind_matrices, i, &inverseBind.m[0][0], 16))
                return false;
            const auto* joint = meshNodes == bodyPose.data()
                ? &bodyPose[node.skin->joints[i] - asset.nodes]
                : FindNode(bodyPose, node.skin->joints[i]->name);
            if (!joint)
                return false;
            joints.push_back(XMLoadFloat4x4(&inverseBind) * WorldMatrix(*joint));
            if (!viewLights.empty())
                jointNormals.push_back(XMMatrixTranspose(XMMatrixInverse(nullptr, joints.back())));
        }

        for (size_t i = 0; i < node.mesh->primitives_count; ++i)
        {
            const auto& primitive = node.mesh->primitives[i];
            const auto* positions = Attribute(primitive, cgltf_attribute_type_position);
            const auto* jointIndices = Attribute(primitive, cgltf_attribute_type_joints);
            const auto* weights = Attribute(primitive, cgltf_attribute_type_weights);
            if (primitive.type != cgltf_primitive_type_triangles || !positions ||
                (node.skin && (!jointIndices || !weights)) || primitive.targets_count ||
                positions->count > 65536)
                return false;
            std::vector<XMFLOAT3> vertices(positions->count);
            const auto* normals = viewLights.empty() ? nullptr : Attribute(primitive, cgltf_attribute_type_normal);
            std::vector<float> illumination;
            if (normals)
                illumination.resize(vertices.size());
            for (size_t v = 0; v < vertices.size(); ++v)
            {
                float position[3], weight[4];
                cgltf_uint joint[4];
                if (!cgltf_accessor_read_float(positions, v, position, 3))
                    return false;
                const auto point = XMVectorSet(position[0], position[1], position[2], 1.f);
                auto result = XMVector3TransformCoord(point, rigidTransform);
                XMVECTOR normal = XMVectorZero();
                XMVECTOR skinnedNormal = XMVectorZero();
                if (normals)
                {
                    XMFLOAT3 sourceNormal{};
                    if (!cgltf_accessor_read_float(normals, v, &sourceNormal.x, 3))
                        return false;
                    normal = XMLoadFloat3(&sourceNormal);
                    if (!node.skin)
                        skinnedNormal = XMVector3TransformNormal(normal, rigidNormal);
                }
                if (node.skin)
                {
                    if (!cgltf_accessor_read_float(weights, v, weight, 4) ||
                        !cgltf_accessor_read_uint(jointIndices, v, joint, 4))
                        return false;
                    result = XMVectorZero();
                    float total = 0;
                    for (size_t influence = 0; influence < 4; ++influence)
                    {
                        if (joint[influence] >= joints.size() || !std::isfinite(weight[influence]))
                            return false;
                        result = XMVectorAdd(result, XMVectorScale(
                            XMVector3TransformCoord(point, joints[joint[influence]]), weight[influence]));
                        if (normals && weight[influence] != 0)
                        {
                            const auto transformed = XMVector3TransformNormal(normal, jointNormals[joint[influence]]);
                            skinnedNormal = XMVectorAdd(skinnedNormal, XMVectorScale(transformed, weight[influence]));
                        }
                        total += weight[influence];
                    }
                    if (!(total > 0))
                        return false;
                    result = XMVectorScale(result, 1.f / total);
                }
                if (normals)
                {
                    float incoming = 0;
                    const float lengthSquared = XMVectorGetX(XMVector3LengthSq(skinnedNormal));
                    if (std::isfinite(lengthSquared) && lengthSquared > 1.e-8f)
                    {
                        const auto viewNormal = XMVector3Normalize(XMVector3TransformNormal(skinnedNormal, rotation));
                        for (const auto& light : viewLights)
                            incoming += light.strength * (std::max)(0.f, XMVectorGetX(
                                XMVector3Dot(viewNormal, XMLoadFloat3(&light.towardLight))));
                    }
                    const float linear = config.lightingTone.Evaluate(incoming);
                    illumination[v] = std::pow(linear, 1.f / 2.2f);
                }
                XMStoreFloat3(&vertices[v], XMVector3TransformNormal(result, rotation));
                vertices[v].x = imageOrigin + config.offsetX + vertices[v].x * config.scale;
                vertices[v].y = imageOrigin + config.offsetY - vertices[v].y * config.scale;
                if (!std::isfinite(vertices[v].x) || !std::isfinite(vertices[v].y) ||
                    !std::isfinite(vertices[v].z))
                    return false;
            }

            const float fallback[4]{0.6f, 0.6f, 0.6f, 1.f};
            const float* tint = primitive.material && primitive.material->has_pbr_metallic_roughness
                ? primitive.material->pbr_metallic_roughness.base_color_factor : fallback;
            const auto* material = primitive.material;
            const auto configured = material && material->name ? config.materialColors.find(material->name)
                                                               : config.materialColors.end();
            const bool hasColorOverride = configured != config.materialColors.end();
            const auto bodyColor = BodyMaterialColor(material, bodyColors);
            const auto* paletteRamp = !hasColorOverride && pantsRamp && material && material->name &&
                _stricmp(material->name, "pants") == 0 ? pantsRamp : nullptr;
            const UINT16 color = hasColorOverride ? Get16BPPColor(configured->second)
                                                 : bodyColor.value_or(PackColor({tint[0], tint[1], tint[2]}));
            std::vector<Rgb> vertexColors;
            const auto* colors = hasColorOverride || bodyColor ? nullptr : Attribute(primitive, cgltf_attribute_type_color);
            const float skinBrightness = bodyColors && IsSkinMaterial(primitive.material) ? config.skinBrightness : 1.f;
            if (colors || normals || skinBrightness != 1.f)
            {
                const auto packed = GetRGBColor(color);
                const Rgb base{SGPGetRValue(packed) / 255.f, SGPGetGValue(packed) / 255.f,
                               SGPGetBValue(packed) / 255.f};
                vertexColors.resize(vertices.size(), base);
                for (size_t v = 0; v < vertexColors.size(); ++v)
                {
                    if (colors)
                    {
                        float vertexColor[4]{};
                        if (!cgltf_accessor_read_float(colors, v, vertexColor, 4))
                            return false;
                        for (size_t component = 0; component < vertexColors[v].size(); ++component)
                        {
                            const float factor = primitive.material && primitive.material->has_pbr_metallic_roughness
                                ? tint[component] : 1.f;
                            vertexColors[v][component] = DisplayColor(vertexColor[component] * factor);
                        }
                    }
                    const float brightness = skinBrightness * (normals ? illumination[v] : 1.f);
                    for (auto& component : vertexColors[v])
                        component *= brightness;
                }
            }
            const size_t count = primitive.indices ? primitive.indices->count : vertices.size();
            if (count > 393216 || count % 3)
                return false;
            for (size_t t = 0; t < count; t += 3)
            {
                size_t triangle[3];
                for (size_t corner = 0; corner < 3; ++corner)
                {
                    triangle[corner] = primitive.indices ? cgltf_accessor_read_index(primitive.indices, t + corner)
                                                        : t + corner;
                    if (triangle[corner] >= vertices.size())
                        return false;
                }
                Rgb colors[3];
                if (!vertexColors.empty())
                    for (size_t corner = 0; corner < 3; ++corner)
                        colors[corner] = vertexColors[triangle[corner]];
                RasterTriangle(image, vertices[triangle[0]], vertices[triangle[1]], vertices[triangle[2]],
                               color, vertexColors.empty() ? nullptr : colors, paletteRamp);
            }
        }
    }
    return hasMesh;
}
}

bool DrawGltfSoldier(const SOLDIERTYPE& soldier, UINT16 surface, UINT16 frame,
                     int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth,
                     UINT32 pitch, UINT16 z, bool testZ, bool writeZ, bool obscured,
                     bool measureOnly, SGPRect& bounds)
{
    static Config config;
    const auto body = config.bodies.find(soldier.ubBodyType);
    const auto clipConfig = config.clips.find(soldier.usAnimState);
    const auto framesPerDirection = gAnimSurfaceDatabase[surface].uiNumFramesPerDir;
    if (body == config.bodies.end() || clipConfig == config.clips.end() || !framesPerDirection ||
        (clipConfig->second.surface && *clipConfig->second.surface != surface))
        return false;
    const auto* model = config.Load(body->second);
    const auto* rig = config.rigPath.empty() ? model : config.Load(config.rigPath);
    const auto* animations = config.Load(clipConfig->second.path);
    if (!model || !model->nodes_count || !rig || !rig->nodes_count || !animations)
        return false;
    const cgltf_animation* animation = nullptr;
    if (clipConfig->second.name == "*")
    {
        if (animations->animations_count == 1)
            animation = &animations->animations[0];
    }
    else
    {
        for (size_t i = 0; i < animations->animations_count; ++i)
            if (animations->animations[i].name &&
                clipConfig->second.name == animations->animations[i].name)
            {
                animation = &animations->animations[i];
                break;
            }
    }
    if (!animation)
        return false;

    std::vector<const Gear*> equipment;
    const auto& inventory = soldier.inv.get();
    for (const auto& gear : config.equipment)
        if (gear.slot < inventory.size() && inventory[gear.slot].usItem == gear.item)
            equipment.push_back(&gear);

    static Image image;
    static const cgltf_data* previousModel = nullptr;
    static const cgltf_animation* previousAnimation = nullptr;
    static unsigned previousDirection = 0;
    static float previousTime = 0;
    static std::vector<const Gear*> previousEquipment;
    static BodyColors previousBodyColors;
    static const PaletteReplacementType* previousPantsPalette = nullptr;
    const auto* pantsPalette = FindPaletteReplacement(soldier.PantsPal);
    const BodyColors bodyColors = {
        PaletteMidtone(pantsPalette), PaletteMidtone(FindPaletteReplacement(soldier.VestPal)),
        PaletteMidtone(FindPaletteReplacement(soldier.SkinPal)), PaletteMidtone(FindPaletteReplacement(soldier.HeadPal))
    };
    const unsigned poseFrame = frame % framesPerDirection;
    const unsigned direction = soldier.ubDirection;
    const float time = clipConfig->second.startTime + poseFrame / clipConfig->second.samplesPerSecond;
    if (previousModel != model || previousAnimation != animation ||
        previousTime != time || previousDirection != direction ||
        previousEquipment != equipment || previousBodyColors != bodyColors || previousPantsPalette != pantsPalette)
    {
        previousModel = nullptr;
        std::vector<cgltf_node> pose;
        image.pixels.fill(Pixel{});
        image.left = image.top = imageSize;
        image.right = image.bottom = 0;
        std::optional<PaletteRamp> pantsRamp;
        if (pantsPalette)
            pantsRamp = MakePaletteRamp(*pantsPalette);
        if (!MakePose(*rig, *animation, time, pose) ||
            !DrawMesh(image, *model, rig == model ? pose.data() : model->nodes, pose, nullptr,
                      config, direction, &bodyColors, pantsRamp ? &*pantsRamp : nullptr))
            return false;
        for (const auto* gear : equipment)
        {
            const auto* asset = config.Load(gear->path);
            const auto* socket = gear->socket == "-" ? nullptr : FindNode(pose, gear->socket.c_str());
            if (!asset || (gear->socket != "-" && !socket) ||
                !DrawMesh(image, *asset, asset->nodes, pose, socket, config, direction))
                return false;
        }
        if (image.left >= image.right)
            return false;
        if (config.outlineWidth > 0 && config.outlineStrength > 0)
        {
            const int wholePixels = static_cast<int>(config.outlineWidth);
            const float fringe = config.outlineWidth - wholePixels;
            static const auto fullRamp = MakeOutlineRamp(config.outlineStrength);
            static const auto fringeRamp = MakeOutlineRamp(config.outlineStrength * fringe);
            ApplyOutline(image, wholePixels, fullRamp, fringeRamp, fringe > 0);
        }
        previousModel = model;
        previousAnimation = animation;
        previousDirection = direction;
        previousTime = time;
        previousEquipment = std::move(equipment);
        previousBodyColors = bodyColors;
        previousPantsPalette = pantsPalette;
    }
    x -= imageOrigin;
    y -= imageOrigin;
    bounds = {(std::max)(x + image.left, static_cast<int>(clip.iLeft)),
              (std::max)(y + image.top, static_cast<int>(clip.iTop)),
              (std::min)(x + image.right, static_cast<int>(clip.iRight)),
              (std::min)(y + image.bottom, static_cast<int>(clip.iBottom))};
    if (measureOnly)
        return true;
    const auto stride = pitch / sizeof(UINT16);
    for (int py = bounds.iTop; py < bounds.iBottom; ++py)
        for (int px = bounds.iLeft; px < bounds.iRight; ++px)
        {
            const auto& pixel = image.pixels[(py - y) * imageSize + px - x];
            if (!std::isfinite(pixel.depth))
                continue;
            const auto offset = py * stride + px;
            if (testZ && depth[offset] > z)
            {
                if (obscured && ((px + py) & 1) == 0)
                    color[offset] = pixel.color;
                continue;
            }
            color[offset] = pixel.color;
            if (testZ && writeZ)
                depth[offset] = z;
        }
    return true;
}
