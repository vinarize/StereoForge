// StereoForge shaders (Direct3D 11, shader model 5.0).
// You can edit this file and choose "Reload settings" in the tray menu to try changes.

cbuffer Params : register(b0)
{
    float2 lowTexel;     // 1 / depth-map size
    float2 guideTexel;   // 1 / size of the picture the depth was made from
    float  eyeSign;      // +1 left eye, -1 right eye
    float  strength;     // max shift per eye, as a fraction of the picture width
    float  convergence;  // depth (0 far .. 1 near) that sits at the screen
    float  edgeSigma;    // colour difference still counted as "the same surface"
    int    steps;        // parallax search steps
    int    showDepth;    // 1: show the depth map instead of the picture
    float  hasDepth;     // 0 until the first depth map arrives
    float  gameScale;    // game depth: how fast nearness falls off with distance (smaller = more depth up close)
    float  depthCurve;   // game depth (AI depth gets it in depth.cpp): >1 pushes more of the scene back, <1 brings it forward
    float  gameSmooth;   // game depth: how much of the last frame's depth to keep (0 = none)
    float  gunPop;       // game depth: extra pop-out for things right in front of the camera (the gun)
    float  gunRange;     // game depth: how far that reaches (fraction of the far plane)
    float  nearPop;      // AI depth: extra pop-out for the nearest part of the scene
    float  nearRange;    // AI depth: how much of the depth range counts as near
    float  flatTop;      // AI depth: band along the top kept flat at the screen (fraction of the height)
    float  flatBottom;   // AI depth: the same along the bottom (subtitles, HUD)
    float4 flatRects[8]; // boxes kept flat at the screen: x, y, width, height (fractions of the picture)
    int    rectCount;
    float  eyeScale;     // this eye's share of the 3D shift: 1 = even, 0 = the dominant eye (untouched), 2 = the other
    float  edgeFade;     // "floating window": width of the fade at each eye's outer edge (fraction of the width)
    float  hudDepth;     // where flat HUD sits: 0 = at the screen, more = in front of it
    float  ghost;        // ghosting reduction 0..1: softer blacks and highlights, less bleed between the eyes
    float  sbsTab;       // pass-through input: 1 = top-and-bottom instead of side by side
    float  gapFill;      // 0..1: fill the gaps behind objects from the background side instead of smearing the edge
    float  sharpen;      // 0..1: sharpen the shifted eye(s), against the slight blur of resampling
    float  edgeGrow;     // AI depth: pixels to grow near edges by, sideways (0..8)
    float  edgeSmooth;   // AI depth: up-and-down smoothing (Gaussian sigma, pixels)
    float  aiGap;        // AI gap fill: 1 = pre-fill the gaps from the background side and mark them (second target) for the network
    float  cropOn;       // close-up depth: how much of the sharper crop depth to use (0..1)
    float4 cropRect;     // close-up depth: the crop, x, y, width, height (fractions of the picture)
    float  softOn;       // soft hair edges: how much (0..1; fades in and out)
    float  sharpLuma;    // 1 = sharpen brightness only (no colour fringes), 0 = each colour channel
    float  anaAmount;    // analogue filter: how much, 0..1
    float  anaStd;       // 0 NTSC, 1 PAL, 2 SECAM
    float  viewX0;       // analogue pass: this eye view's left edge in the output, in pixels
    float  viewW;        // analogue pass: the eye view's size in pixels
    float  viewH;
    float  anaLines;     // visible lines of the standard (480 or 576)
    float  lumaSig;      // brightness blur (samples of a 720-wide picture)
    float  chromaSig;    // colour blur (same units)
    float  ringing;      // brightness edge ringing
    float  chromaOff;    // colour sitting to the right (samples)
    float  rfGhost;      // RF: faint echo to the right
    float  sat;          // colour saturation
    float  scanDepth;    // scanlines: how dark between lines (0 = none)
    float  scanWidth;    // scanlines: beam width (fraction of a line)
    float  picBright;    // TV picture: brightness (black level lift)
    float  picContrast;  // white level gain - 1
    float  picColour;    // saturation (1 = as it comes)
    float  picTint;      // hue turn (radians)
    float  picSharp;     // sharpness (-1..1; below 0 softens)
    float  picGamma;     // mid-tone exponent (1 = as it comes)
    float  picBlack;     // black level boost (0..0.6)
    float  picNr;        // noise reduction (0..3)
    float  tempR, tempG, tempB;   // colour temperature gains
    float  picDemo;      // demo split: 1 = settings on the right half only
};

// Fades the outer edge of each eye's view (the left edge of the left eye's,
// the right edge of the right eye's). The screen's border then seems to sit in
// front of the scene, so things popping out at the sides aren't cut off by
// a border behind them, which is uncomfortable to look at.
float EdgeMask(float2 uv)
{
    if (edgeFade <= 0.0) return 1.0;
    float x = eyeSign > 0.0 ? uv.x : 1.0 - uv.x;
    return smoothstep(0.0, edgeFade, x);
}

// Less crosstalk ("ghosting", one eye's picture faintly showing in the
// other): the lenticular lens can't fully separate bright edges on black, so
// pure black is lifted a little and the brightest highlights come down.
float3 Deghost(float3 c)
{
    if (ghost <= 0.0) return c;
    float3 s = pow(max(c, 0.0), 1.0 / 2.2);            // work in display (sRGB-like) values
    s = s * (1.0 - 0.10 * ghost) + 0.05 * ghost;
    return pow(s, 2.2);
}

// Inside one of the boxes kept flat (crosshair, minimap, health...)?
bool InFlatRect(float2 uv)
{
    bool inside = false;
    [unroll] for (int k = 0; k < 8; k++)
    {
        float4 r = flatRects[k];
        if (k < rectCount && uv.x >= r.x && uv.y >= r.y && uv.x <= r.x + r.z && uv.y <= r.y + r.w) inside = true;
    }
    return inside;
}

SamplerState linClamp   : register(s0);
SamplerState pointClamp : register(s1);

Texture2D        srcColor : register(t0);   // the game's frame
Texture2D<float> depthTex : register(t1);   // low-res depth (upsample pass) or refined depth (stereo pass)
Texture2D        guideTex : register(t2);   // the small picture the depth was made from
Texture2D        curTex   : register(t3);   // motion compensation: the current picture, as small as the guide
Texture2D<float2> motionTex : register(t4); // motion compensation: where each block of the current picture was in the guide (UV)
Texture2D        globalTex : register(t7);  // background memory: the camera's motion since the last frame (xy), a cut (z)
Texture2D<float> cropDepthTex : register(t8); // close-up depth: the depth model's second run, on a crop around the subject
Texture2D        cropGuideTex : register(t9); // close-up depth: the picture of that crop
Texture2D        depthPicTex  : register(t10); // close-up depth with motion compensation: the main depth's own picture
Texture2D<float> steadyPrevTex : register(t11); // steadier edges: last frame's (steadied) depth
Texture2D        prevPicTex   : register(t12); // steadier edges: last frame's small picture
Texture2D<float> alphaTex     : register(t13); // soft hair edges: how much each spot is a person (the matting model, 0..1)
Texture2D<float2> softTex     : register(t14); // soft hair edges: this eye's depth (x) and, on a person's soft rim, the background's depth (y; -1 elsewhere)
Texture2D        bgTex        : register(t15); // soft hair edges: the background's colour around a person's rim (rgb, linear)

struct VSOut
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

// One triangle that covers the viewport.
VSOut VSFull(uint id : SV_VertexID)
{
    VSOut o;
    float2 uv = float2(float((id << 1) & 2), float(id & 2));
    o.uv  = uv;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

// ---------------------------------------------------------------------------
// Pass 1: shrink the frame for the depth model (16-tap box filter, no aliasing).
float4 PSDownscale(VSOut i) : SV_Target
{
    float3 acc = 0.0;
    [unroll] for (int y = 0; y < 4; y++)
    {
        [unroll] for (int x = 0; x < 4; x++)
        {
            float2 o = (float2(x, y) - 1.5) * 0.25 * guideTexel;
            acc += srcColor.SampleLevel(linClamp, i.uv + o, 0).rgb;
        }
    }
    return float4(acc / 16.0, 1.0);
}

// ---------------------------------------------------------------------------
// Pass 2: joint bilateral upsampling. Each output pixel takes the depth of the
// nearby depth-map samples whose colour matches its own, so depth edges land on
// the picture's real edges instead of bleeding into the background (the cause
// of most halos in 2D-to-3D conversion).
float Luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

// Motion compensation: where the depth's picture had what's at uv now (UV offset).
// g: the depth's own picture (guideTex in the warp pass).
float2 BestMotion(float2 uv, Texture2D g)
{
    float2 px = guideTexel;
    float bw, bh;
    motionTex.GetDimensions(bw, bh);
    int2 b0 = int2(floor(uv * float2(bw, bh)));
    float2 best = 0.0;
    float bestCost = 1e9;
    [unroll] for (int by = -1; by <= 1; by++)
        [unroll] for (int bx = -1; bx <= 1; bx++)
        {
            int2 b = clamp(b0 + int2(bx, by), int2(0, 0), int2((int)bw - 1, (int)bh - 1));
            float2 o = motionTex.Load(int3(b, 0));
            float cost = abs(Luma(curTex.SampleLevel(linClamp, uv, 0).rgb) - Luma(g.SampleLevel(linClamp, uv + o, 0).rgb));
            cost += abs(Luma(curTex.SampleLevel(linClamp, uv + float2(px.x, 0), 0).rgb) - Luma(g.SampleLevel(linClamp, uv + o + float2(px.x, 0), 0).rgb));
            cost += abs(Luma(curTex.SampleLevel(linClamp, uv - float2(px.x, 0), 0).rgb) - Luma(g.SampleLevel(linClamp, uv + o - float2(px.x, 0), 0).rgb));
            cost += abs(Luma(curTex.SampleLevel(linClamp, uv + float2(0, px.y), 0).rgb) - Luma(g.SampleLevel(linClamp, uv + o + float2(0, px.y), 0).rgb));
            cost += abs(Luma(curTex.SampleLevel(linClamp, uv - float2(0, px.y), 0).rgb) - Luma(g.SampleLevel(linClamp, uv + o - float2(0, px.y), 0).rgb));
            if (bx != 0 || by != 0) cost += 0.01;   // own block first, unless another clearly fits
            if (cost < bestCost) { bestCost = cost; best = o; }
        }
    return best;
}

// Joint bilateral: depth from the cells of a low-res map (texel size lt)
// whose guide colour matches c0, around uv.
float Bilateral(Texture2D<float> dTex, Texture2D gTex, float2 uv, float2 lt, float3 c0)
{
    float2 pos  = uv / lt - 0.5;
    float2 base = floor(pos);
    float  inv2s2 = 1.0 / (2.0 * edgeSigma * edgeSigma);
    float wsum = 0.0;
    float dsum = 0.0;
    [unroll] for (int y = -1; y <= 2; y++)
    {
        [unroll] for (int x = -1; x <= 2; x++)
        {
            float2 cell = base + float2(x, y);
            float2 cuv  = (cell + 0.5) * lt;
            float  d    = dTex.SampleLevel(pointClamp, cuv, 0);
            float3 g    = gTex.SampleLevel(linClamp, cuv, 0).rgb;
            float2 dp   = cell - pos;
            float  ws   = exp(-0.5 * dot(dp, dp));          // nearness (1 depth texel)
            float3 dc   = g - c0;
            float  wr   = exp(-dot(dc, dc) * inv2s2);        // colour likeness
            float  w    = ws * (wr + 1e-3);
            wsum += w;
            dsum += w * d;
        }
    }
    return dsum / max(wsum, 1e-6);
}

float PSUpsample(VSOut i) : SV_Target
{
    float3 c0 = srcColor.SampleLevel(linClamp, i.uv, 0).rgb;
    float  n  = Bilateral(depthTex, guideTex, i.uv, lowTexel, c0);
    // Close-up depth: inside the crop, the depth model's second, zoomed-in
    // run has about twice the detail (ears, fingers, hair). Faded in over the
    // crop's border so there's no seam. It was made from the same frame as
    // the main depth; with motion compensation it moves the same way
    // (motionTex is bound then).
    if (cropOn > 0.0)
    {
        float2 suv = i.uv;
        if (cropOn > 1.5) suv += BestMotion(i.uv, depthPicTex);   // 2 + weight: motion-compensated
        float2 cuv = (suv - cropRect.xy) / cropRect.zw;
        float  e   = min(min(cuv.x, 1.0 - cuv.x), min(cuv.y, 1.0 - cuv.y));
        if (e > 0.0)
        {
            float cw, ch;
            cropDepthTex.GetDimensions(cw, ch);
            float nc = Bilateral(cropDepthTex, cropGuideTex, cuv, 1.0 / float2(cw, ch), c0);
            // Only the crop's extra detail is taken, not its overall shape: the
            // zoomed-in run sees less of the scene, judges the big picture
            // differently (it made a chest cut off by the crop's lower edge
            // much nearer than the rest of the body, a band with a step at the
            // crop's border). So the broad shape stays the main map's and the
            // crop adds what it resolves finer than that: both maps' coarse
            // versions (over about two main-map texels) are taken out.
            float2 om = 1.5 * lowTexel;          // in the picture
            float2 oc = om / cropRect.zw;        // the same distance in the crop
            float lpC = 0.0, lpM = 0.0;
            [unroll] for (int ly = -1; ly <= 1; ly++)
                [unroll] for (int lx = -1; lx <= 1; lx++)
                {
                    float lw = (lx == 0 ? 2.0 : 1.0) * (ly == 0 ? 2.0 : 1.0);
                    lpC += lw * cropDepthTex.SampleLevel(linClamp, cuv + float2(lx, ly) * oc, 0);
                    lpM += lw * depthTex.SampleLevel(linClamp, i.uv + float2(lx, ly) * om, 0);
                }
            lpC /= 16.0; lpM /= 16.0;
            // Kept between the two maps' own values, so a sharpened edge doesn't
            // overshoot into a dark rim around a person.
            float nd = clamp(n + (nc - lpC) - (n - lpM), min(n, nc), max(n, nc));
            float w = cropOn > 1.5 ? cropOn - 2.0 : cropOn;
            n = lerp(n, nd, saturate(w) * smoothstep(0.0, 0.12, e));
        }
    }
    // Close-up pop-out: the nearest things (a gun, a hand, a car's bonnet)
    // come further out than the rest.
    n += nearPop * smoothstep(1.0 - nearRange, 1.0, n);
    // Bands for subtitles and HUD: flat, at the screen.
    if (i.uv.y < flatTop || i.uv.y > 1.0 - flatBottom || InFlatRect(i.uv)) n = convergence + hudDepth;
    return n;
}

// ---------------------------------------------------------------------------
// Motion compensation (AI depth). The depth map was made from an earlier frame
// (guideTex); the picture on screen is newer (curTex). Find how each block of
// the picture moved since then, and move the depth with it, so depth stays on
// moving people instead of trailing a frame or two behind.


// Mean difference between a block of the current picture at c and the guide
// at c + o (16 samples spread over 16 x 16 guide pixels).
float BlockCost(float2 c, float2 o, float2 px)
{
    float sad = 0.0;
    [unroll] for (int sy = 0; sy < 4; sy++)
        [unroll] for (int sx = 0; sx < 4; sx++)
        {
            float2 p = c + (float2(sx, sy) - 1.5) * 4.0 * px;
            sad += abs(Luma(curTex.SampleLevel(linClamp, p, 0).rgb) - Luma(guideTex.SampleLevel(linClamp, p + o, 0).rgb));
        }
    return sad / 16.0;
}

// One output pixel per 16 x 16 block: the offset (UV) to where it was.
float2 PSMotion(VSOut i) : SV_Target
{
    float2 px = guideTexel;                    // one guide pixel
    float2 c = i.uv;
    const float bias = 0.0015;                 // per pixel of motion: still things stay still
    float zero = BlockCost(c, 0.0, px);
    float best = zero;
    float2 bo = 0.0;
    // Coarse: every other pixel within +-16 (about 3% of the width).
    [loop] for (int oy = -16; oy <= 16; oy += 2)
        [loop] for (int ox = -16; ox <= 16; ox += 2)
        {
            float2 o = float2(ox, oy);
            float cost = BlockCost(c, o * px, px) + bias * length(o);
            if (cost < best) { best = cost; bo = o; }
        }
    // Fine: the pixels around the best.
    float2 cbo = bo;
    [unroll] for (int fy = -1; fy <= 1; fy++)
        [unroll] for (int fx = -1; fx <= 1; fx++)
        {
            float2 o = cbo + float2(fx, fy);
            float cost = BlockCost(c, o * px, px) + bias * length(o);
            if (cost < best) { best = cost; bo = o; }
        }
    // Not clearly better than standing still, or no good match at all (a cut,
    // something new): keep the depth where it was.
    if (best > zero - 0.004 || best > 0.08) bo = 0.0;
    return bo * px;
}

// The depth map moved to the current picture. Each pixel tries the motion of
// its own block and the eight around it, and takes the one whose colours match
// best right here (so an object's edge follows the object, not the background).
float PSWarpDepth(VSOut i) : SV_Target
{
    return depthTex.SampleLevel(linClamp, i.uv + BestMotion(i.uv, guideTex), 0);
}

// ---------------------------------------------------------------------------
// Pass 2a (AI depth): smooth up and down. The depth model has only a few
// hundred rows; stretched to the screen, outlines wobble a little from row to
// row, and the shifted eye turns that into jagged, scalloped edges. Vertical
// only: sideways is the direction of the shift, where edges must stay sharp.
float PSSmoothDepthV(VSOut i) : SV_Target
{
    float w, h;
    depthTex.GetDimensions(w, h);
    int2 p = int2(i.pos.xy);
    float sig = max(edgeSmooth, 0.5);
    int r = min((int)ceil(3.0 * sig), 24);
    float acc = 0.0, ws = 0.0;
    [loop] for (int k = -r; k <= r; k++)
    {
        float wt = exp(-0.5 * k * k / (sig * sig));
        acc += wt * depthTex.Load(int3(p.x, clamp(p.y + k, 0, (int)h - 1), 0));
        ws += wt;
    }
    return acc / ws;
}

// ---------------------------------------------------------------------------
// Pass 2b (AI depth): grow near edges sideways by edgeGrow pixels. The depth
// model's edges are soft and sit a pixel or two inside the picture's, so an
// object's outermost pixels would count as background and be left behind
// when it shifts (a thin copy of its outline beyond the gap). Sideways only:
// that's the direction the eyes shift.
// Then also up and down, but colour-aware and only for a clear case (a much
// nearer neighbour and a strong colour difference from the background): a pixel only takes a
// neighbour's nearer depth if it looks more like that neighbour than like the
// background on its own other side. A small, far-away person's hair top or
// shoulder line, which the depth model leaves at the background's depth (it
// sees a head of 10-15 of its pixels), would otherwise move with the
// background and stick out sideways from the head, like a horn. Sideways growth
// stays plain (as it scored best on the bench).
float3 GrowColour(int2 q, float w, float h)
{
    q = clamp(q, int2(0, 0), int2((int)w - 1, (int)h - 1));
    return srcColor.SampleLevel(linClamp, (float2(q) + 0.5) / float2(w, h), 0).rgb;
}

float PSGrowDepth(VSOut i) : SV_Target
{
    float w, h;
    depthTex.GetDimensions(w, h);
    int2 p = int2(i.pos.xy);
    float n = depthTex.Load(int3(p, 0));
    int r = (int)edgeGrow;
    [unroll] for (int k = 1; k <= 8; k++)
    {
        if (k <= r)
        {
            n = max(n, depthTex.Load(int3(min(p.x + k, (int)w - 1), p.y, 0)));
            n = max(n, depthTex.Load(int3(max(p.x - k, 0), p.y, 0)));
        }
    }
    if (r <= 0) return n;
    float3 cp = GrowColour(p, w, h);
    const int2 dirs[2] = { int2(0, 1), int2(0, -1) };
    int rv = min(r + 6, 12);
    [unroll] for (int d = 0; d < 2; d++)
    {
        [unroll] for (int k2 = 2; k2 <= 12; k2 += 2)
        {
            if (k2 <= rv)
            {
                int2 q = clamp(p + dirs[d] * k2, int2(0, 0), int2((int)w - 1, (int)h - 1));
                float nq = depthTex.Load(int3(q, 0));
                if (nq > n + 0.08)
                {
                    float3 cq = GrowColour(q, w, h);
                    float3 cb = GrowColour(p - dirs[d] * 4, w, h);
                    float dq = dot(abs(cp - cq), float3(1, 1, 1));
                    float db = dot(abs(cp - cb), float3(1, 1, 1));
                    if (dq < 0.4 * db && db > 0.25) n = nq;
                }
            }
        }
    }
    return n;
}

// ---------------------------------------------------------------------------
// Pass 3: each eye's view by searching the depth along the line of sight, like
// parallax occlusion mapping. For every output pixel it finds the nearest
// surface whose shifted position lands there, so near objects correctly cover
// what is behind them and the background shows at their edges, instead of the
// simple pixel shift that stretches and tears outlines.
float SurfaceShift(float2 uv)   // per-eye shift of the surface seen at uv
{
    float n = depthTex.SampleLevel(linClamp, uv, 0);
    return strength * eyeScale * (n - convergence);
}

// The game's picture over the area one output pixel covers. With the
// built-in output each eye is half the screen's width, so the picture is
// squeezed about 2:1 sideways (and more with render_scale below 1); a single
// linear sample would skip pixels and shimmer on fine detail. foot is the
// output pixel's size in the picture (its UV step).
float3 Fetch(float2 p, float2 foot)
{
    float sw, sh;
    srcColor.GetDimensions(sw, sh);
    int nx = foot.x * sw > 1.25 ? 2 : 1;
    int ny = foot.y * sh > 1.25 ? 2 : 1;
    float3 acc = 0.0;
    [unroll] for (int y = 0; y < 2; y++)
        [unroll] for (int x = 0; x < 2; x++)
            if (x < nx && y < ny)
            {
                float2 o = (float2((x + 0.5) / nx, (y + 0.5) / ny) - 0.5) * foot;
                acc += srcColor.SampleLevel(linClamp, p + o, 0).rgb;
            }
    return acc / (nx * ny);
}

// Fetch for the shifted eye: the same averaging, but samples that land on a
// different surface than the one this pixel sees (across an object's edge)
// count less, so the object's colour doesn't fringe onto the background or
// the other way round.
float3 FetchSurface(float2 p, float2 foot, float nRef)
{
    float sw, sh;
    srcColor.GetDimensions(sw, sh);
    int nx = foot.x * sw > 1.25 ? 2 : 1;
    int ny = foot.y * sh > 1.25 ? 2 : 1;
    float3 acc = 0.0;
    float wsum = 0.0;
    [unroll] for (int y = 0; y < 2; y++)
        [unroll] for (int x = 0; x < 2; x++)
            if (x < nx && y < ny)
            {
                float2 o = (float2((x + 0.5) / nx, (y + 0.5) / ny) - 0.5) * foot;
                float nTap = depthTex.SampleLevel(pointClamp, p + o, 0);
                float w = 0.05 + saturate(1.0 - abs(nTap - nRef) * 8.0);
                acc += srcColor.SampleLevel(linClamp, p + o, 0).rgb * w;
                wsum += w;
            }
    return acc / wsum;
}

// ---------------------------------------------------------------------------
// The picture's motion since the last frame (for steadier edges):
// The camera's motion since the last frame: the typical motion of the
// picture's blocks (only blocks that moved count, then a trimmed average),
// and whether the picture changed completely (a cut).
float4 PSGlobalMotion(VSOut i) : SV_Target
{
    float bw, bh;
    motionTex.GetDimensions(bw, bh);
    float2 sum = 0.0;
    float moving = 0.0, total = 0.0;
    [loop] for (int y = 0; y < (int)bh; y++)
        [loop] for (int x = 0; x < (int)bw; x++)
        {
            float2 o = motionTex.Load(int3(x, y, 0));
            total += 1.0;
            if (any(o != 0.0)) { sum += o; moving += 1.0; }
        }
    float2 g = 0.0;
    if (moving > 0.25 * total)
    {
        float2 m = sum / moving;
        float2 s2 = 0.0;
        float n2 = 0.0;
        [loop] for (int y2 = 0; y2 < (int)bh; y2++)
            [loop] for (int x2 = 0; x2 < (int)bw; x2++)
            {
                float2 o = motionTex.Load(int3(x2, y2, 0));
                if (any(o != 0.0) && all(abs(o - m) < 3.0 * guideTexel)) { s2 += o; n2 += 1.0; }
            }
        g = n2 > 0.5 * moving ? s2 / n2 : m;
    }
    float diff = 0.0;
    [loop] for (int gy = 0; gy < 18; gy++)
        [loop] for (int gx = 0; gx < 32; gx++)
        {
            float2 p = float2((gx + 0.5) / 32.0, (gy + 0.5) / 18.0);
            diff += abs(Luma(curTex.SampleLevel(linClamp, p, 0).rgb) - Luma(guideTex.SampleLevel(linClamp, p + g, 0).rgb));
        }
    return float4(g, diff / 576.0 > 0.12 ? 1.0 : 0.0, 0.0);
}


// ---------------------------------------------------------------------------
// Steadier edges: the depth model's edges wobble a little from frame to frame
// even when nothing moves, and the shifted eye shows that as shimmering
// outlines. Each pixel is compared with where it was last frame (following
// the picture's motion): if it's the same thing (same colour) and its depth
// only changed a little, it follows the new depth slowly instead of jumping;
// a real change (something moved, a bigger depth change, a scene cut) goes
// straight through.
//   t1 the new depth, t3 this frame's small picture, t4 its motion since
//   the last one, t7 the camera motion and cut flag, t11 last frame's steady
//   depth, t12 last frame's small picture.
float PSSteady(VSOut i) : SV_Target
{
    float n = depthTex.SampleLevel(pointClamp, i.uv, 0);
    if (globalTex.SampleLevel(pointClamp, float2(0.5, 0.5), 0).z > 0.5) return n;   // a cut
    float2 puv = i.uv + BestMotion(i.uv, prevPicTex);
    if (any(puv < 0.0) || any(puv > 1.0)) return n;
    float p = steadyPrevTex.SampleLevel(pointClamp, puv, 0);
    float3 cc = curTex.SampleLevel(linClamp, i.uv, 0).rgb;
    float3 cp = prevPicTex.SampleLevel(linClamp, puv, 0).rgb;
    float same = 1.0 - smoothstep(0.03, 0.08, length(cc - cp));
    float hold = same * (1.0 - smoothstep(0.04, 0.12, abs(n - p)));   // tested: calms typical wobble, harmless if the motion was missed
    return lerp(n, p, 0.75 * hold);   // held: a quarter of the way to the new depth each frame
}

// ---------------------------------------------------------------------------
// Soft hair edges. Each pixel has one depth, so a strand of hair (partly hair,
// partly the background seen through it) moves as one piece and drags its old
// background colour along: a fringe around hair in the shifted eye. A matting
// model gives how much of each pixel is the person (alphaTex). On the side
// where this eye sees the person move over the background, the person's soft
// rim then moves with the person (by how much of it is the person), and its
// background part is swapped for the background that's really behind it now.
// (On the other side, what's behind it was hidden behind the person: left as
// it was.)

// The background's colour around a person's edge: the average of nearby spots
// that are clearly background (alpha < 0.05). At the matte's resolution.
float4 PSMatteBg(VSOut i) : SV_Target
{
    float aw, ah;
    alphaTex.GetDimensions(aw, ah);
    float2 t = 1.0 / float2(aw, ah);
    float3 acc = 0.0;
    float  wsum = 0.0;
    [unroll] for (int y = -4; y <= 4; y++)
        [unroll] for (int x = -4; x <= 4; x++)
        {
            float2 p = i.uv + float2(x, y) * t;
            float a = alphaTex.SampleLevel(linClamp, p, 0);
            float w = (a < 0.05 ? 1.0 : 0.0) * exp(-0.08 * (x * x + y * y));
            acc += srcColor.SampleLevel(linClamp, p, 0).rgb * w;
            wsum += w;
        }
    float3 own = srcColor.SampleLevel(linClamp, i.uv, 0).rgb;
    return float4(wsum > 1e-3 ? acc / wsum : own, 1.0);
}

// Thin parts of people (fingers, raised hands, strands of hair): the depth
// model works on a small picture where a finger is a few pixels wide, so it
// fades the finger toward the background behind it, nearer the tip more.
// Less depth there means less shift: in the shifted eye the finger bends.
// Where the matte says it's the person and there's background close on both
// sides (left and right, or above and below), it takes the person's depth
// close by. Not used anywhere else (a hand in front of a face leaves the face
// alone: it has no background beside it).
// A part of a person that the depth model put back toward the wall, such as
// the strip of an arm squeezed between a mic stand and the background: it
// takes the depth of the same-coloured parts of the person close by (the rest
// of the arm across the stand), so the arm moves as one piece in the shifted
// eye instead of bending. Only ever brings depth forward, and things far
// nearer than this spot (the stand itself) don't count.
float SameSurfaceFill(float2 uv, float n, float a, float2 px)
{
    // Quick check first: anything of the person clearly nearer within 24 px?
    bool cand = false;
    [unroll] for (int q = 0; q < 8; q++)
    {
        float ang = q * 0.785398;
        float2 p = uv + float2(cos(ang), sin(ang)) * px * 24.0;
        float dq = depthTex.SampleLevel(pointClamp, p, 0);
        cand = cand || (alphaTex.SampleLevel(linClamp, p, 0) > 0.9 && dq > n + 0.05 && dq < n + 0.35);
    }
    if (!cand) return n;
    float3 c0 = pow(max(srcColor.SampleLevel(linClamp, uv, 0).rgb, 0.0), 1.0 / 2.2);
    float num = 0.0, den = 0.0;
    [unroll] for (int j = 0; j < 8; j++)
    {
        float ang = j * 0.785398;
        float2 dir = float2(cos(ang), sin(ang)) * px;
        [unroll] for (int k = 1; k <= 8; k++)
        {
            float2 p = uv + dir * (k * 6.0);
            float ds = depthTex.SampleLevel(pointClamp, p, 0);
            if (alphaTex.SampleLevel(linClamp, p, 0) > 0.9 && ds < n + 0.35)
            {
                float3 c = pow(max(srcColor.SampleLevel(linClamp, p, 0).rgb, 0.0), 1.0 / 2.2) - c0;
                float wgt = exp(-dot(c, c) * 100.0);
                num += wgt * ds;
                den += wgt;
            }
        }
    }
    if (den < 0.5) return n;
    float w = saturate((a - 0.5) / 0.3) * softOn;
    return max(n, n + w * (num / den - n));
}

// A loose strand of hair: thin (background within 12 pixels on both sides,
// across or up-down) and never solid in the matte (nothing above 0.9 within 3
// pixels, unlike a finger, whose middle is solid). The matte only half-catches
// such strands, in patches, so pulling them toward the person's depth (or
// pushing them to the background's) moved some pieces and not others: in the
// shifted eye the strand broke into offset dashes. The depth model (with the
// close-up pass) draws them whole, so they keep its depth, untouched.
// nF: the background's depth beside it.
bool ThinStrand(float2 uv, float2 px, out float nF)
{
    nF = 1.0;
    bool l = false, r = false, u = false, d = false;
    [unroll] for (int k = 1; k <= 4; k++)
    {
        float t = k * 3.0;
        float2 pl = uv - float2(t * px.x, 0.0), pr = uv + float2(t * px.x, 0.0);
        float2 pu = uv - float2(0.0, t * px.y), pd = uv + float2(0.0, t * px.y);
        bool bl = alphaTex.SampleLevel(linClamp, pl, 0) < 0.1, br = alphaTex.SampleLevel(linClamp, pr, 0) < 0.1;
        bool bu = alphaTex.SampleLevel(linClamp, pu, 0) < 0.1, bd = alphaTex.SampleLevel(linClamp, pd, 0) < 0.1;
        if (bl) nF = min(nF, depthTex.SampleLevel(pointClamp, pl, 0));
        if (br) nF = min(nF, depthTex.SampleLevel(pointClamp, pr, 0));
        if (bu) nF = min(nF, depthTex.SampleLevel(pointClamp, pu, 0));
        if (bd) nF = min(nF, depthTex.SampleLevel(pointClamp, pd, 0));
        l = l || bl; r = r || br; u = u || bu; d = d || bd;
    }
    if (!((l && r) || (u && d))) return false;
    float aMax = 0.0;
    [unroll] for (int j = -3; j <= 3; j++)
    {
        aMax = max(aMax, alphaTex.SampleLevel(linClamp, uv + float2(j * px.x, 0.0), 0));
        aMax = max(aMax, alphaTex.SampleLevel(linClamp, uv + float2(0.0, j * px.y), 0));
    }
    return aMax < 0.9 && nF < 1.0;
}

float PSThinFill(VSOut i) : SV_Target
{
    float n = depthTex.SampleLevel(pointClamp, i.uv, 0);
    float a = alphaTex.SampleLevel(linClamp, i.uv, 0);
    if (softOn <= 0.0) return n;
    float dw, dh;
    depthTex.GetDimensions(dw, dh);
    float2 px = 1.0 / float2(dw, dh);
    float nStrand;
    if (a > 0.05 && ThinStrand(i.uv, px, nStrand)) return n;   // a loose strand keeps the depth model's own depth
    // (Edge snap, which set outline pixels to one side's depth by colour, was
    // removed in v57n: the bench showed speckles and a white patch beside a sleeve.)
    if (a <= 0.5) return n;
    // background within 12 pixels on each side?
    bool l = false, r = false, u = false, d = false;
    [unroll] for (int k = 1; k <= 4; k++)
    {
        float t = k * 3.0;
        l = l || alphaTex.SampleLevel(linClamp, i.uv - float2(t * px.x, 0.0), 0) < 0.1;
        r = r || alphaTex.SampleLevel(linClamp, i.uv + float2(t * px.x, 0.0), 0) < 0.1;
        u = u || alphaTex.SampleLevel(linClamp, i.uv - float2(0.0, t * px.y), 0) < 0.1;
        d = d || alphaTex.SampleLevel(linClamp, i.uv + float2(0.0, t * px.y), 0) < 0.1;
    }
    if (!((l && r) || (u && d))) return SameSurfaceFill(i.uv, n, a, px);
    // the person's depth close by (within 24 pixels, 8 directions)
    float nN = n;
    [unroll] for (int j = 0; j < 8; j++)
    {
        float ang = j * 0.785398;
        float2 dir = float2(cos(ang), sin(ang)) * px;
        [unroll] for (int k2 = 1; k2 <= 4; k2++)
        {
            float2 p = i.uv + dir * (k2 * 6.0);
            if (alphaTex.SampleLevel(linClamp, p, 0) > 0.5) nN = max(nN, depthTex.SampleLevel(pointClamp, p, 0));
        }
    }
    float w = saturate((a - 0.5) / 0.3) * softOn;
    return n + w * (nN - n);
}

// This eye's depth with the person's soft rim (hair) pulled to the person's
// depth, and, on the side where this eye sees the person move over the
// background, the background's depth there for the shader to find what's
// behind it (-1 elsewhere).
float2 PSSoftDepth(VSOut i) : SV_Target
{
    float n = depthTex.SampleLevel(pointClamp, i.uv, 0);
    float a = alphaTex.SampleLevel(linClamp, i.uv, 0);
    if (softOn <= 0.0 || a <= 0.02 || a >= 0.95) return float2(n, -1.0);
    float dw, dh;
    depthTex.GetDimensions(dw, dh);
    float px = 1.0 / dw;
    float nStrand;
    if (ThinStrand(i.uv, 1.0 / float2(dw, dh), nStrand)) return float2(n, -1.0);   // a loose strand keeps the depth model's depth (see ThinStrand)
    float aL = alphaTex.SampleLevel(linClamp, i.uv - float2(2.0 * px, 0.0), 0);
    float aR = alphaTex.SampleLevel(linClamp, i.uv + float2(2.0 * px, 0.0), 0);
    float farDir = aR > aL ? -1.0 : 1.0;                 // toward the background
    // Both sides of a person: the hair moves with them (left at the background's
    // depth it stays behind, detached). Only on the side where this eye sees
    // the person move over the background is its background part swapped too
    // (on the other side what's behind it was hidden behind the person).
    bool swapSide = farDir == eyeSign;
    // The person's own depth close by (clearly the person), and the background's.
    // Walking in from the rim, the person's depth is taken where it levels off
    // (the person's own depth just inside), not the nearest thing within 24 px:
    // a mic or stand in front of the person counts as "person" in the matte, and
    // the shoulder's rim beside it took the mic's depth and moved with it.
    float nN = 0.0, nF = 1.0, last = -1.0;
    bool levelled = false;
    [unroll] for (int k = 1; k <= 8; k++)
    {
        float2 pn = i.uv - float2(farDir * k * 3.0 * px, 0.0);
        float2 pf = i.uv + float2(farDir * k * 3.0 * px, 0.0);
        if (!levelled && alphaTex.SampleLevel(linClamp, pn, 0) > 0.9)
        {
            float dn = depthTex.SampleLevel(pointClamp, pn, 0);
            nN = max(nN, dn);
            levelled = last >= 0.0 && abs(dn - last) < 0.08;
            last = dn;
        }
        if (alphaTex.SampleLevel(linClamp, pf, 0) < 0.1) nF = min(nF, depthTex.SampleLevel(pointClamp, pf, 0));
    }
    if (nN <= n || nN - nF < 0.15 || nF >= 1.0) return float2(n, -1.0);
    // On the side where this eye uncovers background, nothing swaps a rim pixel's
    // background part back, so a faint matte tail over the background (thin
    // poles beside hair, the matte's soft fringe) would be pulled toward the
    // person's depth and bend with them. There only clearer hair (from 15%)
    // takes the person's depth. On the other side the background part is
    // swapped, so faint wisps can move with the person.
    float lo = swapSide ? 0.02 : 0.15;
    // Nearly solid (from 88%) is the person's own surface, not a rim: it keeps
    // its depth. Pulled all the way to the person's depth up to 98%, a strap or
    // anything else the matte counts as person but the depth model puts at its
    // own depth (a bikini strap behind the neck) jumped wherever the matte read
    // 96% and stayed where it read 98%: in the shifted eye it tore into steps.
    float w = saturate((a - lo) / (0.52 - lo)) * (1.0 - smoothstep(0.88, 0.95, a)) * softOn;
    return float2(n + w * (nN - n), swapSide ? nF : -1.0);
}

float4 StereoMain(VSOut i, out float4 aux)
{
    aux = 0.0;
    float2 uv = i.uv;
    float2 foot = float2(abs(ddx(uv.x)), abs(ddy(uv.y)));   // before any branch: one output pixel, in picture UV

    if (showDepth != 0)
    {
        float n = depthTex.SampleLevel(linClamp, uv, 0) * hasDepth;
        // What's kept flat on purpose shows tinted blue, so the boxes are easy to place.
        bool flat = InFlatRect(uv) || uv.y < flatTop || uv.y > 1.0 - flatBottom;
        return flat ? float4(n * 0.5, n * 0.6, 0.35 + n * 0.5, 1.0) : float4(n, n, n, 1.0);
    }
    float fade = EdgeMask(uv);
    // The dominant eye sees the game's own picture, untouched.
    if (hasDepth < 0.5 || strength <= 0.0 || eyeScale <= 0.0)
        return float4(Deghost(Fetch(uv, foot)) * fade, 1.0);

    float s     = strength * eyeScale;              // this eye's share of the shift
    float dMax  = s * (1.0 + gunPop + nearPop + max(hudDepth, 0.0) - convergence);   // nearest possible shift (close-ups can come further out)
    float dMin  = -s * convergence;                 // farthest possible shift
    int   n     = max(steps, 4);
    float dStep = (dMax - dMin) / n;

    // March from the nearest possible surface to the farthest; the first
    // crossing is the surface this eye sees.
    float dA = dMax;
    float fA = SurfaceShift(float2(uv.x - eyeSign * dA, uv.y)) - dA;
    float dHit = dMax;

    if (fA < 0.0)
    {
        float dB = dMin;
        float fB = 0.0;
        bool  found = false;
        [loop] for (int k = 1; k <= n; k++)
        {
            float d = dMax - k * dStep;
            float f = SurfaceShift(float2(uv.x - eyeSign * d, uv.y)) - d;
            if (f >= 0.0)
            {
                dB = d;
                fB = f;
                found = true;
                break;
            }
            dA = d;
            fA = f;
        }

        if (found)
        {
            // Refinement between the last miss and the hit: sub-pixel accurate
            // edges. First halve the gap (always closes in, however sharp the
            // edge), then finish with false-position steps (exact on smooth
            // surfaces). An eye carrying at least half the shift gets 4+2;
            // the barely shifted dominant eye 2+2. Fixed counts per draw, so
            // the GPU's pixel groups never wait on each other here.
            int halve = eyeScale >= 0.99 ? 4 : 2;
            [unroll] for (int r = 0; r < 4; r++)
            {
                if (r < halve)
                {
                    float dm = 0.5 * (dA + dB);
                    float fm = SurfaceShift(float2(uv.x - eyeSign * dm, uv.y)) - dm;
                    if (fm >= 0.0) { dB = dm; fB = fm; }
                    else           { dA = dm; fA = fm; }
                }
            }
            [unroll] for (int q = 0; q < 2; q++)
            {
                float dm = lerp(dA, dB, fA / (fA - fB));
                float fm = SurfaceShift(float2(uv.x - eyeSign * dm, uv.y)) - dm;
                if (fm >= 0.0) { dB = dm; fB = fm; }
                else           { dA = dm; fA = fm; }
            }
            dHit = lerp(dA, dB, fA / (fA - fB));
        }
        else
        {
            dHit = dMin;
        }
    }

    float2 suv = float2(uv.x - eyeSign * dHit, uv.y);
    float3 col = FetchSurface(suv, foot, dHit / max(s, 1e-6) + convergence);
    // How far the source position moves per screen pixel: about 1 on real
    // content, near 0 where a gap is being stretched from a few pixels.
    float advance = abs(ddx(suv.x)) / max(foot.x, 1e-6);

    // Soft hair edges (see PSSoftDepth): a moved rim pixel's background part
    // is swapped for the background really behind it in this eye.
    if (softOn > 0.0)
    {
        float2 sd = softTex.SampleLevel(pointClamp, suv, 0);
        if (sd.y >= 0.0)
        {
            float  a   = alphaTex.SampleLevel(linClamp, suv, 0);
            float2 ub  = float2(uv.x - eyeSign * s * (sd.y - convergence), uv.y);   // the background point behind this pixel
            float  aub = alphaTex.SampleLevel(linClamp, ub, 0);
            if (aub < 0.5)   // really background there (not under the person)
            {
                float3 bgNew = aub < 0.05 ? Fetch(ub, foot) : bgTex.SampleLevel(linClamp, ub, 0).rgb;
                float3 bgOld = bgTex.SampleLevel(linClamp, suv, 0).rgb;
                // The hair's own colour (the pixel without its estimated background),
                // kept to real colours: against a busy or bright background the
                // blurred estimate can be well off, and the plain difference went
                // below black (black slivers) or overshot (a light rim) round the hair.
                float3 hair = saturate((col - (1.0 - a) * bgOld) / max(a, 0.15));
                float3 swapped = lerp(bgNew, hair, a);
                col = lerp(col, swapped, softOn * (1.0 - smoothstep(0.3, 0.5, aub)));
            }
        }
    }

    // Gaps behind objects. Where the eye looks past an object at background
    // the flat picture never showed, the search lands on the steep "wall"
    // between the object's depth and the background's, and would repeat the
    // object's edge colours across the gap (a smear). Instead the gap takes
    // background from just beyond the edge, mirrored, so it continues the
    // background's own texture.
    float2 cpos = suv;    // where this pixel's colour came from (moves into the background when a gap is filled)
    float  filled = 0.0;  // how much of the colour is gap fill or memory
    if (gapFill > 0.0 || aiGap > 0.0)
    {
        // Judged from the whole edge, not a few pixels of it: the depth on
        // the near side and the far side within one shift's reach.
        float dw, dh;
        depthTex.GetDimensions(dw, dh);
        float px = 1.0 / dw;
        float nHit = dHit / max(s, 1e-6) + convergence;   // the depth the search settled on
        float nL1 = depthTex.SampleLevel(linClamp, suv - float2(1.5 * px, 0.0), 0);
        float nR1 = depthTex.SampleLevel(linClamp, suv + float2(1.5 * px, 0.0), 0);
        float dir = nL1 < nR1 ? -1.0 : 1.0;               // toward the far side
        float reach = s + 2.0 * px;
        float nNear = nHit, nFar = nHit;
        [unroll] for (int k = 1; k <= 4; k++)
        {
            float t = k * 0.25 * reach;
            nNear = max(nNear, depthTex.SampleLevel(linClamp, suv - float2(dir * t, 0.0), 0));
            nFar  = min(nFar,  depthTex.SampleLevel(linClamp, suv + float2(dir * t, 0.0), 0));
        }
        float range = max(nNear - nFar, 1e-6);
        float f = saturate((nHit - nFar) / range);         // 0 = background, 1 = object
        float gapPx = s * range * dw;                      // how wide a gap this edge opens
        // Gaps only open on the side of an object where this eye sees behind it.
        float side = (dir == -eyeSign) ? 1.0 : 0.0;

        // Mirrored gap fill (if on): only
        // real gaps, and only the lower part of the wall (higher up is
        // usually softly-edged content such as an ear).
        // AI gap fill: the whole gap (wherever the search landed on the wall
        // between the object and the background) takes the background just
        // beyond it, repeated, and is marked for the network, which redraws it.
        // Only pixels really stretched across the gap: where the shift grows
        // faster than the position (the depth's slope at the source, worked out
        // per pixel). An object's own soft rim (hair, a cheek's edge) also has
        // in-between depth but isn't stretched, and keeps its own colour.
        float stretchK = s * abs(nR1 - nL1) / (3.0 * px);
        // The background just beyond the gap: the first spot, walking out from
        // the edge, at the far side's depth. A gap squeezed between two near
        // things (between someone's back and their raised arm) may have none
        // within reach: then it isn't redrawn (the network would paste the arm).
        float thr = nFar + 0.25 * range;
        float tPrev = 0.0, tBg = -1.0;
        [unroll] for (int b2 = 1; b2 <= 8; b2++)
        {
            float t = b2 * 0.125 * reach;
            bool bg = depthTex.SampleLevel(linClamp, suv + float2(dir * t, 0.0), 0) <= thr;
            if (tBg < 0.0 && bg) tBg = t;
            if (tBg < 0.0) tPrev = t;
        }
        // With soft hair edges on, the matte also says what's part of a person:
        // thin strands of hair (which the depth model gives in-between depth)
        // keep their own colour instead of being redrawn as background.
        bool personPx = softOn > 0.0 && alphaTex.SampleLevel(linClamp, suv, 0) > 0.4;
        // Only gaps beside a real stretch of background (12+ pixels of it beyond
        // the gap): a hole inside something small (a cable's loop, between strands,
        // a pole and its bracket) is a gap squeezed between near pieces, which the
        // network smudges with their colour; stretching suits those.
        float pxOut = foot.x;
        bool wideBg = tBg > 0.0 &&
                      depthTex.SampleLevel(linClamp, suv + float2(dir * (tBg + 6.0 * pxOut), 0.0), 0) <= thr &&
                      depthTex.SampleLevel(linClamp, suv + float2(dir * (tBg + 12.0 * pxOut), 0.0), 0) <= thr;
        if (aiGap > 0.0 && side > 0.0 && gapPx >= 3.0 && f > 0.02 && f < 0.98 && stretchK > 1.2 && wideBg && !personPx)
        {
            float lo = tPrev, hi = tBg;
            [unroll] for (int b3 = 0; b3 < 4; b3++)
            {
                float mid = 0.5 * (lo + hi);
                if (depthTex.SampleLevel(linClamp, suv + float2(dir * mid, 0.0), 0) <= thr) hi = mid;
                else lo = mid;
            }
            float2 p = suv + float2(dir * min(hi + px, tBg), 0.0);
            col = Fetch(p, foot);
            cpos = p;
            filled = 1.0;
            aux = float4(1.0, nFar, 0.0, 0.0);
        }
        else if (aiGap > 0.0)
            aux = float4(0.0, nHit, 0.0, 0.0);
        float w = smoothstep(4.0, 8.0, gapPx) * smoothstep(0.05, 0.12, f) * (1.0 - smoothstep(0.55, 0.7, f)) * gapFill * side
                * (1.0 - filled);
        if (w > 0.0)
        {
            // Where the background starts, then mirrored into it by how far into the gap this pixel is.
            float tb = reach;
            [unroll] for (int b = 4; b >= 1; b--)
            {
                float t = b * 0.25 * reach;
                if (depthTex.SampleLevel(linClamp, suv + float2(dir * t, 0.0), 0) <= nFar + 0.25 * range) tb = t;
            }
            float2 p = suv + float2(dir * (tb + f * s * range), 0.0);
            col = lerp(col, Fetch(p, foot), w);
            if (w > 0.5) cpos = p;
            filled = max(filled, w);
        }
    }

    // A light sharpen against the softening of resampling. How soft a pixel
    // is depends on where its colour came from between the game's pixels:
    // right on one, not at all; halfway between two, the most (the blend
    // averages them). So it's sharpened by exactly that much, per pixel, in
    // either eye: an unshifted or whole-pixel-shifted spot is left alone (no
    // halos), a half-pixel one gets the full amount, and both eyes end up
    // equally crisp. f is each tap's place between texels; 4f(1-f) is 0 on a
    // texel and 1 halfway.
    float sharpK = 0.0;
    {
        float sw0, sh0;
        srcColor.GetDimensions(sw0, sh0);
        int nx = foot.x * sw0 > 1.25 ? 2 : 1;
        [unroll] for (int k = 0; k < 2; k++)
            if (k < nx)
            {
                float tap = (cpos.x + ((k + 0.5) / nx - 0.5) * foot.x) * sw0 - 0.5;
                float f = frac(tap);
                sharpK += 4.0 * f * (1.0 - f);
            }
        sharpK *= 0.8 / nx;   // 0.8: the setting's 0.4 lands on the best amount found (0.3)
    }
    sharpK *= 1.0 - filled;
    if (sharpen * sharpK > 0.0)
    {
        // At the output's own pixel size (what you see), not the game's.
        float sw, sh;
        srcColor.GetDimensions(sw, sh);
        float2 t = max(foot, float2(1.0 / sw, 1.0 / sh));
        // Around the spot the colour came from (cpos), not the search's landing point.
        float3 c1 = Fetch(cpos + float2(t.x, 0.0), foot), c2 = Fetch(cpos - float2(t.x, 0.0), foot);
        float3 c3 = Fetch(cpos + float2(0.0, t.y), foot), c4 = Fetch(cpos - float2(0.0, t.y), foot);
        float3 around = (c1 + c2 + c3 + c4) * 0.25;
        // Never darker than half the darkest of it and its neighbours: a dark
        // pixel beside a bright edge can't be driven to black (in linear light
        // an unsharp mask overshoots far more on the dark side).
        float3 floorC = 0.5 * min(col, min(min(c1, c2), min(c3, c4)));
        // Brightness only: the same lift on all three channels, so the
        // sharpening can't push one colour past the others at an edge.
        float3 detail = sharpLuma > 0.5 ? (Luma(col) - Luma(around)).xxx : (col - around);
        col = max(col + detail * sharpen * sharpK * 0.8, floorC);
    }
    return float4(Deghost(col) * fade, 1.0);
}

// The 3D picture, plus (second target, only bound for the AI gap fill) where
// the gaps are and this eye's depth.
struct StereoOut
{
    float4 col : SV_Target0;
    float4 aux : SV_Target1;
};
StereoOut PSStereo(VSOut i)
{
    StereoOut o;
    o.col = StereoMain(i, o.aux);
    return o;
}

// ---------------------------------------------------------------------------
// Game depth (from the ReShade add-on): the game's own linear depth, 0 at the
// camera and 1 at the far plane (or -1 for the HUD), turned into the same "nearness" as the AI
// depth (1 near .. 0 far). Nearness follows 1 / distance, as stereo parallax
// does. Of each 2 x 2 the nearest is kept, so outlines stay with the object.
float PSGameDepth(VSOut i) : SV_Target
{
    float4 g = depthTex.GatherRed(pointClamp, i.uv);
    float d = min(min(g.x, g.y), min(g.z, g.w));
    // The add-on marks HUD pixels (menus, subtitles, crosshair) with -1: they
    // sit exactly at the screen, with no shift, instead of taking on the depth
    // of whatever is behind them.
    if (d < -0.5 || InFlatRect(i.uv)) return convergence + hudDepth;
    float c = max(gameScale, 1e-4);
    float farN = c / (1.0 + c);
    float n = pow(saturate((c / (d + c) - farN) / (1.0 - farN)), depthCurve);
    // The gun (and anything else almost touching the camera) can be brought
    // further out of the screen than the rest of the scene.
    n += gunPop * (1.0 - smoothstep(0.0, max(gunRange, 1e-6), d));
    // Against shimmer: games with TAA or an upscaler (DLSS, FSR, OptiScaler)
    // jiggle the depth by a fraction of a pixel every frame, which flickers on
    // edges. Part of the last frame's depth is kept; big real changes (a
    // cut, something new in front) go straight through.
    float prev = guideTex.SampleLevel(pointClamp, i.uv, 0).r;
    float keep = gameSmooth * saturate(1.0 - abs(n - prev) * 2.0);
    return lerp(n, prev, keep);
}

// ---------------------------------------------------------------------------
// The game already makes real stereo 3D (wiz3D and the like), side by side in
// one picture: each eye's half is passed straight on, no depth needed.
// eyeSign +1 takes the left half, -1 the right.
float4 PSCopySBS(VSOut i) : SV_Target
{
    float2 p = i.uv;
    float which = eyeSign > 0.0 ? 0.0 : 1.0;
    if (sbsTab > 0.5) p.y = (p.y + which) * 0.5;   // top-and-bottom: top half for the left eye
    else              p.x = (p.x + which) * 0.5;   // side by side: left half for the left eye
    return float4(Deghost(srcColor.SampleLevel(linClamp, p, 0).rgb) * EdgeMask(i.uv), 1.0);
}

// 2D mode: the picture as it comes (no 3D, no ghosting reduction, no floating window).
float4 PSCopy2D(VSOut i) : SV_Target
{
    return float4(srcColor.SampleLevel(linClamp, i.uv, 0).rgb, 1.0);
}

// ---------------------------------------------------------------------------
// Analogue filter, a pass over the finished side-by-side picture, one eye view
// at a time (srcColor: a copy of it; guideTexel: 1 / its size). It works in the
// view's own coordinates, so both eyes are treated identically at the same
// spot and nothing differs between them. Scaled to a 720-sample-wide picture
// with the standard's lines, whatever the output size. Nothing moves (no noise,
// dot crawl or interlace flicker).
//   NTSC:  YIQ; Q (the purple-green axis) far softer than I; brightness softer.
//   PAL:   YUV; colour averaged with the line above (the PAL delay line).
//   SECAM: YDbDr; each line carries only one of the two colours, so the other
//          comes from the line above; brightness sharper.
// The signal (RGB .. VHS) sets the blurs, ringing, colour offset, ghost and saturation.
float3 AnaToSig(float3 lin)
{
    float3 g = pow(saturate(lin), 1.0 / 2.2);   // the signal is gamma-encoded
    float y = dot(g, float3(0.299, 0.587, 0.114));
    if (anaStd < 0.5) return float3(y, dot(g, float3(0.596, -0.274, -0.322)), dot(g, float3(0.211, -0.523, 0.312)));
    if (anaStd < 1.5) return float3(y, 0.492 * (g.b - y), 0.877 * (g.r - y));
    return float3(y, dot(g, float3(-0.450, -0.883, 1.333)), dot(g, float3(-1.333, 1.116, 0.217)));
}
float3 AnaFromSig(float3 s)
{
    float3 g;
    if (anaStd < 0.5) g = float3(s.x + 0.956 * s.y + 0.621 * s.z, s.x - 0.272 * s.y - 0.647 * s.z, s.x - 1.106 * s.y + 1.703 * s.z);
    else if (anaStd < 1.5) g = float3(s.x + 1.140 * s.z, s.x - 0.395 * s.y - 0.581 * s.z, s.x + 2.032 * s.y);
    else g = float3(s.x + 0.0000923 * s.y - 0.5259126 * s.z, s.x - 0.1291329 * s.y + 0.2678993 * s.z, s.x + 0.6646791 * s.y - 0.0000792 * s.z);
    return g;   // gamma-encoded
}
float3 AnaFetch(float2 viewPx)
{
    viewPx = clamp(viewPx, 0.5, float2(viewW, viewH) - 0.5);
    float2 uv = float2(viewX0 + viewPx.x, viewPx.y) * guideTexel;
    return AnaToSig(srcColor.SampleLevel(linClamp, uv, 0).rgb);
}
float4 PSAnalog(VSOut i) : SV_Target
{
    float2 p = i.uv * float2(viewW, viewH);
    float u = viewW / 720.0;                 // output pixels per sample
    float lineH = viewH / anaLines;          // output pixels per line
    float3 orig = AnaFetch(p);

    // Brightness: a blur, plus some of the difference from a wider one (ringing),
    // plus (RF) a faint echo from a little to the left.
    float yN = 0.0, wN = 0.0, yW = 0.0, wW = 0.0;
    [unroll] for (int k = -4; k <= 4; k++)
    {
        float a = exp(-0.5 * (k * 0.75) * (k * 0.75));
        yN += AnaFetch(p + float2(k * 0.75 * lumaSig * u, 0.0)).x * a; wN += a;
        yW += AnaFetch(p + float2(k * 0.75 * 2.2 * lumaSig * u, 0.0)).x * a; wW += a;
    }
    yN /= wN; yW /= wW;
    float yOut = yN + ringing * (yN - yW);
    if (rfGhost > 0.0) yOut = lerp(yOut, AnaFetch(p - float2(14.0 * u, 0.0)).x, rfGhost);

    // Colour: a wide sideways blur, offset to the right; which lines it comes from depends on the standard.
    float lineNo = floor(p.y / lineH);
    float odd = fmod(lineNo, 2.0);
    float rowA = 0.0, rowB = -lineH;                 // PAL: this line and the one above, both colours
    float2 c = 0.0, w2 = 0.0;
    [unroll] for (int k2 = -4; k2 <= 4; k2++)
    {
        float a = exp(-0.5 * (k2 * 0.75) * (k2 * 0.75));
        float x = (k2 * 0.75 * chromaSig - chromaOff) * u;
        if (anaStd < 0.5)
        {
            // NTSC: I as wide as the signal allows, Q about 2.5 times wider.
            c.x += AnaFetch(p + float2(x, 0.0)).y * a;
            c.y += AnaFetch(p + float2((k2 * 0.75 * chromaSig * 2.5 - chromaOff) * u, 0.0)).z * a;
            w2 += a;
        }
        else if (anaStd < 1.5)
        {
            c += (AnaFetch(p + float2(x, rowA)).yz + AnaFetch(p + float2(x, rowB)).yz) * a;
            w2 += 2.0 * a;
        }
        else
        {
            // SECAM: Db on even lines, Dr on odd ones; the missing one from the line above.
            c.x += AnaFetch(p + float2(x, odd > 0.5 ? -lineH : 0.0)).y * a;
            c.y += AnaFetch(p + float2(x, odd > 0.5 ? 0.0 : -lineH)).z * a;
            w2 += a;
        }
    }
    c = c / w2 * sat;

    float3 sig = lerp(orig, float3(yOut, c), anaAmount);
    float3 g = saturate(AnaFromSig(sig));

    // Scanlines: a bright beam in the middle of each line, wider for brighter
    // pixels (as on a CRT), evened out so the overall brightness stays the same.
    if (scanDepth > 0.0)
    {
        float f = frac(p.y / lineH) - 0.5;
        float wBeam = scanWidth * (1.0 + 0.6 * dot(g, float3(0.299, 0.587, 0.114)));
        float beam = exp(-0.5 * (f / wBeam) * (f / wBeam)) / min(1.0, wBeam * 2.5066);
        g *= lerp(1.0, beam, scanDepth * anaAmount);
    }
    return float4(pow(saturate(g), 2.2), 1.0);
}

// ---------------------------------------------------------------------------
// TV picture settings, like a TV's own picture menu: a pass over the finished
// side-by-side picture, one eye view at a time, in the view's own coordinates
// (both eyes get exactly the same treatment). In the order a TV works:
// noise reduction (within this frame only: nothing is carried over from
// earlier frames), sharpness, colour and tint, contrast and brightness, gamma,
// black level boost, colour temperature.
float3 PicFetch(float2 viewPx)
{
    viewPx = clamp(viewPx, 0.5, float2(viewW, viewH) - 0.5);
    float2 uv = float2(viewX0 + viewPx.x, viewPx.y) * guideTexel;
    return pow(saturate(srcColor.SampleLevel(linClamp, uv, 0).rgb), 1.0 / 2.2);   // gamma-encoded
}
float4 PSPicture(VSOut i) : SV_Target
{
    float2 p = i.uv * float2(viewW, viewH);
    float3 c = PicFetch(p);

    // Demo split, as on a showroom TV: the left half as it comes, a fine line, the right half adjusted.
    // In each eye's own view, so both eyes split at the same place.
    if (picDemo > 0.5)
    {
        float lineW = max(1.0, viewW / 1920.0);
        if (abs(p.x - viewW * 0.5) < lineW) return float4(0.8, 0.8, 0.8, 1.0);
        if (p.x < viewW * 0.5) return float4(pow(c, 2.2), 1.0);
    }

    // Noise reduction: an edge-keeping blur (neighbours much brighter or darker don't count).
    if (picNr > 0.0)
    {
        float r = picNr > 2.5 ? 2.0 : 1.0;
        float sr = 0.02 + 0.02 * picNr;                // how big a difference still counts as noise
        float l0 = Luma(c);
        float3 acc = 0.0; float wsum = 0.0;
        [unroll] for (int dy = -2; dy <= 2; dy++)
            [unroll] for (int dx = -2; dx <= 2; dx++)
            {
                if (abs(dx) > r || abs(dy) > r) continue;
                float3 n = PicFetch(p + float2(dx, dy));
                float dl = Luma(n) - l0;
                float w = exp(-(dx * dx + dy * dy) / (1.2 * r * r)) * exp(-dl * dl / (2.0 * sr * sr));
                acc += n * w; wsum += w;
            }
        c = acc / wsum;
    }

    // Sharpness: brightness detail lifted (above 0), or a light softening (below 0).
    if (picSharp != 0.0)
    {
        float3 around = (PicFetch(p + float2(1, 0)) + PicFetch(p - float2(1, 0)) + PicFetch(p + float2(0, 1)) + PicFetch(p - float2(0, 1))) * 0.25;
        if (picSharp > 0.0) c += (Luma(c) - Luma(around)) * picSharp * 1.5;
        else c = lerp(c, around, -picSharp * 0.6);
    }

    // Colour and tint: saturation and a turn of the hue (YIQ: tint moves skin tones between red and green).
    float y = Luma(c);
    float ci = dot(c, float3(0.596, -0.274, -0.322)), cq = dot(c, float3(0.211, -0.523, 0.312));
    float cs = cos(picTint), sn = sin(picTint);
    float i2 = (ci * cs - cq * sn) * picColour, q2 = (ci * sn + cq * cs) * picColour;
    c = float3(y + 0.956 * i2 + 0.621 * q2, y - 0.272 * i2 - 0.647 * q2, y - 1.106 * i2 + 1.703 * q2);

    // Contrast (white level) and brightness (black level), then gamma.
    c = c * (1.0 + picContrast) + picBright;
    c = pow(saturate(c), picGamma);

    // Black level boost: deeper shadows, mid-tones and highlights untouched.
    if (picBlack > 0.0)
    {
        float f = smoothstep(0.0, 0.35, Luma(c));
        c *= lerp(1.0, 0.5 + 0.5 * f, picBlack);
    }

    // Colour temperature, in linear light.
    float3 lin = pow(saturate(c), 2.2) * float3(tempR, tempG, tempB);
    return float4(saturate(lin), 1.0);
}
