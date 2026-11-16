// Tonemapping: vom HDR-Zwischenbild (linear, Werte über 1 möglich) auf das, was der Bildschirm zeigen kann.
// Eingebunden von common.glsl (Welt-Shader) und post.frag (Abschluss des Bildes, dort wird es angewandt).

// Filmische Schulter (im Abschluss des Bildes, post.frag): bis kKnee unverändert, darüber wird
// Helles weich zusammengedrückt und erreicht Weiß erst im Unendlichen. Sonst schneidet alles über 1 hart ab – der
// Himmel um die Sonne und sonnige Wolkenränder werden zu Flächen ohne Zeichnung. Je Kanal und nach dem hellsten
// Kanal halb gemischt: sehr Helles wird etwas blasser (wie auf Film), behält aber seinen Farbton.
const float kKnee = 0.72;
vec3 shoulder(vec3 x) {
    vec3 over = max(x - kKnee, 0.0);
    vec3 perChannel = min(x, kKnee) + (1.0 - kKnee) * (1.0 - exp(-over / (1.0 - kKnee)));
    float peak = max(max(x.r, x.g), x.b);
    float peakMapped = min(peak, kKnee) + (1.0 - kKnee) * (1.0 - exp(-max(peak - kKnee, 0.0) / (1.0 - kKnee)));
    vec3 huePreserved = x * (peakMapped / max(peak, 1e-5));
    return mix(perChannel, huePreserved, 0.5);
}

