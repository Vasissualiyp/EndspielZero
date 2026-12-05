// SPDX-License-Identifier: GPL-3.0-or-later
//
// Material-dispatched shading: matte and metal retain their original lighting;
// wood adds object-space grain and a varnish highlight.
#version 450

layout(location = 0) in vec4 fragColor;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragLocal;
layout(location = 3) in vec4 fragEdge;
layout(location = 4) in float fragEdgeMask;
layout(location = 5) in float fragHeight;
layout(location = 6) in vec2 fragEdgeInset;
layout(location = 7) flat in float fragMaterial;
layout(location = 8) in vec3 fragWorld;
layout(location = 9) in vec3 fragObject;
layout(location = 10) in vec3 fragPanel;
layout(location = 11) in vec4 fragPanelSignal;
layout(location = 12) in vec4 fragPanelPrev;
layout(location = 13) flat in vec2 fragFx;

// Board presentation effects (M23.10): boot, check ripple and the game-end power-down.
// One record per cell, mirrored by view::CellFx; record 0 is the neutral one. The header is
// view::FxGlobals: g0 = (bezel, backdrop, hudDraw, hudLevel), g1 = (tint rgb, record count).
struct CellFx {
    vec4 a;  // power, flicker, reveal, heat
    vec4 b;  // rippleAmp, ripplePhase, tintMix, glitch
    vec4 c;  // opacity, scanJitter, gain, onAge
};
layout(std430, set = 0, binding = 0) readonly buffer FxBuffer {
    vec4 g0;
    vec4 g1;
    CellFx cells[];
} fxBuf;

layout(push_constant) uniform Push {
    mat4 viewProj;
    vec4 lightDir;
    vec4 eyePos;
    vec4 material;
    vec4 visual;
} push;

layout(location = 0) out vec4 outColor;

bool maskHas(float mask, int bit) {
    return mod(floor(mask / pow(2.0, float(bit))), 2.0) >= 0.5;
}

const float kWoodScale = 3.0;
const float kRingsBoard = 7.0;
const float kRingsPiece = 9.0;
const float kRingAmp = 0.19;
const float kRingMean = 0.80;
const float kFibreAmp = 0.055;
const float kVarnishPower = 48.0;
const float kVarnishBoard = 0.10;
const float kVarnishPiece = 0.18;

float hash13(vec3 p3) {
    p3 = fract(p3 * 0.1031);
    p3 += dot(p3, p3.zyx + 31.32);
    return fract((p3.x + p3.y) * p3.z);
}

float valueNoise(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    float n000 = hash13(i);
    float n100 = hash13(i + vec3(1.0, 0.0, 0.0));
    float n010 = hash13(i + vec3(0.0, 1.0, 0.0));
    float n110 = hash13(i + vec3(1.0, 1.0, 0.0));
    float n001 = hash13(i + vec3(0.0, 0.0, 1.0));
    float n101 = hash13(i + vec3(1.0, 0.0, 1.0));
    float n011 = hash13(i + vec3(0.0, 1.0, 1.0));
    float n111 = hash13(i + vec3(1.0, 1.0, 1.0));
    return mix(mix(mix(n000, n100, u.x), mix(n010, n110, u.x), u.y),
               mix(mix(n001, n101, u.x), mix(n011, n111, u.x), u.y), u.z);
}

float woodFactor(vec3 obj, float variation, bool turned) {
    vec3 g;
    float s;
    if (turned) {
        g = vec3(obj.z, obj.x, obj.y);
        s = variation;
    } else {
        g = variation < 0.5 ? obj : vec3(obj.y, obj.x, obj.z);
        s = fract(variation * 2.0);
    }
    vec2 pith = vec2(1.7 + 1.3 * s, -0.9 - 1.1 * fract(s * 7.13));
    vec3 q = g * kWoodScale + vec3(s * 41.0, s * 13.0, 0.0);
    // One octave: a second one cost several ms at 1080p on the software renderer.
    float warp = valueNoise(vec3(q.x * 0.35, q.y * 2.0, q.z * 2.0)) - 0.5;
    float r = length(g.yz - pith) * (turned ? kRingsPiece : kRingsBoard) + warp * 1.6;
    float t = fract(r);
    float ring = smoothstep(0.0, 0.12, t) * (1.0 - smoothstep(0.72, 1.0, t));
    float fibre = valueNoise(vec3(q.x * 1.2, q.y * 38.0, q.z * 38.0));
    return 1.0 + kRingAmp * (ring - kRingMean) + kFibreAmp * (fibre - 0.5);
}

// Integer-only event scheduling: each logical display cell has an independent,
// reproducible phase. No camera/world coordinates or mutable random state enter it.
uint panelHash(uint x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
float panelUnit(uint x) {
    return float(x >> 8) * (1.0 / 16777216.0);
}
float panelInterference(vec2 uv, uint seed, float seconds) {
    uint epoch = uint(floor(seconds / 12.0));
    uint event = panelHash(seed ^ (epoch * 0x9e3779b9u) ^ 0x68bc21ebu);
    if (event % 3u != 0u) return 0.0;
    float start = 0.5 + 10.5 * panelUnit(panelHash(event ^ 0x1234567u));
    float age = seconds - float(epoch) * 12.0 - start;
    if (age <= 0.0 || age >= 0.28) return 0.0;
    float envelope = smoothstep(0.0, 0.06, age) *
                       (1.0 - smoothstep(0.22, 0.28, age));
    float width = 0.18 + 0.17 * panelUnit(panelHash(event ^ 0x89abcdefu));
    float x = 0.15 + (0.70 - width) * panelUnit(panelHash(event ^ 0x31415926u));
    float y = float(4u + panelHash(event ^ 0x27182818u) % 15u) / 24.0;
    vec2 lo = vec2(x, y);
    vec2 hi = lo + vec2(width, 1.0 / 24.0);
    vec2 feather = vec2(1.0 / 24.0, 0.5 / 24.0);
    vec2 band = smoothstep(lo, lo + feather, uv) *
                 (vec2(1.0) - smoothstep(hi - feather, hi, uv));
    return -0.028 * envelope * band.x * band.y;
}

// ---- M23.9 C: bounded aliveness. Every effect has its own explicit bound; none is
// clamped together with the others. All are pure in `seconds` (push.visual.x, modulo 120)
// and integer-hashed from the cell seed, so a capture at --t reproduces. The glitch
// schedule is mirrored in src/render/panel_alive.cpp, which the unit tests check: keep
// the constants and the hash lanes in step.
const float kBreathBound = 0.05;     // per-cell emission breathing, +-
const float kSweepBound = 0.06;      // refresh sweep, +
const float kGlitchSlot = 1.5;       // 120 / 1.5 is whole: no event straddles the wrap
const float kEmitterHdrGain = 1.30;  // HDR emitter centre vs the LDR one
const float kEmitterHdrCap = 2.00;   // ... and the most any channel may reach there
const float kRowShiftMax = 0.30;     // emitter pitches
const float kChannelShiftMax = 0.35; // emitter pitches
const float kDropoutFloor = 0.15;    // brightness during a dropout

struct Glitch {
    bool on;
    float u;      // 0..1 through the event
    uint kind;    // 0 row shift, 1 tear, 2 channel offset, 3 dropout
    uint lane;    // hash lane for row / sign
};
Glitch panelGlitch(uint seed16, float seconds, float modulus) {
    Glitch g = Glitch(false, 0.0, 0u, 0u);
    uint slot = uint(floor(seconds / kGlitchSlot));
    uint slotHash = panelHash(slot * 0x9e3779b9u ^ 0x51ed270bu);
    uint m = max(uint(modulus), 1u);
    if (seed16 % m != (slotHash >> 8) % m) return g;
    uint event = panelHash(slotHash ^ (seed16 * 0x68bc21ebu));
    float start = 0.05 + 1.15 * panelUnit(panelHash(event ^ 0x1234567u));
    float dur = 0.08 + 0.17 * panelUnit(panelHash(event ^ 0x89abcdefu));
    float age = seconds - float(slot) * kGlitchSlot - start;
    if (age <= 0.0 || age >= dur) return g;
    g.on = true;
    g.u = age / dur;
    g.kind = panelHash(event ^ 0x31415926u) % 4u;
    g.lane = panelHash(event ^ 0x27182818u);
    return g;
}

// Living colour change: seeded per-emitter delay/duration (mirror of emitterTransition in
// src/render/panel_alive.cpp). ~80 % of emitters finish within 120 ms, a lagging tail takes
// 2-4x longer and a very few lazy ones drift in over 0.4-0.6 s.
vec2 emitterTiming(uint seed16, vec2 id) {
    uint h = panelHash(seed16 ^ (uint(id.x) * 0x1f3d5b79u) ^ (uint(id.y) * 0x9e3779b1u) ^
                       0x7a3c5e91u);
    float cls = panelUnit(h);
    float a = panelUnit(panelHash(h ^ 0x85ebca6bu));
    float b = panelUnit(panelHash(h ^ 0xc2b2ae35u));
    if (cls < 0.80) return vec2(0.040 * a, 0.040 + 0.040 * b);
    if (cls < 0.98) return vec2(0.060 + 0.100 * a, 0.120 + 0.200 * b);
    return vec2(0.100 + 0.100 * a, 0.300 + 0.100 * b);
}

// One emitter mask for a given pitch coordinate, filtered like the original.
float emitterMask(vec2 pitch, vec2 footprint, float undersampled) {
    vec2 d = abs(fract(pitch) - vec2(0.5));
    vec2 e = vec2(1.0) - smoothstep(vec2(0.36) - footprint * 0.5,
                                    vec2(0.36) + footprint * 0.5, d);
    return mix(e.x * e.y, 0.72 * 0.72, undersampled);
}

// A 4x4 ordered-dither threshold in [0, 1), for the hologram's dissolve (M23.10 section 5).
float bayer4(vec2 p) {
    const float m[16] = float[16](0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0,
                                  3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);
    ivec2 q = ivec2(p) & 3;
    return (m[q.y * 4 + q.x] + 0.5) / 16.0;
}

struct Light { vec4 posRadius; vec4 colorIntensity; vec4 dirCone; };
layout(std140, set = 0, binding = 1) uniform LightBlock {
    vec4 header;
    vec4 softCos[3];
    Light lights[12];
    vec4 implant;
} lightBuf;

// M23.4/M24.3's shared hologram light. Material 4 uses it for the lab's figures; the
// adjacent projections (material 9) feed cell-local height into the same raster, rim and
// descending scan instead of inventing a second hologram style (M26.7b).
struct HologramShade {
    vec3 rgb;
    vec3 emission;
    vec3 base;
    float face;
    float lines;
    float scan;
};
HologramShade hologramLight(vec3 colour, vec3 n, float height, float jitter,
                            float jitterStep, float seconds) {
    vec3 viewDir = normalize(push.eyePos.xyz - fragWorld);
    vec3 coolKey = normalize(vec3(0.35, 0.6, 0.72));
    float face = max(dot(n, coolKey), 0.0);
    float rim = pow(1.0 - max(dot(n, viewDir), 0.0), 3.0);
    float lineCoord = height * 28.0;
    float footprint = fwidth(lineCoord);
    float lines = 0.5 + 0.5 * cos(lineCoord * 6.2831853);
    lines = mix(lines, 0.5, smoothstep(0.25, 1.0, footprint));
    float centre = 1.08 - 1.16 * fract(seconds / 4.0) + jitter * 0.25 * jitterStep;
    float scan = 1.0 - smoothstep(0.0, 0.055, abs(height - centre));
    vec3 emission = mix(colour, push.material.rgb, 0.20);
    float luminance = dot(colour, vec3(0.2126, 0.7152, 0.0722));
    vec3 base = mix(colour, vec3(luminance), 0.35);
    vec3 rgb = base * (0.86 + 0.16 * face) * (0.92 + 0.08 * lines) +
               emission * (0.12 * rim + 0.16 * scan);
    return HologramShade(rgb, emission, base, face, lines, scan);
}

// The same light model with a tunable raster, for the copies (M26.7b review): `raster` is
// (lines per unit height, scan half width, scan gain, unused) and `lineMix` the (floor,
// gain) of the shade the lines cut. A copy's cell is seen at play scale, a few dozen pixels
// tall, where the lab's 28 lines at 8% would alias away, so its raster is coarse and deep.
// `hologramLight` below keeps its constants literally, so the lab's output stays
// byte-identical (a uniform in place of a constant moves rounding by one level).
HologramShade copyHologramLight(vec3 colour, vec3 n, float height, float jitter,
                                float jitterStep, float seconds, vec4 raster,
                                vec2 lineMix) {
    vec3 viewDir = normalize(push.eyePos.xyz - fragWorld);
    vec3 coolKey = normalize(vec3(0.35, 0.6, 0.72));
    float face = max(dot(n, coolKey), 0.0);
    float rim = pow(1.0 - max(dot(n, viewDir), 0.0), 3.0);
    float lineCoord = height * raster.x;
    float footprint = fwidth(lineCoord);
    float lines = 0.5 + 0.5 * cos(lineCoord * 6.2831853);
    lines = mix(lines, 0.5, smoothstep(0.35, 1.0, footprint));
    float centre = 1.08 - 1.16 * fract(seconds / 4.0) + jitter * 0.25 * jitterStep;
    float scan = 1.0 - smoothstep(0.0, raster.y, abs(height - centre));
    vec3 emission = mix(colour, push.material.rgb, 0.20);
    float luminance = dot(colour, vec3(0.2126, 0.7152, 0.0722));
    vec3 base = mix(colour, vec3(luminance), 0.35);
    vec3 rgb = base * (0.86 + 0.16 * face) * (lineMix.x + lineMix.y * lines) +
               emission * (0.12 * rim + raster.z * scan);
    return HologramShade(rgb, emission, base, face, lines, scan);
}

void main() {
    int matId = int(fragMaterial);
    float glassAlpha = -1.0;  // >= 0 only for a lab part of see-through glass (M27 item 2)
    uint fxIndex = uint(fragFx.x);
    if (fxIndex >= uint(fxBuf.g1.w)) fxIndex = 0u;  // g1.w = records written
    const CellFx fx = fxBuf.cells[fxIndex];
    const bool isPiece = fragFx.y > 0.5;
    // A completed calm shutdown must remove every fragment, on every piece material.
    if (isPiece && fx.c.x <= 0.0) discard;
    // A piece is revealed from its foot up; whatever is above the reveal height is not
    // there yet.
    if (isPiece && fx.a.z < 1.0 && fragHeight >= fx.a.z) discard;
    // A lab part between the eye and the board fades by screen door (M24.5); its settled
    // colour-transition marker carries the cut below -1.5. Nothing else sets it.
    if (fragPanelPrev.w < -1.5 && bayer4(gl_FragCoord.xy) < -2.0 - fragPanelPrev.w) discard;
    float matVar = fragMaterial - float(matId);
    // Two-sided: turn the normal toward the viewer before lighting, so a fragment on
    // either side of the surface is shaded the same.
    vec3 n = normalize(fragNormal);
    if (dot(n, push.eyePos.xyz - fragWorld) < 0.0) n = -n;
    float lambert = max(dot(n, normalize(-push.lightDir.xyz)), 0.0);

    // A warm key and a cool fill, so vertical faces stay distinct from horizontal ones
    // without going black.
    vec3 warm = vec3(1.06, 0.96, 0.84);
    vec3 cool = vec3(0.80, 0.85, 1.00);
    vec3 shade = mix(cool * 0.52, warm, lambert);
    shade *= lightBuf.header.y;

    // Pieces darken slightly toward the foot: a tall piece should read as standing on
    // the board rather than floating above a flat blob.
    shade *= mix(0.80, 1.06, clamp(fragHeight, 0.0, 1.0));

    vec3 rgb = fragColor.rgb * shade;
    // A lab part's authored ambient occlusion (M24.8): darker toward its foot. The board's
    // own instances carry 0 here, which makes the factor exactly 1.
    if (matId == 0 || matId == 1 || matId == 3)
        rgb *= mix(1.0 - 0.5 * fragPanelSignal.y, 1.0, smoothstep(0.0, 0.6, clamp(fragHeight, 0.0, 1.0)));
    int lightCount = min(int(lightBuf.header.x + 0.5), 12);
    if (lightCount > 0 && (matId == 0 || matId == 1 || matId == 2 || matId == 3 || matId == 6)) {
        vec3 sum = vec3(0.0);
        vec3 toEye = normalize(push.eyePos.xyz - fragWorld);
        for (int i = 0; i < lightCount; ++i) {
            Light L = lightBuf.lights[i];
            vec3 d = L.posRadius.xyz - fragWorld;
            float dist = length(d);
            vec3 l = d / max(dist, 1e-4);
            float dm = dist * lightBuf.header.z;
            float x = dm / L.posRadius.w;
            float win = clamp(1.0 - x*x*x*x, 0.0, 1.0);
            float att = win * win / (dm * dm + 0.25);
            if (L.dirCone.w > -1.5) {
                float cosA = dot(-l, L.dirCone.xyz);
                float soft = lightBuf.softCos[i / 4][i % 4];
                att *= soft == L.dirCone.w ? step(L.dirCone.w, cosA) : smoothstep(soft, L.dirCone.w, cosA);
            }
            float ndl = max(dot(n, l), 0.0);
            vec3 h = normalize(l + toEye);
            float spec = pow(max(dot(n, h), 0.0), 32.0) * 0.25;
            sum += L.colorIntensity.rgb * L.colorIntensity.w * att * (ndl + spec);
        }
        rgb += fragColor.rgb * sum;
    }
    // Evaluate footprints before material/face branches so derivatives remain defined.
    vec2 panelPitch = fragPanel.xy * 24.0;
    vec2 panelFootprint = max(fwidth(panelPitch), vec2(0.0001));

    if (matId == 2 || matId == 6) {
        rgb *= woodFactor(fragObject, matVar, matId == 6);
        vec3 toEye = normalize(push.eyePos.xyz - fragWorld);
        vec3 halfV = normalize(normalize(-push.lightDir.xyz) + toEye);
        float spec = pow(max(dot(n, halfV), 0.0), kVarnishPower);
        rgb += vec3(1.00, 0.93, 0.82) * spec * (matId == 6 ? kVarnishPiece : kVarnishBoard);
    }

    if (matId == 3) {
        vec3 viewDir = normalize(push.eyePos.xyz - fragWorld);
        float fresnel = pow(1.0 - max(dot(n, viewDir), 0.0), 3.0);
        float glassShade = 0.55 + 0.28 * max(dot(n, vec3(-0.25, 0.5, 0.82)), 0.0);
        rgb = fragColor.rgb * glassShade + push.material.rgb * fresnel * 0.38;
        // A narrow, luminous bevel between glass panels, never a bright solid slab.
        float edge = max(abs(fragLocal.x), abs(fragLocal.y));
        float grid = smoothstep(0.445, 0.46, edge);
        rgb += push.material.rgb * grid * 0.08;
        // A lab part of glass (the sub-flag): mostly clear, a faint tint, and the rim and
        // the bevel catch the light - what is behind it stays visible through it.
        if (matVar > 0.25) glassAlpha = clamp(0.16 + 0.5 * fresnel + 0.2 * grid, 0.0, 0.85);
    }

    if (matId == 4) {
        float height = clamp(fragHeight, 0.0, 1.0);
        // After the game ends (M23.10 section 5) a hologram loses opacity: the opaque pass
        // has no alpha, so its raster lines drop out instead - the way a failing
        // projection fails - and what is left is dimmer. The scan jitters while it
        // destabilises. The handoff ghost below is the same kind of partial projection.
        // Projector-only flag: neutral-FX capture flourishes must keep their old blend.
        const bool projector = fragPanelSignal.z < -0.5;
        const float opacity = projector ? fragColor.a : (isPiece ? fx.c.x : 1.0);
        if (projector && opacity <= 0.0) discard;
        const float jitter = isPiece ? fx.c.y : 0.0;
        float jitterStep = 0.0;
        if (jitter > 0.0) {
            jitterStep = panelUnit(panelHash(uint(floor(push.visual.x * 24.0)) ^ 0x51ed270bu)) - 0.5;
            height = clamp(height + jitter * 0.03 * jitterStep, 0.0, 1.0);
        }
        if (opacity < 0.999) {
            float raw = 0.5 + 0.5 * cos(height * 28.0 * 6.2831853);
            float k = mix(raw, bayer4(gl_FragCoord.xy), smoothstep(0.25, 1.0, fwidth(height * 28.0)));
            // Tile caps have constant mesh height; use screen coverage for their
            // opacity so a half-alpha face cannot remain completely opaque.
            if (projector) {
                if (bayer4(gl_FragCoord.xy) < 1.0 - opacity) discard;
            } else if (k < (1.0 - opacity) * 0.9) discard;
        }
        const HologramShade holo =
            hologramLight(fragColor.rgb, n, height, jitter, jitterStep, push.visual.x);
        rgb = holo.rgb;
        const vec3 emission = holo.emission;
        const vec3 base = holo.base;
        const float face = holo.face;
        const float lines = holo.lines;
        const float scan = holo.scan;
        // A projector-handoff copy (M23.9 D): `fragPanelSignal.w` is its scan dominance.
        // A partial projection is mostly the moving scan line and faint raster, not a
        // solid figure; only the destination resolves (w -> 0).
        float ghost = clamp(fragPanelSignal.w, 0.0, 1.0);
        vec3 scanOnly = emission * (0.10 + 0.50 * lines * lines + 0.90 * scan) +
                        base * 0.10 * (0.5 + 0.5 * face);
        rgb = mix(rgb, scanOnly, ghost);
        if (isPiece) rgb *= fx.c.z * mix(0.65, 1.0, opacity);
    }

    if (matId == 7) {
        float seconds = push.visual.x;
        float intensity = clamp(push.visual.y, 0.0, 1.0);
        vec2 puv = fragPanel.xy;
        float undersampled = smoothstep(0.35, 0.65,
                                         max(panelFootprint.x, panelFootprint.y));
        vec2 border = min(puv, vec2(1.0) - puv);
        float face = smoothstep(0.0, 0.018, min(border.x, border.y));
        bool lit = fragPanel.z >= 0.5;
        bool alive = lit && fragPanelSignal.x > 0.0;
        uint seed16 = alive ? uint(floor(fragPanelSignal.x * 65536.0 + 0.5)) : 0u;
        float weightRaw = fragPanelSignal.z;
        float weight = clamp(abs(weightRaw), 0.0, 1.0);
        bool cue = weightRaw < 0.0;  // a gameplay colour is shown: no glitches here
        // No ambient interference until a cell has been on for 0.3 s, and none before it.
        const bool quiet = !isPiece && ((fx.c.w >= 0.0 && fx.c.w < 0.3) || fx.c.w < -1.5);

        vec2 pitch = panelPitch;
        Glitch glitch = Glitch(false, 0.0, 0u, 0u);
        if (alive && intensity >= 0.5 && !cue && !quiet && undersampled < 0.5)
            glitch = panelGlitch(seed16, seconds, push.visual.z);
        // A forced burst (the power-down's wave front, the power-up's sparkle) and the check
        // ripple are driven by the effect record rather than the random schedule; the
        // gameplay cues are exempt from both.
        const float forced = (!isPiece && !cue && alive && undersampled < 0.5) ? fx.b.w : 0.0;
        const float ripple = (!isPiece && !cue) ? fx.b.x : 0.0;
        if (forced > 0.0) {
            glitch.on = true;
            glitch.u = 0.5;
            glitch.kind = panelHash(seed16 ^ 0x2545f491u) % 3u;
            glitch.lane = panelHash(seed16 ^ 0x6a09e667u);
        }
        float rowIndex = floor(panelPitch.y);
        float glitchRow = float(glitch.lane % 22u) + 1.0;
        float glitchWave = forced > 0.0 ? forced : sin(3.14159265 * glitch.u);
        float shift = 0.0;
        if (ripple > 0.0) {
            // The wavefront sweeps the emitter rows across the cell, three at a time.
            float band = floor((fx.b.y * 0.5 + 0.5) * 20.0) + 1.0;
            if (rowIndex >= band && rowIndex < band + 3.0)
                shift += ((seed16 >> 3) % 2u == 0u ? 1.0 : -1.0) * kRowShiftMax * ripple;
        }
        if (glitch.on && glitch.kind == 0u &&
            rowIndex >= glitchRow && rowIndex < glitchRow + 3.0)
            shift = ((glitch.lane >> 8) % 2u == 0u ? 1.0 : -1.0) * kRowShiftMax * glitchWave;
        if (glitch.on && glitch.kind == 1u && rowIndex == glitchRow)
            shift = ((glitch.lane >> 8) % 2u == 0u ? 2.0 : -2.0) * glitchWave;
        pitch.x += shift;

        // Emission (A): only emitter centres carry it; the gaps between them stay dark.
        // `emitAmt` follows the cell colour's luminance, so light squares and bright
        // gameplay colours emit and a dark square stays a dark square.
        vec3 cellCol = fragColor.rgb;
        float landing = 0.0;
        // Boot (M23.10 section 3): a powering-on cell comes up from dark through the same
        // per-emitter transition a colour change uses.
        vec4 prevState = fragPanelPrev;
        if (!isPiece && fx.c.w >= 0.0) prevState = vec4(fragColor.rgb * 0.08, fx.c.w);
        if (alive && prevState.w >= 0.0) {
            float age = prevState.w;
            float x;
            if (undersampled > 0.5) {
                x = clamp((age - 0.02) / 0.06, 0.0, 1.0);
            } else {
                vec2 t = emitterTiming(seed16, floor(pitch));
                x = clamp((age - t.x) / t.y, 0.0, 1.0);
            }
            float p = x * x * (3.0 - 2.0 * x);
            cellCol = mix(prevState.rgb, fragColor.rgb, p);
            // A slight brightness overshoot as an emitter lands.
            landing = 0.10 * sin(3.14159265 * clamp((x - 0.55) / 0.45, 0.0, 1.0)) * intensity;
        }
        float lum = dot(cellCol, vec3(0.2126, 0.7152, 0.0722));
        float emitAmt = smoothstep(0.115, 0.155, lum);
        vec3 mask = vec3(emitterMask(pitch, panelFootprint, undersampled));
        if (glitch.on && glitch.kind == 2u) {
            float d = kChannelShiftMax * glitchWave;
            mask.r = emitterMask(pitch + vec2(d, 0.0), panelFootprint, undersampled);
            mask.b = emitterMask(pitch - vec2(d, 0.0), panelFootprint, undersampled);
        }
        // Sub-pixel bleed: brightest at the emitter centre, falling off inside it. The
        // radial profile collapses to its mean once the emitters are undersampled.
        float radial = 1.0 - smoothstep(0.0, 0.42, length(fract(pitch) - vec2(0.5)));
        radial = mix(radial, 0.45, undersampled);
        float gapLevel = mix(0.82, 0.16, emitAmt);
        // HDR scene (push.visual.w): the centre's gain is raised, but capped so the
        // brightest channel peaks near kEmitterHdrCap whatever the cell colour; only
        // the emitter dots then exceed the bloom threshold, never a whole square.
        float peak = 4.60;
        if (push.visual.w > 0.5) {
            float brightest = max(max(cellCol.r, cellCol.g), max(cellCol.b, 0.05));
            peak = min(4.60 * kEmitterHdrGain, max(kEmitterHdrCap / brightest - 1.0, 0.0));
        }
        float emitterLevel = mix(1.04, 1.00 + peak * radial, emitAmt);
        vec3 level = mix(vec3(gapLevel), vec3(emitterLevel), mask);
        // The restrained glow: emitters lift their own face a little, falling off to the
        // border. An in-shader approximation; no extra pass and no screen-wide bloom.
        level += vec3(0.06 * emitAmt * face);
        rgb = cellCol * level * (1.0 + landing) * mix(0.58, 1.0, face);
        if (!lit) rgb = fragColor.rgb * 0.55;
        // Boot / power-down light level, on the cell only (the piece on it has its own).
        if (!isPiece) rgb *= fx.a.x * fx.a.y;
        if (ripple > 0.0 || fx.b.z > 0.0) {
            // The check ripple (M23.10 section 4): the light dips as the front arrives and
            // recovers behind it, and the cell leans toward the check colour.
            if (!cue) {
                rgb *= 1.0 + 0.25 * fx.b.x * sin(3.14159265 * fx.b.y);
                vec3 lean = fxBuf.g1.rgb * (0.35 + 1.6 * dot(rgb, vec3(0.3333)));
                rgb = mix(rgb, lean, fx.b.z);
            }
        }

        if (alive) {
            // Breathing: a slow per-cell variation. Periods are 120 / k seconds, so the
            // clock wrap is continuous.
            float k = 8.0 + float(panelHash(seed16 ^ 0x3c6ef372u) % 8u);
            float phase = panelUnit(panelHash(seed16 ^ 0xa54ff53au));
            float breath = sin(6.2831853 * (seconds * k / 120.0 + phase));
            float lumMul = 1.0 + kBreathBound * breath * intensity;
            // Refresh sweep: one faint front, every 24 s, over the panel field in world
            // space with a row raster inside it.
            float sweepT = clamp(fract(seconds / 24.0) / 0.125, 0.0, 1.0);
            float front = -16.0 + 32.0 * sweepT;
            float dSweep = dot(fragWorld.xy, vec2(0.6, 0.8)) - front;
            float sweepBand = exp(-dSweep * dSweep / 1.4) * step(0.0001, sweepT) *
                              step(sweepT, 0.9999);
            float raster = 0.6 + 0.4 * (0.5 + 0.5 * cos(panelPitch.y * 6.2831853));
            raster = mix(raster, 0.8, undersampled);
            lumMul += kSweepBound * sweepBand * raster * intensity;
            // Wandering emitter faults (mirror of emitterFault in panel_alive.cpp): about
            // one cell in six has up to two, each living 8-60 s, fading in and out and
            // then reappearing elsewhere; blinkers blink ~1-3 times a second.
            if (intensity >= 0.5 && !quiet && panelHash(seed16 ^ 0x1b873593u) % 6u == 0u &&
                undersampled < 0.5) {
                const uint kPeriods[9] = uint[9](8u, 10u, 12u, 15u, 20u, 24u, 30u, 40u, 60u);
                for (uint slot = 0u; slot < 2u; ++slot) {
                    uint fh = panelHash(seed16 * 0x2c1b3c6du ^ slot * 0x297a2d39u ^ 0x6a09e667u);
                    uint period = kPeriods[fh % 9u];
                    float pf = float(period);
                    float fx = seconds + pf * panelUnit(panelHash(fh ^ 0x1111u));
                    float raw = floor(fx / pf);
                    uint epoch = uint(raw) % (120u / period);
                    float phase = fx / pf - raw;
                    uint e = panelHash(fh ^ (epoch * 0x9e3779b9u) ^ 0x5bd1e995u);
                    if (e % 3u != 0u) continue;
                    vec2 which = vec2(float(2u + (e >> 4) % 20u), float(2u + (e >> 12) % 20u));
                    if (!all(equal(floor(panelPitch), which))) continue;
                    uint kind = (e >> 20) % 3u;
                    float w = phase / 0.7;
                    float env = w >= 1.0 ? 0.0 : smoothstep(0.0, 0.15, w) * (1.0 - smoothstep(0.85, 1.0, w));
                    float level = kind == 0u ? 0.12 : 1.7;
                    if (kind == 2u) {
                        uint r = panelHash(uint(floor(seconds * 6.0)) ^ e);
                        level = r % 4u == 0u ? 0.12 : (r % 9u == 0u ? 1.6 : 1.0);
                        if (intensity < 0.5) level = 1.0;  // calm: no motion
                    }
                    lumMul *= mix(1.0, level, env);
                }
            }
            rgb *= mix(1.0, lumMul, face);
            // The existing sparse interference strip and the LCD settling response.
            float strip = panelInterference(puv, seed16, seconds);
            float settle = clamp(fragPanelSignal.y, -0.04, 0.04);
            rgb *= 1.0 + (strip + settle) * clamp(weight, 0.0, 1.0) * face *
                         (1.0 - undersampled) * (quiet ? 0.0 : 1.0);
            if (glitch.on) {
                if (glitch.kind == 1u) {
                    // The tear's own row runs brighter across the whole cell.
                    float bright = rowIndex == glitchRow ? 0.40 * glitchWave : 0.0;
                    rgb *= 1.0 + bright * face;
                } else if (glitch.kind == 3u) {
                    // Dropout: dark for the first half, then the panel settles back.
                    float dip = glitch.u < 0.5 ? kDropoutFloor
                                   : mix(kDropoutFloor, 1.0, smoothstep(0.5, 1.0, glitch.u));
                    rgb *= mix(1.0, dip, face);
                }
            }
        }
        // Projector base (D): a faint standing footprint, warm and neutral, and the
        // heat-up ahead of a handoff. Its own channel, never the colour response.
        // The standing footprint belongs to the piece, so it arrives with the piece; boot
        // adds its own heat-up on top.
        float heat = clamp(fragPanelSignal.w, 0.0, 1.0);
        heat = max(heat * smoothstep(0.0, 0.25, fx.a.z) * fx.c.x, fx.a.w);
        if (lit && heat > 0.0) {
            // A neutral warm-white glow concentrated under the piece's base - never a cell
            // fill, so it cannot be read as a move cue.
            float dc = length(puv - vec2(0.5));
            float radius = 0.17 + 0.11 * heat;
            float disc = 1.0 - smoothstep(radius * 0.30, radius, dc);
            float lattice = mix(0.45 + 0.55 * mask.g, 0.75, undersampled);
            vec3 warmWhite = vec3(1.0, 0.90, 0.72);
            rgb += warmWhite * (0.45 * heat * disc * disc * lattice) * face;
        }
    }

    // Other materials take the cell's light level too (boot and power-down on a plain
    // board); the LED panel applied it above, inside its own emitter model.
    if (matId != 7 && !isPiece) rgb *= fx.a.x * fx.a.y;
    // The reveal's leading scan band, twice the brightness of the hologram's own scan
    // line (M23.10 section 3).
    if (isPiece && fx.a.z > 0.0 && fx.a.z < 1.0) {
        float band = 1.0 - smoothstep(0.0, 0.07, abs(fragHeight - fx.a.z));
        rgb += push.material.rgb * (0.64 * band);
    }

    if (matId == 5) {
        rgb = fragColor.rgb * push.material.a;
    }

    if (matId == 9) {
        // M26.7b the adjacent projection is the same hologram vocabulary as material 4,
        // adapted to a cell's UV as well as a figure's foot-to-crown height. I(d) has
        // already scaled fragColor's emission and alpha, so the raster, rim, fringe and
        // noise all inherit it. Calm keeps the static raster/rim but stops drift/flicker.
        const float intensity = clamp(push.visual.y, 0.0, 1.0);
        const float seconds = intensity >= 0.5 ? push.visual.x : 0.0;
        const float localHeight = isPiece ? clamp(fragHeight, 0.0, 1.0)
                                          : clamp(fragPanel.y, 0.0, 1.0);
        const float height = fract(localHeight + seconds * 0.035);
        // Four raster lines to a cell (a piece: eight to its height), deep, with a wide
        // scan band: at play scale a cell is ~20-60 px tall and the lab's 28 lines at 8%
        // fade to a flat fill. Each pixel period stays above two pixels.
        const vec4 raster = isPiece ? vec4(8.0, 0.10, 0.34, 0.0) : vec4(4.0, 0.12, 0.40, 0.0);
        const vec2 lineMix = isPiece ? vec2(0.70, 0.30) : vec2(0.66, 0.34);
        const HologramShade holo = copyHologramLight(fragColor.rgb, n, height, 0.0, 0.0,
                                                     seconds, raster, lineMix);
        rgb = holo.rgb;
        if (!isPiece) {
            // A fresnel-like cell rim, in cell-local UV rather than a painted plinth.
            const vec2 border = min(fragPanel.xy, vec2(1.0) - fragPanel.xy);
            const float rim = 1.0 - smoothstep(0.025, 0.13, min(border.x, border.y));
            rgb += fragColor.rgb * (0.55 * rim);
            // The raster as light as well as shade: on a dark theme (manifold) a copy's
            // base is dim, and a shade of it alone would not read at play scale.
            rgb += fragColor.rgb * (0.40 * holo.lines);
            // A slight chromatic fringe on the raster; never enough to change a cue's hue.
            rgb.r *= 1.0 + 0.035 * holo.lines;
            rgb.b *= 1.0 + 0.035 * (1.0 - holo.lines);
            // The same check colour event as the source cell, without the LED hardware's
            // emitter-grid animation.
            // The light the copy emits is already scaled by its own strength (the alpha), so
            // the check colour it leans toward is too: the wave fades with the projector.
            if (fx.b.z > 0.0) rgb = mix(rgb, fxBuf.g1.rgb * fragColor.a, fx.b.z);
        } else {
            rgb *= fx.c.z;
        }
        const float noise = valueNoise(vec3(fragPanel.xy * 7.0, seconds * 0.55));
        rgb *= 1.0 + intensity * 0.035 * (noise - 0.5);
    }

    // A mirror face is polished metal rather than a painted band: a tight specular
    // highlight and a faint rim, so bright white reads as silvered glass. The view
    // direction is fixed because the board is looked at from above the frame; it is
    // enough to catch the light as the face turns.
    if (matId == 1) {
        vec3 toLight = normalize(-push.lightDir.xyz);
        vec3 toView = normalize(vec3(0.0, 0.42, 1.0));
        vec3 halfV = normalize(toLight + toView);
        float spec = pow(max(dot(n, halfV), 0.0), 64.0);
        float rim = pow(1.0 - max(dot(n, toView), 0.0), 3.0);
        rgb = rgb * 0.92 + vec3(0.9) * spec + vec3(0.35) * rim;
    }

    // A seam edge: the cell's side is glued to somewhere else on the board. Drawn only
    // on the sides the geometry actually identified, so a player can pair the two edges
    // by eye rather than being told the whole cell is special.
    if (fragEdge.a > 0.0 && n.z > 0.35) {
        vec2 inset = clamp(fragEdgeInset, vec2(0.0), vec2(0.49));
        bool onEdge =
            (maskHas(fragEdgeMask, 0) && fragLocal.x < -inset.x) ||
            (maskHas(fragEdgeMask, 1) && fragLocal.x >  inset.x) ||
            (maskHas(fragEdgeMask, 2) && fragLocal.y < -inset.y) ||
            (maskHas(fragEdgeMask, 3) && fragLocal.y >  inset.y) ||
            // The sides of the box always take the rim, which is what gives the board's
            // plinth a lit edge you can see from a low angle.
            (fragEdgeMask >= 15.0 && n.z < 0.35);
        if (onEdge) {
            float reach = max(abs(fragLocal.x) - inset.x, abs(fragLocal.y) - inset.y);
            float glow = clamp(reach / max(0.5 - min(inset.x, inset.y), 0.001), 0.0, 1.0);
            // The lit bezel draws on around the perimeter at boot (M23.10 section 3):
            // from the near-left corner, clockwise.
            float bezel = 1.0;
            if (matId == 3 && fragEdgeMask >= 15.0 && fxBuf.g0.x < 1.0) {
                float s = fract((atan(fragLocal.y, fragLocal.x) + 2.3561945) / 6.2831853);
                bezel = 1.0 - smoothstep(fxBuf.g0.x - 0.02, fxBuf.g0.x + 0.02, s);
            }
            rgb = mix(rgb, fragEdge.rgb, clamp(0.30 + 0.55 * glow, 0.0, 1.0) * bezel);
            // The board's lit bezel (M23.9 B): the plinth's rim on an emitting board glows.
            if (matId == 3 && fragEdgeMask >= 15.0) rgb += fragEdge.rgb * (0.55 * bezel);
        }
    }

    if (matId == 8) {
        vec3 v = normalize(fragWorld - push.eyePos.xyz);
        vec3 sky = vec3(0.010, 0.012, 0.022);
        for (int o = 0; o < 3; ++o) {
            float scale = 140.0 * pow(2.1, float(o));
            vec3 p = v * scale;
            vec3 cell = floor(p);
            float h = hash13(cell + float(o) * 17.0);
            if (h > 0.985) {
                vec3 c = cell + 0.5 + 0.35 * (vec3(hash13(cell + 1.3), hash13(cell + 2.7), hash13(cell + 4.1)) - 0.5);
                float dd = length(p - c);
                float tw = 0.75 + 0.25 * sin(push.visual.x * (1.0 + 3.0 * h) + h * 40.0);
                sky += vec3(0.85, 0.9, 1.0) * smoothstep(0.22, 0.0, dd) * (h - 0.985) * 60.0 * tw;
            }
        }
        sky += vec3(0.05, 0.03, 0.02) * smoothstep(0.2, -0.3, v.y);
        rgb = sky;
    }
    float sal = fragPanelSignal.z;
    if (sal > 0.0 && (matId == 0 || matId == 1 || matId == 2 || matId == 3 || matId == 6)) {
        float rim = pow(1.0 - abs(dot(n, normalize(push.eyePos.xyz - fragWorld))), 3.0);
        rgb = mix(rgb, rgb * 1.25, 0.5 * sal);
        rgb += lightBuf.implant.rgb * (0.10 + 0.55 * rim) * sal;
    }
    // The slab skin's membrane (M24.5b), last so every other fragment is shaded exactly as
    // before: matte with the 0.5 sub-flag (matte's fraction is otherwise unused).
    // Its stretched bridges glow faintly in the LED colour (the theme's ember,
    // push.material), the strength in the heat channel, modulated along the files by a
    // serpentine, and powered with its cell.
    if (matId == 0 && matVar > 0.25 && matVar < 0.75) {
        float serpentine = 0.5 + 0.5 * sin(40.0 * fragPanel.y);
        rgb += push.material.rgb * clamp(fragPanelSignal.w, 0.0, 1.0) * serpentine *
               fx.a.x * fx.a.y;
    }
    outColor = vec4(rgb, glassAlpha >= 0.0 ? glassAlpha * fragColor.a : fragColor.a);
}
