#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <DirectXMath.h>
#include <expat.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <limits>
#include <list>
#include <memory>
#include <optional>
#include <sstream>
#include <unordered_map>
#include <vector>
// JA2 uses C-style DirectDraw interfaces. WIC and WRL below use C++ interfaces.
#pragma push_macro("CINTERFACE")
#undef CINTERFACE
#include <wincodec.h>
#include <wrl/client.h>
#pragma pop_macro("CINTERFACE")

#include "GltfSoldier.h"
#include "Animation Control.h"
#include "Animation Data.h"
#include "FileMan.h"
#include "LogicalBodyTypes/BodyTypeDB.h"
#include "LogicalBodyTypes/EnumeratorDB.h"
#include "Soldier Control.h"
#include "himage.h"
#include "shading.h"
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

using Texel = std::array<UINT8, 4>;

struct Texture
{
    UINT width = 0;
    UINT height = 0;
    std::vector<Texel> pixels;

    const Texel& Sample(float u, float v, const cgltf_sampler* sampler) const
    {
        const auto coordinate = [](float uv, UINT length, cgltf_wrap_mode wrap) {
            if (wrap == cgltf_wrap_mode_mirrored_repeat)
            {
                uv = std::fmod(uv, 2.f);
                if (uv < 0.f)
                    uv += 2.f;
                if (uv > 1.f)
                    uv = 2.f - uv;
            }
            else if (wrap == cgltf_wrap_mode_clamp_to_edge)
                uv = std::clamp(uv, 0.f, 1.f);
            else
                uv -= std::floor(uv);
            return (std::min)(static_cast<UINT>(uv * length), length - 1);
        };
        const UINT x = coordinate(u, width, sampler ? sampler->wrap_s : cgltf_wrap_mode_repeat);
        const UINT y = coordinate(v, height, sampler ? sampler->wrap_t : cgltf_wrap_mode_repeat);
        return pixels[y * width + x];
    }
};

Texture DecodeTexture(const cgltf_image& image)
{
    if (!image.buffer_view || !image.buffer_view->size)
        return {};
    const auto* encoded = cgltf_buffer_view_data(image.buffer_view);
    if (!encoded)
        return {};

    struct ComInitialization
    {
        HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        ~ComInitialization() { if (SUCCEEDED(result)) CoUninitialize(); }
    } com;
    if (FAILED(com.result) && com.result != RPC_E_CHANGED_MODE)
        return {};

    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> rgba;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.GetAddressOf()))) ||
        FAILED(factory->CreateStream(stream.GetAddressOf())) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(encoded), static_cast<DWORD>(image.buffer_view->size))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                                decoder.GetAddressOf())))
        return {};

    GUID format{};
    Texture texture;
    if (FAILED(decoder->GetContainerFormat(&format)) ||
        (format != GUID_ContainerFormatPng && format != GUID_ContainerFormatJpeg) ||
        FAILED(decoder->GetFrame(0, frame.GetAddressOf())) ||
        FAILED(frame->GetSize(&texture.width, &texture.height)) ||
        !texture.width || !texture.height || texture.width > 4096 || texture.height > 4096 ||
        FAILED(factory->CreateFormatConverter(rgba.GetAddressOf())) ||
        FAILED(rgba->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                nullptr, 0, WICBitmapPaletteTypeCustom)))
        return {};

    texture.pixels.resize(texture.width * texture.height);
    if (FAILED(rgba->CopyPixels(nullptr, texture.width * sizeof(Texel),
                                static_cast<UINT>(texture.pixels.size() * sizeof(Texel)),
                                reinterpret_cast<BYTE*>(texture.pixels.data()))))
        return {};
    return texture;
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
    std::optional<float> startTime;
    std::optional<UINT16> surface;
};

using ClipMap = std::unordered_map<UINT32, Clip>;

UINT32 ClipKey(unsigned state, std::optional<UINT16> surface)
{
    return (state << 16) | (surface ? static_cast<UINT32>(*surface) + 1 : 0);
}

const char* XmlAttribute(const XML_Char** attributes, const char* key)
{
    for (auto entry = attributes; *entry; entry += 2)
        if (std::strcmp(entry[0], key) == 0)
            return entry[1];
    return "";
}

template<class Mapping>
bool ReadMappingXml(const char* path, Mapping& mapping)
{
    const auto bytes = ReadFile(path);
    if (bytes.empty())
        return false;
    const auto parser = XML_ParserCreate(nullptr);
    if (!parser)
        return false;
    XML_SetUserData(parser, &mapping);
    XML_SetElementHandler(parser, Mapping::Start, Mapping::End);
    const auto parsed = XML_Parse(parser, reinterpret_cast<const char*>(bytes.data()),
                                  static_cast<int>(bytes.size()), XML_TRUE);
    XML_ParserFree(parser);
    return parsed == XML_STATUS_OK && mapping.validRoot;
}

struct AnimationXml
{
    ClipMap clips;
    unsigned depth = 0;
    bool validRoot = false;

    static void XMLCALL Start(void* data, const XML_Char* name, const XML_Char** attributes)
    {
        auto& table = *static_cast<AnimationXml*>(data);
        ++table.depth;
        if (table.depth == 1)
            table.validRoot = std::strcmp(name, "CharacterAnimations") == 0;
        if (!table.validRoot || table.depth != 2 || std::strcmp(name, "Animation") != 0)
            return;

        const auto attribute = [attributes](const char* key) {
            return XmlAttribute(attributes, key);
        };
        auto& enums = LogicalBodyTypes::EnumeratorDB::Instance();
        int state = 0;
        if (!enums.GetEnumeratorByStr("AnimationStates", attribute("state"), state) ||
            state < 0 || state >= NUMANIMATIONSTATES)
            return;

        Clip clip;
        clip.path = attribute("file");
        clip.name = attribute("clip");
        if (clip.name.empty())
            clip.name = "*";
        const char* surfaceName = attribute("surface");
        if (*surfaceName)
        {
            int surface = 0;
            if (!enums.GetEnumeratorByStr("AnimationSurfaces", surfaceName, surface) ||
                surface < 0 || surface >= NUMANIMATIONSURFACETYPES)
                return;
            clip.surface = static_cast<UINT16>(surface);
        }
        const auto readNumber = [](const char* value, float& result) {
            std::istringstream input(value);
            return (input >> result) && std::isfinite(result) && (input >> std::ws).eof();
        };
        if (clip.path.empty() || !readNumber(attribute("fps"), clip.samplesPerSecond) ||
            clip.samplesPerSecond <= 0)
            return;
        if (const char* start = attribute("start"); *start)
        {
            float time;
            if (!readNumber(start, time) || time < 0)
                return;
            clip.startTime = time;
        }

        table.clips[ClipKey(state, clip.surface)] = std::move(clip);
    }

    static void XMLCALL End(void* data, const XML_Char*)
    {
        --static_cast<AnimationXml*>(data)->depth;
    }
};

void LoadAnimationMappings(ClipMap& clips)
{
    // Construction registers enum names even when Logical Body Types aren't enabled.
    LogicalBodyTypes::BodyTypeDB::Instance();
    AnimationXml table;
    if (ReadMappingXml("TableData\\CharacterAnimations.xml", table))
        for (auto& entry : table.clips)
            clips[entry.first] = std::move(entry.second);
}

struct Gear
{
    unsigned slot;
    unsigned item;
    std::string path;
    std::string socket;
};

struct MeshXml
{
    std::unordered_map<std::string, std::string> meshes;
    std::unordered_map<unsigned, std::string> bodies;
    std::vector<Gear> gear;
    unsigned depth = 0;
    bool validRoot = false;

    static void XMLCALL Start(void* data, const XML_Char* name, const XML_Char** attributes)
    {
        auto& table = *static_cast<MeshXml*>(data);
        ++table.depth;
        if (table.depth == 1)
            table.validRoot = std::strcmp(name, "CharacterMeshes") == 0;
        if (!table.validRoot || table.depth != 2)
            return;
        const auto attribute = [attributes](const char* key) { return XmlAttribute(attributes, key); };
        if (std::strcmp(name, "Mesh") == 0)
        {
            const char* id = attribute("id");
            const char* file = attribute("file");
            if (*id && *file)
                table.meshes[id] = file;
        }
        else if (std::strcmp(name, "Body") == 0)
        {
            constexpr std::array<const char*, 4> names{"REGMALE", "BIGMALE", "STOCKYMALE", "REGFEMALE"};
            static_assert(REGMALE == 0 && BIGMALE == 1 && STOCKYMALE == 2 && REGFEMALE == 3);
            const auto body = std::find_if(names.begin(), names.end(), [type = attribute("type")](const char* value) {
                return std::strcmp(type, value) == 0;
            });
            const char* mesh = attribute("mesh");
            if (body != names.end() && *mesh)
                table.bodies[static_cast<unsigned>(body - names.begin())] = mesh;
        }
        else if (std::strcmp(name, "Gear") == 0)
        {
            Gear entry{};
            std::istringstream slot(attribute("slot")), item(attribute("item"));
            entry.path = attribute("mesh");
            entry.socket = attribute("socket");
            if ((slot >> entry.slot) && (slot >> std::ws).eof() &&
                (item >> entry.item) && (item >> std::ws).eof() &&
                entry.item && entry.item <= (std::numeric_limits<UINT16>::max)() &&
                !entry.path.empty() && !entry.socket.empty())
                table.gear.push_back(std::move(entry));
        }
    }

    static void XMLCALL End(void* data, const XML_Char*)
    {
        --static_cast<MeshXml*>(data)->depth;
    }
};

void LoadMeshMappings(std::unordered_map<unsigned, std::string>& bodies, std::vector<Gear>& equipment)
{
    MeshXml table;
    if (!ReadMappingXml("TableData\\CharacterMeshes.xml", table))
        return;

    for (const auto& entry : table.bodies)
        if (const auto mesh = table.meshes.find(entry.second); mesh != table.meshes.end())
            bodies[entry.first] = mesh->second;

    for (auto& entry : table.gear)
        if (const auto mesh = table.meshes.find(entry.path); mesh != table.meshes.end())
        {
            entry.path = mesh->second;
            const auto old = std::find_if(equipment.begin(), equipment.end(), [&entry](const Gear& other) {
                return other.item == entry.item && other.slot == entry.slot;
            });
            if (old == equipment.end())
                equipment.push_back(std::move(entry));
            else
                *old = std::move(entry);
        }
}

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
            else if (kind == "render_all_directions")
            {
                int enabled;
                if (row >> enabled && (enabled == 0 || enabled == 1))
                    renderAllDirections = enabled != 0;
            }
            else if (kind == "sprite_cache_mb")
            {
                int megabytes;
                if (row >> megabytes && megabytes >= 0 && megabytes <= 256)
                    spriteCacheBytes = static_cast<size_t>(megabytes) * 1024 * 1024;
            }
            else if (kind == "pixel_size")
            {
                int size;
                if (row >> size && size >= 1 && size <= imageSize)
                    pixelSize = size;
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
            else if (kind == "ground_shadow")
            {
                float darkness, opacity;
                if (row >> darkness >> opacity && std::isfinite(darkness) && std::isfinite(opacity))
                {
                    shadowDarkness = std::clamp(darkness, 0.f, 2.f);
                    shadowOpacity = std::clamp(opacity, 0.f, 1.f);
                }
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
                    clips[ClipKey(state, clip.surface)] = std::move(clip);
                }
            }
            else if (kind == "gear")
            {
                Gear gear{};
                if (row >> gear.slot >> gear.item >> std::quoted(gear.path, '"', '|') >>
                    std::quoted(gear.socket) && gear.item && !gear.path.empty())
                    equipment.push_back(std::move(gear));
            }
        }
        LoadAnimationMappings(clips);
        LoadMeshMappings(bodies, equipment);
    }

    const Clip* FindClip(unsigned state, UINT16 surface) const
    {
        auto clip = clips.find(ClipKey(state, surface));
        if (clip == clips.end())
            clip = clips.find(ClipKey(state, std::nullopt));
        return clip == clips.end() ? nullptr : &clip->second;
    }

    const cgltf_data* Load(const std::string& path)
    {
        auto found = assets.find(path);
        if (found == assets.end())
            found = assets.emplace(path, std::make_unique<Asset>(path)).first;
        return found->second->data.get();
    }

    const Texture* LoadTexture(const cgltf_image* image)
    {
        if (!image)
            return nullptr;
        auto found = textures.find(image);
        if (found == textures.end())
            found = textures.emplace(image, DecodeTexture(*image)).first;
        return found->second.pixels.empty() ? nullptr : &found->second;
    }

    float FirstKey(const cgltf_animation& animation)
    {
        const auto cached = firstKeys.find(&animation);
        if (cached != firstKeys.end())
            return cached->second;

        float earliest = std::numeric_limits<float>::infinity();
        for (size_t i = 0; i < animation.channels_count; ++i)
        {
            const auto* sampler = animation.channels[i].sampler;
            float time = 0.f;
            if (sampler && sampler->input && sampler->input->count &&
                cgltf_accessor_read_float(sampler->input, 0, &time, 1) && std::isfinite(time))
                earliest = (std::min)(earliest, time);
        }
        const float start = std::isfinite(earliest) ? earliest : 0.f;
        firstKeys.emplace(&animation, start);
        return start;
    }

    float scale = 40;
    float yaw = XM_PIDIV4;
    float elevation = std::atan(0.5f);
    float directionStep = XM_PIDIV4;
    float offsetX = 0;
    float offsetY = 0;
    int pixelSize = 1;
    bool renderAllDirections = true;
    size_t spriteCacheBytes = 32 * 1024 * 1024;
    float outlineWidth = 1.f;
    float outlineStrength = 0;
    LightingTone lightingTone;
    float skinBrightness = 1.f;
    float shadowDarkness = 0.f;
    float shadowOpacity = 0.f;
    std::vector<DirectionalLight> lights;
    std::unordered_map<std::string, UINT32> materialColors;
    std::unordered_map<unsigned, std::string> bodies;
    ClipMap clips;
    std::vector<Gear> equipment;
    std::unordered_map<std::string, std::unique_ptr<Asset>> assets;
    std::unordered_map<const cgltf_animation*, float> firstKeys;
    std::unordered_map<const cgltf_image*, Texture> textures;
};

const cgltf_accessor* Attribute(const cgltf_primitive& primitive, cgltf_attribute_type type, int set = 0)
{
    for (size_t i = 0; i < primitive.attributes_count; ++i)
        if (primitive.attributes[i].type == type && primitive.attributes[i].index == set)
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

void Pixelate(Image& image, int size)
{
    // Use the soldier origin, so the grid stays fixed even when pose bounds change.
    const auto blockStart = [size](int coordinate) {
        const int offset = (coordinate - imageOrigin) % size;
        return coordinate - (offset < 0 ? offset + size : offset);
    };
    const int firstX = blockStart(image.left);
    const int firstY = blockStart(image.top);
    const int lastX = image.right;
    const int lastY = image.bottom;
    const auto sample = [&image, size](int x, int y) {
        const int px = std::clamp(x + size / 2, 0, imageSize - 1);
        const int py = std::clamp(y + size / 2, 0, imageSize - 1);
        return image.pixels[py * imageSize + px];
    };

    // Keep a visible pose if every sample misses a very small silhouette.
    bool hasSample = false;
    for (int y = firstY; y < lastY && !hasSample; y += size)
        for (int x = firstX; x < lastX && !hasSample; x += size)
            hasSample = std::isfinite(sample(x, y).depth);
    if (!hasSample)
        return;

    image.left = image.top = imageSize;
    image.right = image.bottom = 0;
    for (int y = firstY; y < lastY; y += size)
        for (int x = firstX; x < lastX; x += size)
        {
            const auto pixel = sample(x, y);
            const int left = (std::max)(0, x);
            const int top = (std::max)(0, y);
            const int right = (std::min)(imageSize, x + size);
            const int bottom = (std::min)(imageSize, y + size);
            for (int row = top; row < bottom; ++row)
                std::fill_n(image.pixels.begin() + row * imageSize + left, right - left, pixel);
            if (std::isfinite(pixel.depth))
            {
                image.left = (std::min)(image.left, left);
                image.top = (std::min)(image.top, top);
                image.right = (std::max)(image.right, right);
                image.bottom = (std::max)(image.bottom, bottom);
            }
        }
}

struct ShadowMask
{
    std::array<UINT8, imageSize * imageSize> pixels{};
    int left = imageSize, top = imageSize, right = 0, bottom = 0;

    void Clear()
    {
        for (int y = top; y < bottom; ++y)
            std::fill_n(pixels.begin() + y * imageSize + left, right - left, 0);
        left = top = imageSize;
        right = bottom = 0;
    }
};

using Rgb = std::array<float, 3>;
using BodyColors = std::array<std::optional<UINT16>, 4>;
using PaletteRamp = std::array<UINT16, 256>;

// Assets and gear definitions live for the lifetime of the renderer.
// Screen position, terrain, occlusion and roof level are applied at blit time.
struct SpriteKey
{
    const cgltf_data* model;
    const cgltf_animation* animation;
    unsigned direction;
    float time;
    BodyColors colors;
    const PaletteReplacementType* pants;
    std::vector<const Gear*> equipment;

    bool operator==(const SpriteKey& other) const
    {
        return direction == other.direction && SamePose(other);
    }

    bool SamePose(const SpriteKey& other) const
    {
        return model == other.model && animation == other.animation &&
               time == other.time && colors == other.colors && pants == other.pants && equipment == other.equipment;
    }
};

struct SpriteHash
{
    size_t operator()(const SpriteKey& key) const
    {
        size_t hash = 0;
        const auto mix = [&hash](auto value) {
            hash ^= std::hash<decltype(value)>{}(value) + 0x9e3779b9u + (hash << 6) + (hash >> 2);
        };
        mix(key.model);
        mix(key.animation);
        mix(key.direction);
        mix(key.time);
        for (const auto& color : key.colors)
            mix(color);
        mix(key.pants);
        for (const auto* gear : key.equipment)
            mix(gear);
        return hash;
    }
};

template<typename T>
struct CroppedLayer
{
    int left, top, right, bottom;
    std::vector<T> pixels;

    template<typename Source, typename Convert>
    CroppedLayer(const Source& source, Convert convert)
        : left(source.left), top(source.top), right(source.right), bottom(source.bottom)
    {
        if (left >= right || top >= bottom)
            return;
        pixels.reserve((right - left) * (bottom - top));
        for (int y = top; y < bottom; ++y)
            for (int x = left; x < right; ++x)
                pixels.push_back(convert(source.pixels[y * imageSize + x]));
    }

    T At(int x, int y) const
    {
        return pixels[(y - top) * (right - left) + x - left];
    }
};

struct RenderedSprite
{
    // All 65536 packed colors are valid, including black. Keep coverage separately from RGB.
    static constexpr UINT32 transparent = 0x10000;
    CroppedLayer<UINT32> body;
    CroppedLayer<UINT8> shadow;

    RenderedSprite(const Image& image, const ShadowMask& mask)
        : body(image, [](const Pixel& p) { return std::isfinite(p.depth) ? p.color : transparent; }),
          shadow(mask, [](UINT8 value) { return value; }) {}

    size_t Bytes() const
    {
        return body.pixels.capacity() * sizeof(UINT32) + shadow.pixels.capacity();
    }
};

class SpriteCache
{
    using Recency = std::list<const SpriteKey*>;
    struct Entry
    {
        RenderedSprite sprite;
        Recency::iterator position;
        size_t bytes;
    };
    // unordered_map keeps key addresses stable across rehashes.
    std::unordered_map<SpriteKey, Entry, SpriteHash> entries;
    Recency recency;
    size_t used = 0;
    const size_t budget;
    std::optional<RenderedSprite> uncached;

public:
    explicit SpriteCache(size_t bytes) : budget(bytes) {}

    const RenderedSprite* Find(const SpriteKey& key)
    {
        const auto found = entries.find(key);
        if (found == entries.end())
            return nullptr;
        recency.splice(recency.begin(), recency, found->second.position);
        return &found->second.sprite;
    }

    bool Contains(const SpriteKey& key) const
    {
        return entries.find(key) != entries.end();
    }

    const RenderedSprite* Store(SpriteKey key, RenderedSprite sprite, bool speculative = false)
    {
        // Charge for both containers' nodes and an allowance for hash buckets.
        const size_t bytes = sizeof(SpriteKey) + sizeof(Entry) + 12 * sizeof(void*) +
                             key.equipment.capacity() * sizeof(const Gear*) + sprite.Bytes();
        // Speculative views never evict a demanded sprite.
        if (speculative && used + bytes > budget)
            return nullptr;
        if (bytes > budget)
            return &uncached.emplace(std::move(sprite));

        while (used + bytes > budget)
        {
            const auto oldest = entries.find(*recency.back());
            used -= oldest->second.bytes;
            recency.pop_back();
            entries.erase(oldest);
        }
        auto inserted = entries.emplace(std::move(key), Entry{std::move(sprite), recency.end(), bytes}).first;
        const auto position = speculative ? recency.end() : recency.begin();
        inserted->second.position = recency.insert(position, &inserted->first);
        used += bytes;
        return &inserted->second.sprite;
    }
};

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

template<class Visit>
void VisitTrianglePixels(const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, Visit visit)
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
            if (wa >= 0 && wb >= 0 && wc >= 0)
                visit(x, y, wa, wb, wc);
        }
}

struct TriangleTexture
{
    const Texture* image = nullptr;
    const cgltf_sampler* sampler = nullptr;
    XMFLOAT2 uv[3]{};
    float alphaCutoff = 0.f;
    float alpha[3]{1.f, 1.f, 1.f};

    const Texel& Sample(float a, float b, float c) const
    {
        return image->Sample(a * uv[0].x + b * uv[1].x + c * uv[2].x,
                             a * uv[0].y + b * uv[1].y + c * uv[2].y, sampler);
    }

    bool Covers(const Texel& texel, float a, float b, float c) const
    {
        return texel[3] / 255.f * (a * alpha[0] + b * alpha[1] + c * alpha[2]) >= alphaCutoff;
    }
};

float TextureChannel(UINT8 value, float multiplier)
{
    static const auto linear = [] {
        std::array<float, 256> values{};
        for (size_t i = 0; i < values.size(); ++i)
        {
            const float srgb = i / 255.f;
            values[i] = srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
        }
        return values;
    }();
    return DisplayColor(linear[value] * multiplier);
}

void RasterTriangle(Image& image, const XMFLOAT3& a, const XMFLOAT3& b,
                    const XMFLOAT3& c, UINT16 color, const Rgb* colors, const PaletteRamp* paletteRamp,
                    const TriangleTexture* texture)
{
    VisitTrianglePixels(a, b, c, [&](int x, int y, float wa, float wb, float wc) {
            const float z = a.z * wa + b.z * wb + c.z * wc;
            auto& pixel = image.pixels[y * imageSize + x];
            if (z <= pixel.depth)
                return;
            UINT16 shaded = color;
            if (colors)
            {
                Rgb interpolated{};
                for (size_t component = 0; component < interpolated.size(); ++component)
                    interpolated[component] = wa * colors[0][component] + wb * colors[1][component] +
                                              wc * colors[2][component];
                if (texture)
                {
                    const auto& texel = texture->Sample(wa, wb, wc);
                    if (!texture->Covers(texel, wa, wb, wc))
                        return;
                    for (size_t i = 0; i < interpolated.size(); ++i)
                        interpolated[i] = TextureChannel(texel[i], interpolated[i]);
                }
                shaded = paletteRamp ? (*paletteRamp)[Brightness(interpolated)] : PackColor(interpolated);
            }
            pixel = {z, shaded};
            image.left = (std::min)(image.left, x);
            image.top = (std::min)(image.top, y);
            image.right = (std::max)(image.right, x + 1);
            image.bottom = (std::max)(image.bottom, y + 1);
    });
}

void RasterShadow(ShadowMask& shadow, const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c,
                  const TriangleTexture* texture)
{
    VisitTrianglePixels(a, b, c, [&](int x, int y, float wa, float wb, float wc) {
        if (texture && texture->alphaCutoff > 0.f && !texture->Covers(texture->Sample(wa, wb, wc), wa, wb, wc))
            return;
        shadow.pixels[y * imageSize + x] = 1;
        shadow.left = (std::min)(shadow.left, x);
        shadow.top = (std::min)(shadow.top, y);
        shadow.right = (std::max)(shadow.right, x + 1);
        shadow.bottom = (std::max)(shadow.bottom, y + 1);
    });
}

UINT16 BlendShadowColor(UINT16 base, UINT16 shade, float amount)
{
    if (amount <= 0.f)
        return base;
    if (amount >= 1.f)
        return shade;
    const auto from = GetRGBColor(base);
    const auto to = GetRGBColor(shade);
    const auto mix = [amount](int a, int b) {
        return static_cast<int>(std::lround(a + (b - a) * amount));
    };
    return Get16BPPColor(FROMRGB(mix(SGPGetRValue(from), SGPGetRValue(to)),
                                mix(SGPGetGValue(from), SGPGetGValue(to)),
                                mix(SGPGetBValue(from), SGPGetBValue(to))));
}

UINT16 GroundShadowColor(UINT16 base, float darkness, float opacity)
{
    const UINT16 stock = ShadeTable[base];
    const UINT16 target = darkness <= 1.f
        ? BlendShadowColor(base, stock, darkness)
        : BlendShadowColor(stock, ShadeTable[stock], darkness - 1.f);
    return BlendShadowColor(base, target, opacity);
}

// Keep model-space geometry only while other views of this frame are pending.
struct PosedPart
{
    std::vector<XMFLOAT3> positions, normals;
    std::vector<XMFLOAT2> uvs;
    std::vector<float> alphas;
    std::vector<Rgb> colors;
    std::vector<size_t> indices;
    const Texture* texture = nullptr;
    const cgltf_sampler* sampler = nullptr;
    float alphaCutoff = 0;
    float skinBrightness = 1;
    UINT16 color = 0;
    bool pants = false;
};

struct PosedFrame
{
    std::vector<PosedPart> parts;
    std::optional<PaletteRamp> pantsRamp;

    size_t Bytes() const
    {
        size_t bytes = sizeof(*this) + parts.capacity() * sizeof(PosedPart);
        for (const auto& part : parts)
            bytes += (part.positions.capacity() + part.normals.capacity()) * sizeof(XMFLOAT3) +
                     part.uvs.capacity() * sizeof(XMFLOAT2) + part.alphas.capacity() * sizeof(float) +
                     part.colors.capacity() * sizeof(Rgb) + part.indices.capacity() * sizeof(size_t);
        return bytes;
    }
};

bool PrepareMesh(PosedFrame& frame, const cgltf_data& asset, const cgltf_node* meshNodes,
                 const std::vector<cgltf_node>& bodyPose, const cgltf_node* socket,
                 Config& config, const BodyColors* bodyColors = nullptr)
{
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
        const auto rigidNormal = socket && !config.lights.empty()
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
            if (!config.lights.empty())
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
            auto& part = frame.parts.emplace_back();
            auto& vertices = part.positions;
            vertices.resize(positions->count);
            const auto* normals = config.lights.empty() ? nullptr : Attribute(primitive, cgltf_attribute_type_normal);
            if (normals)
                part.normals.resize(vertices.size());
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
                XMStoreFloat3(&vertices[v], result);
                if (normals)
                    XMStoreFloat3(&part.normals[v], skinnedNormal);
            }

            const float fallback[4]{0.6f, 0.6f, 0.6f, 1.f};
            const float* tint = primitive.material && primitive.material->has_pbr_metallic_roughness
                ? primitive.material->pbr_metallic_roughness.base_color_factor : fallback;
            const auto* material = primitive.material;
            const auto* textureView = material && material->has_pbr_metallic_roughness
                ? &material->pbr_metallic_roughness.base_color_texture : nullptr;
            const auto* textureInfo = textureView ? textureView->texture : nullptr;
            const auto* uvAccessor = textureInfo ? Attribute(primitive, cgltf_attribute_type_texcoord,
                textureView->has_transform && textureView->transform.has_texcoord
                    ? textureView->transform.texcoord : textureView->texcoord) : nullptr;
            const auto* texture = uvAccessor ? config.LoadTexture(textureInfo->image) : nullptr;
            auto& uvs = part.uvs;
            auto& alphas = part.alphas;
            if (texture)
            {
                uvs.resize(vertices.size());
                alphas.resize(vertices.size(), tint[3]);
                for (size_t v = 0; v < uvs.size(); ++v)
                {
                    float uv[2]{};
                    if (!cgltf_accessor_read_float(uvAccessor, v, uv, 2))
                        return false;
                    if (textureView->has_transform)
                    {
                        const auto& transform = textureView->transform;
                        const float x = uv[0] * transform.scale[0];
                        const float y = uv[1] * transform.scale[1];
                        const float sine = std::sin(transform.rotation);
                        const float cosine = std::cos(transform.rotation);
                        uv[0] = transform.offset[0] + cosine * x - sine * y;
                        uv[1] = transform.offset[1] + sine * x + cosine * y;
                    }
                    if (!std::isfinite(uv[0]) || !std::isfinite(uv[1]))
                        return false;
                    uvs[v] = {uv[0], uv[1]};
                }
            }

            const auto configured = !texture && material && material->name ? config.materialColors.find(material->name)
                                                               : config.materialColors.end();
            const bool hasColorOverride = configured != config.materialColors.end();
            const auto bodyColor = texture ? std::nullopt : BodyMaterialColor(material, bodyColors);
            part.pants = !texture && !hasColorOverride && bodyColors && frame.pantsRamp && material && material->name &&
                _stricmp(material->name, "pants") == 0;
            const UINT16 color = hasColorOverride ? Get16BPPColor(configured->second)
                                                 : bodyColor.value_or(PackColor({tint[0], tint[1], tint[2]}));
            auto& vertexColors = part.colors;
            const auto* colors = hasColorOverride || bodyColor ? nullptr : Attribute(primitive, cgltf_attribute_type_color);
            const float skinBrightness = bodyColors && IsSkinMaterial(primitive.material) ? config.skinBrightness : 1.f;
            if (texture || colors || normals || skinBrightness != 1.f)
            {
                const auto packed = GetRGBColor(color);
                const Rgb base{SGPGetRValue(packed) / 255.f, SGPGetGValue(packed) / 255.f,
                               SGPGetBValue(packed) / 255.f};
                vertexColors.resize(vertices.size(), texture ? Rgb{tint[0], tint[1], tint[2]} : base);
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
                            const float linear = vertexColor[component] * factor;
                            vertexColors[v][component] = texture ? linear : DisplayColor(linear);
                        }
                        if (texture && colors->type == cgltf_type_vec4)
                            alphas[v] *= vertexColor[3];
                    }
                }
            }
            part.color = color;
            part.skinBrightness = skinBrightness;
            part.texture = texture;
            if (texture)
            {
                part.sampler = textureInfo->sampler;
                part.alphaCutoff = material->alpha_mode == cgltf_alpha_mode_mask ? material->alpha_cutoff : 0.f;
            }
            const size_t count = primitive.indices ? primitive.indices->count : vertices.size();
            if (count > 393216 || count % 3)
                return false;
            part.indices.resize(count);
            for (size_t t = 0; t < count; t += 3)
            {
                auto* triangle = part.indices.data() + t;
                for (size_t corner = 0; corner < 3; ++corner)
                {
                    triangle[corner] = primitive.indices ? cgltf_accessor_read_index(primitive.indices, t + corner)
                                                        : t + corner;
                    if (triangle[corner] >= vertices.size())
                        return false;
                }
            }
        }
    }
    return hasMesh;
}

bool DrawFacing(Image& image, ShadowMask* shadow, const PosedFrame& frame,
                const Config& config, unsigned direction)
{
    const auto rotation = XMMatrixRotationY(config.yaw + direction * config.directionStep) *
                          XMMatrixRotationX(config.elevation);
    // The Photobooth angles are given in the rear-view reference orientation.
    const auto lightView = XMMatrixRotationY(config.yaw + NORTHWEST * config.directionStep) *
                           XMMatrixRotationX(config.elevation);
    std::vector<DirectionalLight> viewLights = config.lights;
    for (auto& light : viewLights)
        XMStoreFloat3(&light.towardLight, XMVector3TransformNormal(XMLoadFloat3(&light.towardLight), lightView));

    // The first directional light is the fixed Photobooth sun. Project the posed geometry onto y = 0.
    const bool projectShadow = shadow && !viewLights.empty() && config.lights.front().towardLight.y > 0.001f;
    XMFLOAT2 shadowOffset{};
    if (projectShadow)
    {
        const auto& sun = viewLights.front().towardLight;
        const float pixelsPerHeight = config.scale / config.lights.front().towardLight.y;
        shadowOffset = {-sun.x * pixelsPerHeight, sun.y * pixelsPerHeight};
    }

    for (const auto& part : frame.parts)
    {
        const auto* texture = part.texture;
        const auto* paletteRamp = part.pants ? &*frame.pantsRamp : nullptr;
        std::vector<XMFLOAT3> vertices(part.positions.size());
        std::vector<XMFLOAT3> shadowVertices(projectShadow ? vertices.size() : 0);
        auto vertexColors = part.colors;
        for (size_t v = 0; v < vertices.size(); ++v)
        {
            float illumination = 1.f;
            if (!part.normals.empty())
            {
                const auto skinnedNormal = XMLoadFloat3(&part.normals[v]);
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
                illumination = std::pow(linear, 1.f / 2.2f);
            }
            if (!vertexColors.empty())
            {
                const float brightness = part.skinBrightness * illumination;
                const float multiplier = part.texture ? std::pow(brightness, 2.2f) : brightness;
                for (auto& component : vertexColors[v])
                    component *= multiplier;
            }
            const auto result = XMLoadFloat3(&part.positions[v]);
            XMStoreFloat3(&vertices[v], XMVector3TransformNormal(result, rotation));
            vertices[v].x = imageOrigin + config.offsetX + vertices[v].x * config.scale;
            vertices[v].y = imageOrigin + config.offsetY - vertices[v].y * config.scale;
            if (!std::isfinite(vertices[v].x) || !std::isfinite(vertices[v].y) ||
                !std::isfinite(vertices[v].z))
                return false;
            if (projectShadow)
            {
                const float height = XMVectorGetY(result);
                shadowVertices[v] = {vertices[v].x + shadowOffset.x * height,
                                     vertices[v].y + shadowOffset.y * height, 0.f};
            }
        }

        for (size_t t = 0; t < part.indices.size(); t += 3)
        {
            const auto* triangle = part.indices.data() + t;
            Rgb colors[3];
            if (!vertexColors.empty())
                for (size_t corner = 0; corner < 3; ++corner)
                    colors[corner] = vertexColors[triangle[corner]];
            TriangleTexture mapped;
            if (texture)
            {
                mapped.image = texture;
                mapped.sampler = part.sampler;
                mapped.alphaCutoff = part.alphaCutoff;
                for (size_t corner = 0; corner < 3; ++corner)
                {
                    mapped.uv[corner] = part.uvs[triangle[corner]];
                    mapped.alpha[corner] = part.alphas[triangle[corner]];
                }
            }
            RasterTriangle(image, vertices[triangle[0]], vertices[triangle[1]], vertices[triangle[2]],
                           part.color, vertexColors.empty() ? nullptr : colors, paletteRamp, texture ? &mapped : nullptr);
            if (projectShadow)
                RasterShadow(*shadow, shadowVertices[triangle[0]], shadowVertices[triangle[1]],
                             shadowVertices[triangle[2]], texture ? &mapped : nullptr);
        }
    }
    return true;
}

struct PendingFrame
{
    SpriteKey key;
    PosedFrame frame;
    size_t bytes;
    unsigned next = 1;
};

bool PrepareFrame(Config& config, const SpriteKey& key, PosedFrame& frame)
{
    std::vector<cgltf_node> pose;
    if (key.pants)
        frame.pantsRamp = MakePaletteRamp(*key.pants);
    if (!MakePose(*key.model, *key.animation, key.time, pose) ||
        !PrepareMesh(frame, *key.model, pose.data(), pose, nullptr, config, &key.colors))
        return false;
    for (const auto* gear : key.equipment)
    {
        const auto* asset = config.Load(gear->path);
        const auto* socket = gear->socket == "-" ? nullptr : FindNode(pose, gear->socket.c_str());
        if (!asset || (gear->socket != "-" && !socket) ||
            !PrepareMesh(frame, *asset, asset->nodes, pose, socket, config))
            return false;
    }
    return true;
}

class FacingRenderer
{
    Config& config;
    SpriteCache cache;
    Image image;
    ShadowMask shadow;
    std::list<PendingFrame> pending;
    size_t queuedBytes = 0;

    const RenderedSprite* Render(const SpriteKey& key, const PosedFrame& frame, bool speculative)
    {
        image.pixels.fill(Pixel{});
        shadow.Clear();
        image.left = image.top = imageSize;
        image.right = image.bottom = 0;
        const bool shadows = config.shadowDarkness > 0 && config.shadowOpacity > 0;
        if (!DrawFacing(image, shadows ? &shadow : nullptr, frame, config, key.direction) ||
            image.left >= image.right)
            return nullptr;
        if (config.pixelSize > 1)
            Pixelate(image, config.pixelSize);
        if (config.outlineWidth > 0 && config.outlineStrength > 0)
        {
            const int wholePixels = static_cast<int>(config.outlineWidth);
            const float fringe = config.outlineWidth - wholePixels;
            static const auto fullRamp = MakeOutlineRamp(config.outlineStrength);
            static const auto fringeRamp = MakeOutlineRamp(config.outlineStrength * fringe);
            ApplyOutline(image, wholePixels, fullRamp, fringeRamp, fringe > 0);
        }
        return cache.Store(key, RenderedSprite(image, shadow), speculative);
    }

public:
    explicit FacingRenderer(Config& settings) : config(settings), cache(settings.spriteCacheBytes) {}

    const RenderedSprite* Demand(SpriteKey key, bool fillDirections)
    {
        if (const auto* hit = cache.Find(key))
            return hit;
        for (const auto& job : pending)
            if (job.key.SamePose(key))
                return Render(key, job.frame, false);

        PosedFrame frame;
        if (!PrepareFrame(config, key, frame))
            return nullptr;
        const auto* result = Render(key, frame, false);
        if (result && fillDirections && config.renderAllDirections && config.spriteCacheBytes &&
            pending.size() < 16)
        {
            // Cap temporary geometry independently of the finished sprites.
            const size_t limit = (std::min)(config.spriteCacheBytes / 4, size_t{8 * 1024 * 1024});
            const size_t bytes = frame.Bytes() + sizeof(SpriteKey) + key.equipment.capacity() * sizeof(const Gear*);
            if (queuedBytes + bytes <= limit)
            {
                pending.push_back({std::move(key), std::move(frame), bytes});
                queuedBytes += bytes;
            }
        }
        return result;
    }

    void FillOneDirection()
    {
        // Nearest turns first. A view requested in the meantime is already cached.
        constexpr unsigned offsets[] = {1, 7, 2, 6, 3, 5, 4};
        while (!pending.empty())
        {
            auto& job = pending.front();
            auto key = job.key;
            key.direction = (key.direction + offsets[job.next - 1]) % 8;
            const bool missing = !cache.Contains(key);
            const bool full = missing && !Render(key, job.frame, true);
            if (full || ++job.next == 8)
            {
                queuedBytes -= job.bytes;
                pending.pop_front();
            }
            if (missing)
                return;
        }
    }
};

// The tactical loop runs all rendering on the same thread. Avoid reading config
// before the first soldier draw has initialized the VFS-backed assets.
FacingRenderer* activeRenderer = nullptr;
}

void FillGltfSoldierDirection()
{
    if (activeRenderer)
        activeRenderer->FillOneDirection();
}

bool DrawGltfSoldier(const SOLDIERTYPE& soldier, UINT16 surface, UINT16 frame,
                     int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth,
                     UINT32 pitch, UINT16 z, bool testZ, bool writeZ, bool obscured,
                     bool measureOnly, SGPRect& bounds)
{
    static Config config;
    const auto body = config.bodies.find(soldier.ubBodyType);
    const auto* clipConfig = config.FindClip(soldier.usAnimState, surface);
    const auto framesPerDirection = gAnimSurfaceDatabase[surface].uiNumFramesPerDir;
    if (body == config.bodies.end() || !clipConfig || !framesPerDirection)
        return false;
    const auto* model = config.Load(body->second);
    const auto* animations = config.Load(clipConfig->path);
    if (!model || !model->nodes_count || !animations)
        return false;
    const cgltf_animation* animation = nullptr;
    if (clipConfig->name == "*")
    {
        if (animations->animations_count == 1)
            animation = &animations->animations[0];
    }
    else
    {
        for (size_t i = 0; i < animations->animations_count; ++i)
            if (animations->animations[i].name &&
                clipConfig->name == animations->animations[i].name)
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

    static FacingRenderer renderer(config);
    activeRenderer = &renderer;
    const bool shadowsEnabled = config.shadowDarkness > 0 && config.shadowOpacity > 0;
    const auto* pantsPalette = FindPaletteReplacement(soldier.PantsPal);
    const BodyColors bodyColors = {
        PaletteMidtone(pantsPalette), PaletteMidtone(FindPaletteReplacement(soldier.VestPal)),
        PaletteMidtone(FindPaletteReplacement(soldier.SkinPal)), PaletteMidtone(FindPaletteReplacement(soldier.HeadPal))
    };
    const unsigned poseFrame = frame % framesPerDirection;
    const unsigned direction = soldier.ubDirection;
    const float start = clipConfig->startTime ? *clipConfig->startTime : config.FirstKey(*animation);
    const float time = start + poseFrame / clipConfig->samplesPerSecond;
    SpriteKey key{model, animation, direction, time, bodyColors, pantsPalette, std::move(equipment)};
    const auto* sprite = renderer.Demand(std::move(key), gAnimSurfaceDatabase[surface].uiNumDirections == 8);
    if (!sprite)
        return false;
    const auto& bodyLayer = sprite->body;
    const auto& shadowLayer = sprite->shadow;
    x -= imageOrigin;
    y -= imageOrigin;
    bounds = {(std::max)(x + bodyLayer.left, static_cast<int>(clip.iLeft)),
              (std::max)(y + bodyLayer.top, static_cast<int>(clip.iTop)),
              (std::min)(x + bodyLayer.right, static_cast<int>(clip.iRight)),
              (std::min)(y + bodyLayer.bottom, static_cast<int>(clip.iBottom))};
    const SGPRect bodyBounds = bounds;
    const bool drawGroundShadow = shadowsEnabled && soldier.pathing.bLevel == 0 && shadowLayer.left < shadowLayer.right;
    SGPRect shadowBounds{};
    if (drawGroundShadow)
    {
        shadowBounds = {(std::max)(x + shadowLayer.left, static_cast<int>(clip.iLeft)),
                        (std::max)(y + shadowLayer.top, static_cast<int>(clip.iTop)),
                        (std::min)(x + shadowLayer.right, static_cast<int>(clip.iRight)),
                        (std::min)(y + shadowLayer.bottom, static_cast<int>(clip.iBottom))};
        if (shadowBounds.iLeft < shadowBounds.iRight && shadowBounds.iTop < shadowBounds.iBottom)
        {
            bounds = {(std::min)(bounds.iLeft, shadowBounds.iLeft), (std::min)(bounds.iTop, shadowBounds.iTop),
                      (std::max)(bounds.iRight, shadowBounds.iRight), (std::max)(bounds.iBottom, shadowBounds.iBottom)};
        }
    }
    if (measureOnly)
        return true;

    const auto stride = pitch / sizeof(UINT16);
    if (drawGroundShadow)
    {
        for (int py = shadowBounds.iTop; py < shadowBounds.iBottom; ++py)
            for (int px = shadowBounds.iLeft; px < shadowBounds.iRight; ++px)
            {
                const auto offset = py * stride + px;
                if (shadowLayer.At(px - x, py - y) && (!testZ || depth[offset] < z))
                    color[offset] = GroundShadowColor(color[offset], config.shadowDarkness, config.shadowOpacity);
            }
    }
    for (int py = bodyBounds.iTop; py < bodyBounds.iBottom; ++py)
        for (int px = bodyBounds.iLeft; px < bodyBounds.iRight; ++px)
        {
            const auto pixel = bodyLayer.At(px - x, py - y);
            if (pixel == RenderedSprite::transparent)
                continue;
            const auto offset = py * stride + px;
            if (testZ && depth[offset] > z)
            {
                if (obscured && ((px + py) & 1) == 0)
                    color[offset] = static_cast<UINT16>(pixel);
                continue;
            }
            color[offset] = static_cast<UINT16>(pixel);
            if (testZ && writeZ)
                depth[offset] = z;
        }
    return true;
}
