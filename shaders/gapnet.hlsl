// StereoForge - AI gap fill.
//
// The gaps behind near objects (background this eye sees that the flat picture
// never showed) are first filled by repeating the background just beyond them
// (PSStereo, which also marks them in an extra target: x = gap, y = depth).
// A small trained network then redraws the gap from its surroundings: a
// U-Net working at 1/1, 1/2, 1/4 and 1/8 of the eye's size. It only runs where
// a gap is close (the "activity" maps), so its cost follows how much of the
// picture has gaps. Weights: models\gapnet.bin (trained on gameplay and video
// frames with the gap's real background as the answer).

cbuffer GapParams : register(b0)
{
    int2  outSize;     // this layer's output size (pixels of its level)
    int2  sizeA;       // input A's size (the previous layer, or the deeper level when upsampled)
    int2  sizeB;       // input B's size (the skip connection), same as outSize
    int   slicesA;     // input A's channels / 4
    int   slicesB;     // input B's channels / 4 (0: none)
    int   stride;      // 1 or 2
    int   dil;         // dilation of the 3x3 taps
    int   upA;         // 1: A is the deeper level, read at half the coordinates (nearest)
    int   firstLayer;  // 1: inputs are the eye's colour, gap mask and depth
    int   wOff;        // first float4 of this layer's weights
    int   bOff;        // its biases
    int   actScale;    // eye pixels per output pixel (1, 2, 4, 8)
    int   eyeX;        // the eye's left edge in the side-by-side picture
    int   eyeW;        // the eye's width
    int   radius;      // activity dilation radius (activity texels)
    int   axis;        // activity dilation: 0 = across, 1 = down
    int   padG;
};

Texture2DArray<float4> inA     : register(t0);
Texture2DArray<float4> inB     : register(t1);
Texture2D<float4>      eyeCol  : register(t2);   // the 3D picture with the gaps pre-filled (sRGB texture: reads linear)
Texture2D<float2>      eyeAux  : register(t3);   // x = gap, y = depth
Texture2D<float>       actTex  : register(t4);   // where to work (1) or not (0), one texel per 8x8 eye pixels
StructuredBuffer<float4> wts   : register(t5);
RWTexture2DArray<float4> outT  : register(u0);
RWTexture2D<float>       actOut : register(u1);

float3 ToSrgb(float3 c)
{
    c = saturate(c);
    return c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1.0 / 2.4) - 0.055;
}
float3 ToLinear(float3 c)
{
    c = saturate(c);
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

// ---------------------------------------------------------------------------
// Activity: which 8x8 blocks of the eye hold a gap, then grown by `radius`.

[numthreads(8, 8, 1)]
void CSActivity(uint3 id : SV_DispatchThreadID)
{
    if ((int)id.x >= outSize.x || (int)id.y >= outSize.y) return;
    float any = 0.0;
    [loop] for (int y = 0; y < 8; y++)
        [loop] for (int x = 0; x < 8; x++)
        {
            int2 p = int2(id.xy) * 8 + int2(x, y);
            if (p.x < eyeW && p.y < sizeB.y) any = max(any, eyeAux.Load(int3(p.x + eyeX, p.y, 0)).x);
        }
    actOut[id.xy] = any > 0.5 ? 1.0 : 0.0;
}

[numthreads(8, 8, 1)]
void CSDilate(uint3 id : SV_DispatchThreadID)
{
    if ((int)id.x >= outSize.x || (int)id.y >= outSize.y) return;
    float m = 0.0;
    int2 d = axis == 0 ? int2(1, 0) : int2(0, 1);
    [loop] for (int k = -radius; k <= radius; k++)
    {
        int2 p = int2(id.xy) + d * k;
        if (p.x >= 0 && p.y >= 0 && p.x < outSize.x && p.y < outSize.y) m = max(m, actTex.Load(int3(p, 0)));
    }
    actOut[id.xy] = m;
}

// ---------------------------------------------------------------------------
// One 3x3 convolution layer (+ ReLU). Each thread makes all of one pixel's
// output channels. Weights: for each group of 4 outputs, each input channel and
// each tap, a float4 (the 4 outputs' weights for that input). Input channels:
// A's first (upsampled when upA), then B's (the skip connection), as in
// torch.cat([up(A), B]).

float4 InputSlice(int s, int2 q, bool okq)
{
    if (!okq) return 0.0;
    if (firstLayer != 0)
    {
        if (s == 0)
        {
            float3 c = ToSrgb(eyeCol.Load(int3(q.x + eyeX, q.y, 0)).rgb);
            float  g = eyeAux.Load(int3(q.x + eyeX, q.y, 0)).x;
            return float4(c, g > 0.5 ? 1.0 : 0.0);
        }
        return float4(eyeAux.Load(int3(q.x + eyeX, q.y, 0)).y, 0.0, 0.0, 0.0);
    }
    if (s < slicesA)
    {
        int2 a = upA != 0 ? int2((q.x * sizeA.x) / outSize.x, (q.y * sizeA.y) / outSize.y) : q;
        return inA.Load(int4(a, s, 0));
    }
    return inB.Load(int4(q, s - slicesA, 0));
}

void ConvBody(uint3 id, const int OC4)
{
    int2 p = int2(id.xy);
    if (p.x >= outSize.x || p.y >= outSize.y) return;
    // Outside the area near a gap: nothing to do (zeros, as the network's padding would see).
    int2 at = (p * actScale) / 8;
    if (actTex.Load(int3(at, 0)) < 0.5)
    {
        [unroll] for (int o = 0; o < OC4; o++) outT[int3(p, o)] = 0.0;
        return;
    }
    float4 acc[8];
    [unroll] for (int o0 = 0; o0 < OC4; o0++) acc[o0] = wts[bOff + o0];
    const int slices = firstLayer != 0 ? 2 : slicesA + slicesB;
    const int icTot = slices * 4;
    [loop] for (int s = 0; s < slices; s++)
    {
        // Where this input's coordinates end: the eye (first layer), the
        // previous layer (A, read with the stride), or this layer's size (an
        // upsampled A or the skip connection B, read 1:1).
        const int2 lim = firstLayer != 0 ? sizeA : (s < slicesA ? (upA != 0 ? outSize : sizeA) : sizeB);
        [unroll] for (int t = 0; t < 9; t++)
        {
            int2 off = int2(t % 3 - 1, t / 3 - 1) * dil;
            int2 q = p * stride + off;
            bool okq = q.x >= 0 && q.y >= 0 && q.x < lim.x && q.y < lim.y;
            float4 x = InputSlice(s, q, okq);
            [unroll] for (int o = 0; o < OC4; o++)
            {
                int w = wOff + ((o * icTot + s * 4) * 9 + t);
                acc[o] += x.x * wts[w] + x.y * wts[w + 9] + x.z * wts[w + 18] + x.w * wts[w + 27];
            }
        }
    }
    [unroll] for (int o2 = 0; o2 < OC4; o2++) outT[int3(p, o2)] = max(acc[o2], 0.0);
}

[numthreads(8, 8, 1)] void CSConv3(uint3 id : SV_DispatchThreadID) { ConvBody(id, 3); }
[numthreads(8, 8, 1)] void CSConv4(uint3 id : SV_DispatchThreadID) { ConvBody(id, 4); }
[numthreads(8, 8, 1)] void CSConv6(uint3 id : SV_DispatchThreadID) { ConvBody(id, 6); }
[numthreads(8, 8, 1)] void CSConv8(uint3 id : SV_DispatchThreadID) { ConvBody(id, 8); }

// ---------------------------------------------------------------------------
// The last layer (12 -> 3, tanh) and the result: the pre-filled gap plus the
// network's correction (in sRGB, as it was trained). Everywhere else the
// picture is passed through. Drawn over the whole side-by-side picture.

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 PSGapOut(VSOut i) : SV_Target
{
    int2 px = int2(i.pos.xy);
    float4 c = eyeCol.Load(int3(px, 0));
    int2 p = int2(px.x - eyeX, px.y);
    if (p.x < 0 || p.x >= eyeW) return c;
    if (eyeAux.Load(int3(px, 0)).x < 0.5) return c;
    float4 acc = wts[bOff];
    [unroll] for (int s = 0; s < 3; s++)
        [unroll] for (int t = 0; t < 9; t++)
        {
            int2 q = p + int2(t % 3 - 1, t / 3 - 1);
            float4 x = (q.x >= 0 && q.y >= 0 && q.x < outSize.x && q.y < outSize.y) ? inA.Load(int4(q, s, 0)) : 0.0;
            int w = wOff + ((s * 4) * 9 + t);   // one group of outputs (3 used), 12 inputs
            acc += x.x * wts[w] + x.y * wts[w + 9] + x.z * wts[w + 18] + x.w * wts[w + 27];
        }
    float3 delta = tanh(acc.rgb);
    float3 srgb = saturate(ToSrgb(c.rgb) + delta);
    return float4(ToLinear(srgb), c.a);
}
