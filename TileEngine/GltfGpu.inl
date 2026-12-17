// Included inside GltfSoldier.cpp's private namespace. The device never owns
// a window or swap chain. The mutex protects the shared immediate context.
class GltfGpu
{
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Scene
    {
        XMFLOAT4X4 view[8], sun[8];
        XMFLOAT4 lights[32], camera, ground, shadows[2], curve[1025];
    };
    struct Part
    {
        UINT pass, flags, tint, slot;
        float cutoff;
        UINT wrapX, wrapY, spare;
    };
    struct Vertex { XMFLOAT3 pos, normal; XMFLOAT4 color; XMFLOAT2 uv; };
    static_assert(sizeof(Vertex) == 48 && sizeof(Part) == 32 && sizeof(Scene) == 18000);

    // Keep graphics imports optional even on systems without the shader compiler.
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
    std::mutex guard;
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
    std::unordered_map<const Texture*, Ptr<ID3D11ShaderResourceView>> textures;
    size_t textureBytes = 0;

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

    void EnsureStaging(Ptr<ID3D11Texture2D>& staging)
    {
        if (!staging)
        {
            D3D11_TEXTURE2D_DESC desc{};
            output->GetDesc(&desc);
            desc.BindFlags = 0;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            Check(device->CreateTexture2D(&desc, nullptr, &staging));
        }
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
        Library compiler(L"d3dcompiler_47.dll");
        const auto compile = compiler.Get<decltype(&D3DCompile)>("D3DCompile");
        static constexpr char shader[] =
#include "GltfSpriteShader.inl"
        ;
        const auto build = [&](const char* entry, const char* profile) {
            Ptr<ID3DBlob> code, errors;
            const auto hr = compile(shader, sizeof(shader)-1, "GltfSprite", nullptr, nullptr, entry,
                                    profile, D3DCOMPILE_ENABLE_STRICTNESS, 0, &code, &errors);
            if (errors) OutputDebugStringA(static_cast<const char*>(errors->GetBufferPointer()));
            Check(hr);
            return code;
        };
        auto code = build("VS", "vs_5_0");
        Check(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &vs));
        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,24,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,40,D3D11_INPUT_PER_VERTEX_DATA,0}
        };
        Check(device->CreateInputLayout(elements, 4, code->GetBufferPointer(), code->GetBufferSize(), &layout));
        code = build("PS", "ps_5_0");
        Check(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &ps));
        code = build("DepthPS", "ps_5_0");
        Check(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, &depthPS));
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
        desc.BindFlags = D3D11_BIND_RENDER_TARGET;
        Check(device->CreateTexture2D(&desc, nullptr, &output));
        Check(device->CreateRenderTargetView(output.Get(), nullptr, &target));
        Ptr<ID3D11Texture2D> z;
        // The depth surface must match the full two-row color atlas, even
        // though only the upper row is depth tested.
        desc.Format = DXGI_FORMAT_D32_FLOAT;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        Check(device->CreateTexture2D(&desc, nullptr, &z));
        Check(device->CreateDepthStencilView(z.Get(), nullptr, &depth));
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

    ID3D11ShaderResourceView* Material(const Texture* tex)
    {
        if (!tex) return nullptr;
        const auto it = textures.find(tex);
        if (it != textures.end()) return it->second.Get();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = tex->width;
        desc.Height = tex->height;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.Usage = D3D11_USAGE_IMMUTABLE;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{tex->pixels.data(), tex->width*4, 0};
        Ptr<ID3D11Texture2D> image;
        Ptr<ID3D11ShaderResourceView> srv;
        Check(device->CreateTexture2D(&desc, &data, &image));
        Check(device->CreateShaderResourceView(image.Get(), nullptr, &srv));
        const size_t bytes = tex->pixels.size()*4;
        if (textureBytes + bytes > 128u*1024*1024)
        {
            textures.clear();
            textureBytes = 0;
        }
        textureBytes += bytes;
        return textures.emplace(tex, std::move(srv)).first->second.Get();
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

    void Submit(const Scene& scene, const RenderSettings& cfg, const PosedFrame& frame,
                const std::vector<Vertex>& vertices, const std::vector<UINT>& indices,
                bool shadows, bool ground, Ptr<ID3D11Texture2D>& staging)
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
        Upload(vb.Get(), vertices.data(), vertexBytes);
        Upload(ib.Get(), indices.data(), indexBytes);
        Upload(sceneBuffer.Get(), &scene, sizeof(scene));
        const UINT stride = sizeof(Vertex), offset = 0;
        context->IASetVertexBuffers(0, 1, vb.GetAddressOf(), &stride, &offset);
        context->IASetIndexBuffer(ib.Get(), DXGI_FORMAT_R32_UINT, 0);
        const float clear[4]{};
        context->ClearRenderTargetView(target.Get(), clear);
        context->ClearDepthStencilView(depth.Get(), D3D11_CLEAR_DEPTH, 0, 0);
        const UINT count = static_cast<UINT>(scene.ground.w);
        ID3D11ShaderResourceView* none = nullptr;
        context->PSSetShaderResources(1, 1, &none);
        for (UINT pass = 0; pass < 3; ++pass)
        {
            if ((!pass && !shadows) || (pass == 1 && !ground)) continue;
            const float size = pass ? imageSize : scene.ground.z;
            D3D11_VIEWPORT viewport{0, pass == 1 ? float(imageSize) : 0.f, size*count, size, 0, 1};
            context->RSSetViewports(1, &viewport);
            if (!pass)
            {
                context->ClearDepthStencilView(sunDepth.Get(), D3D11_CLEAR_DEPTH, 0, 0);
                context->OMSetRenderTargets(0, nullptr, sunDepth.Get());
                context->PSSetShader(depthPS.Get(), nullptr, 0);
            }
            else
            {
                context->OMSetRenderTargets(1, target.GetAddressOf(), pass == 2 ? depth.Get() : nullptr);
                context->PSSetShader(ps.Get(), nullptr, 0);
                if (shadows) context->PSSetShaderResources(1, 1, sunView.GetAddressOf());
            }
            UINT start = 0;
            INT base = 0;
            for (const auto* posedPart : frame.parts)
            {
                const auto& part = *posedPart;
                const UINT flags = (part.texture ? 1u : 0u) | (!part.normals.empty() ? 2u : 0u) |
                    (part.equipment && cfg.separateEquipment ? 4u : 0u) |
                    (!part.colors.empty() ? 8u : 0u);
                Part params{pass, flags, part.color, part.slot, part.alphaCutoff,
                    part.sampler ? Wrap(part.sampler->wrap_s) : 0u,
                    part.sampler ? Wrap(part.sampler->wrap_t) : 0u, 0};
                Upload(partBuffer.Get(), &params, sizeof(params));
                auto* texture = Material(part.texture);
                context->PSSetShaderResources(0, 1, &texture);
                context->DrawIndexedInstanced(static_cast<UINT>(part.indices.size()), count, start, base, 0);
                start += static_cast<UINT>(part.indices.size());
                base += static_cast<INT>(part.positions.size());
            }
        }
        context->OMSetRenderTargets(0, nullptr, nullptr);
        EnsureStaging(staging);
        const D3D11_BOX box{0,0,0,count*imageSize,ground ? 2u*imageSize : UINT(imageSize),1};
        context->CopySubresourceRegion(staging.Get(),0,0,0,0,output.Get(),0,&box);
    }

    static void ReadCell(SpriteRaster& raster, const D3D11_MAPPED_SUBRESOURCE& map,
                         UINT cell, bool ground)
    {
        raster.Clear();
        auto& image = raster.image;
        auto& shadow = raster.shadow;
        for (int y = 0; y < imageSize; ++y)
        {
            const auto* row = reinterpret_cast<const UINT*>(static_cast<const BYTE*>(map.pData) + y*map.RowPitch)
                              + cell*imageSize;
            const auto* mask = row + imageSize*(map.RowPitch/sizeof(UINT));
            for (int x = 0; x < imageSize; ++x)
            {
                const int index = y*imageSize+x;
                if (ground && mask[x])
                {
                    shadow.pixels[index] = 1;
                    if (x < shadow.left) shadow.left = x;
                    if (x >= shadow.right) shadow.right = x+1;
                    if (y < shadow.top) shadow.top = y;
                    shadow.bottom = y+1;
                }
                const UINT value = row[x];
                if (!value) continue;
                UINT color;
                if (value & 0x20000000u)
                    color = (value & 0xfffffu) | (((value >> 20) & 511u) << 22);
                else if (value & 0x08000000u)
                    color = value & 65535;
                else
                    color = Get16BPPColor(FROMRGB(value & 255, (value >> 8) & 255, (value >> 16) & 255));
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
        struct CloseEvent { void operator()(HANDLE event) const { CloseHandle(event); } };
        std::unique_ptr<void, CloseEvent> ready;
    };

private:
    // Called with the immediate context locked immediately after CopySubresourceRegion.
    // Only the worker owning this staging texture can map it or reuse its event.
    D3D11_MAPPED_SUBRESOURCE MapCopy(std::unique_lock<std::mutex>& lock, ID3D11Texture2D* staging,
                                     JobTimes& timing, ReadbackSlot* pipeline,
                                     std::vector<Vertex>& vertices, std::vector<UINT>& indices)
    {
        if (pipeline && completionDevice)
        {
            auto& ready = pipeline->ready;
            if (!ready) ready.reset(CreateEventW(nullptr, FALSE, FALSE, nullptr));
            if (ready && FAILED(completionDevice->EnqueueSetEvent(ready.get())))
                ready.reset();
        }
        context->Flush();
        timing.sent = timing.Now();
        if (pipeline) pipeline->reading.store(true);
        lock.unlock();
        std::vector<Vertex>().swap(vertices);
        std::vector<UINT>().swap(indices);
        if (pipeline && pipeline->ready)
        {
            timing.eventWait = true;
            // Do not reuse a delayed signal for the next copy. Map remains
            // authoritative even if notification is missing or unsupported.
            if (WaitForSingleObject(pipeline->ready.get(), 4) != WAIT_OBJECT_0)
            {
                timing.eventFallback = true;
                pipeline->ready.reset();
            }
        }
        D3D11_MAPPED_SUBRESOURCE map{};
        for (;;)
        {
            lock.lock();
            const auto hr = context->Map(staging, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &map);
            lock.unlock();
            if (hr != DXGI_ERROR_WAS_STILL_DRAWING) { Check(hr); break; }
            SwitchToThread();
        }
        timing.mapped = timing.Now();
        return map;
    }

public:
    using Views = std::vector<std::pair<unsigned, RenderedSprite>>;
    HRESULT Status() const { return status.load(); }

    bool Initialize()
    {
        if (Status() != S_FALSE) return Status() == S_OK;
        std::lock_guard<std::mutex> lock(guard);
        return EnsureReady();
    }

    // Only called for idle workers. Allocation is optional here. Draw will
    // retry on demand if the driver cannot reserve a readback surface now.
    bool ReserveReadback(Ptr<ID3D11Texture2D>& staging)
    {
        if (staging) return true;
        std::lock_guard<std::mutex> lock(guard);
        if (Status() != S_OK) return false;
        try { EnsureStaging(staging); }
        catch (HRESULT) { return false; }
        return true;
    }

    bool Draw(SpriteRaster& rasterizer, const RenderSettings& cfg, const PosedFrame& frame,
              unsigned start, unsigned mask, Ptr<ID3D11Texture2D>& staging, Views& result,
              ReadbackSlot* pipeline = nullptr)
    {
        if (FAILED(Status()) || !mask || cfg.lights.size() > 32) return false;
        try
        {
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

            unsigned directions[8]{}, count = 0;
            for (unsigned i = 0; i < 8; ++i)
            {
                unsigned d = (start+i)%8;
                if (!(mask & (1u<<d))) continue;
                directions[count] = d;
                const auto rotation = XMMatrixRotationY(cfg.yaw+d*cfg.directionStep)*XMMatrixRotationX(cfg.elevation);
                XMStoreFloat4x4(&scene.view[count], rotation);
                if (shadows && !FitSun(scene.sun[count], frame,
                        XMVector3TransformNormal(XMLoadFloat4(&scene.lights[0]), XMMatrixTranspose(rotation)),
                        body.mapSize))
                    return false;
                ++count;
            }
            scene.ground.w = float(count);
            size_t nv = 0, ni = 0;
            for (const auto* posedPart : frame.parts)
            {
                const auto& part = *posedPart;
                nv += part.positions.size();
                ni += part.indices.size();
            }
            if (!nv || !ni || nv > 1000000 || ni > 3000000) return false;
            std::vector<Vertex> vertices(nv);
            std::vector<UINT> indices(ni);
            auto* v = vertices.data();
            auto* index = indices.data();
            for (const auto* posedPart : frame.parts)
            {
                const auto& part = *posedPart;
                const auto* pos = part.positions.data();
                const auto* normals = part.normals.empty() ? nullptr : part.normals.data();
                const auto* colors = part.colors.empty() ? nullptr : part.colors.data();
                const auto* uv = part.uvs.data();
                const auto* alpha = part.alphas.data();
                for (size_t i = 0; i < part.positions.size(); ++i, ++v)
                {
                    v->pos = pos[i];
                    v->normal = normals ? normals[i] : XMFLOAT3(0,0,0);
                    v->color = colors ? XMFLOAT4(colors[i][0],colors[i][1],colors[i][2],part.texture ? alpha[i] : 1.f)
                                      : XMFLOAT4(1,1,1,1);
                    v->uv = part.texture ? uv[i] : XMFLOAT2(0,0);
                }
                const auto* src = part.indices.data();
                for (size_t i = 0; i < part.indices.size(); ++i)
                    *index++ = static_cast<UINT>(src[i]);
            }

            // Serialize only immediate-context access. Each worker owns a
            // staging surface, so another batch can run during CPU processing.
            auto& timing = rasterizer.times;
            timing.locking = timing.Now();
            std::unique_lock<std::mutex> lock(guard);
            timing.locked = timing.Now();
            if (!EnsureReady()) return false;
            Submit(scene, cfg, frame, vertices, indices, shadows, ground, staging);
            const auto map = MapCopy(lock, staging.Get(), timing, pipeline, vertices, indices);
            try
            {
                for (unsigned i = 0; i < count; ++i)
                {
                    ReadCell(rasterizer, map, i, ground);
                    if (rasterizer.image.left >= rasterizer.image.right)
                        break;
                    result.emplace_back(directions[i], rasterizer.Finish(cfg, frame.flash));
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
        }
        catch (HRESULT error) { status.store(error); }
        catch (const std::exception&) { status.store(E_FAIL); }
        if (pipeline) pipeline->reading.store(false); // CPU fallback needs a preparation lane again.
        result.clear();
        return false;
    }
};
