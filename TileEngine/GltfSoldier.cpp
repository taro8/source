#define CGLTF_IMPLEMENTATION
#include "cgltf.h"

#include <DirectXMath.h>
#include <expat.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <chrono>
#include <fstream>
#include <future>
#include <functional>
#include <atomic>
#include <type_traits>
#include <iomanip>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <tuple>
#include <sstream>
#include <unordered_map>
#include <vector>
// JA2 uses C-style DirectDraw interfaces. WIC and WRL below use C++ interfaces.
#pragma push_macro("CINTERFACE")
#undef CINTERFACE
#include <wincodec.h>
#include <wrl/client.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#pragma pop_macro("CINTERFACE")

#include "GltfSoldier.h"
#include "GameSettings.h"
#include "Items.h"
#include "Animated ProgressBar.h"
#include "INIReader.h"
#include "ItemVisualFamily.h"
#include "Animation Control.h"
#include "Animation Data.h"
#include "FileMan.h"
#include <vfs/Core/vfs.h>
#include "LogicalBodyTypes/BodyTypeDB.h"
#include "LogicalBodyTypes/EnumeratorDB.h"
#include "Soldier Control.h"
#include "Overhead.h"
#include "Rotting Corpses.h"
#include "Soldier Find.h"
#include "strategicmap.h"
#include "Isometric Utils.h"
#include "Weapons.h"
#include "Sys Globals.h"
#include "Timer Control.h"
#include "himage.h"
#include "shading.h"
#include "vobject.h"
#include "renderworld.h"

namespace
{
using namespace DirectX;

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

struct DecodedTexture
{
    UINT width = 0;
    UINT height = 0;
    std::vector<Texel> pixels;
    bool preserve = false, scaled = false;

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

DecodedTexture DecodeTexture(const BYTE* encoded, size_t size, UINT limit, bool preserve)
{
    if (!encoded || !size || size > maxFileSize)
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
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(encoded), static_cast<DWORD>(size))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand,
                                                decoder.GetAddressOf())))
        return {};

    GUID format{};
    DecodedTexture texture;
    if (FAILED(decoder->GetContainerFormat(&format)) ||
        (format != GUID_ContainerFormatPng && format != GUID_ContainerFormatJpeg) ||
        FAILED(decoder->GetFrame(0, frame.GetAddressOf())) ||
        FAILED(frame->GetSize(&texture.width, &texture.height)) ||
        !texture.width || !texture.height || texture.width > 4096 || texture.height > 4096 ||
        FAILED(factory->CreateFormatConverter(rgba.GetAddressOf())) ||
        FAILED(rgba->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                nullptr, 0, WICBitmapPaletteTypeCustom)))
        return {};

    texture.preserve = preserve;
    const UINT longest = (std::max)(texture.width, texture.height);
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource* source = rgba.Get();
    if (!preserve && longest > limit)
    {
        const UINT w = (std::max)(1u, (texture.width * limit + longest/2) / longest);
        const UINT h = (std::max)(1u, (texture.height * limit + longest/2) / longest);
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source, w, h, WICBitmapInterpolationModeFant)))
            return {};
        source = scaler.Get();
        texture.scaled = true;
        texture.width = w;
        texture.height = h;
    }
    texture.pixels.resize(texture.width * texture.height);
    if (FAILED(source->CopyPixels(nullptr, texture.width * sizeof(Texel),
                                static_cast<UINT>(texture.pixels.size() * sizeof(Texel)),
                                reinterpret_cast<BYTE*>(texture.pixels.data()))))
        return {};
    return texture;
}

using PixelLease = std::shared_ptr<const DecodedTexture>;
struct Texture;

// Only idle retention is bounded. An upload, a software draw or a flash
// owns a lease until its final pixel read, even if its LRU entry is evicted.
class CpuTextures
{
    using Entries = std::list<std::pair<const Texture*, PixelLease>>;
    Entries ages;
    std::unordered_map<const Texture*, Entries::iterator> index;
    mutable std::mutex guard;
    size_t bytes = 0, limit = 0;
    uint64_t hits = 0, evictions = 0, reloads = 0, failures = 0, bypasses = 0;

    void Trim()
    {
        while (bytes > limit)
        {
            const auto& oldest = ages.back();
            bytes -= oldest.second->pixels.size()*sizeof(Texel);
            index.erase(oldest.first);
            ages.pop_back();
            ++evictions;
        }
    }

public:
    void SetLimit(size_t budget)
    {
        std::lock_guard<std::mutex> lock(guard);
        limit = budget;
        Trim();
    }

    PixelLease Find(const Texture* key)
    {
        std::lock_guard<std::mutex> lock(guard);
        const auto found = index.find(key);
        if (found == index.end()) return {};
        ages.splice(ages.begin(), ages, found->second);
        ++hits;
        return ages.front().second;
    }

    void Store(const Texture* key, const PixelLease& image, bool reload)
    {
        std::lock_guard<std::mutex> lock(guard);
        if (!image) { ++failures; return; }
        if (reload) ++reloads;
        const size_t size = image->pixels.size()*sizeof(Texel);
        if (size > limit) { ++bypasses; return; }
        ages.emplace_front(key, image);
        try { index.emplace(key, ages.begin()); }
        catch (...) { ages.pop_front(); throw; }
        bytes += size;
        Trim();
    }

    void Report(std::ostream& out) const
    {
        std::unique_lock<std::mutex> lock(guard);
        const auto counts = std::make_tuple(bytes, limit, hits, evictions, reloads, failures, bypasses);
        lock.unlock();
        const auto& [used, budget, found, removed, loaded, errors, skipped] = counts;
        out << " texCpuKiB=" << used/1024 << " texCpuBudgetKiB=" << budget/1024
            << " texCpuHits=" << found << " texCpuEvictions=" << removed
            << " texCpuReloads=" << loaded << " texCpuReloadFailed=" << errors
            << " texCpuBypasses=" << skipped;
    }
};

// Stable identity for geometry and GPU cache keys. Embedded bytes belong
// to the GLB. Keep compressed external files so workers never call the VFS.
struct Texture
{
    UINT width = 0, height = 0;
    bool preserve = false, scaled = false;
    CpuTextures* cache = nullptr;
    std::vector<BYTE> external;
    std::string_view encoded;
    mutable std::mutex decoding;
    mutable std::weak_ptr<const DecodedTexture> active;

    size_t Bytes() const { return size_t(width)*height*sizeof(Texel); }

    void Initialize(CpuTextures& pool, std::vector<BYTE> bytes, std::string_view data,
                    UINT edge, bool exact)
    {
        external = std::move(bytes);
        if (!external.empty())
            data = std::string_view(reinterpret_cast<const char*>(external.data()), external.size());
        encoded = data;
        auto image = std::make_shared<DecodedTexture>(DecodeTexture(
            reinterpret_cast<const BYTE*>(data.data()), data.size(), edge, exact));
        if (image->pixels.empty()) return;
        cache = &pool;
        preserve = exact;
        scaled = image->scaled;
        pool.Store(this, image, false);
        active = image;
        width = image->width;
        height = image->height;
    }

    PixelLease Pin() const
    {
        // Serialize only competing requests for this image. WIC runs outside
        // both the LRU lock and the immediate-context lock.
        std::lock_guard<std::mutex> lock(decoding);
        if (auto hit = cache->Find(this)) return hit;
        if (auto pinned = active.lock()) return pinned;
        PixelLease image;
        try
        {
            auto decoded = std::make_shared<DecodedTexture>(DecodeTexture(
                reinterpret_cast<const BYTE*>(encoded.data()), encoded.size(),
                (std::max)(width, height), preserve));
            if (decoded->width == width && decoded->height == height && !decoded->pixels.empty())
                image = std::move(decoded);
            cache->Store(this, image, true);
        }
        catch (const std::bad_alloc&)
        {
            if (!image) cache->Store(this, {}, true);
        }
        active = image;
        return image;
    }
};

// Resolve local glTF URIs in JA2's virtual filesystem. Allow sibling folders
// inside ANIMS\Gltf, but never let an exported reference escape the asset tree.
std::string AssetPath(std::string path, const char* uri)
{
    if (!uri || !*uri)
        return {};
    std::string relative(uri);
    relative.resize(cgltf_decode_uri(relative.data()));
    if (relative.empty() || relative.find('\0') != std::string::npos ||
        relative.find_first_of(":?*\"<>|") != std::string::npos)
        return {};
    std::replace(relative.begin(), relative.end(), '/', '\\');
    std::replace(path.begin(), path.end(), '/', '\\');
    if (relative.front() == '\\')
        return {};
    path.resize(path.find_last_of('\\') + 1);
    const size_t root = _strnicmp(path.c_str(), "ANIMS\\Gltf\\", 11) == 0 ? 11 : path.size();
    std::istringstream input(relative);
    std::string part;
    while (std::getline(input, part, '\\'))
    {
        if (part.empty() || part == ".")
            continue;
        if (part == "..")
        {
            if (path.size() <= root)
                return {};
            path.resize(path.find_last_of('\\', path.size() - 2) + 1);
            continue;
        }
        if (part.back() == '.' || part.back() == ' ')
            return {};
        path += part + '\\';
    }
    if (path.size() <= root || path.size() >= MAX_PATH)
        return {};
    path.pop_back();
    return path;
}

// Resolve the winning mod layer on the game thread. Directory files can
// then use a private handle. Archive members must use JA2's shared reader.
struct AssetSource
{
    std::wstring physical;
    std::vector<BYTE> packed;

    explicit AssetSource(const std::string& path)
    {
        if (path.empty())
            return;
        auto* file = getVFS()->getFile(vfs::Path(path.c_str()));
        if (!file)
            return;
        vfs::Path real;
        if (!file->_getRealPath(real))
        {
            packed = ReadFile(path);
            return;
        }
        wchar_t full[MAX_PATH];
        const DWORD length = GetFullPathNameW(real.c_str(), MAX_PATH, full, nullptr);
        if (length && length < MAX_PATH)
            physical.assign(full, length);
    }

    std::vector<BYTE> Read()
    {
        if (physical.empty())
            return std::move(packed);
        std::ifstream input(physical.c_str(), std::ios::binary | std::ios::ate);
        const std::streamoff size = input.tellg();
        if (size <= 0 || size > maxFileSize)
            return {};
        std::vector<BYTE> bytes(static_cast<size_t>(size));
        if (!input.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size))
            return {};
        return bytes;
    }
};

struct Asset
{
    explicit Asset(std::vector<BYTE> source) : bytes(std::move(source))
    {
        cgltf_options options{};
        cgltf_data* parsed = nullptr;
        if (bytes.empty() || cgltf_parse(&options, bytes.data(), bytes.size(), &parsed) != cgltf_result_success)
            return;
        std::unique_ptr<cgltf_data, decltype(&cgltf_free)> candidate(parsed, cgltf_free);
        if (parsed->buffers_count > 1 || parsed->extensions_required_count)
            return;
        if (parsed->buffers_count && parsed->buffers[0].uri)
        {
            external = std::move(candidate);
            return;
        }
        else if (parsed->file_type != cgltf_file_type_glb ||
                 cgltf_load_buffers(&options, parsed, nullptr) != cgltf_result_success)
            return;
        if (cgltf_validate(parsed) == cgltf_result_success)
            data = std::move(candidate);
    }

    std::vector<BYTE> bytes;
    void Attach(std::vector<BYTE> source)
    {
        auto& buffer = external->buffers[0];
        binary = std::move(source);
        if (!buffer.size || binary.size() < buffer.size)
            return;
        buffer.data = binary.data();
        buffer.data_free_method = cgltf_data_free_method_none;
        if (cgltf_validate(external.get()) == cgltf_result_success)
            data = std::move(external);
    }

    std::vector<BYTE> binary;
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> external{nullptr, cgltf_free};
    std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data{nullptr, cgltf_free};
};

enum class Playback { Legacy, Normalized, Independent };

struct ParticleStyle
{
    std::optional<bool> shadows, lit, outline;
};

struct ParticleBinding
{
    ParticleStyle particleStyle;
    std::map<unsigned, ParticleStyle> particleSystems;
    std::string particleFile, particleBone;
    XMFLOAT3 particleOrigin{}, particleOffset{};
    bool particleFollow = false, particleGore = false;
    double particleDelay = 0, particleSpeed = 1;
    float particleScale = 1.f;
    bool particleLoop = false, particleSync = false;
    unsigned startFrame = 0, endFrame = 0;
    double effectFps = 0;
    std::optional<double> fitSeconds;
    bool absolute = false, hold = false, persist = false;

    bool Timed() const { return startFrame || endFrame || absolute; }
    double Start(float fps) const { return startFrame ? (startFrame-1) / double(fps) : 0; }
    bool Active(double pose, float fps) const
    {
        return pose >= Start(fps) && (!endFrame || (fitSeconds && hold) || pose < endFrame / double(fps));
    }
};

struct Clip
{
    std::vector<ParticleBinding> particles;
    std::string path;
    std::string name;
    std::string action;
    std::string flashFile;
    std::string corpseFile, corpseClip;
    bool fitRanges = false;
    unsigned corpseFrame = 0;
    ParticleBinding ground;
    float groundOpacity = 1.f;
    unsigned flashStart = 0, flashEnd = 0;
    Playback playback = Playback::Legacy;
    float samplesPerSecond = 0;
    double speed = 1.0;
    bool loop = true;
    bool syncDuration = false;
    bool perShot = false;
    std::optional<float> startTime;
    float forward = 0, right = 0;
    std::array<int, 8> shiftX{};
    std::array<int, 8> shiftY{};
    std::optional<UINT16> surface;

    void ProjectOffsets(float yaw, float directionStep, float elevation)
    {
        if (forward == 0.f && right == 0.f)
            return;
        const float tilt = std::sin(elevation);
        for (size_t d = 0; d < shiftX.size(); ++d)
        {
            const float angle = yaw + d * directionStep;
            const float sine = std::sin(angle);
            const float cosine = std::cos(angle);
            shiftX[d] = static_cast<int>(std::lround(forward * sine - right * cosine));
            shiftY[d] = static_cast<int>(std::lround((forward * cosine + right * sine) * tilt));
        }
    }
};


// v1 stores one stream inline. v2 shares the timeline across a systems array.
// Each stream references a static mesh and contiguous 3x4 affine transforms.
// The VFS-owned GLB outlives every render job using these views.
struct ParticleEffect
{
    const cgltf_data* asset = nullptr;
    const ParticleBinding* clip = nullptr;
    struct Stream
    {
        int mesh = -1, view = -1;
        const unsigned char* records = nullptr;
        std::vector<size_t> offsets{0};
        bool shadows = false, lit = true, outline = true;

        void Apply(const ParticleStyle& style)
        {
            shadows = style.shadows.value_or(shadows);
            lit = style.lit.value_or(lit);
            outline = style.outline.value_or(outline);
        }
    };
    std::vector<Stream> streams;
    std::vector<bool> occupied;
    float anchorTime = 0;
    double duration = 0, rate = 0;

    // A standard glTF weights channel drives one rigid ground mesh.
    // Keep only the weight samples. Geometry is transient until rasterized.
    const cgltf_node* morphNode = nullptr;
    std::vector<float> morphWeights;

    bool ReadMorph(const cgltf_data& data, const ParticleBinding& binding)
    {
        if (data.animations_count != 1 || data.animations->channels_count != 1) return false;
        const auto& channel = data.animations->channels[0];
        const auto* node = channel.target_node;
        const auto* sampler = channel.sampler;
        if (channel.target_path != cgltf_animation_path_type_weights || !node || !node->mesh ||
            node->skin || !node->mesh->primitives_count || !sampler || !sampler->input || !sampler->output ||
            (sampler->interpolation != cgltf_interpolation_type_linear &&
             sampler->interpolation != cgltf_interpolation_type_step)) return false;
        const size_t targets = node->mesh->primitives->targets_count;
        const size_t keys = sampler->input->count;
        if (!targets || targets > 256 || !keys || keys > 65536 ||
            sampler->input->type != cgltf_type_scalar || sampler->output->type != cgltf_type_scalar ||
            sampler->output->count != keys * targets) return false;
        for (size_t i = 0; i < node->mesh->primitives_count; ++i)
            if (node->mesh->primitives[i].targets_count != targets) return false;
        std::vector<float> times(keys), values(keys * targets);
        if (cgltf_accessor_unpack_floats(sampler->input, times.data(), keys) != keys ||
            cgltf_accessor_unpack_floats(sampler->output, values.data(), values.size()) != values.size()) return false;
        for (size_t i = 0; i < keys; ++i)
            if (!std::isfinite(times[i]) || times[i] < 0 || (i && times[i] <= times[i-1])) return false;
        for (float v : values) if (!std::isfinite(v)) return false;

        duration = binding.fitSeconds.value_or(times.back());
        if (duration > 600) return false;
        rate = binding.effectFps ? binding.effectFps : 24;
        const size_t frames = static_cast<size_t>(std::ceil(duration * rate)) + 1;
        occupied.assign(frames, true);
        morphWeights.resize(frames * targets);
        size_t a = 0;
        for (size_t f = 0; f < frames; ++f)
        {
            const float t = f + 1 == frames ? times.back() : static_cast<float>((f / rate) / duration * times.back());
            while (a + 1 < keys && times[a+1] <= t) ++a;
            const size_t b = a + 1 < keys ? a + 1 : a;
            const float blend = b != a && t > times[a] && sampler->interpolation == cgltf_interpolation_type_linear
                ? (t - times[a]) / (times[b] - times[a]) : 0.f;
            for (size_t k = 0; k < targets; ++k)
                morphWeights[f*targets+k] = values[a*targets+k]*(1-blend) + values[b*targets+k]*blend;
        }
        asset = &data;
        clip = &binding;
        morphNode = node;
        return true;
    }

    bool Read(const cgltf_data& data, const ParticleBinding& binding, float first)
    {
        if (!data.meshes_count || data.nodes_count != data.meshes_count || data.animations_count)
            return false;
        std::vector<bool> prototypes(data.meshes_count);
        for (size_t i = 0; i < data.nodes_count; ++i)
        {
            const auto& node = data.nodes[i];
            if (!node.mesh || node.skin || prototypes[node.mesh - data.meshes]) return false;
            prototypes[node.mesh - data.meshes] = true;
        }
        const char* json = nullptr;
        for (size_t i = 0; i < data.data_extensions_count; ++i)
            if (!std::strcmp(data.data_extensions[i].name, "JA2_particle_animation"))
                json = data.data_extensions[i].data;
        if (!json) return false;
        jsmn_parser parser;
        jsmn_init(&parser);
        const size_t length = std::strlen(json);
        const int n = jsmn_parse(&parser, json, length, nullptr, 0);
        if (n <= 0 || n > 65536) return false;
        std::vector<jsmntok_t> tokens(n);
        jsmn_init(&parser);
        if (jsmn_parse(&parser, json, length, tokens.data(), n) != n || tokens[0].type != JSMN_OBJECT)
            return false;
        const auto text = [&](int i) { return std::string(json + tokens[i].start, tokens[i].end - tokens[i].start); };
        const auto number = [&](int i, auto& value) {
            std::istringstream input(text(i));
            return tokens[i].type == JSMN_PRIMITIVE && (input >> value) && input.eof();
        };
        int version = -1, step = 0;
        std::optional<int> begin, last;
        double fps = 0;
        // Parse stream fields identically for inline and array storage.
        const auto readField = [&](Stream& stream, const std::string& field, int& i) {
            if (i >= n) return false;
            const int v = i++;
            if (field == "counts")
            {
                auto& offsets = stream.offsets;
                if (tokens[v].type != JSMN_ARRAY || tokens[v].size > n-i || offsets.size() != 1) return false;
                for (int k = 0; k < tokens[v].size; ++k)
                {
                    int count;
                    if (!number(i++, count) || count < 0 || count > 65536 ||
                        offsets.back() > (std::numeric_limits<size_t>::max)() / 48 - count) return false;
                    offsets.push_back(offsets.back() + count);
                }
            }
            else if (field == "castShadows" || field == "receiveLighting")
            {
                if (tokens[v].type != JSMN_PRIMITIVE || (text(v) != "true" && text(v) != "false")) return false;
                (field == "castShadows" ? stream.shadows : stream.lit) = text(v) == "true";
            }
            else if (field == "mesh") return number(v, stream.mesh);
            else if (field == "bufferView") return number(v, stream.view);
            else return false;
            return true;
        };
        Stream legacy;
        bool inlineFields = false;
        for (int i = 1; i < n;)
        {
            if (tokens[i].type != JSMN_STRING || i+1 >= n) return false;
            const auto field = text(i++);
            if (field == "systems")
            {
                if (!streams.empty() || tokens[i].type != JSMN_ARRAY || !tokens[i].size) return false;
                const int num = tokens[i++].size;
                for (int k = 0; k < num; ++k)
                {
                    if (i >= n || tokens[i].type != JSMN_OBJECT) return false;
                    const int end = tokens[i++].end;
                    auto& stream = streams.emplace_back();
                    while (i < n && tokens[i].start < end)
                    {
                        if (tokens[i].type != JSMN_STRING) return false;
                        const auto name = text(i++);
                        if (!readField(stream, name, i)) return false;
                    }
                }
            }
            else if (field == "fps") { if (!number(i++, fps)) return false; }
            else if (field == "firstFrame" || field == "lastFrame" || field == "version" || field == "frameStep")
            {
                int value;
                if (!number(i++, value)) return false;
                if (field == "version") version = value;
                else if (field == "frameStep") step = value;
                else if (field == "firstFrame") begin = value;
                else last = value;
            }
            else
            {
                inlineFields = true;
                if (!readField(legacy, field, i)) return false;
            }
        }
        if (version == 1 && streams.empty() && data.meshes_count == 1)
            streams.push_back(std::move(legacy));
        else if (version != 2 || inlineFields || streams.empty()) return false;
        if (!begin || !last || *last < *begin || !(fps > 0 && fps <= 10000) || step <= 0) return false;
        const auto samples = (int64_t(*last) - *begin) / step + 1;
        if (samples > n) return false;
        occupied.assign(size_t(samples), false);
        for (auto& stream : streams)
        {
            if (stream.mesh < 0 || size_t(stream.mesh) >= data.meshes_count ||
                stream.view < 0 || size_t(stream.view) >= data.buffer_views_count ||
                stream.offsets.size() != size_t(samples)+1) return false;
            const auto& buffer = data.buffer_views[stream.view];
            if (!buffer.buffer || !buffer.buffer->data || buffer.stride || buffer.size != stream.offsets.back()*48 ||
                buffer.offset > buffer.buffer->size || buffer.size > buffer.buffer->size - buffer.offset) return false;
            stream.records = static_cast<const unsigned char*>(buffer.buffer->data) + buffer.offset;
            for (size_t f = 0; f < occupied.size(); ++f)
                if (stream.offsets[f+1] != stream.offsets[f]) occupied[f] = true;
        }
        for (size_t i = 0; i < streams.size(); ++i)
        {
            streams[i].Apply(binding.particleStyle);
            const auto overrides = binding.particleSystems.find(static_cast<unsigned>(i));
            if (overrides != binding.particleSystems.end()) streams[i].Apply(overrides->second);
        }
        anchorTime = first;
        const double playbackFps = binding.effectFps && !binding.fitSeconds ? binding.effectFps : fps;
        duration = (double(*last) - *begin + 1) / playbackFps;
        rate = playbackFps / step;
        clip = &binding;
        asset = &data;
        return std::isfinite(duration) && duration > 0;
    }

    // Elapsed game seconds, independent of the skeletal speed and loop.
    // The delay applies only once. The last sample may be a partial step.
    size_t Sample(double seconds, double* wait = nullptr) const
    {
        if (wait) *wait = std::numeric_limits<double>::infinity();
        // A fitted range pins both endpoints. FPS quantizes intermediate poses
        // in action seconds without moving the finish or changing the body clock.
        if (clip->fitSeconds)
        {
            if (seconds < 0) return 0;
            const double span = *clip->fitSeconds;
            if (seconds >= span) return occupied.back() ? occupied.size() : 0;
            // Morph weights were interpolated directly at the fitted rate.
            if (morphNode) return (std::min)(occupied.size(), size_t(seconds * rate + 1e-9) + 1);
            if (clip->effectFps) seconds = std::floor(seconds * clip->effectFps) / clip->effectFps;
            const auto i = size_t(std::round((seconds / span) * (occupied.size()-1)));
            return occupied[i] ? i+1 : 0;
        }
        const double elapsed = seconds - clip->particleDelay;
        if (elapsed < 0)
        {
            if (wait) *wait = -elapsed;
            return 0;
        }
        double phase = elapsed * clip->particleSpeed;
        if (duration <= 0) return occupied.back() ? occupied.size() : 0;
        if (clip->particleLoop) phase = std::fmod(phase, duration);
        if (duration - phase <= 1e-10)
        {
            if (!clip->particleLoop) return clip->hold && occupied.back() ? occupied.size() : 0;
            phase = 0;
        }
        const auto i = size_t(phase * rate + 1e-9);
        if (wait) *wait = ((std::min)(duration, (i+1) / rate) - phase) / clip->particleSpeed;
        return i < occupied.size() && occupied[i] ? i+1 : 0;
    }
};

struct ClipRange
{
    float first = 0.f;
    float last = 0.f;
};

// Use identical float cache keys for the game clock and the preload queue.
// Speed changes when an independent pose is seen, not its time in the GLB.
float IndependentSample(float start, double sample, float fps)
{
    return static_cast<float>(start + sample / fps);
}

// Visual playback never advances the tactical instruction stream.
float SampleTime(const Clip& clip, ClipRange range, unsigned frame, unsigned count, UINT32 elapsedMs)
{
    const float start = clip.startTime.value_or(range.first);
    if (clip.playback == Playback::Legacy)
        return start + frame / clip.samplesPerSecond;

    const double duration = static_cast<double>(range.last) - start;
    if (duration <= 0)
        return start;
    if (clip.playback == Playback::Normalized)
    {
        // Looping clips end with the first pose repeated. Sample [start, end).
        const unsigned steps = clip.loop ? count : count - 1;
        if (!steps)
            return start;
        if (clip.speed == 1.0)
            return static_cast<float>(start + duration * frame / steps);

        double position = frame * clip.speed;
        if (clip.loop)
        {
            // Snap sub-millionth step noise so decimal speeds reuse the same cache keys.
            position = std::round(std::fmod(position, steps) * 1e6) / 1e6;
            if (position >= steps)
                position = 0;
        }
        else
            position = (std::min)(position, static_cast<double>(steps));
        return static_cast<float>(start + duration * position / steps);
    }

    const double seconds = elapsedMs * 0.001 * clip.speed;
    if (!clip.loop && seconds >= duration)
        return range.last;
    const double phase = clip.loop ? std::fmod(seconds, duration) : seconds;
    // Quantize within the clip so repeated cycles reuse the same cached sprites.
    const double sample = std::floor(phase * clip.samplesPerSecond);
    return IndependentSample(start, sample, clip.samplesPerSecond);
}

// Drive the entire effect from the sampled pose, so identical poses always
// reuse the same particle sample in preload, prediction and visible draws.
size_t SyncedParticle(const ParticleEffect& effect, const Clip& clip, ClipRange range, unsigned count, float time)
{
    const double start = clip.startTime.value_or(range.first);
    double span = double(range.last) - start;
    if (clip.playback == Playback::Legacy)
    {
        const unsigned steps = count && !clip.loop ? count - 1 : count;
        span = steps / double(clip.samplesPerSecond);
    }
    const double phase = span > 0 ? std::clamp((double(time) - start) / span, 0.0, 1.0) : 0.0;
    // Snap float noise at sample boundaries. A non-looping final pose holds
    // the last sample, including an empty one. Frame steps can end mid-step.
    const auto index = (std::min)(effect.occupied.size() - 1,
        size_t(phase * effect.duration * effect.rate + 1e-5));
    return effect.occupied[index] ? index + 1 : 0;
}

// XML frames are one-based relative to the selected action. Snap only float noise.
double TimelinePose(const Clip& clip, ClipRange range, float time)
{
    return (std::max)(0.0, double(time) - clip.startTime.value_or(range.first)) + 1e-6;
}

// Independent tracks start when the pose crosses their cue, even when normalized
// playback skips a frame. Keep these clocks per soldier, never on a shared GLB.
struct TrackClock
{
    std::optional<double> started;
    double Seconds(const ParticleBinding& track, double pose, float fps, double now)
    {
        const double start = track.Start(fps);
        if (!started) started = start ? now : 0;
        return track.particleSync ? pose - (track.absolute ? 0 : start)
            : now - *started + (track.absolute ? start : 0);
    }
};

// All layers share a character pose but each GLB has its own sample clock.
using ParticleSamples = std::vector<size_t>;
struct ParticleGroup
{
    std::vector<ParticleEffect> layers;
    bool independent = false;

    void Sample(ParticleSamples& result, const Clip& clip, ClipRange range,
                unsigned count, float time, double seconds, std::vector<TrackClock>* clocks = nullptr) const
    {
        if (clocks && independent) clocks->resize(layers.size());
        const double pose = TimelinePose(clip, range, time);
        result.resize(layers.size());
        for (size_t i = 0; i < layers.size(); ++i)
        {
            const auto& fx = layers[i];
            const auto& track = *fx.clip;
            if (track.Timed())
            {
                if (!track.Active(pose, clip.samplesPerSecond)) { result[i] = 0; continue; }
                TrackClock estimate;
                auto& clock = clocks && !track.particleSync ? (*clocks)[i] : estimate;
                result[i] = fx.Sample(clock.Seconds(track, pose, clip.samplesPerSecond, seconds));
                continue;
            }
            result[i] = fx.clip->particleSync ? SyncedParticle(fx, clip, range, count, time) : fx.Sample(seconds);
        }
    }
};

struct PlaybackClock
{
    const Clip* active = nullptr;
    UINT32 owner = 0;
    UINT32 previous = 0;
    UINT32 elapsed = 0;

    std::vector<TrackClock> tracks;
    TrackClock ground;
    std::optional<double> poolSeconds;
    double lastPose = 0;

    void AdvanceTimeline(const Clip& clip, double pose)
    {
        if (pose < lastPose && clip.loop)
        {
            tracks.clear();
            ground = {};
        }
        lastPose = pose;
        poolSeconds.reset();
        if (clip.ground.Timed() && clip.ground.Active(pose, clip.samplesPerSecond))
            poolSeconds = ground.Seconds(clip.ground, pose, clip.samplesPerSecond, elapsed * 0.001);
    }

    unsigned previousFrame = 0;
    unsigned previousCount = 0;
    unsigned cycleBase = 0;
    bool flashSeen = false;
    bool shotPending = false, shotActive = false;
    UINT32 shotOwner = 0;

    void Shot(UINT32 id)
    {
        shotOwner = id;
        shotPending = true;
    }
    UINT32 flashCycle = 0;

    // At 4x playback the entire 2..4 window lasts only 31 ms. If no
    // drawable frame landed in it, present the effect for one game cycle.
    bool ShowFlash(const Clip& clip, float time, UINT32 cycle, bool measureOnly)
    {
        const double frame = 1 + std::floor(time * clip.samplesPerSecond + 0.0001);
        if ((clip.perShot && !shotActive) || frame < clip.flashStart)
            return false;
        if (clip.loop || clip.playback != Playback::Independent)
            return frame <= clip.flashEnd;
        if (flashSeen)
            return frame <= clip.flashEnd || cycle == flashCycle;
        if (!measureOnly)
        {
            flashSeen = true;
            flashCycle = cycle;
        }
        return true;
    }

    // Unwrap the directional frame before scaling. Repeated bounds/draw passes
    // and changes of facing must not advance the animation.
    unsigned PoseFrame(unsigned frame, unsigned count)
    {
        if (previousCount != count)
            cycleBase = 0;
        else if (frame < previousFrame)
            cycleBase += count;
        previousCount = count;
        previousFrame = frame;
        return cycleBase + frame;
    }

    UINT32 Update(const Clip* clip, UINT32 id, UINT32 now, bool paused)
    {
        // Script 430 can repeat without leaving the burst state. Hold the
        // initial pose until the first event and restart only the visual clock.
        const bool startShot = clip && clip->perShot && shotPending && shotOwner == id;
        shotPending = false;
        if (startShot || clip != active || owner != id || now < previous)
        {
            tracks.clear();
            ground = {};
            poolSeconds.reset();
            lastPose = 0;
            shotActive = startShot;
            elapsed = 0;
            previousCount = 0;
            flashSeen = false;
        }
        else if (!paused && (!clip || !clip->perShot || shotActive))
            elapsed += now - previous;
        active = clip;
        owner = id;
        previous = now;
        return elapsed;
    }
};

static std::array<PlaybackClock, MAX_NUM_SOLDIERS> clocks{};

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
bool ReadMappingXml(const char* path, Mapping& mapping, XML_CharacterDataHandler text = nullptr)
{
    const auto bytes = ReadFile(path);
    if (bytes.empty())
        return false;
    const auto parser = XML_ParserCreate(nullptr);
    if (!parser)
        return false;
    XML_SetUserData(parser, &mapping);
    XML_SetElementHandler(parser, Mapping::Start, Mapping::End);
    XML_SetCharacterDataHandler(parser, text);
    const auto parsed = XML_Parse(parser, reinterpret_cast<const char*>(bytes.data()),
                                  static_cast<int>(bytes.size()), XML_TRUE);
    XML_ParserFree(parser);
    return parsed == XML_STATUS_OK && mapping.validRoot;
}

struct AnimationSet
{
    std::string parent;
    ClipMap clips;
};
using AnimationSets = std::unordered_map<std::string, AnimationSet>;

// NO_PROFILE and item zero are wildcards in override keys.
using AnimationOverrides = std::map<std::pair<unsigned, unsigned>, std::string>;

// System indices follow the order in the exported GLB, starting at zero.
bool ReadParticleStyle(ParticleStyle& style, const XML_Char** attributes, bool child)
{
    const auto flag = [](const char* value, std::optional<bool>& option) {
        if (!*value) return true;
        if (std::strcmp(value, "true") && std::strcmp(value, "false")) return false;
        option = !std::strcmp(value, "true");
        return true;
    };
    return flag(XmlAttribute(attributes, child ? "shadows" : "particleShadows"), style.shadows) &&
           flag(XmlAttribute(attributes, child ? "lighting" : "particleLighting"), style.lit) &&
           flag(XmlAttribute(attributes, child ? "outline" : "particleOutline"), style.outline);
}

bool TimelineFrame(const char* text, unsigned& frame)
{
    if (!*text) return true;
    std::istringstream input(text);
    return *text >= '0' && *text <= '9' && (input >> frame) && frame && (input >> std::ws).eof();
}

bool ReadParticle(ParticleBinding& clip, const XML_Char** attributes, bool child, const Clip* parent = nullptr)
{
    const auto attribute = [&](const char* key) {
        if (!child) return XmlAttribute(attributes, key);
        std::string shortName(key + 8); // particleFile -> file
        shortName[0] += 'a' - 'A';
        return XmlAttribute(attributes, shortName.c_str());
    };
    const auto readNumber = [](const char* value, auto& result) {
        std::istringstream input(value);
        return (input >> result) && std::isfinite(result) && (input >> std::ws).eof();
    };
    clip.particleFile = attribute("particleFile");
    if (!clip.particleFile.empty())
    {
        ParticleStyle style;
        if (ReadParticleStyle(style, attributes, child)) clip.particleStyle = style;
        clip.particleBone = attribute("particleBone");
        const auto follow = attribute("particleMode");
        clip.particleFollow = std::strcmp(follow, "follow") == 0;
        if (!std::strcmp(follow, "model")) clip.particleBone.clear();
        else if ((*follow && !clip.particleFollow && std::strcmp(follow, "fixed")) ||
            (clip.particleFollow && clip.particleBone.empty())) return false;
        const auto vector = [&](const char* name, XMFLOAT3& point) {
            if (!*attribute(name)) return true;
            std::istringstream input(attribute(name));
            return (input >> point.x >> point.y >> point.z) && (input >> std::ws).eof() &&
                std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
        };
        if (!vector("particleOrigin", clip.particleOrigin) || !vector("particleOffset", clip.particleOffset)) return false;
        if (!TimelineFrame(attribute("particleStartFrame"), clip.startFrame) ||
            !TimelineFrame(attribute("particleEndFrame"), clip.endFrame) ||
            (clip.endFrame && clip.endFrame < clip.startFrame)) return false;
        const auto timeline = attribute("particleTimeline");
        clip.absolute = !std::strcmp(timeline, "absolute");
        const bool fit = !std::strcmp(timeline, "fit") ||
            (!*timeline && parent && parent->fitRanges && clip.startFrame && clip.endFrame);
        if (*timeline && !fit && !clip.absolute && std::strcmp(timeline, "local")) return false;
        if (fit)
        {
            if (!parent || !clip.startFrame || !clip.endFrame) return false;
            clip.fitSeconds = (clip.endFrame - clip.startFrame) / double(parent->samplesPerSecond);
        }
        if (*attribute("particleFps") && (!readNumber(attribute("particleFps"), clip.effectFps) ||
            clip.effectFps <= 0 || clip.effectFps > 240)) return false;
        const auto flag = [](const char* value, bool& result) {
            if (!*value) return true;
            result = !std::strcmp(value, "true");
            return result || !std::strcmp(value, "false");
        };
        if (!flag(attribute("particleHold"), clip.hold) || !flag(attribute("particlePersist"), clip.persist))
            return false;
        if (*attribute("particleDelay") && (!readNumber(attribute("particleDelay"), clip.particleDelay) ||
            clip.particleDelay < 0)) return false;
        if (*attribute("particleSpeed") && (!readNumber(attribute("particleSpeed"), clip.particleSpeed) ||
            clip.particleSpeed <= 0 || clip.particleSpeed > (std::numeric_limits<float>::max)())) return false;
        if (*attribute("particleScale") && (!readNumber(attribute("particleScale"), clip.particleScale) ||
            clip.particleScale <= 0)) return false;
        if (const char* sync = attribute("particleSync"); *sync)
        {
            clip.particleSync = std::strcmp(sync, "true") == 0;
            if (!clip.particleSync && std::strcmp(sync, "false")) return false;
        }
        if (const char* loop = attribute("particleLoop"); *loop)
        {
            clip.particleLoop = std::strcmp(loop, "true") == 0;
            if (!clip.particleLoop && std::strcmp(loop, "false")) return false;
        }
    }
    if (clip.fitSeconds)
    {
        clip.particleSync = true;
        clip.particleLoop = false;
        clip.particleDelay = 0;
        clip.particleSpeed = 1;
    }
    clip.particleGore = std::strcmp(attribute("particleGore"), "true") == 0;
    return !clip.particleFile.empty();
}

struct AnimationXml
{
    ClipMap clips;
    float yaw, directionStep, elevation;
    AnimationSets sets;
    AnimationOverrides overrides;
    AnimationSet* current = nullptr;
    Clip* currentClip = nullptr;
    bool inParticle = false;
    bool legacyParticle = false;
    unsigned depth = 0;
    bool validRoot = false;

    static void XMLCALL Start(void* data, const XML_Char* name, const XML_Char** attributes)
    {
        auto& table = *static_cast<AnimationXml*>(data);
        ++table.depth;
        if (table.depth == 1)
            table.validRoot = std::strcmp(name, "CharacterAnimations") == 0;
        if (!table.validRoot)
            return;
        if (table.depth == 2 && std::strcmp(name, "Override") == 0)
        {
            const char* set = XmlAttribute(attributes, "animationSet");
            unsigned profile = NO_PROFILE, item = 0;
            const auto readId = [](const char* value, unsigned& id, unsigned limit, unsigned reserved) {
                if (!*value)
                    return true;
                std::istringstream input(value);
                return (input >> id) && (input >> std::ws).eof() && id < limit && id != reserved;
            };
            if (*set && readId(XmlAttribute(attributes, "profile"), profile, NUM_PROFILES, NO_PROFILE) &&
                readId(XmlAttribute(attributes, "item"), item, MAXITEMS, 0) && (profile != NO_PROFILE || item))
                table.overrides[{profile, item}] = set;
            return;
        }
        if (table.depth == 2 && std::strcmp(name, "AnimationSet") == 0)
        {
            const char* id = XmlAttribute(attributes, "id");
            if (*id)
            {
                table.current = &table.sets[id];
                table.current->parent = XmlAttribute(attributes, "inherits");
            }
            return;
        }
        const unsigned childDepth = table.current ? 4u : 3u;
        if (table.currentClip && table.depth == childDepth && !std::strcmp(name, "Corpse"))
        {
            const char* file = XmlAttribute(attributes, "file");
            unsigned frame = 0;
            if (!*file || !TimelineFrame(XmlAttribute(attributes, "startFrame"), frame)) return;
            table.currentClip->corpseFile = file;
            table.currentClip->corpseClip = XmlAttribute(attributes, "clip");
            table.currentClip->corpseFrame = frame;
            return;
        }
        if (table.currentClip && table.depth == childDepth && !std::strcmp(name, "GroundEffect"))
        {
            ParticleBinding ground;
            ground.hold = ground.persist = true;
            ground.particleStyle.lit = false;
            ground.particleStyle.outline = false;
            if (!ReadParticle(ground, attributes, true, table.currentClip)) return;
            ground.particleBone.clear();
            if (!ground.Timed())
            {
                ground.particleLoop = ground.particleSync = false;
                ground.hold = ground.persist = true;
            }
            ground.particleStyle.shadows = false;
            float opacity = 1.f;
            if (const auto* value = XmlAttribute(attributes, "opacity"); *value)
            {
                std::istringstream input(value);
                if (!(input >> opacity) || !(input >> std::ws).eof() || !(opacity >= 0 && opacity <= 1)) return;
            }
            table.currentClip->groundOpacity = opacity;
            table.currentClip->ground = std::move(ground);
            return;
        }
        if (table.currentClip && table.depth == childDepth && !std::strcmp(name, "Particle"))
        {
            ParticleBinding layer;
            table.inParticle = ReadParticle(layer, attributes, true, table.currentClip);
            if (table.inParticle) table.currentClip->particles.push_back(std::move(layer));
            return;
        }
        if (table.currentClip && !std::strcmp(name, "ParticleSystem") &&
            ((table.depth == childDepth && table.legacyParticle) ||
             (table.depth == childDepth+1 && table.inParticle)))
        {
            auto& layers = table.currentClip->particles;
            auto& layer = table.inParticle ? layers.back() : layers.front();
            unsigned index;
            std::istringstream input(XmlAttribute(attributes, "index"));
            ParticleStyle style;
            if ((input >> index) && (input >> std::ws).eof() && ReadParticleStyle(style, attributes, true))
                layer.particleSystems[index] = style;
            return;
        }
        if (table.depth != (table.current ? 3u : 2u) || std::strcmp(name, "Animation") != 0)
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
        clip.action = attribute("action");
        clip.fitRanges = !std::strcmp(attribute("timeline"), "fit");
        clip.corpseFile = attribute("corpseFile");
        clip.corpseClip = attribute("corpseClip");
        const char* surfaceName = attribute("surface");
        if (*surfaceName)
        {
            int surface = 0;
            if (!enums.GetEnumeratorByStr("AnimationSurfaces", surfaceName, surface) ||
                surface < 0 || surface >= NUMANIMATIONSURFACETYPES)
                return;
            clip.surface = static_cast<UINT16>(surface);
        }
        const auto readNumber = [](const char* value, auto& result) {
            std::istringstream input(value);
            return (input >> result) && std::isfinite(result) && (input >> std::ws).eof();
        };
        // One-based frames relative to the sampled clip start, inclusive.
        if (readNumber(attribute("flashStart"), clip.flashStart) && clip.flashStart &&
            readNumber(attribute("flashEnd"), clip.flashEnd) && clip.flashEnd >= clip.flashStart)
            clip.flashFile = attribute("flashFile");
        const char* mode = attribute("playback");
        if (std::strcmp(mode, "normalized") == 0)
            clip.playback = Playback::Normalized;
        else if (std::strcmp(mode, "independent") == 0)
            clip.playback = Playback::Independent;
        else if (*mode && std::strcmp(mode, "legacy") != 0)
            return;
        const char* fps = attribute("fps");
        if (clip.path.empty())
            return;
        if (*fps || clip.playback == Playback::Legacy)
        {
            if (!readNumber(fps, clip.samplesPerSecond) || clip.samplesPerSecond <= 0)
                return;
        }
        else
            clip.samplesPerSecond = 24.f;
        if (const char* speed = attribute("speed"); *speed)
            if (clip.playback == Playback::Legacy || !readNumber(speed, clip.speed) || clip.speed <= 0 || clip.speed > (std::numeric_limits<float>::max)())
                return;
        if (const char* loop = attribute("loop"); *loop)
        {
            if (std::strcmp(loop, "false") == 0)
                clip.loop = false;
            else if (std::strcmp(loop, "true") != 0)
                return;
        }
        clip.syncDuration = clip.playback == Playback::Independent && !clip.loop &&
                            std::strcmp(attribute("syncDuration"), "true") == 0;
        if (const char* perShot = attribute("perShot"); *perShot)
        {
            clip.perShot = std::strcmp(perShot, "true") == 0;
            if (clip.perShot ? (clip.playback != Playback::Independent || clip.loop)
                             : std::strcmp(perShot, "false") != 0)
                return;
        }
        if (const char* start = attribute("start"); *start)
        {
            float time;
            if (!readNumber(start, time) || time < 0)
                return;
            clip.startTime = time;
        }

        // Project both local axes together so fractional offsets round only once.
        const auto readOffset = [&](const char* axis) {
            float value;
            const auto* text = attribute(axis);
            return *text && readNumber(text, value) && std::abs(value) <= imageOrigin ? value : 0.f;
        };

        if (*attribute("particleFile") && !ReadParticle(clip.particles.emplace_back(), attributes, false, &clip))
            return;
        clip.forward = readOffset("forward");
        clip.right = readOffset("right");
        clip.ProjectOffsets(table.yaw, table.directionStep, table.elevation);
        auto& mappings = table.current ? table.current->clips : table.clips;
        auto& stored = mappings[ClipKey(state, clip.surface)];
        stored = std::move(clip);
        table.currentClip = &stored;
        table.legacyParticle = !stored.particles.empty();
    }

    static void XMLCALL End(void* data, const XML_Char*)
    {
        auto& table = *static_cast<AnimationXml*>(data);
        if (table.depth == (table.current ? 4u : 3u)) table.inParticle = false;
        if (table.depth == (table.current ? 3u : 2u)) table.currentClip = nullptr;
        if (table.depth == 2)
            table.current = nullptr;
        --table.depth;
    }
};

void LoadAnimationMappings(ClipMap& clips, AnimationSets& sets, AnimationOverrides& overrides, float yaw, float directionStep, float elevation)
{
    // Construction registers enum names even when Logical Body Types aren't enabled.
    LogicalBodyTypes::BodyTypeDB::Instance();
    AnimationXml table{{}, yaw, directionStep, elevation};
    if (ReadMappingXml("TableData\\CharacterAnimations.xml", table))
    {
        sets = std::move(table.sets);
        overrides = std::move(table.overrides);
        for (auto& entry : table.clips)
            clips[entry.first] = std::move(entry.second);
    }
}

enum class ItemNameField { None, Long, Short, Weapon };

enum class Placement { Equipped, Attachment, Both };

// Shared by every main-hand rule using the same mesh path. An empty
// result also caches the absence of a usable marker or triangle ring.
using MuzzleTip = std::optional<XMFLOAT3>;
MuzzleTip FindMuzzleTip(const cgltf_data& asset);

struct Gear
{
    Placement placement = Placement::Equipped;
    unsigned slot;
    unsigned item;
    int weaponClass = NOGUNCLASS;
    int hands = 0;
    ItemNameField nameField = ItemNameField::None;
    std::string exactName;
    std::string weaponNamePrefix;
    std::string animationSet;
    std::string family;
    int armourClass = -1;
    int lbeClass = -1;
    bool directFile = false;
    const Gear* base = nullptr;
    std::string hideBody;
    std::string replaceBody, bodyPath;
    std::string rigidFallback;
    std::string path;
    std::string socket;
    float flashScale = 1.f;
    const MuzzleTip* muzzle = nullptr;
};

using Families = std::unordered_map<std::string, Gear>;

std::string VisualNameKey(const char* name)
{
    std::string key(name);
    const auto first = key.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    key.erase(key.find_last_not_of(" \t\r\n") + 1);
    key.erase(0, first);
    for (char& c : key)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return key;
}

std::string TrimXmlText(const std::string& value)
{
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}

// Expat supplies UTF-8. Item names are held in localized UTF-16 buffers.
template<size_t N>
std::string ItemNameKey(const wchar_t (&value)[N])
{
    char bytes[4 * N + 1]{};
    const int length = static_cast<int>(std::find(value, value + N, L'\0') - value);
    if (!length || !WideCharToMultiByte(CP_UTF8, 0, value, length, bytes, 4 * N, nullptr, nullptr))
        return {};
    return VisualNameKey(bytes);
}

bool ReadNameSelector(const XML_Char** attributes, ItemNameField& field, std::string& key)
{
    for (const auto& selector : {std::make_pair("szLongItemName", ItemNameField::Long),
                                 std::make_pair("szItemName", ItemNameField::Short),
                                 std::make_pair("szWeaponName", ItemNameField::Weapon)})
    {
        const auto* value = XmlAttribute(attributes, selector.first);
        if (!*value)
            continue;
        if (field != ItemNameField::None)
            return false;
        field = selector.second;
        key = VisualNameKey(value);
        if (key.empty())
            return false;
    }
    return true;
}

struct AssignmentXml
{
    std::unordered_map<unsigned, std::string> items;
    std::map<ItemNameField, std::unordered_map<std::string, std::string>> names;
    std::string group;
    std::string list;
    bool readingList = false;

    void Assign(const std::string& number)
    {
        std::istringstream input(number);
        int id;
        if ((input >> id) && (input >> std::ws).eof() && id > 0 && id < MAXITEMS)
            items[id] = group;
    }

    static void XMLCALL Text(void* data, const XML_Char* value, int length)
    {
        auto& table = *static_cast<AssignmentXml*>(data);
        if (table.readingList && table.depth == 3)
            table.list.append(value, length);
    }
    unsigned depth = 0;
    bool validRoot = false;

    static void XMLCALL Start(void* data, const XML_Char* name, const XML_Char** attributes)
    {
        auto& table = *static_cast<AssignmentXml*>(data);
        ++table.depth;
        if (table.depth == 1)
            table.validRoot = std::strcmp(name, "Assignments") == 0;
        if (table.depth == 2 && std::strcmp(name, "Group") == 0)
            table.group = XmlAttribute(attributes, "family");
        if (table.depth == 3 && !table.group.empty() && std::strcmp(name, "Items") == 0)
        {
            table.readingList = true;
            table.list.clear();
        }
        if (table.depth == 3 && !table.group.empty() && std::strcmp(name, "Item") == 0)
        {
            const char* number = XmlAttribute(attributes, "id");
            ItemNameField field = ItemNameField::None;
            std::string key;
            if (!ReadNameSelector(attributes, field, key))
                return;
            if (field != ItemNameField::None)
            {
                if (!*number)
                    table.names[field][key] = table.group;
                return;
            }
            table.Assign(number);
        }
    }

    static void XMLCALL End(void* data, const XML_Char*)
    {
        auto& table = *static_cast<AssignmentXml*>(data);
        if (table.depth == 3 && table.readingList)
        {
            std::istringstream ids(table.list);
            std::string number;
            while (std::getline(ids, number, ','))
                table.Assign(number);
            table.readingList = false;
        }
        if (table.depth == 2)
            table.group.clear();
        --table.depth;
    }
};

// Compile named conditions once. Both preload and live draws evaluate the same
// dependency order against the original equipment before applying any variants.
struct EquipmentFilters
{
    enum class Op { All, Any, Not, Family, Ref, Invalid };
    struct Node
    {
        Op op = Op::Invalid;
        std::vector<size_t> children;
        std::string text, slot;
        const Gear* family = nullptr;
        bool visited = false, valid = false, result = false;
    };
    struct Variant
    {
        std::string filter, family;
        size_t root = 0;
        Gear visual{}, extra{};
    };
    std::unordered_map<std::string, size_t> roots;
    std::vector<Node> nodes;
    std::vector<size_t> stack, order;
    std::vector<Variant> variants;

    void Start(const char* name, const XML_Char** attributes)
    {
        const size_t index = nodes.size();
        auto& node = nodes.emplace_back();
        if (stack.empty())
        {
            node.op = Op::All;
            const char* id = XmlAttribute(attributes, "name");
            if (*id)
                roots[id] = index;
        }
        else
        {
            nodes[stack.back()].children.push_back(index);
            if (std::strcmp(name, "AND") == 0)
                node.op = Op::All;
            else if (std::strcmp(name, "OR") == 0)
                node.op = Op::Any;
            else if (std::strcmp(name, "NOT") == 0)
                node.op = Op::Not;
            else if (std::strcmp(name, "EquipmentFamily") == 0)
            {
                node.op = Op::Family;
                node.slot = XmlAttribute(attributes, "slot");
            }
            else if (std::strcmp(name, "FilterRef") == 0)
            {
                node.op = Op::Ref;
                node.text = XmlAttribute(attributes, "name");
            }
        }
        stack.push_back(index);
    }

    static std::optional<unsigned> ParseSlot(const std::string& slot)
    {
        static const std::unordered_map<std::string, unsigned> names{
            {"helmet", HELMETPOS}, {"vest", VESTPOS}, {"legs", LEGPOS},
            {"hand", HANDPOS}, {"offhand", SECONDHANDPOS}, {"backpack", BPACKPOCKPOS},
            {"lbevest", VESTPOCKPOS},
            {"leftholster", LTHIGHPOCKPOS},
            {"rightholster", RTHIGHPOCKPOS},
            {"combatpack", CPACKPOCKPOS},
            {"sling", GUNSLINGPOCKPOS}
        };
        const auto found = names.find(VisualNameKey(slot.c_str()));
        if (found != names.end())
            return found->second;
        std::istringstream input(slot);
        unsigned value;
        if ((input >> value) && (input >> std::ws).eof())
            return value;
        return std::nullopt;
    }

    bool Bind(size_t index, const Families& families, unsigned depth = 0)
    {
        auto& node = nodes[index];
        // An in-progress node is visited but not valid. Reject cycles and unknown
        // predicates even under NOT, rather than accidentally enabling a variant.
        if (node.visited)
            return node.valid;
        if (depth >= 64)
            return false;
        node.visited = true;
        if (node.op == Op::Invalid)
            return false;
        if (node.op == Op::Family || node.op == Op::Ref)
        {
            if (!node.children.empty())
                return false;
            const auto key = TrimXmlText(node.text);
            if (node.op == Op::Family)
            {
                const auto family = families.find(key);
                if (family == families.end() || (!node.slot.empty() && ParseSlot(node.slot) != family->second.slot))
                    return false;
                node.family = &family->second;
            }
            else
            {
                const auto target = roots.find(key);
                if (target == roots.end())
                    return false;
                node.children.push_back(target->second);
            }
        }
        else if (node.children.empty() || (node.op == Op::Not && node.children.size() != 1))
            return false;
        for (auto child : node.children)
            if (!Bind(child, families, depth + 1))
                return false;
        node.valid = true;
        order.push_back(index);
        return true;
    }

    void Compile(const Families& families, const std::unordered_map<std::string, std::string>& meshes)
    {
        for (auto& variant : variants)
        {
            const auto root = roots.find(variant.filter);
            const auto target = families.find(variant.family);
            if (target == families.end() || root == roots.end() || !Bind(root->second, families))
                continue;
            auto& gear = variant.visual;
            if (gear.replaceBody.empty() != gear.bodyPath.empty())
                continue;
            if (!gear.bodyPath.empty())
            {
                const auto mesh = meshes.find(gear.bodyPath);
                if (mesh == meshes.end() || gear.hideBody == gear.replaceBody)
                    continue;
                gear.bodyPath = mesh->second;
            }
            if (gear.path.empty() && gear.animationSet.empty() && gear.hideBody.empty() &&
                variant.extra.path.empty() && gear.bodyPath.empty())
                continue;
            const auto& base = target->second;
            if (!gear.path.empty())
            {
                const auto mesh = meshes.find(gear.path);
                if (mesh == meshes.end())
                    continue;
                gear.path = mesh->second;
            }
            else
                gear.path = base.path;
            if (!variant.extra.path.empty())
            {
                const auto mesh = meshes.find(variant.extra.path);
                if (mesh == meshes.end())
                    continue;
                variant.extra.path = mesh->second;
                variant.extra.slot = base.slot;
            }
            gear.base = &base;
            gear.slot = base.slot;
            gear.socket = base.socket;
            gear.flashScale = base.flashScale;
            gear.rigidFallback = base.rigidFallback;
            variant.root = root->second;
        }
    }

    void Evaluate(const std::vector<const Gear*>& worn)
    {
        const auto matched = [&](size_t i) { return nodes[i].result; };
        for (auto index : order)
        {
            auto& node = nodes[index];
            const auto& children = node.children;
            if (node.family)
                node.result = std::find(worn.begin(), worn.end(), node.family) != worn.end();
            else if (node.op == Op::Not)
                node.result = !matched(children.front());
            else if (node.op == Op::Any)
                node.result = std::any_of(children.begin(), children.end(), matched);
            else
                node.result = std::all_of(children.begin(), children.end(), matched);
        }
    }
};

struct MeshXml
{
    std::set<std::string> preserved;
    std::unordered_map<std::string, std::string> meshes;
    std::unordered_map<unsigned, std::string> bodies;
    std::unordered_map<std::string, std::string> materialTextures;
    std::vector<Gear> gear;
    Families families;
    EquipmentFilters filters;
    std::unordered_map<unsigned, std::string> bodyFiles;

    static void XMLCALL Text(void* data, const XML_Char* value, int length)
    {
        auto& filters = static_cast<MeshXml*>(data)->filters;
        if (!filters.stack.empty())
        {
            auto& node = filters.nodes[filters.stack.back()];
            if (node.op == EquipmentFilters::Op::Family)
                node.text.append(value, length);
        }
    }
    unsigned depth = 0;
    bool validRoot = false;

    static void XMLCALL Start(void* data, const XML_Char* name, const XML_Char** attributes)
    {
        auto& table = *static_cast<MeshXml*>(data);
        ++table.depth;
        if (table.depth == 1)
            table.validRoot = std::strcmp(name, "CharacterModels") == 0;
        if (table.validRoot && (!table.filters.stack.empty() ||
            (table.depth == 2 && std::strcmp(name, "Filter") == 0)))
        {
            table.filters.Start(name, attributes);
            return;
        }
        if (!table.validRoot || table.depth != 2)
            return;
        const auto attribute = [attributes](const char* key) { return XmlAttribute(attributes, key); };
        if (std::strcmp(name, "Variant") == 0)
        {
            auto& variant = table.filters.variants.emplace_back();
            variant.filter = attribute("filter");
            variant.family = attribute("family");
            variant.visual.path = attribute("mesh");
            variant.visual.animationSet = attribute("animationSet");
            variant.visual.hideBody = attribute("hideBody");
            variant.visual.replaceBody = attribute("replaceBody");
            variant.visual.bodyPath = attribute("bodyMesh");
            variant.extra.path = attribute("extraMesh");
            variant.extra.socket = attribute("extraSocket");
            if (variant.extra.socket.empty())
                variant.extra.socket = "-";
        }
        else if (std::strcmp(name, "Mesh") == 0)
        {
            const char* id = attribute("id");
            const char* file = attribute("file");
            if (*id && *file)
                table.meshes[id] = file;
        }
        else if (std::strcmp(name, "Texture") == 0)
        {
            const char* material = attribute("material");
            const char* file = attribute("file");
            if (*material && *file)
            {
                table.materialTextures[material] = file;
                if (!_stricmp(attribute("preserve"), "true"))
                    table.preserved.insert(file);
            }
        }
        else if (std::strcmp(name, "Body") == 0)
        {
            constexpr std::array<const char*, 4> names{"REGMALE", "BIGMALE", "STOCKYMALE", "REGFEMALE"};
            static_assert(REGMALE == 0 && BIGMALE == 1 && STOCKYMALE == 2 && REGFEMALE == 3);
            const auto body = std::find_if(names.begin(), names.end(), [type = attribute("type")](const char* value) {
                return std::strcmp(type, value) == 0;
            });
            const char* mesh = attribute("mesh");
            const char* file = attribute("file");
            if (body == names.end() || (*file != 0) == (*mesh != 0))
                return;
            const auto typeIndex = static_cast<unsigned>(body - names.begin());
            if (*file)
            {
                table.bodies.erase(typeIndex);
                table.bodyFiles[typeIndex] = file;
            }
            else
            {
                table.bodyFiles.erase(typeIndex);
                table.bodies[typeIndex] = mesh;
            }
        }
        else if (std::strcmp(name, "Gear") == 0 || std::strcmp(name, "Family") == 0 ||
                 std::strcmp(name, "Rule") == 0)
        {
            Gear entry{};
            std::istringstream item(attribute("item"));
            entry.path = attribute("mesh");
            entry.socket = attribute("socket");
            float scale;
            std::istringstream flash(attribute("flashScale"));
            if ((flash >> scale) && (flash >> std::ws).eof() && scale >= 0 && scale <= 10)
                entry.flashScale = scale;
            entry.rigidFallback = attribute("rigidFallback");
            entry.animationSet = attribute("animationSet");
            if (std::strcmp(name, "Rule") == 0)
            {
                entry.family = attribute("family");
                if (entry.family.empty())
                    return;
            }
            else
            {
                const auto slot = EquipmentFilters::ParseSlot(attribute("slot"));
                const char* file = attribute("file");
                if (!slot || (*file && !entry.path.empty()) || (!*file && entry.path.empty()))
                    return;
                entry.slot = *slot;
                const auto* placement = attribute("placement");
                if (!_stricmp(placement, "both"))
                    entry.placement = Placement::Both;
                else if (!_stricmp(placement, "attachment"))
                    entry.placement = Placement::Attachment;
                else if (*placement && _stricmp(placement, "equipped"))
                    return;
                if (*file)
                {
                    entry.path = file;
                    entry.directFile = true;
                }
                if (entry.socket.empty())
                    entry.socket = "-";
                if (std::strcmp(name, "Family") == 0)
                {
                    if (*attribute("id"))
                        table.families[attribute("id")] = std::move(entry);
                    return;
                }
            }
            const char* className = attribute("weaponClass");
            const char* armour = attribute("armourClass");
            entry.weaponNamePrefix = attribute("weaponNamePrefix");
            if (entry.weaponNamePrefix.empty())
                entry.weaponNamePrefix = attribute("namePrefix");
            const char* lbe = attribute("lbeClass");
            const auto* hands = attribute("hands");
            if (*hands)
            {
                if (entry.family.empty() || *attribute("item") || *className || *armour || *lbe ||
                    !entry.weaponNamePrefix.empty() || *attribute("szWeaponName") ||
                    *attribute("szItemName") || *attribute("szLongItemName"))
                    return;
                entry.hands = !std::strcmp(hands, "1") ? 1 : !std::strcmp(hands, "2") ? 2 : 0;
                if (entry.hands)
                    table.gear.push_back(std::move(entry));
                return;
            }
            if (!ReadNameSelector(attributes, entry.nameField, entry.exactName))
                return;
            if (entry.nameField != ItemNameField::None)
            {
                if (*attribute("item") || *className || *armour || *lbe || !entry.weaponNamePrefix.empty())
                    return;
            }
            else if (*lbe)
            {
                if (*attribute("item") || *className || *armour || !entry.weaponNamePrefix.empty())
                    return;
                if (std::strcmp(lbe, "BACKPACK") == 0)
                    entry.lbeClass = BACKPACK;
                else if (std::strcmp(lbe, "COMBAT_PACK") == 0)
                    entry.lbeClass = COMBAT_PACK;
                else if (std::strcmp(lbe, "VEST_PACK") == 0)
                    entry.lbeClass = VEST_PACK;
                else if (std::strcmp(lbe, "THIGH_PACK") == 0)
                    entry.lbeClass = THIGH_PACK;
                else
                    return;
            }
            else if (!entry.weaponNamePrefix.empty())
            {
                if (*attribute("item") || *className || *armour ||
                    entry.weaponNamePrefix.size() > MAX_WEAPON_NAME_LENGTH)
                    return;
            }
            else if (*armour)
            {
                if (*attribute("item") || *className)
                    return;
                if (std::strcmp(armour, "ARMOURCLASS_VEST") == 0)
                    entry.armourClass = ARMOURCLASS_VEST;
                else if (std::strcmp(armour, "ARMOURCLASS_HELMET") == 0)
                    entry.armourClass = ARMOURCLASS_HELMET;
                else if (std::strcmp(armour, "ARMOURCLASS_LEGGINGS") == 0)
                    entry.armourClass = ARMOURCLASS_LEGGINGS;
                else
                    return;
            }
            else if (*className)
            {
                auto& enums = LogicalBodyTypes::EnumeratorDB::Instance();
                if (*attribute("item") || !enums.GetEnumeratorByStr("WEAPON_CLASS", className, entry.weaponClass) ||
                    entry.weaponClass <= NOGUNCLASS || entry.weaponClass >= NUM_WEAPON_CLASSES)
                    return;
            }
            else if (!(item >> entry.item) || !(item >> std::ws).eof() ||
                     !entry.item || entry.item > (std::numeric_limits<UINT16>::max)())
                return;
            table.gear.push_back(std::move(entry));
        }
    }

    static void XMLCALL End(void* data, const XML_Char*)
    {
        auto& table = *static_cast<MeshXml*>(data);
        if (!table.filters.stack.empty())
            table.filters.stack.pop_back();
        --table.depth;
    }
};

void LoadMeshMappings(std::unordered_map<unsigned, std::string>& bodies, std::vector<Gear>& equipment, Families& families,
                      std::unordered_map<std::string, std::string>& materialTextures, EquipmentFilters& filters, std::set<std::string>& preserved)
{
    MeshXml table;
    if (!ReadMappingXml("TableData\\CharacterModels.xml", table, MeshXml::Text))
        return;

    const auto resolve = [&](Gear& gear) {
        if (gear.directFile)
            return true;
        const auto mesh = table.meshes.find(gear.path);
        if (mesh == table.meshes.end())
            return false;
        gear.path = mesh->second;
        return true;
    };
    for (auto& pair : table.families)
        if (resolve(pair.second))
            families.emplace(pair.first, std::move(pair.second));
    filters = std::move(table.filters);
    filters.Compile(families, table.meshes);
    bodies = std::move(table.bodyFiles);
    materialTextures = std::move(table.materialTextures);
    preserved = std::move(table.preserved);
    for (const auto& entry : table.bodies)
        if (const auto mesh = table.meshes.find(entry.second); mesh != table.meshes.end())
            bodies[entry.first] = mesh->second;

    for (auto& entry : table.gear)
        if (!entry.family.empty())
        {
            if (families.count(entry.family))
                equipment.push_back(std::move(entry));
        }
        else if (resolve(entry))
        {
            const auto old = std::find_if(equipment.begin(), equipment.end(), [&entry](const Gear& other) {
                return other.family.empty() && other.item == entry.item && other.slot == entry.slot &&
                       other.placement == entry.placement &&
                       other.weaponClass == entry.weaponClass && other.armourClass == entry.armourClass &&
                       other.lbeClass == entry.lbeClass && other.nameField == entry.nameField &&
                       other.exactName == entry.exactName &&
                       _stricmp(other.weaponNamePrefix.c_str(), entry.weaponNamePrefix.c_str()) == 0;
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

struct SpriteLighting
{
    float ambient = 0, shadowStrength = 1, blend = 0.5f;
    int steps = 0, mapSize = 128;
    float occlusion = 0, softness = 0.5f, bias = 1.25f;
    float saturation = 1;
    bool grade = false;
    // x is linear light for texture multipliers, y is display light for palette colors.
    std::array<XMFLOAT2, 1025> curve{};
    std::array<float, 256> channel{};

    void Build(const std::array<float, 7>& points, float exposure, float contrast, float gamma, float strength = 1.f)
    {
        for (size_t i = 0; i < curve.size(); ++i)
        {
            float t = static_cast<float>(i) / (curve.size() - 1);
            if (steps > 1)
                t += blend * (std::round(t * (steps - 1)) / (steps - 1) - t);
            const float p = t * 6;
            const int j = (std::min)(5, static_cast<int>(p));
            float light = points[j] + (p - j) * (points[j + 1] - points[j]);
            if (light < points[3])
                light = (std::max)(0.f, points[3] + shadowStrength * (light - points[3]));
            // Add fill in linear light without shifting which tone points are sampled.
            light += ambient;
            // Blend with unlit material color in linear space once per lookup entry.
            if (strength != 1.f)
                light = (1.f - strength) + strength * light;
            curve[i] = {light, std::pow(light, 1.f / 2.2f)};
        }
        grade = exposure != 0 || contrast != 1 || gamma != 1 || saturation != 1;
        const float gain = std::exp2(exposure / 2.2f);
        for (size_t i = 0; i < channel.size(); ++i)
        {
            const float value = (i / 255.f * gain - 0.5f) * contrast + 0.5f;
            channel[i] = std::pow(std::clamp(value, 0.f, 1.f), 1.f / gamma);
        }
    }

    XMFLOAT2 Evaluate(float incoming) const
    {
        const float t = 1.f - 1.f / (1.f + incoming);
        return curve[static_cast<size_t>(std::clamp(t, 0.f, 1.f) * (curve.size() - 1) + 0.5f)];
    }
};

constexpr auto renderIni = "ANIMS\\Gltf\\CharacterRenderSettings.ini";
constexpr auto renderOverride = "ANIMS\\Gltf\\CharacterRenderSettings.Override";

// Read the effective values through JA2's INI reader. During a live edit we must
// distinguish a malformed value from an intentionally omitted optional setting.
enum class OutlineMode { Multiply, Darken };

struct RenderSettings
{
    SpriteLighting lighting, equipmentLighting;
    bool separateEquipment = false;
    bool liveReload = false, runtimeLog = false;
    unsigned runtimeInterval = 2000;
    std::chrono::milliseconds reloadInterval{500};
    std::set<std::string> scalarKeys;
    float scale = 40;
    float yaw = XM_PIDIV4;
    float elevation = std::atan(0.5f);
    float directionStep = XM_PIDIV4;
    XMFLOAT3 slingOffset{};
    float flashScale = 1.f;
    float offsetX = 0;
    float offsetY = 0;
    unsigned spriteResolution = 128;
    float pixelSize = 1.f;
    std::chrono::milliseconds preloadBudget{500};
    bool waitForMovement = true;
    bool renderAllDirections = true;
    bool backgroundMovement = true;
    bool asyncRendering = true;
    unsigned equipmentAuditMs = 500;
    unsigned gpuPoseLimit = 4, heavyBatchLimit = 1;
    size_t gpuTextureBytes = 128u << 20, cpuTextureBytes = 16u << 20;
    size_t softwareTextureBytes = 128u << 20;
    UINT textureLimit = 512;
    bool mipmaps = true, linearTextures = true;
    size_t gpuMeshBytes = 32 * 1024 * 1024;
    bool useGpu = true, gpuSkinning = true, gpuPost = true;
    struct Priorities
    {
        bool enabled = true;
        unsigned selected = 60, player = 10, visible = 30, acting = 70;
        unsigned turn = 70, queued = 35, current = 25, first = 15, aging = 10;
    } priority;
    unsigned renderWorkers = 4, preloadWorkers = 4;
    unsigned reservedWorkers = 1, predictFrames = 3, deadlineWeight = 150, readbackSlots = 2;
    size_t jointCacheBytes = 16u << 20;
    static constexpr int defaultPoseMiB = 64;
    size_t poseCacheBytes = size_t(defaultPoseMiB) << 20, geometryCacheBytes = 32u << 20;
    bool profilePoses = false, profileSpriteCache = false, profileSpriteDraw = false;
    bool compressSprites = true;
    size_t spriteCacheBytes = 256 * 1024 * 1024;
    OutlineMode outlineMode = OutlineMode::Multiply;
    float outlineWidth = 1.f;
    float outlineStrength = 0;
    float skinBrightness = 1.f;
    float shadowDarkness = 0.f;
    float shadowOpacity = 0.f;
    std::vector<DirectionalLight> lights;
    std::unordered_map<std::string, UINT32> materialColors;

    bool LoadIni(CIniReader& ini)
    {
        bool valid = true;
        const auto read = [&](const char* section, const char* key, auto fallback, auto low, auto high) {
            char text[512]{};
            ini.ReadString(section, key, "", text, sizeof(text));
            if (!*text)
                return fallback;
            scalarKeys.insert(std::string(section) + "/" + key);
            decltype(fallback) value{};
            std::istringstream row(text);
            if (!(row >> value) || !(row >> std::ws).eof() || !std::isfinite(value) ||
                value < low || value > high)
            {
                valid = false;
                return fallback;
            }
            return value;
        };
        const auto flag = [&](const char* section, const char* key, bool fallback) {
            char text[32]{};
            ini.ReadString(section, key, "", text, sizeof(text));
            if (!*text)
                return fallback;
            scalarKeys.insert(std::string(section) + "/" + key);
            if (_stricmp(text, "TRUE") == 0)
                return true;
            if (_stricmp(text, "FALSE") == 0)
                return false;
            valid = false;
            return fallback;
        };
        liveReload = flag("Debug", "LIVE_RELOAD", false);
        profileSpriteDraw = flag("Debug", "PROFILE_SPRITE_DRAW", false);
        profileSpriteCache = flag("Debug", "PROFILE_SPRITE_CACHE", false);
        profilePoses = flag("Debug", "PROFILE_POSES", false);
        runtimeLog = flag("Debug", "RUNTIME_LOG", false);
        runtimeInterval = read("Debug", "RUNTIME_LOG_INTERVAL_MS", 2000, 250, 60000);
        reloadInterval = std::chrono::milliseconds(read("Debug", "RELOAD_INTERVAL_MS", 500, 100, 60000));
        scale = read("Camera", "SCALE", scale, 0.01f, 2000);
        yaw = XMConvertToRadians(read("Camera", "NORTH_YAW", 45.f, -360, 360));
        elevation = XMConvertToRadians(read("Camera", "ELEVATION", XMConvertToDegrees(elevation), -90, 90));
        directionStep = XMConvertToRadians(read("Camera", "DIRECTION_STEP", 45.f, -360, 360));
        offsetX = read("Camera", "OFFSET_X", 0.f, -127, 127);
        offsetY = read("Camera", "OFFSET_Y", 0.f, -127, 127);
        flashScale = read("Muzzle Flash", "SCALE", 1.f, 0, 10);
        slingOffset.x = read("Shoulder Sling", "OFFSET_X", 0.f, -2, 2);
        slingOffset.y = read("Shoulder Sling", "OFFSET_Y", 0.f, -2, 2);
        slingOffset.z = read("Shoulder Sling", "OFFSET_Z", 0.f, -2, 2);
        pixelSize = read("Appearance", "PIXEL_SIZE", 1.f, 1, imageSize);
        char mode[32]{};
        ini.ReadString("Appearance", "OUTLINE_MODE", "", mode, sizeof(mode));
        if (*mode)
        {
            scalarKeys.insert("Appearance/OUTLINE_MODE");
            if (_stricmp(mode, "Darken") == 0)
                outlineMode = OutlineMode::Darken;
            else if (_stricmp(mode, "Multiply") == 0)
                outlineMode = OutlineMode::Multiply;
            else
                valid = false;
        }
        outlineWidth = read("Appearance", "OUTLINE_WIDTH", 1.f, 0, imageSize);
        outlineStrength = read("Appearance", "OUTLINE_STRENGTH", 0.f, 0, 1);
        skinBrightness = std::pow(read("Appearance", "SKIN_BRIGHTNESS", 1.f, 0.01f, 32), 1.f / 2.2f);
        shadowDarkness = read("Ground Shadow", "DARKNESS", 0.f, 0, 2);
        shadowOpacity = read("Ground Shadow", "OPACITY", 0.f, 0, 1);
        jointCacheBytes = size_t(read("Performance", "JOINT_CACHE_MB", 16, 0, 64)) << 20;
        poseCacheBytes = size_t(read("Performance", "POSE_CACHE_MB", defaultPoseMiB, 0, 64)) << 20;
        geometryCacheBytes = size_t(read("Performance", "GEOMETRY_CACHE_MB", 32, 0, 256)) * 1024 * 1024;
        compressSprites = flag("Performance", "COMPRESS_SPRITES", true);
        spriteCacheBytes = size_t(read("Performance", "SPRITE_CACHE_MB", 256, 0, 256)) * 1024 * 1024;
        preloadBudget = std::chrono::milliseconds(read("Performance", "PRELOAD_BUDGET_MS", 500, 0, INT_MAX));
        waitForMovement = flag("Performance", "WAIT_FOR_PLAYER_MOVEMENT", true);
        renderAllDirections = flag("Performance", "RENDER_ALL_DIRECTIONS", true);
        char backend[32]{};
        ini.ReadString("Rendering Backend", "BACKEND", "", backend, sizeof(backend));
        if (*backend)
        {
            scalarKeys.insert("Rendering Backend/BACKEND");
            useGpu = _stricmp(backend, "CPU") != 0;
            if (useGpu && _stricmp(backend, "AUTO") && _stricmp(backend, "GPU"))
                valid = false;
        }
        asyncRendering = flag("Performance", "ASYNC_RENDERING", true);
        priority.enabled = flag("Priorities", "ENABLED", true);
        priority.selected = read("Priorities", "SELECTED", 60, 0, 1000);
        priority.player = read("Priorities", "PLAYER_TEAM", 10, 0, 1000);
        priority.visible = read("Priorities", "ON_SCREEN", 30, 0, 1000);
        priority.acting = read("Priorities", "ACTING", 70, 0, 1000);
        priority.turn = read("Priorities", "ACTIVE_TURN", 70, 0, 1000);
        priority.queued = read("Priorities", "QUEUED_ORDER", 35, 0, 1000);
        priority.current = read("Priorities", "CURRENT_STATE", 25, 0, 1000);
        priority.first = read("Priorities", "FIRST_SAMPLE", 15, 0, 1000);
        priority.aging = read("Priorities", "AGING", 10, 0, 1000);
        renderWorkers = read("Performance", "RENDER_WORKERS", 4, 1, 4);
        reservedWorkers = (std::min)(renderWorkers - 1,
            static_cast<unsigned>(read("Performance", "RESERVED_WORKERS", 1, 0, 3)));
        spriteResolution = read("Rendering Backend", "SPRITE_RESOLUTION", 128, 128, 256);
        if (spriteResolution != 128 && spriteResolution != 256)
        {
            spriteResolution = 128;
            valid = false;
        }
        gpuPost = flag("Rendering Backend", "GPU_POST_PROCESSING", true);
        equipmentAuditMs = read("Performance", "EQUIPMENT_AUDIT_MS", 500, 0, 60000);
        heavyBatchLimit = read("Rendering Backend", "GPU_HEAVY_BACKGROUND_BATCHES", 1, 0, 8);
        gpuPoseLimit = read("Rendering Backend", "GPU_POSES_PER_BATCH", 4, 1, 8);
        textureLimit = read("Texture Management", "MAX_TEXTURE_RESOLUTION", 512, 32, 4096);
        cpuTextureBytes = size_t(read("Texture Management", "CPU_TEXTURE_CACHE_MB", 16, 1, 512)) << 20;
        softwareTextureBytes = size_t(read("Texture Management", "SOFTWARE_TEXTURE_CACHE_MB", 128, 1, 512)) << 20;
        gpuTextureBytes = size_t(read("Texture Management", "GPU_TEXTURE_CACHE_MB", 128, 1, 512)) << 20;
        mipmaps = flag("Texture Management", "GENERATE_MIPMAPS", true);
        linearTextures = flag("Texture Management", "LINEAR_FILTERING", true);
        gpuMeshBytes = size_t(read("Rendering Backend", "GPU_MESH_CACHE_MB", 32, 0, 256)) * 1024 * 1024;
        gpuSkinning = flag("Rendering Backend", "GPU_SKINNING", true);
        readbackSlots = read("Performance", "GPU_READBACK_SLOTS", 2, 0, 4);
        predictFrames = read("Performance", "PREDICT_FRAMES", 3, 0, 8);
        deadlineWeight = read("Priorities", "DEADLINE", 150, 0, 1000);
        preloadWorkers = read("Performance", "PRELOAD_WORKERS", renderWorkers, 1, 4);
        backgroundMovement = flag("Performance", "BACKGROUND_MOVEMENT", true);

        lighting.ambient = read("Lighting", "AMBIENT", 0.f, 0, 10);
        lighting.shadowStrength = read("Lighting", "SHADOW_STRENGTH", 1.f, 0, 2);
        lighting.steps = read("Lighting", "SHADING_STEPS", 0, 0, 64);
        lighting.blend = read("Lighting", "SHADING_BLEND", 0.5f, 0, 1);
        lighting.saturation = read("Color", "SATURATION", 1.f, 0, 4);
        const float strength = read("Self Shadows", "STRENGTH", 0.85f, 0, 1);
        const bool selfShadows = flag("Self Shadows", "ENABLED", false);
        lighting.occlusion = selfShadows ? strength : 0.f;
        lighting.softness = read("Self Shadows", "SHADOW_SOFTNESS", 0.5f, 0, 1);
        lighting.mapSize = read("Self Shadows", "MAP_SIZE", 128, 32, imageSize);
        lighting.bias = read("Self Shadows", "BIAS", 1.25f, 0, 8);

        const char* keys[] = {"TONE_BLACK", "TONE_SHADOW", "TONE_DARK", "TONE_MIDTONE",
                              "TONE_LIGHT", "TONE_HIGHLIGHT", "TONE_WHITE"};
        std::array<float, 7> points{0.01f, 0.17333333f, 0.33666667f, 0.5f, 1.33333333f, 2.16666667f, 3};
        for (size_t i = 0; i < points.size(); ++i)
            points[i] = read("Tone", keys[i], points[i], 0, 32);
        lighting.Build(points, read("Color", "EXPOSURE", 0.f, -5, 5),
                       read("Color", "CONTRAST", 1.f, 0, 4), read("Color", "GAMMA", 1.f, 0.1f, 4));

        separateEquipment = flag("Equipment Lighting", "ENABLED", false);
        auto& gear = equipmentLighting;
        // The shadow map and its projection/filtering are shared across the whole pose.
        gear.mapSize = lighting.mapSize;
        gear.bias = lighting.bias;
        gear.softness = lighting.softness;
        gear.steps = lighting.steps;
        gear.blend = lighting.blend;
        const float amount = read("Equipment Lighting", "LIGHTING_STRENGTH", 0.65f, 0, 1);
        gear.ambient = read("Equipment Lighting", "AMBIENT", 0.15f, 0, 10);
        gear.shadowStrength = read("Equipment Lighting", "SHADOW_STRENGTH", 0.8f, 0, 2);
        const float blocked = read("Equipment Lighting", "SELF_SHADOW_STRENGTH", 0.75f, 0, 1);
        gear.occlusion = separateEquipment && selfShadows && amount > 0 ? blocked : 0.f;
        gear.saturation = read("Equipment Color", "SATURATION", 1.f, 0, 4);
        std::array<float, 7> gearPoints{0.15f, 0.30f, 0.50f, 0.80f, 1.f, 1.25f, 1.50f};
        for (size_t i = 0; i < gearPoints.size(); ++i)
            gearPoints[i] = read("Equipment Tone", keys[i], gearPoints[i], 0, 32);
        gear.Build(gearPoints, read("Equipment Color", "EXPOSURE", 0.f, -5, 5),
                   read("Equipment Color", "CONTRAST", 1.f, 0, 4),
                   read("Equipment Color", "GAMMA", 1.f, 0.1f, 4), amount);

        const auto entries = [&](const char* section, const char* prefix, int count, auto parse) {
            for (int i = 1; i <= count; ++i)
            {
                char value[512]{};
                ini.ReadString(section, (prefix + std::to_string(i)).c_str(), "", value, sizeof(value));
                if (*value)
                {
                    std::istringstream row(value);
                    if (!(this->*parse)(row) || !(row >> std::ws).eof())
                        valid = false;
                }
            }
        };
        entries("Lights", "LIGHT_", 32, &RenderSettings::ReadLight);
        entries("Material Colors", "COLOR_", 128, &RenderSettings::ReadMaterialColor);
        return valid;
    }

    bool ReadMaterialColor(std::istream& row)
    {
        std::string name;
        unsigned red, green, blue;
        if (row >> std::quoted(name) >> red >> green >> blue &&
            !name.empty() && red <= 255 && green <= 255 && blue <= 255)
        {
            materialColors[name] = FROMRGB(red, green, blue);
            return true;
        }
        return false;
    }

    bool ReadLight(std::istream& row)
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
            return true;
        }
        return false;
    }
};

// Compare the files visible through the active VFS profile, including same-size edits.
// Wait for a second stable read so an editor's truncate/write cannot flash defaults.
struct SettingsWatch
{
    using Clock = std::chrono::steady_clock;
    using Snapshot = std::array<std::vector<BYTE>, 2>;
    Snapshot seen;
    bool settling = false;
    Clock::time_point next{};

    static Snapshot Capture()
    {
        return {ReadFile(renderIni), ReadFile(renderOverride)};
    }

    static bool WellFormed(const std::vector<BYTE>& bytes)
    {
        std::istringstream input(std::string(bytes.begin(), bytes.end()));
        bool section = false;
        for (std::string line; std::getline(input, line);)
        {
            if (line.compare(0, 3, "\xef\xbb\xbf") == 0)
                line.erase(0, 3);
            line = TrimXmlText(line);
            if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '!')
                continue;
            if (line[0] == '[')
            {
                if (line.size() < 3 || line.back() != ']')
                    return false;
                section = true;
                continue;
            }
            const auto eq = line.find('=');
            if (!section || !eq || eq == std::string::npos || eq + 1 == line.size())
                return false;
        }
        return true;
    }

    bool Poll(RenderSettings& current)
    {
        if (!current.liveReload)
            return false;
        const auto now = Clock::now();
        if (now < next)
            return false;
        next = now + current.reloadInterval;
        try
        {
            auto files = Capture();
            if (files[0].empty())
                return false;
            if (files != seen)
            {
                seen = std::move(files);
                settling = true;
                next = now + std::chrono::milliseconds(75);
                return false;
            }
            if (!settling)
                return false;
            if (!WellFormed(seen[0]) || !WellFormed(seen[1]))
            {
                settling = false;
                return false;
            }
            CIniReader ini(renderIni);
            RenderSettings candidate;
            const bool valid = candidate.LoadIni(ini);
            if (Capture() != seen)
                return false;
            settling = false;
            // Do not accept a truncated main file. Numbered material and light
            // entries may be added or removed without replacing the base keys.
            if (!valid || !std::includes(candidate.scalarKeys.begin(), candidate.scalarKeys.end(),
                                         current.scalarKeys.begin(), current.scalarKeys.end()))
                return false;
            // Decode policy and resident images have the same lifetime.
            candidate.textureLimit = current.textureLimit;
            current = std::move(candidate);
            return true;
        }
        catch (const std::exception&)
        {
            // The editor may have temporarily locked or replaced a VFS file.
            return false;
        }
    }
};

// Serial I/O lane, independent of the raster workers. Only the game thread
// changes maps or publishes entries. A worker fills a single unpublished
// object. The addresses remain stable across unordered_map rehashes.
struct ModelCache
{
    std::unordered_map<std::string, std::string> materialTextures;
    bool sectorPending = false, corpseRedrawPending = false;
    unsigned assetRevision = 0;

private:
    struct Entry
    {
        std::unique_ptr<Asset> asset;
        const cgltf_data* ready = nullptr;
        bool complete = false;
    };
    struct Job
    {
        std::string path;
        std::function<void(std::vector<BYTE>)> work;
        std::function<void()> finish;
    };
    std::unordered_map<std::string, Entry> assets;
    std::map<std::string, MuzzleTip> muzzles;
    std::unordered_map<std::string, Texture> shared;
    std::unordered_map<const cgltf_image*, const Texture*> textures;
    // Keys point into immutable GLB buffers owned by assets. string_view
    // compares bytes on hash collisions, including embedded NULs.
    std::unordered_map<std::string_view, Texture> embedded;
    std::set<std::string> preservedPaths;
    CpuTextures pool;
    size_t duplicates = 0, scaled = 0, failed = 0, decoded = 0;
    UINT maxEdge = 512;
    std::list<Job> jobs;
    // Last member so destruction joins the task before releasing its inputs.
    std::future<void> task;

    static std::string PathKey(std::string key)
    {
        std::replace(key.begin(), key.end(), '/', '\\');
        for (auto& c : key)
            if (c >= 'A' && c <= 'Z')
                c += 'a' - 'A';
        return key;
    }

    void QueueDecode(Texture* texture, const std::string& path, std::string_view data, bool preserve)
    {
        jobs.push_back({path, [this, texture, data, preserve](std::vector<BYTE> bytes) {
            texture->Initialize(pool, std::move(bytes), data, maxEdge, preserve);
        }, [this, texture] {
            scaled += texture->scaled;
            if (!texture->width) ++failed;
            else ++decoded;
        }});
    }

    Texture* QueueTexture(const std::string& path)
    {
        auto entry = shared.try_emplace(PathKey(path));
        auto* texture = &entry.first->second;
        if (entry.second)
            QueueDecode(texture, path, {}, preservedPaths.count(entry.first->first) != 0);
        return texture;
    }

    void Dependencies(Entry& entry, const std::string& path)
    {
        const auto* asset = entry.asset ? entry.asset->data.get() : nullptr;
        for (size_t i = 0; asset && i < asset->materials_count; ++i)
        {
            const auto& material = asset->materials[i];
            if (material.name)
            {
                const auto it = materialTextures.find(material.name);
                if (it != materialTextures.end())
                    QueueTexture(it->second);
            }
            const auto* base = material.pbr_metallic_roughness.base_color_texture.texture;
            const auto* emission = material.emissive_texture.texture;
            const auto* image = base ? base->image : emission ? emission->image : nullptr;
            if (!image || textures.count(image))
                continue;
            const Texture* result = nullptr;
            if (const auto* view = image->buffer_view)
            {
                const auto* raw = cgltf_buffer_view_data(view);
                if (raw && view->size && view->size <= maxFileSize)
                {
                    std::string_view data(reinterpret_cast<const char*>(raw), view->size);
                    auto entry = embedded.try_emplace(data);
                    auto* texture = &entry.first->second;
                    if (entry.second) QueueDecode(texture, {}, data, false);
                    else ++duplicates;
                    result = texture;
                }
            }
            else if (image->uri)
            {
                const auto file = AssetPath(path, image->uri);
                if (!file.empty())
                    result = QueueTexture(file);
            }
            textures.emplace(image, result);
        }
        // FIFO barrier includes textures queued by earlier assets. Never cache
        // a white or partially equipped pose while a dependency is in flight.
        jobs.push_back({{}, {}, [this, &entry, asset] {
            entry.ready = asset;
            entry.complete = true;
            ++assetRevision; // Includes failures that unlock a fallback binding.
        }});
    }

public:
    void RegisterMuzzle(Gear& gear)
    {
        if (!gear.path.empty() && gear.slot == HANDPOS && gear.flashScale > 0)
            gear.muzzle = &muzzles[gear.path];
    }

    void ConfigureTextures(const RenderSettings& cfg, const std::set<std::string>& paths)
    {
        SetTextureBudget(cfg);
        maxEdge = cfg.textureLimit;
        for (const auto& path : paths)
        {
            preservedPaths.insert(PathKey(path));
            QueueTexture(path);
        }
    }

    void SetTextureBudget(const RenderSettings& cfg)
    {
        pool.SetLimit(cfg.useGpu ? cfg.cpuTextureBytes : cfg.softwareTextureBytes);
    }

    void ReportTextures(std::ostream& out) const
    {
        pool.Report(out);
        out << " texDecoded=" << decoded
            << " texScaled=" << scaled << " texDuplicates=" << duplicates << " texFailed=" << failed;
    }

    const cgltf_data* Load(const std::string& path)
    {
        auto inserted = assets.try_emplace(path);
        auto& entry = inserted.first->second;
        if (inserted.second)
        {
            // Run on the serial asset worker after validation and before
            // Dependencies publishes the model to any rendering worker.
            const auto found = muzzles.find(path);
            auto* tip = found == muzzles.end() ? nullptr : &found->second;
            const auto prepare = [&entry, tip] {
                if (tip && entry.asset->data)
                    *tip = FindMuzzleTip(*entry.asset->data);
            };
            jobs.push_back({path, [&entry, prepare](std::vector<BYTE> bytes) {
                entry.asset = std::make_unique<Asset>(std::move(bytes));
                prepare();
            }, [this, &entry, path, prepare] {
                if (entry.asset && entry.asset->external)
                {
                    const auto file = AssetPath(path, entry.asset->external->buffers[0].uri);
                    jobs.push_back({file, [&entry, prepare](std::vector<BYTE> bytes) {
                        entry.asset->Attach(std::move(bytes));
                        prepare();
                    }, [this, &entry, path] { Dependencies(entry, path); }});
                }
                else
                    Dependencies(entry, path);
            }});
        }
        return entry.ready;
    }

    const Texture* SharedTexture(const std::string& path) const
    {
        const auto& texture = shared.at(PathKey(path));
        return texture.width ? &texture : nullptr;
    }

    const Texture* LoadTexture(const cgltf_image* image) const
    {
        const auto it = textures.find(image);
        return it == textures.end() || !it->second || !it->second->width ? nullptr : it->second;
    }

    // Reserve the highest-priority binding while loading. Only a completed
    // failure permits the next family or class fallback.
    bool AvailableOrPending(const std::string& path)
    {
        return Load(path) || !assets.at(path).complete;
    }

    bool Busy() const { return !jobs.empty(); }

    void PumpAssets()
    {
        while (!jobs.empty())
        {
            auto& job = jobs.front();
            if (job.work)
            {
                try
                {
                    if (!task.valid())
                    {
                        task = std::async(std::launch::async,
                            [source = AssetSource(job.path), work = job.work]() mutable {
                                work(source.Read());
                            });
                        return;
                    }
                    if (task.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready)
                        return;
                    task.get();
                }
                catch (const std::exception&)
                {
                    // A failed read or task leaves an empty asset or texture.
                }
            }
            if (job.finish)
                job.finish();
            jobs.pop_front();
        }
    }
};

using HandModels = std::vector<const Gear*>;

struct Config : RenderSettings, ModelCache
{
    SettingsWatch watch;

    // Item rules and animation sets have already been resolved before constructing the sprite key.
    // Only the fields consumed by PrepareFrame affect the rendered attachment.
    struct VisualLess
    {
        bool operator()(const Gear* a, const Gear* b) const
        {
            if ((a->slot == SECONDHANDPOS) != (b->slot == SECONDHANDPOS))
                return a->slot == SECONDHANDPOS;
            if ((a->slot == HANDPOS) != (b->slot == HANDPOS))
                return a->slot == HANDPOS;
            if ((a->slot == GUNSLINGPOCKPOS) != (b->slot == GUNSLINGPOCKPOS))
                return a->slot == GUNSLINGPOCKPOS;
            return std::tie(a->path, a->socket, a->rigidFallback, a->hideBody,
                            a->replaceBody, a->bodyPath, a->flashScale) <
                   std::tie(b->path, b->socket, b->rigidFallback, b->hideBody,
                            b->replaceBody, b->bodyPath, b->flashScale);
        }
    };
    std::set<const Gear*, VisualLess> visuals;
    std::array<HandModels, NUM_WEAPON_CLASSES> classRules;
    HandModels oneHand, twoHands, offHand;
    std::map<std::pair<int, bool>, const HandModels*> resolved;
    std::set<HandModels> defaults;

    // A one-handed SMG uses the same emergency pose model as a pistol.
    // Share immutable lists between soldiers and between identical classes.
    const HandModels* HandDefaults(const SOLDIERTYPE& soldier)
    {
        const auto& inv = soldier.inv.get();
        const auto gun = [&](unsigned slot) -> unsigned {
            const unsigned id = inv.size() > slot ? inv[slot].usItem : 0;
            return id && id < MAXITEMS && Item[id].usItemClass == IC_GUN ? id : 0;
        };
        const auto main = gun(HANDPOS), second = gun(SECONDHANDPOS);
        const bool two = main && ItemIsTwoHanded(main);
        const bool left = !two && second && !ItemIsTwoHanded(second);
        if (!main && !left)
            return nullptr;
        const int type = !main ? -2 : !two ? -1 : Weapon[main].ubWeaponClass;
        auto& cached = resolved[{type, left}];
        if (!cached)
        {
            HandModels ready;
            bool pending = false;
            const auto add = [&](const HandModels& list) {
                for (const auto* gear : list)
                {
                    if (Load(gear->path))
                    {
                        const auto* visual = *visuals.insert(gear).first;
                        if (std::find(ready.begin(), ready.end(), visual) == ready.end())
                            ready.push_back(visual);
                    }
                    else if (AvailableOrPending(gear->path))
                        pending = true;
                }
            };
            if (two && type >= 0 && type < NUM_WEAPON_CLASSES)
                add(classRules[type]);
            if (main)
                add(two ? twoHands : oneHand);
            if (left)
                add(offHand);
            const auto* list = &*defaults.insert(std::move(ready)).first;
            if (!pending)
                cached = list;
            return list->empty() ? nullptr : list;
        }
        return cached->empty() ? nullptr : cached;
    }

    Config()
    {
        std::string path(renderIni);
        if (FileExists(path.data()))
        {
            CIniReader ini(renderIni);
            LoadIni(ini);
            if (liveReload)
                watch.seen = SettingsWatch::Capture();
        }
        LoadAnimationMappings(clips, sets, overrides, yaw, directionStep, elevation);
        const auto indexTiming = [&](const ClipMap& map) {
            for (const auto& row : map)
            {
                const auto state = row.first >> 16;
                if (row.second.syncDuration && state < timedStates.size())
                    timedStates[state] = true;
            }
        };
        indexTiming(clips);
        for (const auto& set : sets)
            indexTiming(set.second.clips);
        std::set<std::string> preserved;
        LoadMeshMappings(bodies, equipment, families, materialTextures, filters, preserved);
        ConfigureTextures(*this, preserved);
        IndexEquipment();
        for (auto& gear : equipment) RegisterMuzzle(gear);
        for (auto& family : families) RegisterMuzzle(family.second);
        for (auto& variant : filters.variants)
            if (variant.visual.base)
            {
                RegisterMuzzle(variant.visual);
                RegisterMuzzle(variant.extra);
            }
    }

    bool ReloadSettings()
    {
        if (!watch.Poll(*this))
            return false;
        SetTextureBudget(*this);
        // PlaybackClock holds Clip pointers. Reproject in place to keep time and identity.
        const auto project = [&](ClipMap& map) {
            for (auto& entry : map)
                entry.second.ProjectOffsets(yaw, directionStep, elevation);
        };
        project(clips);
        for (auto& entry : sets)
            project(entry.second.clips);
        return true;
    }

    void IndexEquipment()
    {
        // Pointers to the same family allow different item IDs to share one sprite.
        std::stable_sort(equipment.begin(), equipment.end(), [](const Gear& a, const Gear& b) {
            return a.weaponNamePrefix.size() > b.weaponNamePrefix.size();
        });
        AssignmentXml assignments;
        if (!ReadMappingXml("TableData\\CharacterEquipmentAssignments.xml", assignments, AssignmentXml::Text))
            assignments = AssignmentXml{};

        const auto add = [&](unsigned id, const Gear& gear) {
            const auto index = [&](SlotModels& table) {
                auto& options = table[gear.slot][id];
                if (std::find(options.begin(), options.end(), &gear) == options.end())
                    options.push_back(&gear);
            };
            if (gear.placement != Placement::Attachment)
                index(bySlot);
            if (gear.placement != Placement::Equipped)
                index(byAttachment);
        };
        const auto addFamily = [&](unsigned id, const std::string& name) {
            if (const auto family = families.find(name); family != families.end())
                add(id, family->second);
        };
        // Direct legacy overrides, inline family, mod assignments, prefixes, then class.
        for (const auto& gear : equipment)
            if (gear.item && gear.family.empty())
                add(gear.item, gear);
        for (unsigned id = 1; id < MAXITEMS; ++id)
        {
            if (const auto* name = ItemVisualFamily(id))
                addFamily(id, name);
        }
        for (const auto& pair : assignments.items)
            addFamily(pair.first, pair.second);
        for (const auto& rule : equipment)
            if (rule.item && !rule.family.empty())
                addFamily(rule.item, rule.family);
        // Resolve names once at startup. Keep distinct candidates for each slot.
        for (auto field : {ItemNameField::Long, ItemNameField::Short, ItemNameField::Weapon})
        {
            const auto group = assignments.names.find(field);
            std::unordered_map<std::string, std::vector<const Gear*>> named;
            for (const auto& rule : equipment)
                if (rule.nameField == field)
                    named[rule.exactName].push_back(rule.family.empty() ? &rule : &families.at(rule.family));
            if (named.empty() && group == assignments.names.end())
                continue;
            for (unsigned id = 1; id < MAXITEMS; ++id)
            {
                const auto& item = Item[id];
                if (!item.usItemClass || (field == ItemNameField::Weapon && item.usItemClass != IC_GUN))
                    continue;
                const auto key = field == ItemNameField::Long ? ItemNameKey(item.szLongItemName)
                               : field == ItemNameField::Short ? ItemNameKey(item.szItemName)
                               : VisualNameKey(VisualWeaponName(id));
                if (group != assignments.names.end())
                {
                    const auto match = group->second.find(key);
                    if (match != group->second.end())
                        addFamily(id, match->second);
                }
                if (const auto match = named.find(key); match != named.end())
                    for (const auto* visual : match->second)
                        add(id, *visual);
            }
        }
        for (const auto& rule : equipment)
        {
            if (rule.item || rule.nameField != ItemNameField::None)
                continue;
            const Gear& visual = rule.family.empty() ? rule : families.at(rule.family);
            if (rule.hands)
            {
                if (visual.slot == HANDPOS)
                    (rule.hands == 1 ? oneHand : twoHands).push_back(&visual);
                else if (visual.slot == SECONDHANDPOS && rule.hands == 1)
                    offHand.push_back(&visual);
                continue;
            }
            if (visual.slot == HANDPOS && rule.weaponClass > NOGUNCLASS && rule.weaponClass < NUM_WEAPON_CLASSES)
                classRules[rule.weaponClass].push_back(&visual);
            for (unsigned id = 1; id < MAXITEMS; ++id)
            {
                if (rule.lbeClass >= 0)
                {
                    if (Item[id].usItemClass == IC_LBEGEAR && Item[id].ubClassIndex < LoadBearingEquipment.size() &&
                        LoadBearingEquipment[Item[id].ubClassIndex].lbeClass == rule.lbeClass)
                        add(id, visual);
                }
                else if (rule.armourClass >= 0)
                {
                    if (Item[id].usItemClass == IC_ARMOUR && Item[id].ubClassIndex < MAXITEMS &&
                        Armour[Item[id].ubClassIndex].ubArmourClass == rule.armourClass)
                        add(id, visual);
                }
                else if (Item[id].usItemClass == IC_GUN)
                {
                    if (!rule.weaponNamePrefix.empty()
                        ? _strnicmp(Weapon[id].szWeaponName, rule.weaponNamePrefix.c_str(), rule.weaponNamePrefix.size()) == 0
                        : rule.weaponClass != NOGUNCLASS && Weapon[id].ubWeaponClass == rule.weaponClass)
                        add(id, visual);
                }
            }
        }
        // Explicit sling rows win. Otherwise reuse the hand candidates in their
        // original priority order, without inheriting action sets or hand filters.
        for (const auto& row : bySlot[HANDPOS])
            for (const auto* hand : row.second)
            {
                auto& sling = slingModels[hand->path];
                sling.slot = GUNSLINGPOCKPOS;
                sling.path = hand->path;
                add(row.first, sling);
            }
        // Overall defaults are last, after specific and class bindings.
        for (unsigned id = 1; id < MAXITEMS; ++id)
            if (Item[id].usItemClass == IC_GUN)
            {
                const bool two = ItemIsTwoHanded(id);
                for (const auto* gear : two ? twoHands : oneHand)
                    add(id, *gear);
                if (!two)
                    for (const auto* gear : offHand)
                        add(id, *gear);
            }
    }

    std::vector<const Gear*> Equipped(const SOLDIERTYPE& soldier)
    {
        std::vector<const Gear*> result;
        const auto& inventory = soldier.inv.get();
        for (const auto& slot : bySlot)
        {
            if (slot.first >= inventory.size() || (slot.first == GUNSLINGPOCKPOS && !UsingNewInventorySystem()))
                continue;
            const auto found = slot.second.find(inventory[slot.first].usItem);
            if (found == slot.second.end())
                continue;
            const auto& options = found->second;
            const auto match = std::find_if(options.begin(), options.end(),
                [&](const Gear* gear) { return AvailableOrPending(gear->path); });
            if (match != options.end())
                result.push_back(*match);
            else if ((slot.first == HANDPOS || slot.first == SECONDHANDPOS) && !options.empty())
                result.push_back(options.front()); // Keep the action set even if every GLB failed.
        }
        // Attachments belong to the worn slot, even if the host has no
        // visual. Resolve on the game thread before evaluating family filters.
        for (const auto& slot : byAttachment)
        {
            if (slot.first >= inventory.size() || (slot.first == GUNSLINGPOCKPOS && !UsingNewInventorySystem()))
                continue;
            const auto visit = [&](const auto& self, const OBJECTTYPE& host) -> void {
                if (!host.exists())
                    return;
                const auto* object = host[0];
                if (!object)
                    return;
                for (const auto& child : object->attachments)
                {
                    if (!child.exists())
                        continue;
                    const auto found = slot.second.find(child.usItem);
                    if (found != slot.second.end())
                        for (const auto* visual : found->second)
                            if (AvailableOrPending(visual->path))
                            {
                                if (std::find(result.begin(), result.end(), visual) == result.end())
                                    result.push_back(visual);
                                break;
                            }
                    self(self, child);
                }
            };
            visit(visit, inventory[slot.first]);
        }
        if (!filters.variants.empty())
        {
            filters.Evaluate(result);
            for (const auto& variant : filters.variants)
            {
                const auto& gear = variant.visual;
                if (!gear.base || !filters.nodes[variant.root].result ||
                    (!gear.animationSet.empty() && !sets.count(gear.animationSet)))
                    continue;
                // Replacing the base pointer makes the first viable variant win.
                const auto target = std::find(result.begin(), result.end(), gear.base);
                // Keep the original family (and original body) until both
                // assets are ready. The variant then gets a distinct cache key.
                if (target == result.end() || !AvailableOrPending(gear.path) ||
                    (!gear.bodyPath.empty() && !Load(gear.bodyPath)) ||
                    (!variant.extra.path.empty() && !AvailableOrPending(variant.extra.path)))
                    continue;
                *target = &gear;
                if (!variant.extra.path.empty())
                    result.push_back(&variant.extra);
            }
        }
        // Linked combat and full packs can share one fallback mesh. Resolve
        // variants first so filters still see both equipped families.
        const Gear* backpack = nullptr;
        for (const auto* gear : result)
            if (gear->slot == BPACKPOCKPOS)
                backpack = gear;
        if (backpack)
        {
            const auto combat = std::find_if(result.begin(), result.end(), [backpack](const Gear* gear) {
                return gear->slot == CPACKPOCKPOS && gear->path == backpack->path &&
                       gear->socket == backpack->socket && gear->rigidFallback == backpack->rigidFallback &&
                       gear->animationSet.empty() && gear->hideBody.empty() && gear->bodyPath.empty();
            });
            if (combat != result.end())
                result.erase(combat);
        }
        return result;
    }

    std::array<bool, MAX_ANIMATIONS> timedStates{};

    bool HasState(unsigned state) const
    {
        const auto contains = [state](const ClipMap& map) {
            return std::any_of(map.begin(), map.end(), [state](const auto& row) { return (row.first >> 16) == state; });
        };
        if (contains(clips))
            return true;
        for (const auto& set : sets)
            if (contains(set.second.clips))
                return true;
        return false;
    }

    const Clip* FindClip(const SOLDIERTYPE& soldier, unsigned state, UINT16 surface, const std::vector<const Gear*>& worn) const
    {
        const auto find = [&](const ClipMap& map) -> const Clip* {
            auto it = map.find(ClipKey(state, surface));
            if (it == map.end())
                it = map.find(ClipKey(state, std::nullopt));
            return it == map.end() ? nullptr : &it->second;
        };
        const auto findSet = [&](const std::string& id) -> const Clip* {
            if (id.empty())
                return nullptr;
            auto set = sets.find(id);
            for (size_t depth = 0; set != sets.end() && depth < sets.size(); ++depth)
            {
                if (const auto* clip = find(set->second.clips))
                    return clip;
                if (set->second.parent.empty())
                    break;
                set = sets.find(set->second.parent);
            }
            return nullptr;
        };
        // Resolve against the actual main hand even when it has no mesh binding.
        if (!overrides.empty())
        {
            const auto& inventory = soldier.inv.get();
            const unsigned item = inventory.size() > HANDPOS ? inventory[HANDPOS].usItem : 0;
            const unsigned profile = soldier.ubProfile;
            const auto lookup = [&](unsigned who, unsigned what) -> const Clip* {
                const auto it = overrides.find({who, what});
                return it == overrides.end() ? nullptr : findSet(it->second);
            };
            if (profile != NO_PROFILE && item)
                if (const auto* clip = lookup(profile, item))
                    return clip;
            if (item)
                if (const auto* clip = lookup(NO_PROFILE, item))
                    return clip;
            if (profile != NO_PROFILE)
                if (const auto* clip = lookup(profile, 0))
                    return clip;
        }
        // Conditional sets override only the states they define. Main hand wins ties.
        for (bool variant : {true, false})
            for (bool hand : {true, false})
                for (const auto* gear : worn)
                {
                    if (gear->slot == GUNSLINGPOCKPOS || (gear->slot == HANDPOS) != hand || (variant && !gear->base))
                        continue;
                    if (const auto* clip = findSet((!variant && gear->base ? gear->base : gear)->animationSet))
                        return clip;
                }
        return find(clips);
    }

    ClipRange Range(const cgltf_animation& animation)
    {
        const auto cached = ranges.find(&animation);
        if (cached != ranges.end())
            return cached->second;

        ClipRange range{std::numeric_limits<float>::infinity(), 0.f};
        for (size_t i = 0; i < animation.channels_count; ++i)
        {
            const auto* sampler = animation.channels[i].sampler;
            const auto* input = sampler ? sampler->input : nullptr;
            if (!input || !input->count)
                continue;
            float time;
            if (cgltf_accessor_read_float(input, 0, &time, 1) && std::isfinite(time))
                range.first = (std::min)(range.first, time);
            if (cgltf_accessor_read_float(input, input->count - 1, &time, 1) && std::isfinite(time))
                range.last = (std::max)(range.last, time);
        }
        if (!std::isfinite(range.first))
            range.first = 0.f;
        ranges.emplace(&animation, range);
        return range;
    }

    std::unordered_map<unsigned, std::string> bodies;
    ClipMap clips;
    AnimationSets sets;
    AnimationOverrides overrides;
    Families families;
    EquipmentFilters filters;
    std::vector<Gear> equipment;
    std::map<std::string, Gear> slingModels;
    using SlotModels = std::map<unsigned, std::unordered_map<unsigned, std::vector<const Gear*>>>;
    SlotModels bySlot, byAttachment;
    std::unordered_map<const cgltf_animation*, ClipRange> ranges;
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

using NodeIndex = std::unordered_map<std::string, size_t>;
struct PoseNodes
{
    const NodeIndex& names;
    const cgltf_node* nodes;
};

// A sample follows one PrepareFrame invocation, including unsuccessful
// attempts. Only completed samples cross threads, once per pose.
struct PoseProfile
{
    enum Stage { Total, Assembly, SkeletonCache, NodeMap, Channels, Equipment, MeshCache,
                 BodyBuild, GearBuild, ReplacementBuild, Anchor, Palette, PoseWait, MeshWait,
                 LockWait, Binding, BindWait, PoseCopy, Count };
    struct Metric
    {
        uint64_t ns = 0, peak = 0, calls = 0;
        void Add(uint64_t elapsed)
        {
            ns += elapsed;
            peak = (std::max)(peak, elapsed);
            ++calls;
        }
    };
    struct Counts
    {
        Metric stages[Count]{};
        uint64_t failed = 0, joints = 0, parts = 0, worlds = 0, transforms = 0;
    } totals;
    std::mutex guard;

    struct Sample
    {
        using Clock = std::chrono::steady_clock;
        PoseProfile* owner;
        Counts local;
        Stage current = Assembly;
        Clock::time_point start{}, last{};
        explicit Sample(PoseProfile* profile) : owner(profile)
        {
            if (owner) start = last = Clock::now();
            local.failed = 1;
        }
        void Switch(Stage next)
        {
            if (!owner) return;
            const auto now = Clock::now();
            local.stages[current].ns += std::chrono::duration_cast<std::chrono::nanoseconds>(now-last).count();
            last = now;
            current = next;
        }
        ~Sample()
        {
            if (!owner) return;
            Switch(Total);
            local.stages[Total].ns = std::chrono::duration_cast<std::chrono::nanoseconds>(last-start).count();
            std::lock_guard<std::mutex> lock(owner->guard);
            auto& out = owner->totals;
            for (int i = 0; i < Count; ++i)
                if (i == Total || local.stages[i].ns) out.stages[i].Add(local.stages[i].ns);
            out.failed += local.failed;
            out.joints += local.joints;
            out.worlds += local.worlds;
            out.transforms += local.transforms;
            out.parts += local.parts;
        }
    };
    // Nested scopes suspend their parent, keeping stage times exclusive.
    struct Scope
    {
        Sample& sample;
        Stage previous;
        Scope(Sample& s, Stage stage) : sample(s), previous(s.current) { sample.Switch(stage); }
        ~Scope() { sample.Switch(previous); }
    };

    void Report(std::ostream& out)
    {
        Counts snapshot;
        {
            std::lock_guard<std::mutex> lock(guard);
            snapshot = totals;
            totals = {};
        }
        if (!snapshot.stages[Total].calls) return;
        static constexpr const char* names[] = {"total","assembly","poseCache","nodeMap","channels",
            "equipment","meshCache","bodyBuild","gearBuild","replacementBuild","anchor","palette",
            "poseWait","meshWait","cacheLock","bindChannels","bindWait","poseCopy"};
        static_assert(sizeof(names)/sizeof(*names) == Count);
        out << " | poseProfileUs failed=" << snapshot.failed << " joints=" << snapshot.joints
            << " parts=" << snapshot.parts << " jointWorlds=" << snapshot.worlds
            << " jointTransforms=" << snapshot.transforms;
        for (int i = 0; i < Count; ++i)
        {
            const auto& m = snapshot.stages[i];
            if (m.calls) out << ' ' << names[i] << '=' << m.ns/1000.0 << '/' << m.ns/1000.0/m.calls
                             << '/' << m.peak/1000.0 << '/' << m.calls;
        }
    }
};

// A body and an animation can come from independent GLBs. Resolve the
// correspondence once, retaining only asset data and pose-relative indices.
struct AnimationBinding
{
    struct Channel
    {
        const cgltf_animation_sampler* sampler;
        size_t node;
        cgltf_animation_path_type path;
    };
    std::once_flag once;
    bool valid = false;
    std::vector<Channel> channels;

    bool Bind(const cgltf_data& model, const NodeIndex& names, const cgltf_animation& clip)
    {
        channels.reserve(clip.channels_count);
        for (size_t i = 0; i < clip.channels_count; ++i)
        {
            const auto& channel = clip.channels[i];
            const auto* source = channel.target_node;
            if (!source || !source->name || !channel.sampler ||
                !channel.sampler->input || !channel.sampler->output)
                return false;
            switch (channel.target_path)
            {
                case cgltf_animation_path_type_translation:
                case cgltf_animation_path_type_rotation:
                case cgltf_animation_path_type_scale: break;
                default: return false;
            }
            const auto match = names.find(source->name);
            if (match == names.end() || match->second == SIZE_MAX) return false;
            const auto& target = model.nodes[match->second];
            if (target.has_matrix || (source->parent == nullptr) != (target.parent == nullptr) ||
                (source->parent && (!source->parent->name || !target.parent->name ||
                 std::strcmp(source->parent->name, target.parent->name) != 0)))
                return false;
            channels.push_back({channel.sampler, match->second, channel.target_path});
        }
        return !channels.empty();
    }
};

XMMATRIX WorldMatrix(const cgltf_node& node)
{
    XMFLOAT4X4 matrix;
    cgltf_node_transform_world(&node, &matrix.m[0][0]);
    return XMLoadFloat4x4(&matrix);
}

struct BodyBindings
{
    size_t weaponNode = SIZE_MAX;
    XMFLOAT4X4 inverseWeaponRest{};
    std::once_flag once;
    NodeIndex names;
    std::map<const cgltf_animation*, AnimationBinding> clips;

    void Index(const cgltf_data& model)
    {
        names.reserve(model.nodes_count);
        for (size_t i = 0; i < model.nodes_count; ++i)
        {
            const auto& node = model.nodes[i];
            // Skinned objects may share a bone name. Ambiguous bones are invalid.
            if (!node.skin && node.name && *node.name)
            {
                auto entry = names.emplace(node.name, i);
                if (!entry.second) entry.first->second = SIZE_MAX;
            }
        }
        const auto weapon = names.find("weapon.r");
        if (weapon != names.end() && weapon->second != SIZE_MAX)
        {
            weaponNode = weapon->second;
            XMStoreFloat4x4(&inverseWeaponRest, XMMatrixInverse(nullptr, WorldMatrix(model.nodes[weaponNode])));
        }
    }
};

bool MakePose(PoseProfile::Sample& profile, const cgltf_data& model, const AnimationBinding& binding,
              float time, std::vector<cgltf_node>& pose)
{
    if (!binding.valid) return false;
    PoseProfile::Scope build(profile, PoseProfile::PoseCopy);
    pose.assign(model.nodes, model.nodes + model.nodes_count);
    for (auto& node : pose)
        if (node.parent) node.parent = &pose[node.parent - model.nodes];

    profile.Switch(PoseProfile::Channels);
    for (const auto& channel : binding.channels)
    {
        auto& target = pose[channel.node];
        const bool rotation = channel.path == cgltf_animation_path_type_rotation;
        float* property = rotation ? target.rotation :
            channel.path == cgltf_animation_path_type_translation ? target.translation : target.scale;
        if (!Sample(*channel.sampler, time, rotation, property)) return false;
    }
    return true;
}

const cgltf_node* FindNode(const PoseNodes& named, const char* name)
{
    const auto it = name ? named.names.find(name) : named.names.end();
    return it == named.names.end() || it->second == SIZE_MAX ? nullptr : named.nodes + it->second;
}

struct Pixel
{
    float depth;
    // Bit 16 suppresses outline only until the final sprite is packed.
    static constexpr UINT32 noOutline = 0x10000u;
    // Recolorable body pixels use bits 17..19 for the palette slot (1..4),
    // 20..21 for outline coverage and 22..30 for light in units of 1/64.
    // The low word retains the authored tint if the merc has no palette.
    UINT32 color : 31;
    UINT32 equipment : 1;

    Pixel(float z = -std::numeric_limits<float>::infinity(), UINT32 rgb = 0, bool gear = false)
        : depth(z), color(rgb), equipment(gear) {}
};

struct Image
{
    std::array<Pixel, imageSize * imageSize> pixels;
    int left = imageSize, top = imageSize, right = 0, bottom = 0;
};

void Pixelate(Image& image, float size)
{
    // Round absolute grid edges relative to the soldier, never the pose bounds.
    // Fractional sizes mix adjacent block widths without accumulating drift.
    struct Span { int first, end, sample; };
    const auto spans = [size](int first, int end, std::array<Span, imageSize>& out) {
        const auto edge = [size](int i) {
            return imageOrigin + static_cast<int>(std::round(i * size));
        };
        int i = static_cast<int>(std::floor((first - imageOrigin) / size));
        int left = edge(i);
        int count = 0;
        while (left < end)
        {
            const int right = edge(i + 1);
            if (right > first)
            {
                const int center = imageOrigin + static_cast<int>(std::floor((i + 0.5f) * size));
                const int lo = (std::max)(0, left);
                const int hi = (std::min)(imageSize, right);
                out[count++] = {lo, hi, std::clamp(center, lo, hi - 1)};
            }
            left = right;
            ++i;
        }
        return count;
    };
    std::array<Span, imageSize> columns, rows;
    const int width = spans(image.left, image.right, columns);
    const int height = spans(image.top, image.bottom, rows);
    const auto sample = [&](int x, int y) {
        return image.pixels[rows[y].sample * imageSize + columns[x].sample];
    };

    // Keep a visible pose if every sample misses a very small silhouette.
    bool hasSample = false;
    for (int y = 0; y < height && !hasSample; ++y)
        for (int x = 0; x < width && !hasSample; ++x)
            hasSample = std::isfinite(sample(x, y).depth);
    if (!hasSample)
        return;

    image.left = image.top = imageSize;
    image.right = image.bottom = 0;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
        {
            const auto pixel = sample(x, y);
            const auto& col = columns[x];
            const auto& span = rows[y];
            for (int row = span.first; row < span.end; ++row)
                std::fill_n(image.pixels.data() + row * imageSize + col.first, col.end - col.first, pixel);
            if (std::isfinite(pixel.depth))
            {
                image.left = (std::min)(image.left, col.first);
                image.top = (std::min)(image.top, span.first);
                image.right = (std::max)(image.right, col.end);
                image.bottom = (std::max)(image.bottom, span.end);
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
            std::fill_n(pixels.data() + y * imageSize + left, right - left, 0);
        left = top = imageSize;
        right = bottom = 0;
    }
};

using Rgb = std::array<float, 3>;
using PaletteRamp = std::array<UINT16, 256>;

// Assets and gear definitions live for the lifetime of the renderer.
// Body palettes are applied at blit time, so one equipped pose serves every
// merc wearing the same visuals, including requests already in flight.
struct SpriteKey
{
    const cgltf_data* model;
    const cgltf_animation* animation;
    unsigned direction;
    float time;
    std::vector<const Gear*> equipment;
    const HandModels* handDefaults = nullptr;
    bool base = false;
    bool needsAnchor = false;
    const ParticleGroup* effect = nullptr;

    ParticleSamples particle;

    ClipRange Range(Config& config) const { return config.Range(*animation); }

    SpriteKey Base() const
    {
        return {model, animation, direction, time, {}, handDefaults, true, needsAnchor, effect, particle};
    }

    bool operator==(const SpriteKey& other) const
    {
        return direction == other.direction && SamePose(other);
    }

    bool SamePose(const SpriteKey& other) const
    {
        return time == other.time && particle == other.particle && SameAppearance(other);
    }

    bool SameAppearance(const SpriteKey& other) const
    {
        return effect == other.effect && needsAnchor == other.needsAnchor && base == other.base && model == other.model && animation == other.animation &&
               handDefaults == other.handDefaults && equipment == other.equipment;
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
        if (key.effect) { mix(key.effect); for (auto sample : key.particle) mix(sample); }
        mix(key.needsAnchor);
        mix(key.base);
        mix(key.handDefaults);
        mix(key.model);
        mix(key.animation);
        mix(key.direction);
        mix(key.time);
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

    CroppedLayer() : left(imageSize), top(imageSize), right(0), bottom(0) {}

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

    // Absolute byte coordinates and length minus one cover the full 256px
    // canvas. Body runs retain every color/palette bit. Shadow runs are binary.
    static_assert(imageSize == 256);
    static constexpr bool mask = sizeof(T) == 1;
    static constexpr T emptyPixel = mask ? 0 : T(0x10000);
    bool compressed = false;

    size_t SavedBytes() const
    {
        return compressed ? (size_t(right-left)*(bottom-top) - pixels.capacity())*sizeof(T) : 0;
    }

    void Compress()
    {
        if (compressed || pixels.empty()) return;
        // Reuse temporary storage across a worker's sheet. Abort as soon as
        // the encoded stream could no longer beat the original rectangle.
        thread_local std::vector<T> scratch;
        if (scratch.size() < pixels.size()) scratch.resize(pixels.size());
        const auto* src = pixels.data();
        auto* dst = scratch.data();
        const int width = right-left;
        size_t used = 0;
        for (int y = top; y < bottom; ++y, src += width)
        {
            int x = 0;
            while (x < width)
            {
                while (x < width && src[x] == emptyPixel) ++x;
                if (x == width) break;
                const int start = x;
                while (x < width && src[x] != emptyPixel) ++x;
                const int length = x-start;
                if (used + (mask ? 3 : 1+length) >= pixels.size()) return;
                if constexpr (mask)
                {
                    dst[used++] = T(y);
                    dst[used++] = T(left+start);
                    dst[used++] = T(length-1);
                }
                else
                {
                    dst[used++] = T((y<<16) | ((left+start)<<8) | (length-1));
                    std::memcpy(dst+used, src+start, length*sizeof(T));
                    used += length;
                }
            }
        }
        std::vector<T> packed(dst, dst+used);
        if (packed.capacity() >= pixels.size()) return;
        pixels.swap(packed);
        compressed = true;
    }

    // Clip directly against the cached runs. No temporary decoded image.
    template<class Draw>
    void Visit(int x, int y, int x0, int y0, int x1, int y1, Draw draw) const
    {
        if (x0 >= x1 || y0 >= y1 || pixels.empty()) return;
        const auto* src = pixels.data();
        if (!compressed)
        {
            for (int py = y0; py < y1; ++py)
            {
                const auto* row = src + (py-y-top)*(right-left) + (x0-x-left);
                for (int px = x0; px < x1; ++px, ++row)
                    if (*row != emptyPixel) draw(px, py, *row);
            }
            return;
        }
        const auto* end = src + pixels.size();
        while (src < end)
        {
            int py, start, length;
            if constexpr (mask)
            {
                py = y + *src++;
                start = x + *src++;
                length = 1 + *src++;
            }
            else
            {
                const auto header = *src++;
                py = y + int(header>>16);
                start = x + int((header>>8)&255);
                length = 1 + int(header&255);
            }
            if (py >= y1) break;
            if (py >= y0)
            {
                const int stop = (std::min)(start+length, x1);
                for (int px = (std::max)(start, x0); px < stop; ++px)
                {
                    if constexpr (mask) draw(px, py, T(1));
                    else draw(px, py, src[px-start]);
                }
            }
            if constexpr (!mask) src += length;
        }
    }
};

struct FlashAnchor
{
    XMFLOAT3 tip{}, axis{};
    float scale = 0;
};

struct RenderedSprite
{
    float sampleTime = 0;
    FlashAnchor flash;
    // All 65536 packed colors are valid, including black. Keep coverage separately from RGB.
    static constexpr UINT32 transparent = CroppedLayer<UINT32>::emptyPixel;
    void Compress() { body.Compress(); shadow.Compress(); }
    size_t SavedBytes() const { return body.SavedBytes() + shadow.SavedBytes(); }
    CroppedLayer<UINT32> body;
    CroppedLayer<UINT8> shadow;
    std::shared_ptr<const CroppedLayer<UINT32>> ground;

    RenderedSprite() = default;
    RenderedSprite(const Image& image, const ShadowMask& mask)
        : body(image, [](const Pixel& p) { return std::isfinite(p.depth) ? (p.color & ~Pixel::noOutline) : transparent; }),
          shadow(mask, [](UINT8 value) { return value; }) {}

    size_t Bytes() const
    {
        return body.pixels.capacity() * sizeof(UINT32) + shadow.pixels.capacity() +
            (ground ? sizeof(*ground) + ground->pixels.capacity()*sizeof(UINT32) : 0);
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
        unsigned uses = 0;
        UINT32 lastUse = 0;
    };
    // unordered_map keeps key addresses stable across rehashes.
    std::unordered_map<SpriteKey, Entry, SpriteHash> entries;
    Recency recency;
    // Keep an ordered view of the existing keys. LRU touches and worker
    // completion order must not decide which pose a cache miss displays.
    struct PoseOrder
    {
        bool operator()(const SpriteKey* a, const SpriteKey* b) const
        {
            if (a->animation != b->animation)
                return std::less<const cgltf_animation*>{}(a->animation, b->animation);
            if (a->model != b->model)
                return std::less<const cgltf_data*>{}(a->model, b->model);
            if (a->direction != b->direction)
                return a->direction < b->direction;
            if (a->effect != b->effect)
                return std::less<const ParticleGroup*>{}(a->effect, b->effect);
            if (a->needsAnchor != b->needsAnchor)
                return a->needsAnchor < b->needsAnchor;
            if (a->handDefaults != b->handDefaults)
                return std::less<const HandModels*>{}(a->handDefaults, b->handDefaults);
            if (a->equipment != b->equipment)
                return std::lexicographical_compare(a->equipment.begin(), a->equipment.end(),
                    b->equipment.begin(), b->equipment.end(), std::less<const Gear*>{});
            if (a->time != b->time) return a->time < b->time;
            return a->particle < b->particle;
        }
    };
    using Timeline = std::set<const SpriteKey*, PoseOrder>;
    Timeline poses, basePoses;
    // Shared silhouettes are protected from ordinary sprite LRU churn.
    std::unordered_map<SpriteKey, RenderedSprite, SpriteHash> bases;
    size_t baseBytes = 0, saved = 0, baseSaved = 0;
    size_t used = 0;
    size_t budget;
    std::optional<RenderedSprite> uncached;

public:
    size_t evictions = 0, staleEvictions = 0;
    std::map<unsigned, std::vector<const Gear*>> outfits;

    // Animation, stance and facing are deliberately absent. Keep empty-hand
    // variants of a worn outfit even when its owner picks something up.
    bool Current(const SpriteKey& key) const
    {
        if (outfits.empty()) return true;
        const auto held = [](const Gear* gear) {
            return gear->slot == HANDPOS || gear->slot == SECONDHANDPOS;
        };
        const bool empty = std::none_of(key.equipment.begin(), key.equipment.end(), held);
        for (const auto& pair : outfits)
        {
            if (pair.second == key.equipment) return true;
            if (!empty) continue;
            auto next = key.equipment.begin();
            bool match = true;
            for (auto gear : pair.second)
                if (!held(gear) && (next == key.equipment.end() || *next++ != gear))
                {
                    match = false;
                    break;
                }
            if (match && next == key.equipment.end()) return true;
        }
        return false;
    }

    // Bound work per eviction regardless of cache size. Age eventually
    // outweighs frequency so once-popular frames cannot stay pinned.
    bool Evict(bool speculative)
    {
        auto victim = entries.end();
        int best = -10000;
        bool stale = false;
        int age = 48;
        for (auto it = recency.rbegin(); it != recency.rend() && age; ++it, --age)
        {
            auto candidate = entries.find(**it);
            const auto& entry = candidate->second;
            const auto elapsed = UINT32(guiGameCycleCounter - entry.lastUse);
            const bool recent = entry.uses && elapsed < 30;
            if (recent && speculative) continue;
            const bool obsolete = !Current(candidate->first);
            const int score = age + (obsolete ? 100 : 0) - (recent ? 300 : 0)
                - (elapsed < 500 ? static_cast<int>(entry.uses) : 0);
            if (score > best)
            {
                best = score;
                victim = candidate;
                stale = obsolete;
            }
        }
        if (victim == entries.end()) return false;
        ++evictions;
        staleEvictions += stale;
        saved -= victim->second.sprite.SavedBytes();
        used -= victim->second.bytes;
        poses.erase(&victim->first);
        recency.erase(victim->second.position);
        entries.erase(victim);
        return true;
    }
    struct Profile
    {
        size_t duplicates = 0, rehashes = 0;
        double hashMs = 0, rehashMs = 0, poseMs = 0, lruMs = 0, evictionMs = 0;
    };

    // MSVC stores two list iterators per bucket. Charge the initial tables
    // up front and retain a per-node allowance for later growth.
    size_t reservedBytes = 0;
    void Reserve()
    {
        if (budget)
        {
            entries.reserve(budget / 2048);
            bases.reserve(budget / 8192);
        }
        reservedBytes = budget ? 2 * sizeof(void*) * (entries.bucket_count() + bases.bucket_count()) : 0;
        used = reservedBytes;
    }

    void Report(std::ostream& out, const Profile& profile) const
    {
        out << " spriteEntries=" << entries.size() << " baseEntries=" << bases.size()
            << " spriteBuckets=" << entries.bucket_count() << " baseBuckets=" << bases.bucket_count()
            << " reservedBucketKiB=" << reservedBytes / 1024
            << " spriteRehashes=" << profile.rehashes << " duplicateSprites=" << profile.duplicates
            << " hashInsertMs=" << profile.hashMs << " rehashMs=" << profile.rehashMs
            << " poseIndexMs=" << profile.poseMs << " lruInsertMs=" << profile.lruMs
            << " evictionMs=" << profile.evictionMs;
    }

    explicit SpriteCache(size_t bytes) : budget(bytes) { Reserve(); }

    void Reset(size_t bytes)
    {
        ClearBases();
        poses.clear();
        recency.clear();
        // clear() alone retains buckets when a settings reload shrinks the budget.
        entries = decltype(entries){};
        bases = decltype(bases){};
        uncached.reset();
        saved = used = 0;
        budget = bytes;
        Reserve();
    }

    void ClearBases()
    {
        basePoses.clear();
        bases.clear();
        saved -= baseSaved;
        baseSaved = 0;
        used -= baseBytes;
        baseBytes = 0;
    }

    size_t SavedBytes() const { return saved; }
    size_t BaseCount() const { return bases.size(); }
    size_t Count() const { return entries.size() + bases.size(); }
    size_t UsedBytes() const { return used; }
    size_t BudgetBytes() const { return budget; }

    const RenderedSprite* Find(const SpriteKey& key)
    {
        if (key.base)
        {
            const auto found = bases.find(key);
            return found == bases.end() ? nullptr : &found->second;
        }
        const auto found = entries.find(key);
        if (found == entries.end())
            return nullptr;
        auto& entry = found->second;
        if (!entry.uses || entry.lastUse != guiGameCycleCounter)
            entry.uses = (std::min)(entry.uses + 1, 24u);
        entry.lastUse = guiGameCycleCounter;
        recency.splice(recency.begin(), recency, found->second.position);
        return &found->second.sprite;
    }

    const RenderedSprite* Compatible(const SpriteKey& key)
    {
        const auto& timeline = key.base ? basePoses : poses;
        const auto next = timeline.upper_bound(&key);
        const auto matches = [&](const SpriteKey* other) {
            return other->direction == key.direction && other->SameAppearance(key);
        };
        // Hold the most recent earlier sample. At a cold start or loop
        // boundary, the earliest available pose can cover a missing first.
        if (next != timeline.begin())
        {
            const auto* earlier = *std::prev(next);
            if (matches(earlier))
                return Find(*earlier);
        }
        return next != timeline.end() && matches(*next) ? Find(**next) : nullptr;
    }

    bool Contains(const SpriteKey& key) const
    {
        return key.base ? bases.count(key) != 0 : entries.find(key) != entries.end();
    }

    const RenderedSprite* Store(const SpriteKey& key, RenderedSprite sprite, bool speculative = false,
                                bool prediction = false, Profile* profile = nullptr)
    {
        using Clock = std::chrono::steady_clock;
        auto mark = profile ? Clock::now() : Clock::time_point{};
        const auto elapsed = [&]() {
            const auto now = Clock::now();
            const auto ms = std::chrono::duration<double, std::milli>(now - mark).count();
            mark = now;
            return ms;
        };
        // The map copies the equipment vector only on a successful insertion.
        const size_t bytes = sizeof(SpriteKey) + sizeof(Entry) + 18 * sizeof(void*) +
                             key.equipment.size() * sizeof(const Gear*) + sprite.Bytes();
        sprite.sampleTime = key.time;
        const bool baseFull = key.base && baseBytes + bytes > budget / 4;
        if (baseFull || used + bytes > budget)
        {
            // A duplicate must never evict another sprite or change its own recency.
            if (Contains(key))
            {
                if (profile) ++profile->duplicates;
                return key.base ? &bases.at(key) : &entries.at(key).sprite;
            }
            if (baseFull) return nullptr;
            if (bytes + baseBytes + reservedBytes > budget)
                return speculative ? nullptr : &uncached.emplace(std::move(sprite));
            if (speculative && !prediction) return nullptr;
            const size_t target = budget - (std::min)(budget / 100, size_t{16384});
            if (profile) mark = Clock::now();
            while (used + bytes > target && !entries.empty())
                if (!Evict(speculative)) break;
            if (profile) profile->evictionMs += elapsed();
            if (used + bytes > budget) return nullptr;
        }

        const auto recordHash = [&](size_t before, size_t after, bool inserted) {
            const double ms = elapsed();
            profile->hashMs += ms;
            if (!inserted) ++profile->duplicates;
            if (before != after)
            {
                ++profile->rehashes;
                profile->rehashMs += ms;
            }
        };
        if (profile) mark = Clock::now();
        if (key.base)
        {
            const auto buckets = bases.bucket_count();
            auto result = bases.try_emplace(key, std::move(sprite));
            if (profile) recordHash(buckets, bases.bucket_count(), result.second);
            if (result.second)
            {
                basePoses.insert(&result.first->first);
                if (profile) profile->poseMs += elapsed();
                used += bytes;
                baseBytes += bytes;
                const auto compressed = result.first->second.SavedBytes();
                saved += compressed;
                baseSaved += compressed;
            }
            return &result.first->second;
        }
        const auto buckets = entries.bucket_count();
        auto result = entries.try_emplace(key, Entry{std::move(sprite), recency.end(), bytes});
        if (profile) recordHash(buckets, entries.bucket_count(), result.second);
        auto inserted = result.first;
        if (!result.second) return &inserted->second.sprite;
        poses.insert(&inserted->first);
        if (profile) profile->poseMs += elapsed();
        const auto position = speculative && !prediction ? recency.end() : recency.begin();
        inserted->second.position = recency.insert(position, &inserted->first);
        if (profile) profile->lruMs += elapsed();
        saved += inserted->second.sprite.SavedBytes();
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

unsigned BodySlot(const cgltf_material* material)
{
    if (!material || !material->name)
        return 0;
    const auto* name = material->name;
    if (_stricmp(name, "pants") == 0)
        return 1;
    if (_stricmp(name, "shirt") == 0 || _stricmp(name, "vest") == 0)
        return 2;
    if (IsSkinMaterial(material))
        return 3;
    return _stricmp(name, "hair") == 0 ? 4 : 0;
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

std::array<UINT8, 256> MakeOutlineRamp(OutlineMode mode, float coverage)
{
    // FullBodyGroup Darken color in the Photobooth compositor, in linear RGB.
    constexpr float outlineGray = 0.01639115f;
    std::array<UINT8, 256> ramp{};
    for (size_t i = 0; i < ramp.size(); ++i)
    {
        const float display = i / 255.f;
        const float linear = display <= 0.04045f
            ? display / 12.92f : std::pow((display + 0.055f) / 1.055f, 2.4f);
        // Blending toward black scales all linear RGB channels by the same factor.
        const float target = mode == OutlineMode::Multiply ? 0.f : (std::min)(outlineGray, linear);
        const float darkened = linear + coverage * (target - linear);
        ramp[i] = static_cast<UINT8>(std::lround(DisplayColor(darkened) * 255.f));
    }
    return ramp;
}

UINT16 OutlineColor(UINT16 color, const std::array<UINT8, 256>& ramp)
{
    const auto rgb = GetRGBColor(color);
    return Get16BPPColor(FROMRGB(ramp[SGPGetRValue(rgb)], ramp[SGPGetGValue(rgb)], ramp[SGPGetBValue(rgb)]));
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
            if (std::isfinite(pixel.depth) && !(pixel.color & Pixel::noOutline))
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
            if (pixel.color >> 17)
                pixel.color |= (depth <= width ? 1u : 2u) << 20;
            else
                pixel.color = OutlineColor(static_cast<UINT16>(pixel.color), ramp);
        }
}

// Screen coordinates are clipped before conversion to avoid overflowing
// integer bounds on off-screen geometry. Include exact half-pixel ties.
struct PixelRange
{
    int first, end;

    PixelRange(float a, float b, float c, int limit)
    {
        float low = a < b ? a : b;
        float high = a > b ? a : b;
        if (c < low) low = c;
        if (c > high) high = c;
        first = low <= 0.5f ? 0 : low > limit ? limit : static_cast<int>(low);
        if (first < limit && first + 0.5f < low)
            ++first;
        end = high >= limit ? limit : high < 0.5f ? 0 : static_cast<int>(high + 0.5f);
    }
};

template<class Visit>
void VisitTrianglePixels(const XMFLOAT3& a, const XMFLOAT3& b, const XMFLOAT3& c, Visit visit, int limit = imageSize)
{
    const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    if (!std::isfinite(area) || (area > -0.001f && area < 0.001f))
        return;
    const PixelRange xs(a.x, b.x, c.x, limit);
    if (xs.first >= xs.end)
        return;
    const PixelRange ys(a.y, b.y, c.y, limit);
    if (ys.first >= ys.end)
        return;

    const float dxBC = c.x - b.x, dyBC = c.y - b.y;
    const float dxCA = a.x - c.x, dyCA = a.y - c.y;
    for (int y = ys.first; y < ys.end; ++y)
    {
        const float rowBC = dxBC * (y + 0.5f - b.y);
        const float rowCA = dxCA * (y + 0.5f - c.y);
        for (int x = xs.first; x < xs.end; ++x)
        {
            const float wa = (rowBC - dyBC * (x + 0.5f - b.x)) / area;
            const float wb = (rowCA - dyCA * (x + 0.5f - c.x)) / area;
            const float wc = 1.f - wa - wb;
            if (wa >= 0 && wb >= 0 && wc >= 0)
                visit(x, y, wa, wb, wc);
        }
    }
}

struct TriangleTexture
{
    PixelLease image;
    const cgltf_sampler* sampler = nullptr;
    const XMFLOAT2* uv = nullptr;
    float alphaCutoff = 0.f;
    const float* alpha = nullptr;
    const size_t* indices = nullptr;

    const Texel& Sample(float a, float b, float c) const
    {
        const auto& p = uv[indices[0]];
        const auto& q = uv[indices[1]];
        const auto& r = uv[indices[2]];
        return image->Sample(a * p.x + b * q.x + c * r.x, a * p.y + b * q.y + c * r.y, sampler);
    }

    bool Covers(const Texel& texel, float a, float b, float c) const
    {
        return alphaCutoff <= 0.f || texel[3] / 255.f *
            (a * alpha[indices[0]] + b * alpha[indices[1]] + c * alpha[indices[2]]) >= alphaCutoff;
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

// Temporary per-facing depth data. Only the finished sprite goes into the cache.
struct SunDepth
{
    std::vector<XMFLOAT3> projected;
    std::vector<float> depth;

    float Blocked(const SpriteLighting& light, const XMFLOAT3* points, const size_t* tri,
                  float a, float b, float c) const
    {
        const auto& p = points[tri[0]];
        const auto& q = points[tri[1]];
        const auto& r = points[tri[2]];
        const int x = static_cast<int>(a * p.x + b * q.x + c * r.x);
        const int y = static_cast<int>(a * p.y + b * q.y + c * r.y);
        const int size = light.mapSize;
        if (x < 1 || y < 1 || x >= size - 1 || y >= size - 1)
            return 0;
        const float z = a * p.z + b * q.z + c * r.z + light.bias;
        const float* center = &depth[y * size + x];
        const float hard = *center > z ? 1.f : 0.f;
        if (!light.softness)
            return hard;
        // Filter comparisons rather than averaging depths across unrelated surfaces.
        float sum = 0;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx)
                sum += center[dy * size + dx] > z ? 1.f : 0.f;
        return hard + (sum / 9.f - hard) * light.softness;
    }
};

struct TriangleLight
{
    const SpriteLighting& settings;
    const SunDepth& sun;
    const XMFLOAT3* projected;
    const XMFLOAT2* contributions;
    const size_t* indices;

    XMFLOAT2 Sample(float a, float b, float c) const
    {
        const auto& p = contributions[indices[0]];
        const auto& q = contributions[indices[1]];
        const auto& r = contributions[indices[2]];
        float direct = a * p.x + b * q.x + c * r.x;
        if (projected && direct > 0 && settings.occlusion > 0)
            direct *= 1.f - settings.occlusion * sun.Blocked(settings, projected, indices, a, b, c);
        return settings.Evaluate(direct + a * p.y + b * q.y + c * r.y);
    }
};

void RasterTriangle(Image& image, const XMFLOAT3& a, const XMFLOAT3& b,
                    const XMFLOAT3& c, UINT16 color, const Rgb* colors, const size_t* indices,
                    const TriangleTexture* texture, const TriangleLight* lighting, bool equipment, unsigned slot, bool outline)
{
    VisitTrianglePixels(a, b, c, [&](int x, int y, float wa, float wb, float wc) {
            const float z = a.z * wa + b.z * wb + c.z * wc;
            auto& pixel = image.pixels[y * imageSize + x];
            if (z <= pixel.depth)
                return;
            UINT32 shaded = color;
            if (slot)
            {
                if (texture && !texture->Covers(texture->Sample(wa, wb, wc), wa, wb, wc)) return;
                const float light = lighting ? lighting->Sample(wa, wb, wc).y : 1.f;
                const auto level = static_cast<UINT32>(std::lround(std::clamp(light * 64.f, 0.f, 511.f)));
                shaded |= (slot << 17) | (level << 22);
            }
            else if (colors)
            {
                Rgb interpolated{};
                for (size_t component = 0; component < interpolated.size(); ++component)
                    interpolated[component] = wa * colors[indices[0]][component] + wb * colors[indices[1]][component] +
                                              wc * colors[indices[2]][component];
                if (lighting)
                {
                    const auto light = lighting->Sample(wa, wb, wc);
                    for (auto& channel : interpolated)
                        channel *= texture ? light.x : light.y;
                }
                if (texture)
                {
                    const auto& texel = texture->Sample(wa, wb, wc);
                    if (!texture->Covers(texel, wa, wb, wc))
                        return;
                    for (size_t i = 0; i < interpolated.size(); ++i)
                        interpolated[i] = TextureChannel(texel[i], interpolated[i]);
                }
                shaded = PackColor(interpolated);
            }
            pixel = {z, outline ? shaded : shaded | Pixel::noOutline, equipment};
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

// Model-space geometry is independent of the facing and the soldier palette.
struct SkinInfluence
{
    XMUINT4 joints{};
    XMFLOAT4 weights{};
};
struct SkinMatrix
{
    XMFLOAT4X4 position, normal;
};
struct BindJoint
{
    size_t node;
    XMFLOAT4X4 inverse;
};
// One table per (body, animation, sample time). Meshes use different
// compact indices, so index by the resolved skeleton node. Equal node
// names alone cannot identify a skin transform across independent exports.
struct JointTable
{
    struct Node
    {
        XMFLOAT4X4 world;
        size_t first = 0; // One-based chain of inverse-bind variants.
    };
    struct Variant
    {
        XMFLOAT4X4 inverse;
        SkinMatrix matrix;
        size_t next;
    };
    mutable std::mutex guard;
    mutable std::vector<Node> nodes;
    mutable std::vector<Variant> variants;

    size_t Bytes() const
    {
        return sizeof(*this) + nodes.capacity()*sizeof(Node) + variants.capacity()*sizeof(Variant);
    }

    // Caller holds guard for one palette. Copy the result before the next
    // lookup, which may grow variants. No pointers into pose or mesh storage.
    const SkinMatrix& Resolve(const BindJoint& bone, const cgltf_node* pose, PoseProfile::Counts& stats) const
    {
        auto& node = nodes[bone.node];
        for (size_t i = node.first; i; )
        {
            const auto& entry = variants[i-1];
            if (!std::memcmp(&entry.inverse, &bone.inverse, sizeof(XMFLOAT4X4)))
                return entry.matrix;
            i = entry.next;
        }
        if (!node.first)
        {
            XMStoreFloat4x4(&node.world, WorldMatrix(pose[bone.node]));
            ++stats.worlds;
        }
        auto& entry = variants.emplace_back();
        entry.inverse = bone.inverse;
        entry.next = node.first;
        node.first = variants.size();
        const auto transform = XMLoadFloat4x4(&bone.inverse) * XMLoadFloat4x4(&node.world);
        XMStoreFloat4x4(&entry.matrix.position, transform);
        XMStoreFloat4x4(&entry.matrix.normal, XMMatrixTranspose(XMMatrixInverse(nullptr, transform)));
        ++stats.transforms;
        return entry.matrix;
    }
};

struct PosedPart
{
    // Geometry can be evicted while the GPU still holds its buffers. Never
    // identify a new primitive by a recycled CPU address.
    static uint64_t NextId()
    {
        static std::atomic<uint64_t> serial{0};
        return serial.fetch_add(1, std::memory_order_relaxed);
    }
    uint64_t uploadId = NextId();
    std::vector<SkinInfluence> influences;
    std::vector<BindJoint> bones;
    size_t nodeIndex = 0;
    std::vector<XMFLOAT3> positions, normals;
    std::vector<XMFLOAT2> uvs;
    std::vector<float> alphas;
    std::vector<Rgb> colors;
    std::vector<size_t> indices;
    const Texture* texture = nullptr;
    const cgltf_sampler* sampler = nullptr;
    float alphaCutoff = 0;
    UINT16 color = 0;
    unsigned slot = 0;
    bool equipment = false;
    bool castShadow = true, outline = true;
};

struct PosedMesh
{
    std::vector<PosedPart> parts;

    size_t Bytes() const
    {
        size_t bytes = sizeof(*this) + parts.capacity() * sizeof(PosedPart);
        for (const auto& part : parts)
            bytes += part.influences.capacity() * sizeof(SkinInfluence) + part.bones.capacity() * sizeof(BindJoint) +
                     (part.positions.capacity() + part.normals.capacity()) * sizeof(XMFLOAT3) +
                     part.uvs.capacity() * sizeof(XMFLOAT2) + part.alphas.capacity() * sizeof(float) +
                     part.colors.capacity() * sizeof(Rgb) + part.indices.capacity() * sizeof(size_t);
        return bytes;
    }
};

// Keep the full assembled draw order, including replacement layers. Meshes
// outlive cache eviction while a renderer or a pending turn still uses them.
struct PosedFrame
{
    FlashAnchor flash;
    std::vector<std::shared_ptr<const PosedMesh>> meshes;
    std::vector<const PosedPart*> parts;
    std::vector<SkinMatrix> palette;
    std::vector<UINT> offsets;

    // A prediction row uses the same facing in every cell. Each pose has
    // independent joint indices, geometry lifetime and muzzle anchor.
    unsigned viewsPerPose = 1;
    std::vector<unsigned> cells;
    std::vector<FlashAnchor> anchors;

    void AppendPose(const PosedFrame& pose)
    {
        const auto base = static_cast<UINT>(palette.size());
        for (auto offset : pose.offsets) offsets.push_back(base + offset);
        palette.insert(palette.end(), pose.palette.begin(), pose.palette.end());
        meshes.insert(meshes.end(), pose.meshes.begin(), pose.meshes.end());
        parts.insert(parts.end(), pose.parts.begin(), pose.parts.end());
        cells.insert(cells.end(), pose.parts.size(), static_cast<unsigned>(anchors.size()));
        anchors.push_back(pose.flash);
    }

    void BuildPalette(const std::vector<cgltf_node>& pose, const JointTable& table, PoseProfile::Counts& stats)
    {
        // Preserve the contiguous primitive ranges used by both resident
        // and streamed skinning, including repeated slots in prediction rows.
        size_t count = 0;
        for (const auto* part : parts) count += part->bones.size();
        palette.reserve(count);
        offsets.reserve(parts.size());
        for (const auto* part : parts)
        {
            offsets.push_back(static_cast<UINT>(palette.size()));
            for (const auto& bone : part->bones)
                palette.push_back(table.Resolve(bone, pose.data(), stats));
        }
    }

    void Append(const std::shared_ptr<const PosedMesh>& mesh)
    {
        meshes.push_back(mesh);
        for (const auto& part : mesh->parts) parts.push_back(&part);
    }

    size_t Bytes() const
    {
        size_t bytes = sizeof(*this) + parts.capacity() * sizeof(const PosedPart*) +
                       meshes.capacity() * sizeof(std::shared_ptr<const PosedMesh>);
        bytes += palette.capacity()*sizeof(SkinMatrix) + offsets.capacity()*sizeof(UINT);
        for (const auto& mesh : meshes) bytes += mesh->Bytes();
        return bytes;
    }
};

struct SkeletonPose
{
    std::vector<cgltf_node> nodes;
    const BodyBindings* bindings = nullptr; // Owned by this SharedPreparation generation.

    size_t Bytes() const { return sizeof(*this) + nodes.capacity()*sizeof(cgltf_node); }
};

// One producer per key. Waiters share the result, while unrelated poses and
// meshes can be built in parallel. Only completed entries are on the LRU.
template<class Key, class Value>
class PreparationCache
{
    using Order = std::list<Key>;
    struct Entry
    {
        std::once_flag once;
        std::shared_ptr<const Value> value;
        size_t bytes = 0;
        typename Order::iterator position;
    };
    std::mutex guard;
    Order recent;
    std::map<Key, std::shared_ptr<Entry>> entries;
    const size_t budget;
    size_t used = 0, hits = 0, misses = 0, evictions = 0;

    void Trim()
    {
        while (used > budget)
        {
            const auto oldest = entries.find(recent.back());
            used -= oldest->second->bytes;
            entries.erase(oldest);
            recent.pop_back();
            ++evictions;
        }
    }

public:
    explicit PreparationCache(size_t bytes) : budget(bytes) {}

    // A later outfit may add inverse-bind variants. Only charge growth
    // to the same live entry, never to a replacement for an evicted key.
    void ChargeGrowth(const Key& key, const Value& value, size_t delta)
    {
        if (!budget || !delta) return;
        std::lock_guard<std::mutex> lock(guard);
        const auto entry = entries.find(key);
        if (entry == entries.end() || entry->second->value.get() != &value) return;
        entry->second->bytes += delta;
        used += delta;
        Trim();
    }

    template<class Build>
    std::shared_ptr<const Value> Get(const Key& key, PoseProfile::Sample& profile, Build build)
    {
        constexpr bool skeleton = std::is_same_v<Value, SkeletonPose>;
        constexpr bool joints = std::is_same_v<Value, JointTable>;
        PoseProfile::Scope lookup(profile, joints ? PoseProfile::Palette :
                                  skeleton ? PoseProfile::SkeletonCache : PoseProfile::MeshCache);
        const auto acquire = [&]() {
            PoseProfile::Scope waiting(profile, PoseProfile::LockWait);
            return std::unique_lock<std::mutex>(guard);
        };
        const auto create = [&]() -> std::shared_ptr<const Value> {
            auto result = std::make_shared<Value>();
            return build(*result) ? result : nullptr;
        };
        if (!budget) return create();

        std::shared_ptr<Entry> entry;
        {
            auto lock = acquire();
            const auto found = entries.find(key);
            if (found != entries.end())
            {
                ++hits;
                entry = found->second;
                if (entry->bytes)
                {
                    recent.splice(recent.begin(), recent, entry->position);
                    return entry->value;
                }
            }
            else
            {
                ++misses;
                entry = std::make_shared<Entry>();
                entries.emplace(key, entry);
            }
        }
        // The first thread reaching call_once can differ from the thread
        // that inserted the entry. Charge only non-producers for sharing it.
        bool producer = false;
        profile.Switch(profile.current); // Start a fresh interval for call_once.
        std::call_once(entry->once, [&] {
            producer = true;
            auto value = create();
            const size_t bytes = value ? value->Bytes() + sizeof(Entry) + 2 * sizeof(Key) + 96 : 0;
            auto lock = acquire();
            entry->value = std::move(value);
            if (!bytes || bytes > budget)
            {
                entries.erase(key);
                return;
            }
            recent.push_front(key);
            entry->position = recent.begin();
            entry->bytes = bytes;
            used += bytes;
            Trim();
        });
        if (!producer && profile.owner && !joints)
            profile.current = skeleton ? PoseProfile::PoseWait : PoseProfile::MeshWait;
        return entry->value;
    }

    void Report(std::ostream& out, const char* name)
    {
        std::lock_guard<std::mutex> lock(guard);
        out << ' ' << name << "Hits=" << hits << ' ' << name << "Misses=" << misses
            << ' ' << name << "Evictions=" << evictions << ' ' << name << "KiB=" << used / 1024;
        // Only completed entries are charged to the LRU. Exclude builds in flight.
        if constexpr (std::is_same_v<Value, SkeletonPose>)
            out << " poseEntries=" << recent.size() << " poseBudgetKiB=" << budget / 1024;
        hits = misses = evictions = 0;
    }
};

struct SharedPreparation
{
    using PoseKey = std::tuple<uintptr_t, uintptr_t, float>;
    using MeshKey = std::tuple<PoseKey, uintptr_t, uintptr_t, bool>;
    // Stable map entries live until sector reset or settings reload. Workers
    // hold the generation, and GLB assets outlive it. Never store posed nodes.
    std::mutex bindingGuard;
    std::map<const cgltf_data*, BodyBindings> bodies;
    PoseProfile profile;
    PreparationCache<PoseKey, SkeletonPose> poses;
    PreparationCache<PoseKey, JointTable> joints;
    PreparationCache<MeshKey, PosedMesh> geometry;

    explicit SharedPreparation(const RenderSettings& cfg)
        : poses(cfg.poseCacheBytes), joints(cfg.jointCacheBytes), geometry(cfg.geometryCacheBytes) {}

    bool Evaluate(PoseProfile::Sample& sample, const SpriteKey& key, SkeletonPose& result)
    {
        BodyBindings* body;
        AnimationBinding* binding;
        {
            PoseProfile::Scope wait(sample, PoseProfile::LockWait);
            std::lock_guard<std::mutex> lock(bindingGuard);
            body = &bodies[key.model];
            binding = &body->clips[key.animation];
        }
        {
            PoseProfile::Scope wait(sample, PoseProfile::BindWait);
            std::call_once(body->once, [&] {
                PoseProfile::Scope index(sample, PoseProfile::NodeMap);
                body->Index(*key.model);
            });
            std::call_once(binding->once, [&] {
                PoseProfile::Scope bind(sample, PoseProfile::Binding);
                binding->valid = binding->Bind(*key.model, body->names, *key.animation);
            });
        }
        result.bindings = body;
        return MakePose(sample, *key.model, *binding, key.time, result.nodes);
    }

    void Report(std::ostream& out)
    {
        poses.Report(out, "pose");
        joints.Report(out, "joint");
        geometry.Report(out, "geometry");
        profile.Report(out);
    }
};

template<class Sources>
bool PrepareMesh(PosedMesh& frame, const cgltf_data& asset, const cgltf_node* meshNodes,
                 const PoseNodes* bodyJoints, const XMMATRIX* socket,
                 Sources& config, bool body, bool forceRigid = false, const cgltf_node* bindPose = nullptr,
                 const cgltf_node* morphNode = nullptr, const float* morphWeights = nullptr)
{
    bool hasMesh = false;
    // Body parts often share the same skin. Resolve each weighted joint once per pose.
    const cgltf_skin* activeSkin = nullptr;
    std::vector<XMMATRIX> joints, jointNormals;
    std::vector<UINT8> ready;
    for (size_t meshIndex = 0; meshIndex < asset.nodes_count; ++meshIndex)
    {
        const auto& node = meshNodes[meshIndex];
        if (morphNode && morphNode != &node) continue;
        if (!node.mesh)
            continue;
        const bool skinned = node.skin && !forceRigid;
        if (skinned == (socket != nullptr))
            continue;
        const auto rigidTransform = socket ? WorldMatrix(node) * *socket : XMMatrixIdentity();
        const auto rigidNormal = socket && !config.lights.empty()
            ? XMMatrixTranspose(XMMatrixInverse(nullptr, rigidTransform)) : XMMatrixIdentity();
        if (skinned && node.skin != activeSkin)
        {
            activeSkin = node.skin;
            ready.assign(activeSkin->joints_count, 0);
            joints.resize(activeSkin->joints_count);
            if (!config.lights.empty())
                jointNormals.resize(activeSkin->joints_count);
        }
        const auto resolveJoint = [&](size_t index) {
            XMFLOAT4X4 inverseBind;
            XMStoreFloat4x4(&inverseBind, XMMatrixIdentity());
            if (node.skin->inverse_bind_matrices &&
                !cgltf_accessor_read_float(node.skin->inverse_bind_matrices, index, &inverseBind.m[0][0], 16))
                return false;
            const auto* source = node.skin->joints[index];
            const auto* joint = bodyJoints ? FindNode(*bodyJoints, source->name) : &meshNodes[source - asset.nodes];
            if (!joint)
                return false;
            joints[index] = XMLoadFloat4x4(&inverseBind) * WorldMatrix(*joint);
            if (!config.lights.empty())
                jointNormals[index] = XMMatrixTranspose(XMMatrixInverse(nullptr, joints[index]));
            ready[index] = 1;
            return true;
        };

        for (size_t i = 0; i < node.mesh->primitives_count; ++i)
        {
            const auto& primitive = node.mesh->primitives[i];
            const auto* positions = Attribute(primitive, cgltf_attribute_type_position);
            const auto* jointIndices = Attribute(primitive, cgltf_attribute_type_joints);
            const auto* weights = Attribute(primitive, cgltf_attribute_type_weights);
            // Loose points have no reliable semantic identity in glTF.
            if (primitive.type == cgltf_primitive_type_points)
                continue;
            if (primitive.type != cgltf_primitive_type_triangles || !positions ||
                (skinned && (!jointIndices || !weights)) || (primitive.targets_count && !morphWeights) ||
                positions->count > 65536)
                return false;
            auto& part = frame.parts.emplace_back();
            part.nodeIndex = meshIndex;
            part.equipment = !body;
            auto& vertices = part.positions;
            vertices.resize(positions->count);
            const auto* normals = config.lights.empty() ? nullptr : Attribute(primitive, cgltf_attribute_type_normal);
            if (normals)
                part.normals.resize(vertices.size());
            // glTF deltas are in mesh space. Unpack sparse accessors before blending.
            std::vector<float> dp, dn, delta;
            for (size_t k = 0; k < primitive.targets_count; ++k)
            {
                if (!morphWeights[k]) continue;
                const auto& target = primitive.targets[k];
                for (size_t j = 0; j < target.attributes_count; ++j)
                {
                    const auto& attr = target.attributes[j];
                    const bool pos = attr.type == cgltf_attribute_type_position;
                    if (!pos && (!normals || attr.type != cgltf_attribute_type_normal)) continue;
                    if (!attr.data || attr.data->type != cgltf_type_vec3 || attr.data->count != vertices.size())
                        return false;
                    delta.resize(vertices.size()*3);
                    if (cgltf_accessor_unpack_floats(attr.data, delta.data(), delta.size()) != delta.size()) return false;
                    auto& sum = pos ? dp : dn;
                    sum.resize(delta.size());
                    for (size_t n = 0; n < delta.size(); ++n) sum[n] += morphWeights[k]*delta[n];
                }
            }
            // Decode once per primitive. Store compact joint indices into the
            // body skeleton, including for independently exported equipment.
            std::vector<int> remap;
            if (bindPose)
            {
                remap.assign(node.skin->joints_count, -1);
                part.influences.resize(vertices.size());
            }
            for (size_t v = 0; v < vertices.size(); ++v)
            {
                float position[3], weight[4];
                cgltf_uint joint[4];
                if (!cgltf_accessor_read_float(positions, v, position, 3))
                    return false;
                if (!dp.empty()) for (int c = 0; c < 3; ++c) position[c] += dp[3*v+c];
                const auto point = XMVectorSet(position[0], position[1], position[2], 1.f);
                auto result = skinned ? XMVectorZero() : XMVector3TransformCoord(point, rigidTransform);
                XMVECTOR normal = XMVectorZero();
                XMVECTOR skinnedNormal = XMVectorZero();
                if (normals)
                {
                    XMFLOAT3 sourceNormal{};
                    if (!cgltf_accessor_read_float(normals, v, &sourceNormal.x, 3))
                        return false;
                    normal = XMLoadFloat3(&sourceNormal);
                    if (!dn.empty()) normal = XMVectorAdd(normal, XMVectorSet(dn[3*v], dn[3*v+1], dn[3*v+2], 0));
                    if (!skinned)
                        skinnedNormal = XMVector3TransformNormal(normal, rigidNormal);
                }
                if (skinned)
                {
                    if (!cgltf_accessor_read_float(weights, v, weight, 4) ||
                        !cgltf_accessor_read_uint(jointIndices, v, joint, 4))
                        return false;
                    float total = 0;
                    for (size_t influence = 0; influence < 4; ++influence)
                    {
                        const auto index = joint[influence];
                        if (index >= joints.size() || !std::isfinite(weight[influence]))
                            return false;
                        if (weight[influence] == 0.f)
                            continue;
                        if (bindPose)
                        {
                            if (remap[index] < 0)
                            {
                                const auto* source = node.skin->joints[index];
                                const auto* joint = bodyJoints ? FindNode(*bodyJoints, source->name)
                                    : &meshNodes[source - asset.nodes];
                                if (!joint) return false;
                                remap[index] = static_cast<int>(part.bones.size());
                                auto& bone = part.bones.emplace_back();
                                bone.node = joint - bindPose;
                                XMStoreFloat4x4(&bone.inverse, XMMatrixIdentity());
                                if (node.skin->inverse_bind_matrices && !cgltf_accessor_read_float(
                                    node.skin->inverse_bind_matrices, index, &bone.inverse.m[0][0], 16))
                                    return false;
                            }
                            joint[influence] = static_cast<UINT>(remap[index]);
                            total += weight[influence];
                            continue;
                        }
                        if (!ready[index] && !resolveJoint(index))
                            return false;
                        result = XMVectorAdd(result, XMVectorScale(
                            XMVector3TransformCoord(point, joints[index]), weight[influence]));
                        if (normals)
                        {
                            const auto transformed = XMVector3TransformNormal(normal, jointNormals[index]);
                            skinnedNormal = XMVectorAdd(skinnedNormal, XMVectorScale(transformed, weight[influence]));
                        }
                        total += weight[influence];
                    }
                    if (!(total > 0))
                        return false;
                    if (bindPose)
                    {
                        for (unsigned j = 0; j < 4; ++j)
                        {
                            if (!weight[j]) joint[j] = 0;
                            weight[j] /= total;
                        }
                        part.influences[v] = {XMUINT4(joint), XMFLOAT4(weight)};
                        result = point;
                        skinnedNormal = normal;
                    }
                    else result = XMVectorScale(result, 1.f / total);
                }
                XMStoreFloat3(&vertices[v], result);
                if (normals)
                    XMStoreFloat3(&part.normals[v], skinnedNormal);
            }

            hasMesh = true;
            const float fallback[4]{0.6f, 0.6f, 0.6f, 1.f};
            const float* tint = primitive.material && primitive.material->has_pbr_metallic_roughness
                ? primitive.material->pbr_metallic_roughness.base_color_factor : fallback;
            const auto* material = primitive.material;
            const auto* textureView = material && material->has_pbr_metallic_roughness
                ? &material->pbr_metallic_roughness.base_color_texture : nullptr;
            const auto* textureInfo = textureView ? textureView->texture : nullptr;
            // Blender's Images=None keeps material names and UVs, without a texture slot.
            const auto mapped = material && material->name ? config.materialTextures.find(material->name)
                                                           : config.materialTextures.end();
            const auto* uvAccessor = textureInfo || mapped != config.materialTextures.end()
                ? Attribute(primitive, cgltf_attribute_type_texcoord, textureInfo
                    ? (textureView->has_transform && textureView->transform.has_texcoord
                        ? textureView->transform.texcoord : textureView->texcoord) : 0) : nullptr;
            const Texture* texture = nullptr;
            if (uvAccessor && mapped != config.materialTextures.end())
                texture = config.SharedTexture(mapped->second);
            if (texture)
            {
                static constexpr float white[4]{1.f, 1.f, 1.f, 1.f};
                tint = white;
            }
            else if (uvAccessor && textureInfo)
                texture = config.LoadTexture(textureInfo->image);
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
                    if (textureInfo && textureView->has_transform)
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
            // A named body material stores its slot and lighting instead of
            // baking a specific merc's color. Never tint gear or mapped textures.
            part.slot = body && !texture && !hasColorOverride ? BodySlot(material) : 0;
            const UINT16 color = hasColorOverride ? Get16BPPColor(configured->second)
                                                 : PackColor({tint[0], tint[1], tint[2]});
            auto& vertexColors = part.colors;
            const auto* colors = hasColorOverride || part.slot ? nullptr : Attribute(primitive, cgltf_attribute_type_color);
            const float skinBrightness = body && !part.slot && IsSkinMaterial(material) ? config.skinBrightness : 1.f;
            if (!part.slot && (texture || colors || normals || skinBrightness != 1.f))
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
            // Skin brightness is independent of the viewing direction.
            if (skinBrightness != 1.f)
            {
                const float multiplier = texture ? std::pow(skinBrightness, 2.2f) : skinBrightness;
                for (auto& vertex : vertexColors)
                    for (auto& component : vertex)
                        component *= multiplier;
            }
            part.texture = texture;
            if (texture)
            {
                part.sampler = textureInfo ? textureInfo->sampler : nullptr;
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

// Only fetch UVs and vertex colors once a triangle reaches a visible pixel.
TriangleTexture MapTexture(const PosedPart& part)
{
    return {part.texture ? part.texture->Pin() : PixelLease{}, part.sampler, part.uvs.data(), part.alphaCutoff, part.alphas.data()};
}

bool BuildSunDepth(SunDepth& map, const PosedFrame& frame, FXMVECTOR towardSun, int size)
{
    const auto up = std::abs(XMVectorGetY(towardSun)) > 0.95f ? XMVectorSet(1, 0, 0, 0) : XMVectorSet(0, 1, 0, 0);
    const auto basis = XMMatrixLookToLH(XMVectorZero(), towardSun, up);
    // Fit the whole pose, including held gear, independently of screen zoom.
    XMFLOAT3X3 sunView;
    XMStoreFloat3x3(&sunView, basis);
    XMFLOAT3 origin(FLT_MAX, FLT_MAX, FLT_MAX);
    float maxX = -FLT_MAX, maxY = -FLT_MAX;
    size_t vertexCount = 0;
    for (const auto& part : frame.parts)
        vertexCount += part->positions.size();
    map.projected.resize(vertexCount);
    auto* out = map.projected.data();
    for (const auto* posedPart : frame.parts)
    {
        const auto& part = *posedPart;
        const auto* positions = part.positions.data();
        const size_t count = part.positions.size();
        for (size_t i = 0; i < count; ++i)
        {
            const auto& p = positions[i];
            const float x = p.z*sunView._31 + p.y*sunView._21 + p.x*sunView._11;
            const float y = p.z*sunView._32 + p.y*sunView._22 + p.x*sunView._12;
            const float z = p.z*sunView._33 + p.y*sunView._23 + p.x*sunView._13;
            if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
                return false;
            if (part.castShadow)
            {
                if (x < origin.x) origin.x = x;
                if (y < origin.y) origin.y = y;
                if (z < origin.z) origin.z = z;
                if (x > maxX) maxX = x;
                if (y > maxY) maxY = y;
            }
            out->x = x;
            out->y = y;
            out->z = z;
            ++out;
        }
    }
    const float extent = (std::max)(maxX - origin.x, maxY - origin.y);
    if (extent <= 1.e-6f || !std::isfinite(extent))
        return false;
    const float scale = (size - 4.f) / extent;
    for (auto* p = map.projected.data(); p != out; ++p)
    {
        auto& point = *p;
        point.x = 2.f + (point.x - origin.x) * scale;
        point.y = 2.f + (point.y - origin.y) * scale;
        point.z = (point.z - origin.z) * scale;
        if (!std::isfinite(point.z))
            return false;
    }
    map.depth.assign(size * size, -std::numeric_limits<float>::infinity());
    const auto* points = map.projected.data();
    for (const auto* posedPart : frame.parts)
    {
        const auto& part = *posedPart;
        if (!part.castShadow) { points += part.positions.size(); continue; }
        const bool masked = part.texture && part.alphaCutoff > 0;
        auto texture = masked ? MapTexture(part) : TriangleTexture{};
        if (masked && !texture.image) return false;
        const auto* indices = part.indices.data();
        const auto count = part.indices.size();
        auto* depth = map.depth.data();
        for (size_t t = 0; t < count; t += 3)
        {
            const auto* tri = indices + t;
            const auto& a = points[tri[0]];
            const auto& b = points[tri[1]];
            const auto& c = points[tri[2]];
            texture.indices = tri;
            VisitTrianglePixels(a, b, c, [&](int x, int y, float wa, float wb, float wc) {
                if (masked && !texture.Covers(texture.Sample(wa, wb, wc), wa, wb, wc))
                    return;
                float& z = depth[y * size + x];
                z = (std::max)(z, wa * a.z + wb * b.z + wc * c.z);
            }, size);
        }
        points += part.positions.size();
    }
    return true;
}

UINT16 GradeColor(UINT16 input, const SpriteLighting& settings)
{
    const auto rgb = GetRGBColor(input);
    Rgb color{settings.channel[SGPGetRValue(rgb)], settings.channel[SGPGetGValue(rgb)],
              settings.channel[SGPGetBValue(rgb)]};
    const float gray = color[0] * 0.2126f + color[1] * 0.7152f + color[2] * 0.0722f;
    for (float& channel : color)
        channel = gray + settings.saturation * (channel - gray);
    return PackColor(color);
}

void GradeSprite(Image& image, const RenderSettings& config)
{
    for (int y = image.top; y < image.bottom; ++y)
        for (int x = image.left; x < image.right; ++x)
        {
            auto& pixel = image.pixels[y * imageSize + x];
            if (!std::isfinite(pixel.depth))
                continue;
            const auto& settings = pixel.equipment ? config.equipmentLighting : config.lighting;
            if (!settings.grade)
                continue;
            if (!(pixel.color >> 17))
                pixel.color = (pixel.color & Pixel::noOutline) | GradeColor(static_cast<UINT16>(pixel.color), settings);
        }
}

bool DrawFacing(Image& image, ShadowMask* shadow, const PosedFrame& frame,
                const RenderSettings& config, unsigned direction, SunDepth& sunDepth)
{
    const auto rotation = XMMatrixRotationY(config.yaw + direction * config.directionStep) *
                          XMMatrixRotationX(config.elevation);
    // The Photobooth angles are given in the rear-view reference orientation.
    const auto lightView = XMMatrixRotationY(config.yaw + NORTHWEST * config.directionStep) *
                           XMMatrixRotationX(config.elevation);
    std::vector<DirectionalLight> viewLights = config.lights;
    for (auto& light : viewLights)
        XMStoreFloat3(&light.towardLight, XMVector3TransformNormal(XMLoadFloat3(&light.towardLight), lightView));

    // In unoptimized builds, avoid the load/splat/store calls per vertex.
    // Keep XMVector3TransformNormal's Z, Y, X accumulation order.
    XMFLOAT3X3 view;
    XMStoreFloat3x3(&view, rotation);
    const XMFLOAT3* projected = nullptr;
    if ((config.lighting.occlusion > 0 || config.equipmentLighting.occlusion > 0) && !viewLights.empty())
    {
        const auto sun = XMVector3TransformNormal(XMLoadFloat3(&viewLights.front().towardLight),
                                                  XMMatrixTranspose(rotation));
        if (BuildSunDepth(sunDepth, frame, sun, config.lighting.mapSize))
            projected = sunDepth.projected.data();
    }

    // The first directional light is the fixed Photobooth sun. Project the posed geometry onto y = 0.
    const bool projectShadow = shadow && !viewLights.empty() && config.lights.front().towardLight.y > 0.001f;
    XMFLOAT2 shadowOffset{};
    if (projectShadow)
    {
        const auto& sun = viewLights.front().towardLight;
        const float pixelsPerHeight = config.scale / config.lights.front().towardLight.y;
        shadowOffset = {-sun.x * pixelsPerHeight, sun.y * pixelsPerHeight};
    }

    for (const auto* posedPart : frame.parts)
    {
        const auto& part = *posedPart;
        const auto* texture = part.texture;
        const bool equipment = config.separateEquipment && part.equipment;
        const auto& settings = equipment ? config.equipmentLighting : config.lighting;
        const size_t count = part.positions.size();
        const auto* positions = part.positions.data();
        const auto* normals = part.normals.empty() ? nullptr : part.normals.data();
        std::vector<XMFLOAT3> screen(count), ground(projectShadow ? count : 0);
        std::vector<XMFLOAT2> factors(normals ? count : 0, XMFLOAT2{0, 0});
        auto* vertices = screen.data();
        auto* shadowVertices = ground.data();
        auto* contributions = normals ? factors.data() : nullptr;
        const auto* lights = viewLights.data();
        const auto lightCount = viewLights.size();
        for (size_t v = 0; v < count; ++v)
        {
            if (normals)
            {
                const auto& n = normals[v];
                const float lengthSquared = n.x*n.x + n.y*n.y + n.z*n.z;
                if (std::isfinite(lengthSquared) && lengthSquared > 1.e-8f)
                {
                    float nx = n.z*view._31 + n.y*view._21 + n.x*view._11;
                    float ny = n.z*view._32 + n.y*view._22 + n.x*view._12;
                    float nz = n.z*view._33 + n.y*view._23 + n.x*view._13;
                    const float length = std::sqrt(nx*nx + ny*ny + nz*nz);
                    nx /= length;
                    ny /= length;
                    nz /= length;
                    for (size_t i = 0; i < lightCount; ++i)
                    {
                        const auto& light = lights[i];
                        const auto& dir = light.towardLight;
                        const float dot = nx*dir.x + ny*dir.y + nz*dir.z;
                        if (dot > 0)
                        {
                            if (i == 0)
                                contributions[v].x = light.strength * dot;
                            else
                                contributions[v].y += light.strength * dot;
                        }
                    }
                }
            }
            const auto& p = positions[v];
            vertices[v].x = p.z*view._31 + p.y*view._21 + p.x*view._11;
            vertices[v].y = p.z*view._32 + p.y*view._22 + p.x*view._12;
            vertices[v].z = p.z*view._33 + p.y*view._23 + p.x*view._13;
            vertices[v].x = imageOrigin + config.offsetX + vertices[v].x * config.scale;
            vertices[v].y = imageOrigin + config.offsetY - vertices[v].y * config.scale;
            if (!std::isfinite(vertices[v].x) || !std::isfinite(vertices[v].y) ||
                !std::isfinite(vertices[v].z))
                return false;
            if (projectShadow)
            {
                const float height = p.y;
                shadowVertices[v] = {vertices[v].x + shadowOffset.x * height,
                                     vertices[v].y + shadowOffset.y * height, 0.f};
            }
        }

        const auto* indices = part.indices.data();
        const auto indexCount = part.indices.size();
        const auto* colors = part.colors.empty() ? nullptr : part.colors.data();
        auto mapped = MapTexture(part);
        if (texture && !mapped.image) return false;
        for (size_t t = 0; t < indexCount; t += 3)
        {
            const auto* triangle = indices + t;
            mapped.indices = triangle;
            const TriangleLight light{settings, sunDepth, projected, contributions, triangle};
            RasterTriangle(image, vertices[triangle[0]], vertices[triangle[1]], vertices[triangle[2]],
                           part.color, colors, triangle,
                           texture ? &mapped : nullptr, contributions ? &light : nullptr, equipment, part.slot, part.outline);
            if (projectShadow && part.castShadow)
                RasterShadow(*shadow, shadowVertices[triangle[0]], shadowVertices[triangle[1]],
                             shadowVertices[triangle[2]], texture ? &mapped : nullptr);
        }
        if (projected)
            projected += part.positions.size();
    }
    return true;
}

// An exact palette can exceed the entire GPU-mode CPU budget. Keep the
// largest such image alive across shadow passes, primitives and directions
// of one software job, without retaining it in the long-lived rasterizer.
PixelLease PinOversized(const PosedFrame& frame, const RenderSettings& cfg)
{
    size_t largest = cfg.useGpu ? cfg.cpuTextureBytes : cfg.softwareTextureBytes;
    const Texture* selected = nullptr;
    for (const auto* part : frame.parts)
        if (part->texture && part->texture->Bytes() > largest)
        {
            selected = part->texture;
            largest = selected->Bytes();
        }
    return selected ? selected->Pin() : PixelLease{};
}

struct PendingFrame
{
    SpriteKey key;
    PosedFrame frame;
    size_t bytes;
};

// Sling meshes are rigid in the exported rest pose, even if weighted to
// the hand. Center the entire object (all primitives) along Blender Y
// (glTF -Z). Keep lateral and vertical offsets relative to the rest grip.
// Express rigid attachments as single-joint skins so the same local
// geometry is reusable across poses, including the sling's grip offset.
void BindRigid(PosedMesh& mesh, size_t node, const XMMATRIX& inverse)
{
    BindJoint joint{};
    joint.node = node;
    XMStoreFloat4x4(&joint.inverse, inverse);
    SkinInfluence weight{};
    weight.weights.x = 1.f;
    for (auto& part : mesh.parts)
    {
        part.bones.assign(1, joint);
        part.influences.assign(part.positions.size(), weight);
    }
}

void PlaceSling(PosedMesh& frame, size_t first, const XMMATRIX& shoulder, XMVECTOR grip, const XMFLOAT3& offset)
{
    float low = std::numeric_limits<float>::infinity(), high = -low;
    for (size_t i = first; i < frame.parts.size(); ++i)
        for (const auto& point : frame.parts[i].positions)
        {
            low = (std::min)(low, point.z);
            high = (std::max)(high, point.z);
        }
    if (low > high)
        return;
    // Blender local XYZ maps to glTF (X, Z, -Y). Apply before the posed Empty.
    const auto transform = XMMatrixTranslation(offset.x - XMVectorGetX(grip), offset.z - XMVectorGetY(grip),
                                               -offset.y - 0.25f * (low + high)) * shoulder;
    const auto normal = XMMatrixTranspose(XMMatrixInverse(nullptr, transform));
    for (size_t i = first; i < frame.parts.size(); ++i)
    {
        for (auto& point : frame.parts[i].positions)
            XMStoreFloat3(&point, XMVector3TransformCoord(XMLoadFloat3(&point), transform));
        for (auto& n : frame.parts[i].normals)
            XMStoreFloat3(&n, XMVector3TransformNormal(XMLoadFloat3(&n), normal));
    }
}

// Main-hand meshes share the body rest coordinates. Prefer an exported
// Empty. Older exports can use the center of the furthest +Z ring instead.
MuzzleTip FindMuzzleTip(const cgltf_data& asset)
{
    XMVECTOR tip = XMVectorZero();
    const cgltf_node* marker = nullptr;
    int best = 0;
    constexpr char label[] = "muzzle flash position";
    const auto boundary = [](char c) {
        return !c || std::strchr(" .-_:/()[]", c) != nullptr;
    };
    for (size_t i = 0; i < asset.nodes_count; ++i)
    {
        const auto& node = asset.nodes[i];
        if (node.mesh || !node.name)
            continue;
        for (const char* p = node.name; *p; ++p)
        {
            if ((*p != 'm' && *p != 'M') || (p != node.name && !boundary(p[-1])) ||
                _strnicmp(p, label, sizeof(label) - 1))
                continue;
            const char after = p[sizeof(label) - 1];
            if (!boundary(after))
                continue;
            // Keep exact legacy names authoritative. Ambiguous matches
            // of equal priority use geometry rather than file order.
            const int rank = p == node.name && !after ? 2 : 1;
            if (rank >= best)
            {
                marker = rank == best ? nullptr : &node;
                best = rank;
            }
            break;
        }
    }
    if (marker)
        tip = WorldMatrix(*marker).r[3];
    else
    {
        // Only vertices referenced by rendered triangles can influence the
        // estimate. Even a POSITION accessor's max may include unused points.
        float end = -std::numeric_limits<float>::infinity();
        XMFLOAT2 lo{FLT_MAX, FLT_MAX}, hi{-FLT_MAX, -FLT_MAX};
        for (int pass = 0; pass < 2; ++pass)
            for (size_t i = 0; i < asset.nodes_count; ++i)
            {
                const auto* mesh = asset.nodes[i].mesh;
                if (!mesh)
                    continue;
                for (size_t p = 0; p < mesh->primitives_count; ++p)
                {
                    const auto& primitive = mesh->primitives[p];
                    if (primitive.type != cgltf_primitive_type_triangles)
                        continue;
                    const auto* pos = Attribute(primitive, cgltf_attribute_type_position);
                    if (!pos)
                        continue;
                    const auto* indices = primitive.indices;
                    const size_t count = indices ? indices->count : pos->count;
                    for (size_t v = 0; v < count; ++v)
                    {
                        const auto index = indices ? cgltf_accessor_read_index(indices, v) : v;
                        XMFLOAT3 point;
                        if (index >= pos->count || !cgltf_accessor_read_float(pos, index, &point.x, 3))
                            continue;
                        if (!pass)
                            end = (std::max)(end, point.z);
                        else if (point.z >= end - 0.003f)
                        {
                            lo.x = (std::min)(lo.x, point.x);
                            lo.y = (std::min)(lo.y, point.y);
                            hi.x = (std::max)(hi.x, point.x);
                            hi.y = (std::max)(hi.y, point.y);
                        }
                    }
                }
            }
        if (lo.x > hi.x || !std::isfinite(end))
            return {};
        tip = XMVectorSet((lo.x + hi.x)*0.5f, (lo.y + hi.y)*0.5f, end, 1.f);
    }
    XMFLOAT3 result;
    XMStoreFloat3(&result, tip);
    return result;
}

FlashAnchor WeaponAnchor(const MuzzleTip* tip, const BodyBindings& bindings, const PoseNodes& named,
                         const std::string& socket, float scale, const FlashAnchor& previous)
{
    const bool local = socket != "-";
    const auto* joint = local && socket != "weapon.r" ? FindNode(named, socket.c_str()) :
        (bindings.weaponNode == SIZE_MAX ? nullptr : named.nodes + bindings.weaponNode);
    // An unresolved joint must not overwrite an earlier attachment.
    if (!joint) return previous;
    if (!tip || !*tip) return {};
    auto delta = WorldMatrix(*joint);
    if (!local)
        delta = XMLoadFloat4x4(&bindings.inverseWeaponRest) * delta;
    FlashAnchor anchor;
    XMStoreFloat3(&anchor.tip, XMVector3TransformCoord(XMLoadFloat3(&tip->value()), delta));
    XMStoreFloat3(&anchor.axis, XMVector3TransformNormal(XMVectorSet(0,0,1,0), delta));
    anchor.scale = scale;
    return anchor;
}


// The exporter writes Blender world space converted to glTF Y-up. Rebase
// around the authored pivot before applying either a frozen or live socket.
template<class Sources>
bool AppendParticles(Sources& config, PosedFrame& frame, const SpriteKey& key,
                     const ParticleEffect& fx, size_t& remaining, size_t sampleIndex, const PoseNodes& named, SharedPreparation& shared,
                     PoseProfile::Sample& profile)
{
    const auto& clip = *fx.clip;
    XMMATRIX placement = XMMatrixTranslation(-clip.particleOrigin.x, -clip.particleOrigin.y, -clip.particleOrigin.z);
    const float scale = clip.particleScale;
    placement = placement * XMMatrixScaling(scale, scale, scale);
    std::shared_ptr<const SkeletonPose> initial;
    if (!clip.particleBone.empty())
    {
        const cgltf_node* bone = nullptr;
        if (clip.particleFollow)
            bone = FindNode(named, clip.particleBone.c_str());
        else
        {
            auto first = key;
            first.time = fx.anchorTime;
            const SharedPreparation::PoseKey frozen{reinterpret_cast<uintptr_t>(key.model),
                reinterpret_cast<uintptr_t>(key.animation), first.time};
            initial = shared.poses.Get(frozen, profile, [&](SkeletonPose& result) {
                return shared.Evaluate(profile, first, result);
            });
            if (!initial) return false;
            bone = FindNode(PoseNodes{initial->bindings->names, initial->nodes.data()}, clip.particleBone.c_str());
        }
        if (!bone) return false;
        const auto world = WorldMatrix(*bone);
        // A burst inherits only the initial position. A live socket also
        // inherits orientation, never bone scale (including a hidden head).
        XMMATRIX socket = XMMatrixIdentity();
        if (clip.particleFollow)
            for (int row = 0; row < 3; ++row)
                socket.r[row] = XMVector3Normalize(world.r[row]);
        socket.r[3] = world.r[3];
        placement = placement * socket;
    }
    placement = placement * XMMatrixTranslation(clip.particleOffset.x, clip.particleOffset.y, clip.particleOffset.z);
    if (fx.morphNode)
    {
        if (!sampleIndex || sampleIndex > fx.occupied.size()) return false;
        const size_t targets = fx.morphNode->mesh->primitives->targets_count;
        auto posed = std::make_shared<PosedMesh>();
        if (!PrepareMesh(*posed, *fx.asset, fx.asset->nodes, nullptr, &placement, config, true, true,
                         nullptr, fx.morphNode, fx.morphWeights.data() + (sampleIndex-1)*targets)) return false;
        for (auto& part : posed->parts)
        {
            part.castShadow = false;
            part.outline = clip.particleStyle.outline.value_or(false);
            part.equipment = !part.slot;
            if (!clip.particleStyle.lit.value_or(false)) part.normals.clear();
            if (!part.indices.empty()) frame.parts.push_back(&part);
        }
        frame.meshes.push_back(std::move(posed));
        return true;
    }
    const SharedPreparation::MeshKey prototypeKey{{0, 0, 0.f}, reinterpret_cast<uintptr_t>(fx.asset), 0, false};
    const auto prototype = shared.geometry.Get(prototypeKey, profile, [&](PosedMesh& result) {
        const auto identity = XMMatrixIdentity();
        return PrepareMesh(result, *fx.asset, fx.asset->nodes, nullptr, &identity, config, true, true);
    });
    if (!prototype) return false;
    auto mesh = std::make_shared<PosedMesh>();
    for (const auto& stream : fx.streams)
    {
        const size_t begin = stream.offsets[sampleIndex-1], count = stream.offsets[sampleIndex] - begin;
        if (!count) continue;
        for (const auto& src : prototype->parts)
        {
            if (fx.asset->nodes[src.nodeIndex].mesh != &fx.asset->meshes[stream.mesh]) continue;
            const auto cost = src.positions.size() + src.indices.size();
            if (!cost || cost > remaining / count) return false;
            remaining -= count * cost;
            auto& dst = mesh->parts.emplace_back();
            dst.texture = src.texture;
            dst.sampler = src.sampler;
            dst.alphaCutoff = src.alphaCutoff;
            dst.color = src.color;
            dst.slot = src.slot;
            dst.equipment = !dst.slot;
            dst.outline = stream.outline;
            dst.castShadow = stream.shadows;
            dst.positions.reserve(count * src.positions.size());
            dst.indices.reserve(count * src.indices.size());
            if (stream.lit) dst.normals.reserve(count * src.normals.size());
            dst.uvs.reserve(count * src.uvs.size());
            dst.alphas.reserve(count * src.alphas.size());
            dst.colors.reserve(count * src.colors.size());
            for (size_t i = begin; i < begin + count; ++i)
            {
                float m[12];
                std::memcpy(m, stream.records + i*48, sizeof(m));
                for (float v : m) if (!std::isfinite(v)) return false;
                const auto transform = XMMatrixSet(m[0],m[4],m[8],0, m[1],m[5],m[9],0,
                    m[2],m[6],m[10],0, m[3],m[7],m[11],1) * placement;
                if (stream.lit && !src.normals.empty() && XMVectorGetX(XMMatrixDeterminant(transform)) == 0.f)
                    continue;
                const size_t base = dst.positions.size();
                for (const auto& p : src.positions)
                    XMStoreFloat3(&dst.positions.emplace_back(), XMVector3TransformCoord(XMLoadFloat3(&p), transform));
                if (stream.lit && !src.normals.empty())
                {
                    const auto normal = XMMatrixTranspose(XMMatrixInverse(nullptr, transform));
                    for (const auto& n : src.normals)
                        XMStoreFloat3(&dst.normals.emplace_back(), XMVector3Normalize(XMVector3TransformNormal(XMLoadFloat3(&n), normal)));
                }
                for (auto index : src.indices) dst.indices.push_back(base + index);
                dst.uvs.insert(dst.uvs.end(), src.uvs.begin(), src.uvs.end());
                dst.alphas.insert(dst.alphas.end(), src.alphas.begin(), src.alphas.end());
                dst.colors.insert(dst.colors.end(), src.colors.begin(), src.colors.end());
            }
        }
    }
    for (const auto& part : mesh->parts) if (!part.indices.empty()) frame.parts.push_back(&part);
    frame.meshes.push_back(std::move(mesh));
    return true;
}

template<class Sources>
bool PrepareFrame(Sources& config, const SpriteKey& key, PosedFrame& frame, SharedPreparation& shared, bool allowSkinning = true)
{
    PoseProfile::Sample profile(config.profilePoses ? &shared.profile : nullptr);
    const SharedPreparation::PoseKey poseKey{reinterpret_cast<uintptr_t>(key.model),
        reinterpret_cast<uintptr_t>(key.animation), key.time};
    const auto skeleton = shared.poses.Get(poseKey, profile, [&](SkeletonPose& result) {
        return shared.Evaluate(profile, key, result);
    });
    if (!skeleton) return false;
    const auto& pose = skeleton->nodes;
    const auto& bindings = *skeleton->bindings;
    const PoseNodes named{bindings.names, pose.data()};
    // The attachment identity distinguishes skinned, socket and sling transforms.
    // The base and a replacement can use the same file with different bindings.
    // Dynamic particles share the existing unskinned GPU draw or CPU raster path.
    const bool particleSample = key.effect && std::any_of(key.particle.begin(), key.particle.end(),
        [](size_t sample) { return sample != 0; });
    const auto* bindPose = !particleSample && allowSkinning && config.useGpu && config.gpuSkinning ? pose.data() : nullptr;
    const auto meshKey = [&](const cgltf_data* asset, const Gear* gear, bool base) {
        auto binding = poseKey;
        if (bindPose)
            binding = {reinterpret_cast<uintptr_t>(key.model), 0, 0.f};
        return SharedPreparation::MeshKey{binding, reinterpret_cast<uintptr_t>(asset),
                                         reinterpret_cast<uintptr_t>(gear), base};
    };
    std::vector<bool> hidden(pose.size());
    const auto prepare = [&](const Gear* gear, const cgltf_data* asset, PosedMesh& mesh) {
        if (gear->slot == GUNSLINGPOCKPOS)
        {
            const auto* shoulder = FindNode(named, "Shoulder weapon position");
            if (!shoulder)
                return false; // Older bodies can still render the rest of the loadout.
            const auto* hand = FindNode(named, "weapon.r");
            const auto grip = hand ? WorldMatrix(key.model->nodes[hand - pose.data()]).r[3] : XMVectorZero();
            const auto first = mesh.parts.size();
            const auto identity = XMMatrixIdentity();
            if (!PrepareMesh(mesh, *asset, asset->nodes, nullptr, &identity, config, false, true))
                return false;
            PlaceSling(mesh, first, bindPose ? identity : WorldMatrix(*shoulder), grip, config.slingOffset);
            if (bindPose) BindRigid(mesh, shoulder - pose.data(), identity);
            return true;
        }
        // An unweighted mesh exported in body space already includes its rest offset.
        // Move it by the bone's pose delta. A skinned re-export uses its weights instead.
        const bool rigid = gear->socket == "-" && !gear->rigidFallback.empty() && !asset->skins_count;
        XMMATRIX transform;
        const XMMATRIX* socket = nullptr;
        if (rigid || gear->socket != "-")
        {
            const auto* bone = FindNode(named, (rigid ? gear->rigidFallback : gear->socket).c_str());
            if (!bone)
                return false;
            const auto node = bone - pose.data();
            const auto inverse = rigid ? XMMatrixInverse(nullptr, WorldMatrix(key.model->nodes[node])) : XMMatrixIdentity();
            if (bindPose)
            {
                const auto identity = XMMatrixIdentity();
                if (!PrepareMesh(mesh, *asset, asset->nodes, &named, &identity, config, false, false))
                    return false;
                BindRigid(mesh, node, inverse);
                return true;
            }
            transform = inverse * WorldMatrix(*bone);
            socket = &transform;
        }
        return PrepareMesh(mesh, *asset, asset->nodes, &named, socket, config, false, false, socket ? nullptr : bindPose);
    };
    const auto attach = [&](const Gear* gear) {
        PoseProfile::Scope equipment(profile, PoseProfile::Equipment);
        const auto* asset = config.Load(gear->path);
        if (!asset) return false;
        const auto mesh = shared.geometry.Get(meshKey(asset, gear, false), profile,
            [&](PosedMesh& result) {
                PoseProfile::Scope build(profile, PoseProfile::GearBuild);
                return prepare(gear, asset, result);
            });
        if (!mesh) return false;
        frame.Append(mesh);
        if (key.needsAnchor && gear->slot == HANDPOS && gear->flashScale > 0)
        {
            PoseProfile::Scope anchor(profile, PoseProfile::Anchor);
            frame.flash = WeaponAnchor(gear->muzzle, bindings, named, gear->socket, gear->flashScale, frame.flash);
        }
        // Replacement GLBs are skinned body geometry. Keep the original
        // visible unless the complete replacement produced triangles.
        if (!gear->bodyPath.empty())
        {
            const auto target = std::find_if(pose.begin(), pose.end(), [&](const cgltf_node& node) {
                return node.mesh && !hidden[&node - pose.data()] && node.name && gear->replaceBody == node.name;
            });
            if (target != pose.end())
            {
                const auto* bodyPart = config.Load(gear->bodyPath);
                if (bodyPart)
                {
                    const auto replacement = shared.geometry.Get(meshKey(bodyPart, nullptr, false), profile,
                        [&](PosedMesh& result) {
                            PoseProfile::Scope build(profile, PoseProfile::ReplacementBuild);
                            return PrepareMesh(result, *bodyPart, bodyPart->nodes, &named, nullptr, config, true, false, bindPose);
                        });
                    if (replacement && std::any_of(replacement->parts.begin(), replacement->parts.end(),
                        [](const PosedPart& part) { return !part.indices.empty(); }))
                    {
                        hidden[target - pose.begin()] = true;
                        const auto start = frame.parts.size();
                        frame.Append(replacement);
                        std::rotate(frame.parts.begin(), frame.parts.begin() + start, frame.parts.end());
                    }
                }
            }
        }
        if (!gear->hideBody.empty())
            for (const auto& node : pose)
                if (node.mesh && node.name && gear->hideBody == node.name)
                    hidden[&node - pose.data()] = true;
        return true;
    };
    bool main = false, second = false;
    for (const auto* gear : key.equipment)
        if (attach(gear))
        {
            main |= gear->slot == HANDPOS;
            second |= gear->slot == SECONDHANDPOS;
        }
    if (key.handDefaults)
        for (const auto* gear : *key.handDefaults)
        {
            auto& filled = gear->slot == HANDPOS ? main : second;
            if (!filled && std::find(key.equipment.begin(), key.equipment.end(), gear) == key.equipment.end())
                filled = attach(gear);
        }
    const auto bodyStart = frame.parts.size();
    const auto body = shared.geometry.Get(meshKey(key.model, nullptr, true), profile, [&](PosedMesh& result) {
        PoseProfile::Scope build(profile, PoseProfile::BodyBuild);
        return PrepareMesh(result, *key.model, pose.data(), nullptr, nullptr, config, true, false, bindPose);
    });
    if (!body) return false;
    frame.meshes.push_back(body);
    for (const auto& part : body->parts)
        if (!hidden[part.nodeIndex]) frame.parts.push_back(&part);
    if (frame.parts.empty()) return false;
    // Preserve the original body-first depth tie order on CPU and GPU.
    std::rotate(frame.parts.begin(), frame.parts.begin() + bodyStart, frame.parts.end());
    if (particleSample)
    {
        size_t remaining = 1000000; // aggregate geometry budget across all GLBs
        for (size_t i = 0; i < key.particle.size(); ++i)
            if (key.particle[i] && !AppendParticles(config, frame, key, key.effect->layers[i],
                    remaining, key.particle[i], named, shared, profile)) return false;
    }
    if (bindPose)
    {
        PoseProfile::Scope matrices(profile, PoseProfile::Palette);
        const auto table = shared.joints.Get(poseKey, profile, [&](JointTable& result) {
            result.nodes.resize(pose.size());
            result.variants.reserve(pose.size());
            return true;
        });
        std::lock_guard<std::mutex> lock(table->guard);
        const size_t before = table->Bytes();
        frame.BuildPalette(pose, *table, profile.local);
        shared.joints.ChargeGrowth(poseKey, *table, table->Bytes() - before);
    }
    profile.local.failed = 0;
    profile.local.joints = frame.palette.size();
    profile.local.parts = frame.parts.size();
    return true;
}

// Only the game thread resolves VFS paths and populates asset caches. The
// underlying GLBs and decoded textures live for the lifetime of SoldierConfig.
// A job owns its settings and reads only immutable assets, never a soldier.
struct WarmSources : RenderSettings
{
    std::unordered_map<std::string, const cgltf_data*> models;
    std::unordered_map<std::string, std::string> materialTextures;
    std::unordered_map<std::string, const Texture*> shared;
    std::unordered_map<const cgltf_image*, const Texture*> images;

    WarmSources(Config& config, const SpriteKey& key) : RenderSettings(config)
    {
        const auto capture = [&](const cgltf_data& asset) {
            for (size_t i = 0; i < asset.materials_count; ++i)
            {
                const auto& material = asset.materials[i];
                if (material.name)
                {
                    const auto found = config.materialTextures.find(material.name);
                    if (found != config.materialTextures.end())
                    {
                        materialTextures.insert(*found);
                        auto& texture = shared[found->second];
                        if (!texture)
                            texture = config.SharedTexture(found->second);
                        if (texture)
                            continue;
                    }
                }
                const auto* texture = material.pbr_metallic_roughness.base_color_texture.texture;
                if (texture && texture->image)
                    images.emplace(texture->image, config.LoadTexture(texture->image));
            }
        };
        capture(*key.model);
        if (key.effect) for (const auto& layer : key.effect->layers) capture(*layer.asset);
        const auto capturePath = [&](const std::string& path) {
            if (const auto* asset = config.Load(path))
                if (models.emplace(path, asset).second)
                    capture(*asset);
        };
        const auto captureGear = [&](const Gear* gear) {
            capturePath(gear->path);
            if (!gear->bodyPath.empty())
                capturePath(gear->bodyPath);
        };
        for (const auto* gear : key.equipment)
            captureGear(gear);
        if (key.handDefaults)
            for (const auto* gear : *key.handDefaults)
                captureGear(gear);
    }

    const cgltf_data* Load(const std::string& path) const { return models.at(path); }
    const Texture* SharedTexture(const std::string& path) const { return shared.at(path); }
    const Texture* LoadTexture(const cgltf_image* image) const { return image ? images.at(image) : nullptr; }
};

// Each thread has private raster buffers. Cache lookups and insertion stay on
// the game thread, including when a demand beats an in-flight render.
// One writer per scratch raster. The main thread reads only after future::get.
struct JobTimes
{
    using Clock = std::chrono::steady_clock;
    using Stamp = Clock::time_point;
    Stamp submitted{}, started{}, prepared{}, locking{}, locked{}, sent{}, signaled{}, mapped{}, finished{};
    unsigned watchdogMs = 0, watchdogStarts = 0;
    unsigned eventProbes = 0, mapBusy = 0, mapParks = 0;
    bool mapEarly = false;
    bool compact = false, expanded = false;
    bool eventWait = false, eventFallback = false, packed = false, oversized = false;
    size_t transferBytes = 0, meshHits = 0, meshUploads = 0, meshBytes = 0;
    Stamp Now() const { return submitted == Stamp{} ? Stamp{} : Clock::now(); }
    struct Finish
    {
        JobTimes& times;
        ~Finish() { times.finished = times.Now(); }
    };
};

struct SpriteRaster
{
    JobTimes times;
    Image image;
    ShadowMask shadow;
    SunDepth sunDepth;
    std::array<UINT8, 256> fullRamp{}, fringeRamp{};

    void UpdateOutline(const RenderSettings& config)
    {
        fullRamp = MakeOutlineRamp(config.outlineMode, config.outlineStrength);
        const float fraction = config.outlineWidth - std::floor(config.outlineWidth);
        fringeRamp = MakeOutlineRamp(config.outlineMode, config.outlineStrength * fraction);
    }
    void Clear()
    {
        // The previous cropped bounds include all writes, even after pixelation.
        auto* pixels = image.pixels.data();
        for (int y = image.top; y < image.bottom; ++y)
            std::fill_n(pixels + y * imageSize + image.left, image.right - image.left, Pixel{});
        shadow.Clear();
        image.left = image.top = imageSize;
        image.right = image.bottom = 0;
    }
    std::optional<RenderedSprite> Draw(const RenderSettings& config, const SpriteKey& key, const PosedFrame& frame)
    {
        Clear();
        const bool shadows = config.shadowDarkness > 0 && config.shadowOpacity > 0;
        if (!DrawFacing(image, shadows ? &shadow : nullptr, frame, config, key.direction, sunDepth) ||
            image.left >= image.right)
            return std::nullopt;
        return Finish(config, frame.flash);
    }

    RenderedSprite Finish(const RenderSettings& config, const FlashAnchor& flash)
    {
        if (config.lighting.grade || (config.separateEquipment && config.equipmentLighting.grade))
            GradeSprite(image, config);
        if (config.pixelSize > 1)
            Pixelate(image, config.pixelSize);
        if (config.outlineWidth > 0 && config.outlineStrength > 0)
        {
            const int wholePixels = static_cast<int>(config.outlineWidth);
            const float fringe = config.outlineWidth - wholePixels;
            ApplyOutline(image, wholePixels, fullRamp, fringeRamp, fringe > 0);
        }
        RenderedSprite sprite(image, shadow);
        sprite.flash = flash;
        return sprite;
    }

};

#include "GltfGpu.inl"

// Cache publication is game-thread only. No service point is allowed
// between a world's dirty-bounds pass and its final soldier blit.
enum class SpriteService { Early, BeforeDraw, BeforePresent, AfterPresent, Background, Preload };

// Game thread only. Timings are accumulated per reporting interval.
struct DrawProfile
{
    unsigned draws = 0, bounds = 0, frames = 0, visible = 0, paletteRefreshes = 0;
    uint64_t bodyPixels = 0, palettePixels = 0, paletteMisses = 0, rejected = 0, shadowPixels = 0;
    unsigned compressedDraws = 0, rawDraws = 0, fullyVisibleDraws = 0, clippedDraws = 0;
    unsigned depthStripDraws = 0, obscuredDraws = 0;
    uint64_t runPixels = 0, shortRuns = 0, mediumRuns = 0, longRuns = 0;
    uint64_t fixedColorRuns = 0, paletteRuns = 0, mixedRuns = 0;
    double draw = 0, measure = 0, frame = 0, worst = 0;
    double equipment = 0, clip = 0, key = 0, lookup = 0, request = 0, predict = 0;
    double depth = 0, palettes = 0, body = 0, shadow = 0, flash = 0;
    bool seen[TOTAL_SOLDIERS]{};

    void EndFrame()
    {
        ++frames;
        worst = (std::max)(worst, frame);
        frame = 0;
        std::fill_n(seen, TOTAL_SOLDIERS, false);
    }

    void Report(std::ostream& out) const
    {
        const auto runs = shortRuns + mediumRuns + longRuns;
        out << " | drawCalls=" << draws << " boundsCalls=" << bounds << " drawFrames=" << frames
            << " visibleCharacters=" << (frames ? double(visible)/frames : 0)
            << " rendererFrameMs=" << (frames ? (draw + measure)/frames : 0)
            << " rendererFrameMaxMs=" << worst
            << " drawAvgUs=" << (draws ? draw*1000/draws : 0)
            << " boundsAvgUs=" << (bounds ? measure*1000/bounds : 0)
            << " equipmentMs=" << equipment << " clipLookupMs=" << clip << " spriteKeyMs=" << key
            << " cacheLookupMs=" << lookup << " requestMs=" << request << " predictionMs=" << predict
            << " depthSetupMs=" << depth << " paletteSetupMs=" << palettes << " bodyDrawMs=" << body
            << " shadowDrawMs=" << shadow << " flashDrawMs=" << flash
            << " paletteRefreshes=" << paletteRefreshes << " bodyPixels=" << bodyPixels
            << " palettePixels=" << palettePixels << " paletteMisses=" << paletteMisses
            << " depthRejectedPixels=" << rejected << " shadowPixels=" << shadowPixels
            << " compressedDraws=" << compressedDraws << " rawDraws=" << rawDraws
            << " fullyVisibleDraws=" << fullyVisibleDraws << " clippedDraws=" << clippedDraws
            << " depthStripDraws=" << depthStripDraws << " obscuredDraws=" << obscuredDraws
            << " bodyRuns=" << runs << " avgRunLength=" << (runs ? double(runPixels)/runs : 0.)
            << " shortRuns=" << shortRuns << " mediumRuns=" << mediumRuns << " longRuns=" << longRuns
            << " fixedColorPixels=" << bodyPixels - rejected - palettePixels
            << " fixedColorRuns=" << fixedColorRuns << " paletteRuns=" << paletteRuns << " mixedRuns=" << mixedRuns;
    }
};

struct DrawSample
{
    using Clock = std::chrono::steady_clock;
    DrawProfile* profile;
    bool bounds;
    Clock::time_point start = profile ? Clock::now() : Clock::time_point{}, mark = start;

    void Begin() { if (profile) mark = Clock::now(); }
    void Finish(double DrawProfile::*stage)
    {
        if (!profile) return;
        const auto now = Clock::now();
        profile->*stage += std::chrono::duration<double, std::milli>(now - mark).count();
        mark = now;
    }
    ~DrawSample()
    {
        if (!profile) return;
        const auto ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        ++(bounds ? profile->bounds : profile->draws);
        (bounds ? profile->measure : profile->draw) += ms;
        profile->frame += ms;
    }
};

unsigned paletteGeneration = 0;

// Notifications only advance game-thread revisions. No asset access, renderer
// initialization or soldier pointers retained by inventory operations.
unsigned equipmentRevision[TOTAL_SOLDIERS]{};
unsigned globalEquipmentRevision = 0, equipmentNotifications = 0;

const cgltf_animation* SelectAnimation(const cgltf_data& asset, const Clip& clip);

struct Appearance
{
    bool valid = false;
    UINT32 identity = 0;
    unsigned revision = 0, global = 0, assets = 0, body = 0, profile = 0;
    UINT16 mainHand = 0, offHand = 0;
    std::chrono::steady_clock::time_point audit{};
    UINT32 lastCheckedCycle = 0;
    // Binding rules need original gear pointers, sprite keys need canonical visuals.
    std::vector<const Gear*> worn;
    SpriteKey key{};
    const cgltf_data* model = nullptr;
    const HandModels* defaults = nullptr;
    unsigned lastState = ~0u;
    UINT16 lastSurface = 0;
    const Clip* lastClip = nullptr;
};

struct AppearanceStats
{
    size_t hits = 0, rebuilds = 0, audits = 0, missed = 0, assets = 0, identities = 0;
    size_t clipHits = 0, clipMisses = 0, cancelled = 0;
    double assetMs = 0, canonicalMs = 0, animationMs = 0;
    std::map<unsigned, unsigned> unmapped;
    void Report(std::ostream& out, unsigned notifications) const
    {
        out << " equipmentNotifications=" << notifications << " appearanceHits=" << hits
            << " appearanceHitRate=" << (hits + rebuilds ? 100.0 * hits / (hits + rebuilds) : 0.0)
            << " assetLookupMs=" << assetMs << " canonicalizationMs=" << canonicalMs
            << " animationLookupMs=" << animationMs
            << " appearanceRebuilds=" << rebuilds << " equipmentAudits=" << audits
            << " missedNotifications=" << missed << " assetInvalidations=" << assets
            << " identityInvalidations=" << identities << " preparationHits=" << clipHits
            << " preparationMisses=" << clipMisses << " cancelledPredictions=" << cancelled;
        if (!unmapped.empty())
        {
            out << " unmappedByState=";
            const char* separator = "";
            for (const auto& pair : unmapped)
            {
                out << separator << pair.first << ':' << pair.second;
                separator = ",";
            }
        }
    }
};

class FacingRenderer
{
    // Declared before workers so all futures and readback resources die first.
    GltfGpu gpu;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> staging;
    size_t preloadSheets = 0, batchedPoses = 0, splitSheets = 0;
    size_t gpuViews = 0, cpuViews = 0, gpuSkinViews = 0;
    double gpuInitMs = 0;
    unsigned reservedReadbacks = 0, preloadOverlaps = 0;
    Config& config;
    SpriteCache cache;
    std::array<Appearance, TOTAL_SOLDIERS> appearances;
    Appearance untracked;
    std::unordered_map<const Clip*, const cgltf_animation*> animations;
    std::unordered_map<const Clip*, ParticleGroup> effects;
    std::unordered_map<const Clip*, ParticleGroup> pools;
    unsigned animationRevision = 0, lastNotifications = 0, servicedNotifications = 0;
    // A settings reload starts a fresh generation. Old workers only retain
    // their own generation and cannot publish old material data into the new one.
    std::shared_ptr<SharedPreparation> preparation;
    SpriteRaster raster;
    std::list<PendingFrame> pending;
    struct PreloadJob
    {
        SpriteKey key;
        const Clip* clip;
        ClipRange range;
        unsigned count;
        bool fillDirections;
        unsigned next = 0;
        unsigned owner = MAX_NUM_SOLDIERS;
        unsigned movementState = 0;
        bool fullCycle = false;
        bool player = false;
        unsigned age = 0;
        bool singleRetry = false;

        SpriteKey Sample() const
        {
            auto result = key;
            if (clip->playback == Playback::Independent)
            {
                const float start = clip->startTime.value_or(range.first);
                result.time = !clip->loop && next && next + 1 == count
                    ? range.last : IndependentSample(start, next, clip->samplesPerSecond);
            }
            else
                result.time = SampleTime(*clip, range, next, count, 0);
            if (result.effect)
            {
                const double elapsed = clip->playback == Playback::Independent
                    ? (double(result.time) - clip->startTime.value_or(range.first)) / clip->speed : 0;
                result.effect->Sample(result.particle, *clip, range, count, result.time, elapsed);
            }
            return result;
        }
    };
    std::list<PreloadJob> preload, sharedPoses;
    bool loadingPlayer = false;
    size_t movementReady = 0, movementExpected = 0;
    std::set<std::tuple<const cgltf_data*, const Clip*, const HandModels*, unsigned, unsigned>> basePlans;
    bool baseFull = false, preferShared = false;
    // A palette has 512 light levels and three outline states. Populate
    // individual entries only when visible. Zero marks an unused entry.
    struct ColorTable
    {
        UINT16 tint = 0;
        std::optional<PaletteRamp> pants;
        UINT32 resolved[3 * 512]{};
    };
    std::array<std::map<const PaletteReplacementType*, ColorTable>, 4> paletteTables;
    size_t queuedBytes = 0;

    using Clock = std::chrono::steady_clock;
    struct Timing
    {
        size_t count = 0;
        double total = 0, worst = 0;
        void Add(JobTimes::Stamp a, JobTimes::Stamp b)
        {
            if (a == JobTimes::Stamp{} || b < a)
                return;
            const double ms = std::chrono::duration<double, std::milli>(b - a).count();
            ++count;
            total += ms;
            worst = (std::max)(worst, ms);
        }
        void Print(std::ostream& out, const char* name) const
        {
            if (count)
                out << ' ' << name << '=' << total / count << '/' << worst << '/' << count;
        }
    };
    struct Runtime
    {
        Clock::time_point start{};
        size_t hits = 0, compatible = 0, base = 0, vanilla = 0, assets = 0, unmapped = 0;
        size_t gpu = 0, cpu = 0, failed = 0, rejected = 0, replaced = 0, predictions = 0;
        size_t peak = 0, samples = 0, busy = 0, full = 0, backlog = 0, syncMiss = 0;
        size_t compactViews = 0, expandedViews = 0;
        size_t meshHits = 0, meshUploads = 0;
        uint64_t meshBytes = 0;
        size_t poseRows = 0, poseViews = 0;
        size_t heavyPeak = 0, heavyDeferrals = 0;
        size_t cycleSheets = 0, cyclePoses = 0, cycleSplits = 0;
        size_t skinBatches = 0, packedViews = 0, oversized = 0, transferBytes = 0;
        size_t peakReadbacks = 0, overlapStarts = 0, eventWaits = 0, eventFallbacks = 0;
        size_t watchdogMs = 0, watchdogStarts = 0;
        size_t eventProbes = 0, mapEarly = 0, mapBusy = 0, mapParks = 0;
        Timing signalWait, afterSignal;
        DrawProfile drawProfile;
        AppearanceStats appearance;
        SpriteCache::Profile spriteProfile;
        Timing loopToDraw, serviceGap, early, heavyReadyWait, publishTime;
        size_t earlyStarts = 0, readyWorkers = 0, heavyBlockedReady = 0;
        Timing beforeDraw, beforePresent, afterPresent, background, demandedCollect;
        size_t presentStarts = 0;
        size_t predictionStarts = 0, lateStarts = 0, peakPredictions = 0;
        Timing visibleWait, predictionWait, launch, pose, gpuLock, submit, readback, finish, software, job, collect, sync;
    } stats;
    Clock::time_point loopStart{}, lastService{};
    struct CharacterStats
    {
        std::string name;
        unsigned slot = 0, state = 0, delay = 0, direction = 0, frame = 0;
        unsigned draws = 0, substitutes = 0, missing = 0, requestedChanges = 0, shownChanges = 0;
        double distance = 0;
        UINT32 duration = 0;
        float requested = -1, shown = -1;
    };
    struct LastPosition
    {
        UINT32 id, time;
        unsigned state;
        float x, y;
    };
    std::map<unsigned, LastPosition> positions;
    std::map<std::pair<UINT32, unsigned>, CharacterStats> characters;
    bool loading = false;
    bool Logging() const { return config.runtimeLog && !loading; }
    Clock::time_point nextScan{};
    std::array<std::array<UINT16, 3>, MAX_NUM_SOLDIERS> hands{};
    std::map<std::pair<unsigned, unsigned>, PreloadJob> planned;
    std::list<PreloadJob> movement;
    struct Batch
    {
        SpriteKey key;
        std::vector<std::pair<unsigned, RenderedSprite>> sprites;
        std::optional<PosedFrame> remaining;
        bool hardware = false, skinned = false, multi = false;
    };
    struct Request
    {
        unsigned owner;
        SpriteKey key;
        bool turns;
        bool uncovered;
        Clock::time_point queued;
        unsigned age = 0;
        Clock::time_point due{};
    };
    std::list<Request> visible, upcoming;
    SpriteKey forecastKey{}; // Game-thread scratch. Queued requests own their copies.
    // Capacity pressure is local to each insertion, never a sector-wide latch.

    enum class CycleQueue { Preload, Shared, Movement };
    struct Worker
    {
        std::unique_ptr<SpriteRaster> raster;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> readback;
        SpriteKey key{};
        std::optional<PreloadJob> extraSamples;
        CycleQueue source = CycleQueue::Preload;
        std::vector<SpriteKey> predictions;
        // Absolute facing bits per pose. A demand for one view must not
        // promote that direction across the entire background sheet.
        std::array<unsigned, 8> demandedViews{};
        bool HeavyBatch() const { return extraSamples && mask == 255; }
        unsigned ViewsPerPose() const { return HeavyBatch() ? 8u : 1u; }
        unsigned mask = 0, demanded = 0;
        bool discard = false, prediction = false;
        std::atomic<bool> yieldTurns{false};
        // Submission releases a preparation lane, not the staging texture.
        // The future still owns this slot until the game thread collects it.
        GltfGpu::ReadbackSlot pipeline;
        // Destroy the future before any scratch data used by its task.
        std::future<Batch> task;
    };
    // Four preparation lanes plus up to four independent readback slots.
    // No thread waits for a slot. The scheduler only starts work that fits.
    // Auto-reset wakeup only. Occupied() determines capacity, so coalesced
    // or stale signals from a discarded generation cannot overbook lanes.
    // Destroy the handle after every worker future has joined.
    std::unique_ptr<void, GltfGpu::ReadbackSlot::CloseEvent> laneReady;
    unsigned laneWakes = 0;
    std::array<Worker, 8> workers;

    unsigned ReadbackSlots() const
    {
        return config.useGpu && config.asyncRendering && !FAILED(gpu.Status())
            ? config.readbackSlots : 0;
    }

    struct Occupancy
    {
        unsigned total = 0, reading = 0, heavy = 0;
        unsigned Lanes(unsigned extra) const
        {
            return total - (std::min)(reading, extra);
        }
    };

    Occupancy Occupied(bool includeDiscarded = true) const
    {
        Occupancy result;
        for (const auto& worker : workers)
            if (worker.task.valid() && (includeDiscarded || !worker.discard))
            {
                ++result.total;
                result.heavy += worker.HeavyBatch();
                result.reading += worker.pipeline.reading.load();
            }
        return result;
    }

    bool InFlight(const SpriteKey& key, bool demand)
    {
        const unsigned bit = 1u << key.direction;
        for (auto& worker : workers)
        {
            if (!worker.task.valid() || worker.discard || !(worker.mask & bit)) continue;
            size_t index = 0;
            if (!worker.key.SamePose(key))
            {
                const auto cell = std::find_if(worker.predictions.begin(), worker.predictions.end(),
                    [&](const SpriteKey& pose) { return pose.SamePose(key); });
                if (cell == worker.predictions.end()) continue;
                index = cell - worker.predictions.begin();
            }
            if (demand)
            {
                worker.demanded |= bit;
                worker.demandedViews[index] |= bit;
            }
            return true;
        }
        return false;
    }

    bool Submit(Worker& worker, SpriteKey key, bool turns, PosedFrame frame = {},
                bool demand = false, bool queueTurns = false, const Request* forecast = nullptr,
                const PreloadJob* partner = nullptr, CycleQueue source = CycleQueue::Preload)
    {
        if (key.base && baseFull)
            return false;
        unsigned mask = 0;
        const auto start = key.direction;
        for (unsigned i = 0; i < (turns ? 8u : 1u); ++i)
        {
            key.direction = (start + i) % 8;
            // Touch reused player views so older sector entries are evicted first.
            const bool cached = loadingPlayer ? cache.Find(key) != nullptr : cache.Contains(key);
            if (!cached && !InFlight(key, demand))
                mask |= 1u << key.direction;
        }
        if (!mask)
            return false;
        key.direction = start;
        if (!worker.raster)
            worker.raster = std::make_unique<SpriteRaster>();
        const bool posed = !frame.parts.empty();
        auto sources = std::make_unique<WarmSources>(config, key);
        auto* scratch = worker.raster.get();
        worker.demandedViews.fill(demand ? mask : 0);
        worker.extraSamples.reset();
        worker.predictions.clear();
        // Take a consecutive run of complete, unclaimed poses. Stop at
        // partial coverage so the regular scheduler can fill its gaps.
        // Single-facing cycles use the prediction layout. Complete eight-view
        // sheets need the compact canvas. Never batch a partial turn mask.
        if (!key.effect && partner && (!turns || (mask == 255 && sources->spriteResolution == 128)) &&
            sources->useGpu && sources->gpuSkinning &&
            sources->gpuMeshBytes && sources->gpuPoseLimit >= 2 && gpu.CanSkin())
        {
            auto job = *partner;
            worker.predictions.push_back(key);
            while (job.next < job.count && worker.predictions.size() < sources->gpuPoseLimit)
            {
                const auto next = job.Sample();
                if (std::any_of(worker.predictions.begin(), worker.predictions.end(),
                                [&](const SpriteKey& pose) { return pose.SamePose(next); }))
                    break;
                auto view = next;
                const unsigned views = turns ? 8u : 1u;
                unsigned i = 0;
                for (; i < views; ++i)
                {
                    view.direction = (next.direction + i) % 8;
                    if (cache.Contains(view) || InFlight(view, false)) break;
                }
                if (i != views) break;
                worker.predictions.push_back(next);
                ++job.next;
            }
            if (worker.predictions.size() > 1)
            {
                worker.extraSamples = *partner;
                worker.source = source;
            }
            else worker.predictions.clear();
        }
        if (!key.effect && forecast && sources->useGpu && sources->gpuSkinning && sources->gpuMeshBytes &&
            sources->gpuPoseLimit > 1 && gpu.CanSkin())
        {
            // Only take existing predictions for this actor. Never wait for
            // more frames or pull speculative work into a visible request.
            worker.predictions.push_back(key);
            for (auto it = upcoming.begin(); it != upcoming.end() && worker.predictions.size() < sources->gpuPoseLimit;)
            {
                const auto& next = it->key;
                if (it->owner != forecast->owner || next.direction != key.direction || !next.SameAppearance(key))
                {
                    ++it;
                    continue;
                }
                if (!cache.Contains(next) && !InFlight(next, false) &&
                    std::find(worker.predictions.begin(), worker.predictions.end(), next) == worker.predictions.end())
                    worker.predictions.push_back(next);
                it = upcoming.erase(it);
            }
        }
        worker.key = key;
        worker.mask = mask;
        worker.demanded = demand ? mask : 0;
        worker.discard = false;
        worker.prediction = false;
        scratch->times = {};
        if (Logging())
            scratch->times.submitted = Clock::now();
        worker.yieldTurns.store(false);
        worker.pipeline.reading.store(false);
        worker.pipeline.laneReady = loading && ReadbackSlots() ? laneReady.get() : nullptr;
        worker.task = std::async(std::launch::async,
            [this, scratch, shared = preparation, sources = std::move(sources), key = std::move(key), mask, posed, queueTurns, &worker,
             frame = std::move(frame)]() mutable {
                auto& times = scratch->times;
                times.started = times.Now();
                JobTimes::Finish done{times};
                Batch result{key, {}};
                const auto finish = [&]() {
                    if (sources->compressSprites)
                        for (auto& view : result.sprites) view.second.Compress();
                    return std::move(result);
                };
                if (!posed && !PrepareFrame(*sources, key, frame, *shared, gpu.CanSkin()))
                    return finish();
                PosedFrame row;
                if (worker.predictions.size() > 1 && !frame.palette.empty())
                {
                    row.viewsPerPose = worker.ViewsPerPose();
                    row.AppendPose(frame);
                    for (size_t i = 1; i < worker.predictions.size(); ++i)
                    {
                        PosedFrame next;
                        if (!PrepareFrame(*sources, worker.predictions[i], next, *shared, true) || next.palette.empty())
                            break;
                        row.AppendPose(next);
                    }
                }
                if (!posed)
                    times.prepared = times.Now();
                scratch->UpdateOutline(*sources);
                if (row.anchors.size() == worker.predictions.size() && row.anchors.size() > 1 &&
                    gpu.Draw(*scratch, *sources, row, key.direction, mask, worker.readback, result.sprites,
                             sources->readbackSlots ? &worker.pipeline : nullptr))
                {
                    result.hardware = result.skinned = result.multi = true;
                    return finish();
                }
                if (sources->useGpu && gpu.Draw(*scratch, *sources, frame, key.direction, mask,
                                                worker.readback, result.sprites,
                                                sources->readbackSlots ? &worker.pipeline : nullptr))
                {
                    result.hardware = true;
                    result.skinned = !frame.palette.empty();
                    if (queueTurns)
                        result.remaining.emplace(std::move(frame));
                    return finish();
                }
                if (!frame.palette.empty())
                {
                    frame = {};
                    if (!PrepareFrame(*sources, key, frame, *shared, false)) return finish();
                }
                const auto keepAlive = PinOversized(frame, *sources);
                for (unsigned i = 0; i < 8; ++i)
                {
                    key.direction = (result.key.direction + i) % 8;
                    if (!(mask & (1u << key.direction)))
                        continue;
                    if (!key.base && worker.yieldTurns.load() && !result.sprites.empty())
                    {
                        result.remaining.emplace(std::move(frame));
                        break;
                    }
                    if (auto sprite = scratch->Draw(*sources, key, frame))
                        result.sprites.emplace_back(key.direction, std::move(*sprite));
                }
                if (queueTurns && !result.sprites.empty())
                    result.remaining.emplace(std::move(frame));
                return finish();
            });
        return true;
    }

    void RetryCycle(const Worker& worker)
    {
        const auto& job = *worker.extraSamples;
        if (worker.source == CycleQueue::Movement)
        {
            // Equipment and movement plans can change while the GPU is busy.
            const auto plan = planned.find({job.owner, job.movementState});
            if (plan == planned.end()) return;
            const auto& current = plan->second;
            if (current.clip != job.clip || current.count != job.count ||
                current.fillDirections != job.fillDirections || !current.key.SamePose(job.key) ||
                (!job.fillDirections && current.key.direction != job.key.direction)) return;
        }
        auto& queue = worker.source == CycleQueue::Movement ? movement :
                      worker.source == CycleQueue::Shared ? sharedPoses : preload;
        // The first pose already took the ordinary GPU/CPU fallback path.
        // Keep the original sample count so normalized clip times stay exact.
        for (size_t i = worker.predictions.size() - 1; i > 0; --i)
        {
            auto retry = job;
            retry.next += static_cast<unsigned>(i - 1);
            retry.singleRetry = true;
            queue.push_front(std::move(retry));
        }
    }

    static bool Ready(const Worker& worker)
    {
        return worker.task.valid() &&
            worker.task.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready;
    }

    void Collect(Worker& worker, SpriteService point)
    {
        if (!Ready(worker)) return;
        if (Logging()) ++stats.readyWorkers;
        auto batch = worker.task.get();
        if (worker.discard)
            return;
        if (worker.extraSamples)
        {
            if (loading)
            {
                if (batch.multi)
                {
                    ++preloadSheets;
                    batchedPoses += worker.predictions.size();
                }
                else ++splitSheets;
            }
            if (!batch.multi) RetryCycle(worker);
        }
        const auto& t = worker.raster->times;
        const bool measured = Logging() && t.submitted != JobTimes::Stamp{};
        if (measured)
        {
            if (worker.extraSamples)
            {
                if (batch.multi)
                {
                    ++stats.cycleSheets;
                    stats.cyclePoses += worker.predictions.size();
                }
                else ++stats.cycleSplits;
            }
            (batch.hardware ? stats.gpu : stats.cpu) += batch.sprites.size();
            stats.failed += batch.sprites.empty();
            stats.launch.Add(t.submitted, t.started);
            stats.pose.Add(t.started, t.prepared);
            stats.job.Add(t.started, t.finished);
            const auto pickedUp = Clock::now();
            stats.collect.Add(t.finished, pickedUp);
            if (worker.HeavyBatch()) stats.heavyReadyWait.Add(t.finished, pickedUp);
            if (worker.demanded)
                stats.demandedCollect.Add(t.finished, pickedUp);
            switch (point)
            {
            case SpriteService::Early: stats.early.Add(t.finished, pickedUp); break;
            case SpriteService::BeforeDraw: stats.beforeDraw.Add(t.finished, pickedUp); break;
            case SpriteService::BeforePresent: stats.beforePresent.Add(t.finished, pickedUp); break;
            case SpriteService::AfterPresent: stats.afterPresent.Add(t.finished, pickedUp); break;
            case SpriteService::Background: stats.background.Add(t.finished, pickedUp); break;
            case SpriteService::Preload: break;
            }
            if (batch.hardware)
            {
                stats.skinBatches += batch.skinned;
                if (batch.multi) { ++stats.poseRows; stats.poseViews += batch.sprites.size(); }
                if (t.compact) stats.compactViews += batch.sprites.size();
                if (t.expanded) stats.expandedViews += batch.sprites.size();
                if (t.packed) stats.packedViews += batch.sprites.size();
                stats.oversized += t.oversized;
                stats.transferBytes += t.transferBytes;
                stats.meshHits += t.meshHits;
                stats.meshUploads += t.meshUploads;
                stats.meshBytes += t.meshBytes;
                stats.gpuLock.Add(t.locking, t.locked);
                stats.submit.Add(t.locked, t.sent);
                stats.eventWaits += t.eventWait;
                stats.eventFallbacks += t.eventFallback;
                stats.watchdogMs += t.watchdogMs;
                stats.watchdogStarts += t.watchdogStarts;
                stats.eventProbes += t.eventProbes;
                stats.mapEarly += t.mapEarly;
                stats.mapBusy += t.mapBusy;
                stats.mapParks += t.mapParks;
                if (t.signaled != JobTimes::Stamp{})
                {
                    stats.signalWait.Add(t.sent, t.signaled);
                    stats.afterSignal.Add(t.signaled, t.mapped);
                }
                stats.readback.Add(t.sent, t.mapped);
                stats.finish.Add(t.mapped, t.finished);
            }
            else if (!batch.sprites.empty())
                stats.software.Add(t.prepared == JobTimes::Stamp{} ? t.started : t.prepared, t.finished);
        }
        (batch.hardware ? gpuViews : cpuViews) += batch.sprites.size();
        if (batch.skinned) gpuSkinViews += batch.sprites.size();
        if (batch.remaining)
            QueueDirections(batch.key, std::move(*batch.remaining));
        auto* profile = measured && config.profileSpriteCache ? &stats.spriteProfile : nullptr;
        const unsigned views = worker.ViewsPerPose();
        unsigned lastPose = ~0u;
        const auto publishing = measured ? Clock::now() : Clock::time_point{};
        for (auto& view : batch.sprites)
        {
            const unsigned pose = batch.multi ? view.first / views : 0;
            if (batch.multi)
            {
                const auto& sample = worker.predictions[pose];
                if (lastPose != pose)
                {
                    batch.key = sample;
                    lastPose = pose;
                }
                batch.key.direction = (sample.direction + view.first % views) % 8;
            }
            else batch.key.direction = view.first;
            const bool demand = (worker.demandedViews[pose] & (1u << batch.key.direction)) != 0;
            if (!cache.Store(batch.key, std::move(view.second), !demand, worker.prediction, profile))
            {
                if (measured) ++stats.rejected;
                if (batch.key.base)
                    baseFull = true;
            }
        }
        if (measured) stats.publishTime.Add(publishing, Clock::now());
    }

    void RequestVisible(unsigned owner, const SpriteKey& key, bool turns, bool uncovered, bool cached)
    {
        const auto it = std::find_if(visible.begin(), visible.end(),
            [owner](const Request& request) { return request.owner == owner; });
        const bool same = it != visible.end() && it->key == key;
        if (Logging() && it != visible.end() && !same)
            ++stats.replaced;
        if (cached || InFlight(key, true))
        {
            if (it != visible.end()) visible.erase(it);
        }
        else if (it == visible.end())
            visible.push_back({owner, key, turns, uncovered, Logging() ? Clock::now() : Clock::time_point{}});
        else if (same)
        {
            it->turns = turns;
            it->uncovered = uncovered;
        }
        else
            *it = {owner, key, turns, uncovered, Logging() ? Clock::now() : Clock::time_point{}, it->age};
    }

    struct Forecast
    {
        float time;
        Clock::time_point due;
        bool queued = false;
        ParticleSamples particle;
    };

    // A held pose can have many particle samples, and a single particle
    // sample can span several poses. Predict the next change of either clock.
    static unsigned ForecastEffect(std::array<Forecast, 8>& samples, unsigned limit,
        const SpriteKey& key, const Clip& clip, ClipRange range, unsigned pose, unsigned count,
        UINT32 elapsed, int remaining, int delay, Clock::time_point now, std::vector<TrackClock> tracks)
    {
        tracks.resize(key.effect->layers.size());
        double currentPose = TimelinePose(clip, range, key.time);
        const double duration = double(range.last) - clip.startTime.value_or(range.first);
        const double infinity = std::numeric_limits<double>::infinity();
        double nextFrame = (std::max)(remaining, 1);
        double ms = 0;
        unsigned n = 0;
        for (unsigned attempt = 0; attempt < limit * 2 && n < limit; ++attempt)
        {
            const double seconds = (elapsed + ms) * 0.001;
            double wait = infinity;
            for (size_t i = 0; i < key.effect->layers.size(); ++i)
            {
                const auto& layer = key.effect->layers[i];
                const auto& track = *layer.clip;
                if (track.particleSync || !track.Active(currentPose, clip.samplesPerSecond)) continue;
                double nextChange;
                layer.Sample(track.Timed() ? tracks[i].Seconds(track, currentPose, clip.samplesPerSecond, seconds)
                                           : seconds, &nextChange);
                wait = (std::min)(wait, nextChange);
            }
            if (clip.playback == Playback::Independent)
            {
                double position = seconds * clip.speed;
                nextFrame = infinity;
                if (duration > 0 && (clip.loop || position < duration))
                {
                    if (clip.loop) position = std::fmod(position, duration);
                    const double boundary = (std::floor(position * clip.samplesPerSecond) + 1) / clip.samplesPerSecond;
                    nextFrame = ms + ((std::min)(duration, boundary) - position) * 1000 / clip.speed;
                }
            }
            const double next = (std::min)(nextFrame, ms + wait * 1000);
            if (next > 60000) break;
            ms = (std::max)(ms + 1, std::ceil(next - 1e-7));
            if (clip.playback != Playback::Independent && ms >= nextFrame)
            {
                nextFrame += (std::max)(1, delay);
                ++pose;
                if (clip.playback == Playback::Legacy || clip.speed == 1.0)
                    pose = clip.loop ? pose % count : (std::min)(pose, count - 1);
            }
            const auto future = elapsed + static_cast<UINT32>(ms);
            const auto time = SampleTime(clip, range, pose, count, future);
            ParticleSamples particle;
            const double nextPose = TimelinePose(clip, range, time);
            if (clip.loop && nextPose < currentPose) tracks.clear();
            currentPose = nextPose;
            key.effect->Sample(particle, clip, range, count, time, future * 0.001, &tracks);
            if ((time == key.time && particle == key.particle) ||
                std::any_of(samples.begin(), samples.begin()+n, [&](const Forecast& f) {
                    return f.time == time && f.particle == particle;
                })) continue;
            samples[n++] = {time, now + std::chrono::milliseconds(static_cast<int>(ms)), false, particle};
        }
        return n;
    }

    // Deadlines are scheduling estimates only. Never advance the soldier's clock.
    static unsigned ForecastSamples(std::array<Forecast, 8>& samples, unsigned limit,
        const Clip& clip, ClipRange range, unsigned pose, unsigned count, float current,
        UINT32 elapsed, int remaining, int delay, Clock::time_point now)
    {
        if (!limit || !count) return 0;
        const float start = clip.startTime.value_or(range.first);
        const double fps = clip.samplesPerSecond;
        const double duration = static_cast<double>(range.last) - start;
        double sample = std::round((current - start) * fps);
        double clipOffset = 0;
        if (clip.playback == Playback::Independent)
        {
            if (duration <= 0 || clip.speed <= 0 || fps <= 0 || (!clip.loop && current >= range.last))
                return 0;
            const double seconds = elapsed * 0.001 * clip.speed;
            clipOffset = -(clip.loop ? std::fmod(seconds, duration) : seconds);
        }
        unsigned n = 0;
        for (unsigned step = 1; step <= limit; ++step)
        {
            float time;
            double ms;
            if (clip.playback == Playback::Independent)
            {
                double offset = ++sample / fps;
                time = IndependentSample(start, sample, clip.samplesPerSecond);
                if (time >= range.last)
                {
                    offset = duration;
                    time = clip.loop ? start : range.last;
                    sample = 0;
                }
                ms = (clipOffset + offset) * 1000.0 / clip.speed;
                if (clip.loop && time == start) clipOffset += duration;
            }
            else
            {
                unsigned frame = pose + step;
                if (clip.playback == Playback::Legacy || clip.speed == 1.0)
                    frame = clip.loop ? frame % count : (std::min)(frame, count - 1);
                time = SampleTime(clip, range, frame, count, 0);
                ms = (std::max)(0, remaining) + (step - 1.0) * (std::max)(1, delay);
            }
            if (time == current || std::any_of(samples.begin(), samples.begin() + n,
                [time](const Forecast& f) { return f.time == time; }))
                break;
            samples[n++] = {time, now + std::chrono::milliseconds(
                static_cast<int>(std::clamp(ms, 0.0, 60000.0)))};
            if (!clip.loop && clip.playback == Playback::Independent && time == range.last) break;
        }
        return n;
    }

    void Predict(const SOLDIERTYPE& soldier, const SpriteKey& key, const Clip& clip,
                 ClipRange range, unsigned pose, unsigned count, UINT32 elapsed)
    {
        if (!config.predictFrames) return;
        const unsigned owner = soldier.ubID;
        const auto now = Clock::now();
        std::array<Forecast, 8> samples{};
        const unsigned n = soldier.flags.fPauseAllAnimation ? 0 :
            key.effect && key.effect->independent && count ? ForecastEffect(samples, config.predictFrames, key, clip, range, pose, count,
                elapsed, soldier.timeCounters.UpdateCounter, soldier.sAniDelay, now,
                owner < clocks.size() ? clocks[owner].tracks : std::vector<TrackClock>{}) :
            ForecastSamples(samples, config.predictFrames, clip, range, pose, count, key.time,
                            elapsed, soldier.timeCounters.UpdateCounter, soldier.sAniDelay, now);
        if (key.effect && !key.effect->independent)
            for (unsigned i = 0; i < n; ++i)
                key.effect->Sample(samples[i].particle, clip, range, count, samples[i].time, 0);
        // Keep overlapping samples in place across draws. A turn, outfit change
        // or interruption removes obsolete requests before dispatch.
        for (auto it = upcoming.begin(); it != upcoming.end();)
        {
            if (it->owner != owner) { ++it; continue; }
            const auto end = samples.begin() + n;
            const auto found = std::find_if(samples.begin(), end,
                [&](const Forecast& f) { return f.time == it->key.time && f.particle == it->key.particle; });
            if (found != end && it->key.direction == key.direction && it->key.SameAppearance(key))
            {
                found->queued = true;
                it->due = found->due;
                ++it;
            }
            else
            {
                if (Logging()) ++stats.predictions;
                it = upcoming.erase(it);
            }
        }
        // Reuse vector capacity. Never mutate the key shared with the drawing pass.
        bool initialized = false;
        for (unsigned i = 0; i < n; ++i)
        {
            if (samples[i].queued) continue;
            if (!initialized)
            {
                forecastKey = key;
                initialized = true;
            }
            forecastKey.time = samples[i].time;
            forecastKey.particle = samples[i].particle;
            if (!cache.Contains(forecastKey) && !InFlight(forecastKey, false))
                upcoming.push_back({owner, forecastKey, false, false, now, 0, samples[i].due});
        }
        if (Logging()) stats.peakPredictions = (std::max)(stats.peakPredictions, upcoming.size());
    }

    const RenderedSprite* Render(const SpriteKey& key, const PosedFrame& frame, bool speculative)
    {
        GltfGpu::Views views;
        if (config.useGpu && gpu.Draw(raster, config, frame, key.direction, 1u << key.direction, staging, views))
        {
            if (config.compressSprites) views.front().second.Compress();
            return cache.Store(key, std::move(views.front().second), speculative);
        }
        PosedFrame software;
        if (!frame.palette.empty() && !PrepareFrame(config, key, software, *preparation, false))
            return nullptr;
        const auto& cpuFrame = frame.palette.empty() ? frame : software;
        const auto keepAlive = PinOversized(cpuFrame, config);
        if (auto sprite = raster.Draw(config, key, cpuFrame))
        {
            if (config.compressSprites) sprite->Compress();
            return cache.Store(key, std::move(*sprite), speculative);
        }
        return nullptr;
    }

    void QueueDirections(SpriteKey key, PosedFrame&& frame)
    {
        if (config.renderAllDirections && config.spriteCacheBytes &&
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
    }

public:
    explicit FacingRenderer(Config& settings) : config(settings), cache(settings.spriteCacheBytes),
        preparation(std::make_shared<SharedPreparation>(settings))
    {
        gpu.ResetMeshes(config.gpuMeshBytes, config);
        raster.UpdateOutline(config);
    }

    bool ReloadSettings()
    {
        if (!config.ReloadSettings())
            return false;
        ResetSector();
        gpu.ResetMeshes(config.gpuMeshBytes, config);
        cache.Reset(config.spriteCacheBytes);
        raster.UpdateOutline(config);
        return true;
    }

    const RenderedSprite* Demand(SpriteKey key, bool fillDirections)
    {
        if (const auto* hit = cache.Find(key))
            return hit;
        for (const auto& job : pending)
            if (job.key.SamePose(key))
                return Render(key, job.frame, false);

        PosedFrame frame;
        if (!PrepareFrame(config, key, frame, *preparation, gpu.CanSkin()))
            return nullptr;
        const auto* result = Render(key, frame, false);
        if (result && fillDirections)
            QueueDirections(std::move(key), std::move(frame));
        return result;
    }

    const ParticleEffect* GroundEffect(const Clip& binding)
    {
        if (binding.ground.particleFile.empty() || !binding.groundOpacity) return nullptr;
        auto found = pools.find(&binding);
        if (found == pools.end())
        {
            const auto* asset = config.Load(binding.ground.particleFile);
            if (!asset)
            {
                if (config.AvailableOrPending(binding.ground.particleFile)) config.corpseRedrawPending = true;
                return nullptr;
            }
            auto& group = pools[&binding];
            ParticleEffect layer;
            if (layer.ReadMorph(*asset, binding.ground) || layer.Read(*asset, binding.ground, 0))
                group.layers.push_back(std::move(layer));
            found = pools.find(&binding);
        }
        return found->second.layers.empty() ? nullptr : &found->second.layers.front();
    }

    using GroundLayer = std::shared_ptr<const CroppedLayer<UINT32>>;
    GroundLayer RenderGround(const SpriteKey& combined, const Clip& binding, size_t sample)
    {
        PosedFrame ground;
        size_t remaining = 1000000;
        PoseProfile::Sample profile(nullptr);
        const NodeIndex empty;
        const auto& layer = pools.at(&binding).layers.front();
        if (!AppendParticles(config, ground, combined, layer, remaining, sample,
                PoseNodes{empty, nullptr}, *preparation, profile)) return {};
        if (auto pool = raster.Draw(config, combined, ground))
        {
            if (config.compressSprites) pool->body.Compress();
            return std::make_shared<CroppedLayer<UINT32>>(std::move(pool->body));
        }
        return {};
    }

    // Repeated bounds and draw passes share the same small ground layer.
    GroundLayer liveGround;
    const Clip* liveBinding = nullptr;
    unsigned liveDirection = 0;
    size_t liveSample = 0;
    GroundLayer LiveGround(const SpriteKey& key, const Clip& binding, size_t sample)
    {
        if (!sample) return {};
        if (liveBinding != &binding || liveDirection != key.direction || liveSample != sample)
        {
            liveBinding = &binding;
            liveDirection = key.direction;
            liveSample = sample;
            liveGround = RenderGround(key, binding, sample);
        }
        return liveGround;
    }

    // Only the ground geometry changes. Reuse the already shaded corpse and
    // store the completed pair under one cache key, retaining terrain blending.
    const RenderedSprite* CorpseSprite(SpriteKey key, const Clip& binding, size_t sample)
    {
        if (!sample) return Demand(key, true);
        auto combined = key;
        combined.effect = &pools.at(&binding);
        combined.particle = {sample};
        if (const auto* hit = cache.Find(combined)) return hit;
        const auto* body = Demand(key, true);
        if (!body) return nullptr;
        RenderedSprite result = *body;
        result.ground = RenderGround(combined, binding, sample);
        return cache.Store(combined, std::move(result));
    }

    using BodyTables = std::array<ColorTable*, 4>;

    Appearance& AppearanceFor(const SOLDIERTYPE& soldier)
    {
        const unsigned slot = soldier.ubID;
        const bool tracked = slot < appearances.size();
        auto& a = tracked ? appearances[slot] : untracked;
        const unsigned revision = tracked ? equipmentRevision[slot] : 0;
        const auto& inv = soldier.inv.get();
        const auto item = [&](unsigned pos) -> UINT16 { return pos < inv.size() ? inv[pos].usItem : 0; };
        // Hand IDs are cheap guards for direct AI/script writes and clip overrides.
        const auto main = item(HANDPOS), off = item(SECONDHANDPOS);
        const bool identity = a.valid && a.identity != soldier.uiUniqueSoldierIdValue;
        const bool assets = a.valid && a.assets != config.assetRevision;
        const bool notified = a.revision != revision || a.global != globalEquipmentRevision;
        const bool handsChanged = a.mainHand != main || a.offHand != off;
        const bool stable = tracked && a.valid && !identity && !assets && !notified &&
            a.body == soldier.ubBodyType && a.profile == soldier.ubProfile;
        auto* counters = Logging() ? &stats.appearance : nullptr;
        // A periodic audit cannot change the key between bounds and blit.
        // Explicit events and hand changes still take effect immediately.
        const bool sameCycle = a.lastCheckedCycle == guiGameCycleCounter;
        a.lastCheckedCycle = guiGameCycleCounter;
        if (stable && !handsChanged && (sameCycle || !config.equipmentAuditMs || Clock::now() < a.audit))
        {
            if (counters) ++counters->hits;
            return a;
        }

        auto worn = config.Equipped(soldier);
        const auto* defaults = config.HandDefaults(soldier);
        const bool changed = handsChanged || a.worn != worn || a.defaults != defaults;
        a.audit = Clock::now() + std::chrono::milliseconds(config.equipmentAuditMs);
        if (stable && !handsChanged && counters) ++counters->audits;
        if (stable && !changed)
        {
            if (counters) ++counters->hits;
            return a;
        }
        if (counters)
        {
            ++counters->rebuilds;
            counters->assets += assets;
            counters->identities += identity;
            counters->missed += stable && changed;
        }
        const bool profile = counters && config.profileSpriteDraw;
        const auto lookupStart = profile ? Clock::now() : Clock::time_point{};
        const auto body = config.bodies.find(soldier.ubBodyType);
        const auto* model = body == config.bodies.end() ? nullptr : config.Load(body->second);
        std::vector<const Gear*> ready;
        ready.reserve(worn.size());
        for (const auto* gear : worn)
            if (config.Load(gear->path)) ready.push_back(gear);
        const auto canonicalStart = profile ? Clock::now() : Clock::time_point{};
        for (auto& gear : ready) gear = *config.visuals.insert(gear).first;
        if (profile)
        {
            counters->assetMs += std::chrono::duration<double, std::milli>(canonicalStart - lookupStart).count();
            counters->canonicalMs += std::chrono::duration<double, std::milli>(Clock::now() - canonicalStart).count();
        }

        if (tracked && a.valid && (identity || changed || a.profile != soldier.ubProfile ||
            a.body != soldier.ubBodyType || a.model != model || a.key.equipment != ready))
        {
            CancelRequests(slot);
            cache.outfits.erase(slot);
            movement.remove_if([slot](const PreloadJob& job) { return job.owner == slot; });
            preload.remove_if([slot](const PreloadJob& job) { return job.owner == slot; });
            auto it = planned.lower_bound({slot, 0});
            while (it != planned.end() && it->first.first == slot) it = planned.erase(it);
            nextScan = {};
        }
        a.identity = soldier.uiUniqueSoldierIdValue;
        a.body = soldier.ubBodyType;
        a.profile = soldier.ubProfile;
        a.mainHand = main;
        a.offHand = off;
        a.model = model;
        a.defaults = defaults;
        a.worn = std::move(worn);
        a.key.equipment = std::move(ready);
        a.revision = revision;
        a.global = globalEquipmentRevision;
        a.assets = config.assetRevision;
        a.lastState = ~0u;
        a.valid = tracked;
        return a;
    }

    const Clip* ClipFor(Appearance& a, const SOLDIERTYPE& soldier, unsigned state, UINT16 surface)
    {
        if (a.lastState == state && a.lastSurface == surface)
        {
            if (Logging()) ++stats.appearance.clipHits;
            return a.lastClip;
        }
        if (Logging()) ++stats.appearance.clipMisses;
        a.lastState = state;
        a.lastSurface = surface;
        return a.lastClip = config.FindClip(soldier, state, surface, a.worn);
    }

    SpriteKey* KeyFor(Appearance& a, const Clip& clip, unsigned direction)
    {
        if (direction >= 8) return nullptr;
        if (animationRevision != config.assetRevision)
        {
            animations.clear();
            animationRevision = config.assetRevision;
        }
        auto binding = animations.try_emplace(&clip, nullptr);
        if (binding.second)
        {
            const bool profile = Logging() && config.profileSpriteDraw;
            const auto start = profile ? Clock::now() : Clock::time_point{};
            const auto* asset = config.Load(clip.path);
            if (!clip.flashFile.empty()) config.Load(clip.flashFile);
            const auto select = profile ? Clock::now() : Clock::time_point{};
            if (asset) binding.first->second = SelectAnimation(*asset, clip);
            if (profile)
            {
                stats.appearance.assetMs += std::chrono::duration<double, std::milli>(select - start).count();
                stats.appearance.animationMs += std::chrono::duration<double, std::milli>(Clock::now() - select).count();
            }
        }
        const auto* animation = binding.first->second;
        if (!a.model || !a.model->nodes_count || !animation) return nullptr;
        a.key.model = a.model;
        a.key.animation = animation;
        a.key.direction = direction;
        a.key.time = 0.f;
        a.key.handDefaults = a.defaults;
        a.key.effect = nullptr;
        a.key.particle.clear();
        if (!clip.particles.empty())
        {
            if (!gGameSettings.fOptions[TOPTION_BLOOD_N_GORE] &&
                std::any_of(clip.particles.begin(), clip.particles.end(),
                    [](const ParticleBinding& layer) { return layer.particleGore; })) return nullptr;
            const auto range = config.Range(*animation);
            auto found = effects.find(&clip);
            if (found == effects.end())
            {
                ParticleGroup group;
                for (const auto& layer : clip.particles)
                {
                    const auto* asset = config.Load(layer.particleFile);
                    if (!asset) return nullptr;
                    const auto delayMs = static_cast<UINT32>((std::min)(layer.particleDelay * 1000.0,
                        double((std::numeric_limits<UINT32>::max)())));
                    const float anchor = layer.startFrame
                        ? static_cast<float>((std::min)(double(range.last), clip.startTime.value_or(range.first)
                            + layer.Start(clip.samplesPerSecond)))
                        : SampleTime(clip, range, 0, 1, layer.particleSync ? 0 : delayMs);
                    if (!group.layers.emplace_back().Read(*asset, layer, anchor)) return nullptr;
                    group.independent |= !layer.particleSync;
                }
                found = effects.emplace(&clip, std::move(group)).first;
            }
            a.key.effect = &found->second;
            a.key.effect->Sample(a.key.particle, clip, range, 1, clip.startTime.value_or(range.first), 0);
        }
        a.key.needsAnchor = !clip.flashFile.empty();
        return &a.key;
    }

    void RecordUnmapped(unsigned state) { ++stats.appearance.unmapped[state]; }

    DrawProfile* ActiveProfile()
    {
        return Logging() && config.profileSpriteDraw ? &stats.drawProfile : nullptr;
    }

    struct PaletteRefs
    {
        bool valid = false;
        UINT32 owner = 0;
        PaletteRepID ids[4]{};
        BodyTables tables{};
    };
    PaletteRefs paletteRefs[TOTAL_SOLDIERS]{};
    unsigned knownGeneration = 0;

    void ClearPalettes()
    {
        for (auto& refs : paletteRefs) refs.valid = false;
        for (auto& tables : paletteTables) tables.clear();
        knownGeneration = paletteGeneration;
    }

    template<class Subject>
    BodyTables ColorsFor(const Subject& soldier, DrawProfile* profile, unsigned slot, UINT32 owner)
    {
        if (knownGeneration != paletteGeneration) ClearPalettes();
        auto* cached = slot < TOTAL_SOLDIERS ? &paletteRefs[slot] : nullptr;
        const char* ids[] = {soldier.PantsPal, soldier.VestPal, soldier.SkinPal, soldier.HeadPal};
        if (cached && cached->valid && cached->owner == owner)
        {
            unsigned i = 0;
            while (i < 4 && !std::memcmp(cached->ids[i], ids[i], sizeof(PaletteRepID))) ++i;
            if (i == 4) return cached->tables;
        }
        if (profile) ++profile->paletteRefreshes;
        const PaletteReplacementType* palettes[] = {
            FindPaletteReplacement(soldier.PantsPal), FindPaletteReplacement(soldier.VestPal),
            FindPaletteReplacement(soldier.SkinPal), FindPaletteReplacement(soldier.HeadPal)
        };
        BodyTables result{};
        for (size_t i = 0; i < result.size(); ++i)
        {
            if (!palettes[i])
                continue;
            const auto entry = paletteTables[i].try_emplace(palettes[i]);
            auto& table = entry.first->second;
            if (entry.second)
            {
                table.tint = *PaletteMidtone(palettes[i]);
                if (i == 0)
                    table.pants = MakePaletteRamp(*palettes[i]);
            }
            result[i] = &table;
        }
        if (cached && gpPalRep)
        {
            for (unsigned i = 0; i < 4; ++i)
                std::memcpy(cached->ids[i], ids[i], sizeof(PaletteRepID));
            cached->tables = result;
            cached->owner = owner;
            cached->valid = true;
        }
        return result;
    }

    UINT16 ResolveColor(UINT32 pixel, const BodyTables& tables, DrawProfile* profile)
    {
        const unsigned slot = (pixel >> 17) & 7;
        const unsigned outline = (pixel >> 20) & 3;
        const unsigned level = pixel >> 22;
        auto* table = tables[slot - 1];
        const unsigned index = outline * 512 + level;
        if (table && table->resolved[index])
            return static_cast<UINT16>(table->resolved[index]);

        if (profile) ++profile->paletteMisses;
        // A missing profile palette uses this material's own tint, which can
        // differ across models and must not enter the shared palette table.
        const auto tint = table ? table->tint : static_cast<UINT16>(pixel);
        const auto rgb = GetRGBColor(tint);
        float scale = level / (64.f * 255.f);
        if (slot == 3)
            scale *= config.skinBrightness;
        const Rgb shaded{SGPGetRValue(rgb) * scale, SGPGetGValue(rgb) * scale, SGPGetBValue(rgb) * scale};
        UINT16 result = PackColor(shaded);
        if (table && table->pants)
            result = (*table->pants)[Brightness(shaded)];
        if (config.lighting.grade)
            result = GradeColor(result, config.lighting);
        if (outline)
            result = OutlineColor(result, outline == 1 ? raster.fullRamp : raster.fringeRamp);
        if (table)
            table->resolved[index] = 0x10000u | result;
        return result;
    }

    const RenderedSprite* RequestDraw(const SOLDIERTYPE& soldier, UINT32 elapsed, const SpriteKey& key, bool turns, bool measureOnly,
                                      const Clip& clip, ClipRange range, unsigned pose, unsigned count, DrawSample& sample)
    {
        if (!config.asyncRendering || !config.spriteCacheBytes)
        {
            if (!Logging())
                return Demand(key, turns);
            const auto start = Clock::now();
            const bool hit = cache.Contains(key);
            auto result = Demand(key, turns);
            if (!hit) stats.sync.Add(start, Clock::now());
            if (!measureOnly)
                ++(hit ? stats.hits : result ? stats.syncMiss : stats.vanilla);
            return result;
        }

        const unsigned owner = soldier.ubID;
        if (!measureOnly) cache.outfits[owner] = key.equipment;
        sample.Begin();
        const auto* hit = cache.Find(key);
        const auto* dressed = hit ? hit : cache.Compatible(key);
        sample.Finish(&DrawProfile::lookup);
        RequestVisible(owner, key, turns, !dressed, hit != nullptr);
        // Start an uncovered action immediately if a worker is free. Do
        // not publish completed sprites between dirty bounds and blitting.
        if (!dressed && !visible.empty())
            StartUncovered();
        sample.Finish(&DrawProfile::request);
        if (!measureOnly)
        {
            Predict(soldier, key, clip, range, pose, count, elapsed);
            sample.Finish(&DrawProfile::predict);
        }
        auto result = dressed;
        if (!result)
        {
            result = cache.Compatible(key.Base());
            sample.Finish(&DrawProfile::lookup);
        }
        if (!measureOnly && Logging())
            ++(hit ? stats.hits : dressed ? stats.compatible : result ? stats.base : stats.vanilla);
        return result;
    }

    bool HasPreloadJobs() const { return !preload.empty() || !sharedPoses.empty(); }
    size_t CachedSprites() const { return cache.Count(); }

    void PrepareGpu()
    {
        gpuInitMs = 0;
        reservedReadbacks = preloadOverlaps = laneWakes = 0;
        if (!config.useGpu || config.bodies.empty() || FAILED(gpu.Status()))
            return;

        const bool cold = gpu.Status() == S_FALSE;
        if (cold) ShowLoadingScreenStatus(L"Initializing character renderer...");
        const auto start = Clock::now();
        if (gpu.Initialize())
        {
            if (config.asyncRendering && config.spriteCacheBytes)
            {
                if (ReadbackSlots() && !laneReady)
                    laneReady.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
                const auto count = config.preloadBudget.count() ?
                    (std::max)(config.preloadWorkers, config.renderWorkers) : config.renderWorkers;
                for (unsigned i = 0; i < count + ReadbackSlots(); ++i)
                {
                    // A discarded job from the previous sector may still own this surface.
                    auto& worker = workers[i];
                    if (!worker.task.valid() && gpu.ReserveReadback(worker.readback, config.gpuPost))
                        ++reservedReadbacks;
                }
            }
            else if (gpu.ReserveReadback(staging, config.gpuPost))
                ++reservedReadbacks;
        }
        gpuInitMs = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        if (cold) ShowLoadingScreenStatus(L"");
    }

    void LogPreload(const char* source, std::chrono::steady_clock::time_point start, size_t before) const
    {
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        wchar_t exe[MAX_PATH];
        const DWORD length = GetModuleFileNameW(nullptr, exe, MAX_PATH);
        if (!length || length >= MAX_PATH)
            return;
        std::wstring path(exe, length);
        path.resize(path.find_last_of(L"\\/") + 1);
        path += L"GltfPreload.log";
        std::ofstream log(path.c_str(), std::ios::app);
        if (!log)
            return;

        SYSTEMTIME stamp{};
        GetLocalTime(&stamp);
        constexpr double mib = 1024.0 * 1024.0;
        const double percent = cache.BudgetBytes() ? 100.0 * cache.UsedBytes() / cache.BudgetBytes() : 0.0;
        log << std::setfill('0') << stamp.wYear << '-' << std::setw(2) << stamp.wMonth << '-'
            << std::setw(2) << stamp.wDay << ' ' << std::setw(2) << stamp.wHour << ':'
            << std::setw(2) << stamp.wMinute << ':' << std::setw(2) << stamp.wSecond
            << " | " << source << " " << static_cast<char>('A' + gWorldSectorY - 1) << gWorldSectorX
            << " level=" << static_cast<int>(gbWorldSectorZ)
            << std::fixed << std::setprecision(1) << " | elapsed=" << elapsed.count()
            << " ms budget=" << config.preloadBudget.count() << " ms"
            << " | sprites added=" << static_cast<long long>(cache.Count()) - static_cast<long long>(before)
            << " total=" << cache.Count() << " shared base=" << cache.BaseCount()
            << " | GPU views=" << gpuViews << " CPU views=" << cpuViews
            << " D3D11=" << (!config.useGpu ? "disabled" : FAILED(gpu.Status()) ? "failed" :
                                 gpu.Status() == S_OK ? "ready" : "idle")
            << " skinning=" << (!config.useGpu || !config.gpuSkinning ? "CPU" :
                gpu.Status() == S_FALSE ? "idle" : gpu.CanSkin() ? "GPU" : "fallback")
            << " spriteSavedKiB=" << cache.SavedBytes()/1024
            << " preloadSheets=" << preloadSheets << " batchedPoses=" << batchedPoses
            << " splitSheets=" << splitSheets
            << " gpuSkinViews=" << gpuSkinViews
            << " post=" << (config.useGpu && config.gpuPost && gpu.PostReady() ? "GPU" : "CPU")
            << " canvas=" << config.spriteResolution
            << " gpuSetupMs=" << gpuInitMs << " readbacksReady=" << reservedReadbacks
            << " hr=0x" << std::hex << static_cast<UINT>(gpu.Status()) << std::dec
            << " | preload workers=" << config.preloadWorkers
            << " readbackSlots=" << ReadbackSlots() << " overlapStarts=" << preloadOverlaps << " laneWakes=" << laneWakes
            << " | player movement/action views=" << movementReady << "/" << movementExpected
            << std::setprecision(2) << " | cache=" << cache.UsedBytes() / mib << "/"
            << cache.BudgetBytes() / mib << " MiB (" << percent << "%)"
            << " | assets pending=" << (config.Busy() ? "yes" : "no")
            << " | pending preload jobs=" << preload.size() << " base jobs=" << sharedPoses.size()
            << " turn jobs=" << pending.size()
            << " active batches=" << std::count_if(workers.begin(), workers.end(),
                [](const Worker& worker) { return worker.task.valid() && !worker.discard; });
        preparation->Report(log);
        config.ReportTextures(log);
        gpu.ReportTextures(log);
        log << '\n';
    }

    void RecordCharacter(const SOLDIERTYPE& soldier, UINT32 now, unsigned frame,
                         float requested, const RenderedSprite* sprite)
    {
        if (!Logging()) return;
        const unsigned slot = soldier.ubID;
        const unsigned state = soldier.usAnimState;
        const UINT32 id = soldier.uiUniqueSoldierIdValue;
        auto& row = characters[{id, state}];
        if (!row.draws)
        {
            char name[64]{};
            WideCharToMultiByte(CP_UTF8, 0, soldier.name, -1, name, sizeof(name), nullptr, nullptr);
            row.name = name;
            row.slot = slot;
            row.state = state;
        }
        auto& prev = positions[slot];
        const UINT32 delta = now - prev.time;
        if (prev.id == id && prev.state == state && delta && delta <= 250)
        {
            const double dx = (soldier.dXPos - prev.x) / CELL_X_SIZE;
            const double dy = (soldier.dYPos - prev.y) / CELL_Y_SIZE;
            row.distance += std::sqrt(dx * dx + dy * dy);
            row.duration += delta;
        }
        prev = {id, now, state, soldier.dXPos, soldier.dYPos};
        row.delay = soldier.sAniDelay;
        row.direction = soldier.ubDirection;
        row.frame = frame;
        const float shown = sprite ? sprite->sampleTime : -1.f;
        if (row.draws)
        {
            row.requestedChanges += requested != row.requested;
            row.shownChanges += shown != row.shown;
        }
        ++row.draws;
        row.missing += !sprite;
        row.substitutes += sprite && shown != requested;
        row.requested = requested;
        row.shown = shown;
    }

    void CancelRequests(unsigned owner)
    {
        const auto stale = [owner](const Request& r) { return r.owner == owner; };
        visible.remove_if(stale);
        const auto before = upcoming.size();
        upcoming.remove_if(stale);
        if (Logging()) stats.appearance.cancelled += before - upcoming.size();
    }

    void Unavailable(unsigned owner, bool asset)
    {
        CancelRequests(owner);
        if (Logging()) ++(asset ? stats.assets : stats.unmapped);
    }

    void SetLoading(bool value)
    {
        loading = value;
        lastNotifications = equipmentNotifications;
        cache.evictions = cache.staleEvictions = 0;
    }

    void RuntimeTick(bool flush = false)
    {
        if (!Logging()) return;
        const auto now = Clock::now();
        if (stats.start == Clock::time_point{}) stats.start = now;
        if (config.profileSpriteDraw && (!flush || stats.drawProfile.frame > 0))
            stats.drawProfile.EndFrame();
        const auto occupancy = Occupied(false);
        const auto active = occupancy.Lanes(ReadbackSlots());
        stats.peakReadbacks = (std::max)(stats.peakReadbacks, size_t(occupancy.reading));
        ++stats.samples;
        stats.busy += active;
        stats.full += active >= config.renderWorkers;
        stats.peak = (std::max)(stats.peak, cache.UsedBytes());
        stats.backlog = (std::max)(stats.backlog, visible.size());
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - stats.start).count();
        if (!flush && elapsed < config.runtimeInterval) return;
        const auto misses = stats.compatible + stats.base + stats.vanilla + stats.syncMiss;
        if (stats.drawProfile.bounds || stats.drawProfile.draws || stats.hits || misses || stats.assets || stats.unmapped || stats.job.count || stats.sync.count)
        {
            wchar_t exe[MAX_PATH];
            const DWORD len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
            if (len && len < MAX_PATH)
            {
                std::wstring path(exe, len);
                path.resize(path.find_last_of(L"\\/") + 1);
                path += L"GltfRuntime.log";
                std::ofstream out(path.c_str(), std::ios::app);
                SYSTEMTIME stamp{};
                GetLocalTime(&stamp);
                out << std::setfill('0') << std::setw(2) << stamp.wHour << ':' << std::setw(2)
                    << stamp.wMinute << ':' << std::setw(2) << stamp.wSecond << " interval_ms=" << elapsed
                    << " hits=" << stats.hits << " misses=" << misses << " compatible=" << stats.compatible
                    << " base=" << stats.base << " vanilla=" << stats.vanilla << " syncBuilt=" << stats.syncMiss
                    << " assetUnavailable=" << stats.assets << " unmapped=" << stats.unmapped
                    << " | workers=" << config.renderWorkers << " samples=" << stats.samples
                    << std::fixed << std::setprecision(2) << " avgActive=" << double(stats.busy) / stats.samples
                    << " fullPct=" << 100.0 * stats.full / stats.samples << " peakVisible=" << stats.backlog
                    << " replacedVisible=" << stats.replaced << " replacedPrediction=" << stats.predictions
                    << " readbackSlots=" << ReadbackSlots() << " peakReadbacks=" << stats.peakReadbacks
                    << " overlapStarts=" << stats.overlapStarts << " eventWaits=" << stats.eventWaits << " eventFallbacks=" << stats.eventFallbacks
                    << " avgWatchdogMs=" << (stats.watchdogStarts ? double(stats.watchdogMs) / stats.watchdogStarts : 0.0)
                    << " eventProbes=" << stats.eventProbes << " mapEarly=" << stats.mapEarly << " mapBusy=" << stats.mapBusy
                    << " mapParks=" << stats.mapParks
                    << " presentStarts=" << stats.presentStarts
                    << " peakPredictions=" << stats.peakPredictions << " predictionsStarted=" << stats.predictionStarts
                    << " lateStarts=" << stats.lateStarts
                    << " canvas128=" << stats.compactViews << " expanded256=" << stats.expandedViews
                    << " packedViews=" << stats.packedViews << " oversizedBatches=" << stats.oversized
                    << " readbackKiB=" << stats.transferBytes/1024
                    << " meshHits=" << stats.meshHits << " meshUploads=" << stats.meshUploads
                    << " meshUploadKiB=" << stats.meshBytes/1024
                    << " poseRows=" << stats.poseRows << " poseViews=" << stats.poseViews
                    << " heavyLimit=" << config.heavyBatchLimit << " heavyPeak=" << stats.heavyPeak
                    << " heavyDeferrals=" << stats.heavyDeferrals
                    << " readyWorkers=" << stats.readyWorkers << " earlyStarts=" << stats.earlyStarts
                    << " heavyBlockedReady=" << stats.heavyBlockedReady
                    << " cycleSheets=" << stats.cycleSheets << " cyclePoses=" << stats.cyclePoses
                    << " cycleSplits=" << stats.cycleSplits
                    << " gpuSkinBatches=" << stats.skinBatches << " gpuViews=" << stats.gpu << " cpuViews=" << stats.cpu << " emptyJobs=" << stats.failed
                    << " spriteSavedKiB=" << cache.SavedBytes()/1024
                    << " cacheKiB=" << cache.UsedBytes()/1024 << " peakKiB=" << stats.peak/1024
                    << " budgetKiB=" << cache.BudgetBytes()/1024 << " evictions=" << cache.evictions
                    << " staleEvictions=" << cache.staleEvictions << " rejected=" << stats.rejected;
                if (config.profileSpriteCache) cache.Report(out, stats.spriteProfile);
                stats.appearance.Report(out, equipmentNotifications - lastNotifications);
                if (config.profileSpriteDraw) stats.drawProfile.Report(out);
                out << " | ms(avg/max/count)";
                stats.visibleWait.Print(out, "visibleQueue");
                stats.predictionWait.Print(out, "predictionQueue");
                stats.launch.Print(out, "launch");
                stats.pose.Print(out, "preparePose");
                stats.gpuLock.Print(out, "gpuLock");
                stats.submit.Print(out, "gpuSubmit");
                stats.readback.Print(out, "mapWait");
                stats.signalWait.Print(out, "signalWait");
                stats.afterSignal.Print(out, "afterSignal");
                stats.finish.Print(out, "unpackFinish");
                stats.software.Print(out, "cpuRender");
                stats.job.Print(out, "worker");
                stats.collect.Print(out, "awaitCollect");
                stats.demandedCollect.Print(out, "awaitDemanded");
                stats.loopToDraw.Print(out, "loopToDraw");
                stats.serviceGap.Print(out, "serviceGap");
                stats.early.Print(out, "collectEarly");
                stats.heavyReadyWait.Print(out, "heavyReadyWait");
                stats.publishTime.Print(out, "publishTime");
                stats.beforeDraw.Print(out, "collectBeforeDraw");
                stats.beforePresent.Print(out, "collectBeforePresent");
                stats.afterPresent.Print(out, "collectAfterPresent");
                stats.background.Print(out, "collectBackground");
                stats.sync.Print(out, "syncDemand");
                out << " |";
                preparation->Report(out);
                config.ReportTextures(out);
                gpu.ReportTextures(out);
                out << '\n';
                for (const auto& pair : characters)
                {
                    const auto& c = pair.second;
                    out << "  merc=" << c.name << " slot=" << c.slot << " state=" << c.state
                        << (c.state == RUNNING ? "(run)" : c.state == WALKING ? "(walk)" : "")
                        << " dir=" << c.direction << " delayMs=" << c.delay
                        << " trackedMs=" << c.duration << " tiles=" << c.distance
                        << " tilesPerSec=" << (c.duration ? 1000 * c.distance / c.duration : -1.)
                        << " draws=" << c.draws << " differentPose=" << c.substitutes
                        << " missing=" << c.missing << " requestedChanges=" << c.requestedChanges
                        << " shownChanges=" << c.shownChanges << " lastFrame=" << c.frame
                        << " requestedSec=" << c.requested << " shownSec=" << c.shown << '\n';
                }
            }
        }
        characters.clear();
        stats = {};
        lastNotifications = equipmentNotifications;
        stats.start = now;
        cache.evictions = cache.staleEvictions = 0;
    }

    void ResetSector()
    {
        RuntimeTick(true);
        liveBinding = nullptr;
        liveGround.reset();
        forecastKey = {};
        for (auto& a : appearances) a = {};
        animations.clear();
        lastNotifications = servicedNotifications = equipmentNotifications;
        loopStart = lastService = {};
        preparation = std::make_shared<SharedPreparation>(config);
        priorities = {};
        positions.clear();
        characters.clear();
        stats = {};
        cache.evictions = cache.staleEvictions = 0;
        pending.clear();
        queuedBytes = 0;
        preload.clear();
        preloadSheets = batchedPoses = splitSheets = 0;
        gpuViews = cpuViews = gpuSkinViews = 0;
        movementReady = movementExpected = 0;
        sharedPoses.clear();
        cache.ClearBases();
        basePlans.clear();
        ClearPalettes();
        baseFull = preferShared = false;
        planned.clear();
        movement.clear();
        nextScan = {};
        cache.outfits.clear();
        visible.clear();
        upcoming.clear();
        for (auto& worker : workers)
        {
            worker.discard = true;
            worker.yieldTurns.store(true);
        }
    }

    void QueueBase(const SpriteKey& key, const Clip& clip, unsigned count, bool turns, bool movementClip)
    {
        if (!config.asyncRendering || !count || baseFull)
            return;
        const bool all = turns && config.renderAllDirections;
        // A single shared first pose covers long idle clips during sector loading.
        if (!movementClip)
            count = 1;
        if (!basePlans.emplace(key.model, &clip, key.handDefaults, count, all ? 8u : key.direction).second)
            return;
        PreloadJob job{key.Base(), &clip, key.Range(config), count, all, 0,
                       MAX_NUM_SOLDIERS, 0, movementClip};
        sharedPoses.push_back(std::move(job));
    }

    static unsigned SampleCount(const Clip& clip, ClipRange range, unsigned count)
    {
        if (clip.playback == Playback::Independent)
        {
            // Cover [start, end) once, plus the held end pose for a one-shot.
            // Limit speculative work for extreme durations or FPS values.
            const double duration = static_cast<double>(range.last) - clip.startTime.value_or(range.first);
            const double samples = std::ceil(duration * clip.samplesPerSecond);
            count = 1;
            if (duration > 0 && samples <= 4096)
                count = static_cast<unsigned>(samples) + (clip.loop ? 0u : 1u);
        }
        return count;
    }

    void QueuePreload(SpriteKey key, const Clip& clip, unsigned count, bool fillDirections,
                      unsigned owner, bool fullCycle, bool player)
    {
        if (!config.spriteCacheBytes)
            return;
        const auto range = key.Range(config);
        count = SampleCount(clip, range, count);
        QueueBase(key, clip, count, fillDirections, fullCycle);
        if (count)
            preload.push_back({std::move(key), &clip, range, count, fillDirections, 0, owner, 0, fullCycle, player});
    }

    void WarmUntil(Clock::time_point deadline)
    {
        // Separate the load barrier from optional warmup. Nothing here runs
        // on a normal frame or live settings reload.
        std::list<PreloadJob> required;
        for (const auto& job : preload)
        {
            if (!job.player)
                continue;
            required.push_back(job);
            // Keep a dressed pose for stopping, crouching and aiming too.
            if (!job.fullCycle)
                required.back().count = 1;
        }
        if (config.waitForMovement && config.preloadBudget.count() && !required.empty())
        {
            std::list<PreloadJob> optional, bases;
            optional.swap(preload);
            bases.swap(sharedPoses);
            preload = required;
            loadingPlayer = true;
            PumpPreload((Clock::time_point::max)());
            loadingPlayer = false;
            sharedPoses.swap(bases);
            // Remaining idle frames can continue after the loading screen.
            optional.remove_if([](const PreloadJob& job) { return job.player && job.fullCycle; });
            preload.swap(optional);
        }
        PumpPreload(deadline);

        // Audit actual keys after collecting workers. An empty queue alone
        // does not prove a render succeeded or the cache held every view.
        for (auto& job : required)
        {
            if (!job.fullCycle)
                continue;
            const unsigned views = job.fillDirections && config.renderAllDirections ? 8u : 1u;
            for (; job.next < job.count; ++job.next)
            {
                auto key = job.Sample();
                for (unsigned i = 0; i < views; ++i)
                {
                    key.direction = (job.key.direction + i) % 8;
                    ++movementExpected;
                    if (cache.Contains(key))
                        ++movementReady;
                }
            }
        }
    }

    void PumpPreload(Clock::time_point deadline)
    {
        while (Clock::now() < deadline)
        {
            BackgroundStep(SpriteService::Preload);
            const auto active = std::count_if(workers.begin(), workers.end(),
                [](const Worker& worker) { return worker.task.valid(); });
            if (!active && (!config.asyncRendering || (sharedPoses.empty() && preload.empty() && pending.empty())))
                break;
            if (active)
            {
                // A copy in flight frees a preparation lane before its
                // future completes. Only wait for submission while another
                // job could actually use a spare readback slot.
                const auto slots = ReadbackSlots();
                const auto limit = loadingPlayer ? config.preloadWorkers : config.renderWorkers;
                if (slots && laneReady && active >= limit && active < limit + slots &&
                    (HasPreloadJobs() || !pending.empty()))
                {
                    const auto wake = WaitForSingleObject(laneReady.get(), 1);
                    if (wake == WAIT_OBJECT_0) ++laneWakes;
                    if (wake != WAIT_FAILED) continue;
                }
                // At capacity or draining the queue, wait for a worker.
                for (auto& worker : workers)
                    if (worker.task.valid())
                    {
                        worker.task.wait_for(std::chrono::milliseconds(1));
                        break;
                    }
            }
        }
    }

    // A changed visual key replaces outstanding work for this action. Turning
    // alone does not restart an eight-facing cycle. Never hold soldier pointers.
    void TrackMovement(unsigned owner, unsigned state, const Clip* clip,
                       const SpriteKey* key, unsigned count, bool turns)
    {
        if (key && clip)
            count = SampleCount(*clip, key->Range(config), count);
        if (key) cache.outfits[owner] = key->equipment;
        const auto id = std::make_pair(owner, state);
        const auto previous = planned.find(id);
        const bool all = turns && config.renderAllDirections;
        if (previous != planned.end())
        {
            const auto& old = previous->second;
            if (key && clip == old.clip && count == old.count && all == old.fillDirections &&
                old.key.SamePose(*key) && (all || old.key.direction == key->direction))
                return;
            movement.remove_if([&](const PreloadJob& job) {
                return job.owner == owner && job.movementState == state;
            });
            planned.erase(previous);
        }
        if (!key || !clip || !count)
            return;
        QueueBase(*key, *clip, count, turns, state != STANDING && state != CROUCHING && state != PRONE);
        // Replace the load-time plan with the latest equipment and frame count.
        preload.remove_if([&](const PreloadJob& job) {
            return job.owner == owner && (job.clip == clip || job.key.handDefaults != key->handDefaults || job.key.equipment != key->equipment);
        });
        auto& job = planned.emplace(id, PreloadJob{*key, clip, key->Range(config),
                                                   count, all, 0, owner, state, true}).first->second;
        movement.push_back(job);
    }

    bool ScanDue()
    {
        const auto now = Clock::now();
        if (!config.backgroundMovement)
            return false;
        // A hand swap can change both the animation set and the resolved
        // surface. Rescan immediately, including transitions to item zero.
        bool changed = false;
        for (UINT32 i = 0; i < guiNumMercSlots; ++i)
        {
            const auto* soldier = MercSlots[i];
            if (!soldier || soldier->bTeam != OUR_TEAM || static_cast<unsigned>(soldier->ubID) >= hands.size())
                continue;
            const auto& inv = soldier->inv.get();
            const auto item = [&](unsigned slot) -> UINT16 {
                return slot < inv.size() ? inv[slot].usItem : 0;
            };
            const std::array<UINT16, 3> current{item(HANDPOS), item(SECONDHANDPOS), item(GUNSLINGPOCKPOS)};
            auto& previous = hands[soldier->ubID];
            if (previous != current)
            {
                previous = current;
                changed = true;
            }
        }
        if (!changed && now < nextScan)
            return false;
        nextScan = now + std::chrono::milliseconds(250);
        return true;
    }

    void ForgetAbsent(const std::set<unsigned>& present)
    {
        for (auto it = cache.outfits.begin(); it != cache.outfits.end();)
            if (!present.count(it->first)) it = cache.outfits.erase(it);
            else ++it;
        for (auto it = planned.begin(); it != planned.end();)
            if (!present.count(it->first.first))
                it = planned.erase(it);
            else
                ++it;
        movement.remove_if([&](const PreloadJob& job) { return !present.count(job.owner); });
    }

    void BackgroundStep(SpriteService point)
    {
        try
        {
            const bool early = point == SpriteService::Early;
            if (early && loading) return;
            if (Logging())
            {
                const auto now = Clock::now();
                stats.serviceGap.Add(lastService, now);
                lastService = now;
                if (early) loopStart = now;
                if (point == SpriteService::BeforeDraw)
                {
                    stats.loopToDraw.Add(loopStart, now);
                    loopStart = {}; // Only the first world pass in each loop.
                }
            }
            else loopStart = lastService = {};
            for (auto& worker : workers)
                Collect(worker, point);
            // Avoid dispatching old forecasts before the next character draw.
            // No renderer work is done inside inventory mutation callbacks.
            if (!loading && servicedNotifications != equipmentNotifications)
            {
                servicedNotifications = equipmentNotifications;
                const auto stale = [&](const Request& r) {
                    if (r.owner >= appearances.size()) return true;
                    const auto& a = appearances[r.owner];
                    return a.revision != equipmentRevision[r.owner] || a.global != globalEquipmentRevision;
                };
                const auto before = upcoming.size();
                upcoming.remove_if(stale);
                visible.remove_if(stale);
                if (Logging()) stats.appearance.cancelled += before - upcoming.size();
                nextScan = {};
            }
            if (early && (!config.asyncRendering || !config.spriteCacheBytes || config.sectorPending))
                return;
            if (point == SpriteService::BeforeDraw || point == SpriteService::AfterPresent)
                return;
            const bool preloading = point == SpriteService::Preload;
            const bool requestsOnly = point == SpriteService::BeforePresent;
            if (requestsOnly && (!config.asyncRendering || loading || (visible.empty() && upcoming.empty())))
                return;
            const auto occupied = Occupied();
            unsigned active = occupied.Lanes(ReadbackSlots());
            const unsigned limit = loadingPlayer ? config.preloadWorkers : config.renderWorkers;
            unsigned total = occupied.total;
            // Keep counting promoted and discarded sheets until collection.
            // Releasing a preparation lane does not retire GPU work.
            unsigned heavy = occupied.heavy;
            const unsigned cap = preloading || loading ? 0 : config.heavyBatchLimit;
            for (auto& worker : workers)
            {
                if (active >= limit)
                    break;
                // Only visible requests can consume reserved runtime slots.
                const bool urgentOnly = !preloading && active >= config.renderWorkers - config.reservedWorkers;
                if (urgentOnly && visible.empty())
                    break;
                if (!worker.task.valid())
                {
                    if (requestsOnly && visible.empty() && upcoming.empty()) break;
                    const bool capped = cap && heavy >= cap;
                    Dispatch(worker, urgentOnly, requestsOnly, capped);
                    if (capped && !worker.task.valid()) break;
                    if (worker.task.valid())
                    {
                        if (worker.HeavyBatch())
                        {
                            ++heavy;
                            if (Logging()) stats.heavyPeak = (std::max)(stats.heavyPeak, size_t(heavy));
                        }
                        if (requestsOnly && Logging()) ++stats.presentStarts;
                        const unsigned normalLimit = preloading || worker.demanded
                            ? limit : limit - config.reservedWorkers;
                        if (total >= normalLimit)
                        {
                            if (preloading) ++preloadOverlaps;
                            else if (Logging()) ++stats.overlapStarts;
                        }
                        if (early && Logging()) ++stats.earlyStarts;
                        ++active;
                        ++total;
                    }
                    // Bound pre-simulation work even if Dispatch only found cache hits.
                    if (early) break;
                }
            }
            if (!visible.empty())
                for (auto& worker : workers)
                    if (worker.task.valid() && !worker.demanded)
                        worker.yieldTurns.store(true);
        }
        catch (const std::exception&)
        {
            // Keep the existing synchronous path available if task launch fails.
            config.asyncRendering = false;
        }
    }

private:
    // Game thread only. Resolve the live owner at dispatch time, never in a
    // worker. A team having the turn does not make all its members actors.
    struct CachedPriority
    {
        UINT32 cycle = 0;
        unsigned points = 0;
        bool valid = false;
    };
    std::array<CachedPriority, TOTAL_SOLDIERS> priorities{};

    unsigned CharacterPriority(unsigned owner)
    {
        if (owner >= priorities.size()) return 0;
        auto& cached = priorities[owner];
        if (!cached.valid || cached.cycle != guiGameCycleCounter)
            cached = {guiGameCycleCounter, ScoreCharacter(owner), true};
        return cached.points;
    }

    unsigned ScoreCharacter(unsigned owner) const
    {
        if (owner >= TOTAL_SOLDIERS) return 0;
        const auto* unit = MercPtrs[owner];
        if (!unit || !unit->bActive || !unit->bInSector || TileIsOutOfBounds(unit->sGridNo))
            return 0;
        const auto& weights = config.priority;
        const bool player = unit->bTeam == OUR_TEAM;
        const bool selected = player && (unit->ubID == gusSelectedSoldier ||
            (unit->flags.uiStatusFlags & SOLDIER_MULTI_SELECTED));
        const auto flags = gAnimControl[unit->usAnimState].uiFlags;
        const bool acting = !unit->flags.fPauseAllAnimation &&
            (unit->aiData.bActionInProgress ||
             ((flags & (ANIM_MOVING | ANIM_SPECIALMOVE)) && !unit->flags.fNoAPToFinishMove) ||
             (flags & (ANIM_ATTACK | ANIM_STANCECHANGEANIM | ANIM_RAISE_WEAPON |
                       ANIM_LOWER_WEAPON | ANIM_HITSTART | ANIM_TURNING)));
        const bool turn = acting && (gTacticalStatus.uiFlags & INCOMBAT) &&
            gTacticalStatus.ubCurrentTeam == unit->bTeam;
        const bool order = player && (unit->aiData.ubPendingAction != NO_PENDING_ACTION ||
            (unit->pathing.sFinalDestination != unit->sGridNo &&
             !TileIsOutOfBounds(unit->pathing.sFinalDestination)));
        const bool seen = (player || unit->bVisible >= 0) && GridNoOnScreen(unit->sGridNo);
        return player * weights.player + selected * weights.selected + seen * weights.visible +
            acting * weights.acting + turn * weights.turn + order * weights.queued;
    }

    // Stable ties preserve FIFO. Age belongs to the soldier's place in line
    // even if the requested sample changes before the worker becomes free.
    template<class Job, class Score>
    void Promote(std::list<Job>& queue, Score score)
    {
        if (!config.priority.enabled || loading || queue.size() < 2) return;
        auto best = queue.begin();
        unsigned high = 0;
        for (auto it = queue.begin(); it != queue.end(); ++it)
        {
            const unsigned points = CharacterPriority(it->owner) + score(*it) + it->age;
            if (points > high)
            {
                high = points;
                best = it;
            }
            it->age = (std::min)(100000u, it->age + config.priority.aging);
        }
        best->age = 0;
        queue.splice(queue.begin(), queue, best);
    }

    bool DispatchVisible(Worker& worker, bool uncoveredOnly)
    {
        while (!visible.empty())
        {
            if (uncoveredOnly && std::none_of(visible.begin(), visible.end(),
                [](const Request& request) { return request.uncovered; }))
                break;
            // Absolute priority over covered misses, even at maximum age.
            Promote(visible, [](const Request& request) { return request.uncovered ? 200000u : 0u; });
            auto it = std::find_if(visible.begin(), visible.end(),
                [](const Request& request) { return request.uncovered; });
            if (it == visible.end())
            {
                if (uncoveredOnly)
                    break;
                it = visible.begin();
            }
            auto request = std::move(*it);
            visible.erase(it);
            if (cache.Contains(request.key) || InFlight(request.key, true))
                continue;
            // Posed geometry is independent of direction. Promote an exact
            // pending turn instead of skinning the same outfit a second time.
            PosedFrame frame;
            const auto pose = std::find_if(pending.begin(), pending.end(),
                [&](const PendingFrame& job) { return job.key.SamePose(request.key); });
            if (pose != pending.end())
            {
                queuedBytes -= pose->bytes;
                frame = std::move(pose->frame);
                pending.erase(pose);
            }
            if (Submit(worker, std::move(request.key), false, std::move(frame), true,
                       request.turns && config.renderAllDirections))
            {
                stats.visibleWait.Add(request.queued, worker.raster->times.submitted);
                return true;
            }
        }
        return false;
    }

    void StartUncovered()
    {
        Worker* idle = nullptr;
        for (auto& worker : workers)
        {
            if (!worker.task.valid())
            {
                if (!idle) idle = &worker;
            }
            else if (!worker.demanded)
                worker.yieldTurns.store(true);
        }
        const auto occupied = Occupied();
        if (idle && occupied.Lanes(ReadbackSlots()) < config.renderWorkers)
        {
            try
            {
                if (DispatchVisible(*idle, true) && occupied.total >= config.renderWorkers && Logging())
                    ++stats.overlapStarts;
            }
            catch (const std::exception&)
            {
                config.asyncRendering = false;
            }
        }
    }

    // Defer whole cycles without consuming samples or splitting them into
    // individual submissions. Partial cache coverage is resolved in Submit.
    static auto NextLight(std::list<PreloadJob>& queue)
    {
        return std::find_if(queue.begin(), queue.end(), [](const PreloadJob& job) {
            return job.singleRetry || !job.fillDirections || !job.fullCycle || job.next + 1 >= job.count;
        });
    }

    void Dispatch(Worker& worker, bool urgentOnly, bool requestsOnly, bool capped)
    {
        if (DispatchVisible(worker, false) || urgentOnly)
            return;
        if (!requestsOnly && (baseFull || !config.asyncRendering))
            sharedPoses.clear();
        while (!upcoming.empty())
        {
            const auto now = Clock::now();
            Promote(upcoming, [&](const Request& r) {
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(r.due - now).count();
                const auto urgency = 200 - std::clamp<int64_t>(left, 0, 200);
                return static_cast<unsigned>(config.deadlineWeight * urgency / 200);
            });
            auto request = std::move(upcoming.front());
            upcoming.pop_front();
            if (Submit(worker, std::move(request.key), false, {}, false, false, &request))
            {
                worker.prediction = true;
                if (Logging())
                {
                    ++stats.predictionStarts;
                    stats.lateStarts += worker.raster->times.submitted >= request.due;
                    stats.predictionWait.Add(request.queued, worker.raster->times.submitted);
                }
                return;
            }
        }
        // Leave bulk warmup and direction queues to the normal service.
        if (requestsOnly) return;
        capped = capped && config.renderAllDirections && gpu.CanSkin();
        // Bound cache probes on an already-warm sector. A miss starts one
        // asynchronous pose, with the skin shared by every missing view.
        for (unsigned i = 0; i < 16; ++i)
        {
            auto base = sharedPoses.begin();
            auto move = movement.begin();
            auto warm = preload.begin();
            if (capped)
            {
                base = NextLight(sharedPoses);
                move = NextLight(movement);
                warm = NextLight(preload);
                if (i == 0 && Logging() && (base != sharedPoses.begin() ||
                    move != movement.begin() || warm != preload.begin()))
                {
                    ++stats.heavyDeferrals;
                    // Count only deferrals where collecting newly ready sheets
                    // would actually put us below the cap.
                    unsigned running = 0;
                    for (const auto& slot : workers)
                        if (slot.task.valid() && slot.HeavyBatch() && !Ready(slot)) ++running;
                    if (running < config.heavyBatchLimit) ++stats.heavyBlockedReady;
                }
            }
            if (base != sharedPoses.end() || move != movement.end() || warm != preload.end())
            {
                // Cover every shared facing before personalized warmup. Then
                // alternate cycles so a large squad cannot starve the bases.
                const bool shared = base != sharedPoses.end() && (!base->next ||
                    preferShared || (move == movement.end() && warm == preload.end()));
                const bool moving = !shared && move != movement.end();
                auto& queue = shared ? sharedPoses : (moving ? movement : preload);
                if (capped)
                    queue.splice(queue.begin(), queue, shared ? base : (moving ? move : warm));
                else if (!shared && config.priority.enabled && !loading)
                {
                    Promote(queue, [&](const PreloadJob& job) {
                        unsigned score = job.next ? 0u : config.priority.first;
                        if (moving && job.owner < TOTAL_SOLDIERS && MercPtrs[job.owner] &&
                            MercPtrs[job.owner]->usAnimState == job.movementState)
                            score += config.priority.current;
                        return score;
                    });
                }
                else if (moving)
                {
                    // First steps for everyone, then prioritize group runs.
                    const auto rank = [](const PreloadJob& job) {
                        if (!job.next)
                            return 0;
                        return job.movementState == RUNNING ? 1 : 2;
                    };
                    const auto best = std::min_element(queue.begin(), queue.end(),
                        [&](const auto& a, const auto& b) { return rank(a) < rank(b); });
                    queue.splice(queue.begin(), queue, best);
                }
                auto& job = queue.front();
                auto key = job.Sample();
                const bool turns = job.fillDirections && config.renderAllDirections &&
                                   (job.fullCycle || job.next == 0);
                ++job.next;
                const bool batchCycle = !job.singleRetry && job.next < job.count &&
                                        (job.fullCycle || !turns);
                const auto source = moving ? CycleQueue::Movement :
                                    shared ? CycleQueue::Shared : CycleQueue::Preload;
                const bool started = Submit(worker, std::move(key), turns, {}, loadingPlayer,
                                            false, nullptr, batchCycle ? &job : nullptr, source);
                if (started && worker.extraSamples)
                    job.next += static_cast<unsigned>(worker.predictions.size() - 1);
                if (job.singleRetry || job.next == job.count)
                    queue.pop_front();
                else
                    queue.splice(queue.end(), queue, queue.begin());
                if (started)
                {
                    preferShared = !shared;
                    return;
                }
            }
            else if (!pending.empty())
            {
                auto job = std::move(pending.front());
                pending.pop_front();
                queuedBytes -= job.bytes;
                if (Submit(worker, std::move(job.key), true, std::move(job.frame)))
                    return;
            }
            else
                break;
        }
    }

};

Config& SoldierConfig()
{
    static Config config;
    return config;
}

FacingRenderer* activeRenderer = nullptr;

FacingRenderer& SoldierRenderer()
{
    static FacingRenderer renderer(SoldierConfig());
    activeRenderer = &renderer;
    return renderer;
}

const cgltf_animation* SelectAnimation(const cgltf_data& asset, const Clip& clip)
{
    // A named clip is authoritative. Automatic selection keeps single-action
    // exports working even when Blender names their only clip "Animation".
    const bool automatic = clip.name.empty() || clip.name == "*";
    if (automatic && asset.animations_count == 1)
        return asset.animations;

    const auto& name = automatic ? clip.action : clip.name;
    if (name.empty())
        return nullptr;
    const cgltf_animation* match = nullptr;
    for (size_t i = 0; i < asset.animations_count; ++i)
    {
        const auto& candidate = asset.animations[i];
        if (candidate.name && name == candidate.name)
        {
            if (match)
                return nullptr; // Ambiguous names cannot identify a unique action.
            match = &candidate;
        }
    }
    return match;
}

// The vanilla STI may still be unloaded. Its animation script already lists
// the one-based sprite frames, interspersed with event and loop instructions.
struct FrameSpan
{
    unsigned first, count;
    bool descending = false;

    unsigned Pose(unsigned sheetFrame) const
    {
        const unsigned offset = std::clamp(sheetFrame, first, first + count - 1) - first;
        return descending ? count - 1 - offset : offset;
    }
};

FrameSpan PlaybackFrames(UINT16 state, UINT16 surface, const Clip& clip)
{
    const auto count = gAnimSurfaceDatabase[surface].uiNumFramesPerDir;
    // Shared sheets contain several actions. Rising reuses the lowering
    // frames in descending order, but each GLB follows its own timeline.
    const bool stance = state == KNEEL_DOWN || state == KNEEL_UP || state == PRONE_DOWN || state == PRONE_UP;
    const bool useStateRange = clip.playback == Playback::Normalized &&
        (stance || state == CRAWLING || state == START_SWAT || state == SWATTING || state == END_SWAT);
    if (count && !useStateRange)
        return {0, count};
    unsigned first = 0, frames = 0, initial = 0;
    for (const auto code : gusAnimInst[state])
    {
        if (!code || code == 999)
            break;
        if (code < 399)
        {
            if (!frames)
                initial = code - 1u;
            if (!frames || code - 1u < first)
                first = code - 1u;
            frames = (std::max)(frames, static_cast<unsigned>(code));
        }
    }
    if (useStateRange && frames && (!count || frames <= count))
        return {first, frames - first, stance && initial > first};
    return {0, count ? count : frames};
}
}

INT16 GltfAnimationDelay(const SOLDIERTYPE& soldier, INT16 fallback)
{
    const auto state = soldier.usAnimState;
    const auto surface = soldier.usAnimSurface;
    auto& config = SoldierConfig();
    if (state >= config.timedStates.size() || !config.timedStates[state] ||
        surface >= NUMANIMATIONSURFACETYPES || !config.bodies.count(soldier.ubBodyType))
        return fallback;

    auto& renderer = SoldierRenderer();
    auto& appearance = renderer.AppearanceFor(soldier);
    const auto* clip = renderer.ClipFor(appearance, soldier, state, surface);
    if (!clip || !clip->syncDuration)
        return fallback;
    const auto* key = renderer.KeyFor(appearance, *clip, soldier.ubDirection);
    if (!key)
        return fallback;

    // Count timed instructions in a linear transition, including repeated frames.
    // The animation surface may also contain aiming, firing and lowering frames.
    unsigned frames = 0;
    for (const auto code : gusAnimInst[state])
    {
        if (!code || code == 999 || (code >= 600 && code < 700))
            break;
        if (code < 399)
            ++frames;
    }
    if (!frames)
        return fallback;
    const auto range = key->Range(config);
    const double ms = 1000.0 * (range.last - clip->startTime.value_or(range.first)) / clip->speed / frames;
    if (!(ms > 0 && ms <= (std::numeric_limits<INT16>::max)()))
        return fallback;
    return static_cast<INT16>((std::max)(1L, std::lround(ms)));
}

// Full equipped cycles are needed both on entry and after a gear change.
static constexpr UINT16 cycleStates[] = {
    WALKING, RUNNING, CRAWLING, START_SWAT, SWATTING, END_SWAT,
    KNEEL_DOWN, KNEEL_UP, PRONE_DOWN, PRONE_UP, RAISE_RIFLE, LOWER_RIFLE,
    READY_RIFLE_STAND, AIM_RIFLE_STAND, SHOOT_RIFLE_STAND, STANDING_BURST, END_RIFLE_STAND,
    READY_RIFLE_CROUCH, AIM_RIFLE_CROUCH, SHOOT_RIFLE_CROUCH, CROUCHED_BURST, END_RIFLE_CROUCH,
    READY_RIFLE_PRONE, AIM_RIFLE_PRONE, SHOOT_RIFLE_PRONE, PRONE_BURST, END_RIFLE_PRONE,
    READY_DUAL_STAND, AIM_DUAL_STAND, SHOOT_DUAL_STAND, BURST_DUAL_STAND, END_DUAL_STAND,
    READY_DUAL_CROUCH, AIM_DUAL_CROUCH, SHOOT_DUAL_CROUCH, BURST_DUAL_CROUCH, END_DUAL_CROUCH,
    READY_DUAL_PRONE, AIM_DUAL_PRONE, SHOOT_DUAL_PRONE, BURST_DUAL_PRONE, END_DUAL_PRONE,
    READY_ALTERNATIVE_STAND, AIM_ALTERNATIVE_STAND, SHOOT_ALTERNATIVE_STAND,
    BURST_ALTERNATIVE_STAND, UNREADY_ALTERNATIVE_STAND, LOW_SHOT_ALTERNATIVE_STAND,
    LOW_BURST_ALTERNATIVE_STAND, FIRE_LOW_STAND, FIRE_BURST_LOW_STAND, PISTOL_SHOOT_LOW,
    FIRE_STAND_BURST_SPREAD, WALKING_WEAPON_RDY, WALKING_DUAL_RDY, WALKING_ALTERNATIVE_RDY,
    CROUCHEDMOVE_RIFLE_READY, CROUCHEDMOVE_PISTOL_READY, CROUCHEDMOVE_DUAL_READY
};
static constexpr UINT16 idleStates[] = {STANDING, CROUCHING, PRONE};

// Re-resolve on completion rather than retaining live soldiers across frames.
// This also handles a failed specific asset selecting a fallback with a different clip.
static void PlanSector(Config& config, FacingRenderer& renderer)
{
    struct Plan
    {
        SpriteKey key;
        const Clip* clip;
        unsigned count;
        bool turns;
        unsigned owner;
        bool movement;
        bool player;
    };
    std::vector<Plan> ready;
    const auto planState = [&](UINT16 state, bool movement) {
        if (!config.HasState(state))
            return;
        for (UINT32 i = 0; i < guiNumMercSlots; ++i)
        {
            auto* soldier = MercSlots[i];
            if (!soldier || !soldier->bActive || !soldier->bInSector || !soldier->stats.bLife ||
                TileIsOutOfBounds(soldier->sGridNo) || !config.bodies.count(soldier->ubBodyType))
                continue;
            const auto surface = DetermineSoldierAnimationSurface(soldier, state);
            if (surface >= NUMANIMATIONSURFACETYPES)
                continue;
            auto& appearance = renderer.AppearanceFor(*soldier);
            const auto* clip = config.FindClip(*soldier, state, surface, appearance.worn);
            if (!clip)
                continue;
            if (const auto* key = renderer.KeyFor(appearance, *clip, soldier->ubDirection))
                ready.push_back({*key, clip, PlaybackFrames(state, surface, *clip).count,
                                 gAnimSurfaceDatabase[surface].uiNumDirections == 8, static_cast<unsigned>(soldier->ubID),
                                 movement, soldier->bTeam == OUR_TEAM});
        }
    };
    for (const auto state : cycleStates)
        planState(state, true);
    for (const auto state : idleStates)
        planState(state, false);
    config.sectorPending = config.Busy();
    if (!config.sectorPending)
    {
        // Round-robin dispatch advances one sheet per cycle. Give
        // controllable soldiers first access to the budget.
        std::stable_partition(ready.begin(), ready.end(),
            [](const Plan& job) { return job.player && job.movement; });
        for (auto& job : ready)
            renderer.QueuePreload(std::move(job.key), *job.clip, job.count, job.turns, job.owner, job.movement, job.player);
    }
}

// Only deaths witnessed in this session animate. Sector reloads and saved
// corpses have no transient clock and immediately use the final sample.
namespace {
struct PoolClock
{
    UINT32 started;
    double offset = 0;
    bool suppressed = false;
    const ParticleEffect* effect = nullptr;
    size_t sample = 0;
};
std::map<UINT32, PoolClock> growingPools;
size_t PoolSample(const ParticleEffect& effect, UINT32 elapsed, bool& finished, double offset = 0)
{
    // Finish the active loop once after handoff so the corpse can become static.
    const double delay = effect.clip->particleDelay;
    if (effect.clip->particleLoop && effect.duration > 0 && offset > delay)
        offset = delay + std::fmod(offset - delay, effect.duration / effect.clip->particleSpeed);
    const double seconds = elapsed * 0.001 + offset;
    finished = seconds >= effect.clip->fitSeconds.value_or(delay + effect.duration / effect.clip->particleSpeed);
    if (finished) return effect.clip->hold && effect.occupied.back()
        ? effect.occupied.size() : 0;
    return effect.Sample(seconds);
}
}

GltfGroundProgress CaptureGltfGround(const SOLDIERTYPE& source)
{
    const UINT16 slot = source.ubID;
    if (slot >= clocks.size()) return {};
    const auto& clock = clocks[slot];
    if (clock.owner != source.uiUniqueSoldierIdValue || !clock.active) return {};
    const auto& track = clock.active->ground;
    if (!track.Timed()) return {};
    const bool ended = track.endFrame && !track.Active(clock.lastPose, clock.active->samplesPerSecond) &&
        clock.lastPose >= track.Start(clock.active->samplesPerSecond);
    return {clock.poolSeconds.value_or(0), ended};
}

void GltfCorpseChanged(UINT32 index, bool created, GltfGroundProgress progress)
{
    growingPools.erase(index);
    if (created && index < gRottingCorpse.size() && gRottingCorpse[index].def.ubType == SMERC_JFK)
    {
        growingPools.emplace(index, PoolClock{GetJA2Clock(), progress.seconds, progress.ended});
    }
}

#ifdef _DEBUG
// Visual override only. Never run tactical instructions or create a real corpse.
struct AnimationPreview
{
    const Clip* clip = nullptr;
    UINT16 slot = 0;
    UINT32 owner = 0, requested = 0;
    std::optional<UINT32> started;
    double finish = 0, fps = 0;
    PlaybackClock clock;
    bool Matches(const SOLDIERTYPE& soldier) const
    {
        return clip && slot == soldier.ubID && owner == soldier.uiUniqueSoldierIdValue;
    }
};
static AnimationPreview preview;

const wchar_t* DebugGltfPreview(SOLDIERTYPE* soldier, const wchar_t* name)
{
    static int previous = -1;
    static double previousFps = 0;
    std::string command;
    for (; *name; ++name)
    {
        if (*name > 127) return L"Use an animation state from CharacterAnimations.xml.";
        command += char(*name >= 'a' && *name <= 'z' ? *name - 'a' + 'A' : *name);
    }
    std::istringstream input(command);
    std::string text;
    input >> text;
    double fps = text.empty() ? previousFps : 0;
    if (!(input >> std::ws).eof() &&
        (!(input >> fps) || !std::isfinite(fps) || fps < 1 || fps > 240 || !(input >> std::ws).eof()))
        return L"Use an animation name and optional FPS from 1 to 240.";
    if (text == "STOP")
    {
        preview = {};
        SetRenderFlags(RENDER_FLAG_FULL);
        return L"Animation preview stopped.";
    }
    if (!soldier || !soldier->bActive || !soldier->bInSector)
        return L"Select a merc in this sector first.";
    auto& config = SoldierConfig();
    if (!config.bodies.count(soldier->ubBodyType)) return L"No 3D model for this merc.";
    int state = previous;
    if (!text.empty() && !LogicalBodyTypes::EnumeratorDB::Instance().GetEnumeratorByStr("AnimationStates", text.c_str(), state))
        return L"Unknown animation state. Try JFK_HITDEATH.";
    if (state < 0 || state >= NUMANIMATIONSTATES) return L"Enter an animation state first.";
    const auto surface = DetermineSoldierAnimationSurface(soldier, static_cast<UINT16>(state));
    auto& appearance = SoldierRenderer().AppearanceFor(*soldier);
    const auto* clip = config.FindClip(*soldier, state, surface, appearance.worn);
    if (!clip) return L"No 3D animation for this state and loadout.";
    if (!gGameSettings.fOptions[TOPTION_BLOOD_N_GORE])
        for (const auto& layer : clip->particles)
            if (layer.particleGore) return L"This preview requires blood and gore enabled.";
    previous = state;
    previousFps = fps;
    preview = {};
    preview.fps = fps ? fps : clip->samplesPerSecond;
    preview.clip = clip;
    preview.slot = soldier->ubID;
    preview.owner = soldier->uiUniqueSoldierIdValue;
    preview.requested = GetJA2Clock();
    config.Load(clip->path);
    for (const auto& layer : clip->particles) config.Load(layer.particleFile);
    if (!clip->ground.particleFile.empty()) config.Load(clip->ground.particleFile);
    if (!clip->corpseFile.empty()) config.Load(clip->corpseFile);
    SetRenderFlags(RENDER_FLAG_FULL);
    return nullptr;
}
#endif

void PreloadGltfMovement(const char* source)
{
    const auto start = std::chrono::steady_clock::now();
    auto& config = SoldierConfig();
    auto& renderer = SoldierRenderer();
    renderer.ResetSector();
    renderer.SetLoading(true);
    const auto before = renderer.CachedSprites();
    config.sectorPending = false;
    config.corpseRedrawPending = false;
    growingPools.clear();
#ifdef _DEBUG
    preview = {};
#endif
    for (auto& clock : clocks) clock = {};
    // Corpses are cached in the static world. Queue their GLBs before the
    // first world pass, even if the sector contains only corpses.
    const auto corpse = config.clips.find(ClipKey(JFK_HITDEATH, RGMDIE_JFK));
    if (corpse != config.clips.end() && !corpse->second.corpseFile.empty() &&
        (config.bodies.count(REGMALE) || config.bodies.count(STOCKYMALE)))
    {
        // Both body types use SMERC_JFK, but may have different model files.
        for (const auto type : {REGMALE, STOCKYMALE})
            if (const auto body = config.bodies.find(type); body != config.bodies.end())
                config.Load(body->second);
        config.Load(corpse->second.corpseFile);
        if (!corpse->second.ground.particleFile.empty()) config.Load(corpse->second.ground.particleFile);
    }
    // Start asset I/O first so it can overlap device initialization. Device
    // setup is independent of sprite preloading and the optional cache.
    if (!config.bodies.empty() && config.spriteCacheBytes)
        PlanSector(config, renderer);
    renderer.PrepareGpu();
    if (config.bodies.empty() || !config.spriteCacheBytes)
    {
        renderer.SetLoading(false);
        renderer.LogPreload(source, start, before);
        return;
    }

    const auto until = std::chrono::steady_clock::now() + config.preloadBudget;
    const bool showStatus = config.preloadBudget.count() > 0 &&
                            (config.sectorPending || renderer.HasPreloadJobs());
    if (showStatus)
        ShowLoadingScreenStatus(L"Preparing character sprites...");
    const bool wait = config.waitForMovement && config.preloadBudget.count() > 0;
    while (config.sectorPending && (wait || std::chrono::steady_clock::now() < until))
    {
        config.PumpAssets();
        if (!config.Busy())
            PlanSector(config, renderer);
        else
            Sleep(1);
    }
    // The frame service picks up optional work after the soft loading budget.
    renderer.WarmUntil(until);
    if (showStatus)
        ShowLoadingScreenStatus(L"");
    renderer.SetLoading(false);
    renderer.LogPreload(source, start, before);
}

void NotifyGltfEquipmentChanged(const SOLDIERTYPE* soldier)
{
    if (soldier && static_cast<unsigned>(soldier->ubID) < TOTAL_SOLDIERS)
        ++equipmentRevision[soldier->ubID];
    else
        ++globalEquipmentRevision;
    ++equipmentNotifications;
}

void InvalidateGltfPalettes()
{
    ++paletteGeneration;
}

void ServiceGltfEarly()
{
    if (activeRenderer)
        activeRenderer->BackgroundStep(SpriteService::Early);
}

void CollectGltfBeforeDraw()
{
#ifdef _DEBUG
    if (preview.clip)
    {
        const auto now = GetJA2Clock();
        if (preview.started ? (now - *preview.started) * 0.001 >= preview.finish : now - preview.requested > 10000)
            preview = {};
        SetRenderFlags(RENDER_FLAG_FULL);
    }
#endif
    if (activeRenderer)
        activeRenderer->BackgroundStep(SpriteService::BeforeDraw);
}

void PollGltfRenderSettings()
{
    if (activeRenderer && activeRenderer->ReloadSettings())
    {
        // Recreate protected bases with the new lighting and projection.
        SoldierConfig().sectorPending = true;
        SetRenderFlags(RENDER_FLAG_FULL);
    }
    // The tactical handler has finished drawing. Let this frame's requests
    // run during presentation, with the usual reserved visible lanes.
    if (activeRenderer)
        activeRenderer->BackgroundStep(SpriteService::BeforePresent);
}

void ServiceGltfWarmup()
{
    if (!activeRenderer)
        return;
    auto& config = SoldierConfig();
    // Publish before logging, asset I/O or scanning the squad. The final
    // service below also picks up jobs that complete during those operations.
    activeRenderer->BackgroundStep(SpriteService::AfterPresent);
    activeRenderer->RuntimeTick();
    // Poll only between frames so bounds and draw always see the same assets.
    config.PumpAssets();
    for (auto it = growingPools.begin(); it != growingPools.end();)
    {
        auto& clock = it->second;
        if (!clock.effect) { ++it; continue; }
        bool done;
        const size_t sample = PoolSample(*clock.effect, GetJA2Clock() - clock.started, done, clock.offset);
        if (sample != clock.sample)
        {
            clock.sample = sample;
            SetRenderFlags(RENDER_FLAG_FULL);
        }
        if (done) it = growingPools.erase(it);
        else ++it;
    }
    if (config.corpseRedrawPending && !config.Busy())
    {
        config.corpseRedrawPending = false;
        SetRenderFlags(RENDER_FLAG_FULL);
    }
    if (!config.spriteCacheBytes || config.bodies.empty())
        return;
    if (config.sectorPending && !config.Busy())
        PlanSector(config, *activeRenderer);
    if (!config.sectorPending && activeRenderer->ScanDue())
    {
        std::set<unsigned> present;
        for (UINT32 i = 0; i < guiNumMercSlots; ++i)
        {
            auto* soldier = MercSlots[i];
            if (!soldier || soldier->bTeam != OUR_TEAM || !soldier->bActive || !soldier->bInSector ||
                !soldier->stats.bLife || TileIsOutOfBounds(soldier->sGridNo) ||
                !config.bodies.count(soldier->ubBodyType) || soldier->ubDirection >= 8)
                continue;
            present.insert(soldier->ubID);
            auto& appearance = activeRenderer->AppearanceFor(*soldier);
            const auto track = [&](UINT16 state) {
                if (!config.HasState(state))
                    return;
                const auto surface = DetermineSoldierAnimationSurface(soldier, state);
                const auto* clip = surface < NUMANIMATIONSURFACETYPES
                    ? config.FindClip(*soldier, state, surface, appearance.worn) : nullptr;
                const auto* key = clip ? activeRenderer->KeyFor(appearance, *clip, soldier->ubDirection) : nullptr;
                activeRenderer->TrackMovement(soldier->ubID, state, clip, key,
                    clip ? PlaybackFrames(state, surface, *clip).count : 0,
                    clip && gAnimSurfaceDatabase[surface].uiNumDirections == 8);
            };
            for (const auto state : cycleStates)
                track(state);
            for (const auto state : idleStates)
                track(state);
        }
        activeRenderer->ForgetAbsent(present);
    }
    activeRenderer->BackgroundStep(SpriteService::Background);
}



void NotifyGltfShot(UINT16 slot, UINT32 owner)
{
    if (slot < clocks.size())
        clocks[slot].Shot(owner);
}

void RestartGltfFireAnimation(UINT16 slot)
{
    // Rapid single shots can return to the same clip between render passes.
    if (slot < clocks.size())
        clocks[slot] = PlaybackClock{};
}

// Shared, unlit billboard composited after the cached sprite on either
// backend. Local plane X is forward and Z is down. Keep the authored origin.
namespace
{
// Only the body uses 32-bit run headers followed by literal pixels. The shadow
// mask has a different encoding and continues to use CroppedLayer::Visit.
struct CompressedBody
{
    FacingRenderer& renderer;
    const FacingRenderer::BodyTables& colors;
    const CroppedLayer<UINT32>& layer;
    const SGPRect& bounds;
    int x, y;
    UINT16* color;
    UINT16* depth;
    size_t stride;
    UINT16 z;
    DrawProfile* profile;
    bool full;

    template<bool Test, bool Write, bool Obscured, bool Strips>
    void Draw(const UINT16* columns) const
    {
        const auto* src = layer.pixels.data();
        const auto* end = src + layer.pixels.size();
        while (src < end)
        {
            const UINT32 header = *src++;
            const int py = y + int(header >> 16);
            const int start = x + int((header >> 8) & 255);
            const int length = 1 + int(header & 255);
            const auto* run = src;
            src += length;
            int first = start, stop = start + length;
            if (!full)
            {
                if (py >= bounds.iBottom) break;
                if (py < bounds.iTop) continue;
                first = (std::max)(first, int(bounds.iLeft));
                stop = (std::min)(stop, int(bounds.iRight));
                if (first >= stop) continue;
                run += first - start;
            }

            auto offset = py * stride + first;
            unsigned tinted = 0;
            for (int px = first; px < stop; ++px, ++offset, ++run)
            {
                UINT32 pixel = *run;
                if (profile) tinted += (pixel >> 17) != 0;
                if constexpr (Test)
                {
                    const UINT16 pixelZ = Strips ? columns[px - x] : z;
                    if (depth[offset] > pixelZ)
                    {
                        // Only the even screen-space checkerboard survives.
                        // Obscured pixels never change the depth buffer.
                        if (!Obscured || ((px + py) & 1))
                        {
                            if (profile) ++profile->rejected;
                            continue;
                        }
                    }
                    else if constexpr (Write)
                        depth[offset] = pixelZ;
                }
                if (pixel >> 17)
                {
                    if (profile) ++profile->palettePixels;
                    pixel = renderer.ResolveColor(pixel, colors, profile);
                }
                color[offset] = static_cast<UINT16>(pixel);
            }
            if (profile)
            {
                const unsigned count = stop - first;
                profile->bodyPixels += count;
                profile->runPixels += count;
                if (count < 4) ++profile->shortRuns;
                else if (count < 8) ++profile->mediumRuns;
                else ++profile->longRuns;
                if (!tinted) ++profile->fixedColorRuns;
                else if (tinted == count) ++profile->paletteRuns;
                else ++profile->mixedRuns;
            }
        }
    }

    template<bool Strips>
    void DrawDepth(const UINT16* columns, bool write, bool obscured) const
    {
        if (obscured)
        {
            if (write) Draw<true, true, true, Strips>(columns);
            else Draw<true, false, true, Strips>(columns);
        }
        else
        {
            if (write) Draw<true, true, false, Strips>(columns);
            else Draw<true, false, false, Strips>(columns);
        }
    }
};
}

struct FlashBillboard
{
    PixelLease texture;
    float x = 0, y = 0, dx = 0, dy = 0, left = 0, top = 0, width = 0, height = 0;
    SGPRect rect{};

    void Setup(Config& config, const Clip& clip, const FlashAnchor& anchor,
               unsigned direction, int ox, int oy, SGPRect& bounds)
    {
        if (clip.flashFile.empty() || !anchor.scale || !config.flashScale)
            return;
        const auto* asset = config.Load(clip.flashFile);
        if (!asset || !asset->meshes_count || !asset->meshes[0].primitives_count)
            return;
        const auto& plane = asset->meshes[0].primitives[0];
        const auto* pos = Attribute(plane, cgltf_attribute_type_position);
        if (!pos || !pos->has_min || !pos->has_max || !plane.material)
            return;
        const auto* map = plane.material->pbr_metallic_roughness.base_color_texture.texture;
        if (!map)
            map = plane.material->emissive_texture.texture;
        if (!map || !map->image)
            return;
        const auto* image = config.LoadTexture(map->image);
        if (!image)
            return;
        const auto view = XMMatrixRotationY(config.yaw + direction * config.directionStep) *
                          XMMatrixRotationX(config.elevation);
        const auto point = XMVector3TransformCoord(XMLoadFloat3(&anchor.tip), view);
        const auto axis = XMVector3TransformNormal(XMLoadFloat3(&anchor.axis), view);
        x = ox + imageOrigin + config.offsetX + XMVectorGetX(point) * config.scale;
        y = oy + imageOrigin + config.offsetY - XMVectorGetY(point) * config.scale;
        dx = XMVectorGetX(axis);
        dy = -XMVectorGetY(axis);
        const float length = std::sqrt(dx*dx + dy*dy);
        if (!(length > 0.0001f))
            return;
        dx /= length;
        dy /= length;
        const float scale = config.scale * config.flashScale * anchor.scale;
        left = pos->min[0] * scale;
        top = pos->min[2] * scale;
        width = pos->max[0] * scale - left;
        height = pos->max[2] * scale - top;
        if (!(width > 0 && height > 0))
            return;
        const float cx = x + dx*(left + width/2) - dy*(top + height/2);
        const float cy = y + dy*(left + width/2) + dx*(top + height/2);
        const float rx = (std::abs(dx)*width + std::abs(dy)*height)/2;
        const float ry = (std::abs(dy)*width + std::abs(dx)*height)/2;
        if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(rx + ry))
            return;
        const auto edge = [](float v, int origin) {
            return origin + static_cast<int>(std::clamp(v - origin, 0.f, float(imageSize)));
        };
        rect = {edge(std::floor(cx-rx), ox), edge(std::floor(cy-ry), oy),
                edge(std::ceil(cx+rx), ox), edge(std::ceil(cy+ry), oy)};
        if (rect.iLeft >= rect.iRight || rect.iTop >= rect.iBottom)
            return;
        texture = image->Pin();
        if (!texture) return;
        bounds.iLeft = (std::min)(bounds.iLeft, rect.iLeft);
        bounds.iTop = (std::min)(bounds.iTop, rect.iTop);
        bounds.iRight = (std::max)(bounds.iRight, rect.iRight);
        bounds.iBottom = (std::max)(bounds.iBottom, rect.iBottom);
    }

    void Blend(int px, int py, UINT16& destination) const
    {
        const float a = px + 0.5f - x, b = py + 0.5f - y;
        const float u = (a*dx + b*dy - left) / width;
        const float v = (b*dx - a*dy - top) / height;
        if (!(u >= 0 && u < 1 && v >= 0 && v < 1))
            return;
        const auto& texel = texture->Sample(u, v, nullptr);
        if (!texel[3] || !(texel[0] | texel[1] | texel[2]))
            return;
        const auto rgb = GetRGBColor(destination);
        const auto plus = [&](int base, int channel) {
            return (std::min)(255, base + (texel[channel] * texel[3] + 127) / 255);
        };
        destination = Get16BPPColor(FROMRGB(plus(SGPGetRValue(rgb), 0), plus(SGPGetGValue(rgb), 1),
                                            plus(SGPGetBValue(rgb), 2)));
    }
};

// Living and dead characters must use the same clipping, palette, shadow
// and STI depth-strip rules. No soldier object is synthesized for a corpse.
static bool BlitGltfPose(const SOLDIERTYPE* soldier, const ROTTING_CORPSE_DEFINITION* corpse,
    const RenderedSprite* sprite, const CroppedLayer<UINT32>* ground, const Clip* clipConfig, unsigned direction, int levelIndex,
    unsigned slot, float flashTime, UINT32 cycle, DrawSample& sample, HVOBJECT object, UINT16 frame,
    int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth, UINT32 pitch, UINT16 z,
    bool testZ, bool writeZ, bool obscured, bool measureOnly, SGPRect& bounds, int zStripIndex)
{
    auto& config = SoldierConfig();
    auto& renderer = SoldierRenderer();
    auto* profile = sample.profile;
    const bool shadowsEnabled = config.shadowDarkness > 0 && config.shadowOpacity > 0;
    const auto& bodyLayer = sprite->body;
    const auto& shadowLayer = sprite->shadow;
    // Position both cached layers before computing clipping and dirty bounds.
    x += clipConfig->shiftX[direction] - imageOrigin;
    y += clipConfig->shiftY[direction] - imageOrigin;
    bounds = {(std::max)(x + bodyLayer.left, static_cast<int>(clip.iLeft)),
              (std::max)(y + bodyLayer.top, static_cast<int>(clip.iTop)),
              (std::min)(x + bodyLayer.right, static_cast<int>(clip.iRight)),
              (std::min)(y + bodyLayer.bottom, static_cast<int>(clip.iBottom))};
    const SGPRect bodyBounds = bounds;
    if (ground)
    {
        const auto& pool = *ground;
        bounds.iLeft = (std::min)(int(bounds.iLeft), x + pool.left);
        bounds.iRight = (std::max)(int(bounds.iRight), x + pool.right);
        bounds.iTop = (std::min)(int(bounds.iTop), y + pool.top);
        bounds.iBottom = (std::max)(int(bounds.iBottom), y + pool.bottom);
    }
    const bool drawGroundShadow = shadowsEnabled && levelIndex == 0 && shadowLayer.left < shadowLayer.right;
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
    FlashBillboard flash;
    if (slot < clocks.size() && !clipConfig->flashFile.empty() && sprite->flash.scale &&
#ifdef _DEBUG
        (soldier && preview.Matches(*soldier) ? preview.clock : clocks[slot]).
#else
        clocks[slot].
#endif
        ShowFlash(*clipConfig, flashTime, cycle, measureOnly))
        flash.Setup(config, *clipConfig, sprite->flash, direction, x, y, bounds);
    bounds.iLeft = (std::max)(bounds.iLeft, clip.iLeft);
    bounds.iTop = (std::max)(bounds.iTop, clip.iTop);
    bounds.iRight = (std::min)(bounds.iRight, clip.iRight);
    bounds.iBottom = (std::min)(bounds.iBottom, clip.iBottom);
    if (measureOnly)
        return true;

    if (profile && slot < TOTAL_SOLDIERS && !profile->seen[slot])
    {
        profile->seen[slot] = true;
        ++profile->visible;
    }
    sample.Begin();
    // Multi-tile soldiers use the vanilla direction's depth strips. Anchor
    // them to the STI frame origin even when the GLB has different bounds.
    std::array<UINT16, imageSize> columnZ;
    const auto* strips = zStripIndex >= 0 && object && object->ppZStripInfo &&
                         zStripIndex < object->usNumberOfObjects && frame < object->usNumberOfObjects
                       ? object->ppZStripInfo[zStripIndex] : nullptr;
    if (strips && strips->ubNumberOfZChanges && strips->pbZChange)
    {
        int next = imageOrigin - clipConfig->shiftX[direction] + object->pETRLEObject[frame].sOffsetX
                 + strips->ubFirstZStripWidth;
        int level = z + strips->bInitialZChange * Z_SUBLAYERS * 10;
        unsigned change = 0;
        for (int col = 0; col < imageSize; ++col)
        {
            while (col >= next && change < strips->ubNumberOfZChanges)
            {
                level += strips->pbZChange[change++] * Z_SUBLAYERS;
                next += 20;
            }
            columnZ[col] = static_cast<UINT16>(level);
        }
    }
    else
        strips = nullptr;
    const auto depthAt = [&](int px) { return strips ? columnZ[px - x] : z; };
    const auto stride = pitch / sizeof(UINT16);
    sample.Finish(&DrawProfile::depth);
    const auto colors = soldier ? renderer.ColorsFor(*soldier, profile, slot, soldier->uiUniqueSoldierIdValue)
                                : renderer.ColorsFor(*corpse, nullptr, TOTAL_SOLDIERS, 0);
    sample.Finish(&DrawProfile::palettes);
    if (ground)
    {
        const auto& pool = *ground;
        const int left = (std::max)(int(bounds.iLeft), x + pool.left);
        const int right = (std::min)(int(bounds.iRight), x + pool.right);
        const int top = (std::max)(int(bounds.iTop), y + pool.top);
        const int bottom = (std::min)(int(bounds.iBottom), y + pool.bottom);
        if (left < right && top < bottom)
            pool.Visit(x, y, left, top, right, bottom, [&](int px, int py, UINT32 pixel) {
                const auto at = py * stride + px;
                if (testZ && depth[at] > depthAt(px)) return;
                if (pixel >> 17) pixel = renderer.ResolveColor(pixel, colors, nullptr);
                const auto opacity = clipConfig->groundOpacity;
                if (opacity >= 1.f) { color[at] = static_cast<UINT16>(pixel); return; }
                const auto old = GetRGBColor(color[at]), tint = GetRGBColor(static_cast<UINT16>(pixel));
                const auto mix = [opacity](int a, int b) { return int(a + opacity * (b-a) + .5f); };
                color[at] = Get16BPPColor(FROMRGB(mix(SGPGetRValue(old), SGPGetRValue(tint)),
                    mix(SGPGetGValue(old), SGPGetGValue(tint)), mix(SGPGetBValue(old), SGPGetBValue(tint))));
            });
    }
    if (drawGroundShadow)
    {
        const bool stock = config.shadowDarkness == 1.f && config.shadowOpacity == 1.f;
        shadowLayer.Visit(x, y, shadowBounds.iLeft, shadowBounds.iTop, shadowBounds.iRight, shadowBounds.iBottom,
            [&](int px, int py, UINT8) {
                if (profile) ++profile->shadowPixels;
                const auto offset = py * stride + px;
                if (!testZ || depth[offset] < depthAt(px))
                    color[offset] = stock ? ShadeTable[color[offset]] :
                        GroundShadowColor(color[offset], config.shadowDarkness, config.shadowOpacity);
            });
        sample.Finish(&DrawProfile::shadow);
    }
    if (bodyBounds.iLeft < bodyBounds.iRight && bodyBounds.iTop < bodyBounds.iBottom &&
        !bodyLayer.pixels.empty())
    {
        const bool full = bodyBounds.iLeft == x + bodyLayer.left && bodyBounds.iRight == x + bodyLayer.right &&
                          bodyBounds.iTop == y + bodyLayer.top && bodyBounds.iBottom == y + bodyLayer.bottom;
        if (profile)
        {
            ++(bodyLayer.compressed ? profile->compressedDraws : profile->rawDraws);
            ++(full ? profile->fullyVisibleDraws : profile->clippedDraws);
            profile->depthStripDraws += testZ && strips;
            profile->obscuredDraws += testZ && obscured;
        }
        if (bodyLayer.compressed)
        {
            const CompressedBody body{renderer, colors, bodyLayer, bodyBounds, x, y, color, depth,
                                      stride, z, profile, full};
            if (!testZ) body.Draw<false, false, false, false>(nullptr);
            else if (strips) body.DrawDepth<true>(columnZ.data(), writeZ, obscured);
            else body.DrawDepth<false>(nullptr, writeZ, obscured);
        }
        else
        {
            bodyLayer.Visit(x, y, bodyBounds.iLeft, bodyBounds.iTop, bodyBounds.iRight, bodyBounds.iBottom,
                [&](int px, int py, UINT32 pixel) {
                    if (profile) ++profile->bodyPixels;
                    const auto offset = py * stride + px;
                    const auto pixelZ = testZ ? depthAt(px) : z;
                    const bool hidden = testZ && depth[offset] > pixelZ;
                    // Keep the obscured checkerboard, but never write depth for it.
                    if (hidden && (!obscured || ((px + py) & 1)))
                    {
                        if (profile) ++profile->rejected;
                        return;
                    }
                    if (pixel >> 17)
                    {
                        if (profile) ++profile->palettePixels;
                        pixel = renderer.ResolveColor(pixel, colors, profile);
                    }
                    color[offset] = static_cast<UINT16>(pixel);
                    if (testZ && writeZ && !hidden)
                        depth[offset] = pixelZ;
                });
        }
    }
    sample.Finish(&DrawProfile::body);
    if (flash.texture)
        for (int py = (std::max)(bounds.iTop, flash.rect.iTop); py < (std::min)(bounds.iBottom, flash.rect.iBottom); ++py)
            for (int px = (std::max)(bounds.iLeft, flash.rect.iLeft); px < (std::min)(bounds.iRight, flash.rect.iRight); ++px)
            {
                const auto offset = py * stride + px;
                if (!testZ || depth[offset] <= depthAt(px))
                    flash.Blend(px, py, color[offset]);
            }
    if (flash.texture) sample.Finish(&DrawProfile::flash);
    return true;
}

static const cgltf_animation* CorpseAnimation(const cgltf_data* asset, const Clip& binding)
{
    if (!asset) return nullptr;
    const cgltf_animation* animation = nullptr;
    if (binding.corpseClip.empty() && asset->animations_count == 1)
        animation = asset->animations;
    else if (!binding.corpseClip.empty())
        for (size_t i = 0; i < asset->animations_count; ++i)
        {
            const auto& candidate = asset->animations[i];
            if (candidate.name && binding.corpseClip == candidate.name)
            {
                if (animation) return nullptr;
                animation = &candidate;
            }
        }
    return animation;
}

bool DrawGltfSoldier(const SOLDIERTYPE& soldier, UINT16 surface, UINT16 frame,
                     int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth,
                     UINT32 pitch, UINT16 z, bool testZ, bool writeZ, bool obscured,
                     bool measureOnly, SGPRect& bounds, int zStripIndex)
{
    auto& config = SoldierConfig();
    if (!config.bodies.count(soldier.ubBodyType))
        return false;
    // A first draw can precede sector preload. Register the frame service
    // before queuing assets, even when no sprite is ready on this draw.
    auto& renderer = SoldierRenderer();
    auto* profile = renderer.ActiveProfile();
    DrawSample sample{profile, measureOnly};
    auto& appearance = renderer.AppearanceFor(soldier);
    sample.Finish(&DrawProfile::equipment);
    const auto* clipConfig = renderer.ClipFor(appearance, soldier, soldier.usAnimState, surface);
#ifdef _DEBUG
    const bool playing = preview.Matches(soldier);
    if (playing) clipConfig = preview.clip;
#endif
    sample.Finish(&DrawProfile::clip);
    // Bounds measurement and drawing must see the same clock, even across a timer tick.
    static UINT32 cycle = guiGameCycleCounter;
    static UINT32 now = GetJA2Clock();
    if (cycle != guiGameCycleCounter)
    {
        cycle = guiGameCycleCounter;
        now = GetJA2Clock();
    }
    UINT32 elapsed = 0;
    const UINT16 slot = soldier.ubID;
#ifdef _DEBUG
    if (!playing)
#endif
    if (slot < clocks.size())
        elapsed = clocks[slot].Update(clipConfig, soldier.uiUniqueSoldierIdValue, now,
                                              soldier.flags.fPauseAllAnimation != 0);
    const auto framesPerDirection = gAnimSurfaceDatabase[surface].uiNumFramesPerDir;
    if (!clipConfig || !framesPerDirection)
    {
        if (!measureOnly)
        {
            if (profile) renderer.RecordUnmapped(soldier.usAnimState);
            renderer.Unavailable(slot, false);
        }
        return false;
    }
    sample.Begin();
    auto* key = renderer.KeyFor(appearance, *clipConfig, soldier.ubDirection);
    sample.Finish(&DrawProfile::key);
    if (!key)
    {
        if (!measureOnly) renderer.Unavailable(slot, true);
        return false;
    }
    auto span = PlaybackFrames(soldier.usAnimState, surface, *clipConfig);
    const unsigned sheetFrame = frame % framesPerDirection;
    unsigned poseFrame = span.Pose(sheetFrame);
#ifdef _DEBUG
    if (!playing)
#endif
    if (slot < clocks.size() && clipConfig->playback == Playback::Normalized && clipConfig->speed != 1.0)
        poseFrame = clocks[slot].PoseFrame(poseFrame, span.count);
    const unsigned direction = soldier.ubDirection;
    if (direction >= clipConfig->shiftX.size())
        return false;
    const auto range = key->Range(config);
    key->time = SampleTime(*clipConfig, range, poseFrame, span.count, elapsed);
    auto* clock = slot < clocks.size() ? &clocks[slot] : nullptr;
#ifdef _DEBUG
    if (playing)
    {
        const float start = clipConfig->startTime.value_or(range.first);
        const double duration = (std::max)(0.0, double(range.last) - start);
        const double fps = clipConfig->samplesPerSecond;
        if (!preview.started)
        {
            preview.started = now;
            // Preview the authored frames independently of tactical playback speed.
            preview.finish = duration * fps / preview.fps + 1.5;
            preview.clock.shotActive = true;
        }
        elapsed = now - *preview.started;
        clock = &preview.clock;
        clock->elapsed = elapsed;
        const double framePosition = elapsed * preview.fps / 1000.0;
        span.count = 1 + static_cast<unsigned>(std::round(duration * fps));
        key->time = framePosition >= duration * fps ? range.last
            : IndependentSample(start, std::floor(framePosition), clipConfig->samplesPerSecond);
    }
#endif
    const double pose = TimelinePose(*clipConfig, range, key->time);
    if (clock && (key->effect || clipConfig->ground.Timed())) clock->AdvanceTimeline(*clipConfig, pose);
    if (key->effect)
        key->effect->Sample(key->particle, *clipConfig, range, span.count, key->time, elapsed * 0.001,
                            clock ? &clock->tracks : nullptr);
    FacingRenderer::GroundLayer ground;
    if (clock && clock->poolSeconds &&
        (!clipConfig->ground.particleGore || gGameSettings.fOptions[TOPTION_BLOOD_N_GORE]))
        if (const auto* effect = renderer.GroundEffect(*clipConfig))
            ground = renderer.LiveGround(*key, *clipConfig, effect->Sample(*clock->poolSeconds));
    const float flashTime = key->time - clipConfig->startTime.value_or(range.first);
    const float requestedTime = key->time;
    // Only switch the displayed pose. JA2 still owns death, inventory and corpse creation.
    const RenderedSprite* sprite = nullptr;
    if (clipConfig->corpseFrame && pose * clipConfig->samplesPerSecond >= clipConfig->corpseFrame - 1)
        if (const auto* dead = CorpseAnimation(config.Load(clipConfig->corpseFile), *clipConfig))
            sprite = renderer.Demand(SpriteKey{key->model, dead, direction, config.Range(*dead).first}, true);
#ifdef _DEBUG
    if (!sprite && playing) sprite = renderer.Demand(*key, false);
    else
#endif
    if (!sprite)
        sprite = renderer.RequestDraw(soldier, elapsed, *key, gAnimSurfaceDatabase[surface].uiNumDirections == 8,
            measureOnly, *clipConfig, range, poseFrame, span.count, sample);
    if (!measureOnly) renderer.RecordCharacter(soldier, now, poseFrame, requestedTime, sprite);
    if (!sprite)
        return false;
    return BlitGltfPose(&soldier, nullptr, sprite, ground.get(), clipConfig, direction, soldier.pathing.bLevel,
        slot, flashTime, cycle, sample, gAnimSurfaceDatabase[surface].hVideoObject, frame,
        x, y, clip, color, depth, pitch, z, testZ, writeZ, obscured, measureOnly, bounds, zStripIndex);
}

bool DrawGltfCorpse(UINT32 index, HVOBJECT object, UINT16 frame,
    int x, int y, const SGPRect& clip, UINT16* color, UINT16* depth, UINT32 pitch, UINT16 z,
    bool testZ, bool writeZ, bool obscured, bool measureOnly, SGPRect& bounds, int zStripIndex)
{
    if (index >= gRottingCorpse.size() || !gRottingCorpse[index].fActivated) return false;
    const auto& def = gRottingCorpse[index].def;
    if (def.ubType != SMERC_JFK || def.ubDirection >= 8 ||
        !gGameSettings.fOptions[TOPTION_BLOOD_N_GORE]) return false;

    auto& config = SoldierConfig();
    const auto body = config.bodies.find(def.ubBodyType);
    const auto row = config.clips.find(ClipKey(JFK_HITDEATH, RGMDIE_JFK));
    if (body == config.bodies.end() || row == config.clips.end() || row->second.corpseFile.empty())
        return false;
    const auto& binding = row->second;
    auto& renderer = SoldierRenderer();
    const auto* model = config.Load(body->second);
    const auto* asset = config.Load(binding.corpseFile);
    if (!model || !asset)
    {
        // Only a pending load warrants repainting. Missing or invalid files
        // must never trigger a permanent full-screen redraw loop.
        if (config.AvailableOrPending(body->second) && config.AvailableOrPending(binding.corpseFile))
            config.corpseRedrawPending = true;
        return false;
    }
    const auto* animation = CorpseAnimation(asset, binding);
    if (!animation) return false;
    // A corpse has palette IDs and a direction, but no live outfit or clock.
    SpriteKey key{model, animation, def.ubDirection, config.Range(*animation).first};
    size_t poolSample = 0;
    const auto it = growingPools.find(index);
    if (const auto* effect = binding.ground.persist && (it == growingPools.end() || !it->second.suppressed)
        ? renderer.GroundEffect(binding) : nullptr)
    {
        if (it == growingPools.end())
            poolSample = binding.ground.hold && effect->occupied.back() ? effect->occupied.size() : 0;
        else
        {
            auto& clock = it->second;
            if (!clock.effect)
            {
                clock.effect = effect;
                bool done;
                clock.sample = PoolSample(*effect, GetJA2Clock() - clock.started, done, clock.offset);
            }
            poolSample = clock.sample;
        }
    }
    const auto* sprite = renderer.CorpseSprite(key, binding, poolSample);
    if (!sprite) return false;
    DrawSample sample{nullptr, measureOnly};
    return BlitGltfPose(nullptr, &def, sprite, sprite->ground.get(), &binding, def.ubDirection, def.bLevel,
        TOTAL_SOLDIERS, 0, 0, sample, object, frame, x, y, clip, color, depth, pitch, z,
        testZ, writeZ, obscured, measureOnly, bounds, zStripIndex);
}
