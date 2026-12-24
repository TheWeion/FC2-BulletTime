// The gauge itself, over its smear, after the game's life bar: a brown tray and five cream blocks, red when
// low, with a watch in front. In the HUD's units, 720 to the screen's height. Wine's compiler gives every
// constant a register, of which there are 32. After a change: tools/compile_shaders.sh

// The charge, the opacity, and which way the watch's hand points.
float4 gauge : register(c0);

float4 main(float2 p : TEXCOORD0) : COLOR
{
    float low = saturate((0.2 - gauge.x) * 40.0);
    float3 ink = lerp(float3(0.80, 0.755, 0.68), float3(0.82, 0.05, 0.04), low);

    // The tray, 241 by 9, and in it the blocks, 45 wide and 3 apart.
    float2 middle = abs(p - float2(120.5, 4.5));
    float tray = saturate(121.0 - middle.x) * saturate(5.0 - middle.y);
    float cell = frac((p.x - 2.0) / 48.0) * 48.0;
    float block = saturate(119.0 - middle.x) * saturate(3.0 - middle.y) * saturate(45.5 - cell);
    float full = block * saturate(2.0 + gauge.x * 237.0 - p.x);
    float3 colour = lerp(float3(0.243, 0.173, 0.125), 0.0, block);
    colour = lerp(colour, ink * (1.0 - 0.05 * p.y), full);

    // The watch: its case, four marks and the hand.
    float2 watch = p - float2(-20.0, 4.5);
    float dial = length(watch);
    float2 side = abs(watch);
    float mark = saturate(1.0 - min(side.x, side.y)) * saturate(dial - 5.0);
    float hand = saturate(1.5 - length(watch - gauge.zw * clamp(dot(watch, gauge.zw), 0.0, 5.0)));
    float rim = saturate(1.5 - abs(dial - 8.5));
    float face = saturate(10.0 - dial);
    colour = lerp(colour, ink * max(max(rim, mark * 0.6), max(hand, 0.05)), face);

    return float4(colour, max(max(tray * 0.85, block), face * max(0.8, rim)) * gauge.y);
}
