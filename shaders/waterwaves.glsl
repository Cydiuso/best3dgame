// Wind waves of the pond, shared by water.vert (height) and water.frag (gradient -> normal). Needs common.glsl.
//
// Eight wave trains, roughly in the wind direction (scattered up to ±30°), from 2.6 m to 0.33 m wavelength; each runs
// as fast as water waves of its length run (deep water: ω² = g·k). With the wind the waves grow (steeper), and longer
// ones join; a gust roughens its patch. Deliberately restrained: on a pond of 25 m the wind hardly has a run-up (fetch)
// – even in a storm only ripples and short waves of a few centimeters, no breakers. The frequencies stay fixed, only
// the heights change – otherwise the waves would jump when the wind turns or freshens.
//
// p: position (world, m), q: position relative to the pond center (the phases begin there – if the wind turns, the
// waves hardly move), minLength: leave out shorter trains (the grid of the vertex shader cannot represent them).
// footprint: width of a pixel on the water (m, 0 = no matter). A train shorter than a few pixels is faded out –
// otherwise every pixel hits a different spot of the wave and the water flickers in the distance (aliasing).
struct WaterWaves {
    float height; // m above the water level
    vec2  grad;   // gradient (dh/dx, dh/dz)
    vec2  shift;  // horizontal displacement (m): crests move together, get sharper (Gerstner)
    float crest;  // how far up on a crest, about -1..1 (foam)
};

const float kWaveLength[8] = float[8](2.6, 1.9, 1.4, 1.05, 0.8, 0.6, 0.45, 0.33);
const float kWaveTurn[8] = float[8](0.0, -0.35, 0.3, -0.15, 0.5, -0.5, 0.2, -0.3);
const float kWavePhase[8] = float[8](0.0, 2.1, 4.4, 1.3, 5.6, 3.2, 0.7, 4.9);

WaterWaves waterWaves(vec2 p, vec2 q, float t, float minLength, float footprint) {
    // Gusts roughen the water only moderately: very unevenly roughened patches would look like spots from afar
    float local = light.wind.z * (0.8 + 0.4 * windGust(p));
    vec2 along = windDir(p), across = vec2(-along.y, along.x);
    float longest = mix(0.6, 1.5, smoothstep(0.2, 1.2, local)); // weak wind: only short ripples
    WaterWaves w = WaterWaves(0.0, vec2(0.0), vec2(0.0), 0.0);
    float weightSum = 1e-4;
    for (int i = 0; i < 8; ++i) {
        float len = kWaveLength[i];
        float fade = (1.0 - smoothstep(longest * 0.7, longest * 1.2, len))
                   * smoothstep(3.0, 8.0, len / max(footprint, 1e-4)); // at least ~8 pixels per wavelength
        if (fade <= 0.0 || len < minLength) continue;
        float k = 6.2831853 / len;
        float omega = sqrt(9.81 * k);
        vec2 d = cos(kWaveTurn[i]) * along + sin(kWaveTurn[i]) * across;
        float phase = k * dot(d, q) - omega * t + kWavePhase[i];
        // Stronger or weaker in patches (noise ~3 wavelengths large, drifts along): otherwise uniform, long wave bands
        // would run over the whole pond – a sheltered pond ripples irregularly
        float spots = latticeNoise(q / (len * 3.0) + vec2(float(i) * 7.3, float(i) * 3.1) - along * (t * 0.15 / len));
        float steep = local * 0.065 * fade * (0.25 + 1.5 * spots * spots); // steepness A·k of this train
        float s = sin(phase), c = cos(phase);
        w.height += steep / k * s;
        w.grad += d * (steep * c);
        w.shift -= d * (0.35 * steep / k * c);
        w.crest += fade * s;
        weightSum += fade;
    }
    w.crest /= sqrt(weightSum * 4.0); // roughly to -1..1
    return w;
}
