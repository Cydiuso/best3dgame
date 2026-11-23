// Tonemapping: from the HDR intermediate image (linear, values above 1 possible) to what the screen can show.
// Included by common.glsl (world shaders) and post.frag (final stage of the image, it is applied there).
// Filmic shoulder (in the final stage of the image, post.frag): unchanged up to kKnee, above that bright values are
// compressed softly and only reach white at infinity. Otherwise everything above 1 is clipped hard – the sky around the
// sun and sunny cloud edges become areas without detail. Mixed half per channel and half by the brightest channel: very
// bright things get a bit paler (as on film) but keep their hue.
const float kKnee = 0.72;
vec3 shoulder(vec3 x) {
    vec3 over = max(x - kKnee, 0.0);
    vec3 perChannel = min(x, kKnee) + (1.0 - kKnee) * (1.0 - exp(-over / (1.0 - kKnee)));
    float peak = max(max(x.r, x.g), x.b);
    float peakMapped = min(peak, kKnee) + (1.0 - kKnee) * (1.0 - exp(-max(peak - kKnee, 0.0) / (1.0 - kKnee)));
    vec3 huePreserved = x * (peakMapped / max(peak, 1e-5));
    return mix(perChannel, huePreserved, 0.5);
}

