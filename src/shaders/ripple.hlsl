// One ring of a round's wake, bending the picture behind it. After a change: tools/compile_shaders.sh
sampler2D frame : register(s0);

// `at` is the place in the ring, minus one to one, then in the picture; `axes` the ring's two half sides in
// the picture; the colour's alpha how strong it is.
float4 main(float4 at : TEXCOORD0, float4 axes : TEXCOORD1, float4 tint : COLOR0) : COLOR
{
    float r = length(at.xy);
    // Two crests and the trough between them, nought at the middle and the rim.
    float envelope = saturate(1.0 - abs(r - 0.62) / 0.38);
    envelope = envelope * envelope * (3.0 - 2.0 * envelope);
    float wave = cos((r - 0.62) * 17.0) * envelope * tint.a;

    float2 away = at.xy / max(r, 0.01);
    float2 bend = (away.x * axes.xy + away.y * axes.zw) * wave * 0.42;
    float3 colour;
    colour.r = tex2D(frame, at.zw - bend * 0.88).r;
    colour.g = tex2D(frame, at.zw - bend).g;
    colour.b = tex2D(frame, at.zw - bend * 1.12).b;
    // The gun is drawn after this, over a hole in the picture that must not be bent into view.
    float3 still = tex2D(frame, at.zw).rgb;
    colour = dot(colour, 1.0) > 0.0005 ? max(colour, still * 0.65) : still;
    // The crest catches the light on its upper side.
    colour *= 1.0 + wave * (0.24 - 0.20 * away.y);
    return float4(colour, saturate(envelope * tint.a * 3.0));
}
