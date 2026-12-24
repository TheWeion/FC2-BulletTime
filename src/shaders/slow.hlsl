// Bullet time over the finished picture. After a change: tools/compile_shaders.sh
sampler2D frame : register(s0);

// How far into bullet time, and the pulse as it starts, both nought to one.
float4 look : register(c0);

float4 main(float2 uv : TEXCOORD0) : COLOR
{
    float2 out_ = uv - 0.5;
    // Nought in the middle, one in the corners.
    float edge = saturate(dot(out_, out_) * 2.0);

    // Six taps back toward the middle: the red ones reach least and the blue ones most, which splits the
    // colours toward the edges.
    float2 reach = out_ * (edge * look.x * 0.035 + look.y * 0.06);
    float3 colour = 0;
    colour += tex2D(frame, uv).rgb * float3(0.4, 0.2, 0.1);
    colour += tex2D(frame, uv - reach * 0.2).rgb * float3(0.3, 0.2, 0.1);
    colour += tex2D(frame, uv - reach * 0.4).rgb * float3(0.2, 0.2, 0.1);
    colour += tex2D(frame, uv - reach * 0.6).rgb * float3(0.1, 0.2, 0.2);
    colour += tex2D(frame, uv - reach * 0.8).rgb * float3(0.0, 0.1, 0.2);
    colour += tex2D(frame, uv - reach).rgb * float3(0.0, 0.1, 0.3);

    float grey = dot(colour, float3(0.299, 0.587, 0.114));
    float3 cold = lerp(grey.xxx, colour, 0.35) * float3(0.86, 1.0, 1.14);
    colour = lerp(colour, cold, look.x);
    colour *= 1.0 - edge * look.x * 0.55;
    colour += look.y * 0.12;
    return float4(colour, 1.0);
}
