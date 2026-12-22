// StereoForge game depth: writes the game's depth, made linear (0 = at the
// camera, 1 = the far plane), into a texture that the StereoForge add-on
// (StereoForgeDepth.addon64) shares with StereoForge. It draws nothing on screen.
//
// It reads ReShade's usual depth settings, so if the depth looks wrong (upside
// down, inverted or flat), set these under "Global preprocessor definitions"
// in ReShade's settings, the same as for any depth effect:
//   RESHADE_DEPTH_INPUT_IS_REVERSED       (UE5 games such as Phantom Blade Zero: 1)
//   RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN
//   RESHADE_DEPTH_INPUT_IS_LOGARITHMIC
//   RESHADE_DEPTH_LINEARIZATION_FAR_PLANE (default 1000)

#ifndef RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN
    #define RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN 0
#endif
#ifndef RESHADE_DEPTH_INPUT_IS_REVERSED
    #define RESHADE_DEPTH_INPUT_IS_REVERSED 1
#endif
#ifndef RESHADE_DEPTH_INPUT_IS_LOGARITHMIC
    #define RESHADE_DEPTH_INPUT_IS_LOGARITHMIC 0
#endif
#ifndef RESHADE_DEPTH_LINEARIZATION_FAR_PLANE
    #define RESHADE_DEPTH_LINEARIZATION_FAR_PLANE 1000.0
#endif
#ifndef RESHADE_DEPTH_MULTIPLIER
    #define RESHADE_DEPTH_MULTIPLIER 1
#endif

texture SF_GameDepthIn : DEPTH;
sampler SF_GameDepthSampler { Texture = SF_GameDepthIn; MinFilter = POINT; MagFilter = POINT; };

// HUD detection: the StereoForge add-on fills these with the picture just
// before the game drew its HUD and the finished picture. Where they differ is
// HUD (menus, subtitles, crosshair), which StereoForge then keeps at the screen.
texture SF_PreUITex : SF_PREUI;
texture SF_PostUITex : SF_POSTUI;
sampler SF_PreUI { Texture = SF_PreUITex; MinFilter = POINT; MagFilter = POINT; };
sampler SF_PostUI { Texture = SF_PostUITex; MinFilter = POINT; MagFilter = POINT; };

uniform bool SF_FlatHUD < ui_label = "Keep the HUD flat at the screen"; ui_tooltip = "Menus, subtitles and the crosshair stay at screen depth instead of taking the depth of what's behind them."; > = true;
uniform float SF_HUDThreshold < ui_type = "slider"; ui_min = 0.005; ui_max = 0.2; ui_step = 0.005; ui_label = "HUD detection sensitivity"; ui_tooltip = "Lower finds faint HUD; raise it if parts of the scene get stuck flat."; > = 0.03;
uniform bool SF_HavePreUI < ui_label = "(set by the StereoForge add-on: HUD snapshot ready)"; > = false;

uniform float SF_HUDSteady < ui_type = "slider"; ui_min = 0.0; ui_max = 0.95; ui_step = 0.05; ui_label = "HUD steadiness"; ui_tooltip = "How many frames something must look like HUD before it's kept flat. Higher stops flicker from effects that come and go; lower reacts faster to new HUD."; > = 0.8;

texture StereoForgeDepthTex { Width = BUFFER_WIDTH; Height = BUFFER_HEIGHT; Format = R32F; };

// The HUD mask, averaged over recent frames (two copies: last frame's and this
// frame's), so things that only look like HUD now and then (flashes, some
// post-processing) don't flicker in and out.
texture SF_MaskTex { Width = BUFFER_WIDTH / 2; Height = BUFFER_HEIGHT / 2; Format = R8; };
texture SF_MaskPrevTex { Width = BUFFER_WIDTH / 2; Height = BUFFER_HEIGHT / 2; Format = R8; };
sampler SF_Mask { Texture = SF_MaskTex; MinFilter = POINT; MagFilter = POINT; };
sampler SF_MaskPrev { Texture = SF_MaskPrevTex; MinFilter = POINT; MagFilter = POINT; };

void SF_VS(in uint id : SV_VertexID, out float4 pos : SV_Position, out float2 uv : TEXCOORD)
{
    uv.x = (id == 2) ? 2.0 : 0.0;
    uv.y = (id == 1) ? 2.0 : 0.0;
    pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
}

float SF_Diff(float2 uv)
{
    float3 d = abs(tex2Dlod(SF_PreUI, float4(uv, 0, 0)).rgb - tex2Dlod(SF_PostUI, float4(uv, 0, 0)).rgb);
    return max(d.r, max(d.g, d.b));
}

bool SF_IsHUD(float2 uv)
{
    // Checked in a small cross around the pixel, so text edges are covered too.
    // (Written out, not as a loop: some games' shader compilers can't unroll it.)
    const float2 px = float2(BUFFER_RCP_WIDTH, BUFFER_RCP_HEIGHT) * 2.0;
    float m = SF_Diff(uv);
    m = max(m, SF_Diff(uv + float2(px.x, 0)));
    m = max(m, SF_Diff(uv - float2(px.x, 0)));
    m = max(m, SF_Diff(uv + float2(0, px.y)));
    m = max(m, SF_Diff(uv - float2(0, px.y)));
    return m > SF_HUDThreshold;
}

// This frame's HUD guess blended into the running average. Frames without a
// snapshot leave it as it was.
float SF_MaskUpdate(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
    float prev = tex2Dlod(SF_MaskPrev, float4(uv, 0, 0)).x;
    if (!SF_HavePreUI) return prev;
    float now = SF_IsHUD(uv) ? 1.0 : 0.0;
    return lerp(now, prev, SF_HUDSteady);
}

float SF_MaskCopy(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
    return tex2Dlod(SF_Mask, float4(uv, 0, 0)).x;
}

float SF_PS(float4 pos : SV_Position, float2 uv : TEXCOORD) : SV_Target
{
    if (SF_FlatHUD && tex2Dlod(SF_Mask, float4(uv, 0, 0)).x > 0.5)
        return -1.0;   // HUD: StereoForge keeps it at the screen
#if RESHADE_DEPTH_INPUT_IS_UPSIDE_DOWN
    uv.y = 1.0 - uv.y;
#endif
    float d = tex2Dlod(SF_GameDepthSampler, float4(uv, 0, 0)).x * RESHADE_DEPTH_MULTIPLIER;
#if RESHADE_DEPTH_INPUT_IS_LOGARITHMIC
    const float C = 0.01;
    d = (exp(d * log(C + 1.0)) - 1.0) / C;
#endif
#if RESHADE_DEPTH_INPUT_IS_REVERSED
    d = 1.0 - d;
#endif
    const float N = 1.0;
    d /= RESHADE_DEPTH_LINEARIZATION_FAR_PLANE - d * (RESHADE_DEPTH_LINEARIZATION_FAR_PLANE - N);
    return saturate(d);
}

technique StereoForgeDepth < enabled = true; ui_tooltip = "Shares the game's depth with StereoForge (draws nothing on screen)."; >
{
    pass { VertexShader = SF_VS; PixelShader = SF_MaskUpdate; RenderTarget = SF_MaskTex; }
    pass { VertexShader = SF_VS; PixelShader = SF_MaskCopy; RenderTarget = SF_MaskPrevTex; }
    pass { VertexShader = SF_VS; PixelShader = SF_PS; RenderTarget = StereoForgeDepthTex; }
}
