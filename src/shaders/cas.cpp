//
// Created by Seamus on 22/07/2026.
//
namespace Shaders {
 const char* CasShaderSrc =
 "sampler2D InputTexture : register(s0);"
 "float4 RcpFrame : register(c0);"
 "float4 Params   : register(c1);" // x = Sharpness, y = SplitScreen

 "float4 main(float2 uv : TEXCOORD0) : COLOR0 {"
 "uv += (0.5 * RcpFrame.xy);"
 "if (Params.y > 0.5) {"
 "if (uv.x < 0.499) return float4(tex2D(InputTexture, uv).rgb, 1.0);"
 "if (uv.x > 0.501) {"
 "} else {"
 "return float4(1.0, 0.0, 0.0, 1.0);"
 "}"
 "}"

 "float2 rcp = RcpFrame.xy;"
 "float3 a = tex2D(InputTexture, uv + float2(0, -1) * rcp).rgb;"
 "float3 b = tex2D(InputTexture, uv + float2(-1, 0) * rcp).rgb;"
 "float3 c = tex2D(InputTexture, uv).rgb;"
 "float3 d = tex2D(InputTexture, uv + float2( 1, 0) * rcp).rgb;"
 "float3 e = tex2D(InputTexture, uv + float2( 0, 1) * rcp).rgb;"

 "float3 minRGB = min(min(min(a, b), min(c, d)), e);"
 "float3 maxRGB = max(max(max(a, b), max(c, d)), e);"
 "float3 ampRGB = saturate(min(minRGB, 1.0 - maxRGB) / max(maxRGB, 1e-5));"
 "ampRGB = sqrt(ampRGB);"
 "float w = lerp(-0.125, -0.2, Params.x);"
 "float3 weight = ampRGB * w;"
 "float3 outColor = saturate((a * weight + b * weight + d * weight + e * weight + c) / (1.0 + 4.0 * weight));"
 "return float4(outColor, 1.0);"
 "}";
}
