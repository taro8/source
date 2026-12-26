// CMake regenerates all six FXC headers when this file changes. Up to 64 horizontal cells, one per requested view.
// The second row of the color target stores independent ground coverage.
cbuffer Scene : register(b0) {
    row_major float4x4 view[8];
    row_major float4x4 sun[8];
    float4 lights[32];
    float4 camera; // scale, offset x/y, light count
    float4 ground; // displacement x/y, shadow resolution, instance count
    float4 shadowSettings[2]; // occlusion, softness, bias
    float4 curve[1025]; // body xy, equipment zw
    float4 canvas; // physical cell size, safe radius for the body, per-pose viewport flag, views per pose
};
cbuffer Part : register(b1) {
    uint passId, flags, tint, slot;
    float cutoff;
    uint wrapX, wrapY, firstCell;
};
SamplerState materialSampler : register(s0);
Texture2D<float4> diffuse : register(t0);
Texture2D<float> depths : register(t1);

// Compute once per vertex for the entire batch. The output uses the same
// 48-byte input layout as the CPU path, including rigid parts and UVs.
Buffer<uint4> bindVertices : register(t3);
Buffer<float4> boneRows : register(t4);
RWByteAddressBuffer posed : register(u0);
RWBuffer<uint> extrema : register(u1);
Buffer<uint> fitted : register(t2);

// Map signed floats to unsigned keys so InterlockedMin works across zero.
uint ordered(float v) {
    uint bits = asuint(v);
    return bits ^ ((bits & 0x80000000u) ? 0xffffffffu : 0x80000000u);
}
float unpackBound(uint bits) {
    return asfloat(bits ^ ((bits & 0x80000000u) ? 0x80000000u : 0xffffffffu));
}
#ifdef SKIN_COMPUTE
cbuffer MeshRange : register(b3) { uint vertexCount, paletteBase, outputBase, poseCell; };
RWTexture2D<uint> overflowFlag : register(u4);
groupshared uint groupBounds[40];
[numthreads(64,1,1)]
void SkinCS(uint id : SV_DispatchThreadID, uint lane : SV_GroupIndex) {
    bool shadows = shadowSettings[0].x > 0 || shadowSettings[1].x > 0;
    // A regular pose contributes to every facing. A batched prediction
    // contributes only to its own cell, including the sun depth limits.
    uint beginCell = poseCell == 0xffffffffu ? 0 : poseCell*(uint)canvas.w;
    uint views = poseCell == 0xffffffffu ? (uint)ground.w : (uint)canvas.w;
    uint fields = shadows ? views * 5 : 0;
    if (lane < fields) groupBounds[lane] = 0xffffffffu;
    GroupMemoryBarrierWithGroupSync();
    if (id < vertexCount) {
        uint at = id * 5;
        float4 a = asfloat(bindVertices[at]);
        float4 b = asfloat(bindVertices[at+1]);
        float3 p = a.xyz, n = float3(a.w,b.xy);
        float4 weights = asfloat(bindVertices[at+4]);
        if (any(weights != 0)) {
            uint4 joints = bindVertices[at+3];
            float3 pos = 0, normal = 0;
            [unroll] for (uint j=0;j<4;++j) {
                if (weights[j] != 0) {
                    uint i = (joints[j]+paletteBase)*8;
                    pos += weights[j]*(p.x*boneRows[i].xyz + p.y*boneRows[i+1].xyz +
                                       p.z*boneRows[i+2].xyz + boneRows[i+3].xyz);
                    normal += weights[j]*(n.x*boneRows[i+4].xyz + n.y*boneRows[i+5].xyz +
                                          n.z*boneRows[i+6].xyz);
                }
            }
            p = pos;
            n = normal;
        }
        posed.Store4((id+outputBase)*48,asuint(float4(p,n.x)));
        posed.Store4((id+outputBase)*48+16,asuint(float4(n.yz,b.zw)));
        posed.Store4((id+outputBase)*48+32,bindVertices[at+2]);
        // Test actual posed positions, including isolated meshes entirely
        // outside the cell. Ground displacement is zero when shadows are off.
        if (canvas.x < 256) {
            for (uint d=beginCell;d<beginCell+views;++d) {
                float2 xy=mul(float4(p,1),view[d & 7]).xy*float2(camera.x,-camera.x)+camera.yz;
                if (any(abs(xy)>=canvas.y) || any(abs(xy+ground.xy*p.y)>=canvas.x*0.5)) {
                    InterlockedOr(overflowFlag[uint2(0,0)],1u);
                    break;
                }
            }
        }
        for (uint cell=0;cell<fields/5;++cell) {
            float3 q = mul(float4(p,1),sun[(beginCell+cell) & 7]).xyz;
            uint k = cell*5;
            InterlockedMin(groupBounds[k],ordered(q.x));
            InterlockedMin(groupBounds[k+1],ordered(q.y));
            InterlockedMin(groupBounds[k+2],ordered(q.z));
            InterlockedMin(groupBounds[k+3],ordered(-q.x));
            InterlockedMin(groupBounds[k+4],ordered(-q.y));
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (lane < fields) InterlockedMin(extrema[beginCell*5+lane],groupBounds[lane]);
}

#endif

struct Input {
    float3 pos : POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR;
    float2 uv : TEXCOORD;
};
struct Output {
    float4 pos : SV_Position;
    float2 edges : SV_ClipDistance;
    float4 color : COLOR;
    float2 uv : TEXCOORD0;
    float3 projected : TEXCOORD1;
    float2 light : TEXCOORD2;
    nointerpolation uint cell : TEXCOORD3;
};

Output VS(Input v, uint cell : SV_InstanceID) {
    Output o = (Output)0;
    uint localCell = cell;
    cell += firstCell*(uint)canvas.w;
    o.cell = cell;
    o.uv = v.uv;
    o.color = v.color;
    o.projected = mul(float4(v.pos,1), sun[cell & 7]).xyz;
    if (shadowSettings[0].w > 0 && (shadowSettings[0].x > 0 || shadowSettings[1].x > 0)) {
        uint k = cell*5;
        float3 lo = float3(unpackBound(fitted[k]),unpackBound(fitted[k+1]),unpackBound(fitted[k+2]));
        float2 span = -float2(unpackBound(fitted[k+3]),unpackBound(fitted[k+4])) - lo.xy;
        float scale = (ground.z-4)/max(1e-6,max(span.x,span.y));
        o.projected = (o.projected-lo)*float3(scale,scale,scale/4096) + float3(2,2,0.01);
    }
    float3 p = mul(float4(v.pos,1), view[cell & 7]).xyz;
    float2 xy = p.xy * float2(camera.x,-camera.x) + 128 + camera.yz;
    float z = 0.5 + p.z / 128;
    float size = canvas.x;
    if (passId == 0) {
        size = ground.z;
        // Snap before the viewport offset, including the later poses'
        // sun atlas, so both halves rasterize on the same subpixel grid.
        xy = round(o.projected.xy * 256.0) / 256.0;
        z = o.projected.z;
    } else if (passId == 1) {
        xy += ground.xy * v.pos.y;
        z = 0.5;
    } else if ((flags & 2) && dot(v.normal,v.normal) > 1e-8) {
        float3 n = normalize(mul(float4(v.normal,0), view[cell & 7]).xyz);
        for (uint i=0; i<(uint)camera.w; ++i) {
            float value = max(0,dot(n,lights[i].xyz)) * lights[i].w;
            if (i == 0) o.light.x = value;
            else o.light.y += value;
        }
    }
    // Snap in logical sprite space before viewport scaling so changing
    // cell size or position cannot move a vertex across a subpixel tie.
    if (passId != 0)
        xy = round(xy * 256.0) / 256.0 - (256 - canvas.x) * 0.5;
    o.edges = float2(xy.x,size-xy.x);
    o.pos = float4((localCell + xy.x/size)*2/(canvas.z > 0 ? canvas.w : ground.w)-1, 1-2*xy.y/size,z,1);
    return o;
}

float wrapCoord(float x, uint mode) {
    return mode == 1 ? saturate(x) : mode == 2 ? 1-abs(frac(x*0.5)*2-1) : frac(x);
}
float4 sampleColor(Output v) {
    // Hardware derivatives use the original UVs, before repeat/mirror seams.
    // Keep exact palette lookups and original alpha-test coverage in all passes.
    float4 color = 0;
    if ((flags & 16) || cutoff > 0) {
        uint w,h;
        diffuse.GetDimensions(w,h);
        float2 uv = float2(wrapCoord(v.uv.x,wrapX),wrapCoord(v.uv.y,wrapY));
        uint2 size = uint2(w,h);
        color = diffuse.Load(int3(min((uint2)(uv*size),size-1),0));
        clip(color.a*v.color.a-cutoff);
    }
    if (!(flags & 16)) color = diffuse.Sample(materialSampler,v.uv);
    return color;
}
void DepthPS(Output v) {
    if (cutoff > 0) sampleColor(v);
}
float blocked(Output v, float4 settings) {
    int2 p = (int2)v.projected.xy;
    int size = (int)ground.z;
    if (any(p < 1) || any(p >= size-1)) return 0;
    p.x += v.cell*size;
    float z = v.projected.z + settings.z / 4096;
    float hard = depths.Load(int3(p,0)) > z ? 1 : 0;
    if (settings.y == 0) return hard;
    float sum = 0;
    [unroll] for (int j=-1;j<=1;j++)
        [unroll] for (int i=-1;i<=1;i++)
            sum += depths.Load(int3(p+int2(i,j),0)) > z ? 1 : 0;
    return lerp(hard,sum/9,settings.y);
}
uint PS(Output v) : SV_Target {
    if (passId == 1) {
        if (cutoff > 0) sampleColor(v);
        return 1;
    }
    bool gear = (flags & 4) != 0;
    uint tag = 0x80000000u | (gear ? 0x40000000u : 0);
    float2 light = 1;
    if (flags & 2) {
        float4 settings = shadowSettings[gear ? 1 : 0];
        float direct = v.light.x;
        if (direct > 0 && settings.x > 0)
            direct *= 1-settings.x*blocked(v, settings);
        float4 ramp = curve[(uint)(saturate(1-1/(1+direct+v.light.y))*1024+0.5)];
        light = gear ? ramp.zw : ramp.xy;
    }
    // RGB occupies bits 0..23. Palette words use 20..28 for lighting,
    // leaving bit 16 free between tint and palette index.
    if (flags & 32) tag |= slot ? 0x10000u : 0x10000000u;
    if (slot && cutoff > 0) sampleColor(v);
    if (slot)
        return tag | 0x20000000u | tint | (slot<<17) | ((uint)min(511,light.y*64+0.5)<<20);
    if (!(flags & 8)) return tag | 0x08000000u | tint;
    float3 rgb = v.color.rgb * light.y;
    if (flags & 1) {
        float3 t = sampleColor(v).rgb;
        float3 lin = lerp(t/12.92,pow(abs((t+0.055)/1.055),2.4),step(0.04045,t));
        lin *= v.color.rgb*light.x;
        rgb = lerp(12.92*lin,1.055*pow(max(0,lin),1/2.4)-0.055,step(0.0031308,lin));
    }
    uint3 c = (uint3)(saturate(rgb)*255);
    return tag | c.x | (c.y<<8) | (c.z<<16);
}

#ifdef POST_COMPUTE
// One cell per facing. Each 256x16 output block starts with two inclusive
// rectangles (body, ground), then body words and four mask bytes per word.
cbuffer Post : register(b2) {
    uint4 masks;
    int4 shifts;
    uint4 style; // whole edge, fringe, body grade, gear grade
    float4 levels; // body and gear saturation, ground present, physical cell size
    uint4 lookup[256]; // pixel grid, packed edge ramps, two channel curves
};
Texture2D<uint> sheet : register(t5);
RWBuffer<uint> bounds : register(u2);
RWTexture2D<uint> packet : register(u3);
groupshared uint tileBox[12];

uint sampleBody(uint cell, int2 p, bool grid) {
    if (any(p<0) || any(p>=256)) return 0;
    if (grid) p = int2(lookup[p.x].x,lookup[p.y].x);
    int side=int(levels.w);
    p-=(256-side)>>1;
    if (any(p<0) || any(p>=side)) return 0;
    return sheet[int2(cell*side,0)+p];
}
void includePoint(uint k, uint2 p) {
    InterlockedMin(tileBox[k],p.x);
    InterlockedMin(tileBox[k+1],p.y);
    InterlockedMin(tileBox[k+2],255-p.x);
    InterlockedMin(tileBox[k+3],255-p.y);
}
[numthreads(16,16,1)]
void BoundsCS(uint3 id : SV_DispatchThreadID, uint lane : SV_GroupIndex) {
    if (lane<12) tileBox[lane]=256;
    GroupMemoryBarrierWithGroupSync();
    // Keep crops, fractional grid samples and the tactical origin in the
    // original 256-wide space even when the physical sheet is smaller.
    uint side=uint(levels.w);
    uint cell=id.x/side;
    uint2 p=uint2(id.x%side,id.y)+(256-side)/2;
    if (sheet[id.xy]) includePoint(0,p);
    if (sampleBody(cell,p,true)) includePoint(4,p);
    if (levels.z && sheet[id.xy+uint2(0,side)]) includePoint(8,p);
    GroupMemoryBarrierWithGroupSync();
    if (lane<12 && tileBox[lane]<256) InterlockedMin(bounds[cell*12+lane],tileBox[lane]);
}
uint4 rectangle(uint k) {
    if (bounds[k]>=256) return 0;
    return uint4(bounds[k],bounds[k+1],256-bounds[k+2],256-bounds[k+3]);
}
uint packRGB(uint3 rgb) {
    uint3 bits=((rgb<<max(shifts.xyz,0))>>max(-shifts.xyz,0)) & masks.xyz;
    uint c=bits.x|bits.y|bits.z;
    return c ? (c|masks.w) : (any(rgb) ? asuint(shifts.w) : 0);
}
uint3 unpackRGB(uint c) {
    uint3 bits=c & masks.xyz;
    return ((bits>>max(shifts.xyz,0))<<max(-shifts.xyz,0)) & 255;
}
// Manhattan distance to transparency, including the cell boundary.
bool outlined(uint raw) {
    return raw != 0 && !(raw & ((raw & 0x20000000u) ? 0x10000u : 0x10000000u));
}
uint edgeType(uint cell, int2 p, bool grid) {
    uint radius=style.x+style.y;
    if (!radius) return 0;
    uint border=min(min(p.x+1,p.y+1),min(256-p.x,256-p.y));
    if (border<=style.x) return 1;
    [loop] for (int d=1;d<=int(radius);++d) {
        [loop] for (int x=-d;x<d;++x) {
            int y=d-abs(x);
            if (!outlined(sampleBody(cell,p+int2(x,y),grid)) || !outlined(sampleBody(cell,p-int2(x,y),grid)))
                return d<=int(style.x) ? 1 : 2;
        }
    }
    return 0;
}
uint finishPixel(uint cell, uint2 p, bool grid) {
    uint raw=sampleBody(cell,p,grid);
    if (!raw) return 0x10000u;
    uint edge=outlined(raw) ? edgeType(cell,p,grid) : 0;
    if (raw & 0x20000000u)
        return (raw & 0xeffffu) | (((raw>>20)&511u)<<22) | (edge<<20);
    uint c=(raw&0x08000000u) ? raw&65535 : packRGB(uint3(raw,raw>>8,raw>>16)&255);
    uint gear=(raw>>30)&1;
    if (style[2+gear]) {
        uint3 rgb=unpackRGB(c);
        precise float3 v=asfloat(uint3(lookup[rgb.x][2+gear],lookup[rgb.y][2+gear],lookup[rgb.z][2+gear]));
        precise float gray=v.x*0.2126+v.y*0.7152+v.z*0.0722;
        precise float3 graded=gray+levels[gear]*(v-gray);
        c=packRGB((uint3)(255*saturate(graded)));
    }
    if (edge) {
        uint3 rgb=unpackRGB(c);
        uint3 ramps=uint3(lookup[rgb.x].y,lookup[rgb.y].y,lookup[rgb.z].y);
        c=packRGB((ramps>>((edge-1)*8))&255);
    }
    return c;
}
uint2 addressOf(uint cell,uint word) { return uint2(cell*256+(word&255),word>>8); }
[numthreads(256,1,1)]
void PackCS(uint3 id : SV_DispatchThreadID) {
    uint cell=id.y, word=id.x, k=cell*12;
    bool grid=bounds[k+4]<256; // Preserve tiny bodies missed by every grid sample.
    uint4 body=rectangle(k+(grid?4:0)), mask=rectangle(k+8);
    uint2 size=body.zw-body.xy, ms=mask.zw-mask.xy;
    uint pixels=size.x*size.y, shadow=ms.x*ms.y;
    if (word<8) {
        packet[addressOf(cell,word)]=word<4 ? body[word&3] : mask[word&3];
        return;
    }
    // Header alone requests a full-sheet retry for an oversized cell.
    if (8+pixels+(shadow+3)/4>4096) return;
    uint i=word-8;
    if (i<pixels) {
        uint2 p=body.xy+uint2(i%size.x,i/size.x);
        packet[addressOf(cell,word)]=finishPixel(cell,p,grid);
    } else if ((i-pixels)*4<shadow) {
        uint bytes=0;
        [unroll] for (uint j=0;j<4;++j) {
            uint at=(i-pixels)*4+j;
            if (at<shadow) {
                uint2 p=mask.xy+uint2(at%ms.x,at/ms.x);
                uint side=uint(levels.w);
                bytes|=sheet[uint2(cell*side,side)+p-(256-side)/2]<<(8*j);
            }
        }
        packet[addressOf(cell,word)]=bytes;
    }
}
#endif
