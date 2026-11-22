// Gemeinsam für die Wolken-Shader (clouds.frag, cloudcomposite.frag) und lightshafts.frag
// (Sonne hinter Wolke?); vorher muss uNoise (3D-Rauschen) deklariert sein.

// Feines Rauschen, das kleiner als ein Pixel wäre, flimmert (die Rauschtextur hat keine Mipmaps): dann durch seinen
// Mittelwert ersetzen. footprint = Breite eines Pixels dort (m), size = kleinste Form im Rauschen (m)
float detailWeight(float footprint, float size) { return 1.0 - smoothstep(0.5 * size, 1.5 * size, footprint); }

// Markierung in den Wolkenbildern (Durchlässigkeit, sonst 0..1): hier steht etwas vor der Wolkenschicht. Solche Pixel
// zählen beim Hochrechnen weder als altes Bild noch als Nachbar – sonst bliebe dort, wo ein bewegter Baum oder Berg
// gerade Himmel freigibt, kurz ein heller Streifen "ohne Wolke" stehen (Nachbild)
const float kCloudHidden = 2.0;

// Steht vor diesem Pixel etwas (Baum, Gelände), das näher ist als die Wolkenschicht? Dann kann dort keine Wolke zu
// sehen sein – egal, was benachbarte Pixel des kleineren Wolkenbilds oder das Bild des letzten Frames sagen.
// depth = Tiefe der Szene (Reversed-Z, 0 = Himmel), viewDistance = Entfernung entlang der Blickachse (m),
// forward = Blickrichtung der Kamera
bool cloudsHidden(float depth, float viewDistance, vec3 cam, vec3 dir, vec3 forward) {
    if (depth == 0.0) return false;
    float t = viewDistance / max(dot(dir, forward), 0.05); // Entfernung entlang des Strahls
    if (cam.y > kCloudBottom && cam.y < kCloudTop) return false;
    float plane = cam.y < kCloudBottom ? kCloudBottom : kCloudTop;
    float entry = (plane - cam.y) / dir.y;
    return entry <= 0.0 || t < entry;
}

float remap(float x, float a, float b, float c, float d) { return c + (x - a) / (b - a) * (d - c); }

// Wolke an p, Aufbau nach Nubis (Schneider, Guerrilla): weather = Bedeckung dort (cloudWeather).
// x = "Profil": grobe Form, 0 am Rand .. 1 tief innen (danach richtet sich auch das Licht)
// y = Dichte: das Profil, an den Rändern von feinem Rauschen angefressen (footprint < 0: nur das Profil, für Lichtwege)
// Wie schwer die Wolken sind (0..1), nach der Bedeckung: bis etwa halb bedeckt lockere Schönwetterwolken (flach,
// dünn, hell), erst bei viel Bedeckung hohe, dichte Haufenwolken mit dunkler Unterseite
float cloudHeaviness() { return smoothstep(0.45, 0.9, light.clouds.x); }

vec2 cloudDensity(vec3 p, float weather, float footprint) {
    float h = (p.y - kCloudBottom) / (kCloudTop - kCloudBottom);
    // Haufenwolken: flache Unterseite; wie hoch sie sich türmen, hängt an der Bedeckung (dichte Stellen = Türme). Bei
    // schönem Wetter bleiben sie flach (~600-900 m, Cumulus humilis), Türme gibt es erst bei viel Bedeckung
    float towers = weather * weather * mix(0.3, 1.0, cloudHeaviness());
    float top = mix(0.28, 1.0, towers);
    float profileH = smoothstep(0.0, 0.08, h) * (1.0 - smoothstep(top * 0.45, top, h));
    vec3 q = vec3(p.x + light.clouds.y, p.y, p.z + light.clouds.z);
    // Grundform (Perlin-Worley): zusammenhängende Körper mit runden Ausbuchtungen
    float shape = textureLod(uNoise, q * vec3(1.0 / 3200.0, 1.0 / 2600.0, 1.0 / 3200.0), 0.0).g;
    // Bei schönem Wetter zerfällt die Decke in kleinere Einzelwolken (~1 km): feinere Grundform dazugemischt
    float fair = 1.0 - cloudHeaviness();
    if (fair > 0.0) {
        float small = textureLod(uNoise, q * vec3(1.0 / 1200.0, 1.0 / 1000.0, 1.0 / 1200.0) + vec3(0.41, 0.0, 0.17), 0.0).g;
        shape = mix(shape, small, 0.45 * fair);
    }
    float cover = sqrt(weather) * profileH; // auch bei mittlerer Bedeckung dort schon richtige Wolken, nicht nur Fetzen
    // Zum Boden und zur Kuppe hin läuft das Profil weich aus – sonst wären dort glatte Schnittflächen, in die die Erosion
    // nichts fressen kann
    float fade = smoothstep(0.0, 0.12, h) * (1.0 - smoothstep(top * 0.55, top, h));
    // Steigt schnell auf 1: auch kleine Wolken haben einen festen Kern, den die Erosion nicht ganz wegfrisst
    float profile = clamp(remap(shape, 1.0 - cover, 1.0 - cover * 0.6, 0.0, 1.0), 0.0, 1.0) * fade;
    if (profile <= 0.0 || footprint < 0.0) return vec2(profile);
    // Erosion: feines Rauschen frisst sich in die Ränder – Remap(Profil, Rauschen, 1, 0, 1). Oben bauschig: gefressen
    // wird zwischen den Ballen (Wolke wächst); unten fasrig: umgekehrt, gefressen wird in den Ballen (verdunstet)
    // Drei Größen: Bausche von ~100 m, darin kleinere von ~35 m (Blumenkohl), am Rand feine Fasern von ~12 m; in der
    // Ferne jeweils weich ausgeblendet (die feinste nur nah – sonst flimmert sie)
    float coarseBillow = textureLod(uNoise, q / 420.0 + vec3(0.37, 0.11, 0.73), 0.0).r;
    float fineBillow = textureLod(uNoise, q / 150.0 + vec3(0.71, 0.29, 0.53), 0.0).r;
    float wispWeight = detailWeight(footprint, 5.0);
    float wisp = wispWeight > 0.0 ? textureLod(uNoise, q / 52.0 + vec3(0.13, 0.61, 0.29), 0.0).r : 0.5;
    float billow = mix(0.5, coarseBillow, detailWeight(footprint, 40.0)) * 0.58
                 + mix(0.5, fineBillow, detailWeight(footprint, 15.0)) * 0.3
                 + mix(0.5, wisp, wispWeight) * 0.12;
    // Oben/unten in der eigenen Wolke gemessen (h / top), nicht in der ganzen Schicht: eine flache Schönwetterwolke
    // hätte sonst fast nur den Übergang und bliebe glatt
    float within = h / top;
    float noise = mix(billow, 1.0 - billow, smoothstep(0.08, 0.6, within)) * mix(0.8, 0.95, fair); // krauser
    float density = clamp(remap(profile, noise, 1.0, 0.0, 1.0), 0.0, 1.0);
    // Unterseiten weicher; Schönwetterwolken etwas dünner (Ränder bleiben aber fest – sonst verwaschen die Bausche)
    return vec2(profile, density * mix(0.6, 1.0, smoothstep(0.0, 0.35, within)) * mix(0.85, 1.0, cloudHeaviness()));
}

// Henyey-Greenstein: wie viel Licht in Blickrichtung gestreut wird (1 = gleichmäßig in alle Richtungen)
float henyeyGreenstein(float mu, float g) {
    return (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5);
}

// Schleierwolken: dünnes Eis in ~9 km Höhe. Zwei Arten wie am echten Himmel: lange, weiche Streifen (Cirrus, vom
// Höhenwind gezogen) und weich gemusterte Felder (Cirrocumulus). Eine Fläche statt eines
// Volumens – man sieht nur hindurch; daher in voller Auflösung beim Mischen gerechnet (cloudcomposite.frag), scharf
// und ohne Rückblick. Eigene großräumige Verteilung (nicht an die Haufenwolken gebunden); sie ziehen
// mit dem Wind schneller (oben weht es stärker). pixelAngle: Breite eines Pixels (Bogenmaß), gegen Flimmern.
// rgb = Licht (mit Deckkraft multipliziert), a = Deckkraft.
// Streifen der Schleierwolken in Windrichtung wind (Einheitsvektor): etwas gestreckt, darin feinere Fasern; 0..1.
// seed verschiebt die dritte Achse der Rauschtextur (andere Streifen, langsame Formänderung)
float cirrusStreaks(vec2 xz, vec2 wind, float footprint, float seed) {
    vec2 r = vec2(dot(xz, wind), dot(xz, vec2(-wind.y, wind.x)));
    float streaks = textureLod(uNoise, vec3(r.x / 9000.0, 0.67 + seed, r.y / 3000.0), 0.0).g;
    float fibers = textureLod(uNoise, vec3(r.x / 3600.0, 0.83 + seed * 1.3, r.y / 1000.0), 0.0).g;
    float s = mix(0.5, streaks, detailWeight(footprint, 180.0)) * 0.75 + mix(0.5, fibers, detailWeight(footprint, 80.0)) * 0.3;
    return smoothstep(0.3, 0.9, s);
}

const float kCirrusHeight = 9000.0;
vec4 cirrus(vec3 cam, vec3 dir, float mu, float pixelAngle) {
    if (dir.y < 0.01) return vec4(0.0);
    float t = (kCirrusHeight - cam.y) / dir.y;
    vec2 xz = cam.xz + dir.xz * t + light.clouds.yz * 1.8;
    // Die Schleier verändern langsam ihre Form: die dritte Achse der Rauschtexturen wandert mit der Zeit (aus der
    // Windverschiebung, also aus der Serverzeit – bei allen gleich). Ein voller Durchlauf dauert etwa 100 min.
    float evolve = length(light.clouds.yz) / 60000.0;
    // Nur stellenweise: Felder von einigen Kilometern, dazwischen klarer Himmel. Wie viel davon, sagt das Wetter
    // (light.clouds.w, 0 = keine Schleier)
    float field = latticeNoise(xz / 16000.0 + vec2(13.0, 5.0)) * 0.7 + latticeNoise(xz / 6000.0 + vec2(3.0, 9.0)) * 0.3;
    float cover = light.clouds.w;
    float amount = smoothstep(0.95 - 0.6 * cover, 1.15 - 0.5 * cover, field) * smoothstep(0.0, 0.1, cover);
    if (amount < 0.01) return vec4(0.0);
    // Breite eines Pixels auf der Schicht (flach angeschaut wird es länger)
    float footprint = t * pixelAngle / sqrt(max(dir.y, 0.05));
    // Breite, weiche Flächen geben vor, wo Schleier sind; darin Streifen oder weich gemusterte Felder
    float veil = textureLod(uNoise, vec3(xz.x / 26000.0, 0.31 + evolve, xz.y / 17000.0), 0.0).g;
    float mask = smoothstep(0.4, 0.75, veil) * amount;
    if (mask <= 0.0) return vec4(0.0);
    // Der Höhenwind weht nicht überall gleich: zwischen zwei Richtungen über den Himmel überblenden. Mit nur einer
    // Richtung liefen alle Streifen perspektivisch auf denselben Fluchtpunkt zu.
    float turn = smoothstep(0.3, 0.7, latticeNoise(xz / 22000.0 + vec2(71.0, 19.0)));
    float streaks = mix(cirrusStreaks(xz, vec2(0.8, 0.6), footprint, evolve),
                        cirrusStreaks(xz, vec2(-0.26, 0.97), footprint, 0.11 + evolve), turn);
    // Felder mit weicher, unregelmäßiger Musterung (Cirrocumulus aus der Ferne): zusammenhängende Wölkchen aus der
    // Perlin-Worley-Grundform, groß und mit wenig Kontrast – kleine, harte Punkte sähen wie Salz auf dem Schleier aus.
    // Die dritte Achse der Rauschtextur wandert langsam mit dem Ort, sonst wiederholte sich das Muster sichtbar.
    float slice = latticeNoise(xz / 3000.0 + vec2(5.0, 23.0));
    float mottle = textureLod(uNoise, vec3(xz.x / 2600.0, 0.13 + slice * 0.5 + evolve, xz.y / 2200.0), 0.0).g;
    mottle = mix(0.5, smoothstep(0.25, 0.8, mottle), detailWeight(footprint, 120.0));
    float mottleArea = smoothstep(0.45, 0.7, latticeNoise(xz / 15000.0 + vec2(41.0, 7.0)));
    // Streifen: dünner Schleier mit hellen Bändern; Musterfelder: etwas dichter, sanft gefleckt
    float d = mask * mix(mix(0.25, 1.0, streaks), mix(0.5, 1.0, mottle) * mix(0.75, 1.0, streaks), mottleArea);
    // Zum Horizont hin dünner (sonst eine flache Decke bis zum Rand)
    float alpha = d * 0.5 * smoothstep(0.02, 0.2, dir.y);
    // Eis streut stark nach vorn: um die Sonne hell; sonst Sonne und Himmel gemischt (abends rosa/orange)
    vec3 col = kSunColor * (0.7 + 0.6 * henyeyGreenstein(mu, 0.6) * 0.3) + light.ambientSky.rgb * 0.8;
    col = mix(col, fogColorToward(dir), fogAmount(cam + dir * min(t, 30000.0)) * 0.7);
    col *= 1.0 - 0.7 * light.ambientSky.a; // nachts nur schwach vom Mond beleuchtet
    return vec4(col * alpha, alpha);
}
