// Compiled once on first use. Eight horizontal cells, one per requested view.
// The second row of the color target stores independent ground coverage.
R"hlsl(
cbuffer Scene : register(b0) {
    row_major float4x4 view[8];
    row_major float4x4 sun[8];
    float4 lights[32];
    float4 camera; // scale, offset x/y, light count
    float4 ground; // displacement x/y, shadow resolution, instance count
    float4 shadowSettings[2]; // occlusion, softness, bias
    float4 curve[1025]; // body xy, equipment zw
};
cbuffer Part : register(b1) {
    uint passId, flags, tint, slot;
    float cutoff;
    uint wrapX, wrapY, spare;
};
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
groupshared uint groupBounds[40];
[numthreads(64,1,1)]
void SkinCS(uint id : SV_DispatchThreadID, uint lane : SV_GroupIndex) {
    bool shadows = shadowSettings[0].x > 0 || shadowSettings[1].x > 0;
    uint fields = shadows ? (uint)ground.w * 5 : 0;
    if (lane < fields) groupBounds[lane] = 0xffffffffu;
    GroupMemoryBarrierWithGroupSync();
    if (id < (uint)shadowSettings[0].w) {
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
                    uint i = joints[j]*8;
                    pos += weights[j]*(p.x*boneRows[i].xyz + p.y*boneRows[i+1].xyz +
                                       p.z*boneRows[i+2].xyz + boneRows[i+3].xyz);
                    normal += weights[j]*(n.x*boneRows[i+4].xyz + n.y*boneRows[i+5].xyz +
                                          n.z*boneRows[i+6].xyz);
                }
            }
            p = pos;
            n = normal;
        }
        posed.Store4(id*48,asuint(float4(p,n.x)));
        posed.Store4(id*48+16,asuint(float4(n.yz,b.zw)));
        posed.Store4(id*48+32,bindVertices[at+2]);
        for (uint cell=0;cell<fields/5;++cell) {
            float3 q = mul(float4(p,1),sun[cell]).xyz;
            uint k = cell*5;
            InterlockedMin(groupBounds[k],ordered(q.x));
            InterlockedMin(groupBounds[k+1],ordered(q.y));
            InterlockedMin(groupBounds[k+2],ordered(q.z));
            InterlockedMin(groupBounds[k+3],ordered(-q.x));
            InterlockedMin(groupBounds[k+4],ordered(-q.y));
        }
    }
    GroupMemoryBarrierWithGroupSync();
    if (lane < fields) InterlockedMin(extrema[lane],groupBounds[lane]);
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
    o.cell = cell;
    o.uv = v.uv;
    o.color = v.color;
    o.projected = mul(float4(v.pos,1), sun[cell]).xyz;
    if (shadowSettings[0].w > 0 && (shadowSettings[0].x > 0 || shadowSettings[1].x > 0)) {
        uint k = cell*5;
        float3 lo = float3(unpackBound(fitted[k]),unpackBound(fitted[k+1]),unpackBound(fitted[k+2]));
        float2 span = -float2(unpackBound(fitted[k+3]),unpackBound(fitted[k+4])) - lo.xy;
        float scale = (ground.z-4)/max(1e-6,max(span.x,span.y));
        o.projected = (o.projected-lo)*float3(scale,scale,scale/4096) + float3(2,2,0.01);
    }
    float3 p = mul(float4(v.pos,1), view[cell]).xyz;
    float2 xy = p.xy * float2(camera.x,-camera.x) + 128 + camera.yz;
    float z = 0.5 + p.z / 128;
    float size = 256;
    if (passId == 0) {
        size = ground.z;
        xy = o.projected.xy;
        z = o.projected.z;
    } else if (passId == 1) {
        xy += ground.xy * v.pos.y;
        z = 0.5;
    } else if ((flags & 2) && dot(v.normal,v.normal) > 1e-8) {
        float3 n = normalize(mul(float4(v.normal,0), view[cell]).xyz);
        for (uint i=0; i<(uint)camera.w; ++i) {
            float value = max(0,dot(n,lights[i].xyz)) * lights[i].w;
            if (i == 0) o.light.x = value;
            else o.light.y += value;
        }
    }
    o.edges = float2(xy.x,size-xy.x);
    o.pos = float4((cell + xy.x/size)*2/ground.w-1, 1-2*xy.y/size,z,1);
    return o;
}

float wrapCoord(float x, uint mode) {
    return mode == 1 ? saturate(x) : mode == 2 ? 1-abs(frac(x*0.5)*2-1) : frac(x);
}
float4 sampleColor(Output v) {
    uint w,h;
    diffuse.GetDimensions(w,h);
    float2 uv = float2(wrapCoord(v.uv.x,wrapX),wrapCoord(v.uv.y,wrapY));
    uint2 size = uint2(w,h);
    float4 texel = diffuse.Load(int3(min((uint2)(uv*size),size-1),0));
    clip(texel.a*v.color.a-cutoff);
    return texel;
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
)hlsl"
