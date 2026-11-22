// Windwellen des Teichs, gemeinsam für water.vert (Höhe) und water.frag (Gefälle -> Normale). Braucht common.glsl.
//
// Acht Wellenzüge, grob in Windrichtung (gestreut bis ±30°), von 2,6 m bis 0,33 m Wellenlänge; jeder läuft so schnell,
// wie Wasserwellen seiner Länge laufen (Tiefwasser: ω² = g·k). Mit dem Wind wachsen die Wellen (steiler), und es
// kommen längere dazu; eine Böe raut ihren Fleck auf. Bewusst zurückhaltend: auf einem Teich von 25 m hat der Wind
// kaum Anlauf (Fetch) – selbst im Sturm nur Kräuseln und kurze Wellen von wenigen Zentimetern, keine Brecher. Die Frequenzen bleiben fest, nur die Höhen ändern sich – sonst
// sprängen die Wellen, wenn der Wind sich dreht oder auffrischt.
//
// p: Ort (Welt, m), q: Ort relativ zur Teichmitte (dort beginnen die Phasen – dreht der Wind, wandern die Wellen kaum),
// minLength: kürzere Züge weglassen (das Gitter des Vertex-Shaders kann sie nicht darstellen).
// footprint: Breite eines Pixels auf dem Wasser (m, 0 = egal). Ein Zug, der kürzer ist als einige Pixel, wird
// ausgeblendet – sonst trifft jedes Pixel eine andere Stelle der Welle und das Wasser flimmert in der Ferne (Aliasing).
struct WaterWaves {
    float height; // m über dem Wasserspiegel
    vec2  grad;   // Gefälle (dh/dx, dh/dz)
    vec2  shift;  // waagrechte Verschiebung (m): Kämme rücken zusammen, werden spitzer (Gerstner)
    float crest;  // wie weit oben auf einem Kamm, etwa -1..1 (Schaum)
};

const float kWaveLength[8] = float[8](2.6, 1.9, 1.4, 1.05, 0.8, 0.6, 0.45, 0.33);
const float kWaveTurn[8] = float[8](0.0, -0.35, 0.3, -0.15, 0.5, -0.5, 0.2, -0.3);
const float kWavePhase[8] = float[8](0.0, 2.1, 4.4, 1.3, 5.6, 3.2, 0.7, 4.9);

WaterWaves waterWaves(vec2 p, vec2 q, float t, float minLength, float footprint) {
    // Böen rauen das Wasser nur mäßig auf: stark ungleich aufgeraute Flecken sähen aus der Ferne wie Flecken aus
    float local = light.wind.z * (0.8 + 0.4 * windGust(p));
    vec2 along = windDir(p), across = vec2(-along.y, along.x);
    float longest = mix(0.6, 1.5, smoothstep(0.2, 1.2, local)); // schwacher Wind: nur kurze Kräuselwellen
    WaterWaves w = WaterWaves(0.0, vec2(0.0), vec2(0.0), 0.0);
    float weightSum = 1e-4;
    for (int i = 0; i < 8; ++i) {
        float len = kWaveLength[i];
        float fade = (1.0 - smoothstep(longest * 0.7, longest * 1.2, len))
                   * smoothstep(3.0, 8.0, len / max(footprint, 1e-4)); // mindestens ~8 Pixel je Wellenlänge
        if (fade <= 0.0 || len < minLength) continue;
        float k = 6.2831853 / len;
        float omega = sqrt(9.81 * k);
        vec2 d = cos(kWaveTurn[i]) * along + sin(kWaveTurn[i]) * across;
        float phase = k * dot(d, q) - omega * t + kWavePhase[i];
        // Fleckweise stärker oder schwächer (Rauschen ~3 Wellenlängen groß, treibt mit): sonst liefen gleichförmige,
        // lange Wellenbänder über den ganzen Teich – ein Waldteich kräuselt sich unregelmäßig
        float spots = latticeNoise(q / (len * 3.0) + vec2(float(i) * 7.3, float(i) * 3.1) - along * (t * 0.15 / len));
        float steep = local * 0.065 * fade * (0.25 + 1.5 * spots * spots); // Steilheit A·k dieses Zugs
        float s = sin(phase), c = cos(phase);
        w.height += steep / k * s;
        w.grad += d * (steep * c);
        w.shift -= d * (0.35 * steep / k * c);
        w.crest += fade * s;
        weightSum += fade;
    }
    w.crest /= sqrt(weightSum * 4.0); // grob auf -1..1
    return w;
}
