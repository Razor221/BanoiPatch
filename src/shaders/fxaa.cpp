//
// Created by Seamus on 22/07/2026.
//
#include "src/shaders/shaders.h"

namespace Shaders {
    const char* FxaaShaderSrc =
"sampler2D SceneTexture : register(s0);"
"float4 RcpFrame : register(c0);" // x = 1/width, y = 1/height
"float4 Params   : register(c1);" // x = Blur Strength (Subpix), y = Threshold (Edge), z = SplitScreen

"float FxaaLuma(float3 rgb) { return dot(rgb, float3(0.299, 0.587, 0.114)); }"

"float4 main(float2 uv : TEXCOORD0) : COLOR0 {"
// 1. DX9 Half-Pixel Fix
"uv += (0.5 * RcpFrame.xy);"

// 2. Split Screen Logic
"if (Params.z > 0.5) {"
"if (uv.x < 0.499) return float4(tex2D(SceneTexture, uv).rgb, 1.0);" // LEFT: Raw
"if (uv.x > 0.501) {} else { return float4(1.0, 0.0, 0.0, 1.0); }"
"}"

// --- FXAA 3.11 LOGIC ---
"float2 rcp = RcpFrame.xy;"
"float3 rgbM = tex2D(SceneTexture, uv).rgb;"
"float3 rgbN = tex2D(SceneTexture, uv + float2(0, -1) * rcp).rgb;"
"float3 rgbW = tex2D(SceneTexture, uv + float2(-1, 0) * rcp).rgb;"
"float3 rgbE = tex2D(SceneTexture, uv + float2( 1, 0) * rcp).rgb;"
"float3 rgbS = tex2D(SceneTexture, uv + float2( 0, 1) * rcp).rgb;"

"float lumaM = FxaaLuma(rgbM);"
"float lumaN = FxaaLuma(rgbN);"
"float lumaW = FxaaLuma(rgbW);"
"float lumaE = FxaaLuma(rgbE);"
"float lumaS = FxaaLuma(rgbS);"

"float rangeMin = min(lumaM, min(min(lumaN, lumaW), min(lumaS, lumaE)));"
"float rangeMax = max(lumaM, max(max(lumaN, lumaW), max(lumaS, lumaE)));"
"float range = rangeMax - rangeMin;"

// Threshold check (Params.y)
"if (range < max(0.04, rangeMax * Params.y)) return float4(rgbM, 1.0);"

"float3 rgbNW = tex2D(SceneTexture, uv + float2(-1, -1) * rcp).rgb;"
"float3 rgbNE = tex2D(SceneTexture, uv + float2( 1, -1) * rcp).rgb;"
"float3 rgbSW = tex2D(SceneTexture, uv + float2(-1,  1) * rcp).rgb;"
"float3 rgbSE = tex2D(SceneTexture, uv + float2( 1,  1) * rcp).rgb;"

"float lumaNW = FxaaLuma(rgbNW);"
"float lumaNE = FxaaLuma(rgbNE);"
"float lumaSW = FxaaLuma(rgbSW);"
"float lumaSE = FxaaLuma(rgbSE);"

"float lumaNS = lumaN + lumaS;"
"float lumaWE = lumaW + lumaE;"
"float lumaNWSW = lumaNW + lumaSW;"
"float lumaNESE = lumaNE + lumaSE;"
"float lumaNWNE = lumaNW + lumaNE;"
"float lumaSWSE = lumaSW + lumaSE;"

// Edge Detection
"float edgeHorz = abs(-2.0 * lumaW + lumaNWSW) + abs(-2.0 * lumaM + lumaNS) * 2.0 + abs(-2.0 * lumaE + lumaNESE);"
"float edgeVert = abs(-2.0 * lumaN + lumaNWNE) + abs(-2.0 * lumaM + lumaWE) * 2.0 + abs(-2.0 * lumaS + lumaSWSE);"

"bool isHorz = (edgeHorz >= edgeVert);"
"float luma1 = isHorz ? lumaN : lumaW;"
"float luma2 = isHorz ? lumaS : lumaE;"
"float grad1 = abs(luma1 - lumaM);"
"float grad2 = abs(luma2 - lumaM);"

"bool is1Steepest = (grad1 >= grad2);"
"float gradScaled = 0.25 * max(grad1, grad2);"

"float stepLength = isHorz ? rcp.y : rcp.x;"
"float lumaLocalAverage = 0.0;"
"if (is1Steepest) {"
"    stepLength = -stepLength;"
"    lumaLocalAverage = 0.5 * (luma1 + lumaM);"
"} else {"
"    lumaLocalAverage = 0.5 * (luma2 + lumaM);"
"}"

"float2 currentUv = uv;"
"if (isHorz) currentUv.y += stepLength * 0.5;"
"else currentUv.x += stepLength * 0.5;"

"float2 offset = isHorz ? float2(rcp.x, 0.0) : float2(0.0, rcp.y);"
"float2 uv1 = currentUv - offset;"
"float2 uv2 = currentUv + offset;"

"float lumaEnd1 = FxaaLuma(tex2D(SceneTexture, uv1).rgb) - lumaLocalAverage;"
"float lumaEnd2 = FxaaLuma(tex2D(SceneTexture, uv2).rgb) - lumaLocalAverage;"
"bool done1 = abs(lumaEnd1) >= gradScaled;"
"bool done2 = abs(lumaEnd2) >= gradScaled;"

// Edge Search
"for(int i = 0; i < 6; i++) {"
"    if (!done1) {"
"        uv1 -= offset;"
"        lumaEnd1 = FxaaLuma(tex2D(SceneTexture, uv1).rgb) - lumaLocalAverage;"
"        done1 = abs(lumaEnd1) >= gradScaled;"
"    }"
"    if (!done2) {"
"        uv2 += offset;"
"        lumaEnd2 = FxaaLuma(tex2D(SceneTexture, uv2).rgb) - lumaLocalAverage;"
"        done2 = abs(lumaEnd2) >= gradScaled;"
"    }"
"    if (done1 && done2) break;"
"}"

"float distance1 = isHorz ? (uv.x - uv1.x) : (uv.y - uv1.y);"
"float distance2 = isHorz ? (uv2.x - uv.x) : (uv2.y - uv.y);"
"bool isDirection1 = distance1 < distance2;"
"float distanceFinal = min(distance1, distance2);"
"float edgeThickness = (distance1 + distance2);"
"float pixelOffset = -distanceFinal / edgeThickness + 0.5;"
"bool isLumaCenterSmaller = lumaM < lumaLocalAverage;"
"bool correctVariation = ((isDirection1 ? lumaEnd1 : lumaEnd2) < 0.0) != isLumaCenterSmaller;"
"float finalOffset = correctVariation ? pixelOffset : 0.0;"

// Sub-pixel aliasing
"float lumaAverage = (1.0/12.0) * (2.0 * (lumaNS + lumaWE) + lumaNWSW + lumaNESE);"
"float subPixelOffset1 = clamp(abs(lumaAverage - lumaM) / range, 0.0, 1.0);"
"float subPixelOffset2 = (-2.0 * subPixelOffset1 + 3.0) * subPixelOffset1 * subPixelOffset1;"
"float subPixelOffsetFinal = subPixelOffset2 * subPixelOffset2 * Params.x;" // Params.x = Blur Strength

"finalOffset = max(finalOffset, subPixelOffsetFinal);"

"float2 finalUv = uv;"
"if (isHorz) finalUv.y += finalOffset * stepLength;"
"else finalUv.x += finalOffset * stepLength;"

"float3 finalColor = tex2D(SceneTexture, finalUv).rgb;"
"return float4(finalColor, 1.0);"
"}";
}
