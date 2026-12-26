// Included inside GltfSoldier.cpp's private namespace. The device never owns
// a window or swap chain. The mutex protects the shared immediate context.
#include "GltfVS.h"
#include "GltfPS.h"
#include "GltfDepthPS.h"
#include "GltfSkinCS.h"
#include "GltfBoundsCS.h"
#include "GltfPackCS.h"

class GltfGpu
{
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    static constexpr UINT maxCells = 8 * 8;
    struct Scene
    {
        XMFLOAT4X4 view[8], sun[8];
        XMFLOAT4 lights[32], camera, ground, shadows[2], curve[1025], canvas;
    };
    struct Part
    {
        UINT pass, flags, tint, slot;
        float cutoff;
        UINT wrapX, wrapY, spare;
    };
    struct Vertex { XMFLOAT3 pos, normal; XMFLOAT4 color; XMFLOAT2 uv; };
    static_assert(sizeof(Vertex) == 48 && sizeof(Part) == 32 && sizeof(Scene) == 18016);

    // Keep D3D11 optional for software-only systems.
    struct Library
    {
        HMODULE handle;
        explicit Library(const wchar_t* name) : handle(LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {}
        ~Library() { if (handle) FreeLibrary(handle); }
        template<class T> T Get(const char* name)
        {
            auto proc = handle ? GetProcAddress(handle, name) : nullptr;
            if (!proc) throw HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
            T function;
            std::memcpy(&function, &proc, sizeof(function));
            return function;
        }
    };
    mutable std::mutex guard;
    std::atomic<HRESULT> status{S_FALSE};
    std::unique_ptr<Library> runtime;
    Ptr<ID3D11Device> device;
    Ptr<IDXGIDevice2> completionDevice;
    Ptr<ID3D11DeviceContext> context;
    Ptr<ID3D11VertexShader> vs;
    Ptr<ID3D11PixelShader> ps, depthPS;
    Ptr<ID3D11InputLayout> layout;
    Ptr<ID3D11RasterizerState> raster;
    Ptr<ID3D11DepthStencilState> depthState;
    Ptr<ID3D11Texture2D> output;
    Ptr<ID3D11RenderTargetView> target;
    Ptr<ID3D11DepthStencilView> depth, sunDepth;
    Ptr<ID3D11ShaderResourceView> sunView;
    Ptr<ID3D11Buffer> sceneBuffer, partBuffer, vb, ib;
    UINT vbSize = 0, ibSize = 0;
    struct SkinVertex { Vertex vertex; SkinInfluence skin; };
    static_assert(sizeof(SkinVertex) == 80 && sizeof(SkinMatrix) == 128);
    Ptr<ID3D11ComputeShader> skinCS, boundsCS, packCS;
    Ptr<ID3D11Texture2D> packedOutput, smallOutput, overflow;
    Ptr<ID3D11RenderTargetView> smallTarget;
    Ptr<ID3D11DepthStencilView> smallDepth;
    Ptr<ID3D11ShaderResourceView> smallSheet;
    Ptr<ID3D11UnorderedAccessView> overflowUav;
    Ptr<ID3D11ShaderResourceView> sheetView;
    Ptr<ID3D11UnorderedAccessView> packedUav, boundsUav;
    Ptr<ID3D11Buffer> postBuffer;
    static constexpr UINT packetRows = 16;
    struct PostSettings
    {
        XMUINT4 masks;
        XMINT4 shifts;
        XMUINT4 style;
        XMFLOAT4 levels;
        XMUINT4 lookup[imageSize];
    };
    Ptr<ID3D11Buffer> bindBuffer, boneBuffer, posedBuffer, extentBuffer;
    Ptr<ID3D11ShaderResourceView> bindView, boneView, extentView;
    Ptr<ID3D11UnorderedAccessView> posedUav, extentUav;
    UINT skinCapacity = 0, boneCapacity = 0, bindCapacity = 0;
    Ptr<ID3D11Buffer> rangeBuffer;
    struct MeshBuffers
    {
        Ptr<ID3D11ShaderResourceView> vertices;
        Ptr<ID3D11Buffer> indices;
        size_t bytes;
        uint64_t lastUse;
    };
    using Resident = std::vector<const MeshBuffers*>;
    std::unordered_map<uint64_t, MeshBuffers> meshes;
    uint64_t batchId = 0;
    size_t meshBytes = 0, meshLimit = SIZE_MAX;
    struct CachedTexture
    {
        Ptr<ID3D11ShaderResourceView> view;
        size_t bytes;
        std::list<const Texture*>::iterator age;
    };
    std::unordered_map<const Texture*, CachedTexture> textures;
    std::list<const Texture*> ages;
    size_t textureBytes = 0, textureLimit = 128u << 20;
    uint64_t textureHits = 0, uploads = 0, uploadedBytes = 0, evicted = 0, mipUploads = 0;
    bool generateMips = true;
    Ptr<ID3D11SamplerState> samplers[2][3][3];

    static void Check(HRESULT hr) { if (FAILED(hr)) throw hr; }

    void Buffer(Ptr<ID3D11Buffer>& buffer, UINT bytes, UINT bind)
    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = bytes;
        desc.BindFlags = bind;
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        Check(device->CreateBuffer(&desc, nullptr, buffer.ReleaseAndGetAddressOf()));
    }

    void Upload(ID3D11Buffer* buffer, const void* data, size_t bytes)
    {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        Check(context->Map(buffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped));
        std::memcpy(mapped.pData, data, bytes);
        context->Unmap(buffer, 0);
    }

    // Caller holds guard. Both the loading screen and a first draw outside
    // normal sector entry use the same one-time device initialization.
    bool EnsureReady()
    {
        if (Status() == S_FALSE)
        {
            try { Init(); status.store(S_OK); }
            catch (HRESULT error) { status.store(error); }
            catch (const std::exception&) { status.store(E_FAIL); }
        }
        return Status() == S_OK;
    }

    void EnsureStaging(Ptr<ID3D11Texture2D>& staging, bool packed, UINT requiredWidth = imageSize * 8)
    {
        D3D11_TEXTURE2D_DESC desc{};
        // A compact GPU-skinned batch appends its expansion flag to the
        // same readback, so no additional GPU/CPU synchronization is needed.
        const UINT rows = packed ? packetRows + 1 : imageSize * 2;
        if (staging)
        {
            staging->GetDesc(&desc);
            // Retain a larger surface after a full-sheet retry to avoid
            // allocating it repeatedly for a sequence of oversized poses.
            if (desc.Height >= rows && desc.Width >= requiredWidth) return;
        }
        // Keep both high-water marks across packed and raw retries.
        const UINT width = (std::max)(desc.Width, requiredWidth);
        const UINT height = (std::max)(desc.Height, rows);
        output->GetDesc(&desc);
        desc.Width = width;
        desc.Height = height;
        desc.BindFlags = 0;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        Check(device->CreateTexture2D(&desc, nullptr, staging.ReleaseAndGetAddressOf()));
    }

    void Init()
    {
        runtime = std::make_unique<Library>(L"d3d11.dll");
        const auto create = runtime->Get<decltype(&D3D11CreateDevice)>("D3D11CreateDevice");
        const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        Check(create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &level, 1, D3D11_SDK_VERSION,
                     &device, nullptr, &context));
        // Optional DXGI 1.2 notification. Older runtimes use nonblocking Map.
        device.As(&completionDevice);
        Check(device->CreateVertexShader(GltfVS, sizeof(GltfVS), nullptr, &vs));
        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,40,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        Check(device->CreateInputLayout(elements, 4, GltfVS, sizeof(GltfVS), &layout));
        Check(device->CreatePixelShader(GltfPS, sizeof(GltfPS), nullptr, &ps));
        Check(device->CreatePixelShader(GltfDepthPS, sizeof(GltfDepthPS), nullptr, &depthPS));
        try
        {
            Check(device->CreateComputeShader(GltfSkinCS, sizeof(GltfSkinCS), nullptr, &skinCS));
        }
        catch (HRESULT) { skinCS.Reset(); }
        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode = D3D11_FILL_SOLID;
        rs.CullMode = D3D11_CULL_NONE;
        rs.DepthClipEnable = TRUE;
        Check(device->CreateRasterizerState(&rs, &raster));
        D3D11_DEPTH_STENCIL_DESC ds{};
        ds.DepthEnable = TRUE;
        ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
        ds.DepthFunc = D3D11_COMPARISON_GREATER;
        Check(device->CreateDepthStencilState(&ds, &depthState));

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = imageSize * 8;
        desc.Height = imageSize * 2;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R32_UINT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        Check(device->CreateTexture2D(&desc, nullptr, &output));
        Check(device->CreateRenderTargetView(output.Get(), nullptr, &target));
        // The small color and depth surfaces also reduce the cost of clears.
        // Allocate once, leaving the full sheet available for immediate retry.
        try
        {
            auto compactDesc = desc;
            compactDesc.Width = maxCells * (imageSize / 2);
            compactDesc.Height /= 2;
            Check(device->CreateTexture2D(&compactDesc, nullptr, &smallOutput));
            Check(device->CreateRenderTargetView(smallOutput.Get(), nullptr, &smallTarget));
            Check(device->CreateShaderResourceView(smallOutput.Get(), nullptr, &smallSheet));
            compactDesc.Format = DXGI_FORMAT_D32_FLOAT;
            compactDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
            Ptr<ID3D11Texture2D> smallZ;
            Check(device->CreateTexture2D(&compactDesc, nullptr, &smallZ));
            Check(device->CreateDepthStencilView(smallZ.Get(), nullptr, &smallDepth));
            compactDesc.Width = compactDesc.Height = 1;
            compactDesc.Format = DXGI_FORMAT_R32_UINT;
            compactDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            Check(device->CreateTexture2D(&compactDesc, nullptr, &overflow));
            Check(device->CreateUnorderedAccessView(overflow.Get(), nullptr, &overflowUav));
        }
        catch (HRESULT) { smallTarget.Reset(); }
        // Optional path. Retain the original sheet for CPU finishing if
        // compute is unavailable or the user disables GPU post-processing.
        try
        {
            Check(device->CreateComputeShader(GltfBoundsCS, sizeof(GltfBoundsCS), nullptr, &boundsCS));
            Check(device->CreateComputeShader(GltfPackCS, sizeof(GltfPackCS), nullptr, &packCS));
            Check(device->CreateShaderResourceView(output.Get(), nullptr, &sheetView));
            auto packet = desc;
            packet.Width = imageSize * maxCells;
            packet.Height = packetRows;
            packet.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            Check(device->CreateTexture2D(&packet, nullptr, &packedOutput));
            Check(device->CreateUnorderedAccessView(packedOutput.Get(), nullptr, &packedUav));
            D3D11_BUFFER_DESC b{};
            b.ByteWidth = maxCells * 12 * sizeof(UINT);
            b.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
            Ptr<ID3D11Buffer> boxes;
            Check(device->CreateBuffer(&b, nullptr, &boxes));
            D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
            view.Format = DXGI_FORMAT_R32_UINT;
            view.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            view.Buffer.NumElements = maxCells*12;
            Check(device->CreateUnorderedAccessView(boxes.Get(), &view, &boundsUav));
            Buffer(postBuffer, sizeof(PostSettings), D3D11_BIND_CONSTANT_BUFFER);
        }
        catch (HRESULT) { packCS.Reset(); }
        Ptr<ID3D11Texture2D> z;
        // The depth surface must match the full two-row color atlas, even
        // though only the upper row is depth tested.
        desc.Format = DXGI_FORMAT_D32_FLOAT;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        Check(device->CreateTexture2D(&desc, nullptr, &z));
        Check(device->CreateDepthStencilView(z.Get(), nullptr, &depth));
        desc.Width = imageSize * maxCells;
        desc.Height = imageSize;
        desc.Format = DXGI_FORMAT_R32_TYPELESS;
        desc.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
        Check(device->CreateTexture2D(&desc, nullptr, z.ReleaseAndGetAddressOf()));
        D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        Check(device->CreateDepthStencilView(z.Get(), &dsv, &sunDepth));
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = DXGI_FORMAT_R32_FLOAT;
        srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srv.Texture2D.MipLevels = 1;
        Check(device->CreateShaderResourceView(z.Get(), &srv, &sunView));
        Buffer(sceneBuffer, sizeof(Scene), D3D11_BIND_CONSTANT_BUFFER);
        Buffer(partBuffer, sizeof(Part), D3D11_BIND_CONSTANT_BUFFER);
        ID3D11Buffer* buffers[] = {sceneBuffer.Get(), partBuffer.Get()};
        context->VSSetConstantBuffers(0, 2, buffers);
        context->PSSetConstantBuffers(0, 2, buffers);
        context->IASetInputLayout(layout.Get());
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context->VSSetShader(vs.Get(), nullptr, 0);
        context->RSSetState(raster.Get());
        context->OMSetDepthStencilState(depthState.Get(), 0);
    }

    static size_t Footprint(const Texture& tex, bool mip)
    {
        size_t bytes = 0;
        UINT w = tex.width, h = tex.height;
        for (;;)
        {
            bytes += size_t(w)*h*sizeof(Texel);
            if (!mip || (w == 1 && h == 1)) return bytes;
            w = (std::max)(1u, w/2);
            h = (std::max)(1u, h/2);
        }
    }

    void TrimTextures(size_t incoming)
    {
        while (!ages.empty() && textureBytes + incoming > textureLimit)
        {
            const auto victim = textures.find(ages.back());
            textureBytes -= victim->second.bytes;
            textures.erase(victim);
            ages.pop_back();
            ++evicted;
        }
    }

    ID3D11SamplerState* Sampler(bool linear, UINT x, UINT y)
    {
        auto& state = samplers[linear][x][y];
        if (!state)
        {
            constexpr D3D11_TEXTURE_ADDRESS_MODE modes[] = {
                D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_MIRROR};
            D3D11_SAMPLER_DESC d{};
            d.Filter = linear ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_POINT;
            d.AddressU = modes[x];
            d.AddressV = modes[y];
            d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
            d.ComparisonFunc = D3D11_COMPARISON_NEVER;
            d.MaxAnisotropy = 1;
            d.MaxLOD = D3D11_FLOAT32_MAX;
            Check(device->CreateSamplerState(&d, &state));
        }
        return state.Get();
    }

    // A cold batch pins only its missing images. Recheck after each unlock
    // because another worker can change GPU residency during a WIC decode.
    // A vector avoids allocating a hash table for every warm batch.
    struct Uploads : std::vector<std::pair<const Texture*, PixelLease>>
    {
        const DecodedTexture* Find(const Texture* tex) const
        {
            for (const auto& entry : *this)
                if (entry.first == tex) return entry.second.get();
            return nullptr;
        }
    };
    bool PrepareTextures(const PosedFrame& frame, std::unique_lock<std::mutex>& lock, Uploads& pins)
    {
        for (;;)
        {
            const Texture* missing = nullptr;
            for (const auto* part : frame.parts)
            {
                const auto* tex = part->texture;
                if (!tex) continue;
                const auto found = textures.find(tex);
                if (found != textures.end())
                {
                    if (!pins.empty()) ages.splice(ages.begin(), ages, found->second.age);
                }
                else if (!pins.Find(tex))
                {
                    missing = tex;
                    break;
                }
            }
            if (!missing) break;
            // Check before pinning potentially many large buffers. Warm
            // batches cost no set allocations. Each rescan touches resident
            // batch members so the final uploads can only evict other images.
            if (pins.empty())
            {
                size_t remaining = textureLimit;
                std::set<const Texture*> counted;
                for (const auto* part : frame.parts)
                {
                    const auto* tex = part->texture;
                    if (!tex || !counted.insert(tex).second) continue;
                    const size_t bytes = Footprint(*tex, generateMips && !tex->preserve);
                    if (bytes > remaining) return false;
                    remaining -= bytes;
                }
            }
            const auto budget = textureLimit;
            const auto mip = generateMips;
            lock.unlock();
            auto pixels = missing->Pin();
            lock.lock();
            if (!pixels || budget != textureLimit || mip != generateMips) return false;
            pins.emplace_back(missing, std::move(pixels));
        }
        return true;
    }

    ID3D11ShaderResourceView* Material(const Texture* tex, const Uploads& pins)
    {
        if (!tex) return nullptr;
        const auto it = textures.find(tex);
        if (it != textures.end())
        {
            ++textureHits;
            ages.splice(ages.begin(), ages, it->second.age);
            return it->second.view.Get();
        }
        const bool mip = generateMips && !tex->preserve && (tex->width > 1 || tex->height > 1);
        const size_t bytes = Footprint(*tex, mip);
        TrimTextures(bytes);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = tex->width;
        desc.Height = tex->height;
        desc.MipLevels = mip ? 0 : 1;
        desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.Usage = mip ? D3D11_USAGE_DEFAULT : D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (mip)
        {
            desc.BindFlags |= D3D11_BIND_RENDER_TARGET;
            desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        }
        const auto* imageData = pins.Find(tex);
        if (!imageData) throw E_UNEXPECTED;
        D3D11_SUBRESOURCE_DATA data{imageData->pixels.data(), tex->width*4, 0};
        Ptr<ID3D11Texture2D> image;
        Ptr<ID3D11ShaderResourceView> srv;
        Check(device->CreateTexture2D(&desc, mip ? nullptr : &data, &image));
        Check(device->CreateShaderResourceView(image.Get(), nullptr, &srv));
        if (mip)
        {
            context->UpdateSubresource(image.Get(), 0, nullptr, data.pSysMem, data.SysMemPitch, 0);
            context->GenerateMips(srv.Get());
            ++mipUploads;
        }
        ages.push_front(tex);
        textures.emplace(tex, CachedTexture{srv, bytes, ages.begin()});
        textureBytes += bytes;
        uploadedBytes += tex->Bytes();
        ++uploads;
        return srv.Get();
    }

    // Fit each light projection to the whole equipped pose, just as BuildSunDepth does.
    static bool FitSun(XMFLOAT4X4& matrix, const PosedFrame& frame, FXMVECTOR sun, int size)
    {
        const auto up = std::abs(XMVectorGetY(sun)) > 0.95f ? XMVectorSet(1,0,0,0) : XMVectorSet(0,1,0,0);
        const auto basis = XMMatrixLookToLH(XMVectorZero(), sun, up);
        XMFLOAT3X3 m;
        XMStoreFloat3x3(&m, basis);
        float x0 = FLT_MAX, y0 = FLT_MAX, z0 = FLT_MAX, x1 = -FLT_MAX, y1 = -FLT_MAX;
        for (const auto* posedPart : frame.parts)
        {
            const auto& part = *posedPart;
            if (!part.castShadow) continue;
            const auto* points = part.positions.data();
            const auto count = part.positions.size();
            for (size_t i = 0; i < count; ++i)
            {
                const auto& p = points[i];
                const float x = p.z*m._31 + p.y*m._21 + p.x*m._11;
                const float y = p.z*m._32 + p.y*m._22 + p.x*m._12;
                const float z = p.z*m._33 + p.y*m._23 + p.x*m._13;
                if (x < x0) x0 = x;
                if (y < y0) y0 = y;
                if (z < z0) z0 = z;
                if (x > x1) x1 = x;
                if (y > y1) y1 = y;
            }
        }
        const float span = (std::max)(x1-x0, y1-y0);
        if (!(span > 1.e-6f) || !std::isfinite(span)) return false;
        const float scale = (size-4.f)/span;
        XMStoreFloat4x4(&matrix, basis * XMMatrixTranslation(-x0,-y0,-z0) *
            XMMatrixScaling(scale, scale, scale/4096.f) * XMMatrixTranslation(2,2,0.01f));
        return true;
    }

    static UINT Wrap(cgltf_wrap_mode mode)
    {
        return mode == cgltf_wrap_mode_clamp_to_edge ? 1u : mode == cgltf_wrap_mode_mirrored_repeat ? 2u : 0u;
    }

    void SkinInput(Ptr<ID3D11Buffer>& buffer, Ptr<ID3D11ShaderResourceView>& view,
                   UINT bytes, DXGI_FORMAT format)
    {
        Buffer(buffer, bytes, D3D11_BIND_SHADER_RESOURCE);
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
        desc.Format = format;
        desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
        desc.Buffer.NumElements = bytes / 16;
        Check(device->CreateShaderResourceView(buffer.Get(), &desc, view.ReleaseAndGetAddressOf()));
    }

    static void PackVertices(const PosedPart& part, Vertex* vertices, SkinVertex* skin, UINT offset)
    {
        const auto* pos = part.positions.data();
        const auto* normals = part.normals.empty() ? nullptr : part.normals.data();
        const auto* colors = part.colors.empty() ? nullptr : part.colors.data();
        const auto* uv = part.uvs.data();
        const auto* alpha = part.alphas.data();
        for (size_t i = 0; i < part.positions.size(); ++i)
        {
            auto* v = skin ? &skin[i].vertex : &vertices[i];
            if (skin && !part.influences.empty())
            {
                auto& influence = skin[i].skin;
                influence = part.influences[i];
                auto& j = influence.joints;
                j.x += offset; j.y += offset; j.z += offset; j.w += offset;
            }
            v->pos = pos[i];
            v->normal = normals ? normals[i] : XMFLOAT3(0,0,0);
            v->color = colors ? XMFLOAT4(colors[i][0],colors[i][1],colors[i][2],part.texture ? alpha[i] : 1.f)
                              : XMFLOAT4(1,1,1,1);
            v->uv = part.texture ? uv[i] : XMFLOAT2(0,0);
        }
    }

    Ptr<ID3D11Buffer> Immutable(const void* data, UINT bytes, UINT bind)
    {
        D3D11_BUFFER_DESC desc{};
        desc.ByteWidth = bytes;
        desc.BindFlags = bind;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        D3D11_SUBRESOURCE_DATA init{};
        init.pSysMem = data;
        Ptr<ID3D11Buffer> result;
        Check(device->CreateBuffer(&desc, &init, &result));
        return result;
    }

    // Called under guard through submission. Rehash preserves entry addresses.
    // The complete batch fits the budget, so eviction never needs a pinned part.
    bool ResolveMeshes(const PosedFrame& frame, size_t limit, Resident& resident, JobTimes& timing)
    {
        ++batchId;
        resident.reserve(frame.parts.size());
        for (const auto* part : frame.parts)
        {
            if (part->positions.empty() || part->indices.empty()) return false;
            auto hit = meshes.find(part->uploadId);
            if (hit != meshes.end()) hit->second.lastUse = batchId;
        }
        for (const auto* part : frame.parts)
        {
            auto hit = meshes.find(part->uploadId);
            if (hit != meshes.end())
            {
                resident.push_back(&hit->second);
                ++timing.meshHits;
                continue;
            }
            const UINT vbBytes = static_cast<UINT>(part->positions.size()*sizeof(SkinVertex));
            const UINT ibBytes = static_cast<UINT>(part->indices.size()*sizeof(UINT));
            MeshBuffers entry{};
            entry.bytes = vbBytes + ibBytes;
            entry.lastUse = batchId;
            while (meshBytes + entry.bytes > limit)
            {
                auto oldest = std::min_element(meshes.begin(), meshes.end(),
                    [](const auto& a, const auto& b) { return a.second.lastUse < b.second.lastUse; });
                if (oldest == meshes.end() || oldest->second.lastUse == batchId) return false;
                meshBytes -= oldest->second.bytes;
                meshes.erase(oldest);
            }
            try
            {
                std::vector<SkinVertex> vertices(part->positions.size());
                PackVertices(*part, nullptr, vertices.data(), 0);
                auto buffer = Immutable(vertices.data(), vbBytes, D3D11_BIND_SHADER_RESOURCE);
                D3D11_SHADER_RESOURCE_VIEW_DESC view{};
                view.Format = DXGI_FORMAT_R32G32B32A32_UINT;
                view.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
                view.Buffer.NumElements = vbBytes / 16;
                Check(device->CreateShaderResourceView(buffer.Get(), &view, &entry.vertices));
                std::vector<UINT> indices(part->indices.begin(), part->indices.end());
                entry.indices = Immutable(indices.data(), ibBytes, D3D11_BIND_INDEX_BUFFER);
            }
            catch (HRESULT) { return false; } // Try the existing streaming buffers.
            const auto& stored = meshes.emplace(part->uploadId, std::move(entry)).first->second;
            meshBytes += stored.bytes;
            timing.meshBytes += stored.bytes;
            ++timing.meshUploads;
            resident.push_back(&stored);
        }
        return true;
    }

    void Skin(const std::vector<SkinVertex>& input, const PosedFrame& frame, const Resident& resident, UINT count)
    {
        const auto& bones = frame.palette;
        if (!extentBuffer)
        {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = maxCells * 5 * sizeof(UINT);
            desc.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
            Check(device->CreateBuffer(&desc, nullptr, &extentBuffer));
            D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
            u.Format = DXGI_FORMAT_R32_UINT;
            u.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            u.Buffer.NumElements = maxCells * 5;
            Check(device->CreateUnorderedAccessView(extentBuffer.Get(), &u, &extentUav));
            D3D11_SHADER_RESOURCE_VIEW_DESC v{};
            v.Format = DXGI_FORMAT_R32_UINT;
            v.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            v.Buffer.NumElements = maxCells * 5;
            Check(device->CreateShaderResourceView(extentBuffer.Get(), &v, &extentView));
        }
        if (resident.empty() && bindCapacity < count)
        {
            SkinInput(bindBuffer, bindView, count*sizeof(SkinVertex), DXGI_FORMAT_R32G32B32A32_UINT);
            bindCapacity = count;
        }
        if (!rangeBuffer) Buffer(rangeBuffer, sizeof(XMUINT4), D3D11_BIND_CONSTANT_BUFFER);
        if (skinCapacity < count)
        {
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth = count*sizeof(Vertex);
            desc.BindFlags = D3D11_BIND_VERTEX_BUFFER | D3D11_BIND_UNORDERED_ACCESS;
            desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
            Check(device->CreateBuffer(&desc, nullptr, posedBuffer.ReleaseAndGetAddressOf()));
            D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
            u.Format = DXGI_FORMAT_R32_TYPELESS;
            u.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
            u.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
            u.Buffer.NumElements = desc.ByteWidth / 4;
            Check(device->CreateUnorderedAccessView(posedBuffer.Get(), &u, posedUav.ReleaseAndGetAddressOf()));
            skinCapacity = count;
        }
        if (boneCapacity < bones.size())
        {
            const UINT n = static_cast<UINT>(bones.size());
            SkinInput(boneBuffer, boneView, n*sizeof(SkinMatrix), DXGI_FORMAT_R32G32B32A32_FLOAT);
            boneCapacity = n;
        }
        if (resident.empty()) Upload(bindBuffer.Get(), input.data(), input.size()*sizeof(SkinVertex));
        Upload(boneBuffer.Get(), bones.data(), bones.size()*sizeof(SkinMatrix));
        ID3D11Buffer* empty = nullptr;
        UINT zero = 0;
        context->IASetVertexBuffers(0, 1, &empty, &zero, &zero);
        ID3D11ShaderResourceView* none = nullptr;
        context->VSSetShaderResources(2, 1, &none);
        const UINT clear[4]{UINT_MAX,UINT_MAX,UINT_MAX,UINT_MAX};
        context->ClearUnorderedAccessViewUint(extentUav.Get(), clear);
        ID3D11UnorderedAccessView* outputs[]{posedUav.Get(),extentUav.Get()};
        if (overflowUav)
        {
            const UINT zeros[4]{};
            context->ClearUnorderedAccessViewUint(overflowUav.Get(), zeros);
            context->CSSetUnorderedAccessViews(4, 1, overflowUav.GetAddressOf(), nullptr);
        }
        context->CSSetShader(skinCS.Get(), nullptr, 0);
        context->CSSetConstantBuffers(0, 1, sceneBuffer.GetAddressOf());
        context->CSSetConstantBuffers(3, 1, rangeBuffer.GetAddressOf());
        context->CSSetShaderResources(4, 1, boneView.GetAddressOf());
        context->CSSetUnorderedAccessViews(0, 2, outputs, nullptr);
        // Keep one output, shadow extent reduction and overflow flag for the
        // assembled character. Only the local vertex and joint ranges vary.
        UINT base = 0;
        const auto dispatch = [&](ID3D11ShaderResourceView* view, UINT n, UINT palette, UINT cell) {
            const XMUINT4 range{n, palette, base, cell};
            Upload(rangeBuffer.Get(), &range, sizeof(range));
            context->CSSetShaderResources(3, 1, &view);
            context->Dispatch((n+63)/64, 1, 1);
            base += n;
        };
        if (resident.empty()) dispatch(bindView.Get(), count, 0, UINT_MAX);
        for (size_t i = 0; i < resident.size(); ++i)
            dispatch(resident[i]->vertices.Get(), static_cast<UINT>(frame.parts[i]->positions.size()), frame.offsets[i],
                     frame.cells.empty() ? UINT_MAX : frame.cells[i]);
        context->CSSetShaderResources(3, 1, &none);
        outputs[0] = outputs[1] = nullptr;
        context->CSSetUnorderedAccessViews(4, 1, outputs, nullptr);
        context->CSSetUnorderedAccessViews(0, 2, outputs, nullptr);
        context->VSSetShaderResources(2, 1, extentView.GetAddressOf());
    }

    static PostSettings MakePostSettings(const RenderSettings& cfg, const SpriteRaster& raster, bool ground)
    {
        PostSettings data{};
        data.masks = {gusRedMask, gusGreenMask, gusBlueMask, gusAlphaMask};
        data.shifts = {gusRedShift, gusGreenShift, gusBlueShift, Get16BPPColor(FROMRGB(1,1,1))};
        const auto& gear = cfg.separateEquipment ? cfg.equipmentLighting : cfg.lighting;
        const float width = cfg.outlineStrength > 0 ? cfg.outlineWidth : 0;
        const UINT whole = static_cast<UINT>(width);
        data.style = {whole, UINT(width > whole), UINT(cfg.lighting.grade), UINT(gear.grade)};
        data.levels = {cfg.lighting.saturation,gear.saturation,ground ? 1.f : 0.f,0};
        // Generate the same rounded, origin-relative fractional grid as Pixelate.
        const auto edge = [&](int i) { return imageOrigin + int(std::round(i * cfg.pixelSize)); };
        int block = int(std::floor(-imageOrigin / cfg.pixelSize));
        for (int x = 0; x < imageSize; ++x)
        {
            while (edge(block+1) <= x) ++block;
            const int center = imageOrigin + int(std::floor((block+0.5f)*cfg.pixelSize));
            const int sample = std::clamp(center, (std::max)(0,edge(block)), (std::min)(imageSize,edge(block+1))-1);
            auto& row = data.lookup[x];
            row.x = sample;
            row.y = raster.fullRamp[x] | (raster.fringeRamp[x]<<8);
            std::memcpy(&row.z, &cfg.lighting.channel[x], sizeof(float));
            std::memcpy(&row.w, &gear.channel[x], sizeof(float));
        }
        return data;
    }

    void PackSheet(const PostSettings& settings, UINT count)
    {
        Upload(postBuffer.Get(), &settings, sizeof(settings));
        const UINT clear[4]{256,256,256,256};
        context->ClearUnorderedAccessViewUint(boundsUav.Get(), clear);
        context->CSSetConstantBuffers(2, 1, postBuffer.GetAddressOf());
        const UINT side = static_cast<UINT>(settings.levels.w);
        context->CSSetShaderResources(5, 1, side == imageSize ? sheetView.GetAddressOf() : smallSheet.GetAddressOf());
        ID3D11UnorderedAccessView* targets[]{boundsUav.Get(), packedUav.Get()};
        context->CSSetUnorderedAccessViews(2, 2, targets, nullptr);
        context->CSSetShader(boundsCS.Get(), nullptr, 0);
        context->Dispatch(count*(side/16),side/16,1);
        context->CSSetShader(packCS.Get(), nullptr, 0);
        context->Dispatch(packetRows,count,1);
        targets[0] = targets[1] = nullptr;
        context->CSSetUnorderedAccessViews(2, 2, targets, nullptr);
        ID3D11ShaderResourceView* none = nullptr;
        context->CSSetShaderResources(5, 1, &none);
    }

    // Rows may have driver padding. Copy the two compact payloads directly
    // into the sprite cache format without rebuilding an intermediate Image.
    static bool Unpack(const D3D11_MAPPED_SUBRESOURCE& map, UINT cell, RenderedSprite& sprite)
    {
        const auto* base = static_cast<const BYTE*>(map.pData) + cell*imageSize*sizeof(UINT);
        const auto* header = reinterpret_cast<const UINT*>(base);
        const auto area = [](const UINT* rect) -> size_t {
            if (rect[0] >= rect[2] || rect[1] >= rect[3] || rect[2] > imageSize || rect[3] > imageSize)
                return 0;
            return (rect[2]-rect[0])*(rect[3]-rect[1]);
        };
        const size_t body = area(header), mask = area(header+4);
        constexpr size_t rowBytes = imageSize*sizeof(UINT);
        size_t offset = 8*sizeof(UINT);
        if (!body || offset + body*sizeof(UINT) + mask > packetRows*rowBytes) return false;
        const auto copy = [&](auto& layer, const UINT* rect, size_t count) {
            if (!count) return;
            layer.left = rect[0]; layer.top = rect[1];
            layer.right = rect[2]; layer.bottom = rect[3];
            layer.pixels.resize(count);
            auto* dest = reinterpret_cast<BYTE*>(layer.pixels.data());
            size_t remaining = count*sizeof(layer.pixels[0]);
            while (remaining)
            {
                const size_t column = offset % rowBytes;
                const size_t bytes = (std::min)(remaining, rowBytes-column);
                std::memcpy(dest, base + (offset/rowBytes)*map.RowPitch + column, bytes);
                dest += bytes;
                offset += bytes;
                remaining -= bytes;
            }
        };
        copy(sprite.body, header, body);
        copy(sprite.shadow, header+4, mask);
        return true;
    }

    void Submit(const Scene& scene, const RenderSettings& cfg, const PosedFrame& frame, const Resident& resident,
                const std::vector<Vertex>& vertices, const std::vector<SkinVertex>& skin, const std::vector<UINT>& indices,
                bool shadows, bool ground, Ptr<ID3D11Texture2D>& staging, const PostSettings* post, const Uploads& pins)
    {
        const UINT vertexBytes = static_cast<UINT>(vertices.size()*sizeof(Vertex));
        const UINT indexBytes = static_cast<UINT>(indices.size()*sizeof(UINT));
        if (vbSize < vertexBytes)
        {
            Buffer(vb, vertexBytes, D3D11_BIND_VERTEX_BUFFER);
            vbSize = vertexBytes;
        }
        if (ibSize < indexBytes)
        {
            Buffer(ib, indexBytes, D3D11_BIND_INDEX_BUFFER);
            ibSize = indexBytes;
        }
        if (vertexBytes) Upload(vb.Get(), vertices.data(), vertexBytes);
        if (indexBytes) Upload(ib.Get(), indices.data(), indexBytes);
        Upload(sceneBuffer.Get(), &scene, sizeof(scene));
        const UINT stride = sizeof(Vertex), offset = 0;
        const bool skinned = !frame.palette.empty();
        if (skinned) Skin(skin, frame, resident, static_cast<UINT>(scene.shadows[0].w));
        auto* stream = skinned ? posedBuffer.Get() : vb.Get();
        context->IASetVertexBuffers(0, 1, &stream, &stride, &offset);
        if (resident.empty()) context->IASetIndexBuffer(ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        const float clear[4]{};
        const UINT side = static_cast<UINT>(scene.canvas.x);
        const bool compact = side < imageSize;
        auto& colorTarget = compact ? smallTarget : target;
        auto& depthTarget = compact ? smallDepth : depth;
        context->ClearRenderTargetView(colorTarget.Get(), clear);
        context->ClearDepthStencilView(depthTarget.Get(), D3D11_CLEAR_DEPTH, 0, 0);
        const UINT count = static_cast<UINT>(scene.ground.w);
        ID3D11ShaderResourceView* none = nullptr;
        context->PSSetShaderResources(1, 1, &none);
        for (UINT pass = 0; pass < 3; ++pass)
        {
            if ((!pass && !shadows) || (pass == 1 && !ground)) continue;
            const float size = pass ? float(side) : scene.ground.z;
            D3D11_VIEWPORT viewport{0, pass == 1 ? float(side) : 0.f, size*(frame.cells.empty() ? count : frame.viewsPerPose), size, 0, 1};
            context->RSSetViewports(1, &viewport);
            if (!pass)
            {
                context->ClearDepthStencilView(sunDepth.Get(), D3D11_CLEAR_DEPTH, 0, 0);
                context->OMSetRenderTargets(0, nullptr, sunDepth.Get());
                context->PSSetShader(depthPS.Get(), nullptr, 0);
            }
            else
            {
                context->OMSetRenderTargets(1, colorTarget.GetAddressOf(), pass == 2 ? depthTarget.Get() : nullptr);
                context->PSSetShader(ps.Get(), nullptr, 0);
                if (shadows) context->PSSetShaderResources(1, 1, sunView.GetAddressOf());
            }
            UINT start = 0;
            INT base = 0;
            size_t primitive = 0;
            for (const auto* posedPart : frame.parts)
            {
                const auto& part = *posedPart;
                const UINT flags = (part.texture ? 1u : 0u) | (!part.normals.empty() ? 2u : 0u) |
                    (part.equipment && cfg.separateEquipment ? 4u : 0u) |
                    (!part.colors.empty() ? 8u : 0u) |
                    (part.texture && part.texture->preserve ? 16u : 0u) | (part.outline ? 0u : 32u);
                const UINT cell = frame.cells.empty() ? 0 : frame.cells[primitive];
                // Keep projection identical to a standalone view. Move the
                // viewport once per pose to place it in the shared sheet.
                if (viewport.TopLeftX != cell*size*frame.viewsPerPose)
                {
                    viewport.TopLeftX = cell*size*frame.viewsPerPose;
                    context->RSSetViewports(1, &viewport);
                }
                Part params{pass, flags, part.color, part.slot, part.alphaCutoff,
                    part.sampler ? Wrap(part.sampler->wrap_s) : 0u,
                    part.sampler ? Wrap(part.sampler->wrap_t) : 0u, cell};
                Upload(partBuffer.Get(), &params, sizeof(params));
                auto* texture = Material(part.texture, pins);
                if (texture && !part.texture->preserve)
                {
                    auto* sampler = Sampler(cfg.linearTextures, params.wrapX, params.wrapY);
                    context->PSSetSamplers(0, 1, &sampler);
                }
                context->PSSetShaderResources(0, 1, &texture);
                if (!resident.empty())
                    context->IASetIndexBuffer(resident[primitive++]->indices.Get(), DXGI_FORMAT_R32_UINT, 0);
                if (pass == 2 || part.castShadow)
                    context->DrawIndexedInstanced(static_cast<UINT>(part.indices.size()), frame.cells.empty() ? count : frame.viewsPerPose, resident.empty() ? start : 0, base, 0);
                start += static_cast<UINT>(part.indices.size());
                base += static_cast<INT>(part.positions.size());
            }
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
        ID3D11ShaderResourceView* unbound = nullptr;
        context->PSSetShaderResources(0, 1, &unbound);
        EnsureStaging(staging, post != nullptr, count*(post ? imageSize : side));
        if (post) PackSheet(*post, count);
        const UINT rows = post ? packetRows : (ground ? 2*side : side);
        const D3D11_BOX box{0,0,0,count*(post ? imageSize : side),rows,1};
        const auto& sheet = compact ? smallOutput : output;
        context->CopySubresourceRegion(staging.Get(),0,0,0,0,post ? packedOutput.Get() : sheet.Get(),0,&box);
        if (compact && skinned)
            context->CopySubresourceRegion(staging.Get(),0,0,rows,0,overflow.Get(),0,nullptr);
    }

    static void ReadCell(SpriteRaster& raster, const D3D11_MAPPED_SUBRESOURCE& map,
                         UINT cell, bool ground, int side)
    {
        raster.Clear();
        auto& image = raster.image;
        auto& shadow = raster.shadow;
        const int pad = (imageSize-side)/2;
        for (int y = pad; y < pad+side; ++y)
        {
            const auto* row = reinterpret_cast<const UINT*>(static_cast<const BYTE*>(map.pData) + (y-pad)*map.RowPitch)
                              + cell*side;
            const auto* mask = ground ? row + side*(map.RowPitch/sizeof(UINT)) : nullptr;
            for (int x = pad; x < pad+side; ++x)
            {
                const int index = y*imageSize+x;
                if (ground && mask[x-pad])
                {
                    shadow.pixels[index] = 1;
                    if (x < shadow.left) shadow.left = x;
                    if (x >= shadow.right) shadow.right = x+1;
                    if (y < shadow.top) shadow.top = y;
                    shadow.bottom = y+1;
                }
                const UINT value = row[x-pad];
                if (!value) continue;
                UINT color;
                if (value & 0x20000000u)
                    color = (value & 0xfffffu) | (((value >> 20) & 511u) << 22);
                else if (value & 0x08000000u)
                    color = value & 65535;
                else
                    color = Get16BPPColor(FROMRGB(value & 255, (value >> 8) & 255, (value >> 16) & 255));
                // Palette words already carry the outline opt-out in bit 16.
                if (!(value & 0x20000000u) && (value & 0x10000000u)) color |= Pixel::noOutline;
                image.pixels[index] = Pixel(0, color, (value & 0x40000000u) != 0);
                if (x < image.left) image.left = x;
                if (x >= image.right) image.right = x+1;
                if (y < image.top) image.top = y;
                image.bottom = y+1;
            }
        }
    }

public:
    struct ReadbackSlot
    {
        std::atomic<bool> reading{false};
        HANDLE laneReady = nullptr; // Borrowed from the preload scheduler.
        struct CloseEvent { void operator()(HANDLE event) const { CloseHandle(event); } };
        std::unique_ptr<void, CloseEvent> ready;
        // Worker-owned estimates survive slot reuse, including during preload.
        struct Watchdog
        {
            double ms;
            DWORD Timeout() const { return static_cast<DWORD>(ms + 0.5); }

            void Observe(double elapsedMs)
            {
                // Leave headroom for jitter. Respond faster to growing queues
                // than to a single unusually quick notification.
                const double target = (std::clamp)(1.5 * elapsedMs + 1.0, 3.0, 16.0);
                ms += (target - ms) * (target > ms ? 0.5 : 0.125);
            }
        };
        Watchdog singlePose{4.0}, multiPose{8.0};
        bool pending = false; // Worker-owned, an earlier Map beat the notification.
    };

private:
    // Called with the immediate context locked immediately after CopySubresourceRegion.
    // Only the worker owning this staging texture can map it or reuse its event.
    D3D11_MAPPED_SUBRESOURCE MapCopy(std::unique_lock<std::mutex>& lock, ID3D11Texture2D* staging,
                                     JobTimes& timing, ReadbackSlot* pipeline,
                                     std::vector<Vertex>& vertices, std::vector<UINT>& indices,
                                     std::vector<SkinVertex>& skin, Uploads& pins, bool multi)
    {
        timing.signaled = {};
        bool queued = false;
        if (pipeline && completionDevice)
        {
            auto& ready = pipeline->ready;
            // A successful early Map may precede the event. Consume a late
            // signal or retire its handle before it can wake the next copy.
            if (pipeline->pending && WaitForSingleObject(ready.get(), 0) != WAIT_OBJECT_0)
                ready.reset();
            pipeline->pending = false;
            if (!ready) ready.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
            queued = ready && SUCCEEDED(completionDevice->EnqueueSetEvent(ready.get()));
            if (!queued) ready.reset();
        }
        // EnqueueSetEvent already flushes the immediate context.
        if (!queued) context->Flush();
        timing.sent = timing.Now();
        if (pipeline) pipeline->reading.store(true);
        lock.unlock();
        if (pipeline && pipeline->laneReady) SetEvent(pipeline->laneReady);
        // Release streamed mesh buffers and decoded texture leases while the
        // copy runs. Destruction can free several MiB on the last reference.
        pins.clear();
        std::vector<SkinVertex>().swap(skin);
        std::vector<Vertex>().swap(vertices);
        std::vector<UINT>().swap(indices);

        D3D11_MAPPED_SUBRESOURCE map{};
        const auto probe = [&] {
            lock.lock();
            const auto hr = context->Map(staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map);
            lock.unlock();
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING)
            {
                ++timing.mapBusy;
                return false;
            }
            Check(hr);
            timing.mapped = timing.Now();
            return true;
        };
        if (queued)
        {
            pipeline->pending = true;
            timing.eventWait = true;
            auto& watchdog = multi ? pipeline->multiPose : pipeline->singlePose;
            DWORD timeout = watchdog.Timeout();
            timing.watchdogMs += timeout;
            ++timing.watchdogStarts;
            // Measure only the remaining wait, independently of optional logging.
            using Clock = std::chrono::steady_clock;
            const auto start = Clock::now();
            for (;;)
            {
                const auto signal = WaitForSingleObject(pipeline->ready.get(), timeout);
                if (signal == WAIT_OBJECT_0)
                {
                    pipeline->pending = false;
                    timing.signaled = timing.Now();
                    watchdog.Observe(std::chrono::duration<double, std::milli>(Clock::now() - start).count());
                    break;
                }
                if (signal != WAIT_TIMEOUT)
                {
                    timing.eventFallback = true;
                    break;
                }
                ++timing.eventProbes;
                if (probe())
                {
                    timing.mapEarly = true;
                    return map;
                }
                // Keep the event armed. Back off within this copy only, since
                // a missing notification gives no reliable completion time.
                timeout = (std::min)(timeout * 2, 16UL);
            }
        }
        // A notification can beat Map readiness by a few microseconds.
        // Without notifications, give short copies a bounded opportunity to
        // finish before paying the waitable timer's scheduling latency.
        const auto burst = queued ? 3u : 192u;
        for (unsigned retries = 0; !probe(); ++retries)
        {
            if (retries < burst)
            {
                if (retries < 32) SwitchToThread();
                else Sleep(0);
                continue;
            }
            ++timing.mapParks;
            // Relative due times use 100 ns units. Avoid changing the game's
            // timer resolution. Older Windows versions can reject this flag.
            static thread_local std::unique_ptr<void, ReadbackSlot::CloseEvent> timer(
                CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                       TIMER_MODIFY_STATE | SYNCHRONIZE));
            LARGE_INTEGER due{};
            due.QuadPart = retries - burst < 4 ? -2500 : -10000;
            if (!timer || !SetWaitableTimer(timer.get(), &due, 0, nullptr, nullptr, FALSE) ||
                WaitForSingleObject(timer.get(), 2) == WAIT_FAILED)
                Sleep(1);
        }
        return map;
    }

public:
    using Views = std::vector<std::pair<unsigned, RenderedSprite>>;
    HRESULT Status() const { return status.load(); }

    // Init publishes immutable shader handles before setting S_OK.
    bool PostReady() const { return Status() == S_OK && packCS.Get() != nullptr; }

    bool CanSkin() const
    {
        const auto state = Status();
        return state == S_FALSE || (state == S_OK && skinCS.Get() != nullptr);
    }

    void ReportTextures(std::ostream& out) const
    {
        // Never hold the submission lock during file I/O.
        std::unique_lock<std::mutex> lock(guard);
        const auto snapshot = std::make_tuple(textureBytes, textureHits, uploads, uploadedBytes, mipUploads, evicted);
        lock.unlock();
        const auto& [bytes, hits, count, transferred, generated, removals] = snapshot;
        out << " texGpuKiB=" << bytes/1024 << " texHits=" << hits
            << " texUploads=" << count << " texUploadKiB=" << transferred/1024
            << " texMipUploads=" << generated << " texEvictions=" << removals;
    }

    void ResetMeshes(size_t limit, const RenderSettings& cfg)
    {
        std::lock_guard<std::mutex> lock(guard);
        meshes.clear();
        meshBytes = 0;
        // Pending workers may still submit using the previous INI budget.
        meshLimit = limit;
        if (generateMips != cfg.mipmaps)
        {
            textureLimit = 0;
            TrimTextures(0);
            generateMips = cfg.mipmaps;
        }
        textureLimit = cfg.gpuTextureBytes;
        TrimTextures(0);
        if (context) context->IASetIndexBuffer(nullptr, DXGI_FORMAT_R32_UINT, 0);
    }

    bool Initialize()
    {
        if (Status() != S_FALSE) return Status() == S_OK;
        std::lock_guard<std::mutex> lock(guard);
        return EnsureReady();
    }

    // Only called for idle workers. Allocation is optional here. Draw will
    // retry on demand if the driver cannot reserve a readback surface now.
    bool ReserveReadback(Ptr<ID3D11Texture2D>& staging, bool packed)
    {
        std::lock_guard<std::mutex> lock(guard);
        if (Status() != S_OK) return false;
        try { EnsureStaging(staging, packed && PostReady()); }
        catch (HRESULT) { return false; }
        return true;
    }

    bool Draw(SpriteRaster& rasterizer, const RenderSettings& cfg, const PosedFrame& frame,
              unsigned start, unsigned mask, Ptr<ID3D11Texture2D>& staging, Views& result,
              ReadbackSlot* pipeline = nullptr, bool retryFull = false, bool expand = false)
    {
        if (FAILED(Status()) || !mask || cfg.lights.size() > 32) return false;
        try
        {
            const bool skinned = !frame.palette.empty();
            Scene scene{};
            const auto lightView = XMMatrixRotationY(cfg.yaw + NORTHWEST*cfg.directionStep) *
                                   XMMatrixRotationX(cfg.elevation);
            for (size_t i = 0; i < cfg.lights.size(); ++i)
            {
                const auto& light = cfg.lights[i];
                const auto direction = XMVector3TransformNormal(XMLoadFloat3(&light.towardLight), lightView);
                XMStoreFloat4(&scene.lights[i], XMVectorSetW(direction, light.strength));
            }
            const auto& body = cfg.lighting;
            const auto& gear = cfg.equipmentLighting;
            const bool shadows = !cfg.lights.empty() && (body.occlusion > 0 || gear.occlusion > 0);
            const bool ground = cfg.shadowDarkness > 0 && cfg.shadowOpacity > 0 &&
                                !cfg.lights.empty() && cfg.lights.front().towardLight.y > 0.001f;
            scene.camera = {cfg.scale, cfg.offsetX, cfg.offsetY, static_cast<float>(cfg.lights.size())};
            const float factor = ground ? cfg.scale/cfg.lights.front().towardLight.y : 0.f;
            scene.ground = {-scene.lights[0].x*factor, scene.lights[0].y*factor, float(body.mapSize), 0};
            scene.shadows[0] = {shadows ? body.occlusion : 0.f, body.softness, body.bias, 0};
            scene.shadows[1] = {shadows ? gear.occlusion : 0.f, gear.softness, gear.bias, 0};
            for (size_t i = 0; i < body.curve.size(); ++i)
                scene.curve[i] = {body.curve[i].x, body.curve[i].y, gear.curve[i].x, gear.curve[i].y};

            unsigned directions[maxCells]{}, count = 0;
            const bool multi = !frame.cells.empty();
            const bool fullRows = multi && frame.viewsPerPose == 8;
            if (multi && (!skinned || frame.anchors.size() > 8)) return false;
            if (fullRows && (mask != 255 || expand || cfg.spriteResolution != 128)) return false;
            for (unsigned i = 0; i < (multi ? frame.anchors.size()*frame.viewsPerPose : 8); ++i)
            {
                unsigned d = multi && !fullRows ? start : (start+i)%8;
                if (!(mask & (1u<<d))) continue;
                directions[count] = multi ? i : d;
                // Further complete poses reuse the first eight projections.
                if (count >= 8) { ++count; continue; }
                const auto rotation = XMMatrixRotationY(cfg.yaw+d*cfg.directionStep)*XMMatrixRotationX(cfg.elevation);
                XMStoreFloat4x4(&scene.view[count], rotation);
                if (shadows)
                {
                    const auto sun = XMVector3TransformNormal(XMLoadFloat4(&scene.lights[0]), XMMatrixTranspose(rotation));
                    if (skinned)
                    {
                        const auto up = std::abs(XMVectorGetY(sun)) > 0.95f ? XMVectorSet(1,0,0,0) : XMVectorSet(0,1,0,0);
                        XMStoreFloat4x4(&scene.sun[count], XMMatrixLookToLH(XMVectorZero(), sun, up));
                    }
                    else if (!FitSun(scene.sun[count], frame, sun, body.mapSize))
                        return false;
                }
                ++count;
            }
            scene.ground.w = float(count);
            UINT side = expand ? imageSize : cfg.spriteResolution;
            // Leave room for complete pixelation blocks around the silhouette.
            const float radius = side*0.5f - std::ceil(cfg.pixelSize);
            if (side < imageSize && !skinned)
            {
                // CPU-skinned and rigid-only frames already have final positions.
                for (unsigned d = 0; d < count && side < imageSize; ++d)
                {
                    const auto& m = scene.view[d];
                    for (const auto* part : frame.parts)
                    {
                        for (const auto& p : part->positions)
                        {
                            const float x = (p.x*m._11+p.y*m._21+p.z*m._31)*cfg.scale+cfg.offsetX;
                            const float y = -(p.x*m._12+p.y*m._22+p.z*m._32)*cfg.scale+cfg.offsetY;
                            if (std::abs(x) >= radius || std::abs(y) >= radius ||
                                std::abs(x+scene.ground.x*p.y) >= side*0.5f ||
                                std::abs(y+scene.ground.y*p.y) >= side*0.5f)
                            {
                                side = imageSize;
                                break;
                            }
                        }
                        if (side == imageSize) break;
                    }
                }
            }
            size_t nv = 0, ni = 0;
            for (const auto* posedPart : frame.parts)
            {
                const auto& part = *posedPart;
                nv += part.positions.size();
                ni += part.indices.size();
            }
            if (!nv || !ni || nv > 1000000 || ni > 3000000) return false;
            if (skinned) scene.shadows[0].w = static_cast<float>(nv);
            std::vector<Vertex> vertices;
            std::vector<SkinVertex> skin;
            std::vector<UINT> indices;
            Resident resident;
            auto& timing = rasterizer.times;
            const auto stream = [&]() {
                if (skinned) skin.resize(nv);
                else vertices.resize(nv);
                indices.reserve(ni);
                size_t vertex = 0, partIndex = 0;
                for (const auto* part : frame.parts)
                {
                    PackVertices(*part, skinned ? nullptr : vertices.data()+vertex,
                                 skinned ? skin.data()+vertex : nullptr, skinned ? frame.offsets[partIndex++] : 0);
                    vertex += part->positions.size();
                    for (auto index : part->indices) indices.push_back(static_cast<UINT>(index));
                }
                timing.meshUploads += frame.parts.size();
                timing.meshBytes += nv*(skinned ? sizeof(SkinVertex) : sizeof(Vertex)) + ni*sizeof(UINT);
            };
            // Posed vertices are distinct, but repeated poses usually reference
            // the same immutable mesh buffers. Charge each upload ID only once.
            size_t meshBytesNeeded = nv*sizeof(SkinVertex) + ni*sizeof(UINT);
            if (multi && meshBytesNeeded > cfg.gpuMeshBytes)
            {
                std::set<uint64_t> seen;
                meshBytesNeeded = 0;
                for (const auto* part : frame.parts)
                    if (seen.insert(part->uploadId).second)
                        meshBytesNeeded += part->positions.size()*sizeof(SkinVertex) + part->indices.size()*sizeof(UINT);
            }
            const bool cache = skinned && meshBytesNeeded <= cfg.gpuMeshBytes;
            if (multi && !cache) return false;
            if (!cache) stream();

            // Serialize only immediate-context access. Each worker owns a
            // staging surface, so another batch can run during CPU processing.
            std::optional<PostSettings> post;
            if (cfg.gpuPost && !retryFull)
                post = MakePostSettings(cfg, rasterizer, ground);
            timing.locking = timing.Now();
            std::unique_lock<std::mutex> lock(guard);
            timing.locked = timing.Now();
            if (!EnsureReady()) return false;
            if (skinned && !skinCS) return false;
            Uploads pins;
            if (!PrepareTextures(frame, lock, pins)) return false;
            if (cache && (meshBytesNeeded > meshLimit ||
                          !ResolveMeshes(frame, (std::min)(cfg.gpuMeshBytes, meshLimit), resident, timing)))
            {
                if (multi) return false;
                resident.clear();
                stream();
            }
            if (!PostReady()) post.reset();
            if (fullRows && !smallTarget) return false;
            if (!smallTarget) side = imageSize;
            scene.canvas = {float(side), radius, multi ? 1.f : 0.f, float(frame.viewsPerPose)};
            if (post) post->levels.w = float(side);
            timing.compact = side < imageSize;
            timing.expanded = side > cfg.spriteResolution;
            timing.packed = post.has_value();
            const bool checkOverflow = timing.compact && skinned;
            const UINT rows = post ? packetRows : (ground ? 2*side : side);
            timing.transferBytes += (count*(post ? imageSize : side)*rows + UINT(checkOverflow))*sizeof(UINT);
            Submit(scene, cfg, frame, resident, vertices, skin, indices, shadows, ground, staging, post ? &*post : nullptr, pins);
            const auto map = MapCopy(lock, staging.Get(), timing, pipeline, vertices, indices, skin, pins, multi);
            const bool clipped = checkOverflow && *reinterpret_cast<const UINT*>(
                static_cast<const BYTE*>(map.pData) + rows*map.RowPitch) != 0;
            try
            {
                for (unsigned i = 0; !clipped && i < count; ++i)
                {
                    const auto& anchor = multi ? frame.anchors[i/frame.viewsPerPose] : frame.flash;
                    if (post)
                    {
                        RenderedSprite sprite;
                        if (!Unpack(map, i, sprite)) break;
                        sprite.flash = anchor;
                        result.emplace_back(directions[i], std::move(sprite));
                        continue;
                    }
                    ReadCell(rasterizer, map, i, ground, side);
                    if (rasterizer.image.left >= rasterizer.image.right)
                        break;
                    result.emplace_back(directions[i], rasterizer.Finish(cfg, anchor));
                }
            }
            catch (...)
            {
                lock.lock();
                context->Unmap(staging.Get(), 0);
                throw;
            }
            lock.lock();
            context->Unmap(staging.Get(), 0);
            if (result.size() == count) return true;
            if (clipped || post)
            {
                // Discard the whole batch before retrying. Canvas expansion
                // and packet overflow are independent, each can happen once.
                result.clear();
                if (!clipped) timing.oversized = true;
                if (pipeline) pipeline->reading.store(false);
                lock.unlock();
                return Draw(rasterizer, cfg, frame, start, mask, staging, result, pipeline, retryFull || !clipped, expand || clipped);
            }
        }
        catch (HRESULT error) { status.store(error); }
        catch (const std::exception&) { status.store(E_FAIL); }
        if (pipeline) pipeline->reading.store(false); // CPU fallback needs a preparation lane again.
        result.clear();
        return false;
    }
};
