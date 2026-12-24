// The rust smear the gauge sits on, ragged and patchy like the ones the game paints its HUD over. In the
// HUD's units, 720 to the screen's height. After a change: tools/compile_shaders.sh

// The charge, the opacity, and which way the watch's hand points.
float4 gauge : register(c0);

float4 Hash(float4 p)
{
    p = frac(p * 0.1031);
    p += p.x * p.y * 33.33;
    return frac((p.x + p.y) * p);
}

float Noise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float2 left = float2(Hash(i.xyxy + 0.5).x, Hash(i.xyxy + float2(0.5, 1.5).xyxy).x);
    float2 right = float2(Hash(i.xyxy + float2(1.5, 0.5).xyxy).x, Hash(i.xyxy + 1.5).x);
    float2 across = lerp(left, right, f.x);
    return lerp(across.x, across.y, f.y);
}

float4 main(float2 p : TEXCOORD0) : COLOR
{
    float grain = Noise(p * 1.3 + 100.0);
    float patches = Noise(p * float2(0.07, 0.25) + 100.0);

    // Around the bar, and round about the watch.
    float2 bar = abs(p - float2(120.5, 4.5)) - float2(123.5, 8.5);
    float outside = min(max(bar.x, bar.y), length(p - float2(-20.0, 4.5)) - 12.0);
    float smear = saturate((3.5 - outside - grain * 5.0) * 0.4);
    float3 colour = lerp(float3(0.17, 0.09, 0.055), float3(0.36, 0.15, 0.085), patches * 0.6 + grain * 0.4);
    return float4(colour, smear * (0.62 + 0.3 * patches) * gauge.y);
}
